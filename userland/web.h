/* URLs, and getting what is at one.
 *
 * Separate from the browser's window so that the part which talks to a
 * server can be reasoned about on its own: everything here is bytes in and
 * bytes out, with no screen anywhere in it.
 */
#pragma once
#include "zelr.h"

#define URL_HOST 128
/* Includes the query. Refuse an overlong request target instead of
   silently sending a different address to the server. */
#define URL_PATH 4096
#define URL_TEXT (URL_HOST + URL_PATH + 24)

/* What this browser calls itself: in every request it makes (fetch.h) and
   to every page that asks (jsdom.h, navigator.userAgent). One name in one
   place, so that what a page is told and what a server is sent cannot come
   apart; a browser that says one thing to the server and another to the
   page's script is dressing up as something, which this does not. */
#define WEB_USER_AGENT "zelr"

typedef struct {
    char host[URL_HOST];
    char path[URL_PATH];
    int  port;
    int  secure;              /* https, so the connection is a TLS one; or URL_FILE */
} url_t;

/* A file on this machine, "file:///home/site/index.html": host "file", port
   0, the path the file's. Reached only by an address typed or handed to the
   browser, or from a page that is itself a file: url_join refuses the scheme
   to a page from the network, and fetch.h reads one only while the page
   shown is a file (web_files_ok). */
#define URL_FILE 2

/* --- small string helpers -------------------------------------------------
 *
 * Written out rather than pulled in, because the ones in the system header
 * are for paths and filenames and these are for a protocol: what matters
 * here is that they never write past the end of a fixed buffer and never
 * leave a string unterminated, and both of those are easier to see in four
 * lines than to look up. */

static inline int w_hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* %xx undone, and + as a space when it is a query's. */
static inline int w_unescape(const char *in, int n, char *out, int cap, int plus) {
    int o = 0;
    for (int i = 0; i < n && in[i] && o < cap - 1; i++) {
        if (plus && in[i] == '+') { out[o++] = ' '; continue; }
        if (in[i] == '%' && i + 2 < n && w_hexval(in[i + 1]) >= 0 && w_hexval(in[i + 2]) >= 0) {
            out[o++] = (char)(w_hexval(in[i + 1]) * 16 + w_hexval(in[i + 2]));
            i += 2;
            continue;
        }
        out[o++] = in[i];
    }
    out[o] = 0;
    return o;
}

static inline int w_len(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

static inline void w_copy(char *dst, int cap, const char *src, int n) {
    int i = 0;
    for (; i < n && i < cap - 1 && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
}

static inline int w_same(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return *a == *b;
}

static inline char w_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

/* Case insensitive, because a header name is and a scheme is. */
static inline int w_same_fold(const char *a, const char *b) {
    while (*a && *b && w_lower(*a) == w_lower(*b)) { a++; b++; }
    return *a == *b;
}

static inline int w_starts_fold(const char *s, const char *prefix) {
    for (int i = 0; prefix[i]; i++)
        if (w_lower(s[i]) != w_lower(prefix[i])) return 0;
    return 1;
}

/* A url copied a field at a time.
 *
 * A struct assignment of this size becomes a call to memcpy, and there is no
 * library here to have one in: the inline one in the system header is not a
 * symbol the linker can reach. Every copy of one of these goes through here
 * for that reason and no other. */
static inline void url_copy(url_t *dst, const url_t *src) {
    w_copy(dst->host, URL_HOST, src->host, URL_HOST);
    w_copy(dst->path, URL_PATH, src->path, URL_PATH);
    dst->port = src->port;
    dst->secure = src->secure;
}

/* --- urls ---------------------------------------------------------------- */

/* Puts a url back together as text, which is what goes in the address bar
   and in the history. The port is left off when it is the one the scheme
   implies, because a bar that says :80 after every address is noise. */
static inline void url_text(const url_t *u, char *out, int cap) {
    int n = 0;
    if (u->secure == URL_FILE) {
        for (const char *p = "file://"; *p && n < cap - 1; p++) out[n++] = *p;
        for (const char *p = u->path; *p && n < cap - 1; p++) out[n++] = *p;
        out[n] = 0;
        return;
    }
    const char *scheme = u->secure ? "https://" : "http://";
    for (const char *p = scheme; *p && n < cap - 1; p++) out[n++] = *p;
    for (const char *p = u->host; *p && n < cap - 1; p++) out[n++] = *p;
    if (u->port != (u->secure ? 443 : 80) && n < cap - 8) {
        out[n++] = ':';
        char d[8];
        int k = 0, v = u->port;
        if (!v) d[k++] = '0';
        while (v) { d[k++] = (char)('0' + v % 10); v /= 10; }
        while (k && n < cap - 1) out[n++] = d[--k];
    }
    for (const char *p = u->path; *p && n < cap - 1; p++) out[n++] = *p;
    out[n] = 0;
}

/* Takes an address the way a person types one. A missing path is the root,
   and anything after a # is for finding a place on the page rather than for
   the server, so it never goes in the request.
 *
   A bare name is https. It used to be http, for the honest reason that http
   was the only thing here that worked. Now that both do, guessing the
   unencrypted one would mean a typed address went out in the clear and got
   redirected, and the first request, the one carrying the address, would
   already have been readable by then. A site that only does http is still
   reachable by saying so. */
/* Whether what somebody typed is an address at all.
 *
 * A browser's address bar takes two completely different things and has to
 * tell them apart with no more to go on than the characters: "example.com"
 * is somewhere to go, "operating system" is something to look for. Getting
 * it wrong in one direction asks a search engine about a website; getting
 * it wrong in the other asks DNS about a sentence.
 *
 * The rule here is the one every browser settled on, in the order it
 * matters:
 *
 *   it says its own scheme                     -> an address
 *   it has a space in it                       -> a search
 *   it starts with a slash, or is localhost    -> an address
 *   it has a dot with something after it       -> an address
 *   anything else                              -> a search
 *
 * So "zelr" is a search and "zelr.com" is a site, which is what somebody
 * typing either one meant.
 */
static inline int url_looks_like_address(const char *in) {
    while (*in == ' ') in++;
    if (!*in) return 0;

    if (w_starts_fold(in, "http://") || w_starts_fold(in, "https://")
        || w_starts_fold(in, "//") || w_starts_fold(in, "file://"))
        return 1;

    for (const char *p = in; *p; p++)
        if (*p == ' ' || *p == '	') return 0;

    if (*in == '/') return 1;
    if (w_starts_fold(in, "localhost")) return 1;

    /* A dot with a name on each side of it. A trailing dot is somebody
       typing a sentence and stopping, not a host. */
    const char *dot = 0;
    for (const char *p = in; *p && *p != '/' && *p != '?' && *p != '#'; p++)
        if (*p == '.') dot = p;
    if (!dot || dot == in) return 0;
    char after = dot[1];
    return (after >= 'a' && after <= 'z') || (after >= 'A' && after <= 'Z')
        || (after >= '0' && after <= '9');
}

/* A query, escaped so it survives being a path.
 *
 * Everything that is not plainly safe becomes a percent and two digits.
 * A space could be a plus, which is shorter and is what a form sends, and
 * %20 is right in both places -- so one rule rather than two. */
static inline void url_escape(const char *in, char *out, int cap) {
    static const char HEX[] = "0123456789ABCDEF";
    int w = 0;
    for (const char *p = in; *p && w < cap - 4; p++) {
        unsigned char c = (unsigned char)*p;
        int plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                 || (c >= '0' && c <= '9')
                 || c == '-' || c == '_' || c == '.' || c == '~';
        if (plain) { out[w++] = (char)c; continue; }
        out[w++] = '%';
        out[w++] = HEX[c >> 4];
        out[w++] = HEX[c & 15];
    }
    out[w] = 0;
}

static inline int url_parse(const char *in, url_t *out) {
    while (*in == ' ') in++;

    if (w_starts_fold(in, "file://")) {
        in += 7;
        out->secure = URL_FILE;
        out->host[0] = 'f'; out->host[1] = 'i'; out->host[2] = 'l'; out->host[3] = 'e'; out->host[4] = 0;
        out->port = 0;
        int n = 0;
        if (*in != '/') out->path[n++] = '/';
        while (*in && *in != '#' && n < URL_PATH - 1) out->path[n++] = *in++;
        out->path[n] = 0;
        return !*in || *in == '#';
    }

    out->secure = 1;
    if (w_starts_fold(in, "https://")) in += 8;
    else if (w_starts_fold(in, "http://")) { out->secure = 0; in += 7; }
    else if (w_starts_fold(in, "//")) in += 2;

    int n = 0;
    while (*in && *in != '/' && *in != '?' && *in != '#') {
        if (n >= URL_HOST - 1) return 0;
        out->host[n++] = *in;
        in++;
    }
    out->host[n] = 0;
    if (!out->host[0]) return 0;

    /* A port on the end of the name. Split here rather than in the caller,
       because every user of a host name wants it without one. */
    out->port = out->secure ? 443 : 80;
    for (int i = 0; out->host[i]; i++) {
        if (out->host[i] != ':') continue;
        int v = 0;
        for (int j = i + 1; out->host[j]; j++) {
            if (out->host[j] < '0' || out->host[j] > '9') { v = 0; break; }
            v = v * 10 + (out->host[j] - '0');
        }
        if (v > 0 && v < 65536) out->port = v;
        out->host[i] = 0;
        break;
    }

    n = 0;
    if (*in != '/') out->path[n++] = '/';
    while (*in && *in != '#') {
        if (n >= URL_PATH - 1) return 0;
        out->path[n++] = *in;
        in++;
    }
    if (!n) out->path[n++] = '/';
    out->path[n] = 0;
    return 1;
}

/* Where a link on a page points.
 *
 * Most links on most pages are relative, so this is the routine that decides
 * whether a browser can follow anything at all. The cases are the ones the
 * web actually uses: a whole address, a scheme relative //host/path, a root
 * relative /path, a fragment that stays where it is, and a plain name that
 * replaces the last piece of the current path. */
static inline int url_join(const url_t *base, const char *href, url_t *out) {
    while (*href == ' ') href++;
    if (!*href || *href == '#') { url_copy(out, base); return 1; }

    if (w_starts_fold(href, "http://") || w_starts_fold(href, "https://"))
        return url_parse(href, out);

    /* A file only from a file: a page off the network that could name one
       could have it read and sent on. */
    if (w_starts_fold(href, "file:"))
        return base->secure == URL_FILE ? url_parse(href, out) : 0;

    /* A scheme relative link keeps the scheme of the page it is on, which is
       the entire reason for writing one. Parsing it on its own would apply
       the rule for something a person typed and could quietly take an
       encrypted page's links down to http. */
    if (w_starts_fold(href, "//")) {
        int stated = 0;
        for (const char *p = href + 2; *p && *p != '/' && *p != '?' && *p != '#'; p++)
            if (*p == ':') { stated = 1; break; }
        if (!url_parse(href, out)) return 0;
        out->secure = base->secure == URL_FILE ? 1 : base->secure;
        /* A port written in the link is the port. Only the one url_parse
           guessed from a scheme that was not there gets corrected. */
        if (!stated) out->port = out->secure ? 443 : 80;
        return 1;
    }

    /* Anything with a scheme this cannot speak is not a page to go to. */
    for (int i = 0; i < 12 && href[i] && href[i] != '/' && href[i] != '?' && href[i] != '#'; i++) {
        if (href[i] != ':') continue;
        return 0;
    }

    url_copy(out, base);

    if (href[0] == '/') {
        int n = 0;
        while (href[n] && href[n] != '#' && n < URL_PATH - 1) {
            out->path[n] = href[n];
            n++;
        }
        out->path[n] = 0;
        return !href[n] || href[n] == '#';
    }

    /* A slash in the old query says nothing about the directory. A link
       like ?page=2 keeps the whole path and replaces just that query. */
    int cut = 0, end = 0;
    while (out->path[end] && out->path[end] != '?') {
        if (out->path[end] == '/') cut = end + 1;
        end++;
    }
    if (*href == '?') {
        while (*href && *href != '#' && end < URL_PATH - 1) out->path[end++] = *href++;
        out->path[end] = 0;
        return !*href || *href == '#';
    }

    char joined[URL_PATH];
    int n = 0;
    for (int i = 0; i < cut && n < URL_PATH - 1; i++) joined[n++] = out->path[i];
    while (*href && *href != '?' && *href != '#' && n < URL_PATH - 1)
        joined[n++] = *href++;
    if (*href && *href != '?' && *href != '#') return 0;
    joined[n] = 0;

    /* Fold away . and .. so that a link three directories up does not end up
       as a path with ../../.. written in it, which no server will match. */
    char clean[URL_PATH];
    int c = 0;
    int i = 0;
    while (joined[i]) {
        if (joined[i] == '/') {
            if (joined[i + 1] == '.' && !joined[i + 2]) { clean[c++] = '/'; break; }
            if (joined[i + 1] == '.' && joined[i + 2] == '/') { i += 2; continue; }
            if (joined[i + 1] == '.' && joined[i + 2] == '.'
                && (joined[i + 3] == '/' || !joined[i + 3])) {
                while (c > 0 && clean[c - 1] != '/') c--;
                if (c > 0) c--;                 /* and the slash before it */
                i += 3;
                if (!joined[i]) { clean[c++] = '/'; break; }
                continue;
            }
        }
        if (c < URL_PATH - 1) clean[c++] = joined[i];
        i++;
    }
    /* A query can itself contain a URL. Leave its dots and slashes alone. */
    if (*href == '?')
        while (*href && *href != '#' && c < URL_PATH - 1) clean[c++] = *href++;
    if (*href && *href != '#') return 0;
    clean[c] = 0;
    w_copy(out->path, URL_PATH, clean[0] ? clean : "/", URL_PATH);
    return 1;
}
