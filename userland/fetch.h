/* Asking a web server for a page, and knowing when it has finished.
 *
 * The part of this that takes work is not the request. It is the three
 * different ways a server can say where the body stops, and a client that
 * only knows one of them loses the end of about half the pages on the web
 * without ever reporting a problem:
 *
 *   a content length, and the body is exactly that many bytes
 *   chunked, and the body arrives in pieces each headed by its own size
 *   neither, and the body ends when the connection does
 *
 * All three are here. Which one is in use is decided by the headers and not
 * by whether the bytes happen to look like one.
 */
#pragma once
#include "zelr.h"
#include "alloc.h"
#include "inflate.h"
#include "web.h"

/* Not -1, which a page's request hook (browser.c ask_begin, jsnet.h) means as
   "every connection busy, ask again": a fetch() of an address this cannot
   reach was asked again for ever and its promise never settled. */
#define WEB_ERR_SCHEME   -11    /* a scheme that is not http or https */
#define WEB_ERR_CONNECT  -2
#define WEB_ERR_SEND     -3
#define WEB_ERR_EMPTY    -4
#define WEB_ERR_HEADERS  -5     /* an answer with no blank line in it */
#define WEB_ERR_TLS      -6     /* the connection would not prove who it was */
#define WEB_ERR_DOWN     -7     /* no card, or no address on it */
#define WEB_ERR_RESOLVE  -8     /* the name did not turn into an address */
#define WEB_ERR_BUSY     -9     /* every connection the machine has is in use */
#define WEB_ERR_ENCODING -10    /* compressed in a way this cannot undo */

/* The kernel answers with a reason; this is the same reason in this file's
   numbering. Collapsing them all to "could not connect" is what made a
   machine with no address report a refused certificate. */
static inline int web_err_from(int rc) {
    switch (rc) {
        case NET_ERR_DOWN:    return WEB_ERR_DOWN;
        case NET_ERR_RESOLVE: return WEB_ERR_RESOLVE;
        case NET_ERR_TLS:     return WEB_ERR_TLS;
        case NET_ERR_BUSY:    return WEB_ERR_BUSY;
        default:              return WEB_ERR_CONNECT;
    }
}

typedef struct {
    int   status;
    int   cookie_changed;         /* a redirect set a cookie this URL will send */
    char *body;
    int   len;
    int   truncated;               /* the page is bigger than the buffer */
    int   cut;                     /* the answer stopped before its end */
    char  location[URL_TEXT];      /* where a redirect points */
    char  ctype[64];
    char  refpol[64];              /* its Referrer-Policy, if it said one */
    const char *head;              /* the status line and headers as they came, */
    int   hlen;                    /* in the caller's buffer before the body */
    int   secure;                  /* it was encrypted, and to whom it said */
    char  how[64];                 /* what was agreed, or why it was refused */
} response_t;

/* --- building the request ------------------------------------------------ */

static inline int wh_add(char *buf, int cap, int n, const char *s) {
    for (; *s; s++) {
        if (n >= cap - 1) return -1;
        buf[n++] = *s;
    }
    buf[n] = 0;
    return n;
}

static inline int wh_add_num(char *buf, int cap, int n, int v) {
    char d[12];
    int k = 0;
    if (!v) d[k++] = '0';
    while (v > 0) { d[k++] = (char)('0' + v % 10); v /= 10; }
    while (k) {
        if (n >= cap - 1) return -1;
        buf[n++] = d[--k];
    }
    buf[n] = 0;
    return n;
}

/* --- reading the headers ------------------------------------------------- */

/* The value of one header, or an empty string. Folded, because a server may
   send Content-Length or content-length and both mean the same thing. */
static inline int wh_header(const char *head, int hlen, const char *name,
                            char *out, int cap) {
    out[0] = 0;
    int nlen = w_len(name);
    for (int i = 0; i + nlen + 1 < hlen; i++) {
        if (i && head[i - 1] != '\n') continue;      /* only at a line start */
        int ok = 1;
        for (int j = 0; j < nlen; j++)
            if (w_lower(head[i + j]) != w_lower(name[j])) { ok = 0; break; }
        if (!ok || head[i + nlen] != ':') continue;

        int at = i + nlen + 1;
        while (at < hlen && (head[at] == ' ' || head[at] == '\t')) at++;
        int n = 0;
        while (at < hlen && head[at] != '\r' && head[at] != '\n') {
            if (n < cap - 1) out[n++] = head[at];
            at++;
        }
        out[n] = 0;
        return 1;
    }
    return 0;
}

/* The nth header of a name, because Set-Cookie is the one header a server
   sends several of and taking the first would lose every session that needs
   two. */
static inline int wh_header_nth(const char *head, int hlen, const char *name,
                                char *out, int cap, int nth) {
    out[0] = 0;
    int nlen = w_len(name);
    int seen = 0;
    for (int i = 0; i + nlen + 1 < hlen; i++) {
        if (i && head[i - 1] != '\n') continue;
        int ok = 1;
        for (int j = 0; j < nlen; j++)
            if (w_lower(head[i + j]) != w_lower(name[j])) { ok = 0; break; }
        if (!ok || head[i + nlen] != ':') continue;
        if (seen++ != nth) continue;

        int at = i + nlen + 1;
        while (at < hlen && (head[at] == ' ' || head[at] == '\t')) at++;
        int n = 0;
        while (at < hlen && head[at] != '\r' && head[at] != '\n') {
            if (n < cap - 1) out[n++] = head[at];
            at++;
        }
        out[n] = 0;
        return 1;
    }
    return 0;
}

/* --- gzip -----------------------------------------------------------------
 *
 * A server allowed to compress will, and everything this asks for used to
 * say identity because there was nothing here to undo it. There is: the
 * deflate written for PNG is the same deflate, with a different wrapper in
 * front of it -- ten bytes, some optional strings, and eight bytes of
 * checksum behind that nothing here reads, because what a checksum would
 * catch the transport has already checked and a page that decodes is a
 * page.
 *
 * Three to five times less to move over one connection at a time, which on
 * this machine is the difference between a page arriving and a page
 * arriving eventually.
 */
static inline int wh_gunzip(char *body, int len, int cap, int *cut) {
    if (len < 12) return -1;
    const u8 *p = (const u8 *)body;
    if (p[0] != 0x1F || p[1] != 0x8B || p[2] != 8) return -1;

    int flg = p[3];
    int at = 10;
    if (flg & 4) {                                   /* extra */
        if (at + 2 > len) return -1;
        at += 2 + (p[at] | (p[at + 1] << 8));
    }
    if (flg & 8)  { while (at < len && p[at]) at++; at++; }    /* a name */
    if (flg & 16) { while (at < len && p[at]) at++; at++; }    /* a comment */
    if (flg & 2)  at += 2;                                     /* a head sum */
    if (at >= len) return -1;

    /* The response buffer already has room for the decoded body. Keep
       only the compressed input aside while inflating into that buffer.
       Even a tiny script can have a 16 MiB response limit. */
    int bytes = len - at;
    u8 *input = (u8 *)malloc((u64)bytes);
    if (!input) return -1;
    for (int i = 0; i < bytes; i++) input[i] = p[at + i];

    /* Running out of room is not the same as not decoding. What has come
       out by then is the front of the page, so it is kept and the caller is
       told it is short -- which is the difference between reading the top
       of an enormous page and being shown an error instead of it. */
    int got = 0;
    int err = inf_run(input, bytes, (u8 *)body, cap, &got);
    free(input);
    if (err && err != INF_FULL) return -1;
    if (err == INF_FULL && cut) *cut = 1;

    return got;
}

/* --- cookies --------------------------------------------------------------
 *
 * Without these a session does not survive a click: a site sets one when
 * you sign in, sends you to the next page, and that page has never heard of
 * you. So there is a jar.
 *
 * They live in memory and go when the browser does. That is a decision and
 * not half a job: a cookie written to disk is a thing somebody has to be
 * able to find and delete, and this machine has nowhere to say so yet.
 * Expires and Max-Age are read only far enough to notice a server deleting
 * one, which is how a sign-out works.
 */
#define CK_MAX     64
#define CK_NAME    96
#define CK_VALUE   768
#define CK_DOMAIN  URL_HOST
#define CK_PATH    160

typedef struct {
    char name[CK_NAME];
    char value[CK_VALUE];
    char domain[CK_DOMAIN];
    char partition[URL_HOST];
    char path[CK_PATH];
    int  secure;
    int  host_only;              /* no Domain attribute, exact host only */
    int  httponly;               /* sent to the server, never shown to a script */
    int  used;
} cookie_t;

static cookie_t ck_jar[CK_MAX];

static inline void ck_forget_all(void) {
    memset(ck_jar, 0, sizeof(ck_jar));
}

/* host ends with domain, on a label boundary. "example.com" is a cookie for
   "www.example.com" and is emphatically not one for "notexample.com". */
static inline int ck_domain_ok(const char *host, const char *domain) {
    if (!domain[0]) return 0;
    int h = w_len(host), d = w_len(domain);
    if (d > h) return 0;
    for (int i = 0; i < d; i++)
        if (w_lower(host[h - d + i]) != w_lower(domain[i])) return 0;
    return d == h || host[h - d - 1] == '.';
}

/* Browsers supply a top-level host. Command line clients leave it blank.
   Embedded hosts get distinct cookie namespaces per embedding host. */
static char ck_top[URL_HOST];
static int ck_partitioned = 1;

static inline const char *ck_partition(const url_t *u) {
    if (!ck_partitioned || !ck_top[0] || w_same_fold(ck_top, u->host)) return "";
    return ck_top;
}

static inline int ck_path_ok(const char *path, const char *cpath) {
    if (!cpath[0] || (cpath[0] == '/' && !cpath[1])) return 1;
    int c = w_len(cpath);
    for (int i = 0; i < c; i++)
        if (path[i] != cpath[i]) return 0;
    return path[c] == 0 || path[c] == '/' || path[c] == '?' || path[c] == '#' || cpath[c - 1] == '/';
}

static inline int ck_same(const cookie_t *k, const char *name,
                          const char *domain, const char *path) {
    return w_same(k->name, name) && w_same_fold(k->domain, domain)
        && w_same(k->path, path);
}

/* Cookie paths exclude query strings. The default is the containing
   directory, with no trailing slash except at the root. */
static inline int ck_default_path(const char *request, char *path) {
    int last = 0;
    for (int i = 0; request[i] && request[i] != '?' && request[i] != '#'; i++)
        if (request[i] == '/') last = i;
    if (last >= CK_PATH) return 0;
    if (last == 0) { path[0] = '/'; path[1] = 0; }
    else { for (int i = 0; i < last; i++) path[i] = request[i]; path[last] = 0; }
    return 1;
}

/* Without a public suffix list we can still reject single-label parents
   and prevent treating part of a numeric address as a parent domain. */
static inline int ck_parent(const char *host, const char *domain) {
    if (!ck_domain_ok(host, domain)) return 0;
    if (w_same_fold(host, domain)) return 1;
    int dot = 0, text = 0;
    for (int i = 0; domain[i]; i++) {
        if (domain[i] == '.') dot = 1;
        else if (domain[i] < '0' || domain[i] > '9') text = 1;
    }
    return dot && text;
}

/* One Set-Cookie line, from the server, or the same syntax written to
   document.cookie by a page's script (from_script). A script is the one
   writer that may not touch an HttpOnly cookie: it cannot make one, and it
   cannot change or delete one the server made -- which is the whole of what
   HttpOnly is for, keeping a session's cookie out of reach of whatever
   script got into the page (RFC 6265, 5.3, and 6265bis on overwriting). */
static inline void ck_take_line(const url_t *u, const char *line, int from_script) {
    char name[CK_NAME], value[CK_VALUE];
    char domain[CK_DOMAIN], path[CK_PATH];
    int secure = 0, drop = 0, httponly = 0, host_only = 1, explicit_path = 0;
    if (!u->host[0]) return;
    for (int j = 0; line[j]; j++)
        if ((unsigned char)line[j] < 32 || line[j] == 127) return;

    int i = 0;
    int n = 0;
    while (line[i] == ' ') i++;
    while (line[i] && line[i] != '=' && line[i] != ';') {
        if (n >= CK_NAME - 1) return;
        name[n++] = line[i];
        i++;
    }
    name[n] = 0;
    while (n > 0 && name[n - 1] == ' ') name[--n] = 0;
    if (!name[0] || line[i] != '=') return;
    for (int j = 0; j < n; j++) if (name[j] == ' ') return;
    i++;

    n = 0;
    while (line[i] && line[i] != ';') {
        if (n >= CK_VALUE - 1) return;
        value[n++] = line[i];
        i++;
    }
    value[n] = 0;
    while (n > 0 && value[n - 1] == ' ') value[--n] = 0;

    w_copy(domain, sizeof(domain), u->host, sizeof(domain));
    path[0] = 0;

    while (line[i] == ';') {
        i++;
        while (line[i] == ' ') i++;

        char key[32];
        n = 0;
        while (line[i] && line[i] != '=' && line[i] != ';') {
            if (n < (int)sizeof(key) - 1) key[n++] = line[i];
            i++;
        }
        while (n && key[n-1] == ' ') n--;
        key[n] = 0;

        char val[160];
        int too_long = 0;
        n = 0;
        if (line[i] == '=') {
            i++;
            while (line[i] == ' ') i++;
            while (line[i] && line[i] != ';') {
                if (n < (int)sizeof(val) - 1) val[n++] = line[i];
                else too_long = 1;
                i++;
            }
        }
        while (n && val[n-1] == ' ') n--;
        val[n] = 0;

        if (w_same_fold(key, "secure")) secure = 1;
        else if (w_same_fold(key, "httponly")) httponly = 1;
        else if (w_same_fold(key, "domain")) {
            const char *d = val[0] == '.' ? val + 1 : val;
            /* A server may only widen a cookie to a domain it is inside. */
            if (too_long || !ck_parent(u->host, d)) return;
            host_only = 0;
            w_copy(domain, sizeof(domain), d, sizeof(domain));
        } else if (w_same_fold(key, "path")) {
            if (too_long) return;
            explicit_path = val[0] == '/';
            if (explicit_path) w_copy(path, sizeof(path), val, sizeof(path));
        } else if (w_same_fold(key, "max-age")) {
            if (val[0] == '0' || val[0] == '-') drop = 1;
        } else if (w_same_fold(key, "expires")) {
            /* Only far enough to see a server deleting one, which is what a
               sign-out is. Anything in nineteen-seventy is in the past. */
            for (int q = 0; val[q] && val[q + 3]; q++)
                if (val[q] == '1' && val[q + 1] == '9' && val[q + 2] == '7'
                    && val[q + 3] == '0') { drop = 1; break; }
        }
    }

    if (!explicit_path && !ck_default_path(u->path, path)) return;
    if ((from_script && httponly) || (secure && !u->secure)) return;
    if (w_starts_fold(name, "__Secure-") && !secure) return;
    if (w_starts_fold(name, "__Host-") &&
        (!secure || !host_only || !explicit_path || !w_same(path, "/"))) return;

    int free_slot = -1;
    for (int k = 0; k < CK_MAX; k++) {
        if (!ck_jar[k].used) { if (free_slot < 0) free_slot = k; continue; }
        if (w_same_fold(ck_jar[k].partition, ck_partition(u)) && ck_same(&ck_jar[k], name, domain, path)) {
            if ((from_script && ck_jar[k].httponly) || (!u->secure && ck_jar[k].secure)) return;
            if (drop) ck_jar[k].used = 0;
            else {
                w_copy(ck_jar[k].value, CK_VALUE, value, CK_VALUE);
                ck_jar[k].secure = secure;
                ck_jar[k].host_only = host_only;
                ck_jar[k].httponly = httponly;
            }
            return;
        }
    }
    if (drop || free_slot < 0) return;

    cookie_t *k = &ck_jar[free_slot];
    w_copy(k->partition, URL_HOST, ck_partition(u), URL_HOST);
    w_copy(k->name, CK_NAME, name, CK_NAME);
    w_copy(k->value, CK_VALUE, value, CK_VALUE);
    w_copy(k->domain, CK_DOMAIN, domain, CK_DOMAIN);
    w_copy(k->path, CK_PATH, path, CK_PATH);
    k->secure = secure;
    k->host_only = host_only;
    k->httponly = httponly;
    k->used = 1;
}

static inline void ck_take_one(const url_t *u, const char *line) {
    ck_take_line(u, line, 0);
}

static inline void ck_take(const url_t *u, const char *head, int hlen) {
    char line[CK_VALUE + 256];
    for (int nth = 0; nth < 16; nth++) {
        if (!wh_header_nth(head, hlen, "set-cookie", line, sizeof(line), nth))
            break;
        ck_take_one(u, line);
    }
}

/* What to send with this request, as "a=1; b=2", or nothing -- and what a
   page's script reading document.cookie is shown, which is the same less
   every HttpOnly cookie (for_script). */
static inline int ck_cookies_for(const url_t *u, char *out, int cap, int for_script) {
    int w = 0, count = 0;
    cookie_t *matches[CK_MAX];
    if (cap <= 0) return 0;
    for (int i = 0; i < CK_MAX; i++) {
        cookie_t *k = &ck_jar[i];
        if (!k->used || !w_same_fold(k->partition, ck_partition(u))) continue;
        if (for_script && k->httponly) continue;
        if (k->secure && !u->secure) continue;
        if (k->host_only ? !w_same_fold(u->host, k->domain) : !ck_domain_ok(u->host, k->domain)) continue;
        if (!ck_path_ok(u->path, k->path)) continue;
        /* More specific paths first, preserving order for equal lengths. */
        int pos = count++, len = w_len(k->path);
        while (pos && w_len(matches[pos-1]->path) < len) {
            matches[pos] = matches[pos-1];
            pos--;
        }
        matches[pos] = k;
    }
    for (int i = 0; i < count; i++) {
        cookie_t *k = matches[i];
        int need = w_len(k->name) + w_len(k->value) + 1 + (w ? 2 : 0);
        if (w + need >= cap) continue;
        if (w) { out[w++] = ';'; out[w++] = ' '; }
        for (const char *p = k->name; *p; p++) out[w++] = *p;
        out[w++] = '=';
        for (const char *p = k->value; *p; p++) out[w++] = *p;
    }
    out[w] = 0;
    return w;
}

static inline int ck_header(const url_t *u, char *out, int cap) {
    return ck_cookies_for(u, out, cap, 0);
}

static inline int wh_number(const char *s) {
    int v = 0, any = 0;
    while (*s == ' ') s++;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s++ - '0'); any = 1; }
    return any ? v : -1;
}

static inline int wh_hex(const char *s, int len, int *used) {
    int v = 0, i = 0;
    for (; i < len; i++) {
        char c = s[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        v = v * 16 + d;
    }
    *used = i;
    return i ? v : -1;
}

/* Where the headers end, or -1. A server is entitled to use bare newlines,
   and one that does is not broken enough to refuse to talk to. */
/* The status of the answer at the front of buf, or 0 when it does not start
   like one. */
static inline int wh_status(const char *buf, int len) {
    if (len < 12 || buf[0] != 'H') return 0;
    int s = 0;
    for (int i = 9; i < 12; i++) {
        if (buf[i] < '0' || buf[i] > '9') return 0;
        s = s * 10 + (buf[i] - '0');
    }
    return s;
}

static inline int wh_split(const char *buf, int len, int *skip) {
    for (int i = 0; i + 1 < len; i++) {
        if (buf[i] == '\n' && buf[i + 1] == '\n') { *skip = 2; return i; }
        if (i + 3 < len && buf[i] == '\r' && buf[i + 1] == '\n'
            && buf[i + 2] == '\r' && buf[i + 3] == '\n') { *skip = 4; return i; }
    }
    return -1;
}

/* Turns a chunked body into a plain one, in the buffer it is already in.
   Every byte written is behind the byte being read, so this cannot run over
   itself. Returns the length, or -1 if the pieces do not add up. */
static inline int wh_dechunk(char *body, int len) {
    int r = 0, w = 0;
    for (;;) {
        int used = 0;
        int size = wh_hex(body + r, len - r, &used);
        if (size < 0) return w ? w : -1;
        r += used;
        /* Anything after the size on that line is an extension, and the line
           ends at the newline whatever is in it. */
        while (r < len && body[r] != '\n') r++;
        r++;
        if (size == 0) return w;
        if (r + size > len) {
            /* The last piece is short: keep what there is rather than
               throwing away a page that is all there but the tail. */
            size = len - r;
            if (size <= 0) return w;
            for (int i = 0; i < size; i++) body[w + i] = body[r + i];
            return w + size;
        }
        for (int i = 0; i < size; i++) body[w + i] = body[r + i];
        w += size;
        r += size;
        while (r < len && (body[r] == '\r' || body[r] == '\n')) r++;
    }
}

/* --- the fetch ------------------------------------------------------------
 *
 * Everything the server says goes into `buf`, and the body is a pointer into
 * it once the headers have been measured off the front. One buffer rather
 * than two because a program here has no allocator, and a second buffer of
 * the same size would be most of what a machine with 64 MiB has spare. */
/* --- keeping the connection ----------------------------------------------
 *
 * Every request used to open a connection, ask, and close it. A page with a
 * dozen pictures on it therefore paid a dozen handshakes, and over https a
 * dozen of the expensive kind; on a machine whose stack holds one
 * connection at a time that is the largest single cost of showing a page.
 *
 * So the connection is kept when the answer said how long it was -- by a
 * length or by chunks -- and the server did not ask for it to be closed.
 * When the answer did not say, the only thing that marks its end is the
 * close, so there is nothing to keep.
 *
 * A kept connection can be closed at the other end at any moment and
 * without warning, which is not a fault but the ordinary way of things. A
 * request that fails on one is therefore tried once more on a new one --
 * but only when nothing came back at all, because a request the server
 * answered and then dropped may have been acted on, and asking again is how
 * somebody orders twice.
 */
static char ka_host[URL_HOST];
static int  ka_port, ka_secure, ka_live;

/* Which socket the kept connection is. It used to be unnecessary: there was
   one socket on the machine and every call meant that one. A number has to
   be carried now, and this file still keeps only one at a time -- what the
   several are for is the browser asking for a page and its pictures at
   once, which is a layer above this one. */
static int  ka_sock = -1;

static inline void web_drop(void) {
    if (ka_live) { disconnect(ka_sock); ka_live = 0; }
    ka_sock = -1;
}

/* A request that is not a page or a form. Everything else this file sends it
   sends without being told how; the few that are different -- an API that
   wants its own type of body, or a header saying which client is asking
   (sites.h) -- set these for the one call and put them back to nothing. */
static const char *web_body_type;      /* nothing: a form */
static const char *web_extra;          /* whole header lines, each ending \r\n */
/* And for a page's own requests (jsnet.h): another method than GET, or POST
   with a body, and a body's length where it is bytes rather than words (a
   NUL in it is not its end). */
static const char *web_method;         /* nothing: GET, or POST with a body */
static int web_body_len = -1;          /* -1: the body is a string, as long as it is */
/* What to ask for, when it is not a page: a picture is asked for as the
   kinds this can decode. Asking for anything let a picture server choose WebP or AVIF,
   which nothing here reads, over the JPEG it would otherwise have sent. */
static const char *web_accept;

/* --- who is asking --------------------------------------------------------
 *
 * Referer, as every browser sends it (W3C Referrer Policy): the address of
 * the document a request is made for, cut down by the policy that document
 * is under. The default, strict-origin-when-cross-origin, sends the whole
 * address (less its fragment and any user name) to the same site, only its
 * origin to another, and nothing from https to http, where it would travel
 * in the clear. A page can ask for less or more by a Referrer-Policy header
 * or a <meta name="referrer">. The browser says which document is asking;
 * an address typed, the start page and the browser's own questions are asked
 * from nowhere and carry none. */
enum { REF_STRICT_CROSS, REF_NONE, REF_NO_DOWNGRADE, REF_SAME_ORIGIN, REF_ORIGIN,
       REF_STRICT_ORIGIN, REF_ORIGIN_CROSS, REF_UNSAFE };
static char web_referrer_from[URL_TEXT];
static int  web_referrer_policy;

/* A policy by the name a header or a meta tag gives it, the last one known
   in a list winning; -1 when none is known, which leaves the policy alone.
   The old meta keywords are the policies they became. */
static inline int web_policy_of(const char *s) {
    static const char *const NAMES[] = { "strict-origin-when-cross-origin", "no-referrer",
        "no-referrer-when-downgrade", "same-origin", "origin", "strict-origin",
        "origin-when-cross-origin", "unsafe-url", "never", "default", "always", 0 };
    static const signed char IS[] = { REF_STRICT_CROSS, REF_NONE, REF_NO_DOWNGRADE, REF_SAME_ORIGIN,
        REF_ORIGIN, REF_STRICT_ORIGIN, REF_ORIGIN_CROSS, REF_UNSAFE, REF_NONE, REF_NO_DOWNGRADE, REF_UNSAFE };
    int found = -1;
    while (s && *s) {
        while (*s == ' ' || *s == ',' || *s == '\t') s++;
        int n = 0;
        while (s[n] && s[n] != ',' && s[n] != ' ' && s[n] != '\t') n++;
        for (int i = 0; NAMES[i]; i++)
            if (w_len(NAMES[i]) == n && w_starts_fold(s, NAMES[i])) found = IS[i];
        s += n;
    }
    return found;
}

/* The Referer a request to u carries, into out: its length, 0 for none. */
static inline int web_referrer_from_url(const url_t *u, char *out, int cap, const char *from, int policy) {
    out[0] = 0;
    int https = w_starts_fold(from, "https://");
    if (!https && !w_starts_fold(from, "http://")) return 0;    /* data:, about:, blob:, nothing */
    /* The address without a user name or a fragment, which are never sent;
       its origin is the scheme and host, a slash after it. */
    char clean[URL_TEXT];
    int n = 0, at = https ? 8 : 7;
    for (int i = 0; i < at; i++) clean[n++] = from[i];
    int auth = at;
    while (from[auth] && from[auth] != '/' && from[auth] != '?' && from[auth] != '#') auth++;
    int host = at;
    for (int i = at; i < auth; i++) if (from[i] == '@') host = i + 1;
    for (int i = host; i < auth && n < (int)sizeof(clean) - 2; i++) clean[n++] = from[i];
    int origin = n;
    if (from[auth] != '/') clean[n++] = '/';
    for (int i = auth; from[i] && from[i] != '#' && n < (int)sizeof(clean) - 1; i++) clean[n++] = from[i];
    clean[n] = 0;
    url_t f;
    if (!url_parse(clean, &f)) return 0;
    int same = f.secure == u->secure && f.port == u->port && w_same_fold(f.host, u->host);
    int down = https && !u->secure;
    int whole;
    switch (policy) {
        case REF_NONE: return 0;
        case REF_NO_DOWNGRADE: if (down) return 0; whole = 1; break;
        case REF_SAME_ORIGIN: if (!same) return 0; whole = 1; break;
        case REF_ORIGIN: whole = 0; break;
        case REF_STRICT_ORIGIN: if (down) return 0; whole = 0; break;
        case REF_ORIGIN_CROSS: whole = same; break;
        case REF_UNSAFE: whole = 1; break;
        default: if (down) return 0; whole = same; break;
    }
    int len = whole ? n : origin + 1;
    if (len > cap - 1) return 0;               /* too long to send whole: nothing rather than part */
    for (int i = 0; i < len; i++) out[i] = clean[i];
    out[len] = 0;
    return len;
}

static inline int web_referrer_for(const url_t *u, char *out, int cap) {
    return web_referrer_from_url(u,out,cap,web_referrer_from,web_referrer_policy);
}

/* Whether whole header lines hold one of a name, whatever its case. */
static inline int wh_has_line(const char *lines, const char *name) {
    int n = w_len(name);
    for (const char *p = lines; p && *p; ) {
        if (w_starts_fold(p, name) && p[n] == ':') return 1;
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return 0;
}

static inline int ka_matches(const url_t *u) {
    return ka_live && u->port == ka_port && u->secure == ka_secure
        && w_same_fold(u->host, ka_host);
}

/* The request's head, from the settings above: its length, or -1 when it
   does not fit. A body means POST unless web_method says otherwise. */
static inline int web_head_from(const url_t *u, const char *body, char *req, int cap,
                                const char *from, int policy) {
    const char *method = web_method ? web_method : body ? "POST" : "GET";
    int blen = body ? (web_body_len >= 0 ? web_body_len : w_len(body)) : 0;
    int n = 0;
    n = wh_add(req, cap, n, method);
    if (n >= 0) n = wh_add(req, cap, n, " ");
    if (n >= 0) n = wh_add(req, cap, n, u->path);
    if (n >= 0) n = wh_add(req, cap, n, " HTTP/1.1\r\nHost: ");
    if (n >= 0) n = wh_add(req, cap, n, u->host);
    /* The port belongs in Host only when it is not the one the scheme
       implies. Sending "Host: www.google.com:443" is legal and a number of
       servers answer it with a redirect to themselves, forever. */
    if (n >= 0 && u->port != (u->secure ? 443 : 80)) {
        n = wh_add(req, cap, n, ":");
        if (n >= 0) n = wh_add_num(req, cap, n, u->port);
    }
    if (n >= 0) n = wh_add(req, cap, n, "\r\nUser-Agent: " WEB_USER_AGENT "\r\n");
    /* What it takes, unless the lines a page set say so themselves. */
    if (!wh_has_line(web_extra, "accept")) {
        if (n >= 0) n = wh_add(req, cap, n, "Accept: ");
        if (n >= 0) n = wh_add(req, cap, n, web_accept ? web_accept : "text/html,text/plain,*/*");
        if (n >= 0) n = wh_add(req, cap, n, "\r\n");
    }
    if (n >= 0) n = wh_add(req, cap, n,
                           "Accept-Encoding: gzip\r\n"
                           "Connection: keep-alive\r\n");

    /* Whatever this site has already said to remember about itself. */
    char cookies[CK_VALUE];
    if (ck_header(u, cookies, sizeof(cookies))) {
        if (n >= 0) n = wh_add(req, cap, n, "Cookie: ");
        if (n >= 0) n = wh_add(req, cap, n, cookies);
        if (n >= 0) n = wh_add(req, cap, n, "\r\n");
    }
    /* And who is asking, as far as the asking page's policy says. */
    char ref[URL_TEXT];
    if (web_referrer_from_url(u,ref,sizeof(ref),from,policy)) {
        if (n >= 0) n = wh_add(req, cap, n, "Referer: ");
        if (n >= 0) n = wh_add(req, cap, n, ref);
        if (n >= 0) n = wh_add(req, cap, n, "\r\n");
    }
    if (web_extra && n >= 0) n = wh_add(req, cap, n, web_extra);
    /* A server is entitled to read exactly this many bytes and not one
       more, so the length has to be the body's and not the buffer's. */
    if (body) {
        /* A type of "" is a body that says nothing of what it is. */
        if (!web_body_type || web_body_type[0]) {
            if (n >= 0) n = wh_add(req, cap, n, "Content-Type: ");
            if (n >= 0) n = wh_add(req, cap, n, web_body_type ? web_body_type
                                                 : "application/x-www-form-urlencoded");
            if (n >= 0) n = wh_add(req, cap, n, "\r\n");
        }
        if (n >= 0) n = wh_add(req, cap, n, "Content-Length: ");
        if (n >= 0) n = wh_add_num(req, cap, n, blen);
        if (n >= 0) n = wh_add(req, cap, n, "\r\n");
    } else if (w_same_fold(method, "POST") || w_same_fold(method, "PUT") || w_same_fold(method, "PATCH")) {
        /* A method that carries a body says when it carries none. */
        if (n >= 0) n = wh_add(req, cap, n, "Content-Length: 0\r\n");
    }
    if (n >= 0) n = wh_add(req, cap, n, "\r\n");
    return n;
}

static inline int web_head_for(const url_t *u, const char *body, char *req, int cap) {
    return web_head_from(u,body,req,cap,web_referrer_from,web_referrer_policy);
}

/* The head and the body after it, in the pieces the socket takes (1400
   bytes; a long path or a form is more). 0, or -1 when a send failed. */
static inline int web_send_all(int sock, const char *req, int n, const char *body, int blen) {
    for (int sent = 0; sent < n; ) {
        int piece = n - sent > 1400 ? 1400 : n - sent;
        if (send(sock, req + sent, piece) < 0) return -1;
        sent += piece;
    }
    for (int bs = 0; body && bs < blen; ) {
        int piece = blen - bs > 1400 ? 1400 : blen - bs;
        if (send(sock, body + bs, piece) < 0) return -1;
        bs += piece;
    }
    return 0;
}

/* Where an answer's head ends and how its body is measured, once the head
   has come: hlen -1 until then. */
typedef struct {
    int hlen, skip, want, chunked;
} web_shape;

/* Looks at what has arrived, buf[0..total), and passes over interim answers
   (103 Early Hints, 100 Continue) that come down the connection ahead of the
   real one and were taken for it, with the real one as its body. 101 is
   not one: it is the connection turning into something else. total may
   shrink. */
static inline void web_shape_of(char *buf, int *total, int head_only, web_shape *s) {
    if (s->hlen >= 0) return;
    s->hlen = wh_split(buf, *total, &s->skip);
    for (int st; s->hlen >= 0 && (st = wh_status(buf, *total)) >= 100 && st < 200 && st != 101; ) {
        int gone = s->hlen + s->skip;
        for (int i = gone; i <= *total; i++) buf[i - gone] = buf[i];
        *total -= gone;
        s->hlen = wh_split(buf, *total, &s->skip);
    }
    if (s->hlen < 0) return;
    char v[64];
    if (wh_header(buf, s->hlen, "transfer-encoding", v, sizeof(v)))
        s->chunked = w_starts_fold(v, "chunked");
    if (!s->chunked && wh_header(buf, s->hlen, "content-length", v, sizeof(v)))
        s->want = wh_number(v);
    /* These have no body whatever the head says (RFC 9112 6.3), and one
       sent without a length was waited on for three quiet reads. */
    int st = wh_status(buf, *total);
    if (st == 204 || st == 304 || head_only) { s->want = 0; s->chunked = 0; }
}

/* Whether the answer has reached the end it said it would: its length, or
   the zero sized last piece of a chunked one. (One with neither ends with
   the connection.) */
static inline int web_shape_done(const char *buf, int total, const web_shape *s) {
    if (s->hlen < 0) return 0;
    if (s->want >= 0) return total - s->hlen - s->skip >= s->want;
    if (!s->chunked) return 0;
    int at = total - 5;
    if (at < s->hlen) at = s->hlen;
    for (int i = at; i + 4 < total + 1 && i + 4 <= total; i++)
        if (buf[i] == '0' && buf[i + 1] == '\r' && buf[i + 2] == '\n'
            && buf[i + 3] == '\r' && buf[i + 4] == '\n') return 1;
    return 0;
}

/* Whether the connection can be kept for the next request: the answer was
   whole, said how long it was, and the server did not ask to close. */
static inline int web_keepable(const char *buf, int whole, const web_shape *s) {
    if (!whole || s->hlen < 0 || (s->want < 0 && !s->chunked)) return 0;
    char conn[32];
    return !wh_header(buf, s->hlen, "connection", conn, sizeof(conn)) || !w_starts_fold(conn, "close");
}

/* The answer read into r, once it is all there: the status, the head, the
   headers this file uses, the cookies, the body with its chunks joined and
   its compression undone. */
static inline int web_read_answer(const url_t *u, char *buf, int cap, int total,
                                  web_shape *s, response_t *r) {
    buf[total < cap ? total : cap - 1] = 0;
    if (total == 0) return WEB_ERR_EMPTY;
    if (s->hlen < 0) s->hlen = wh_split(buf, total, &s->skip);
    if (s->hlen < 0) return WEB_ERR_HEADERS;
    int hlen = s->hlen, skip = s->skip;

    r->status = wh_status(buf, total);
    r->head = buf;
    r->hlen = hlen;

    wh_header(buf, hlen, "location", r->location, sizeof(r->location));
    wh_header(buf, hlen, "content-type", r->ctype, sizeof(r->ctype));
    wh_header(buf, hlen, "referrer-policy", r->refpol, sizeof(r->refpol));
    r->cookie_changed = 0;
    if (r->location[0] && r->status >= 300 && r->status < 400) {
        char before[CK_VALUE], after[CK_VALUE];
        ck_header(u, before, sizeof(before));
        ck_take(u, buf, hlen);
        ck_header(u, after, sizeof(after));
        r->cookie_changed = !w_same(before, after);
    } else ck_take(u, buf, hlen);

    r->body = buf + hlen + skip;
    r->len = total - hlen - skip;
    if (r->len < 0) r->len = 0;

    if (s->chunked) {
        int d = wh_dechunk(r->body, r->len);
        r->len = d > 0 ? d : 0;
    } else if (s->want >= 0 && s->want < r->len) {
        r->len = s->want;                    /* ignore anything after it */
    }
    r->body[r->len] = 0;

    /* Undone after the chunks, because the chunking is how it travelled and
       the compression is what it is. */
    char enc[32];
    if (s->want != 0 && wh_header(buf, hlen, "content-encoding", enc, sizeof(enc))
        && w_starts_fold(enc, "gzip")) {
        int room = cap - (int)(r->body - buf) - 1;
        int cut = 0;
        int got = wh_gunzip(r->body, r->len, room, &cut);
        if (got < 0) return WEB_ERR_ENCODING;
        if (cut) r->truncated = 1;
        r->len = got;
        r->body[r->len] = 0;
    }
    return r->status ? r->status : WEB_ERR_EMPTY;
}

static inline void web_answer_clear(response_t *r, char *buf) {
    r->status = 0;
    r->body = buf;
    r->len = 0;
    r->truncated = 0;
    r->cut = 0;
    r->location[0] = 0;
    r->ctype[0] = 0;
    r->refpol[0] = 0;
    r->head = 0;
    r->hlen = 0;
    r->secure = 0;
    r->how[0] = 0;
}

/* One request. A body means POST: the same head with a method, a length
   and a type on it, and the bytes after the blank line. Nothing else about
   the exchange differs, which is why it is one function and not two. */
static inline int web_fetch_once(const url_t *u, const char *body,
                                 char *buf, int cap, response_t *r) {
    web_answer_clear(r, buf);

    if (ka_matches(u)) {
        /* Already there. A TLS connection kept is a handshake not done. */
        r->secure = u->secure;
        if (u->secure) tls_what(r->how, sizeof(r->how));
    } else if (u->secure) {
        web_drop();
        /* The handshake checks the certificate against u->host, so reaching
           the next line means the bytes after it are going to the site that
           was asked for and not merely to whatever answered. */
        int rc = connect_tls(u->host, u->port);
        if (rc < 0) {
            /* Only a handshake that was actually reached has a reason worth
               reading. Asking TLS why a machine with no address failed gets
               "no error", which is true and useless. */
            if (rc == NET_ERR_TLS) tls_why(r->how, sizeof(r->how));
            return web_err_from(rc);
        }
        ka_sock = rc;
        r->secure = 1;
        tls_what(r->how, sizeof(r->how));
    } else {
        web_drop();
        int rc = connect(u->host, u->port);
        if (rc < 0) return web_err_from(rc);
        ka_sock = rc;
    }

    char req[URL_PATH + URL_HOST + CK_VALUE + URL_TEXT + 4096];
    const char *method = web_method ? web_method : body ? "POST" : "GET";
    int blen = body ? (web_body_len >= 0 ? web_body_len : w_len(body)) : 0;
    int head_only = w_same_fold(method, "HEAD");
    int n = web_head_for(u, body, req, sizeof(req));
    if (n < 0) { web_drop(); return WEB_ERR_SEND; }
    if (web_send_all(ka_sock, req, n, body, blen) < 0) { web_drop(); return WEB_ERR_SEND; }

    int total = 0, quiet = 0, ended = 0;
    web_shape sh = { -1, 0, -1, 0 };

    for (;;) {
        int room = cap - 1 - total;
        if (room <= 0) { r->truncated = 1; break; }
        int piece = room > 32768 ? 32768 : room;

        int got = recv(ka_sock, buf + total, piece);
        if (got == NET_EOF) { ended = 1; break; }
        if (got < 0) break;
        if (got == 0) {
            /* Nothing for a while. Three of those in a row is a server that
               has stopped talking without saying so, which is different from
               one that is merely slow: the first two are waited through. */
            if (++quiet >= 3) break;
            continue;
        }
        quiet = 0;
        total += got;
        buf[total] = 0;
        web_shape_of(buf, &total, head_only, &sh);

        /* Stop as soon as the answer is complete rather than waiting for the
           connection to close. A server that ignores Connection: close would
           otherwise hold this here for the length of three timeouts on every
           single page. */
        if (web_shape_done(buf, total, &sh)) break;
    }

    /* Whether the answer reached the end it said it had: its length, the
       zero sized last piece, or with neither the close. One that stopped
       short -- the server went quiet, or the connection dropped, or the
       buffer was full -- is marked, so the reader can be told, and its
       connection is not kept: the rest of this answer may still be on its way
       down it, and the next request would read it as its own answer. */
    int whole = sh.hlen >= 0 && (sh.want >= 0 || sh.chunked ? web_shape_done(buf, total, &sh) : ended);
    if (!whole && !r->truncated) r->cut = 1;

    /* Kept only when the answer said how long it was. Where it did not,
       the close is the only thing that marks the end and there is nothing
       to keep. */
    if (web_keepable(buf, whole, &sh)) {
        ka_live = 1;
        ka_port = u->port;
        ka_secure = u->secure;
        w_copy(ka_host, sizeof(ka_host), u->host, sizeof(ka_host));
    } else {
        disconnect(ka_sock);
        ka_live = 0;
        ka_sock = -1;
    }

    int rc = web_read_answer(u, buf, cap, total, &sh, r);
    if (rc == WEB_ERR_ENCODING) web_drop();
    return rc;
}

/* And once more on a fresh connection when a kept one had been closed at
   the far end. Only when nothing came back: a request the server answered
   and then dropped may already have been acted on. */
static inline int web_fetch(const url_t *u, const char *body,
                            char *buf, int cap, response_t *r) {
    int reused = ka_matches(u);
    int rc = web_fetch_once(u, body, buf, cap, r);
    if (rc >= 0 || !reused) return rc;
    if (rc != WEB_ERR_SEND && rc != WEB_ERR_EMPTY && rc != WEB_ERR_CONNECT)
        return rc;
    web_drop();
    return web_fetch_once(u, body, buf, cap, r);
}

/* Follows redirects, because a bare fetch lands on "301 moved" for a great
   many perfectly ordinary addresses. Bounded, and a loop is reported rather
   than followed until the machine gives up. */
#define WEB_MAX_HOPS 6

/* A site can establish its session with a redirect to the same address.
   Retry only when the outgoing cookies or the method will actually change.
   A 307/308 must never replay a form back to itself. */
static inline int web_follow(const url_t *u, const response_t *r, const char *method,
                             const char *body, url_t *next) {
    int rc = r->status;
    if (rc != 301 && rc != 302 && rc != 303 && rc != 307 && rc != 308) return 0;
    if (!r->location[0] || !url_join(u, r->location, next)) return 0;
    if (!w_same_fold(next->host, u->host) || !w_same(next->path, u->path)
        || next->port != u->port || next->secure != u->secure) return 1;
    if (body || (method && !w_same_fold(method, "GET") && !w_same_fold(method, "HEAD")))
        return rc == 303 || ((rc == 301 || rc == 302) && (!method || w_same_fold(method, "POST")));
    return r->cookie_changed;
}

static inline int web_send_hops(url_t *u, const char *body, char *buf, int cap,
                                response_t *r) {
    for (int hop = 0; hop < WEB_MAX_HOPS; hop++) {
        int rc = web_fetch(u, body, buf, cap, r);
        if (rc < 0) return rc;
        url_t next;
        if (hop + 1 == WEB_MAX_HOPS || !web_follow(u, r, web_method, body, &next)) return rc;
        url_copy(u, &next);

        /* What a redirect after a form means. 303 says plainly to ask again
           with GET, and 301 and 302 after a POST are treated the same way
           because that is what every browser settled on and what every
           server now expects; 307 and 308 were invented to say keep the
           method, so they do. Sending the form again to wherever it was
           sent is how somebody orders twice. */
        if (body && (rc == 301 || rc == 302 || rc == 303)) body = 0;
        /* And a 303 is a GET whatever was asked, a HEAD apart (Fetch, the
           redirect steps); so is a 301 or 302 after a POST. */
        if (web_method && !w_same_fold(web_method, "HEAD")
            && (rc == 303 || ((rc == 301 || rc == 302) && w_same_fold(web_method, "POST")))) {
            web_method = 0;
            body = 0;
        }
    }
    return r->status;
}

/* --- a file on this machine ------------------------------------------------
 *
 * A url of URL_FILE (web.h) is read here rather than asked of a server:
 * whole, its type from its name, and answered as a server would, 200 or 404.
 * A folder is answered as a page listing what is in it, each a link, as
 * browsers list a folder. Only while web_files_ok, which the browser sets
 * while the page it shows is itself a file: a page off the network asking
 * for a file -- its script's fetch(), an image -- is refused, or it could
 * read this machine's files and send them anywhere. */
static int web_files_ok;

static inline const char *web_file_type(const char *path) {
    static const struct { const char *ext, *type; } T[] = {
        { ".html", "text/html" }, { ".htm", "text/html" }, { ".css", "text/css" },
        { ".js", "text/javascript" }, { ".mjs", "text/javascript" }, { ".json", "application/json" },
        { ".png", "image/png" }, { ".jpg", "image/jpeg" }, { ".jpeg", "image/jpeg" },
        { ".gif", "image/gif" }, { ".webp", "image/webp" }, { ".svg", "image/svg+xml" },
        { ".txt", "text/plain" }, { ".md", "text/plain" }, { ".c", "text/plain" }, { ".h", "text/plain" },
        { ".mp4", "video/mp4" }, { ".m4a", "audio/mp4" }, { ".wav", "audio/wav" },
    };
    int n = 0;
    while (path[n]) n++;
    for (unsigned i = 0; i < sizeof(T) / sizeof(T[0]); i++) {
        int e = 0;
        while (T[i].ext[e]) e++;
        if (n > e && w_starts_fold(path + n - e, T[i].ext)) return T[i].type;
    }
    return "application/octet-stream";
}

static inline int web_file_add(char *buf, int cap, int n, const char *s) {
    while (*s && n < cap - 1) buf[n++] = *s++;
    buf[n] = 0;
    return n;
}

/* A name in a page, with what HTML would read as markup spelled out. */
static inline int web_file_add_name(char *buf, int cap, int n, const char *s) {
    for (; *s && n < cap - 8; s++) {
        if (*s == '&') n = web_file_add(buf, cap, n, "&amp;");
        else if (*s == '<') n = web_file_add(buf, cap, n, "&lt;");
        else if (*s == '"') n = web_file_add(buf, cap, n, "&quot;");
        else buf[n++] = *s;
    }
    buf[n] = 0;
    return n;
}

/* --- a folder, as a page ---------------------------------------------------
 *
 * What is in it, folders first and then files, each by name with case
 * folded, with a file's size and when each was last written, and a link up
 * a folder. Made from a list here rather than from the disk, so a test can
 * hand it one (sitetest). */
#define WEB_FOLDER_MAX 256

typedef struct {
    char name[64];
    u32  size;
    int  is_dir;
    int  has_when;              /* when below is the disk's */
    zelr_times when;
} web_entry;

static inline int web_entry_before(const web_entry *a, const web_entry *b) {
    if (a->is_dir != b->is_dir) return a->is_dir;
    for (int i = 0; ; i++) {
        char x = a->name[i], y = b->name[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y || !x) return x < y;
    }
}

/* "100 bytes", "12 KB", "3.4 MB": a size as a person reads one. */
static inline int web_size_text(char *out, u32 size) {
    char t[24];
    int n = 0;
    u32 whole, tenth = 10;
    const char *unit;
    if (size < 1024) { whole = size; unit = size == 1 ? " byte" : " bytes"; }
    else if (size < 1024 * 1024) { whole = (size + 1023) / 1024; unit = " KB"; }
    else {
        u32 tenths = (u32)(((u64)size * 10 + 1024 * 1024 - 1) / (1024 * 1024));
        whole = tenths / 10;
        tenth = tenths % 10;
        unit = " MB";
    }
    do { t[n++] = (char)('0' + whole % 10); whole /= 10; } while (whole);
    int w = 0;
    while (n) out[w++] = t[--n];
    if (tenth < 10) { out[w++] = '.'; out[w++] = (char)('0' + tenth); }
    for (const char *p = unit; *p; p++) out[w++] = *p;
    out[w] = 0;
    return w;
}

static inline int web_folder_page(char *buf, int cap, const char *path, web_entry *e, int count) {
    static const char *const MONTHS[] = { "January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December" };
    /* An order of indices, not the entries moved: a whole web_entry
       assigned is a memcpy, which ring 3 has not. */
    static int order[WEB_FOLDER_MAX];
    if (count > WEB_FOLDER_MAX) count = WEB_FOLDER_MAX;
    for (int i = 0; i < count; i++) {
        int j = i - 1;
        while (j >= 0 && web_entry_before(&e[i], &e[order[j]])) { order[j + 1] = order[j]; j--; }
        order[j + 1] = i;
    }
    int n = 0;
    n = web_file_add(buf, cap, n, "<!doctype html><title>");
    n = web_file_add_name(buf, cap, n, path);
    n = web_file_add(buf, cap, n, "</title><style>table{border-collapse:collapse}"
                                  "td{padding:3px 22px 3px 0}td.s{text-align:right}td.s,td.w{color:#555}"
                                  "</style><h1>");
    n = web_file_add_name(buf, cap, n, path);
    n = web_file_add(buf, cap, n, "</h1>");
    int len = 0;
    while (path[len]) len++;
    int slash = len && path[len - 1] == '/';
    /* Up a folder, by its whole path: ".." from a path without its last
       slash would be two up. */
    int end = slash ? len - 1 : len;
    if (end > 0) {
        while (end > 0 && path[end - 1] != '/') end--;
        char up[URL_PATH];
        int u = 0;
        for (int i = 0; i < end && u < URL_PATH - 1; i++) up[u++] = path[i];
        up[u] = 0;
        n = web_file_add(buf, cap, n, "<p><a href=\"");
        n = web_file_add_name(buf, cap, n, up);
        n = web_file_add(buf, cap, n, "\">up a folder</a></p>");
    }
    if (!count) return web_file_add(buf, cap, n, "<p>nothing here</p>");
    n = web_file_add(buf, cap, n, "<table>");
    const char *leaf = path;
    for (const char *q = path; *q; q++) if (*q == '/' && q[1]) leaf = q + 1;
    for (int oi = 0; oi < count; oi++) {
        int i = order[oi];
        n = web_file_add(buf, cap, n, "<tr><td><a href=\"");
        if (!slash) {
            /* Relative to the folder, which a path without its last
               slash is not: name the folder again. */
            n = web_file_add_name(buf, cap, n, leaf);
            n = web_file_add(buf, cap, n, "/");
        }
        n = web_file_add_name(buf, cap, n, e[i].name);
        if (e[i].is_dir) n = web_file_add(buf, cap, n, "/");
        n = web_file_add(buf, cap, n, "\">");
        n = web_file_add_name(buf, cap, n, e[i].name);
        if (e[i].is_dir) n = web_file_add(buf, cap, n, "/");
        n = web_file_add(buf, cap, n, "</a></td><td class=\"s\">");
        if (!e[i].is_dir) {
            char st[24];
            web_size_text(st, e[i].size);
            n = web_file_add(buf, cap, n, st);
        }
        n = web_file_add(buf, cap, n, "</td><td class=\"w\">");
        const zelr_times *t = &e[i].when;
        if (e[i].has_when && t->year && t->month >= 1 && t->month <= 12) {
            char w[48];
            int k = 0;
            if (t->day >= 10) w[k++] = (char)('0' + t->day / 10);
            w[k++] = (char)('0' + t->day % 10);
            w[k++] = ' ';
            for (const char *p = MONTHS[t->month - 1]; *p; p++) w[k++] = *p;
            w[k++] = ' ';
            for (int d = 1000, y = t->year; d; d /= 10) w[k++] = (char)('0' + y / d % 10);
            w[k++] = ','; w[k++] = ' ';
            w[k++] = (char)('0' + t->hour / 10); w[k++] = (char)('0' + t->hour % 10);
            w[k++] = ':';
            w[k++] = (char)('0' + t->minute / 10); w[k++] = (char)('0' + t->minute % 10);
            w[k] = 0;
            n = web_file_add(buf, cap, n, w);
        }
        n = web_file_add(buf, cap, n, "</td></tr>");
    }
    return web_file_add(buf, cap, n, "</table>");
}

/* The path as the file system has it: no query, and %XX undone. Its length. */
static inline int web_file_path(const url_t *u, char *path) {
    int p = 0;
    for (const char *s = u->path; *s && *s != '?' && p < URL_PATH - 1; s++) {
        int hi = s[1], lo = hi ? s[2] : 0;
        int h = hi >= '0' && hi <= '9' ? hi - '0' : (hi | 32) >= 'a' && (hi | 32) <= 'f' ? (hi | 32) - 'a' + 10 : -1;
        int l = lo >= '0' && lo <= '9' ? lo - '0' : (lo | 32) >= 'a' && (lo | 32) <= 'f' ? (lo | 32) - 'a' + 10 : -1;
        if (*s == '%' && h >= 0 && l >= 0) { path[p++] = (char)(h * 16 + l); s += 2; }
        else path[p++] = *s;
    }
    path[p] = 0;
    if (!path[0]) { path[0] = '/'; path[1] = 0; p = 1; }
    return p;
}

static inline int web_file(const url_t *u, char *buf, int cap, response_t *r) {
    r->status = 0; r->body = buf; r->len = 0; r->truncated = 0; r->cut = 0;
    r->location[0] = 0; r->refpol[0] = 0; r->head = 0; r->hlen = 0; r->secure = 0; r->how[0] = 0;
    r->ctype[0] = 0;
    if (!web_files_ok) return WEB_ERR_SCHEME;
    if (cap < 2) return WEB_ERR_BUSY;

    char path[URL_PATH];
    int p = web_file_path(u, path);

    zelr_stat st;
    int is_root = path[0] == '/' && !path[1];
    if (!is_root && stat(path, &st) != 0) {
        r->status = 404;
        w_copy(r->ctype, sizeof(r->ctype), "text/html", sizeof(r->ctype));
        r->len = web_file_add(buf, cap, 0, "<title>Not found</title><p>There is no such file here.");
        return 404;
    }
    if (is_root || st.is_dir) {
        static web_entry entries[WEB_FOLDER_MAX];
        int count = 0;
        zelr_stat e;
        for (int i = 0; count < WEB_FOLDER_MAX && readdir(path, i, &e) == 1; i++) {
            web_entry *w = &entries[count++];
            int k = 0;
            for (; e.name[k] && k < (int)sizeof(w->name) - 1; k++) w->name[k] = e.name[k];
            w->name[k] = 0;
            w->size = (u32)e.size;
            w->is_dir = e.is_dir;
            char full[URL_PATH + 64];
            int f = 0;
            for (const char *q = path; *q && f < URL_PATH - 1; q++) full[f++] = *q;
            if (f && full[f - 1] != '/') full[f++] = '/';
            for (const char *q = w->name; *q; q++) full[f++] = *q;
            full[f] = 0;
            w->has_when = file_times(full, &w->when) == 0;
        }
        (void)p;
        int n = web_folder_page(buf, cap, path, entries, count);
        if (n >= cap - 8) r->truncated = 1;
        r->status = 200;
        r->len = n;
        w_copy(r->ctype, sizeof(r->ctype), "text/html", sizeof(r->ctype));
        return 200;
    }
    int want = (int)st.size;
    int got = read_file(path, buf, want < cap - 1 ? want : cap - 1);
    if (got < 0) got = 0;
    buf[got] = 0;
    r->truncated = want > cap - 1;
    r->status = 200;
    r->len = got;
    w_copy(r->ctype, sizeof(r->ctype), web_file_type(path), sizeof(r->ctype));
    return 200;
}

/* The method put back afterwards, since a redirect may have changed it. */
static inline int web_send(url_t *u, const char *body, char *buf, int cap,
                           response_t *r) {
    if (u->secure == URL_FILE) return web_file(u, buf, cap, r);
    const char *method = web_method;
    int rc = web_send_hops(u, body, buf, cap, r);
    web_method = method;
    return rc;
}

static inline int web_get(url_t *u, char *buf, int cap, response_t *r) {
    return web_send(u, 0, buf, cap, r);
}

static inline int web_post(url_t *u, const char *body, char *buf, int cap,
                           response_t *r) {
    return web_send(u, body ? body : "", buf, cap, r);
}

/* --- an answer that comes while the program does other things ------------
 *
 * Everything above waits: the request goes out and the call returns with
 * the whole answer, which is right for the page being loaded and froze the
 * browser for as long as a video's next stretch, or a script's fetch(),
 * took to come. A job is the same exchange taken a step at a time: started
 * (a connection made, or the one it kept reused, and the request sent),
 * then asked on each pass of the program's loop for what has arrived, which
 * never waits (sock_wait 0), until the answer is whole. Redirects are
 * followed as web_send follows them, and a kept connection the far end had
 * closed is tried once more on a new one, when nothing came back.
 *
 * Each job has a connection of its own, kept between its exchanges when the
 * answer allowed it, so a video asking for one stretch after another reuses
 * the one it made. A new one is made without waiting either (connect's
 * CONNECT_NOWAIT, the kernel's task doing the name, TCP and the TLS
 * handshake), and the request goes once sock_state says it is up.
 */
#define WJ_IDLE       0
#define WJ_READING    1
#define WJ_DONE       2
#define WJ_FAILED     3
#define WJ_CONNECTING 4
#define WJ_QUIET   1200                /* ticks without a byte before it gives up, as three quiet reads did */

typedef struct {
    int   sock;                        /* -1: no connection */
    char  host[URL_HOST];              /* what sock is connected to */
    int   port, secure;
    url_t u;                           /* where it asks now, after any redirect */
    char *buf;                         /* the answer as it comes, head and all */
    int   cap, max, total;
    web_shape sh;
    int   head_only, reused, hops, quiet_since, state, err;
    /* What to ask, kept for a retry or a redirect: the caller's strings,
       which must outlive the exchange. */
    const char *method, *body, *type, *extra, *accept;
    /* A delayed connection or redirect still belongs to the original
       document. Reapply its policy to each destination, not the old header. */
    char source[URL_TEXT];
    int policy, stay_on_origin;
    int   blen;
    response_t r;
} web_job;

static inline void web_job_init(web_job *j) {
    for (int i = 0; i < (int)sizeof(*j); i++) ((volatile char *)j)[i] = 0;
    j->sock = -1;
}

static inline void web_job_hangup(web_job *j) {
    if (j->sock >= 0) disconnect(j->sock);
    j->sock = -1;
}

/* Whether the job's connection, if it has one, is to where u is. */
static inline int web_job_at(const web_job *j, const url_t *u) {
    return j->sock >= 0 && j->port == u->port && j->secure == u->secure && w_same_fold(j->host, u->host);
}

/* The request sent on the job's connection, which is up. 0, or a
   WEB_ERR_. */
static inline int web_job_ask(web_job *j) {
    url_t *u = &j->u;
    sock_wait(j->sock, 0);
    /* The settings web_head_for reads, the job's for the moment. */
    const char *m0 = web_method, *t0 = web_body_type, *e0 = web_extra, *a0 = web_accept;
    int b0 = web_body_len;
    web_method = j->method;
    web_body_type = j->type;
    web_extra = j->extra;
    web_accept = j->accept;
    web_body_len = j->body ? j->blen : -1;
    char req[URL_PATH + URL_HOST + CK_VALUE + URL_TEXT + 4096];
    int n = web_head_from(u,j->body,req,sizeof(req),j->source,j->policy);
    web_method = m0;
    web_body_type = t0;
    web_extra = e0;
    web_accept = a0;
    web_body_len = b0;
    if (n < 0) return WEB_ERR_SEND;
    if (web_send_all(j->sock, req, n, j->body, j->body ? j->blen : 0) < 0) { web_job_hangup(j); return WEB_ERR_SEND; }
    j->total = 0;
    j->sh.hlen = -1;
    j->sh.skip = 0;
    j->sh.want = -1;
    j->sh.chunked = 0;
    j->quiet_since = ticks();
    j->state = WJ_READING;
    web_answer_clear(&j->r, j->buf);
    return 0;
}

/* The request sent on the job's connection when it has one to this place;
   otherwise a connection begun, the request to go once it is up
   (web_job_step). 0, or a WEB_ERR_. */
static inline int web_job_send(web_job *j) {
    url_t *u = &j->u;
    j->reused = web_job_at(j, u);
    if (j->reused) return web_job_ask(j);
    web_job_hangup(j);
    int rc = u->secure ? connect_tls_nowait(u->host, u->port) : connect_nowait(u->host, u->port);
    if (rc < 0) return web_err_from(rc);
    j->sock = rc;
    j->port = u->port;
    j->secure = u->secure;
    w_copy(j->host, sizeof(j->host), u->host, sizeof(j->host));
    j->quiet_since = ticks();
    j->state = WJ_CONNECTING;
    web_answer_clear(&j->r, j->buf);
    return 0;
}

/* Sent once more on a new connection when a kept one would not take it. */
static inline int web_job_send_fresh(web_job *j) {
    int rc = web_job_send(j);
    if (rc < 0 && j->reused) {
        web_job_hangup(j);
        rc = web_job_send(j);
    }
    if (rc < 0) { j->state = WJ_FAILED; j->err = rc; }
    return rc;
}

/* An exchange begun: 0, or a WEB_ERR_ when it could not be sent. max is
   the most the answer may take, head and all; the buffer grows to it. */
static inline int web_job_room(web_job *j, int want);

static inline int web_job_start(web_job *j, const url_t *u, const char *method, const char *body, int blen,
                                const char *type, const char *extra, const char *accept, int max,
                                const char *source, int policy) {
    url_copy(&j->u, u);
    w_copy(j->source,sizeof(j->source),source,sizeof(j->source));
    j->policy=policy;
    j->stay_on_origin=0;
    j->method = method && !w_same_fold(method, "GET") ? method : 0;
    j->body = body;
    j->blen = blen;
    j->type = type;
    j->extra = extra;
    j->accept = accept;
    j->head_only = method && w_same_fold(method, "HEAD");
    j->hops = 0;
    j->err = 0;
    j->max = max;
    if (!j->buf) {
        j->cap = max < 65536 ? max : 65536;
        j->buf = (char *)malloc((u64)j->cap);
        if (!j->buf) { j->cap = 0; j->state = WJ_FAILED; j->err = WEB_ERR_BUSY; return WEB_ERR_BUSY; }
    }
    /* A file is read at once and the job is done: nothing to wait for. Room
       for all of it, up to what the caller allows. */
    if (u->secure == URL_FILE) {
        char path[URL_PATH];
        zelr_stat st;
        web_file_path(u, path);
        if (web_files_ok && stat(path, &st) == 0 && !st.is_dir && (int)st.size + 1 > j->cap)
            web_job_room(j, (int)st.size + 1);
        int rc = web_file(&j->u, j->buf, j->cap, &j->r);
        if (rc < 0) { j->state = WJ_FAILED; j->err = rc; return rc; }
        j->state = WJ_DONE;
        return 0;
    }
    return web_job_send_fresh(j);
}

/* Room for at least one more byte and its terminator, the buffer grown
   toward max; 0 when it is as large as it may be. */
static inline int web_job_room(web_job *j, int want) {
    if (j->total + want < j->cap) return 1;
    if (j->cap >= j->max) return 0;
    int ncap = j->cap;
    while (ncap < j->total + want + 1 && ncap < j->max) ncap = ncap * 2 > j->max ? j->max : ncap * 2;
    char *nb = (char *)realloc(j->buf, (u64)ncap);
    if (!nb) return 0;
    j->buf = nb;
    j->cap = ncap;
    return 1;
}

static inline void web_job_gzip_room(web_job *j, int whole) {
    /* Reserve only what a complete gzip member advertises. The trailer
       is a sizing hint, never permission to grow past the job limit.
       The inflater still checks every write and reports short output. */
    char enc[32];
    if (j->sh.hlen >= 0 && j->sh.want != 0 &&
        wh_header(j->buf, j->sh.hlen, "content-encoding", enc, sizeof(enc))
        && w_starts_fold(enc, "gzip")) {
        int off = j->sh.hlen + j->sh.skip;
        int n = j->total - off;
        if (j->sh.chunked) {
            int d = wh_dechunk(j->buf + off, n);
            if (d >= 0) {
                j->sh.chunked = 0;
                j->total = off + d;
                n = d;
            }
        } else if (j->sh.want >= 0 && j->sh.want < n) n = j->sh.want;
        int need = j->max;
        if (whole && n >= 18 && !j->sh.chunked) {
            const u8 *p = (const u8 *)j->buf + off + n - 4;
            u32 size = p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
            if (size < (u32)(j->max - off)) need = off + (int)size;
        }
        if (need > j->total) web_job_room(j, need - j->total);
    }
}

/* What has arrived, taken without waiting: 0 while the answer is still
   coming, 1 once it is whole (in j->r, good until the job's next exchange),
   or a WEB_ERR_. */
static inline int web_job_step(web_job *j) {
    if (j->state == WJ_DONE) return 1;
    if (j->state == WJ_CONNECTING) {
        int st = sock_state(j->sock);
        if (st == 0 && ticks() - j->quiet_since < WJ_QUIET) return 0;
        if (st <= 0) {
            web_job_hangup(j);
            j->state = WJ_FAILED;
            j->err = st < 0 ? web_err_from(st) : WEB_ERR_CONNECT;
            return j->err;
        }
        int rc = web_job_ask(j);
        if (rc < 0) { j->state = WJ_FAILED; j->err = rc; }
        return rc < 0 ? rc : 0;
    }
    if (j->state != WJ_READING) return j->err ? j->err : WEB_ERR_EMPTY;
    int ended = 0, broken = 0, done = 0;
    /* At most a couple of megabytes a pass, so a fast answer does not hold
       the program's loop either. */
    for (int round = 0; round < 64; round++) {
        if (!web_job_room(j, 2)) { j->r.truncated = 1; done = 1; break; }
        int room = j->cap - 1 - j->total;
        int got = recv(j->sock, j->buf + j->total, room > 32768 ? 32768 : room);
        if (got == NET_EOF) { ended = 1; break; }
        if (got < 0) { broken = 1; break; }
        if (got == 0) break;
        j->quiet_since = ticks();
        j->total += got;
        j->buf[j->total] = 0;
        web_shape_of(j->buf, &j->total, j->head_only, &j->sh);
        if (web_shape_done(j->buf, j->total, &j->sh)) { done = 1; break; }
    }
    if (!done && !ended && !broken && ticks() - j->quiet_since < WJ_QUIET) return 0;

    /* Nothing at all on a connection that was kept: closed at the far end
       before it read the request, and not acted on. Once more, afresh. */
    if (j->total == 0 && j->reused && (ended || broken)) {
        web_job_hangup(j);
        return web_job_send_fresh(j) < 0 ? j->err : 0;
    }

    int whole = j->sh.hlen >= 0 && (j->sh.want >= 0 || j->sh.chunked ? web_shape_done(j->buf, j->total, &j->sh) : ended);
    if (!whole && !j->r.truncated) j->r.cut = 1;
    if (!web_keepable(j->buf, whole, &j->sh)) web_job_hangup(j);
    web_job_gzip_room(j, whole);
    j->r.secure = j->u.secure;
    int rc = web_read_answer(&j->u, j->buf, j->cap, j->total, &j->sh, &j->r);
    if (rc < 0) {
        web_job_hangup(j);
        j->state = WJ_FAILED;
        j->err = rc;
        return rc;
    }

    /* Redirects, as web_send_hops follows them. */
    url_t next;
    if (j->hops < WEB_MAX_HOPS - 1 && web_follow(&j->u, &j->r, j->method, j->body, &next)) {
        /* A child resource may only use its own origin. Check before
           opening the next connection, even on an intermediate redirect. */
        if (j->stay_on_origin && (j->u.secure!=next.secure || j->u.port!=next.port ||
                                  !w_same_fold(j->u.host,next.host))) {
            web_job_hangup(j);
            j->state=WJ_FAILED;
            j->err=WEB_ERR_SCHEME;
            return j->err;
        }
        url_copy(&j->u, &next);
        j->hops++;
        if (j->body && (rc == 301 || rc == 302 || rc == 303)) j->body = 0;
        if (j->method && !w_same_fold(j->method, "HEAD")
            && (rc == 303 || ((rc == 301 || rc == 302) && w_same_fold(j->method, "POST")))) {
            j->method = 0;
            j->body = 0;
        }
        return web_job_send_fresh(j) < 0 ? j->err : 0;
    }
    j->state = WJ_DONE;
    return 1;
}

/* Done with: the connection hung up unless it finished whole and keepable
   (then kept for the next start), the buffer kept. */
static inline void web_job_stop(web_job *j) {
    if (j->state == WJ_READING || j->state == WJ_CONNECTING) web_job_hangup(j);
    j->state = WJ_IDLE;
}

static inline void web_job_free(web_job *j) {
    web_job_hangup(j);
    if (j->buf) free(j->buf);
    j->buf = 0;
    j->cap = 0;
    j->state = WJ_IDLE;
}
