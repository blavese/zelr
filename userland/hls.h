#pragma once
/* HTTP Live Streaming (RFC 8216), as a live channel on Twitch and a great
 * many other streams arrive: a master playlist naming the renditions (each
 * its bandwidth, resolution, codecs and a playlist of its own) and a media
 * playlist naming the segments in order, each a few seconds of the stream
 * and numbered by the media sequence. A live media playlist is asked for
 * again every target duration or so and grows at the end.
 *
 * With it, the fetching such a stream needs, which the browser's (fetch.h)
 * does not do: addresses up to 16 KiB (Twitch's carries its whole access
 * token, well past url_t's path), and a connection kept to each host, since
 * the playlists come from one host and the segments from another and every
 * new TLS connection is a handshake the stream would have to wait out. The
 * body is either a length or chunks; nothing is asked for compressed. */
#include "zelr.h"
#include "alloc.h"
#include "web.h"

#define HLS_URI   16384
#define HLS_CONNS 2

/* --- addresses ---------------------------------------------------------------------------- */

typedef struct { char host[URL_HOST]; int port, secure; const char *path; } hls_where;

static int hls_split(const char *url, hls_where *w) {
    const char *p = url;
    w->secure = 1;
    if (w_starts_fold(p, "https://")) p += 8;
    else if (w_starts_fold(p, "http://")) { w->secure = 0; p += 7; }
    else return 0;
    for (const char *q = p; *q; q++)
        if ((u8)*q <= 32 || *q == 127 || *q == '\\' || *q == '#') return 0;
    int n = 0;
    while (*p && *p != '/' && *p != '?' && *p != ':') {
        if (n >= URL_HOST-1 || *p == '@') return 0;
        w->host[n++] = *p++;
    }
    if (!n) return 0;
    w->host[n] = 0;
    w->port = w->secure ? 443 : 80;
    if (*p == ':') {
        p++;
        int port = 0;
        while (*p >= '0' && *p <= '9') {
            port = port*10 + (*p++ - '0');
            if (port > 65535) return 0;
        }
        if (!port || (*p && *p != '/' && *p != '?')) return 0;
        w->port = port;
    }
    w->path = *p ? p : "/";
    return 1;
}

/* Signed playlist URLs can exceed the browser address field. Preserve the
   query verbatim and reject overflow instead of sending a partial token. */
static int hls_join(const char *base, const char *ref, char *out, int cap) {
    int n = 0, end = 0;
    while (ref[end] && ref[end] != '#') end++;
    if (!end) return 0;
    if (w_starts_fold(ref, "https://") || w_starts_fold(ref, "http://")) {
        n = 0;
    } else if (ref[0] == '/' && ref[1] == '/') {
        n = w_starts_fold(base, "https://") ? 6 : 5;
    } else {
        int host = w_starts_fold(base, "https://") ? 8 : 7;
        while (base[host] && base[host] != '/' && base[host] != '?') host++;
        int path = host, dir = host;
        while (base[path] && base[path] != '?') {
            if (base[path] == '/') dir = path+1;
            path++;
        }
        n = ref[0] == '/' ? host : ref[0] == '?' ? path : dir;
        if (ref[0] != '/' && ref[0] != '?') {
            /* Consume leading dot segments without walking above the host. */
            while (w_starts_fold(ref, "./") || w_starts_fold(ref, "../")) {
                if (ref[1] == '.') {
                    if (n > host+1) {
                        n--;
                        while (n > host && base[n-1] != '/') n--;
                    }
                    ref++; end--;
                }
                ref += 2; end -= 2;
            }
            if (dir == host) {
                if (host+1+end >= cap) return 0;
                memcpy(out, base, host);
                out[host] = '/';
                memcpy(out+host+1, ref, end);
                out[host+1+end] = 0;
                return 1;
            }
        }
    }
    if (n+end >= cap) return 0;
    memcpy(out, base, n);
    memcpy(out+n, ref, end);
    out[n+end] = 0;
    hls_where parsed;
    return hls_split(out, &parsed);
}

/* --- fetching ----------------------------------------------------------------------------- */

typedef struct { char host[URL_HOST]; int port, secure, sock; } hls_conn;
static hls_conn hls_conns[HLS_CONNS];
static int hls_conn_next;

/* Keep presenting the already-buffered stream while another segment
   arrives. The callback may request cancellation after a user seek. */
static int (*hls_service)(void);
static int hls_cancelled;
static int hls_pump(void) {
    if (!hls_cancelled && hls_service && !hls_service()) hls_cancelled = 1;
    return !hls_cancelled;
}

/* A short socket wait lets the player run at least once per frame.
   Silence limits are measured from actual network progress. */
static int hls_read(int sock, char *dst, int cap, int timeout) {
    int start=ticks();
    do {
        if (!hls_pump()) return -1;
        int n=recv(sock,dst,cap);
        if (n) return n;
    } while (ticks()-start < timeout);
    return 0;
}

static int hls_send_all(int sock, const char *p, int n) {
    while (n > 0) {
        int k = n > 1400 ? 1400 : n;
        if (send(sock, p, k) != k) return 0;
        p += k;
        n -= k;
    }
    return 1;
}

/* A kept connection to the host, or a new one in the place of the oldest. */
static int hls_connect(const hls_where *w, int fresh) {
    for (int i = 0; i < HLS_CONNS; i++) {
        hls_conn *c = &hls_conns[i];
        if (c->sock > 0 && c->port == w->port && c->secure == w->secure && w_same_fold(c->host, w->host)) {
            if (!fresh) return i;
            disconnect(c->sock);
            c->sock = 0;
            break;
        }
    }
    int i = -1;
    for (int k = 0; k < HLS_CONNS; k++) if (hls_conns[k].sock <= 0) { i = k; break; }
    if (i < 0) {
        i = hls_conn_next;
        hls_conn_next = (hls_conn_next + 1) % HLS_CONNS;
        disconnect(hls_conns[i].sock);
        hls_conns[i].sock = 0;
    }
    int s = w->secure ? connect_tls_nowait(w->host,w->port) : connect_nowait(w->host,w->port);
    if (s < 0) return -1;
    int start=ticks(), state;
    while (!(state=sock_state(s))) {
        if (!hls_pump() || ticks()-start>=1800) { disconnect(s); return -1; }
        sleep_ms(10);
    }
    if (state<0 || sock_wait(s,20)<0) { disconnect(s); return -1; }
    hls_conn *c = &hls_conns[i];
    w_copy(c->host, sizeof(c->host), w->host, sizeof(c->host));
    c->port = w->port;
    c->secure = w->secure;
    c->sock = s;
    return i;
}

static void hls_drop_all(void) {
    for (int i = 0; i < HLS_CONNS; i++) if (hls_conns[i].sock > 0) { disconnect(hls_conns[i].sock); hls_conns[i].sock = 0; }
}

/* Reads until `need` bytes are in hand (or the end); how many there are. */
static int hls_fill(int sock, char *buf, int have, int need, int cap) {
    if (need > cap) need = cap;
    while (have < need) {
        int k=hls_read(sock,buf+have,cap-have>65536 ? 65536 : cap-have,1200);
        if (k<=0) break;
        have+=k;
    }
    return have;
}

/* Whether a word is on the header line that starts at s, in any case. */
static int hls_line_has(const char *s, const char *word) {
    int wl = (int)w_len(word);
    for (int i = 0; s[i] && s[i] != '\r' && s[i] != '\n'; i++) {
        int k = 0;
        while (k < wl && s[i + k] && (s[i + k] | 32) == (word[k] | 32)) k++;
        if (k == wl) return 1;
    }
    return 0;
}

static int hls_hex(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* GET, with a kept connection when there is one. The body into out (up to
   cap); its length, or a negative number. Once more on a fresh connection
   when a kept one turns out closed. */
static int hls_get_once(const char *url, char *out, int cap, int *status, int fresh, char *location) {
    location[0] = 0;
    *status = 0;
    hls_where w;
    if (!hls_split(url, &w)) return -1;
    int ci = hls_connect(&w, fresh);
    if (ci < 0) return -2;
    hls_conn *c = &hls_conns[ci];
    static char req[HLS_URI + 512];
    int n = 0;
    n = wh_add(req, sizeof(req), n, "GET ");
    if (n >= 0 && w.path[0] == '?') n = wh_add(req, sizeof(req), n, "/");
    if (n >= 0) n = wh_add(req, sizeof(req), n, w.path);
    if (n >= 0) n = wh_add(req, sizeof(req), n, " HTTP/1.1\r\nHost: ");
    if (n >= 0) n = wh_add(req, sizeof(req), n, w.host);
    if (n >= 0 && w.port != (w.secure ? 443 : 80)) {
        n = wh_add(req, sizeof(req), n, ":");
        if (n >= 0) n = wh_add_num(req, sizeof(req), n, w.port);
    }
    if (n >= 0) n = wh_add(req, sizeof(req), n, "\r\nUser-Agent: " WEB_USER_AGENT "\r\nAccept: */*\r\nConnection: keep-alive\r\n\r\n");
    if (n < 0) return -1;
    if (!hls_send_all(c->sock, req, n)) { disconnect(c->sock); c->sock = 0; return -3; }

    /* The head, up to its blank line. */
    static char head[HLS_URI + 8192];
    int have = 0, end = -1;
    while (end < 0 && have < (int)sizeof(head) - 1) {
        int k = hls_read(c->sock,head+have,(int)sizeof(head)-1-have,400);
        if (k <= 0) { disconnect(c->sock); c->sock = 0; return -3; }
        int first=have>3 ? have : 3;
        have += k;
        for (int i = first; i < have; i++)
            if (head[i - 3] == '\r' && head[i - 2] == '\n' && head[i - 1] == '\r' && head[i] == '\n') { end = i + 1; break; }
    }
    if (end < 0) { disconnect(c->sock); c->sock = 0; return -4; }
    head[have] = 0;
    *status = 0;
    if (end < 12 || !w_starts_fold(head, "HTTP/1.")) goto incomplete;
    for (int i = 9; i < 12 && head[i] >= '0' && head[i] <= '9'; i++) *status = *status * 10 + (head[i] - '0');
    long length = -1;
    int chunked = 0, closing = 0;
    for (int i = 0; i < end; i++) {
        if (i && head[i - 1] != '\n') continue;
        if (w_starts_fold(head+i, "location:")) {
            const char *p = head+i+9;
            while (*p == ' ' || *p == '\t') p++;
            int size = 0;
            while (p[size] && p[size] != '\r' && p[size] != '\n') size++;
            while (size && (p[size-1] == ' ' || p[size-1] == '\t')) size--;
            if (size < HLS_URI) {
                memcpy(location, p, size);
                location[size] = 0;
            }
        } else if (w_starts_fold(head + i, "content-length:")) {
            const char *p = head + i + 15;
            while (*p == ' ') p++;
            length = 0;
            while (*p >= '0' && *p <= '9') {
                if (length > cap) break;
                length = length * 10 + (*p++ - '0');
            }
        } else if (w_starts_fold(head + i, "transfer-encoding:") && hls_line_has(head + i, "chunked")) chunked = 1;
        else if (w_starts_fold(head + i, "connection:") && w_starts_fold(head + i + 11 + (head[i + 11] == ' '), "close")) closing = 1;
    }
    if (*status != 200) {
        /* A redirect may have a body of its own. Do not leave it on the
           connection that will serve the next playlist or media segment. */
        disconnect(c->sock);
        c->sock = 0;
        return 0;
    }
    int got = have-end;
    if (chunked) {
        /* Read chunk framing and trailers across arbitrary TCP boundaries.
           Refill only when empty. Keep a single small scratch block. */
        static char raw[32768];
        int rn = got, pos = 0;
        memcpy(raw, head+end, got);
        got = 0;
        int trailer = 0, framing = 0;
        for (;;) {
            int size = 0, digits = 0, extension = 0, len = 0, cr = 0;
            for (;;) {
                if (pos == rn) {
                    pos = 0;
                    rn = hls_fill(c->sock, raw, 0, 1, sizeof(raw));
                    if (!rn) goto incomplete;
                }
                char ch = raw[pos++];
                if (++framing > 1048576 || len > 8192) goto incomplete;
                if (cr) {
                    if (ch != '\n') goto incomplete;
                    break;
                }
                if (ch == '\r') { cr = 1; continue; }
                len++;
                if (trailer || extension) continue;
                if (ch == ';' || ch == ' ' || ch == '\t') { extension = 1; continue; }
                int d = hls_hex(ch);
                if (d < 0 || size > cap/16) goto incomplete;
                size = size*16+d;
                digits++;
            }
            if (trailer) {
                if (!len) break;
                continue;
            }
            if (!digits || size > cap-got) goto incomplete;
            if (!size) { trailer = 1; continue; }
            while (size) {
                if (pos == rn) {
                    pos = 0;
                    rn = hls_fill(c->sock, raw, 0, 1, sizeof(raw));
                    if (!rn) goto incomplete;
                }
                int take = rn-pos < size ? rn-pos : size;
                memcpy(out+got, raw+pos, take);
                pos += take; got += take; size -= take;
            }
            for (int k = 0; k < 2; k++) {
                if (pos == rn) {
                    pos = 0;
                    rn = hls_fill(c->sock, raw, 0, 1, sizeof(raw));
                    if (!rn) goto incomplete;
                }
                if (raw[pos++] != (k ? '\n' : '\r')) goto incomplete;
            }
        }
    } else if (length >= 0) {
        if (length > cap) { disconnect(c->sock); c->sock = 0; return -6; }
        if (got > length) goto incomplete;
        memcpy(out, head+end, got);
        got = hls_fill(c->sock, out, got, (int)length, cap);
        if (got < length) { disconnect(c->sock); c->sock = 0; return -5; }
    } else {
        if (got > cap) goto incomplete;
        memcpy(out, head+end, got);
        got = hls_fill(c->sock, out, got, cap, cap);          /* until it closes */
        closing = 1;
    }
    if (closing) { disconnect(c->sock); c->sock = 0; }
    return got;
incomplete:
    disconnect(c->sock);
    c->sock = 0;
    return -5;
}

/* Resolve child references against the final playlist address. Never
   forward a secure request through a cleartext redirect. */
static int hls_fetch(const char *url, char *out, int cap, int *status, char *final) {
    static char hops[2][HLS_URI], location[HLS_URI];
    hls_cancelled=0;
    for (int i = 0; i <= 5; i++) {
        int got = hls_get_once(url, out, cap, status, 0, location);
        if (got == -3 && !hls_cancelled) got = hls_get_once(url, out, cap, status, 1, location);
        if (hls_cancelled) { hls_drop_all(); return -8; }
        if (got < 0) return got;
        if (*status != 301 && *status != 302 && *status != 303 && *status != 307 && *status != 308) {
            if (*status == 200 && final && final != url) w_copy(final, HLS_URI, url, HLS_URI);
            return got;
        }
        char *next = hops[i&1];
        if (!hls_join(url, location, next, HLS_URI) || w_same(url, next) ||
            (w_starts_fold(url, "https://") && !w_starts_fold(next, "https://"))) return -7;
        url = next;
    }
    return -7;
}

static int hls_get(const char *url, char *out, int cap, int *status) {
    return hls_fetch(url, out, cap, status, 0);
}

/* --- playlists ---------------------------------------------------------------------------- */

typedef struct { char uri[HLS_URI]; int bandwidth, width, height, fps; char name[48]; char codecs[64]; } hls_variant;
/* Keep offsets into the playlist rather than a complete URI for
   every segment. A changing EXT-X-MAP belongs to the following segments. */
#define HLS_SEGMENTS 16384
typedef struct { int uri, map, start_ms, discontinuity; } hls_segment;
typedef struct {
    hls_segment segs[HLS_SEGMENTS];
    int count, duration_ms, ended, len;
    long long first;
} hls_playlist;

/* The next line, without its end; 0 at the end of the text. */
static int hls_line(const char *s, int n, int *at, char *out, int cap) {
    if (*at >= n) return 0;
    int o = 0;
    while (*at < n && s[*at] != '\n' && s[*at] != '\r') { if (o < cap - 1) out[o++] = s[*at]; (*at)++; }
    while (*at < n && (s[*at] == '\n' || s[*at] == '\r')) (*at)++;
    out[o] = 0;
    return 1;
}

/* An attribute of a tag's list (KEY=VALUE,KEY="VALUE"), as text; 0 when absent. */
static int hls_attr(const char *line, const char *key, char *out, int cap) {
    int kl = (int)w_len(key);
    const char *p = line;
    while (*p && *p != ':') p++;
    while (*p) {
        p++;
        while (*p == ' ') p++;
        int match = 1;
        for (int i = 0; i < kl; i++) if (p[i] != key[i]) { match = 0; break; }
        const char *v = p;
        while (*v && *v != '=') v++;
        if (!*v) return 0;
        v++;
        int quoted = *v == '"';
        if (quoted) v++;
        const char *e = v;
        while (*e && *e != (quoted ? '"' : ',')) e++;
        if (quoted && !*e) return 0;
        if (match && p[kl] == '=') {
            if (e-v >= cap) return 0;
            memcpy(out, v, e-v);
            out[e-v] = 0;
            return 1;
        }
        p = e + quoted;
        while (*p && *p != ',') p++;
        if (!*p) return 0;
    }
    return 0;
}

static int hls_num(const char *s) {
    int v = 0;
    while (*s >= '0' && *s <= '9') {
        if (v > 214748363) return 2147483647;
        v = v * 10 + (*s++ - '0');
    }
    return v;
}

/* The renditions a master playlist names; how many. */
static int hls_master(const char *base, const char *s, int n, hls_variant *out, int max) {
    static char line[HLS_URI + 256], v[96];
    int at = 0, count = 0, pending = 0;
    while (hls_line(s, n, &at, line, sizeof(line))) {
        if (w_starts_fold(line, "#EXT-X-STREAM-INF:")) {
            if (count >= max) break;
            hls_variant *x = &out[count];
            x->bandwidth = hls_attr(line, "BANDWIDTH", v, sizeof(v)) ? hls_num(v) : 0;
            x->width = x->height = x->fps = 0;
            if (hls_attr(line, "RESOLUTION", v, sizeof(v))) {
                x->width = hls_num(v);
                const char *xx = v;
                while (*xx && *xx != 'x') xx++;
                if (*xx) x->height = hls_num(xx + 1);
            }
            if (hls_attr(line, "FRAME-RATE", v, sizeof(v))) x->fps = hls_num(v);
            x->codecs[0] = x->name[0] = 0;
            hls_attr(line, "CODECS", x->codecs, sizeof(x->codecs));
            hls_attr(line, "VIDEO", x->name, sizeof(x->name));
            pending = 1;
        } else if (pending && line[0] && line[0] != '#') {
            if (hls_join(base, line, out[count].uri, HLS_URI)) count++;
            pending = 0;
        }
    }
    return count;
}

/* Parse once per playlist refresh. Resolve only the URI we need next. */
static int hls_media(hls_playlist *list, const char *s, int n) {
    static char line[HLS_URI + 256];
    int at = 0, map = -1, ms = 0, boundary = 0;
    list->count = list->ended = list->duration_ms = 0;
    list->first = 0;
    list->len = n;
    if (n < 8 || !w_starts_fold(s, "#EXTM3U") || (s[7] != '\r' && s[7] != '\n')) return 0;
    while (at < n) {
        int offset = at;
        if (!hls_line(s, n, &at, line, sizeof(line))) break;
        if (w_starts_fold(line, "#EXT-X-MAP:")) map = offset;
        else if (w_same(line,"#EXT-X-DISCONTINUITY")) boundary=1;
        else if (w_starts_fold(line, "#EXT-X-MEDIA-SEQUENCE:")) {
            long long seq = 0;
            for (const char *p = line + 22; *p >= '0' && *p <= '9'; p++) {
                if (seq > 900000000000000000LL) return 0;
                seq = seq * 10 + (*p - '0');
            }
            list->first = seq;
        } else if (w_starts_fold(line, "#EXT-X-ENDLIST")) list->ended = 1;
        else if (w_starts_fold(line, "#EXTINF:")) {
            const char *p = line + 8;
            int seconds = hls_num(p);
            if (seconds > 2147482) return 0;
            ms = seconds * 1000;
            while (*p >= '0' && *p <= '9') p++;
            if (*p == '.') {
                int scale = 100;
                for (p++; *p >= '0' && *p <= '9' && scale; p++, scale /= 10)
                    ms += (*p - '0') * scale;
            }
        } else if (line[0] && line[0] != '#') {
            if (list->count == HLS_SEGMENTS || list->duration_ms > 2147483647-ms ||
                w_len(line) >= HLS_URI) return 0;
            list->segs[list->count++] = (hls_segment){offset, map, list->duration_ms, boundary};
            boundary=0;
            list->duration_ms += ms;
            ms = 0;
        }
    }
    return 1;
}

static int hls_at(const hls_playlist *list, int ms) {
    int lo = 0, hi = list->count;
    while (lo+1 < hi) {
        int mid = (lo+hi)/2;
        if (list->segs[mid].start_ms <= ms) lo = mid;
        else hi = mid;
    }
    return lo;
}

static int hls_resolve(const char *base, const char *s, const hls_playlist *list,
                       int index, char *uri, char *map) {
    static char line[HLS_URI+256], ref[HLS_URI];
    if (index < 0 || index >= list->count) return 0;
    int at = list->segs[index].uri;
    if (!hls_line(s, list->len, &at, line, sizeof(line))) return 0;
    if (!hls_join(base, line, uri, HLS_URI)) return 0;
    map[0] = 0;
    at = list->segs[index].map;
    if (at >= 0) {
        if (!hls_line(s, list->len, &at, line, sizeof(line)) ||
            !hls_attr(line, "URI", ref, sizeof(ref)) || !ref[0]) return 0;
        if (!hls_join(base, ref, map, HLS_URI)) return 0;
    }
    return 1;
}
