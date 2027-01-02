/* The document, and what a script can do to it — with no screen involved.
 *
 * All of this used to be checked by driving the browser, taking a picture of
 * the screen and counting pixels of a particular colour. That works, and it
 * is the only way to know the page was really drawn, and it costs four
 * minutes and a virtual machine with a display. Most of what it was asking
 * has nothing to do with the screen: whether an element can be found by its
 * id, whether writing to one changes the document, whether a script that
 * sets a class ends up with that class on that element.
 *
 * So those are asked here, in a program that prints lines and exits, and the
 * picture is left to ask the one question only a picture can: did it reach
 * the glass.
 */
#include "zelr.h"
#include "alloc.h"
#include "dom.h"
#include "css.h"
#include "fetch.h"
#include "jsdom.h"
#include "png.h"
#include "mediadata.h"

static int failed;

static void ok(const char *what, int cond) {
    puts(cond ? "  PASS  " : "  FAIL  ");
    puts(what);
    putc('\n');
    if (!cond) failed++;
}

static void oks(const char *what, const char *got, const char *want) {
    /* An attribute that is not there is nothing, and a check that met one
       took the whole program down instead of failing. */
    if (!got) got = "(nothing)";
    int same = 1;
    for (int i = 0;; i++) {
        if (got[i] != want[i]) { same = 0; break; }
        if (!got[i]) break;
    }
    puts(same ? "  PASS  " : "  FAIL  ");
    puts(what);
    if (!same) { puts("  got: "); puts(got); puts("  wanted: "); puts(want); }
    putc('\n');
    if (!same) failed++;
}

static ddoc page;

/* Somewhere for a selector handed to querySelector to be parsed. The browser
   lends its own; this lends one of its own so the tests can ask. */
static csheet qsheet;
static char text[512];

static void load(const char *html) {
    int n = 0;
    while (html[n]) n++;
    dom_parse(&page, html, n);
}

static const char *content_of(int el) {
    dom_text_content(&page, el, text, (int)sizeof(text));
    return text;
}

/* A subtree as its tag names and words, for comparing trees:
   x(h1(slot(span("T"))) p("body")). Space-only text is left out. */
static char shape[1024];

static int shape_put(int at, const char *t) {
    while (*t && at < (int)sizeof(shape) - 1) shape[at++] = *t++;
    shape[at] = 0;
    return at;
}

static int shape_of(const ddoc *d, int el, int at) {
    const dnode *n = &d->nodes[el];
    if (n->kind == DN_TEXT) {
        const char *t = n->text >= 0 ? d->arena + n->text : "";
        int words = 0;
        for (const char *q = t; *q; q++) if (*q != ' ' && *q != '\n' && *q != '\t') words = 1;
        if (!words) return at;
        at = shape_put(at, "\"");
        at = shape_put(at, t);
        return shape_put(at, "\"");
    }
    if (n->kind != DN_ELEMENT) return at;
    at = shape_put(at, dom_tag_name(d, el));
    if (n->first < 0) return at;
    at = shape_put(at, "(");
    int first = 1;
    for (int c = n->first; c >= 0; c = d->nodes[c].next) {
        int was = at;
        if (!first) at = shape_put(at, " ");
        int now = shape_of(d, c, at);
        if (now == at) at = was;                    /* it left nothing */
        else { at = now; first = 0; }
    }
    return shape_put(at, ")");
}

static int same_text(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static const char *shape_text(const ddoc *d, int el) {
    shape[0] = 0;
    if (el >= 0) shape_of(d, el, 0);
    return shape;
}

/* What the layout drew at a point, for elementFromPoint: here whatever node
   a check puts in point_node. */
static int point_node = -1;
static int point_at(int x, int y) { (void)x; (void)y; return point_node; }

/* The page as it is drawn, with the shadow trees its scripts attached in
   place (dom.h, dom_flat), each scoped as "t" and its number. */
static ddoc flat;

static int flatten_page(void) {
    static int hosts[64], roots[64];
    static char scopes[64][DOM_SCOPE];
    int n = 0, h, r;
    for (int i = 0; n < 64 && jsdom_shadow(i, &h, &r); i++) {
        hosts[n] = h;
        roots[n] = r;
        scopes[n][0] = 't';
        scopes[n][1] = (char)('0' + n % 10);
        scopes[n][2] = 0;
        n++;
    }
    return dom_flat(&flat, &page, hosts, roots, (const char (*)[DOM_SCOPE])scopes, n);
}

/* What jsdom_run used to be: open a world, run what is in the page, and say
   whether anything changed. The browser does these three separately now
   because it keeps the world afterwards, and so does everything below here
   that clicks on something. */
/* The page's clock (js.h, time_cap) for the next run_scripts, when a check
   sets one: -1 leaves the context's own. */
static int script_time_cap = -1;

static int run_scripts(ddoc *d, char *err, int errcap, int *changed) {
    if (changed) *changed = 0;
    if (err && errcap) err[0] = 0;
    if (!jsdom_open(d, &qsheet)) return 0;
    if (script_time_cap >= 0) jd_J.time_cap = script_time_cap;
    int ran = jsdom_scripts(err, errcap);
    jsdom_loaded();
    if (changed) *changed = jsdom_changed();
    return ran;
}

/* Runs whatever timers are due until enough of them have, or until the clock
   says it is not going to happen.
 *
 * Polled against the clock rather than written as sleep-then-check, because
 * a sleep that returns without sleeping is something this kernel does when
 * nothing else is ready to run -- and a timer test built on one reports a
 * working timer as broken, which is how the first version of this read. */
static int pump_until(int want, int ms) {
    int ran = 0;
    int until = ticks() + (ms * 100 + 999) / 1000;
    while (ran < want && ticks() - until < 0) ran += jsdom_timers();
    return ran;
}

/* A page run, and what its scripts left in the title -- or, when one of
   them stopped, what stopped it, so a failure says why rather than showing
   the title it never got to write. */
static char said[256];

/* Where want first comes in s, or 0. */
static const char *find_in(const char *s, const char *want) {
    for (; s && *s; s++) {
        int k = 0;
        while (want[k] && s[k] == want[k]) k++;
        if (!want[k]) return s;
    }
    return 0;
}

static const char *titled(const char *html) {
    load(html);
    char err[128];
    run_scripts(&page, err, (int)sizeof(err), 0);
    const char *t = page.title >= 0 ? page.arena + page.title : "";
    const char *from = err[0] ? err : t;
    int i = 0;
    for (; from[i] && i < (int)sizeof(said) - 1; i++) said[i] = from[i];
    said[i] = 0;
    return said;
}

/* Scripts from a src, for the checks that insert one: whatever address is
   asked for, the text it names after "#". */
static int fake_script(const char *src, const char **out) {
    for (const char *p = src; *p; p++)
        if (*p == '#') { *out = p + 1; int n = 0; while (p[1 + n]) n++; return n; }
    return 0;
}

/* The browser's asks, stood in for: a script's file answered after as many
   passes as its name says (slow.js three, any other one), missing.js refused
   at once, and the names asked for, in order, into ask_order. At most
   ask_budget are started a pass (the caller sets it before each one); past
   that every way out is busy. A request (fetch) is answered "ok" the pass
   after it starts. */
static char ask_order[256];
static int  ask_budget = 100;
static struct { int used, left; const char *text; } ask_slot[8];

static void ask_note(const char *url) {
    const char *name = url;
    for (const char *p = url; *p; p++) if (*p == '/') name = p + 1;
    int w = 0;
    while (ask_order[w]) w++;
    if (w) ask_order[w++] = ' ';
    for (const char *p = name; *p && w < (int)sizeof(ask_order) - 1; p++) ask_order[w++] = *p;
    ask_order[w] = 0;
}

static int ask_take(const char *url, int left, const char *text) {
    if (ask_budget <= 0) return -1;
    for (int i = 0; i < 8; i++) {
        if (ask_slot[i].used) continue;
        ask_budget--;
        ask_note(url);
        ask_slot[i].used = 1;
        ask_slot[i].left = left;
        ask_slot[i].text = text;
        return i;
    }
    return -1;
}

static int defer_slow_script(const char *src) {
    return src && find_in(src, "slow.js");
}

static int fake_sask_start(const char *src) {
    if (find_in(src, "missing")) { ask_note(src); return -2; }
    if (find_in(src, "slow.js")) return ask_take(src, 3, "order.push('slow ran');");
    if (find_in(src, "fast.js")) return ask_take(src, 1, "order.push('fast ran');");
    return ask_take(src, 1, ";");
}

static int fake_sask_poll(int id, const char **text) {
    if (id < 0 || id >= 8 || !ask_slot[id].used) return -1;
    if (--ask_slot[id].left > 0) return 0;
    *text = ask_slot[id].text;
    int n = 0;
    while (ask_slot[id].text[n]) n++;
    return n;
}

static void fake_ask_end(int id) {
    if (id >= 0 && id < 8) ask_slot[id].used = 0;
}

static int fake_ask_start(const char *method, const char *url, const char *body, int blen,
                          const char *type, const char *headers, int max) {
    (void)method; (void)body; (void)blen; (void)type; (void)headers; (void)max;
    return ask_take(url, 1, "ok");
}

static int frame_attempts;
static int fake_frame_capacity(jframe *f,const char *url,int kind,int node,int max) {
    (void)f; (void)url; (void)kind; (void)node; (void)max;
    /* Two passes with no free slot, then a permanent network error. */
    return ++frame_attempts<3 ? -1 : -2;
}

/* The first reply is an ordinary frame. Its three nested resources
   include a refusal and a final URL on a different origin. */
static const char *const nested_urls[]={
    "https://host.test/docs/outer.htm","https://host.test/docs/part.htm",
    "https://host.test/docs/deny.htm","https://host.test/docs/jump.htm",
    "https://host.test/docs/last.htm"
};
static int nested_asked[5],nested_unexpected;
static int fake_nested_start(jframe *f,const char *url,int kind,int node,int max) {
    (void)f; (void)node;
    for (int i=0;i<5;i++) if (w_same(url,nested_urls[i])) {
        if (kind!=(i ? JF_NESTED : 0) || (i && max!=JF_NESTED_BYTES)) nested_unexpected++;
        nested_asked[i]++;
        return i;
    }
    nested_unexpected++;
    return -2;
}

static int fake_nested_poll(int id,jd_reply *out) {
    if (id<0 || id>4) return -1;
    const char *outer="<body><iframe id=a src='part.htm'></iframe><iframe id=b src='deny.htm'></iframe>"
        "<iframe id=c src='jump.htm'></iframe><iframe srcdoc='' src='fallback.htm'></iframe>"
        "<iframe src='https://elsewhere.test/foreign.htm'></iframe><iframe sandbox src='bar.htm'></iframe>"
        "<script>var n=0;document.getElementById('a').onload=function(){"
        "if(++n===1)this.src='last.htm';else parent.postMessage('updated','*')}</script>";
    out->status=200;
    out->url=id==3 ? "https://elsewhere.test/jump.htm" : nested_urls[id];
    out->type="text/html";
    out->head=id==2 ? "HTTP/1.1 200 OK\r\nX-Frame-Options: DENY\r\n\r\n" : "HTTP/1.1 200 OK\r\n\r\n";
    out->hlen=w_len(out->head);
    out->body=!id ? outer : id==4 ? "last chapter" : "first chapter";
    out->len=w_len(out->body);
    return 1;
}

static int fake_ask_poll(int id, jd_reply *out) {
    if (id < 0 || id >= 8 || !ask_slot[id].used) return -1;
    if (--ask_slot[id].left > 0) return 0;
    out->status = 200;
    out->body = ask_slot[id].text;
    out->len = 2;
    out->type = "text/plain";
    out->url = "";
    return 1;
}

/* Module files, answered by their whole address. */
static const char *const MODFILES[][2] = {
    { "https://site.test/m.js", "export default 'D'; export const a = 1; export let b = 2;" },
    { "https://site.test/live.js", "export let n = 1; export function bump() { n++; }" },
    { "https://site.test/re.js", "export * from './m.js'; export { a as z } from './m.js';" },
    { "https://site.test/meta.js", "export const url = import.meta.url; export const next = import.meta.resolve('./m.js');" },
    { "https://site.test/dir/x.js", "export default 'X';" },
    { "https://site.test/order.js", "import './order2.js'; window.order = (window.order || '') + '1';" },
    { "https://site.test/order2.js", "window.order = (window.order || '') + '2';" },
    { "https://site.test/tla.js", "export let v = 1; await Promise.resolve(); v = 2;" },
    { "https://site.test/tlauser.js", "import { v } from './tla.js'; export const seen = v;" },
    { "https://site.test/tla2.js", "export let v = 'early'; await Promise.resolve(); await null; v = 'late';" },
    { "https://site.test/tlabad.js", "await null; throw new Error('late');" },
    { "https://site.test/throws.js", "throw new Error('boom');" },
    { "https://site.test/tla3.js", "export let v = 'early'; await new Promise(function (r) { setTimeout(r, 0); }); v = 'late';" },
    { "https://site.test/tla3user.js", "import { v } from './tla3.js'; window.seen3 = v;" },
    { "https://site.test/tlabad3.js", "await new Promise(function (r) { setTimeout(r, 0); }); throw new Error('later');" },
    { "https://site.test/sub/based.js", "export default 'based';" },
    { 0, 0 },
};

/* A module importing 300 others, each its number, and those 300: more than
   the 256 a page used to have room for. */
static char many_text[300 * 40];
static char many_one[48];

static int fake_modules(const char *src, const char **out) {
    if (w_same(src, "https://site.test/slow.js")) {
        sleep_ms(2000);
        *out = "export const x = 'came';";
        return 24;
    }
    if (w_starts_fold(src, "https://site.test/many/")) {
        int k = 0;
        for (const char *p = src + 23; *p >= '0' && *p <= '9'; p++) k = k * 10 + (*p - '0');
        int n = 0;
        for (const char *p = "export default "; *p; p++) many_one[n++] = *p;
        char d[8];
        int dn = 0;
        do { d[dn++] = (char)('0' + k % 10); k /= 10; } while (k);
        while (dn) many_one[n++] = d[--dn];
        many_one[n++] = ';';
        many_one[n] = 0;
        *out = many_one;
        return n;
    }
    if (w_same(src, "https://site.test/many.js")) {
        int n = 0;
        for (int k = 0; k < 300; k++) {
            char line[40];
            int l = 0;
            for (const char *p = "import m"; *p; p++) line[l++] = *p;
            char d[8];
            int dn = 0, v = k;
            do { d[dn++] = (char)('0' + v % 10); v /= 10; } while (v);
            for (int i = dn - 1; i >= 0; i--) line[l++] = d[i];
            for (const char *p = " from './many/"; *p; p++) line[l++] = *p;
            for (int i = dn - 1; i >= 0; i--) line[l++] = d[i];
            for (const char *p = ".js';"; *p; p++) line[l++] = *p;
            for (int i = 0; i < l; i++) many_text[n++] = line[i];
        }
        for (const char *p = "export default m0"; *p; p++) many_text[n++] = *p;
        for (int k = 1; k < 300; k++) {
            many_text[n++] = '+';
            many_text[n++] = 'm';
            char d[8];
            int dn = 0, v = k;
            do { d[dn++] = (char)('0' + v % 10); v /= 10; } while (v);
            while (dn) many_text[n++] = d[--dn];
        }
        many_text[n++] = ';';
        many_text[n] = 0;
        *out = many_text;
        return n;
    }
    for (int i = 0; MODFILES[i][0]; i++)
        if (w_same(src, MODFILES[i][0])) {
            *out = MODFILES[i][1];
            int n = 0;
            while ((*out)[n]) n++;
            return n;
        }
    return 0;
}

/* The browser's own cookie jar (fetch.h), for a page at one address, which
   is what browser.c hands a page too. */
static url_t jar_at;
static int jar_get(char *out, int cap) { return ck_cookies_for(&jar_at, out, cap, 1); }
static void jar_set(const char *line) { ck_take_line(&jar_at, line, 1); }

/* Requests a page makes, written down instead of sent, and answered: JSON
   for an address with "json" in it, a failure for one with "down", and "ok"
   for the rest. */
static char asked[512];
/* And the header lines it carried, each ending ";", and its body's bytes as
   numbers when one of them is not a printable character. */
static char asked_headers[512], asked_bytes[256];

/* A picture kept at half its natural size each way, as browser.c keeps a
   big one (pic_shrink): two pixels, red then blue, of a picture four by two. */
static const u8 *half_pixels(int node, int *w, int *h, const u8 **alpha) {
    (void)node;
    static const u8 px[6] = { 255, 0, 0, 0, 0, 255 };
    *w = 2;
    *h = 1;
    *alpha = 0;
    return px;
}

static int img_status;
static u32 img_choice;
static int test_image_state(int node, u32 *key) {
    (void)node;
    *key = img_choice;
    return img_status;
}

static int half_natural(int node, int *w, int *h) {
    (void)node;
    *w = 4;
    *h = 2;
    return 1;
}

static int fake_request(const char *method, const char *url, const char *body, int blen,
                        const char *type, const char *headers, jd_reply *out) {
    int w = 0;
    const char *parts[4] = { method, url, body ? body : "", type ? (type[0] ? type : "none") : "-" };
    for (int k = 0; k < 4; k++) {
        if (k) asked[w++] = ' ';
        for (const char *p = parts[k]; *p && w < (int)sizeof(asked) - 2; p++) asked[w++] = *p;
    }
    asked[w] = 0;
    w = 0;
    for (const char *p = headers ? headers : ""; *p && w < (int)sizeof(asked_headers) - 2; p++)
        if (*p == '\r') continue;
        else asked_headers[w++] = *p == '\n' ? ';' : *p;
    asked_headers[w] = 0;
    w = 0;
    for (int i = 0; body && i < blen && w < (int)sizeof(asked_bytes) - 5; i++) {
        int v = (u8)body[i];
        if (i) asked_bytes[w++] = ',';
        if (v >= 100) asked_bytes[w++] = (char)('0' + v / 100);
        if (v >= 10) asked_bytes[w++] = (char)('0' + v / 10 % 10);
        asked_bytes[w++] = (char)('0' + v % 10);
    }
    asked_bytes[w] = 0;
    /* What the server says back, headers and all, its cookie among them. */
    static const char head[] = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nX-Reply: yes\r\n"
                               "Set-Cookie: s=1\r\nX-Two:  spaced  \r\n";
    out->head = head;
    out->hlen = (int)sizeof(head) - 1;
    int json = 0, down = 0;
    for (const char *p = url; *p; p++) {
        if (p[0] == 'j' && p[1] == 's' && p[2] == 'o' && p[3] == 'n') json = 1;
        if (p[0] == 'd' && p[1] == 'o' && p[2] == 'w' && p[3] == 'n') down = 1;
    }
    out->url = url;
    out->type = json ? "application/json" : "text/plain";
    out->status = down ? 0 : 200;
    if (json) { out->head = 0; out->hlen = 0; }
    out->body = json ? "{\"n\": 7, \"list\": [1, 2]}" : "ok";
    out->len = w_len(out->body);
    return out->len;
}

/* mediadata.h's fragmented MP4, as a page's player fetches it: /v-init and
   /v-media for the pictures, /a-init and /a-media for the sound; anything
   else is not MP4 at all. */
static int media_asks;
static int media_request(const char *method, const char *url, const char *body, int blen,
                         const char *type, const char *headers, jd_reply *out) {
    (void)method; (void)body; (void)blen; (void)type;
    const char *end = url;
    while (*end) end++;
    int n = (int)(end - url);
    out->url = url;
    out->type = "video/mp4";
    out->status = 200;
    out->head = 0;
    out->hlen = 0;
    media_asks++;
#define MEDIA_IS(s) (n >= (int)sizeof(s) - 1 && same_text(end - (sizeof(s) - 1), s))
    if (MEDIA_IS("/file.mp4")) {
        /* A file, as a server that does ranges answers: the bytes asked for
           and the whole length. */
        long long a = 0, b = -1, total = (long long)sizeof(MEDIA_FILE_MUXED);
        const char *r = find_in(headers ? headers : "", "Range: bytes=");
        if (r) {
            r += 13;
            a = 0; while (*r >= '0' && *r <= '9') a = a * 10 + (*r++ - '0');
            if (*r == '-') { r++; b = 0; while (*r >= '0' && *r <= '9') b = b * 10 + (*r++ - '0'); }
        }
        if (b < 0 || b >= total) b = total - 1;
        if (a >= total) { out->status = 416; out->body = ""; out->len = 0; return 0; }
        static char head[160];
        int w = 0;
        const char *parts[] = { "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes ", 0 };
        for (const char *p = parts[0]; *p; p++) head[w++] = *p;
        long long nums[3] = { a, b, total };
        for (int k = 0; k < 3; k++) {
            char tmp[24];
            int t = 0;
            long long v = nums[k];
            do { tmp[t++] = (char)('0' + v % 10); v /= 10; } while (v);
            while (t) head[w++] = tmp[--t];
            head[w++] = k == 0 ? '-' : k == 1 ? '/' : '\r';
        }
        head[w++] = '\n';
        head[w] = 0;
        out->head = head;
        out->hlen = w;
        out->status = r ? 206 : 200;
        out->body = (const char *)MEDIA_FILE_MUXED + a;
        out->len = (int)(b - a + 1);
        return out->len;
    }
    if (MEDIA_IS("/v-init"))       { out->body = (const char *)MEDIA_VIDEO_INIT;  out->len = (int)sizeof(MEDIA_VIDEO_INIT); }
    else if (MEDIA_IS("/v-media")) { out->body = (const char *)MEDIA_VIDEO_MEDIA; out->len = (int)sizeof(MEDIA_VIDEO_MEDIA); }
    else if (MEDIA_IS("/a-init"))  { out->body = (const char *)MEDIA_AUDIO_INIT;  out->len = (int)sizeof(MEDIA_AUDIO_INIT); }
    else if (MEDIA_IS("/a-media")) { out->body = (const char *)MEDIA_AUDIO_MEDIA; out->len = (int)sizeof(MEDIA_AUDIO_MEDIA); }
    else { out->body = "not a film"; out->len = 10; }
#undef MEDIA_IS
    return out->len;
}

/* Each picture the page's <video> decoded: which of Windows' it is, by its
   checksums, or -1. */
static int media_seen[64], media_nseen;
static unsigned media_fnv(const u8 *p, int w, int h, int stride) {
    unsigned v = 2166136261u;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) v = (v ^ p[y * stride + x]) * 16777619u;
    return v;
}
static void media_picture(void *ctx, const h264_picture *p) {
    (void)ctx;
    unsigned y = media_fnv(p->y, p->width, p->height, p->stride_y);
    unsigned u = media_fnv(p->cb, p->width / 2, p->height / 2, p->stride_c);
    unsigned v = media_fnv(p->cr, p->width / 2, p->height / 2, p->stride_c);
    int which = -1;
    for (int f = 0; f < MEDIA_VIDEO_FRAMES; f++)
        if (MEDIA_VIDEO_SUMS[3 * f] == y && MEDIA_VIDEO_SUMS[3 * f + 1] == u && MEDIA_VIDEO_SUMS[3 * f + 2] == v) { which = f; break; }
    if (media_nseen < 64) media_seen[media_nseen++] = which;
}

/* The page's passes, with the media clock moved on a thirtieth of a second
   each, until its title says it is done. */
static void media_passes(int max) {
    double t = 0;
    for (int k = 0; k < max; k++) {
        jsdom_requests();
        jsdom_media_test_clock(t);
        jsdom_media_on_picture(media_picture);
        jsdom_timers();
        const char *title = page.title >= 0 ? page.arena + page.title : "";
        if (title[0] == 'd' && title[1] == 'o' && title[2] == 'n' && title[3] == 'e') break;
        t += 1.0 / 30;
    }
}

/* Where the page sent the browser, and what address it said it was at. */
static char went[512], moved[512];
static char opened[256];
static void fake_open(const char *url) {
    int w = 0;
    for (const char *p = url; *p && w < (int)sizeof(opened) - 1; p++) opened[w++] = *p;
    opened[w] = 0;
}

static void fake_navigate(const char *url, int replace) {
    int w = 0;
    for (const char *p = replace ? "replace " : "go "; *p; p++) went[w++] = *p;
    for (const char *p = url; *p && w < (int)sizeof(went) - 1; p++) went[w++] = *p;
    went[w] = 0;
}
static void fake_address(const char *url, int push) {
    int w = 0;
    for (const char *p = push ? "push " : "replace "; *p; p++) moved[w++] = *p;
    for (const char *p = url; *p && w < (int)sizeof(moved) - 1; p++) moved[w++] = *p;
    moved[w] = 0;
}
static int history_moved;
static void fake_history_go(int d) { history_moved = d; }
static int fake_history_length(void) { return 4; }

/* A machine with a little memory free, and one with plenty. */
static long long little_memory(void) { return 2 * 1024 * 1024; }
static long long much_memory(void) { return 512LL * 1024 * 1024; }
static long long some_memory(void) { return 200LL * 1024 * 1024; }
static long long a_little_more(void) { return 64LL * 1024 * 1024; }
static long long plenty_memory(void) { return 2048LL * 1024 * 1024; }

/* A machine whose generator has found nothing to be unpredictable with. */
static int no_random(void *buf, int len) { (void)buf; (void)len; return -1; }

/* Where the page asked to be scrolled to. */
static int scrolled_to = -1;
static void fake_scroll(int y) { scrolled_to = y; }

/* A style as a pretend layout worked it out: a flex row in a colour, bold. */
static int fake_style(int node, cstyle *out) {
    (void)node;
    css_default_style(out, 16);
    out->display = D_FLEX;
    out->color = 0x102030;
    out->bold = 1;
    out->mt = 12;
    return 1;
}

/* The same, moved as the layout moves a translated element: by 4 pixels
   across and half its own height down. */
static int fake_style_moved(int node, cstyle *out) {
    fake_style(node, out);
    out->tx_px = 4;
    out->ty_pct = 50;
    return 1;
}

/* Where a pretend layout put everything: one box, for every element, as
   wide as box_w (a layout that changes it is a check's to make). */
static int box_w = 50;
static int fake_box(int node, int *x, int *y, int *w, int *h) {
    (void)node;
    *x = 10; *y = 100; *w = box_w; *h = 20;
    return 1;
}

/* What a pretend layout drew at a point of the page: the word inside the
   element with the id "hit", across the top hundred pixels, and nothing
   below them. */
static int fake_point(int x, int y) {
    (void)x;
    int hit = dom_by_id(&page, "hit");
    return y < 100 && hit >= 0 ? page.nodes[hit].first : -1;
}

/* A style with padding and borders: 4 and 2 of padding across and down, a
   border of 1 at each side. */
static int padded_style(int node, cstyle *out) {
    (void)node;
    css_default_style(out, 16);
    out->display = D_BLOCK;
    out->pl = out->pr = 4;
    out->pt = out->pb = 2;
    out->bl = out->br = 1;
    return 1;
}

/* A gzip member for "hello " repeated 24 times, both kinds of HTTP
   framing, and a response limit smaller than the decoded result. */
static void compressed_reply(void) {
    static const u8 member[] = {
        31,139,8,0,0,0,0,0,2,10,203,72,205,201,201,87,200,24,52,36,0,35,93,92,225,144,0,0,0
    };
    for (int mode = 0; mode < 3; mode++) {
        const char *header = mode == 1 ?
            "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nTransfer-Encoding: chunked\r\n\r\n1d\r\n" :
            "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: 29\r\n\r\n";
        web_job j;
        web_job_init(&j);
        j.cap = 160;
        j.max = mode == 2 ? j.cap : 16 * 1024 * 1024;
        j.buf = (char *)malloc(j.cap);
        if (!j.buf) { ok("room for a compressed response", 0); return; }
        while (*header) j.buf[j.total++] = *header++;
        for (u32 i = 0; i < sizeof(member); i++) j.buf[j.total++] = (char)member[i];
        if (mode == 1) for (const char *p = "\r\n0\r\n\r\n"; *p; p++) j.buf[j.total++] = *p;
        j.buf[j.total] = 0;
        j.sh.hlen = j.sh.want = -1;
        web_shape_of(j.buf, &j.total, 0, &j.sh);
        web_job_gzip_room(&j, 1);
        int status = web_read_answer(&j.u, j.buf, j.cap, j.total, &j.sh, &j.r);
        int good = status == 200 && j.cap <= 320 && j.cap <= j.max;
        for (int i = 0; good && i < j.r.len; i++) good = j.r.body[i] == "hello "[i % 6];
        if (mode == 2) ok("gzip stays inside the response limit", good && j.r.truncated && j.r.len < 144);
        else ok(mode ? "chunked gzip grows only as needed" : "gzip grows only as needed",
                good && !j.r.truncated && j.r.len == 144);
        web_job_free(&j);
    }
}

static void listener_lifetime(int again) {
    load("<body><script>var kept = new XMLHttpRequest(), calls = 0;"
         "kept.addEventListener('ping', function(){ calls++; }, {once:true});"
         "for (var z=0;z<128;z++) (function(){ var req = new XMLHttpRequest();"
         "req.addEventListener('ping', function(){ return req; }); })();"
         "clearTimeout(setTimeout(function(){}, 10000, kept));</script></body>");
    char err[128];
    run_scripts(&page, err, sizeof(err), 0);
    int before = jd_nlisten;
    /* Run another batch on the same page. Conservative roots can keep
       objects at addresses reused from earlier documents. */
    js_gc(&jd_J);
    if (again) {
        static const char batch[] = "for (var z=0;z<128;z++) (function(){ var req = new XMLHttpRequest();"
            "req.addEventListener('ping', function(){ return req; }); })();";
        ok("another batch of listeners runs after collection", js_run(&jd_J, batch, sizeof(batch)-1));
        js_gc(&jd_J);
    }
    int gone = 0;
    for (int k = 0; k < jd_nlisten; k++) gone += jd_listen[k].gone;
    ok(again ? "request listeners are collected across batches after navigation" :
               "unreachable request listeners can be collected with their targets",
       before >= 129 && gone >= 120);
    int clear = 1;
    for (int k = 0; k < jd_ntimer; k++)
        if (!jd_timer[k].used && (jd_timer[k].args || jd_timer[k].fn.t == JS_OBJ)) clear = 0;
    ok("cancelled timers release their arguments and functions", clear);
    const char *fire = "(kept.dispatchEvent(new Event('ping')), kept.dispatchEvent(new Event('ping')), calls)";
    jval result = js_undef();
    js_eval_text(&jd_J, fire, (u32)strlen(fire), &result);
    ok("a reachable once listener survives collection and runs once", result.t == JS_NUM && result.num == 1);
}

int main(void) {
    compressed_reply();
    listener_lifetime(0);
    puts("a document, and a script on it\n");

    /* Small hand-encoded binaries exercise the page API without a toolchain. */
    oks("WebAssembly checks compact type and table index vectors including invalid tail bytes",
        titled("<script>var b=new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,"
               "4,4,1,112,0,1,9,7,1,0,65,0,11,1,0,10,6,1,4,0,65,7,11]);"
               "var v=WebAssembly.validate,r=[v(b)];b[18]=1;r.push(v(b));b[18]=0;b[33]=1;"
               "r.push(v(b));b[33]=128;r.push(v(b));document.title=r.join();</script>"),
        "true,false,false,false");
    oks("WebAssembly checks all constant data offsets before changing imported memory",
        titled("<script>var W=WebAssembly,m=new W.Memory({initial:1}),v=new Uint8Array(m.buffer);"
               "var b=new Uint8Array([0,97,115,109,1,0,0,0,2,8,1,1,97,1,98,2,0,1,"
               "11,13,2,0,65,0,11,1,42,0,65,127,11,1,77]);v[0]=12;var r=[];"
               "try{new W.Instance(new W.Module(b),{a:{b:m}})}catch(e){r.push(e.name)}"
               "r.push(v[0]);b[29]=0;new W.Instance(new W.Module(b),{a:{b:m}});"
               "r.push(v[0]);document.title=r.join();</script>"),"RuntimeError,12,77");
    oks("WebAssembly direct table entries invalidate on foreign replacement and clear",
        titled("<script>var W=WebAssembly;var e=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,3,2,0,0,4,4,1,112,0,2,7,9,2,1,116,1,0,1,102,0,1,9,7,1,0,65,0,11,1,"
               "0,10,19,2,7,0,32,0,65,1,106,11,9,0,65,41,32,0,17,0,0,11]))).exports,r=[e.f(0)];e.t.set(0,"
               "new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,3,2,1,0,"
               "4,5,1,112,1,1,3,7,9,2,1,116,1,0,1,102,0,0,9,7,1,0,65,0,11,1,0,10,9,1,7,0,32,0,65,2,108,"
               "11]))).exports.f);r.push(e.f(0));e.t.set(0,null);"
               "try{e.f(0)}catch(err){r.push(err.name)}document.title=r.join();</script>"),
        "42,82,RuntimeError");
    oks("WebAssembly validates a 6000-function module and runs the last function",
        titled("<script>var W=WebAssembly;var b=new Uint8Array(366036);b.set([0,97,115,109,1,0,0,0,1,5,1,96,0,"
               "1,127,3,242,46,240,46]);var p=6020;b.set([7,6,1,1,102,0,239,46,10,196,252,21,240,46],p);p+=14;"
               "var small=new Uint8Array([4,0,65,1,11]);b.set(small,p);var k=1;while(k<5999){var j=Math.min(k,"
               "5999-k);b.copyWithin(p+k*5,p,p+j*5);k+=j;}p+=29995;b.set([148,146,20,0],p);p+=4;b.fill(1,p,"
               "p+330000);b.set([65,42,11],p+330000);var m=new W.Module(b);b[b.length-2]=40;"
               "var a=new W.Instance(m);b[b.length-3]=106;document.title=[a.exports.f(),W.validate(b)].join();"
               "</script>"),
        "42,false");
    oks("WebAssembly SIMD integer and float lanes, shuffle and invalid indices",
        titled("<script>var W=WebAssembly;var a=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,7,1,96,2,127,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,18,1,16,0,32,0,253,17,32,1,253,17,253,"
               "174,1,253,27,3,11]))).exports.f,b=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,"
               "0,0,0,1,7,1,96,2,125,125,1,125,3,2,1,0,7,5,1,1,102,0,0,10,18,1,16,0,32,0,253,19,32,1,253,19,"
               "253,230,1,253,31,1,11]))).exports.f,c=new W.Instance(new W.Module(new Uint8Array([0,97,115,"
               "109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,7,5,1,1,102,0,0,10,47,1,45,0,253,12,0,1,2,3,4,5,6,7,8,9,"
               "10,11,12,13,14,15,65,42,253,15,253,13,30,3,4,5,6,7,8,9,0,1,2,3,4,5,6,7,253,22,0,"
               "11]))).exports.f;document.title=[a(40,2),b(1.25,4),c(),W.validate(new Uint8Array([0,97,115,"
               "109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,7,5,1,1,102,0,0,10,11,1,9,0,65,42,253,17,253,27,4,"
               "11]))].join();</script>"),
        "42,5,42,false");
    oks("popover controls, nested click targets, forced states and CSS agree",
        titled("<body><button id=trigger popovertarget=panel><b id=part>Actions</b></button>"
               "<div id=panel popover>Tools</div><script>var t=document.getElementById('panel'),"
               "p=document.getElementById('part'),r=[];function check(){r.push(t.matches(':popover-open'))}"
               "check();p.click();check();r.push(t.togglePopover(true));p.click();check();t.showPopover();"
               "check();t.hidePopover();check();r.push(t.togglePopover({force:false}));document.title=r.join()</script>"),
        "false,true,true,false,true,false,false");
    oks("a nested label icon activates its hidden checkbox once and honours cancellation",
        titled("<body><input id=toggle type=checkbox style='display:none'><label for=toggle><b id=icon>Open</b></label>"
               "<script>var el=document.getElementById('toggle'),icon=document.getElementById('icon'),n=0;"
               "el.addEventListener('change',function(){n++});icon.click();"
               "var r=[el.checked,n,document.body.matches(':has(#toggle:checked)')];"
               "el.addEventListener('click',function(e){e.preventDefault()});icon.click();"
               "document.title=r.join()+','+el.checked+','+n</script>"),"true,1,true,true,1");
    oks("an implicit label skips hidden fields and does not double toggle or enable a disabled control",
        titled("<body><label id=l><input type=hidden><input type=checkbox id=c></label>"
               "<script>var l=document.getElementById('l'),c=document.getElementById('c');"
               "l.click();var r=[l.control===c,c.checked];c.click();r.push(c.checked);"
               "c.disabled=true;l.click();r.push(c.checked);document.title=r.join()</script>"),"true,true,false,false");
    oks("a second auto popover closes the first, manual ones persist and detach clears their state",
        titled("<body><div id=a popover></div><div id=b popover=auto></div><div id=c popover=manual></div>"
               "<script>var x=document.getElementById('a'),y=document.getElementById('b'),z=document.getElementById('c');"
               "function count(){return document.querySelectorAll(':popover-open').length}"
               "x.showPopover();z.showPopover();var r=[count()];y.showPopover();r.push(count(),x.matches(':popover-open'));"
               "z.remove();document.body.appendChild(z);r.push(count());y.removeAttribute('popover');r.push(count());"
               "document.title=r.join()</script>"),"2,2,false,1,0");
    oks("cancelled popover entrance stays closed and non-popover calls throw",
        titled("<body><div id=panel popover></div><script>var p=document.getElementById('panel');"
               "p.addEventListener('beforetoggle',function(e){e.preventDefault()});var r=[p.togglePopover()];"
               "try{document.body.showPopover()}catch(e){r.push(e.name)}document.title=r.join()</script>"),
        "false,NotSupportedError");
    oks("WebAssembly initialises a passive function range and copies overlapping slots in both directions",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,1,19,4,96,0,1,127,96,3,127,127,127,0,96"
               ",0,0,96,1,127,1,127,3,8,7,0,0,1,1,2,0,3,4,5,1,112,1,4,8,7,33,8,1,116,1,0,1,97,0,0,1,98,0,1,1,105,0,2,1,9"
               "9,0,3,1,100,0,4,1,115,0,5,1,102,0,6,9,22,3,1,0,2,0,1,7,112,1,210,0,11,6,0,65,3,11,112,1,208,112,11,10,57"
               ",7,4,0,65,42,11,4,0,65,23,11,12,0,32,0,32,1,32,2,252,12,0,0,11,12,0,32,0,32,1,32,2,252,14,0,0,11,5,0,252"
               ",13,0,11,5,0,252,16,0,11,7,0,32,0,17,0,0,11]),r=[];var m=new W.Module(b),e=new W.Instance(m).exports,t=e"
               ".t;e.i(0,0,2);e.c(1,0,2);r.push(e.s(),e.f(0),e.f(1),e.f(2),t.get(2)===e.b,t.get(3)===null);e.c(0,1,2);r."
               "push(e.f(1));t.grow(2);e.c(4,0,2);e.i(3,1,1);r.push(e.s(),e.f(3),e.f(4),e.f(5));document.title=r.join();"
               "</script>"),
        "4,42,42,23,true,true,23,6,23,42,23");
    oks("WebAssembly checks table bounds before writing and drops elements per instance",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,1,19,4,96,0,1,127,96,3,127,127,127,0,96"
               ",0,0,96,1,127,1,127,3,8,7,0,0,1,1,2,0,3,4,5,1,112,1,4,8,7,33,8,1,116,1,0,1,97,0,0,1,98,0,1,1,105,0,2,1,9"
               "9,0,3,1,100,0,4,1,115,0,5,1,102,0,6,9,22,3,1,0,2,0,1,7,112,1,210,0,11,6,0,65,3,11,112,1,208,112,11,10,57"
               ",7,4,0,65,42,11,4,0,65,23,11,12,0,32,0,32,1,32,2,252,12,0,0,11,12,0,32,0,32,1,32,2,252,14,0,0,11,5,0,252"
               ",13,0,11,5,0,252,16,0,11,7,0,32,0,17,0,0,11]),r=[];var m=new W.Module(b),e=new "
               "W.Instance(m).exports,t=e.t;function trap(fn){try{fn()}catch(x){r.push(x.name)}}e.i(0,0,2);trap(()=>e.c("
               "3,1,2));trap(()=>e.i(2,1,2));r.push(t.get(3)===null,t.get(2)===null);e.d();e.d();e.i(4,0,0);trap(()=>e.i"
               "(0,0,1));trap(()=>e.i(0,1,0));var z=new "
               "W.Instance(m).exports;z.i(0,1,1);r.push(z.f(0),e.f(0));document.title=r.join();</script>"),
        "RuntimeError,RuntimeError,true,true,RuntimeError,RuntimeError,23,42");
    oks("WebAssembly shared tables invalidate cached local functions without losing foreign entries",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,1,19,4,96,0,1,127,96,3,127,127,127,0,96"
               ",0,0,96,1,127,1,127,3,8,7,0,0,1,1,2,0,3,4,5,1,112,1,4,8,7,33,8,1,116,1,0,1,97,0,0,1,98,0,1,1,105,0,2,1,9"
               "9,0,3,1,100,0,4,1,115,0,5,1,102,0,6,9,22,3,1,0,2,0,1,7,112,1,210,0,11,6,0,65,3,11,112,1,208,112,11,10,57"
               ",7,4,0,65,42,11,4,0,65,23,11,12,0,32,0,32,1,32,2,252,12,0,0,11,12,0,32,0,32,1,32,2,252,14,0,0,11,5,0,252"
               ",13,0,11,5,0,252,16,0,11,7,0,32,0,17,0,0,11]),r=[];var m=new W.Module(b),e=new "
               "W.Instance(m).exports,t=e.t;e.i(0,0,2);var q=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,"
               "0,0,0,1,19,4,96,0,1,127,96,3,127,127,127,0,96,0,0,96,1,127,1,127,2,10,1,1,101,1,116,1,112,1,4,8,3,8,7,0,"
               "0,1,1,2,0,3,7,33,8,1,116,1,0,1,97,0,0,1,98,0,1,1,105,0,2,1,99,0,3,1,100,0,4,1,115,0,5,1,102,0,6,9,22,3,1"
               ",0,2,0,1,7,112,1,210,0,11,6,0,65,3,11,112,1,208,112,11,10,57,7,4,0,65,42,11,4,0,65,23,11,12,0,32,0,32,1,"
               "32,2,252,12,0,0,11,12,0,32,0,32,1,32,2,252,14,0,0,11,5,0,252,13,0,11,5,0,252,16,0,11,7,0,32,0,17,0,0,11]"
               ")),{e:{t:t}}).exports;q.i(0,1,1);r.push(e.f(0),t.get(0)===q.b);q.c(2,0,2);r.push(t.get(2)===q.b,t.get(3)"
               "===e.b);q.i(3,0,1);e.c(1,3,1);r.push(q.f(1),t.get(1)===q.a);document.title=r.join();</script>"),
        "23,true,true,true,42,true");
    oks("WebAssembly validates segment, table and function indices",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,1,19,4,96,0,1,127,96,3,127,127,127,0,96"
               ",0,0,96,1,127,1,127,3,8,7,0,0,1,1,2,0,3,4,5,1,112,1,4,8,7,33,8,1,116,1,0,1,97,0,0,1,98,0,1,1,105,0,2,1,9"
               "9,0,3,1,100,0,4,1,115,0,5,1,102,0,6,9,22,3,1,0,2,0,1,7,112,1,210,0,11,6,0,65,3,11,112,1,208,112,11,10,57"
               ",7,4,0,65,42,11,4,0,65,23,11,12,0,32,0,32,1,32,2,252,12,0,0,11,12,0,32,0,32,1,32,2,252,14,0,0,11,5,0,252"
               ",13,0,11,5,0,252,16,0,11,7,0,32,0,17,0,0,11]),r=[];var v=W.validate;r.push(v(b));b[128]=3;r.push(v(b));b"
               "[128]=0;b[142]=1;r.push(v(b));b[142]=0;b[93]=7;r.push(v(b));b[93]=0;document.title=r.join();</script>"),
        "true,false,false,false");
    oks("WebAssembly widening loads read exactly eight bytes and require a legal alignment",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,3,2,1,0,"
               "5,3,1,0,1,7,5,1,1,102,0,0,10,13,1,11,0,32,0,253,1,3,0,253,27,0,11]);"
               "var f=new W.Instance(new W.Module(b)).exports.f,r=[f(65528)];"
               "try{f(65529)}catch(e){r.push(e.name)}b[b.length-6]=4;r.push(W.validate(b));"
               "document.title=r.join();</script>"), "0,RuntimeError,false");
    oks("WebAssembly rejects reserved SIMD instructions even in unreachable code",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,1,4,1,96,0,0,3,2,1,0,"
               "10,9,1,7,0,0,253,154,1,26,11]);var r=[W.validate(b)];b[b.length-4]=155;"
               "document.title=[r,W.validate(b)].join();</script>"), "false,true");
    oks("WebAssembly direct and indirect tail calls reuse an activation for 12000 steps",
        titled("<script>var W=WebAssembly;function go(b){return new W.Instance(new W.Module(new Uint8Array(b))).exports.f(12000)}"
               "document.title=[go([0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,20,1,18,0,32,0,69,4,64,65,42,15,11,32,0,65,1,107,18,0,11]),"
               "go([0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,3,2,1,0,4,4,1,112,0,1,7,5,1,1,102,0,0,9,7,1,0,65,0,11,1,0,10,23,1,21,0,32,0,69,4,64,65,42,15,11,32,0,65,1,107,65,0,19,0,0,11])].join()</script>"),"42,42");
    oks("WebAssembly tail calls return imported results and reject mismatched types",
        titled("<script>var W=WebAssembly,m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,2,7,1,1,109,1,102,0,0,3,2,1,0,7,5,1,1,102,0,1,10,10,1,8,0,65,7,32,0,18,0,11]));"
               "var f=new W.Instance(m,{m:{f:function(x){return x+10}}}).exports.f;"
               "document.title=[f(11),W.validate(new Uint8Array([0,97,115,109,1,0,0,0,1,11,2,96,1,127,1,127,96,1,127,1,126,2,7,1,1,109,1,102,0,1,3,2,1,0,7,5,1,1,102,0,1,10,8,1,6,0,32,0,18,0,11]))].join()</script>"),"21,false");
    oks("WebAssembly externref arguments and results keep identity and primitive types",
        titled("<script>var W=WebAssembly,f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,111,1,111,3,2,1,0,7,5,1,1,102,0,0,10,6,1,4,0,32,0,11]))).exports.f,o={valueOf:function(){throw Error('converted')}},k=Symbol('token');document.title=[f(o)===o,f(k)===k,f('Unreachable instruction'),f(null)===null,f()===undefined,f(7n)===7n].join()</script>"),"true,true,Unreachable instruction,true,true,true");
    oks("WebAssembly funcref arguments accept only exported functions and null",
        titled("<script>var W=WebAssembly,f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,112,1,112,3,2,1,0,7,5,1,1,102,0,0,10,6,1,4,0,32,0,11]))).exports.f,rejected=0;for(var x of [undefined,3,{},function(){}]){try{f(x)}catch(e){if(e instanceof TypeError)rejected++}}document.title=[f(f)===f,f(null)===null,rejected].join()</script>"),"true,true,4");
    oks("WebAssembly imported references can reenter a module without converting objects",
        titled("<script>var W=WebAssembly,o={},echo=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,111,1,111,3,2,1,0,7,5,1,1,102,0,0,10,6,1,4,0,32,0,11]))).exports.f, f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,111,1,111,2,7,1,1,109,1,103,0,0,3,2,1,0,7,5,1,1,102,0,1,10,8,1,6,0,32,0,16,0,11])),{m:{g:function(x){return echo(x)}}}).exports.f;document.title=[f(o)===o,f('ok'),f(undefined)===undefined].join()</script>"),"true,ok,true");
    oks("WebAssembly table entries round trip through reference signatures",
        titled("<script>var W=WebAssembly,p=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,111,1,111,3,2,1,0,4,4,1,111,0,1,7,9,2,1,102,0,0,1,116,1,0,10,14,1,12,0,65,0,32,0,38,0,65,0,37,0,11]))).exports,o={};document.title=[p.f(o)===o,p.t.get(0)===o,p.f(null)===null,p.f(undefined)===undefined,p.t.get(0)===undefined].join()</script>"),"true,true,true,true,true");
    oks("WebAssembly reference traps and incompatible signatures are still rejected",
        titled("<script>var W=WebAssembly,f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,111,1,111,3,2,1,0,7,5,1,1,102,0,0,10,5,1,3,0,0,11]))).exports.f, g=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,112,1,112,2,7,1,1,109,1,103,0,0,3,2,1,0,7,5,1,1,102,0,1,10,8,1,6,0,32,0,16,0,11])),{m:{g:function(){return 42}}}).exports.f,x=0;try{f('ok')}catch(e){if(e instanceof W.RuntimeError)x++}try{g(null)}catch(e){if(e instanceof TypeError)x++}document.title=[x,W.validate(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,111,1,112,3,2,1,0,7,5,1,1,102,0,0,10,6,1,4,0,32,0,11])),W.validate(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,112,1,111,3,2,1,0,7,5,1,1,102,0,0,10,6,1,4,0,32,0,11])),W.validate(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,111,1,127,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,65,1,106,11]))].join()</script>"),"2,false,false,false");
    oks("WebAssembly nested reference calls extend the active GC range",
        titled("<script>var W=WebAssembly,f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,111,1,111,3,3,2,0,0,7,5,1,1,102,0,0,10,22,2,6,0,32,0,16,1,11,13,1,128,1,111,32,0,33,128,1,32,128,1,11]))).exports.f,o={};document.title=[f(o)===o,f(undefined)===undefined,f(null)===null].join()</script>"),"true,true,true");
    oks("WebAssembly table.get and table.set retain function identity after clearing a cached entry",
        titled("<script>var W=WebAssembly,mod=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,2,4,7,9,2,1,102,0,1,1,116,1,0,9,7,1,0,65,0,11,1,0,10,34,2,4,0,65,42,11,27,1,1,112,65,0,37,0,33,0,65,0,208,112,38,0,65,1,32,0,38,0,65,1,17,0,0,11]));"
               "var pair=new W.Instance(mod).exports,t=pair.t,f=pair.f;var old=t.get(0);document.title=[f(),t.get(0)===null,old===t.get(1)].join()</script>"),"42,true,true");
    oks("WebAssembly table.grow uses a declared function and returns minus one at the maximum",
        titled("<script>var W=WebAssembly,mod=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,2,4,7,9,2,1,102,0,1,1,116,1,0,9,7,1,0,65,0,11,1,0,10,16,2,4,0,65,42,11,9,0,210,0,65,2,252,15,0,11]));"
               "var pair=new W.Instance(mod).exports,t=pair.t,f=pair.f;document.title=[f(),f(),t.length,t.get(3)()].join()</script>"),"2,-1,4,42");
    /* Active and passive externref expressions with an immutable m.g
       import. f copies the passive pair, drops it and tests slot 3. */
    oks("WebAssembly reference segments use each instance's imports and drop independently",
        titled("<script>var W=WebAssembly,m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,2,8,1,1,109,1,103,3,111,0,3,2,1,0,4,5,1,111,1,4,4,7,9,2,1,102,0,0,1,116,1,0,9,23,2,6,0,65,0,11,111,2,35,0,11,208,111,11,5,111,2,208,111,11,35,0,11,10,22,1,20,0,65,2,65,0,65,2,252,12,1,0,252,13,1,65,3,37,0,209,11])),o={},g=new W.Global({value:'externref'},o);"
               "var x=new W.Instance(m,{m:{g:g}}).exports,y=new W.Instance(m,{m:{g:null}}).exports;"
               "var r=[x.t.get(0)===o,x.t.get(1)===null,x.f(),x.t.get(3)===o];"
               "try{x.f()}catch(e){r.push(e instanceof W.RuntimeError)}"
               "document.title=r.concat([y.f(),y.t.get(3)===null,x.t.get(3)===o]).join()</script>"),
        "true,true,0,true,true,1,true,true");
    oks("WebAssembly element expressions retain imported function identity through table.init",
        titled("<script>var W=WebAssembly,m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,2,8,1,1,109,1,103,3,112,0,3,2,1,0,4,5,1,112,1,4,4,7,9,2,1,102,0,0,1,116,1,0,9,23,2,6,0,65,0,11,112,2,35,0,11,208,112,11,5,112,2,208,112,11,35,0,11,10,22,1,20,0,65,2,65,0,65,2,252,12,1,0,252,13,1,65,3,37,0,209,11]));"
               "var a=new W.Instance(m,{m:{g:null}}).exports,b=new W.Instance(m,{m:{g:a.f}}).exports;"
               "document.title=[b.t.get(0)===a.f,b.t.get(1)===null,b.f(),b.t.get(3)===a.f,b.t.get(3)()].join()</script>"),
        "true,true,0,true,1");
    oks("WebAssembly rejects mismatched segment types and mutable reference initializers",
        titled("<script>var v=WebAssembly.validate;document.title=[v(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,2,8,1,1,109,1,103,3,111,0,3,2,1,0,4,5,1,112,1,4,4,7,9,2,1,102,0,0,1,116,1,0,9,23,2,6,0,65,0,11,111,2,35,0,11,208,111,11,5,111,2,208,111,11,35,0,11,10,22,1,20,0,65,2,65,0,65,2,252,12,1,0,252,13,1,65,3,37,0,209,11])),"
               "v(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,2,8,1,1,109,1,103,3,111,0,3,2,1,0,4,5,1,111,1,4,4,7,9,2,1,102,0,0,1,116,1,0,9,23,2,6,0,65,0,11,111,2,35,0,11,208,111,11,5,112,2,208,112,11,208,112,11,10,22,1,20,0,65,2,65,0,65,2,252,12,1,0,252,13,1,65,3,37,0,209,11])),v(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,2,8,1,1,109,1,103,3,111,1,3,2,1,0,4,5,1,111,1,4,4,7,9,2,1,102,0,0,1,116,1,0,9,23,2,6,0,65,0,11,111,2,35,0,11,208,111,11,5,111,2,208,111,11,35,0,11,10,22,1,20,0,65,2,65,0,65,2,252,12,1,0,252,13,1,65,3,37,0,209,11]))].join()</script>"),"false,false,false");
    oks("WebAssembly externref table.init validates the range before writing",
        titled("<script>var W=WebAssembly,x=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,2,8,1,1,109,1,103,3,111,0,3,2,1,0,4,5,1,111,1,4,4,7,9,2,1,102,0,0,1,116,1,0,9,23,2,6,0,65,0,11,111,2,35,0,11,208,111,11,5,111,2,208,111,11,35,0,11,10,22,1,20,0,65,3,65,0,65,2,252,12,1,0,252,13,1,65,3,37,0,209,11])),{m:{g:{}}}).exports;"
               "var o={};x.t.set(3,o);try{x.f()}catch(e){document.title=[e instanceof W.RuntimeError,x.t.get(3)===o].join()}</script>"),
        "true,true");
    oks("WebAssembly table initializers seed indirect calls before active segments",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,"
               "4,9,1,64,0,112,0,3,210,0,11,7,13,3,1,102,0,0,1,103,0,1,1,116,1,0,"
               "9,9,1,4,65,1,11,1,208,112,11,10,14,2,4,0,65,42,11,7,0,65,2,17,0,0,11]),"
               "m=new W.Module(b),a=new W.Instance(m).exports,c=new W.Instance(m).exports;"
               "a.t.set(0,null);document.title=[a.g(),a.t.get(0)===null,a.t.get(1)===null,"
               "a.t.get(2)===a.f,c.t.get(0)===c.f,a.f!==c.f].join()</script>"),
        "42,true,true,true,true,true");
    oks("WebAssembly table seeds use each instance's immutable reference import",
        titled("<script>var W=WebAssembly,m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,"
               "2,8,1,1,109,1,103,3,111,0,4,9,1,64,0,111,0,2,35,0,11,7,5,1,1,116,1,0])),"
               "x={},y={},a=new W.Instance(m,{m:{g:x}}).exports.t,b=new W.Instance(m,{m:{g:y}}).exports.t,"
               "c=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,4,4,1,111,0,1,"
               "7,5,1,1,116,1,0]))).exports.t;document.title=[a.get(1)===x,b.get(0)===y,c.get(0)===null].join()</script>"),
        "true,true,true");
    oks("WebAssembly rejects malformed, mistyped, mutable and imported table initializers",
        titled("<script>var h=[0,97,115,109,1,0,0,0];function valid(a){return WebAssembly.validate(new Uint8Array(h.concat(a)))}"
               "document.title=[valid([4,9,1,64,0,111,0,1,208,111,11]),valid([4,9,1,64,1,111,0,1,208,111,11]),"
               "valid([4,9,1,64,0,111,0,1,208,112,11]),valid([4,9,1,64,0,112,0,1,210,0,11]),"
               "valid([2,8,1,1,109,1,103,3,111,1,4,9,1,64,0,111,0,2,35,0,11]),"
               "valid([2,14,1,1,109,1,116,1,64,0,111,0,1,208,111,11])].join()</script>"),
        "true,false,false,false,false,false");
    oks("WebAssembly extended constant arithmetic wraps i32 products and i64 intermediates",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,6,40,2,127,0,65,255,255,255,255,7,65,255,255,255,255,7,108,11,126,0,66,255,255,255,255,255,255,255,255,255,0,66,2,126,66,11,124,66,3,125,11,7,9,2,1,97,3,0,1,98,3,1]);"
               "var e=new W.Instance(new W.Module(b)).exports;document.title=[e.a.value,e.b.value].join()</script>"),"1,6");
    oks("WebAssembly computes global and data offsets separately for each import",
        titled("<script>var W=WebAssembly,m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,2,8,1,1,109,1,98,3,127,0,5,3,1,0,1,6,15,1,127,0,35,0,65,3,106,65,5,108,65,1,107,11,7,9,2,1,103,3,1,1,109,2,0,11,10,1,0,35,0,65,2,106,11,1,42]));"
               "function open(b){return new W.Instance(m,{m:{b:b}}).exports}"
               "var a=open(1),b=open(5),t=false;try{open(-3)}catch(e){t=e instanceof W.RuntimeError}"
               "document.title=[a.g.value,b.g.value,new Uint8Array(a.m.buffer)[3],"
               "new Uint8Array(b.m.buffer)[7],new Uint8Array(a.m.buffer)[7],t].join()</script>"),"19,39,42,42,0,true");
    oks("WebAssembly rejects ill-typed, unbalanced and nonconstant initializers",
        titled("<script>var W=WebAssembly;function valid(ops){return W.validate(new Uint8Array("
               "[0,97,115,109,1,0,0,0,6,4+ops.length,1,127,0].concat(ops,[11])))}"
               "document.title=[[65,1,65,1,106],[65,1,66,1,106],[65,1,65,1,124],[65,1,107],"
               "[65,1,65,1],[65,1,65,2,109],[],[65,1,35,0,106]].map(valid).join()</script>"),
        "true,false,false,false,false,false,false,false");
    oks("WebAssembly large table growth retains the previous entries and the exact object",
        titled("<script>var t=new WebAssembly.Table({element:'externref',initial:1,maximum:16384}),o={},hit=false;"
               "t.set(0,42);var prev=t.grow(16383,o);try{t.grow(1)}catch(e){hit=e instanceof RangeError}"
               "document.title=[prev,t.grow(0),hit,t.get(0),t.get(1)===o,t.get(8192)===o,t.get(16383)===o].join()</script>"),"1,16384,true,42,true,true,true");
    oks("WebAssembly table.copy overlaps cached and explicit references and supports grown slots",
        titled("<script>var W=WebAssembly,m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,4,8,7,9,2,1,102,0,1,1,116,1,0,9,7,1,0,65,0,11,1,0,10,34,2,4,0,65,42,11,27,0,65,1,65,0,65,3,252,14,0,0,65,3,65,1,65,3,252,14,0,0,65,3,17,0,0,11]));"
               "var p=new W.Instance(m).exports,t=p.t,z=t.get(0);t.set(1,p.f);t.grow(2,z);"
               "document.title=[p.f(),t.get(1)===z,t.get(2)===p.f,t.get(3)===z,t.get(4)===p.f,t.get(5)===null].join()</script>"),"42,true,true,true,true,true");
    oks("WebAssembly table.fill checks the full range before changing cached entries",
        titled("<script>var W=WebAssembly,mod=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,2,4,7,9,2,1,102,0,1,1,116,1,0,9,7,1,0,65,0,11,1,0,10,23,2,4,0,65,42,11,16,0,65,0,208,112,65,3,252,17,0,65,0,37,0,209,11]));"
               "var pair=new W.Instance(mod).exports,t=pair.t,f=pair.f;var caught=false;try{f()}catch(e){caught=e instanceof W.RuntimeError}var v=t.get(0)(); t.grow(1);document.title=[caught,v,f(),t.get(0)===null].join()</script>"),"true,42,1,true");
    oks("WebAssembly externref tables preserve objects, undefined and null as separate values",
        titled("<script>var W=WebAssembly,mod=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,111,1,2,4,7,9,2,1,102,0,1,1,116,1,0,10,22,2,4,0,65,42,11,15,0,65,1,65,0,37,0,38,0,65,1,37,0,209,11]));"
               "var pair=new W.Instance(mod).exports,t=pair.t,f=pair.f;var x={};t.set(0,x);var a=f(),b=x===t.get(1);t.set(0,undefined);var c=f(),d=t.get(1)===undefined;t.set(0,null);document.title=[a,b,c,d,f()].join()</script>"),"0,true,0,true,1");
    oks("WebAssembly typed reference select and default reference locals",
        titled("<script>var W=WebAssembly,mod=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,2,4,7,9,2,1,102,0,1,1,116,1,0,9,7,1,0,65,0,11,1,0,10,21,2,4,0,65,42,11,14,1,1,112,32,0,210,0,65,1,28,1,112,209,11]));"
               "var pair=new W.Instance(mod).exports,t=pair.t,f=pair.f;document.title=String(f())</script>"),"1");
    oks("WebAssembly compact and expression segments declare an otherwise private function",
        titled("<script>var W=WebAssembly;function test(e){var mod=new W.Module(new Uint8Array("
               "[0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,2,4,7,9,2,1,102,0,1,1,116,1,0,9,e.length]"
               ".concat(e,[10,12,2,4,0,65,42,11,5,0,210,0,209,11])));var x=new W.Instance(mod).exports;"
               "return [x.f(),x.t.get(0)(),x.t.get(1)===null].join()}"
               "document.title=test([1,0,65,0,11,1,0])+';'+test([1,4,65,0,11,2,210,0,11,208,112,11]);</script>"),
        "0,42,true;0,42,true");
    oks("WebAssembly expression tables reject invalid types, indices and missing terminators",
        titled("<script>function test(e){return WebAssembly.validate(new Uint8Array([0,97,115,109,1,0,0,0,"
               "4,4,1,112,0,2,9,6+e.length,1,4,65,0,11,1].concat(e)))}"
               "document.title=[test([208,112,11]),test([208,111,11]),test([210,0,11]),test([208,112]),"
               "test([208,112,1]),test([35,0,11])].join()</script>"),"true,false,false,false,false,false");
    oks("WebAssembly rejects undeclared functions, missing tables and invalid reference operands",
        titled("<script>var v=function(b){return WebAssembly.validate(new Uint8Array(b))};document.title=["
               "v([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,2,4,7,9,2,1,102,0,1,1,116,1,0,10,12,2,4,0,65,42,11,5,0,210,0,209,11]),"
               "v([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,2,4,7,9,2,1,102,0,1,1,116,1,0,9,7,1,0,65,0,11,1,0,10,14,2,4,0,65,42,11,7,0,65,0,37,1,209,11]),"
               "v([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,2,4,7,9,2,1,102,0,1,1,116,1,0,9,7,1,0,65,0,11,1,0,10,16,2,4,0,65,42,11,9,0,208,111,65,1,252,15,0,11]),"
               "v([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,2,4,7,9,2,1,102,0,1,1,116,1,0,9,7,1,0,65,0,11,1,0,10,12,2,4,0,65,42,11,5,0,65,0,209,11]),"
               "v([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,3,2,0,0,4,5,1,112,1,2,4,7,9,2,1,102,0,1,1,116,1,0,9,7,1,0,65,0,11,1,0,10,17,2,4,0,65,42,11,10,0,208,112,208,112,65,0,27,209,11])].join()</script>"),"false,false,false,false,false");
    oks("WebAssembly typed select checks the declared type and the result count",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,13,1,11,0,65,9,65,3,32,0,28,1,127,11]);"
               "var f=new W.Instance(new W.Module(b)).exports.f,r=[f(1),f(0)];"
               "b[b.length-2]=126;r.push(W.validate(b));b[b.length-3]=2;r.push(W.validate(b));"
               "document.title=r.join()</script>"),"9,3,false,false");
    oks("WebAssembly checks relaxed SIMD operand counts and rejects reserved opcodes",
        titled("<script>var W=WebAssembly, b=new Uint8Array([0,97,115,109,1,0,0,0,1,4,1,96,0,0,3,2,1,0,"
               "10,12,1,10,0,65,1,253,15,253,129,2,26,11]);var r=[W.validate(b)];"
               "b[28]=133;r.push(W.validate(b));b[28]=148;r.push(W.validate(b));"
               "document.title=r.join()</script>"), "true,false,false");
    oks("WebAssembly unaligned vectors trap at the end of memory",
        titled("<script>var W=WebAssembly;var f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,2,1,0,5,4,1,1,1,2,7,5,1,1,102,0,0,10,23,1,21,0,32,0,65,42,253,17,"
               "253,11,4,0,32,0,253,0,4,0,253,27,2,11]))).exports.f,r=[f(7),f(65520)];"
               "try{f(65521)}catch(e){r.push(e.name)}document.title=r.join();</script>"),
        "42,42,RuntimeError");
    oks("WebAssembly memory grow refreshes the running instance",
        titled("<script>var W=WebAssembly;var f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,2,1,0,5,4,1,1,1,2,7,5,1,1,102,0,0,10,11,1,9,0,32,0,64,0,63,0,106,"
               "11]))).exports.f;document.title=[f(1),f(2)].join();</script>"),
        "3,1");
    oks("WebAssembly reads memory grown while converting an argument",
        titled("<script>var W=WebAssembly,m=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,2,1,0,5,4,1,1,1,2,7,11,2,1,102,0,0,3,109,101,109,2,0,10,9,1,7,0,32,"
               "0,40,2,0,11]))).exports;document.title=String(m.f({valueOf:function(){m.mem.grow(1);"
               "new Uint8Array(m.mem.buffer)[65536]=42;return 65536}}))</script>"),"42");
    oks("WebAssembly table growth respects a nested grow and the maximum",
        titled("<script>var t=new WebAssembly.Table({element:'externref',initial:0,maximum:2}),a=[];"
               "a.push(t.grow({valueOf:function(){t.grow(1,'first');return 0}}));"
               "try{t.grow({valueOf:function(){t.grow(1,'second');return 1}})}catch(e){a.push(e.name)}"
               "document.title=a.concat([t.length,t.get(0),t.get(1)]).join()</script>"),
        "1,RangeError,2,first,second");
    oks("WebAssembly select and conditional branches preserve values",
        titled("<script>var W=WebAssembly;var f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,16,1,14,0,2,127,65,7,32,0,13,0,26,65,8,11,"
               "11]))).exports.f;document.title=[f(1),f(0)].join();</script>"),
        "7,8");
    oks("WebAssembly passive data is copied and dropped separately for each instance",
        titled("<script>var W=WebAssembly;var m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,"
               "1,127,3,2,1,0,5,4,1,1,1,2,7,5,1,1,102,0,0,12,1,1,10,22,1,20,0,65,1,65,0,65,2,252,8,0,0,252,9,"
               "0,65,1,47,1,0,11,11,5,1,1,2,1,2])),a=new W.Instance(m).exports,b=new W.Instance(m).exports,"
               "r=[a.f()];try{a.f()}catch(e){r.push(e.name)}r.push(b.f());document.title=r.join();</script>"),
        "513,RuntimeError,513");
    oks("WebAssembly rejects mismatched data counts and bad i64 encodings",
        titled("<script>var W=WebAssembly;var a=new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,"
               "5,4,1,1,1,2,7,5,1,1,102,0,0,12,1,1,10,22,1,20,0,65,1,65,0,65,2,252,8,0,0,252,9,0,65,1,47,1,0,"
               "11,11,5,1,1,2,1,2]),b=new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,126,3,2,1,0,7,5,1,1,"
               "102,0,0,10,15,1,13,0,66,128,128,128,128,128,128,128,128,128,127,11]);a[a.indexOf(12)+2]=3;"
               "b[b.length-2]=2;document.title=[W.validate(a),W.validate(b)].join();</script>"),
        "false,false");
    oks("WebAssembly i64 arithmetic crosses safe integers and wraps at 64 bits",
        titled("<script>var W=WebAssembly;var add=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,"
               "0,0,0,1,7,1,96,2,126,126,1,126,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,124,"
               "11]))).exports.f,mul=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,7,1,"
               "96,2,126,126,1,126,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,126,11]))).exports.f,"
               "a=[add(9223372036854775807n,1n),mul(9007199254740993n,3n)];try{add(1,"
               "1n)}catch(e){a.push(e.name)}document.title=a.join();</script>"),
        "-9223372036854775808,27021597764222979,TypeError");
    oks("WebAssembly signed and unsigned i64 division and shifts",
        titled("<script>var W=WebAssembly;var d=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,7,1,96,2,126,126,1,126,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,127,"
               "11]))).exports.f,u=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,7,1,96,"
               "2,126,126,1,126,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,128,11]))).exports.f,"
               "r=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,7,1,96,2,126,126,1,126,3,"
               "2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,136,11]))).exports.f,a=[d(-7n,2n),u(-1n,2n),r(-1n,"
               "65n)];try{d(1n,0n)}catch(e){a.push(e.name)}document.title=a.join();</script>"),
        "-3,9223372036854775807,9223372036854775807,RuntimeError");
    oks("WebAssembly i64 data, signed constants, locals and loads",
        titled("<script>var W=WebAssembly;var f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,126,1,126,3,2,1,0,5,4,1,1,1,2,7,5,1,1,102,0,0,10,16,1,14,0,65,1,32,0,55,0,0,65,"
               "1,41,0,0,11]))).exports.f,c=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,"
               "1,5,1,96,0,1,126,3,2,1,0,7,5,1,1,102,0,0,10,15,1,13,0,66,128,128,128,128,128,128,128,128,128,"
               "127,11]))).exports.f,z=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,"
               "96,0,1,126,3,2,1,0,7,5,1,1,102,0,0,10,8,1,6,1,1,126,32,0,11]))).exports.f;"
               "document.title=[f(-1234567890123456789n),c(),z()].join();</script>"),
        "-1234567890123456789,-9223372036854775808,0");
    oks("WebAssembly i64 float conversions, bit reinterpretation and saturation",
        titled("<script>var W=WebAssembly;var a=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,124,1,126,3,2,1,0,7,5,1,1,102,0,0,10,7,1,5,0,32,0,189,11]))).exports.f,"
               "b=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,124,1,126,3,2,1,"
               "0,7,5,1,1,102,0,0,10,8,1,6,0,32,0,252,6,11]))).exports.f,"
               "c=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,126,1,127,3,2,1,"
               "0,7,5,1,1,102,0,0,10,7,1,5,0,32,0,167,11]))).exports.f;document.title=[a(1),b(Infinity),"
               "b(NaN),c(4294967295n)].join();</script>"),
        "4607182418800017408,9223372036854775807,0,-1");
    oks("WebAssembly descriptor hooks run once in property order",
        titled("<script>var W=WebAssembly,log='';var d={"
               "get address(){log+='a';return 'i32'},get initial(){log+='i';return 1},"
               "get maximum(){log+='x';return 2},get shared(){log+='s';return false},"
               "get mutable(){log+='m';return true},get value(){log+='v';return {toString(){log+='g';return 'i32'}}},"
               "get element(){log+='e';return {toString(){log+='t';return 'externref'}}}};"
               "var m=new W.Memory(d),t=new W.Table(d),g=new W.Global(d,3);g.value++;"
               "document.title=[log,m.buffer.byteLength,t.length,g.value].join()</script>"),
        "aixsetaixmvg,65536,1,4");
    oks("WebAssembly rejects an unknown table type before reading size or address",
        titled("<script>var s='';try{new WebAssembly.Table({element:'invalid',"
               "get address(){s+='a'},get initial(){s+='i'}})}catch(e){s+=e.name}document.title=s</script>"),
        "TypeError");
    oks("WebAssembly refuses invalid address types before reading the initial size",
        titled("<script>var s='',d={address:'invalid',element:'externref',get initial(){s+='i';return 1}};"
               "for(let C of [WebAssembly.Memory,WebAssembly.Table])try{new C(d)}catch(e){s+=e.name}"
               "document.title=s</script>"),"TypeErrorTypeError");
    oks("WebAssembly global and table accessors require their own receivers",
        titled("<script>var W=WebAssembly,g=W.Global.prototype,t=W.Table.prototype,"
               "v=Object.getOwnPropertyDescriptor(g,'value'),a=[];"
               "for(let f of [v.get,v.set,g.valueOf,Object.getOwnPropertyDescriptor(t,'length').get])"
               "try{f.call({},2)}catch(e){a.push(e.name)}document.title=a.join()</script>"),
        "TypeError,TypeError,TypeError,TypeError");
    oks("WebAssembly immutable globals expose their typed values",
        titled("<script>var W=WebAssembly;var g=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,6,6,1,126,0,66,123,11,7,5,1,1,103,3,0]))).exports.g,a=[g instanceof W.Global,g.valueOf()];"
               "try{g.value=9n}catch(e){a.push(e.name)}document.title=a.join();</script>"),
        "true,-5,TypeError");
    oks("WebAssembly Global defaults distinguish externref and anyfunc",
        titled("<script>var W=WebAssembly;var x=new W.Global({value:'externref',mutable:true}),"
               "y=new W.Global({value:'anyfunc',mutable:true}),a=[x.value===undefined,"
               "y.value===null];x.value=null;a.push(x.valueOf()===null);try{y.value=function(){}}catch(e){a.push(e.n"
               "ame)}document.title=a.join()</script>"),
        "true,true,true,TypeError");
    oks("WebAssembly mutable reference globals keep JS identity across Wasm writes",
        titled("<script>var W=WebAssembly;var e=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,"
               "96,1,111,1,111,3,2,1,0,6,6,1,111,1,208,111,11,7,9,2,1,103,3,0,1,102,0,0,10,10,1,8,0,32,0,36,0,35,0,"
               "11]))).exports,o={};document.title=[e.g.value===null,e.f(o)===o,e.g.value===o,e.f('text'),"
               "e.f(undefined)===undefined,e.g.value===undefined].join()</script>"),
        "true,true,true,text,true,true");
    oks("WebAssembly imported mutable reference globals share storage with the caller",
        titled("<script>var W=WebAssembly;var o={},g=new W.Global({value:'externref',mutable:true},o),"
               "m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,111,2,8,1,1,97,1,98,3,111,1,3,2,1,0,7,9,"
               "2,1,103,3,0,1,102,0,0,10,10,1,8,0,35,0,208,111,36,0,11])),e=new W.Instance(m,{a:{b:g}}).exports,"
               "a=[e.g===g,e.f()===o,g.value===null];try{new W.Instance(m,"
               "{a:{b:o}})}catch(x){a.push(x.name)}document.title=a.join()</script>"),
        "true,true,true,LinkError");
    oks("WebAssembly global.get initializes a new reference global from an immutable import",
        titled("<script>var W=WebAssembly;var m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,2,8,1,1,97,1,98,3,111,"
               "0,6,6,1,111,0,35,0,11,7,5,1,1,103,3,1])),f=function(x){return new W.Instance(m,"
               "{a:{b:x}}).exports.g.value},o={};document.title=[f(o)===o,f(null)===null,f(undefined)===undefined,"
               "f(12)].join()</script>"),
        "true,true,true,12");
    oks("WebAssembly ref.func in a global initializer shares its exported wrapper",
        titled("<script>var W=WebAssembly;var e=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,"
               "96,0,1,112,3,2,1,0,6,6,1,112,0,210,0,11,7,9,2,1,103,3,0,1,102,0,0,10,6,1,4,0,210,0,11]))).exports,"
               "m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,2,8,1,1,97,1,98,3,112,0,7,5,1,1,103,3,0])),"
               "f=function(x){return new W.Instance(m,{a:{b:x}}).exports.g.value},a=[e.g.value===e.f,e.f()===e.f,"
               "f(e.f)===e.f,f(null)===null];try{f(function(){})}catch(x){a.push(x.name)}document.title=a.join()</script>"),
        "true,true,true,true,LinkError");
    oks("WebAssembly rejects invalid ref.func, ref.null and immutable writes",
        titled("<script>var W=WebAssembly;document.title=[W.validate(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,"
               "112,3,2,1,0,6,6,1,112,0,210,1,11,7,9,2,1,103,3,0,1,102,0,0,10,6,1,4,0,210,0,11])),"
               "W.validate(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,112,3,2,1,0,6,6,1,111,0,210,0,11,7,9,2,1,"
               "103,3,0,1,102,0,0,10,6,1,4,0,210,0,11])),W.validate(new Uint8Array([0,97,115,109,1,0,0,0,6,6,1,111,0,208,"
               "112,11])),W.validate(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,111,1,111,3,2,1,0,6,6,1,111,0,208,"
               "111,11,7,9,2,1,103,3,0,1,102,0,0,10,10,1,8,0,32,0,36,0,35,0,11])),W.validate(new Uint8Array([0,97,115,"
               "109,1,0,0,0,6,13,1,112,0,80,0,0,0,0,0,0,0,0,11]))].join()</script>"),
        "false,false,false,false,false");
    oks("WebAssembly mutable imports stay live in both directions",
        titled("<script>var W=WebAssembly;var g=new W.Global({value:'i32',mutable:true},2),"
               "m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,2,8,1,1,97,1,98,3,127,1,"
               "3,2,1,0,7,9,2,1,103,3,0,1,102,0,0,10,13,1,11,0,35,0,65,1,106,36,0,35,0,11])),"
               "e=new W.Instance(m,{a:{b:g}}).exports;g.value=41;var a=[e.g===g,e.f(),g.value,"
               "W.Module.imports(m)[0].kind];try{new W.Instance(m,"
               "{a:{b:42}})}catch(err){a.push(err.name)}document.title=a.join();</script>"),
        "true,42,42,global,LinkError");
    oks("WebAssembly table exports preserve function identity, size and limits",
        titled("<script>var W=WebAssembly;var e=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,2,1,0,4,5,1,112,1,1,3,7,9,2,1,116,1,0,1,102,0,0,9,7,1,0,65,0,11,1,"
               "0,10,9,1,7,0,32,0,65,2,108,11]))).exports,t=e.t,a=[t.get(0)===e.f,t.get(0)(5),t.grow(1),"
               "t.length,t.get(1)===null];try{t.grow(2)}catch(err){a.push(err.name)}try{t.set(1,"
               "function(){})}catch(err){a.push(err.name)}document.title=a.join();</script>"),
        "true,10,1,2,true,RangeError,TypeError");
    oks("WebAssembly imported tables dispatch to functions from another instance",
        titled("<script>var W=WebAssembly;var t=new W.Table({initial:1,element:'anyfunc'}),"
               "f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,2,9,1,"
               "1,97,1,116,1,112,0,1,3,2,1,0,7,5,1,1,102,0,0,10,11,1,9,0,32,0,65,0,17,0,0,11])),"
               "{a:{t:t}}).exports.f;t.set(0,new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,"
               "1,6,1,96,1,127,1,127,3,2,1,0,4,5,1,112,1,1,3,7,9,2,1,116,1,0,1,102,0,0,9,7,1,0,65,0,11,1,0,10,"
               "9,1,7,0,32,0,65,2,108,11]))).exports.f);var a=[f(21)];t.set(0,null);"
               "try{f(1)}catch(e){a.push(e.name)}document.title=a.join();</script>"),
        "42,RuntimeError");
    oks("WebAssembly branch tables select labels and fall back to the default",
        titled("<script>var W=WebAssembly;var f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,21,1,19,0,2,64,2,64,32,0,14,1,0,1,11,65,7,"
               "15,11,65,9,11]))).exports.f;document.title=[f(0),f(1),f(-1)].join();</script>"),
        "7,9,9");
    oks("WebAssembly indirect calls use the table and trap on missing entries",
        titled("<script>var W=WebAssembly;var f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,3,2,0,0,4,4,1,112,0,2,7,5,1,1,102,0,1,9,7,1,0,65,0,11,1,0,10,19,2,"
               "7,0,32,0,65,1,106,11,9,0,65,41,32,0,17,0,0,11]))).exports.f,a=[f(0)];"
               "try{f(1)}catch(e){a.push(e.name)}try{f(2)}catch(e){a.push(e.name)}document.title=a.join();"
               "</script>"),
        "42,RuntimeError,RuntimeError");
    oks("WebAssembly fill and copy honour bounds and overlapping regions",
        titled("<script>var W=WebAssembly;var f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,2,1,0,5,4,1,1,1,2,7,5,1,1,102,0,0,10,28,1,26,0,65,0,65,21,65,2,252,"
               "11,0,32,0,65,0,65,2,252,10,0,0,32,0,47,1,0,11]))).exports.f,a=[f(1),f(65534)];"
               "try{f(65535)}catch(e){a.push(e.name)}document.title=a.join();</script>"),
        "5397,5397,RuntimeError");
    oks("Blob joins preserve arbitrary byte boundaries that resemble surrogate halves",
        titled("<script>var a=new Uint8Array([237,160,189]),b=new Uint8Array([237,184,135]);"
               "var blob=new Blob([a,new Blob([b]),a,b]);"
               "blob.arrayBuffer().then(function(buf){document.title=blob.size+'|'+new Uint8Array(buf).join()})</script>"),
        "12|237,160,189,237,184,135,237,160,189,237,184,135");
    oks("WebAssembly numeric globals preserve signed limits, floats and independent cells",
        titled("<script>var a=[8,127,0,65,128,128,128,128,120,11,126,1,66,128,128,128,128,128,128,128,128,128,127,11,"
               "125,0,67,0,0,192,63,11,124,0,68,0,0,0,0,0,0,0,128,11,"
               "127,1,65,255,127,11,126,0,66,63,11,125,1,67,0,0,128,127,11,124,0,68,0,0,0,0,0,0,248,127,11];"
               "var b=[0,97,115,109,1,0,0,0,6,a.length,...a,7,33,8];for(var i=0;i<8;i++)b.push(1,97+i,3,i);"
               "var W=WebAssembly,m=new W.Module(new Uint8Array(b)),x=new W.Instance(m).exports;"
               "var out=[x.a.value,x.b.value,x.c.value,Object.is(x.d.value,-0),x.e.value,x.f.value,"
               "x.g.value,Number.isNaN(x.h.value),typeof __wasmGlobals];x.e.value=9;"
               "out.push(x.e.value,new W.Instance(m).exports.e.value);document.title=out.join()</script>"),
        "-2147483648,-9223372036854775808,1.5,true,-1,63,Infinity,true,undefined,9,-1");
    oks("WebAssembly mixed global expressions restart at the section boundary",
        titled("<script>function make(t){var a=[8];for(var i=0;i<7;i++)a.push(127,1,65,i,11);a.push(...t);"
               "return new Uint8Array([0,97,115,109,1,0,0,0,6,a.length,...a,7,5,1,1,120,3,7])}"
               "var W=WebAssembly;function read(t){return new W.Instance(new W.Module(make(t))).exports.x.value}"
               "document.title=[read([127,0,65,9,65,5,107,11]),read([111,0,208,111,11])===null,"
               "W.validate(make([127,0,65,1,11,0])),W.validate(make([125,0,67,0,0,0,0])),"
               "W.validate(make([126,0,66,128,128,128,128,128,128,128,128,128,1,11])),"
               "W.validate(make([127,2,65,1,11])),W.validate(make([127,0,66,1,11])),"
               "W.validate(make([127,0,65,0,65,1,11]))].join()</script>"),
        "4,true,false,false,false,false,false,false");
    oks("WebAssembly keeps mixed imports in order and repeats observable lookups",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,"
               "2,37,5,1,109,1,120,0,0,1,109,1,116,1,112,1,1,3,1,109,1,103,3,127,0,1,109,1,109,2,1,1,2,1,109,1,120,0,0,"
               "7,21,5,1,97,0,0,1,103,3,0,1,109,2,0,1,116,1,0,1,98,0,1]);"
               "var mod=new W.Module(b),r='',k=0,mem=new W.Memory({initial:1,maximum:2}),"
               "tab=new W.Table({element:'anyfunc',initial:1,maximum:2});"
               "var env={get x(){r+='x';var v=++k;return function(){return v}},get g(){r+='g';return 19},"
               "get t(){r+='t';return tab},get m(){r+='m';return mem}};"
               "var desc=W.Module.imports(mod);desc[0].name='other';b.fill(0);"
               "var e=new W.Instance(mod,{get m(){r+='.';return env}}).exports;"
               "document.title=[r,e.a(),e.b(),e.g.value,e.t===tab,e.m===mem,W.Module.imports(mod).map(d=>d.name).join(''),"
               "typeof __wasmImports].join()</script>"),
        ".x.t.g.m.x,1,2,19,true,true,xtgmx,undefined");
    oks("WebAssembly checks import names, limits, types and the entire section before linking",
        titled("<script>function valid(a){return WebAssembly.validate(new Uint8Array([0,97,115,109,1,0,0,0,1,4,1,96,0,0,"
               "2,a.length,...a,0,1,0]))}function one(a){return valid([1,0,0,...a])}"
               "document.title=[valid([0]),one([0,0]),one([0,1]),one([0,128]),one([1,112,1,3,2]),one([1,111,0,2]),"
               "one([3,127,2]),one([3,123,0]),one([2,0,128,128,4]),one([2,0,129,128,4]),"
               "valid([2,0,0,2,0,1,0,0,2,0,1]),valid([1,1,128,0,0,0]),valid([1,0,3,97,98,99,0]),"
               "one([0,0,0]),one([4,0,0])].join()</script>"),
        "true,true,false,false,false,true,false,false,true,false,false,false,false,false,false");
    oks("WebAssembly exports preserve full names, aliases and order across repeated reads",
        titled("<script>var W=WebAssembly,m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,5,3,1,0,1,"
               "7,18,4,0,2,0,1,0,2,0,2,0,97,2,0,2,195,169,2,0]));"
               "var x=W.Module.exports(m),e=new W.Instance(m).exports;x[0].name='changed';"
               "document.title=[W.Module.exports(m).map(a=>a.name.length).join(''),x[3].kind,"
               "e['']===e[String.fromCharCode(0)],e['']===e[x[3].name],typeof __wasmExports].join()</script>"),
        "0121,memory,true,true,undefined");
    oks("WebAssembly exports reject duplicate, truncated and out of range entries",
        titled("<script>function check(a){return WebAssembly.validate(new Uint8Array([0,97,115,109,1,0,0,0,"
               "5,3,1,0,1,7,a.length,...a,0,1,0]))}"
               "document.title=[check([0]),check([1,0,2,0]),check([2,0,2,0,0,2,0]),check([1,0,2,1]),"
               "check([1,0,3,0]),check([1,0,4,0]),check([1,1,255,2,0]),check([1,0,2,128]),"
               "check([1,0,2,0,0]),check([1,0,2,128,128,128,128,16])].join()</script>"),
        "true,true,false,false,false,false,false,false,false,false");
    oks("WebAssembly reads packed parameters and results even on import-only modules",
        titled("<script>var W=WebAssembly,b=new Uint8Array([0,97,115,109,1,0,0,0,"
               "1,11,2,96,0,0,96,3,127,124,111,1,127,2,7,1,1,109,1,102,0,1,7,5,1,1,102,0,0]);"
               "var m=new W.Module(b),o={},h={m:{f:function(a,b,c){return (c===o?a+b:0)+0.8}}};"
               "b.fill(0);var f=new W.Instance(m,h).exports.f;"
               "document.title=[f.length,f(3.75,1.25,o),typeof __wasmTypes].join()</script>"),
        "3,5,undefined");
    oks("WebAssembly validates even unused signatures within the declared type section",
        titled("<script>function test(t){return WebAssembly.validate(new Uint8Array([0,97,115,109,1,0,0,0,1,t.length]"
               ".concat(t,[0,1,0])))}document.title=[test([0]),test([1,96,0,0]),test([1,96,128,0,129,0,112]),"
               "test([1,96,1,127]),test([1,96,0,1]),test([1,96,0,0,0]),test([1,96,0,1,0]),test([1,96,1,123,0]),"
               "test([1,96,0,2,127,127]),test([1,95,0,0]),test([1,96,128,128,128,128,16,0]),"
               "test([1,96,32].concat(Array(32).fill(126),[0])),test([1,96,33].concat(Array(33).fill(126),[0]))]"
               ".join()</script>"),
        "true,true,true,false,false,false,false,false,false,false,false,true,false");
    oks("WebAssembly start requires a parameterless void function at the selected index",
        titled("<script>function ok(i){return WebAssembly.validate(new Uint8Array([0,97,115,109,1,0,0,0,"
               "1,12,3,96,1,127,0,96,0,1,127,96,0,0,3,4,3,0,1,2,8,1,i,"
               "10,12,3,2,0,11,4,0,65,1,11,2,0,11]))}document.title=[ok(0),ok(1),ok(2),ok(3)].join()</script>"),
        "false,false,true,false");
    oks("WebAssembly names preserve a BOM, embedded zero, accented text and non-BMP characters",
        titled("<script>var W=WebAssembly,a=[239,187,191,0,195,169,240,159,152,131],"
               "b=new Uint8Array([0,97,115,109,1,0,0,0,0,12,10,...a,42,0,2,0,9]),m=new W.Module(b);"
               "var key=String.fromCodePoint(65279,0,233,128515);"
               "document.title=[new Uint8Array(W.Module.customSections(m,key)[0])[0],"
               "new Uint8Array(W.Module.customSections(m,'')[0])[0],typeof __wasmName].join()</script>"),
        "42,9,undefined");
    oks("WebAssembly names reject invalid UTF-8 and cannot borrow a following section's bytes",
        titled("<script>var W=WebAssembly;function name(a){return W.validate(new Uint8Array([0,97,115,109,1,0,0,0,"
               "0,a.length+1,a.length,...a,0,1,0]))}document.title=[name([97]),name([128]),name([192,128]),"
               "name([224,128,128]),name([237,160,128]),name([244,144,128,128]),name([240,159,152]),"
               "name([244,143,191,191])].join()</script>"),
        "true,false,false,false,false,false,false,true");
    oks("WebAssembly objects identify their kinds through Object.prototype.toString",
        titled("<script>var W=WebAssembly,m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0]));"
               "document.title=[W,m,new W.Instance(m),new W.Memory({initial:0}),"
               "new W.Table({element:'externref',initial:0}),new W.Global({value:'i32'},0)]"
               ".map(function(x){return Object.prototype.toString.call(x)}).join()</script>"),
        "[object WebAssembly],[object WebAssembly.Module],[object WebAssembly.Instance],"
        "[object WebAssembly.Memory],[object WebAssembly.Table],[object WebAssembly.Global]");
    oks("WebAssembly validates the selected bytes and snapshots a module",
        titled("<script>var W=WebAssembly;var a=new Uint8Array([19,0,97,115,109,1,0,0,0,1,7,1,96,2,127,127,1,"
               "127,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,106,11,8]).subarray(1,40),v=W.validate(a),"
               "m=new W.Module(a);a[0]=1;document.title=[v,W.validate(a),W.Module.exports(m)[0].name,"
               "new W.Instance(m).exports.f(17,25)].join();</script>"),
        "true,false,f,42");
    oks("WebAssembly branches and loops obey the operand stack",
        titled("<script>var W=WebAssembly;var countdown=new W.Instance(new W.Module(new Uint8Array([0,97,115,"
               "109,1,0,0,0,1,6,1,96,1,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,26,1,24,0,2,64,3,64,32,0,69,13,1,"
               "32,0,65,1,107,33,0,12,0,11,11,32,0,11]))).exports.f,"
               "choose=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,"
               "3,2,1,0,7,5,1,1,102,0,0,10,14,1,12,0,32,0,4,127,65,3,5,65,4,11,11]))).exports.f;"
               "document.title=[countdown(9),choose(0),choose(1)].join();</script>"),
        "0,4,3");
    oks("WebAssembly export getters check their receiver, function metadata and linking use real callables",
        titled("<script>let W=WebAssembly,m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,"
               "127,1,127,2,13,1,3,101,110,118,5,116,119,105,99,101,0,0,3,2,1,0,7,5,1,1,102,0,1,10,11,1,9,0,"
               "32,0,16,0,65,1,106,11]));function twice(x){return x*2}twice.apply=null;"
               "let i=new W.Instance(m,{env:{twice:twice}}),f=i.exports.f,get=Object.getOwnPropertyDescriptor(W.Instance.prototype,'exports').get;"
               "let log=[get.call(i)===i.exports,!i.hasOwnProperty('exports'),f.name,f.length,f(20)];"
               "for(let g of [()=>get.call({}),()=>new f(),()=>new W.Instance(m,{env:null})])"
               "try{g()}catch(e){log.push(e.name)}document.title=log.join()</script>"),
        "true,true,1,1,41,TypeError,TypeError,TypeError");
    oks("WebAssembly links imports and rejects missing functions",
        titled("<script>var W=WebAssembly;var m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,"
               "127,1,127,2,13,1,3,101,110,118,5,116,119,105,99,101,0,0,3,2,1,0,7,5,1,1,102,0,1,10,11,1,9,0,"
               "32,0,16,0,65,1,106,11])),s='';try{new W.Instance(m,"
               "{env:{}})}catch(e){s=e.name}document.title=[s,W.Module.imports(m)[0].name,new W.Instance(m,"
               "{env:{twice:function(x){return x*2}}}).exports.f(20)].join();</script>"),
        "LinkError,twice,41");
    oks("WebAssembly globals are isolated and floating point calls work",
        titled("<script>var W=WebAssembly;var m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,"
               "1,127,3,2,1,0,6,6,1,127,1,65,0,11,7,5,1,1,102,0,0,10,13,1,11,0,35,0,65,1,106,36,0,35,0,11])),"
               "a=new W.Instance(m),c=new W.Instance(m),mul=new W.Instance(new W.Module(new Uint8Array([0,97,"
               "115,109,1,0,0,0,1,7,1,96,2,124,124,1,124,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,162,"
               "11]))).exports.f;document.title=[a.exports.f(),a.exports.f(),c.exports.f(),mul(1.5,3)].join();"
               "</script>"),
        "1,2,1,4.5");
    oks("WebAssembly locals and operands fit on both sides of the small stack boundary",
        titled("<script>var W=WebAssembly;function run(n){var f=new W.Instance(new W.Module(new Uint8Array(["
               "0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,7,5,1,1,102,0,0,"
               "10,11,1,9,1,n,127,32,n-1,65,29,106,11]))).exports.f;return f()+f()}"
               "document.title=[run(1),run(62),run(63),run(100)].join()</script>"),"58,58,58,58");
    oks("WebAssembly short exports read memory after converting arguments",
        titled("<script>var W=WebAssembly,e=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,2,1,0,5,4,1,1,1,2,7,11,2,1,102,0,0,3,109,101,109,2,0,10,9,1,7,0,32,"
               "0,40,2,0,11]))).exports,r=[];var x={valueOf(){r.push(e.f(0),e.mem.grow(1));"
               "new Int32Array(e.mem.buffer)[16384]=73;return 65536}};r.push(e.f(x,999),e.f.length);"
               "try{e.f({valueOf(){throw new Error('stop')}})}catch(err){r.push(err.message)}"
               "r.push(e.f(65536));document.title=r.join()</script>"),"0,1,73,1,stop,73");
    oks("WebAssembly three arguments convert left to right and ignore extras",
        titled("<script>var W=WebAssembly,f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,8,1,96,3,127,127,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,12,1,10,0,32,0,32,1,106,32,2,107,11]))).exports.f;"
               "var s='';function v(i){return {valueOf(){s+=i;return i}}}"
               "document.title=[f(v(4),v(6),v(3),v(9)),s,f.length,f(8)].join()</script>"),"7,463,3,8");
    oks("WebAssembly memory, data, growth, stores and bounds",
        titled("<script>var W=WebAssembly;var m=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,6,1,96,1,127,1,127,3,2,1,0,5,4,1,1,1,2,7,11,2,1,102,0,0,3,109,101,109,2,0,10,9,1,7,0,32,"
               "0,40,2,0,11,11,10,1,0,65,0,11,4,42,0,0,0]))).exports,a=[m.f(0),m.mem.grow(1),"
               "m.mem.buffer.byteLength,m.f(0)];"
               "try{m.f(131070)}catch(e){a.push(e.name)}try{m.mem.grow(1)}catch(e){a.push(e.name)}var store=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,1,6,1,96,1,127,1,127,3,2,1,0,5,4,1,1,1,2,7,5,1,1,102,0,0,10,16,1,14,0,65,0,32,0,54,2,0,65,0,40,2,0,11]))).exports.f;a.push(store(-123));document.title=a.join();</script>"),
        "42,1,131072,42,RuntimeError,RangeError,-123");
    oks("WebAssembly checks invalid lengths, sections, local indices and stack types",
        titled("<script>var W=WebAssembly;var a=[new Uint8Array([0,97,115,109,1,0,0,0]),new Uint8Array([0,97,"
               "115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,7,5,1,1,102,0,0,10,5,1,3,0,106,11]),"
               "new Uint8Array([0,97,115,109,1,0,0,0,1,7,1,96,2,127,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,9,1,"
               "7,0,32,0,32,1,106]),new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,1,5,1,96,0,1,127]),"
               "new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,7,5,1,1,102,0,0,10,6,1,4,0,32,1,"
               "11]),new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,124,3,2,1,0,7,5,1,1,102,0,0,10,6,1,4,0,"
               "65,0,11]),new Uint8Array([0,97,115,109,1,0,0,0,1,128,128,128,128,128,0]),new Uint8Array([0,97,"
               "115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,7,5,1,1,102,0,0,10,6,1,4,0,12,1,"
               "11])].map(function(x){return +W.validate(x)});try{new W.Module(new Uint8Array([0,97,115,109,1,"
               "0,0,0,1,5,1,96,0,1,127,3,2,1,0,7,5,1,1,102,0,0,10,5,1,3,0,106,"
               "11]))}catch(e){a.push(e instanceof W.CompileError)}document.title=a.join();</script>"),
        "1,0,0,0,0,0,0,0,true");
    oks("WebAssembly execution traps leave the page callable",
        titled("<script>var W=WebAssembly;var f=new W.Instance(new W.Module(new Uint8Array([0,97,115,109,1,0,"
               "0,0,1,7,1,96,2,127,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,109,"
               "11]))).exports.f,a=[];try{f(1,0)}catch(e){a.push(e.name)}try{f(-2147483648,"
               "-1)}catch(e){a.push(e.name)}a.push(f(9,3));document.title=a.join();</script>"),
        "RuntimeError,RuntimeError,3");
    oks("WebAssembly custom sections expose copies",
        titled("<script>var W=WebAssembly;var m=new W.Module(new Uint8Array([0,97,115,109,1,0,0,0,0,7,4,116,"
               "101,115,116,77,88])),x=W.Module.customSections(m,'test')[0];"
               "document.title=new Uint8Array(x)[1];</script>"),
        "88");
    oks("WebAssembly promises return the proper module and instance shapes",
        titled("<script>var W=WebAssembly;W.instantiate(new Uint8Array([0,97,115,109,1,0,0,0,1,7,1,96,2,127,"
               "127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,106,"
               "11])).then(function(p){return W.instantiate(p.module)}).then(function(i){document.title=i.exports.f(10,14)}).catch(function(e){document.title=String(e)});</script>"),
        "24");
    oks("WebAssembly accepts a wasm Response",
        titled("<script>var W=WebAssembly;"
               "W.instantiateStreaming(Promise.resolve(new Response(new Uint8Array([0,97,115,109,1,0,0,0,1,7,"
               "1,96,2,127,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,106,11]),"
               "{headers:{'Content-Type':'application/wasm'}}))).then(function(p){document.title=p.instance.exports.f(11,2)}).catch(function(e){document.title=String(e)});</script>"),
        "13");

    /* --- the document itself ---------------------------------------------- */
    load("<html><head><title>a title</title></head><body>"
         "<h1 id=head>heading</h1><p id=body class=note>words</p>"
         "<p>more words</p></body></html>");

    int head = dom_by_id(&page, "head");
    ok("an element can be found by its id", head >= 0);
    oks("and it is the one that was asked for", dom_tag_name(&page, head), "h1");
    oks("and its text is what was between its tags", content_of(head), "heading");

    int para = dom_by_id(&page, "body");
    oks("an attribute comes back as it was written",
        dom_attr(&page, para, "class"), "note");
    ok("and one that is not there comes back as nothing",
       dom_attr(&page, para, "data-nothing") == 0);

    /* --- changing one ------------------------------------------------------
     *
     * The case that mattered: an element that already had an attribute could
     * not be given another one, because the attributes of an element are one
     * run and only the newest element has room after its own. A script
     * setting a class on an element that had none is the commonest thing a
     * script does, and it was quietly refused. */
    ok("an attribute can be changed", dom_attr_set(&page, para, "class", "lit"));
    oks("and the change is what comes back", dom_attr(&page, para, "class"), "lit");

    ok("a longer value is taken too",
       dom_attr_set(&page, para, "class", "considerably-longer"));
    oks("and it is not truncated",
        dom_attr(&page, para, "class"), "considerably-longer");

    ok("an element with no such attribute can be given one",
       dom_attr_set(&page, head, "class", "added"));
    oks("and it is there afterwards", dom_attr(&page, head, "class"), "added");
    oks("and the attribute it already had is untouched",
        dom_attr(&page, head, "id"), "head");

    /* And the element next door did not move with it. */
    oks("and so is the one next to it", dom_attr(&page, para, "class"),
        "considerably-longer");

    dom_set_text(&page, head, "replaced", 8);
    oks("an element's text can be replaced", content_of(head), "replaced");

    /* --- whitespace, which is content or is not depending on what is beside it */
    {
        load("<body><p><a>Gmail</a> <a>Images</a></p>"
             "<div>one</div>  <div>two</div>"
             "<p>  lots   of   room  </p></body>");

        oks("a space between two inline things separates them",
            content_of(dom_by_tag(&page, T_P, 0)), "Gmail Images");

        /* After a block the line has already ended, so the space would sit
           at the start of the next line where it is dropped anyway. */
        oks("and one after a block element is not kept",
            content_of(dom_by_tag(&page, T_DIV, 1)), "two");

        /* What is inside an element is left exactly as written; collapsing
           runs is the line breaker's business, not the parser's. */
        ok("and a run inside an element is left for the line breaker",
           content_of(dom_by_tag(&page, T_P, 1))[0] != 0);
    }

    /* --- a script on the page ---------------------------------------------- */
    {
        load("<html><head><title>before</title></head><body>"
             "<h1 id=head>before</h1><p id=sum>nothing</p>"
             "<div id=box>a box</div><p>plain</p>"
             "<script>"
             "var t = 0;"
             "for (var i = 1; i <= 10; i++) t = t + i;"
             "document.getElementById('head').textContent = 'after';"
             "document.getElementById('sum').textContent = 'sum ' + t;"
             "document.getElementById('box').className = 'lit';"
             "document.title = 'changed';"
             "</script></body></html>");

        char err[128];
        int changed = 0;
        int ran = run_scripts(&page, err, (int)sizeof(err), &changed);

        ok("a script on the page runs", ran == 1);
        oks("and says nothing went wrong", err, "");
        ok("and says it changed the document", changed == 1);

        oks("an element it wrote to says what it wrote",
            content_of(dom_by_id(&page, "head")), "after");
        oks("including a number it worked out",
            content_of(dom_by_id(&page, "sum")), "sum 55");
        oks("a class it set is on the element",
            dom_attr(&page, dom_by_id(&page, "box"), "class"), "lit");
        oks("and the title it set is the document's",
            page.title >= 0 ? page.arena + page.title : "", "changed");

        /* Nothing it did not touch moved. */
        int last = dom_by_tag(&page, T_P, 1);
        oks("and an element it never named is as it was",
            content_of(last), "plain");
    }

    /* --- reading the document back ----------------------------------------- */
    {
        load("<body><p id=one>first</p><p>second</p><p>third</p>"
             "<script>"
             "var ps = document.getElementsByTagName('p');"
             "document.getElementById('one').textContent = 'of ' + ps.length;"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("a script can count the elements of a kind",
            content_of(dom_by_id(&page, "one")), "of 3");
    }

    /* --- and what it is told it cannot do ------------------------------------ */
    {
        load("<body><p id=x>here</p>"
             "<script>document.getElementById('nope').textContent = 'no';</script>"
             "</body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);

        /* Reaching into nothing is an error, and the page says so rather
           than carrying on as though it had worked. */
        ok("writing to an element that is not there is an error", err[0] != 0);
        oks("and the rest of the document is untouched",
            content_of(dom_by_id(&page, "x")), "here");
    }

    {
        load("<body><p id=x>here</p><script>this is not javascript;;;</script></body>");
        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        ok("a script that will not parse is reported", err[0] != 0);
        oks("and the page is still the page", content_of(dom_by_id(&page, "x")), "here");
    }

    {
        load("<body><p id=x>here</p></body>");
        char err[128];
        int changed = 0;
        int ran = run_scripts(&page, err, (int)sizeof(err), &changed);
        ok("a page with no script costs nothing", ran == 0 && changed == 0);
    }

    /* --- a page that can be clicked on ---------------------------------------
     *
     * The world stays open once the scripts have run, which is the whole
     * point of it: a handler is a piece of a program that runs after the
     * program has finished, and before this there was nothing left for one
     * to run in.
     */
    {
        load("<body><button id=b onclick=\"document.getElementById('out')"
             ".textContent = 'clicked'\">press</button>"
             "<p id=out>nothing</p></body>");

        char err[128];
        int changed = 0;
        int ran = run_scripts(&page, err, (int)sizeof(err), &changed);

        ok("a page whose only script is a handler attribute still opens one",
           ran == 0 && jsdom_live());
        oks("and nothing has happened to it yet",
            content_of(dom_by_id(&page, "out")), "nothing");

        jsdom_click(dom_by_id(&page, "b"));
        oks("until it is clicked",
            content_of(dom_by_id(&page, "out")), "clicked");
        ok("and the browser is told it has to lay the page out again",
           jsdom_changed() == 1);
    }

    /* A listener put on by a script, fired long after that script returned,
       counting in a variable that had to survive with it. */
    {
        load("<body><div id=outer><span id=inner>x</span></div>"
             "<p id=out>0</p>"
             "<script>"
             "var n = 0;"
             "document.getElementById('outer').addEventListener('click',"
             " function(e){ n = n + 1;"
             " document.getElementById('out').textContent = 'n ' + n; });"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("a listener does not fire merely for being registered",
            content_of(dom_by_id(&page, "out")), "0");

        jsdom_click(dom_by_id(&page, "inner"));
        oks("a click on a child reaches a listener on its parent",
            content_of(dom_by_id(&page, "out")), "n 1");

        jsdom_click(dom_by_id(&page, "inner"));
        oks("and the variable it counts in outlived the script that made it",
            content_of(dom_by_id(&page, "out")), "n 2");
    }

    /* Which element was hit, rather than which one is listening. */
    {
        load("<body><div id=outer><span id=inner>x</span></div><p id=out>?</p>"
             "<script>"
             "document.getElementById('outer').addEventListener('click',"
             " function(e){ document.getElementById('out').textContent ="
             " e.target.id; });"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        jsdom_click(dom_by_id(&page, "inner"));
        oks("the event names the element that was actually clicked",
            content_of(dom_by_id(&page, "out")), "inner");
    }

    /* The two answers a click can get, which are the whole behaviour of a
       link that is really a button. */
    {
        load("<body><a id=a href='/next' onclick=\"event.preventDefault()\">"
             "go</a></body>");
        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        ok("a handler that refuses the default says so",
           jsdom_click(dom_by_id(&page, "a")) == 1);
    }
    {
        load("<body><a id=a href='/next'>go</a>"
             "<script>document.getElementById('a').addEventListener('click',"
             " function(e){ });</script></body>");
        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        ok("and one that merely looks at it does not",
           jsdom_click(dom_by_id(&page, "a")) == 0);
    }
    /* A click with ctrl held says so: a page's router keeps a plain click
       for itself and leaves that one to the browser, which opens the link
       in a window of its own. */
    {
        load("<body><a id=a href='/next'>go</a><p id=out>none</p>"
             "<script>document.getElementById('a').addEventListener('click', function (e) {"
             " document.getElementById('out').textContent = e.ctrlKey + ' ' + e.shiftKey;"
             " if (!e.ctrlKey) e.preventDefault(); });</script></body>");
        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        ok("a click with ctrl held is left to the browser by a page's router",
           jsdom_click_with(dom_by_id(&page, "a"), 0, 0, 1, 0) == 0);
        oks("and the page is told ctrl was held, and not shift",
            content_of(dom_by_id(&page, "out")), "true false");
        ok("a plain click it keeps for itself", jsdom_click(dom_by_id(&page, "a")) == 1);
        oks("and that one held neither", content_of(dom_by_id(&page, "out")), "false false");
    }
    /* The right button: the page hears contextmenu, as a MouseEvent on the
       element with button 2, and one that draws its own menu prevents it,
       so the browser opens none of its own. */
    {
        load("<body><a id=a href='/next'>go</a><p id=b>plain</p><p id=out>none</p><p id=up>none</p>"
             "<script>document.getElementById('a').addEventListener('contextmenu', function (e) {"
             " document.getElementById('out').textContent = e.type + ' ' + e.button + ' ' + (e instanceof MouseEvent)"
             " + ' ' + e.isTrusted + ' ' + e.cancelable; e.preventDefault(); });"
             "document.addEventListener('contextmenu', function (e) {"
             " document.getElementById('up').textContent = 'heard ' + e.target.id; });"
             "</script></body>");
        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        ok("a page that draws its own menu prevents the browser's",
           jsdom_context_menu(dom_by_id(&page, "a"), 4, 4) == 1);
        oks("and was told it was the right button, as a mouse event",
            content_of(dom_by_id(&page, "out")), "contextmenu 2 true true true");
        ok("one that only listens leaves the browser its menu",
           jsdom_context_menu(dom_by_id(&page, "b"), 4, 30) == 0);
        oks("and heard it bubble up to the document", content_of(dom_by_id(&page, "up")), "heard b");
    }
    /* A double click: dblclick, a MouseEvent with detail 2, bubbling to the
       document. */
    {
        load("<body><p id=w>word</p><p id=out>none</p>"
             "<script>document.addEventListener('dblclick', function (e) {"
             " document.getElementById('out').textContent = e.type + ' ' + e.detail + ' ' + e.button + ' '"
             " + (e instanceof MouseEvent) + ' ' + e.target.id; });</script></body>");
        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        jsdom_dblclick(dom_by_id(&page, "w"), 4, 4);
        oks("a double click is told as dblclick with detail 2, from the element it was on",
            content_of(dom_by_id(&page, "out")), "dblclick 2 0 true w");
    }
    /* window.open opens a window only in the reader's own click or key, as
       a popup blocker has it, and one a click. */
    {
        jsdom_at("https://site.test/dir/page");
        opened[0] = 0;
        jsdom_windows_with(fake_open);
        load("<body><p id=early>none</p><p id=out>none</p>"
             "<button id=b onclick=\"var w = window.open('next', '_blank');"
             " document.getElementById('out').textContent = (w === null) + ' ' + (w && w.closed);"
             " window.open('again');\">open</button>"
             "<script>document.getElementById('early').textContent = String(window.open('/at-load'));</script></body>");
        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        ok("a window asked for as the page loads is refused, and none opens",
           opened[0] == 0 && w_same(content_of(dom_by_id(&page, "early")), "null"));
        jsdom_click(dom_by_id(&page, "b"));
        oks("one asked for in the reader's click opens, at its address made whole, and only the first",
            opened, "https://site.test/dir/next");
        oks("and the page is given something that stands for it", content_of(dom_by_id(&page, "out")), "false false");
        jsdom_windows_with(0);
        jsdom_at("");
    }

    {
        load("<body><div id=outer><span id=inner>x</span></div><p id=out>no</p>"
             "<script>"
             "document.getElementById('outer').addEventListener('click',"
             " function(e){ document.getElementById('out').textContent ="
             " 'reached'; });"
             "document.getElementById('inner').addEventListener('click',"
             " function(e){ e.stopPropagation(); });"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        jsdom_click(dom_by_id(&page, "inner"));
        oks("a handler that stops the event keeps it from the parent",
            content_of(dom_by_id(&page, "out")), "no");
    }

    {
        load("<body><p id=out>no</p>"
             "<script>document.addEventListener('DOMContentLoaded',"
             " function(){ document.getElementById('out').textContent ="
             " 'ready'; });</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("a page waiting to be told the document is ready is told",
            content_of(dom_by_id(&page, "out")), "ready");
    }

    /* A handler that throws is the page's problem and not the browser's: it
       is reported, and the click after it still works. */
    {
        load("<body><p id=out>fine</p>"
             "<button id=b onclick=\"nothing.at.all()\">press</button>"
             "</body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        jsdom_click(dom_by_id(&page, "b"));
        ok("a handler that throws is reported", jsdom_error()[0] != 0);
        ok("and the world is still running afterwards", jsdom_live());
        oks("and the page is still the page",
            content_of(dom_by_id(&page, "out")), "fine");
    }

    /* --- changing the shape of it --------------------------------------------
     *
     * Rewriting the words in a box is about a third of what a page asks a
     * script for. The rest is adding a row, taking one out, and moving one.
     */
    {
        load("<body><ul id=list><li>a</li></ul>"
             "<script>"
             "var li = document.createElement('li');"
             "li.textContent = 'b';"
             "document.getElementById('list').appendChild(li);"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("an element a script made and added is in the document",
            content_of(dom_by_id(&page, "list")), "ab");
        ok("and the page has to be laid out again for it", changed == 1);
    }

    {
        load("<body><ul id=list><li id=one>a</li><li>b</li></ul>"
             "<script>document.getElementById('list').removeChild("
             "document.getElementById('one'));</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("one taken out is gone",
            content_of(dom_by_id(&page, "list")), "b");
    }

    {
        load("<body><ul id=list><li id=two>b</li></ul>"
             "<script>var l = document.getElementById('list');"
             "var li = document.createElement('li');"
             "li.textContent = 'a';"
             "l.insertBefore(li, document.getElementById('two'));"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("and one put before another is before it, not after",
            content_of(dom_by_id(&page, "list")), "ab");
    }

    /* Appending something that is already somewhere moves it. A browser that
       copied instead would leave the page with two of everything a script
       ever reordered. */
    {
        load("<body><div id=a><span id=s>x</span></div><div id=b>-</div>"
             "<script>document.getElementById('b').appendChild("
             "document.getElementById('s'));</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("a node appended elsewhere leaves where it was",
            content_of(dom_by_id(&page, "a")), "");
        oks("and is where it was put",
            content_of(dom_by_id(&page, "b")), "-x");
    }

    /* The one that is not a wrong answer but a machine that stops: a ring is
       not a tree, and everything that walks one walks it forever. */
    {
        load("<body><div id=outer><div id=inner>x</div></div>"
             "<script>document.getElementById('inner').appendChild("
             "document.getElementById('outer'));</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("an element put inside its own child is refused",
            content_of(dom_by_id(&page, "outer")), "x");
    }

    {
        load("<body><div id=d class='one two'>x</div>"
             "<script>var d = document.getElementById('d');"
             "d.classList.add('three');"
             "d.classList.remove('one');"
             "document.title = d.className + '|' + d.classList.contains('two')"
             " + '|' + d.classList.toggle('two');</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("classList adds, removes, asks and toggles",
            page.title >= 0 ? page.arena + page.title : "",
            "two three|true|false");
    }
    oks("link feature checks let module preload fallbacks run",
        titled("<script>var l=document.createElement('link'),r=l.relList;"
               "document.title=[r instanceof DOMTokenList,r===l.relList,r.supports('StyleSheet'),"
               "r.supports('modulepreload'),r.supports('unknown')].join(' ');</script>"),
        "true true true false false");
    oks("token lists validate atomically, skip duplicates and keep replacement order",
        titled("<b id=el class='one two one three'></b><script>"
               "var cl=document.getElementById('el').classList,checks=[cl.length,cl.item(2),cl[3]===undefined];"
               "try{cl.add('partial','bad name')}catch(e){checks.push(e.name)}"
               "try{cl.remove('two','')}catch(e){checks.push(e.name)}"
               "cl.replace('one','new');checks.push(cl.value);cl.replace('new','three');"
               "checks.push(cl.value,[...cl.keys()].join(','),[...cl.entries()][1].join(':'));"
               "document.title=checks.join('|');</script>"),
        "3|three|true|InvalidCharacterError|SyntaxError|new two three|three two|0,1|1:two");
    oks("relation tokens track rel independently of CSS classes",
        titled("<a id=L class=card rel='prev next'></a><script>"
               "var link=document.getElementById('L'),r=link.relList,seen=[];"
               "r.remove('prev');r.add('help');r.forEach(x=>seen.push(x));"
               "var first=[r.length,r.item(0),r[1],link.rel,r.supports('NOOPENER')];"
               "link.relList='external';r.toggle('external');r.value='tag';"
               "document.title=first.concat(seen,[link.classList.value,r===link.relList,"
               "r.contains('tag'),link.getAttribute('rel')]).join('|');</script>"),
        "2|next|help|next help|true|next|help|card|true|true|tag");

    {
        load("<body><div id=d></div><script>"
             "var s = document.getElementById('d').style;"
             "s.setProperty('--Brand', 'red', 'important');"
             "s.setProperty('--brand', 'blue');"
             "s.setProperty('COLOR', 'green');"
             "document.title = [s.item(0), s[1], s.item(2), s.getPropertyValue('Color'),"
             "s.getPropertyValue('--Brand'), s.getPropertyValue('--brand'),"
             "s.getPropertyPriority('--Brand'), s.getPropertyPriority('--brand'),"
             "s.removeProperty('--Brand'), s.getPropertyValue('--brand'), s.length].join('|');"
             "</script></body>");
        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("custom properties keep their case and ordinary names fold",
            page.title >= 0 ? page.arena + page.title : "",
            "--Brand|--brand|color|green|red|blue|important||red|blue|2");
    }

    {
        load("<body><div id=d><span>a</span><span id=s>b</span></div>"
             "<script>var s = document.getElementById('s');"
             "document.title = s.parentNode.id + ' ' +"
             " document.getElementById('d').children.length;</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("a script can walk from a node to the one that holds it",
            page.title >= 0 ? page.arena + page.title : "", "d 2");
    }

    /* --- and later -----------------------------------------------------------
     *
     * Real time, against the machine's own clock, because a timer that fires
     * when it is asked to rather than when it is due would pass any test
     * written with a fake one.
     */
    {
        load("<body><p id=out>waiting</p>"
             "<script>setTimeout(function(){"
             " document.getElementById('out').textContent = 'later'; },"
             " 300);</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("a timer has not run merely for being set",
            content_of(dom_by_id(&page, "out")), "waiting");
        ok("and does not run before it is due", jsdom_timers() == 0);

        ok("and runs when it is", pump_until(1, 3000) == 1);
        oks("and did the thing it was for",
            content_of(dom_by_id(&page, "out")), "later");
        ok("and does not run again after that", jsdom_timers() == 0);
    }

    {
        load("<body><p id=out>0</p>"
             "<script>var k = 0;"
             "setInterval(function(){ k = k + 1;"
             " document.getElementById('out').textContent = '' + k; }, 10);"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        int k = pump_until(2, 400);
        ok("a repeating timer comes round more than once", k >= 2);
        oks("a repeating timer runs again each time it comes round",
            content_of(dom_by_id(&page, "out")), "2");
    }

    {
        load("<body><p id=out>waiting</p>"
             "<script>var h = setTimeout(function(){"
             " document.getElementById('out').textContent = 'ran'; }, 20);"
             "clearTimeout(h);</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        ok("a timer the page cancelled does not run",
           pump_until(1, 200) == 0);
        oks("and nothing happened", content_of(dom_by_id(&page, "out")),
            "waiting");
    }

    /* A promise's reaction, and an async function's next step, run once the
       timer or the handler that queued them has returned: the checkpoint a
       browser makes after every callback. The engine makes it itself when
       the outermost call the host made returns (jsrun.h, js_leave), so
       nothing here had to change for it. */
    {
        load("<body><p id=out>waiting</p><p id=b>button</p>"
             "<script>setTimeout(function(){ Promise.resolve().then(function(){"
             " document.getElementById('out').textContent = 'job'; }); }, 10);"
             "document.getElementById('b').addEventListener('click', async function(){"
             " await null; document.getElementById('b').textContent = 'awaited'; });"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        pump_until(1, 3000);
        oks("a promise a timer queued runs when the timer returns",
            content_of(dom_by_id(&page, "out")), "job");
        jsdom_click(dom_by_id(&page, "b"));
        oks("an async click handler carries on past its await once it has returned",
            content_of(dom_by_id(&page, "b")), "awaited");
    }

    /* What is in a field, as a script sees it. The same attribute the
       browser types into and the layout draws, so all three agree. */
    {
        load("<body><input id=f value='before'><input id=c type=checkbox>"
             "<script>"
             "var f = document.getElementById('f');"
             "document.title = f.value;"
             "f.value = 'after';"
             "document.getElementById('c').checked = true;"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("a script reads what is in a field",
            page.title >= 0 ? page.arena + page.title : "", "before");
        oks("and writing it puts it there",
            dom_attr(&page, dom_by_id(&page, "f"), "value"), "after");
        int cb=dom_by_id(&page,"c");
        ok("ticking a box updates its live state without rewriting the HTML",
           cb>=0 && dom_checked(&page,cb) && !dom_attr(&page,cb,"checked"));
    }

    /* --- asking for elements the way a sheet asks -----------------------------
     *
     * The same parser and the same matcher the style sheets use, so that a
     * page cannot style one element and script another.
     */
    {
        load("<body><div class='row'><a id=one class='current'>a</a>"
             "<a id=two>b</a></div>"
             "<div class='row'><a id=three>c</a></div>"
             "<script>"
             "document.title = document.querySelector('a.current').id"
             " + ' ' + document.querySelectorAll('.row a').length"
             " + ' ' + document.querySelectorAll('div.row').length"
             " + ' ' + (document.querySelector('nope') === null);"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("a selector picks the element a sheet would have styled",
            page.title >= 0 ? page.arena + page.title : "", "one 3 2 true");
        oks("and :is() and :where() with lists find each choice",
            titled("<body><p class=a><b>x</b></p><p class=c><b>y</b></p><i class=a>z</i><script>"
                   "document.title = [document.querySelectorAll(':is(.a, .c) b').length,"
                   " document.querySelectorAll(':where(p, i).a').length,"
                   " document.querySelectorAll('p:is(.c, .q) > b').length].join(' ');</script></body>"),
            "2 2 1");
        /* Escaped names, as Tailwind's classes are written: they matched
           nothing, the name ending at its backslash. */
        oks("and a class or id named with escapes is found by its name",
            titled("<body><p class='md:flex w-[37%]'>x</p><p class='w-1/2'>y</p><p id='a.b'>z</p><script>"
                   "document.title = [document.querySelectorAll('.md\\\\:flex').length,"
                   " document.querySelectorAll('.w-\\\\[37\\\\%\\\\]').length,"
                   " document.querySelectorAll('.w-1\\\\/2, #a\\\\.b').length,"
                   " document.querySelectorAll('.\\\\6d d\\\\:flex').length].join(' ');</script></body>"),
            "1 1 2 1");
    }

    {
        load("<body><div id=a><span>one</span></div>"
             "<div id=b><span id=wanted>two</span></div>"
             "<script>document.title ="
             " document.getElementById('b').querySelector('span').id;"
             "</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("and an element searches what is under it, not the document",
            page.title >= 0 ? page.arena + page.title : "", "wanted");
    }

    {
        load("<body><p id=p>x</p>"
             "<script>document.title ="
             " document.querySelector('span, p').id;</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("a list of selectors matches any one of them",
            page.title >= 0 ? page.arena + page.title : "", "p");
    }

    /* The selector is parsed on to the end of the browser's own style sheet
       and rolled back off it. If it were not, a page that asks in a loop
       would fill the sheet up and the answers would stop coming -- and the
       page would still be asking the same question. */
    {
        load("<body><b id=t>x</b>"
             "<script>var last = '';"
             "for (var i = 0; i < 400; i++) last ="
             " document.querySelector('b#t').id;"
             "document.title = last;</script></body>");

        char err[128];
        int changed = 0;
        run_scripts(&page, err, (int)sizeof(err), &changed);
        oks("and asking four hundred times does not use the sheet up",
            page.title >= 0 ? page.arena + page.title : "", "t");
    }

    /* --- handlers set as properties, the window, and what is not script ------
     *
     * el.onclick = f and window.onload = f were stored and never called; the
     * window had no addEventListener, so the line that asked for one threw and
     * the rest of its script never ran; `return false` did not refuse the
     * default; and a script element holding data was run as a script. */
    {
        load("<body><p id=b>x</p><p id=out>no</p>"
             "<script>document.getElementById('b').onclick = function(){"
             " document.getElementById('out').textContent = 'yes ' + this.id; };</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_click(dom_by_id(&page, "b"));
        oks("a handler set as a property runs, with the element as this",
            content_of(dom_by_id(&page, "out")), "yes b");
    }
    {
        load("<body><p id=out>none</p><p id=two>none</p><p id=three>none</p>"
             "<script>window.addEventListener('load', function(){"
             " document.getElementById('out').textContent = 'loaded'; });"
             "addEventListener('DOMContentLoaded', function(){"
             " document.getElementById('two').textContent = 'ready'; });"
             "window.onload = function(){ document.getElementById('three').textContent = 'onload'; };"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("the window takes a listener for load", content_of(dom_by_id(&page, "out")), "loaded");
        oks("and so does a bare addEventListener, which is the window's",
            content_of(dom_by_id(&page, "two")), "ready");
        oks("and window.onload runs", content_of(dom_by_id(&page, "three")), "onload");
        ok("and nothing threw on the way", err[0] == 0);
    }
    {
        load("<body onload=\"document.getElementById('out').textContent = 'body'\"><p id=out>no</p></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("the body's onload runs when the page has loaded", content_of(dom_by_id(&page, "out")), "body");
    }
    {
        load("<body><a id=a href='/next' onclick='return false'>go</a>"
             "<a id=c href='/next'>go</a>"
             "<script>document.getElementById('c').onclick = function(){ return false; };</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        ok("returning false from an onclick attribute refuses the default",
           jsdom_click(dom_by_id(&page, "a")) == 1);
        ok("and from a handler set as a property", jsdom_click(dom_by_id(&page, "c")) == 1);
    }
    {
        load("<body><p id=out>no</p><p id=who>?</p>"
             "<script type=\"application/ld+json\">{\"@context\": \"https://schema.org\"}</script>"
             "<script type=\"text/javascript\">document.getElementById('out').textContent = 'ran';"
             "document.addEventListener('click', function(){"
             " document.getElementById('who').textContent = String(this === document); });</script></body>");
        char err[128];
        int ran = run_scripts(&page, err, (int)sizeof(err), 0);
        ok("data in a script element is not run as script", ran == 1 && err[0] == 0);
        oks("while a script that says it is JavaScript is", content_of(dom_by_id(&page, "out")), "ran");
        jsdom_click(dom_by_id(&page, "out"));
        oks("and a listener on the document has the document as this",
            content_of(dom_by_id(&page, "who")), "true");
    }

    /* --- the standard's objects -------------------------------------------------
     *
     * An element is an HTMLDivElement, an HTMLElement, an Element, a Node
     * and an EventTarget, and the document is a Document: that is how
     * libraries tell a node from anything else, and jQuery stopped on
     * document.nodeType, GOV.UK on HTMLScriptElement, Reddit on HTMLElement. */
    oks("an element is an instance of every interface above it",
        titled("<body><div id=d></div><script>var d = document.getElementById('d');"
               "document.title = [d instanceof HTMLDivElement, d instanceof HTMLElement,"
               " d instanceof Element, d instanceof Node, d instanceof EventTarget,"
               " document instanceof Document, document.nodeType, d.nodeType,"
               " document.body.firstChild.nodeType, d.tagName, document.documentElement.nodeName,"
               " Object.prototype.toString.call(d), typeof HTMLScriptElement].join(' ');"
               "</script></body>"),
        "true true true true true true 9 1 1 DIV HTML [object HTMLDivElement] function");
    {
        /* ReadableStream (jsstream.h): what a source enqueues read in order
           and then done; a pulled one; an error reaching a read; the lock;
           async iteration; tee. X's first script makes one, and stopped on
           finding none. */
        load("<body><script>var got = [];"
             "var s = new ReadableStream({ start: function (c) { c.enqueue('a'); c.enqueue('b'); c.close(); } });"
             "var r = s.getReader(), locked = s.locked, twice = 'no';"
             "try { s.getReader(); } catch (e) { twice = e.name; }"
             "var n = 0, p = new ReadableStream({ pull: function (c) { if (++n > 3) c.close(); else c.enqueue(n); } });"
             "var bad = new ReadableStream({ start: function (c) { c.error(new Error('broke')); } });"
             "var t = new ReadableStream({ start: function (c) { c.enqueue(1); c.enqueue(2); c.close(); } }).tee();"
             "r.read().then(function (x) { got.push(x.value); return r.read(); })"
             ".then(function (x) { got.push(x.value); return r.read(); })"
             ".then(function (x) { got.push(x.done); return (async function () { var all = []; for await (var v of p) all.push(v); return all.join(''); })(); })"
             ".then(function (v) { got.push(v); return bad.getReader().read(); })"
             ".then(null, function (e) { got.push(e.message); return t[1].getReader().read(); })"
             ".then(function (x) { got.push(x.value, String(s)); document.title = [got.join(' '), locked, twice].join(' '); });"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 300);
        oks("a ReadableStream is read in order, pulled, errored, locked, iterated and teed",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "",
            "a b true 123 broke 1 [object ReadableStream] true TypeError");
        load("<body><script>async function apply(s,parts){var w=s.writable.getWriter();"
             "for(var p of parts)await w.write(p);await w.close();return (await s.readable.getReader().read()).value}"
             "async function check(){var a=[],v=new TextEncoder().encode('!ZelrZelrZelrZelrZelrZelrZelrZelr');"
             "for(var k of ['gzip','deflate','deflate-raw']){var compressed=await apply(new CompressionStream(k),"
             "[new DataView(v.buffer,1,4),v.subarray(5)]);var raw=await apply(new DecompressionStream(k),"
             "[compressed.subarray(0,2),compressed.subarray(2)]);"
             "a.push(compressed.length<32 && new TextDecoder().decode(raw)==='Zelr'.repeat(8))}"
             "var empty=await apply(new CompressionStream('gzip'),[]);"
             "a.push((await apply(new DecompressionStream('gzip'),[empty]))===undefined);"
             "var z=await apply(new DecompressionStream('deflate'),[new Uint8Array([120,156,203,72,205,201,201,7,0,6,44,2,21])]);"
             "a.push(new TextDecoder().decode(z));document.title=a.join()}"
             "check().catch(function(e){document.title=String(e)})</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 300);
        oks("compression streams join chunks, preserve view offsets and read zlib data",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "", "true,true,true,true,hello");
        load("<body><script>async function check(){var a=[];"
             "try{new CompressionStream('rar')}catch(e){a.push(e.name)}"
             "for(var k of ['gzip','deflate','deflate-raw']){var d=new DecompressionStream(k);"
             "var w=d.writable.getWriter(),r=d.readable.getReader();"
             "var bad=k==='gzip'?[31,139,8,0,0,0,0,0,0,255,3,0,1,0,0,0,0,0,0,0]:"
             "k==='deflate'?[120,156,203,72,205,201,201,7,0,6,44,2,22]:[3,0,1];"
             "await w.write(new Uint8Array(bad));try{await w.close()}catch(e){a.push(e.name)}"
             "try{await r.read()}catch(e){a.push(e.name)}}document.title=a.join()}"
             "check().catch(function(e){document.title=String(e)})</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 300);
        oks("compression streams reject unknown formats, bad checksums and trailing input on both ends",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "",
            "TypeError,TypeError,TypeError,TypeError,TypeError,TypeError,TypeError");
        /* A NUL in a script is U+FFFD by the time the script sees it, and it
           ended the script where it stood: X's routes carry them. */
        static const char nul_page[] = "<body><script>var s = 'a\\0b'; document.title = s.length + ' ' + s.charCodeAt(1);</script></body>";
        char *np = (char *)malloc(sizeof(nul_page));
        int nl = 0;
        for (int i = 0; nul_page[i]; i++) {
            if (nul_page[i] == '\\' && nul_page[i + 1] == '0') { np[nl++] = 0; i++; continue; }
            np[nl++] = nul_page[i];
        }
        dom_parse(&page, np, nl);
        free(np);
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("a NUL in a script's text is read as U+FFFD, and the script runs whole",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "", "3 65533");
    }
    {
        /* WritableStream and TransformStream (jsprelude.h): writes in order and
           the close after them; a transform's chunks read from its other side,
           its flush at the end; text decoded across a split character; a
           Response's body read as a stream. Next.js reads its server's
           components through a TransformStream, and Yahoo's page stopped. */
        load("<body><script>var out = [];"
             "var w = new WritableStream({ write: function (c) { out.push(c); }, close: function () { out.push('shut'); } });"
             "var wr = w.getWriter(); wr.write('x'); wr.write('y'); var closing = wr.close();"
             "var t = new TransformStream({ transform: function (c, k) { k.enqueue(c.toUpperCase()); }, flush: function (k) { k.enqueue('!'); } });"
             "var tw = t.writable.getWriter(); tw.write('a'); tw.write('b'); tw.close();"
             "var bytes = new TextEncoder().encode('h\\u00e9'), ds = new TextDecoderStream(), dw = ds.writable.getWriter();"
             "dw.write(bytes.slice(0, 2)); dw.write(bytes.slice(2)); dw.close();"
             "var res = new Response('body text');"
             "function all(rs) { var r = rs.getReader(), got = []; return (function step() { return r.read().then(function (x) {"
             " if (x.done) return got; got.push(x.value); return step(); }); })(); }"
             "closing.then(function () { return all(t.readable); })"
             ".then(function (a) { out.push(a.join('')); return all(ds.readable); })"
             ".then(function (a) { out.push(a.join('') === 'h\\u00e9'); return all(res.body); })"
             ".then(function (a) { out.push(new TextDecoder().decode(a[0]), res.bodyUsed, String(t), w.locked);"
             " document.title = out.join(' '); });"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 300);
        oks("a WritableStream writes in order, a TransformStream passes through its transform, and a body is a stream",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "",
            "x y shut AB! true body text true [object TransformStream] true");
    }
    {
        /* A media element's text tracks (jsprelude.h): hls.js reads textTracks
           as it attaches and stopped finding none. Cues in the order of their
           start; one a track does not hold is refused; addtrack comes later. */
        load("<body><video id=v></video><script>var v = document.getElementById('v'), got = [];"
             "got.push(v.textTracks.length, v.textTracks === v.textTracks);"
             "v.textTracks.addEventListener('addtrack', function (e) { got.push('added ' + e.track.kind); document.title = got.join(' '); });"
             "var t = v.addTextTrack('captions', 'English', 'en');"
             "t.addCue(new VTTCue(5, 6, 'later')); t.addCue(new VTTCue(1, 2, 'first'));"
             "got.push(v.textTracks.length, v.textTracks[0] === t, t.cues.length, t.cues[0].text, t.mode);"
             "var bad = 'none'; try { t.removeCue(new VTTCue(0, 1, 'x')); } catch (e) { bad = e.name; }"
             "t.removeCue(t.cues[0]); got.push(t.cues.length, t.cues[0].text, bad);"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 300);
        oks("a media element's text tracks are a list a track is added to, its cues in order",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "",
            "0 true 1 true 2 first hidden 1 later NotFoundError added captions");
    }
    {
        /* BroadcastChannel: to every other open channel of the name, as a
           copy, afterwards; not to itself, another name or a closed one. */
        load("<body><script>var a = new BroadcastChannel('n'), b = new BroadcastChannel('n'), c = new BroadcastChannel('m'),"
             " d = new BroadcastChannel('n'), got = [], sent = { x: 1 };"
             "a.onmessage = function () { got.push('a'); }; c.onmessage = function () { got.push('c'); };"
             "b.onmessage = function (e) { got.push('b' + e.data.x + (e.data !== sent) + (e instanceof MessageEvent)); };"
             "d.addEventListener('message', function () { got.push('d'); }); d.close(); a.postMessage(sent);"
             "var shut = 'open'; try { d.postMessage(1); } catch (e) { shut = e.name; }"
             "setTimeout(function () { document.title = [b.name, got.sort().join(','), shut].join(' '); }, 50);</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 300);
        oks("a BroadcastChannel's message reaches the other open channels of its name, as a copy",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "", "n b1truetrue InvalidStateError");
    }
    {
        char err[128];
        jsdom_at("https://host.test/site");
        load("<body><script>var x=new TypeError('timer test'),out=[];"
             "onerror=function(m,file,line,col,err){out.push(arguments.length,err===x,m.indexOf('timer test')>=0);return true};"
             "addEventListener('error',function(e){out.push(e instanceof ErrorEvent,e.error===x)});"
             "setTimeout(function(){'use strict';out.push(this===window);throw x},0);"
             "setTimeout(function(){document.title=out.join()},80)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,200);
        oks("timer callbacks use the window and report exceptions through both error interfaces",
            page.title>=0?page.arena+page.title:"","true,5,true,true,true,true");
        load("<body><script>var fr=document.createElement('iframe');document.body.appendChild(fr);"
             "onmessage=function(e){document.title=e.data};var stream=fr.contentDocument.open();"
             "stream.write('<b id=word>child</b>');stream.writeln('<script>parent.postMessage(document.getElementById(\"word\").textContent,\"*\")<\\/script>');"
             "stream.close()</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("a blank frame executes its own completed document stream",
            err[0]?err:page.title>=0?page.arena+page.title:"","child");
        load("<body><script>var secret=44,f=document.createElement('iframe');"
             "f.srcdoc=\"<p id=mark>hi</p><script>var secret=1; Array.prototype._child=1;"
             "var mark=document.getElementById('mark');"
             "document.addEventListener('click',function(e){if(e.target===mark)mark.textContent=e.clientX+','+e.clientY});"
             "onmessage=function(e){if(e.source===parent && e.origin==='https://host.test'){"
             " document.getElementById('mark').textContent='sent';"
             " var reply={v:e.data.v+secret};parent.postMessage(reply,e.origin);reply.v=99;}};<\\/script>\";"
             "window.onmessage=function(e){if(e.source===f.contentWindow)document.title=[e.data.v,e.origin,secret,Array.prototype._child].join('|')};"
             "f.onload=function(){var d={v:7};f.contentWindow.postMessage(d,'https://host.test');d.v=123};"
             "document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        const char *policy="HTTP/1.1 200 OK\r\nContent-Security-Policy: default-src 'none'; "
                           "frame-src 'self' https://embed.test; script-src 'none'\r\n\r\n";
        jf_policy_from(policy,w_len(policy));
        ok("frame policy selects frame-src before default-src and checks whole origins",
           jf_permits("https://host.test/f") && jf_permits("https://embed.test/test") &&
           !jf_permits("https://embed.test.example/f") && !jf_permits("https://host.test:4433/f"));
        policy="HTTP/1.1 200 OK\r\nContent-Security-Policy: child-src 'none'\r\n\r\n";
        jf_policy_from(policy,w_len(policy));
        ok("child-src applies to frames with no explicit frame-src",!jf_permits("https://host.test/"));
        policy="HTTP/1.1 200 OK\r\nContent-Security-Policy: frame-src *.Media.test docs.test "
               "https://*.slides.test:8443 *.port.test:* https://path.test/safe\r\n\r\n";
        jf_policy_from(policy,w_len(policy));
        ok("frame host sources accept exact names, subdomains and explicit ports",
           jf_permits("https://docs.test/a") && jf_permits("https://a.b.media.test/a") &&
           jf_permits("https://example.slides.test:8443/") && jf_permits("https://a.port.test:449/"));
        ok("frame host patterns reject the apex, lookalikes and unrelated credentials or paths",
           !jf_permits("https://media.test/") && !jf_permits("https://xxmedia.test/") &&
           !jf_permits("https://news.media.test.other/") && !jf_permits("https://sub.docs.test/") &&
           !jf_permits("https://a.media.test@other.test/") && !jf_permits("https://other.test/a.media.test"));
        ok("frame host patterns enforce the parent scheme, ports and unsupported restrictions",
           !jf_permits("http://a.media.test/") && !jf_permits("https://a.media.test:444/") &&
           !jf_permits("https://sub.slides.test/") && !jf_permits("https://path.test/other"));
        policy="HTTP/1.1 200 OK\r\nContent-Security-Policy: frame-src *.media.test\r\n"
               "Content-Security-Policy: frame-src 'none'\r\n\r\n";
        jf_policy_from(policy,w_len(policy));
        ok("a second policy never widens frame permissions",!jf_permits("https://cdn.media.test/"));
        ok("a second policy also prevents inherited script activation",!jf_creator_allows_inline());
        policy="HTTP/1.1 200 OK\r\nContent-Security-Policy: frame-ancestors 'none'; upgrade-insecure-requests\r\n\r\n";
        jf_policy_from(policy,w_len(policy));
        ok("an HTTPS creator's embedding restrictions do not disable its own inline documents",
           jf_creator_allows_inline() && !jf_ancestor_policy(jf_policy,1));
        ok("passive same-origin panels require permission for their ancestors",
           jf_ancestor_policy("frame-ancestors 'self' https://docs.test; upgrade-insecure-requests",1) &&
           !jf_ancestor_policy("frame-ancestors https://docs.test",1) &&
           !jf_ancestor_policy("frame-ancestors 'self', frame-ancestors *",1) &&
           !jf_ancestor_policy("frame-ancestors *; frame-ancestors 'none'",1) &&
           !jf_ancestor_policy("frame-ancestors *; sandbox",1));
        const char *split="HTTP/1.1 200 OK\r\nContent-Security-Policy: object-src 'none'; base-uri 'self'\r\n"
                          "Content-Security-Policy: frame-ancestors 'self'";
        const char *empty="HTTP/1.1 200 OK\r\nContent-Security-Policy: frame-ancestors 'self'\r\n"
                          "Content-Security-Policy:";
        const char *missing="HTTP/1.1 200 OK\r\nContent-Security-Policy: object-src 'none'";
        ok("passive preview restrictions apply together across response headers",
           jf_preview_rules(split,w_len(split))==(JF_ANCESTORS|JF_NO_OBJECT|JF_SELF_BASE) &&
           jf_preview_rules(empty,w_len(empty))<0 && jf_preview_rules(missing,w_len(missing))<0 &&
           !jf_ancestor_policy("frame-ancestors *; object-src 'none' https:",1) &&
           !jf_ancestor_policy("frame-ancestors *; base-uri 'self'",0));
        ok("unhandled inherited directives never grant inline script access",
           !jf_ancestor_policy("frame-ancestors *; script-src 'none'",0) &&
           !jf_ancestor_policy("default-src 'self'",0) &&
           !jf_ancestor_policy("upgrade-insecure-requests enabled",0));
        jf_policy_from(0,0);
        static jframe guarded;
        guarded.slot=-1;
        guarded.el=jd_frame_index(0);
        w_copy(guarded.parent,sizeof(guarded.parent),"https://host.test",17);
        const char *wild="HTTP/1.1 200 OK\r\nContent-Security-Policy: frame-ancestors *;\r\n\r\n";
        const char *both="HTTP/1.1 200 OK\r\nContent-Security-Policy: frame-ancestors *\r\n"
                         "Content-Security-Policy: frame-ancestors 'none'\r\n\r\n";
        const char *compound="HTTP/1.1 200 OK\r\nContent-Security-Policy: frame-ancestors *; sandbox\r\n\r\n";
        ok("an embedded document can allow network parents without hiding a second policy",
            jf_child_policy(&guarded,wild,w_len(wild)) && !guarded.inline_only &&
            !jf_child_policy(&guarded,both,w_len(both)) && !jf_child_policy(&guarded,compound,w_len(compound)));
        char initial=guarded.parent[0];
        guarded.parent[0]=0;
        ok("an opaque parent cannot use a network ancestor wildcard",!jf_child_policy(&guarded,wild,w_len(wild)));
        guarded.parent[0]=initial;
        ok("self-contained frames require affirmative inline policies for scripts and styles",
           jf_inline_policy("default-src 'self' https:; script-src 'unsafe-inline' 'unsafe-eval'; "
                            "style-src 'self' 'unsafe-inline'; object-src 'none';") &&
           !jf_inline_policy("script-src 'unsafe-inline' 'unsafe-eval'; style-src 'self'") &&
           !jf_inline_policy("script-src 'unsafe-inline'; style-src 'unsafe-inline'"));
        ok("unsupported, repeated or more restrictive child directives cannot silently grant access",
           !jf_inline_policy("script-src 'unsafe-inline' 'unsafe-eval' 'nonce-x'; style-src 'unsafe-inline'") &&
           !jf_inline_policy("script-src 'unsafe-inline' 'unsafe-eval'; style-src 'unsafe-inline'; style-src 'none'") &&
           !jf_inline_policy("script-src 'unsafe-inline' 'unsafe-eval'; style-src 'unsafe-inline'; frame-ancestors 'none'") &&
           !jf_inline_policy("script-src 'unsafe-inline' 'unsafe-eval'; style-src 'unsafe-inline'; script-src-elem 'none'"));
        const char *same="HTTP/1.1 200 OK\r\nX-Frame-Options: SAMEORIGIN\r\n\r\n";
        jd_reply r={.status=200,.url="https://other.test/demo",.type="text/html",
                    .head=same,.hlen=w_len(same),.body="<b>hello</b>",.len=12};
        jf_accept(&guarded,&r);
        ok("same-origin framing policy rejects a different final origin",!guarded.tree);
        if (!guarded.tree) {
            guarded.opaque=1;
            r.url="https://host.test/demo";
            jf_accept(&guarded,&r);
            ok("an opaque frame cannot claim the parent's origin",!guarded.tree);
        }
        guarded.serial=1;
        jf_drop(&guarded);
        oks("a frame runs in an independent realm and copies messages both ways",
            err[0]?err:page.title>=0?page.arena+page.title:"","8|https://host.test|44|");
        jframe *frame=0;
        for(int i=0;i<JF_MAX;i++) if (jf_list[i].serial) frame=&jf_list[i];
        int id=frame && frame->tree ? dom_by_id(frame->tree,"mark") : -1;
        char text[48]={0};
        if (id>=0) dom_text_content(frame->tree,id,text,sizeof(text));
        oks("frame scripts change only the child tree",text,"sent");
        const char *enumerate="document.title=[window.length,frames[0]===f.contentWindow,"
                              "f.contentDocument.getElementById('mark').textContent].join()";
        js_run(&jd_J,enumerate,w_len(enumerate));
        oks("a parent can enumerate its frames and read a same-origin text update",
            page.title>=0?page.arena+page.title:"","1,true,sent");
        if (id>=0) {
            jf_click(frame,id,23,42);
            dom_text_content(frame->tree,id,text,sizeof(text));
        }
        oks("a child click bubbles to its document with frame-local coordinates",text,"23,42");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<body><input id=c type=checkbox onclick='hit(this,event);return false'>"
             "<script>var c=document.getElementById('c'),r=[],hit=function(t,e){r.push(t===c,e.target===c)};"
             "var code=c.getAttribute('onclick');c.click();r.push(c.checked);"
             "c.onclick=function(){r.push('override')};c.click();r.push(c.checked);"
             "c.setAttribute('onClick',code);c.click();r.push(c.checked);"
             "c.removeAttribute('onclick');r.push(c.onclick===null);"
             "c.setAttribute('onclick','for(');c.click();r.push(c.checked);"
             "parent.postMessage(r.join(),'*')<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("child click attributes cancel default actions and follow replacement or removal",
            err[0]?err:page.title>=0?page.arena+page.title:"","true,true,false,override,true,true,true,true,true,false");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<body><label id=l for=c>Enable</label><input type=checkbox id=c>"
             "<button id=b type=button disabled>Send</button><script>"
             "var by=id=>document.getElementById(id),c=by('c'),b=by('b'),l=by('l'),r=[];"
             "c.onclick=e=>r.push(c.checked,c.defaultChecked,e.target===c);"
             "document.oninput=e=>r.push(e.target.value);c.onchange=e=>r.push(e.bubbles);"
             "b.onclick=()=>r.push('button');b.click();l.click();b.disabled=false;b.focus();"
             "r.push(l.control===c,document.activeElement===b,c.matches(':checked'));"
             "b.click();b.blur();r.push(document.activeElement===document.body);parent.postMessage(r.join(),'*')"
             "<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame labels, button state, focus and input events stay in the child",
            err[0]?err:page.title>=0?page.arena+page.title:"","true,false,true,on,true,true,true,true,button,true");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.id='editor';f.sandbox='allow-scripts';"
             "f.srcdoc=\"<body><input type=search value=ink id=q><input type=hidden id=h>"
             "<script>var q=document.getElementById('q'),h=document.getElementById('h'),r=[];"
             "q.onkeydown=function(e){if(e.key==='x' && e.code==='KeyX')e.preventDefault()};"
             "q.focus();r.push(document.activeElement===q,q.value);q.defaultValue='hi';r.push(q.value);"
             "q.value='rose';q.defaultValue='paper';r.push(q.value,q.defaultValue,q.getAttribute('value'));"
             "q.setSelectionRange(1,3);r.push(q.selectionStart,q.selectionEnd);q.select();"
             "r.push(q.selectionStart,q.selectionEnd);q.readOnly=true;r.push(q.hasAttribute('readonly'));"
             "h.focus();r.push(document.activeElement===q);parent.postMessage(r.join(),'*')"
             "<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("a child search field has its own mutable value, selection and HTML default",
            err[0]?err:page.title>=0?page.arena+page.title:"","true,ink,hi,rose,paper,paper,1,3,0,4,true,true");
        jframe *editor=jf_get(dom_by_id(&page,"editor"));
        int q=editor && editor->tree ? dom_by_id(editor->tree,"q") : -1;
        ok("an opaque frame keeps the live value within its own tree",
           q>0 && editor->opaque && w_same(jf_value(editor,q),"rose") && !editor->mirror);
        const char *unicode="a\xc3\xa9\xf0\x9f\x8c\x8d!";
        ok("frame range offsets preserve UTF-8 boundaries and count surrogate pairs",
           wt_offset(unicode,4,1)==7 && wt_offset(unicode,3,1)==3 &&
           wt_offset(unicode,7,0)==4 && wt_offset(unicode,8,0)==5);
        if (q>0) {
            jd_keyinfo key;
            jd_key_info('x',&key);
            int canceled=jf_key_event(editor,q,"keydown",&key,0);
            jd_key_info('s',&key);
            ok("a child cancels one key and accepts the next",canceled && !jf_key_event(editor,q,"keydown",&key,0));
            jf_set_value(editor,q,"i\rn\nk");
            editor->edited=1;
            ok("returning to the original content suppresses a change event",
               !jf_commit_edit(editor,q) && w_same(jf_value(editor,q),"ink"));
            jf_set_value(editor,q,"blue");
            editor->edited=1;
            ok("a frame commits the changed text only once",
               jf_commit_edit(editor,q) && !jf_commit_edit(editor,q));
        }
        load("<body><script>var f=document.createElement('iframe');f.sandbox='allow-scripts';"
             "onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<body><select id=s><option value=a>A<option id=b value=b selected>B</select>"
             "<script>var s=document.getElementById('s'),all=s.options,set=s.selectedOptions;"
             "var r=[all.length,s.type,s.selectedIndex,s.value,set[0]===all.namedItem('b')];"
             "s.value='a';r.push(all[0].matches(':checked'),all[1].defaultSelected,all[1].selected);"
             "s.selectedIndex=-1;r.push(set.length,s.value);s.multiple=true;"
             "s.add(new Option('C','c',false,true));all[0].selected=true;"
             "r.push(s.type,all.length,all[2].index,set.length,set[1].label);s.remove(0);"
             "r.push(set.length,s.value);parent.postMessage(r.join(),'*')"
             "<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame options and selectedOptions track edits, insertions and removals",
            err[0]?err:page.title>=0?page.arena+page.title:"",
            "2,select-one,1,b,true,true,true,false,0,,select-multiple,3,2,2,C,1,c");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<body><input type=radio name=r id=a checked><input type=radio name=r id=b>"
             "<script>var a=document.getElementById('a'),b=document.getElementById('b'),r=[];"
             "b.onclick=e=>{r.push(a.checked,b.checked);e.preventDefault()};b.onchange=()=>r.push('change');"
             "b.click();r.push(a.checked,b.checked);b.onclick=null;b.click();b.click();"
             "r.push(a.checked,b.checked,a.defaultChecked);parent.postMessage(r.join(),'*')"
             "<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame radio activation rolls back on cancellation and does not fire twice",
            err[0]?err:page.title>=0?page.arena+page.title:"","false,true,true,false,change,false,true,true");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<script id=early>var log=[document.currentScript.id,document.readyState];document.onreadystatechange=function(){log.push(document.readyState)};Promise.resolve().then(function(){log.push(document.currentScript===null)});document.addEventListener('DOMContentLoaded',function(){log.push('doc')});window.addEventListener('DOMContentLoaded',function(e){log.push(e.target===document)});window.addEventListener('load',function(){log.push(document.currentScript===null);parent.postMessage(log.join(), '*')});<\\/script><script defer id=inline>log.push(document.currentScript.id)<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame ready states and currentScript respect the microtask boundary",
            err[0]?err:page.title>=0?page.arena+page.title:"","early,loading,true,inline,interactive,doc,true,complete,true");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<div id=label hidden class='a b a' title='test'></div><script>var el=document.getElementById('label'),t=el.classList,l=[el.hidden,t.length,t[1]];el.hidden=false;t.add('a','c');t.remove('b');l.push(t.toggle('d',true),t.replace('c','new'),el.className);el.className='clean';l.push(t.item(0),el.hasAttribute('HIDDEN'),el.getAttribute('title'),t===el.classList);try{t.add('oops','not allowed')}catch(e){l.push(e.name)}l.push(t.contains('oops'));parent.postMessage(l.join(),'*')<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame class and boolean attributes stay live and local",
            err[0]?err:page.title>=0?page.arena+page.title:"","true,2,b,true,true,a new d,clean,false,test,true,InvalidCharacterError,false");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<div id=panel data-entry-id=abc></div><script>"
             "var el=document.getElementById('panel'),m=el.dataset,l=[m===el.dataset,m.entryId];"
             "el.setAttribute('data-entry-id','def');m.rowCount=12;"
             "l.push(m.entryId,el.getAttribute('data-row-count'),typeof m.rowCount,'rowCount' in m,"
             "Object.keys(m).sort().join('|'),el.getAttributeNames().length);"
             "delete m.entryId;el.removeAttribute('data-row-count');l.push(el.hasAttribute('data-entry-id'),"
             "'rowCount' in m,Object.keys(m).length);try{m['bad-key']=9}catch(e){l.push(e.name)}"
             "parent.postMessage(l.join(),'*')<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame datasets reflect data attributes, enumerate camelCase keys and delete both ways",
            err[0]?err:page.title>=0?page.arena+page.title:"","true,abc,def,12,string,true,entryId|rowCount,3,false,false,0,SyntaxError");
        load("<body><b class='mark k:v'>parent</b><script>"
             "var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<div id=box><b id=x class='mark k:v'>one</b><p><b id=y class=mark>two</b></p></div>"
             "<b id=z class='k:v mark'>three</b><script>"
             "var d=document,b=d.getElementById('box'),all=d.getElementsByTagName('B'),tags=b.getElementsByTagName('*'),"
             "both=b.getElementsByClassName('  k:v  mark '),fixed=b.querySelectorAll('b');"
             "var r=[all.length,tags.length,both.length,both[0].id,all.namedItem('y')===fixed.item(1),"
             "both.x===all[0],fixed.item(2)===null,'0' in both,'1' in both];"
             "all[1].classList.add('k:v');r.push(both.length);b.insertBefore(all[2],b.firstChild);"
             "r.push(both.length,both.item(0).id,Array.from(both).map(e=>e.id).join(''));"
             "b.innerHTML='<i></i>';r.push(tags.length,all.length,both.length,fixed.length,fixed.item(0).isConnected,"
             "both.item(0)===null,d.getElementsByClassName(' ').length);parent.postMessage(r.join(),'*')<\\/script>\";"
             "document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame live collections follow classes, order and replacements while selector results stay fixed",
            err[0]?err:page.title>=0?page.arena+page.title:"","3,3,1,x,true,true,true,true,false,2,3,z,zxy,1,0,0,2,false,true,0");
        load("<body><form name=test></form><script>"
             "var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<html id=inside><body><form id=survey name=test><input name=word><input name=Word></form>"
             "<img id=pic><a id=top href='#'></a><a id=next></a><script>"
             "var d=document,forms=d.forms,fields=d.getElementsByName('word'),imgs=d.images,links=d.links,html=d.documentElement;"
             "var a=[html.id,html===d.getElementsByTagName('html')[0],html.parentNode===d,html.parentElement===null,"
             "html.getElementsByTagName('html').length,forms===d.forms,forms.length,forms.test.id,imgs.pic.id,"
             "d.scripts.length,links.length,fields.length,typeof fields.namedItem];"
             "d.getElementById('next').href='#next';links[0].removeAttribute('href');"
             "imgs[0].remove();d.getElementsByName('Word')[0].name='word';var seen=0;"
             "fields.forEach(function(x,i,l){if(l===fields&&x===fields.item(i))seen++});"
             "a.push(links[0].id,links[0].href.endsWith('#next'),imgs.length,fields.length,seen);forms.test.remove();"
             "a.push(fields.length,forms.length);parent.postMessage(a.join(),'*')<\\/script></body></html>\";"
             "document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame document lists use the explicit HTML root and only local forms, names, images, scripts and links",
            err[0]?err:page.title>=0?page.arena+page.title:"",
            "inside,true,true,true,0,true,1,survey,pic,1,1,1,undefined,next,true,0,2,2,0,0");
        load("<body><script>"
             "var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<div id=box><span>old</span></div><script>var b=document.getElementById('box'),old=b.firstChild,list=b.children;b.innerHTML='<b id=x>A &amp; B</b><!--ok--><br>';var a=[list.length,old.isConnected,b.innerHTML];var e=b.firstChild;e.outerHTML='<i>new</i> tail';a.push(e.parentNode===null,b.firstChild.outerHTML,b.textContent);b.innerHTML='';a.push(list.length);parent.postMessage(a.join('|'),'*')<\\/script>\";"
             "document.body.appendChild(f)"
             "</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame HTML fragments preserve live lists and serialise escaped text and comments",
            err[0]?err:page.title>=0?page.arena+page.title:"","2|false|<b id=\"x\">A &amp; B</b><!--ok--><br>|true|<i>new</i>|new tail|0");
        load("<body><script>"
             "var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<p id=box><b>3</b></p><script>var b=document.getElementById('box'),q=b.firstChild;q.insertAdjacentHTML('BeforeBegin','<i>1</i>');q.insertAdjacentHTML('afterend','5');q.insertAdjacentHTML('afterbegin','2');q.insertAdjacentHTML('beforeend','4');try{q.insertAdjacentHTML('inner','bad')}catch(e){parent.postMessage([e.name,b.innerHTML,b.textContent].join('|'),'*')}<\\/script>\";"
             "document.body.appendChild(f)"
             "</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("all four adjacent HTML positions preserve order and reject invalid positions",
            err[0]?err:page.title>=0?page.arena+page.title:"","SyntaxError|<i>1</i><b>234</b>5|12345");
        load("<body><script>"
             "var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<section id=box></section><script>var b=document.getElementById('box');b.innerHTML='<script>parent.postMessage(99,\\\\x22*\\\\x22)</scr'+'ipt>';var t=document.createElement('textarea'),st=document.createElement('style');st.innerHTML='a>b{color:red}';t.innerHTML='A &lt; B';parent.postMessage([b.children.length,st.innerHTML,t.textContent,t.innerHTML].join('|'),'*')<\\/script>\";"
             "document.body.appendChild(f)"
             "</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame insertion leaves scripts inert and handles raw text and character references",
            err[0]?err:page.title>=0?page.arena+page.title:"","1|a>b{color:red}|A < B|A &lt; B");
        load("<body><script>"
             "var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<div id=box>safe</div><script>var b=document.getElementById('box'),s=b.firstChild,a=[];try{b.innerHTML='<br>'.repeat(8300)}catch(e){a.push(e.name)}a.push(s===b.firstChild,b.textContent);b.innerHTML='<b>next</b>';a.push(b.textContent);parent.postMessage(a.join(),'*')<\\/script>\";"
             "document.body.appendChild(f)"
             "</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("oversized frame fragments leave existing nodes intact and allow a later edit",
            err[0]?err:page.title>=0?page.arena+page.title:"","RangeError,true,safe,next");
        load("<body><script>var f=document.createElement('iframe');f.setAttribute('sandbox','allow-scripts');"
             "WebAssembly.topOnly=77;onmessage=function(e){document.title=[e.data,WebAssembly.topOnly,"
             "typeof WebAssembly.childOnly,f.contentDocument===null].join()};"
             "f.srcdoc=\"<script>var b=new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,"
             "7,5,1,1,102,0,0,10,6,1,4,0,65,42,11]);WebAssembly.childOnly=11;"
             "WebAssembly.instantiate(b).then(function(x){parent.postMessage([x.instance.exports.f(),"
             "typeof WebAssembly.topOnly,typeof __wasmInvoke,typeof fetch].join(),'*')})<\\/script>\";"
             "document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,220);
        oks("WebAssembly works in a sandboxed scripted frame without sharing globals or fetch",
            err[0]?err:page.title>=0?page.arena+page.title:"","42,undefined,undefined,undefined,77,undefined,true");
        load("<body><script>"
             "var h=document.createElement('div'),r=h.attachShadow({mode:'open'}),f=document.createElement('iframe');"
             "document.body.appendChild(h);var hits=0;"
             "f.onload=function(){hits++};onmessage=function(e){document.title=[e.data,e.source===f.contentWindow,"
             "f.contentWindow===frames[0],window.length,document.querySelector('iframe')===null,hits].join()};"
             "f.srcdoc=\"<script>parent.postMessage('inside','*')<\\/script>\";r.appendChild(f)"
             "</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("a frame attached inside a shadow root gets its own window without leaking selectors",
            err[0]?err:page.title>=0?page.arena+page.title:"","inside,true,true,1,true,1");
        load("<body><script>"
             "var h=document.createElement('div'),r=h.attachShadow({mode:'open'}),k=document.createElement('div');"
             "r.appendChild(k);var inner=k.attachShadow({mode:'closed'}),f=document.createElement('iframe');"
             "f.setAttribute('sandbox','allow-scripts');f.srcdoc=\"<script>parent.postMessage('ready','*')<\\/script>\";"
             "inner.appendChild(f);var a=[f.contentWindow===null,frames.length];"
             "onmessage=function(e){a.push(e.data,f.contentDocument===null,frames.length,e.source===f.contentWindow);"
             "h.remove();a.push(frames.length,f.contentWindow===null);document.title=a.join()};"
             "document.body.appendChild(h)"
             "</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frames inside nested shadow roots stay inert until their outer host connects",
            err[0]?err:page.title>=0?page.arena+page.title:"","true,0,ready,true,1,true,0,true");
        load("<body><script>"
             "var h=document.createElement('div'),r=h.attachShadow({mode:'open'});document.body.appendChild(h);"
             "try{r.appendChild(h)}catch(e){document.title=[e.name,h.isConnected].join()}"
             "</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("an element cannot be inserted beneath its own shadow root",
            err[0]?err:page.title>=0?page.arena+page.title:"","HierarchyRequestError,true");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<div id=box></div><script>"
             "var d=document,p=d.getElementById('box'),c=p.children,n=p.childNodes,t=d.createTextNode('x'),"
             "b=d.createElement('b');b.id='k';p.append(t,b,'tail');var a=[c.length,n.length,p.firstChild===t,"
             "p.lastElementChild===b,t.nextSibling===b,b.previousElementSibling===null,c.namedItem('k')===b];"
             "p.insertBefore(b,t);p.insertBefore(b,b);t.data='y';a.push(p.textContent,n.item(1)===t,b.nextSibling===t,"
             "p.firstChild===b,Array.from(c)[0]===b);p.removeChild(b);a.push(c.length,n.length,b.parentNode===null,"
             "b.isConnected,c.item(0)===null);"
             "parent.postMessage(a.join(),'*')<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame collections track inserted text, moves and removed nodes",
            err[0]?err:page.title>=0?page.arena+page.title:"","1,3,true,true,true,true,true,ytail,true,true,true,true,0,2,true,false,true");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<div id=box></div><script>"
             "var d=document,p=d.getElementById('box'),b=d.createElement('b'),a=[];p.appendChild(b);"
             "p.textContent='new';a.push(b.isConnected,b.parentNode===null,p.contains(b));b.textContent=' again';"
             "p.appendChild(b);a.push(p.textContent,p.contains(b),d.contains(b));"
             "try{b.appendChild(p)}catch(e){a.push(e.name)}try{b.removeChild(p)}catch(e){a.push(e.name)}p.textCont"
             "ent=null;a.push(p.hasChildNodes(),p.childNodes.length,b.parentNode===null);"
             "parent.postMessage(a.join(),'*')<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame text replacement detaches existing children and preserves later insertions",
            err[0]?err:page.title>=0?page.arena+page.title:"","false,true,false,new again,true,true,HierarchyRequestError,NotFoundError,false,0,true");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<div id=box></div><script>"
             "var d=document,h=d.documentElement,p=d.getElementById('box'),a=[d.querySelector(':root')===h,"
             "d.querySelectorAll('html')[0]===h,h.querySelector('html')===null,h.parentElement===null,"
             "h.parentNode===d];p.append('say',d.createElement('em'),'hi');var arr=[];"
             "p.childNodes.forEach(function(v){arr.push(v.nodeType)});a.push(arr.join(''),p.childElementCount,"
             "p.lastChild.previousElementSibling.tagName,p.firstChild.nodeName);"
             "parent.postMessage(a.join(),'*')<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("frame document selectors include the root and keep child nodes local",
            err[0]?err:page.title>=0?page.arena+page.title:"","true,true,true,true,true,313,1,EM,#text");
        jsdom_asks_with(fake_ask_start,fake_ask_poll,fake_ask_end);
        jf_fetch_start=fake_frame_capacity;
        frame_attempts=0;
        load("<body><script>var f=document.createElement('iframe'),loads=0;"
             "f.id='busy';f.src='https://host.test/frame';f.onload=function(){document.title=String(++loads)};"
             "document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        jframe *busy=jf_get(dom_by_id(&page,"busy"));
        ok("a frame waits only for capacity and finishes a failed request exactly once",
            busy && busy->unavailable && !busy->waiting && !busy->request && frame_attempts==3 &&
            page.title>=0 && w_same(page.arena+page.title,"1"));
        jf_fetch_start=fake_nested_start;
        jf_ask_poll=fake_nested_poll;
        load("<body><script>onmessage=function(e){document.title=e.data};"
             "var f=document.createElement('iframe');f.id='reader';f.src='/docs/outer.htm';"
             "document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,220);
        jframe *reader=jf_get(dom_by_id(&page,"reader"));
        int finished=reader && reader->tree && !reader->request && reader->phase==2;
        int item=finished ? dom_by_id(reader->tree,"a") : -1;
        const char *chapter=item>=0 ? jf_nested_text(reader,item) : 0;
        ok("nested documents resolve relative paths, honor srcdoc and stay on origin",
           finished && !nested_unexpected && nested_asked[0]==1 && nested_asked[1]==1 &&
           nested_asked[2]==1 && nested_asked[3]==1 && nested_asked[4]==1);
        ok("same-length src updates and nested load handlers replace the preview",
           chapter && w_same(chapter,"last chapter") && page.title>=0 && w_same(page.arena+page.title,"updated"));
        ok("frame restrictions and a foreign final URL keep nested response bodies private",
           finished && nested_asked[2] && nested_asked[3] &&
           !jf_nested_text(reader,dom_by_id(reader->tree,"b")) &&
           !jf_nested_text(reader,dom_by_id(reader->tree,"c")));
        jf_fetch_start=0;
        jf_ask_poll=0;
        jsdom_asks_with(0,0,0);
        load("<body><script>var f=document.createElement('iframe');f.id='viewport';"
             "f.setAttribute('sandbox','allow-scripts');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<body><p id=t>hello</p><script>"
             "var el=document.getElementById('t'),count=0;"
             "el.scrollIntoView({block:'center'});"
             "document.addEventListener('scroll',function(){count++});"
             "addEventListener('scroll',function(){var d=document.scrollingElement;"
             "parent.postMessage([count,scrollY,pageYOffset,d.scrollTop,d.scrollHeight,"
             "el.getBoundingClientRect().top].join(),'*')});"
             "onmessage=function(){scrollTo({top:401});scrollBy(0,15);"
             "document.scrollingElement.scrollTop+=4;el.scrollIntoView({block:'nearest'})}"
             "<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,70);
        jframe *view=jf_get(dom_by_id(&page,"viewport"));
        int target=view && view->tree ? dom_by_id(view->tree,"t") : -1;
        ok("a frame remembers a scroll target until its first layout",target>=0 && view->scroll_node==target+1);
        if (target>=0) {
            int n=view->tree->count;
            jf_box *boxes=malloc((u64)n*sizeof(*boxes));
            if (boxes) {
                memset(boxes,0,(u64)n*sizeof(*boxes));
                boxes[target]=(jf_box){.x=7,.y=315,.w=110,.h=42,.kind=2};
                jf_measured(view,boxes,n,320,120);
                jf_scroll_layout(view,120,600);
                pump_until(1000,90);
                oks("frame scroll coordinates are relative to the child viewport",
                    err[0]?err:page.title>=0?page.arena+page.title:"","1,276,276,276,600,39");
                jf_scroll_to(view,5000);
                jf_scroll_layout(view,120,140);
                jf_scroll_to(view,40);
                pump_until(1000,90);
                oks("frame scroll events coalesce and a shorter document clamps the offset",
                    err[0]?err:page.title>=0?page.arena+page.title:"","2,20,20,20,140,295");
            }
        }
        load("<body><script>var f=document.createElement('iframe');f.id='measure';"
             "onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<section id=box></section><script>"
             "var el=document.getElementById('box'),hits=0,resizes=0;"
             "addEventListener('resize',function(){resizes++});"
             "var ro=new ResizeObserver(function(entries,self){var e=entries[0],r=el.getBoundingClientRect();"
             " parent.postMessage([++hits,entries.length,self===ro,this===ro,e.target===el,"
             " r.left,r.bottom,el.offsetWidth,el.clientWidth,el.clientHeight,e.contentRect.x,e.contentRect.y,"
             " e.contentBoxSize[0].inlineSize,e.borderBoxSize[0].blockSize,innerWidth,innerHeight,resizes].join(),'*');"
             " if(hits===2)ro.disconnect()});ro.observe(el);ro.observe(el);"
             "var other=new ResizeObserver(function(){parent.postMessage('unexpected','*')});"
             "other.observe(el);other.unobserve(el)<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,90);
        jframe *measured=jf_get(dom_by_id(&page,"measure"));
        ok("a frame can register an observer before layout",measured && measured->watching);
        if (measured && measured->tree) {
            int n=measured->tree->count, el=dom_by_id(measured->tree,"box");
            for (int pass=0;pass<5 && el>=0;pass++) {
                jf_box *boxes=malloc((u64)n*sizeof(*boxes));
                if (!boxes) break;
                memset(boxes,0,(u64)n*sizeof(*boxes));
                boxes[el]=(jf_box){14,17,pass<2?140:140+pass,64,6,8,6,8,2,2,2,2,2,0};
                jf_measured(measured,boxes,n,pass<2?300:320,120);
                if (pass==2) continue; /* Another paint before delivery. */
                pump_until(1000,90);
                if (pass==0 || pass==1)
                    oks(pass ? "a repeated frame layout with the same dimensions sends nothing" :
                               "frame observer reports content and border sizes in local coordinates",
                        err[0]?err:page.title>=0?page.arena+page.title:"",
                        "1,1,true,true,true,14,81,140,136,60,8,6,120,64,300,120,0");
                else
                    oks(pass==3?"a frame coalesces paints and sends one viewport resize":
                                "disconnecting in an observer callback stops later deliveries",
                        err[0]?err:page.title>=0?page.arena+page.title:"",
                        "2,1,true,true,true,14,81,143,139,60,8,6,123,64,320,120,1");
            }
        }
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<p>test</p><script>var a=[],r=new ResizeObserver(function(){});"
             "for(var fn of [function(){new ResizeObserver(null)},function(){r.observe({})},"
             "function(){r.observe(document.body,{box:'wrong'})}]){try{fn()}catch(e){a.push(e.name)}}"
             "parent.postMessage(a.join(),'*')<\\/script>\";document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,150);
        oks("frame size observers reject invalid callbacks, foreign targets and unknown boxes",
            err[0]?err:page.title>=0?page.arena+page.title:"","TypeError,TypeError,TypeError");
        load("<body><script>var f=document.createElement('iframe');onmessage=function(e){document.title=e.data};"
             "f.setAttribute('width','417');f.setAttribute('height','203');"
             "f.srcdoc=\"<body><script>parent.postMessage([innerWidth,innerHeight].join(),'*')<\\/script>\";"
             "document.body.appendChild(f)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,120);
        oks("frame parser scripts see declared dimensions before the first paint",
            err[0]?err:page.title>=0?page.arena+page.title:"","417,203");
        oks("iframe sandbox reflects a live token list without setting the attribute on read",
            titled("<script>var f=document.createElement('iframe'),s=f.sandbox,"
                   "a=[s instanceof DOMTokenList,s.toString(),f.hasAttribute('sandbox')];"
                   "f.sandbox='allow-scripts';s.add('allow-same-origin');s.remove('allow-scripts');"
                   "a.push(s===f.sandbox,s[0],s.length,f.getAttribute('sandbox'),s.supports('allow-scripts'),"
                   "s.supports('allow-popups'));f.removeAttribute('sandbox');a.push(s.value);"
                   "document.title=a.join()</script>"),
            "true,,false,true,allow-same-origin,1,allow-same-origin,true,false,");
        load("<title>isolation</title><body><script>var count=0;onmessage=function(e){document.title=e.origin+':'+e.data};"
             "var a=document.createElement('iframe');a.sandbox='';"
             "a.srcdoc=\"<script>parent.postMessage('blocked','*')<\\/script>\";document.body.appendChild(a);"
             "var b=document.createElement('iframe');b.sandbox.add('allow-scripts');"
             "b.srcdoc=\"<script>parent.postMessage('opaque','*');parent.postMessage('wrong','https://elsewhere.test');<\\/script>\";"
             "document.body.appendChild(b);if(b.contentDocument!==null)throw Error('exposed');</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,180);
        oks("sandboxed script messages carry an opaque origin and honour targetOrigin",
            err[0]?err:page.title>=0?page.arena+page.title:"","null:opaque");
        load("<body><script>var f=document.createElement('iframe');window.onmessage=function(e){document.title=e.data};"
             "f.srcdoc=\"<script>setTimeout(function(){parent.postMessage('stale','*')},100)<\\/script>\";"
             "document.body.appendChild(f);setTimeout(function(){f.srcdoc=\"<script>parent.postMessage('new','*')<\\/script>\"},20)</script>");
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,260);
        oks("navigation cancels the previous frame's timers",err[0]?err:page.title>=0?page.arena+page.title:"","new");
        jsdom_at("");
    }
    {
        /* Frames (jsframe.h): a window and, for a blank one, a document to
           write into, and load on the next pass. The checks are set down by
           a timer, which runs after the frames' loads. */
        load("<body><script>var f = document.createElement('iframe'); f.src = 'about:blank'; var r = [f.contentWindow];"
             "document.body.appendChild(f); var w = f.contentWindow, d = w.document.open();"
             "d.write('<p>x</p>'); d.close(); var p = d.createElement('p'); d.body.appendChild(p);"
             "r.push(w.parent === window, w.top === window, w.frameElement === f, w.self === w, d === f.contentDocument,"
             " d.body.childNodes.length > 0, w.Array === Array, typeof w.setTimeout);"
             "var o = document.createElement('iframe'); o.src = 'https://example.com/'; document.body.appendChild(o);"
             "r.push(o.contentWindow !== null, o.contentDocument, typeof o.contentWindow.postMessage);"
             "var s = document.createElement('iframe'); s.srcdoc = '<b id=b>hi</b>'; document.body.appendChild(s);"
             "r.push(s.contentDocument.getElementById('b').textContent);"
             "var got = []; f.onload = function () { got.push('el'); }; w.addEventListener('load', function () { got.push('win'); });"
             "setTimeout(function () { var g = document.createElement('iframe'); g.onload = function () { got.push('late'); };"
             " document.body.appendChild(g); }, 10);"
             "setTimeout(function () { document.title = r.join(' ') + ' ' + got.join(','); }, 200);</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 600);
        oks("a blank iframe in the page has a window and a document to write into, and is told load",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "",
            " true true true true true true true function true  function hi win,el,late");
    }
    oks("a frame view belongs only to its live document and is revoked on sandbox changes",
        titled("<body><iframe id=x></iframe><script>var f=document.getElementById('x'),w=f.contentWindow,"
               "d=f.contentDocument,r=[d.defaultView===w,w.scrollY,w.pageYOffset];"
               "f.setAttribute('sandbox','allow-scripts');r.push(d.defaultView===null,typeof w.innerHeight,"
               "f.contentDocument===null,typeof f.contentWindow.innerWidth);document.title=r.join()</script>"),
        "true,0,0,true,undefined,true,undefined");
    oks("FileList is there to be tested against, and a file field holds an empty one",
        titled("<body><input id=f type=file><input id=t><script>var f = document.getElementById('f').files;"
               "document.title = [typeof FileList, f instanceof FileList, f.length, f.item(0), [...f].length,"
               " document.getElementById('t').files, ({}) instanceof FileList].join(' ');</script></body>"),
        "function true 0  0  false");
    {
        load("<body><video id=v></video><script>var v=document.getElementById('v');"
             "v.play().then(function(){document.title='played'});</script>");
        char err[128];
        run_scripts(&page, err, sizeof(err), 0);
        int slot = jd_media_of_node(dom_by_id(&page, "v"));
        /* Deliver the settlement on its own, with no listener to enter JS. */
        jd_media_pump();
        if (slot >= 0) jd_media_tell(slot, "");
        jd_J.steps = JS_STEP_CAP - 1;
        jd_media_pump();
        oks("a play promise gets its own budget after an earlier task ran out of steps",
            page.title >= 0 ? page.arena + page.title : "", "played");
        jd_J.steps = 23;
        jd_J.nest++;
        jd_begin_task();
        jd_J.nest--;
        ok("a nested callback cannot reset a running task's step limit", jd_J.steps == 23);
    }
    oks("a page defines a thousand custom elements, as YouTube's does, and each is there",
        titled("<body><script>var made = 0; for (var i = 0; i < 1000; i++) {"
               " customElements.define('x-el-' + i, class extends HTMLElement {}); }"
               " for (var j = 0; j < 1000; j++) if (customElements.get('x-el-' + j)) made++;"
               " document.title = made + ' ' + (document.createElement('x-el-999') instanceof HTMLElement);</script></body>"),
        "1000 true");
    {
        load("<body><video id=v></video><script>var v=document.getElementById('v');"
             "v.onratechange=function(){document.title='rate';v.volume=.5};"
             "v.onvolumechange=function(){document.title+=' then volume'};</script>");
        char err[128];
        run_scripts(&page, err, sizeof(err), 0);
        int node = dom_by_id(&page, "v");
        jd_mq_add(0, node, "ratechange");
        for (int i = 1; i < JD_MQ; i++) jd_mq_add(0, node, "");
        jd_J.ran_out = 1;
        jd_media_pump();
        jd_J.ran_out = 0;
        ok("media events survive a spent script turn", jd_mq_n == JD_MQ);
        jd_media_pump();
        ok("a full media queue keeps the handler's new event for the next turn",
           jd_mq_n == 1 && page.title >= 0 && same_text(page.arena + page.title, "rate"));
        jd_media_pump();
        oks("queued media handlers run once in order",
            page.title >= 0 ? page.arena + page.title : "", "rate then volume");
    }
    oks("media playback rates and fastSeek are available before loading",
        titled("<body><video id=v></video><script>var v=document.getElementById('v');"
               "v.playbackRate=1.5; var reason=''; try{v.playbackRate=-2}catch(e){reason=e.name}"
               "document.title=[v.playbackRate,v.defaultPlaybackRate,typeof v.fastSeek,reason].join(' ');</script>"),
        "1.5 1 function NotSupportedError");
    oks("new Audio makes an <audio>, which says what it can play",
        titled("<body><script>var a = new Audio(); document.title = [a.tagName, a instanceof HTMLAudioElement,"
               " a.preload, a.paused, a.canPlayType('audio/mp4; codecs=\"mp4a.40.2\"'), a.canPlayType('audio/ogg'),"
               " Audio.prototype === HTMLAudioElement.prototype].join(' ');</script></body>"),
        "AUDIO true auto true probably  true");
    oks("the four kinds of character data are there by name, as a polyfill patches them",
        titled("<body><script>document.title = ['Text', 'Comment', 'CDATASection', 'ProcessingInstruction'].map(function (n) {"
               " return typeof window[n] + ':' + (window[n].prototype instanceof CharacterData); }).join(' ')"
               " + ' ' + (CDATASection.prototype instanceof Text);</script></body>"),
        "function:true function:true function:true function:true true");
    oks("ShadowRoot is there to be asked about, and nothing is one until a script makes it",
        titled("<body><script>document.title = [typeof ShadowRoot, document.body.parentNode instanceof ShadowRoot,"
               " document.body.shadowRoot, 'attachShadow' in Element.prototype,"
               " ShadowRoot.prototype instanceof DocumentFragment].join(' ');</script></body>"),
        "function false  true true");
    oks("and a page can add a method to Element.prototype that every element has",
        titled("<body><p id=p>x</p><script>Element.prototype.hi = function(){ return 'hi ' + this.id; };"
               "document.title = document.getElementById('p').hi();</script></body>"),
        "hi p");
    oks("the tree walks the way the standard's does, text nodes and all",
        titled("<body><p id=u><b>a</b> <i id=b>b</i></p><script>var u = document.getElementById('u');"
               "document.title = [u.childNodes.length, u.children.length, u.firstChild.nodeName,"
               " u.firstChild.nextSibling.nodeType, u.firstElementChild.nextElementSibling.id,"
               " u.lastChild.previousSibling.nodeName, document.getElementById('b').parentElement.id,"
               " document.documentElement.parentNode === document, u.childElementCount].join(' ');"
               "</script></body>"),
        "3 2 B 3 b #text u true 2");
    /* The page's own <html>, with what it wrote on it, is the document
       element: the parser keeps every page under a root of its own, which a
       script reading documentElement.lang or swapping no-js for js got
       instead, and which has neither. */
    oks("the document element is the page's own html, and nothing stands between it and the document",
        titled("<!doctype html><html lang=en class=no-js><head><title>t</title></head><body><p>x</p><script>"
               "var r = document.documentElement; r.className = r.className.replace('no-js', 'js');"
               "var up = 0; document.body.addEventListener('click', function(e){ up = e.composedPath().length; });"
               "document.body.click();"
               "document.title = [r.lang, r.className, r.firstElementChild.nodeName, document.head.parentNode === r,"
               " r.parentNode === document, r.parentElement, document.querySelectorAll('html').length,"
               " document.querySelector(':root') === r, document.getElementsByTagName('*')[0] === r,"
               " document.firstElementChild === r, document.children[0] === r, up].join(' ');</script></body></html>"),
        "en js HEAD true true  1 true true true true 4");
    oks("children and getElementsByClassName follow the document",
        titled("<body><div id=d><p class='a b'>1</p></div><script>var d = document.getElementById('d');"
               "var kids = d.children, found = document.getElementsByClassName('b a');"
               "var before = kids.length + ',' + found.length;"
               "var p = document.createElement('p'); p.className = 'b a'; d.appendChild(p);"
               "document.title = before + ' ' + kids.length + ',' + found.length + ' '"
               " + (found.item(1) === p) + ' ' + (d.children === kids);</script></body>"),
        "1,1 2,2 true true");
    oks("closest, matches and contains",
        titled("<body><nav class=menu><a id=a href=#><b id=b>x</b></a></nav><script>"
               "var b = document.getElementById('b');"
               "document.title = [b.closest('nav.menu').tagName, b.closest('a').id,"
               " b.matches('a > b'), b.matches('nav > b'), document.body.contains(b),"
               " b.contains(document.body), document.contains(b)].join(' ');</script></body>"),
        "NAV a true false true false true");
    oks("textContent written replaces what was there, and what was there is taken out",
        titled("<body><div id=d><span id=s>old</span></div><script>var d = document.getElementById('d');"
               "var s = document.getElementById('s'); d.textContent = 'new';"
               "document.title = d.textContent + ' ' + (s.parentNode === null) + ' ' + d.childNodes.length;"
               "</script></body>"),
        "new true 1");
    oks("normalize drops empty text and keeps the first nonempty node in each run",
        titled("<body><script>var f=document.createDocumentFragment(), list=f.childNodes;"
               "var empty=new Text(''), first=new Text('A'), tail=new Text('B');"
               "f.append(empty,first,new Text(''),tail,new Comment('gap'),new Text(''),new Text('C'));"
               "f.normalize(); f.normalize();"
               "document.title=[list.length,f.firstChild===first,first.data,empty.parentNode===null,"
               "tail.parentNode===null,list[1].nodeType,f.lastChild.data].join(' ');</script></body>"),
        "3 true AB true true 8 C");
    oks("document normalize continues past an empty node at the end of a subtree",
        titled("<body><div id=d><i></i><b></b></div><script>var d=document.getElementById('d');"
               "d.firstChild.appendChild(new Text('')); d.lastChild.append('x','y');"
               "d.appendChild(new Text('')); document.normalize();"
               "document.title=[d.childNodes.length,d.firstChild.childNodes.length,"
               "d.lastChild.childNodes.length,d.textContent].join(' ');</script></body>"),
        "2 0 1 xy");
    oks("innerHTML reads as markup and writes elements a script can find",
        titled("<body><div id=d><b class=x>a &amp; b</b><br></div><script>var d = document.getElementById('d');"
               "var before = d.innerHTML;"
               "d.innerHTML = '<p id=made title=\"q&quot;\">made <i>here</i></p><script>window.bad = 1<\\/script>';"
               "document.title = before + ' | ' + document.getElementById('made').textContent + ' | '"
               " + document.getElementById('made').title + ' | ' + d.querySelectorAll('i').length"
               " + ' ' + typeof bad;</script></body>"),
        "<b class=\"x\">a &amp; b</b><br> | made here | q\" | 1 undefined");
    oks("outerHTML and insertAdjacentHTML put markup where they say",
        titled("<body><div id=d><p id=p>p</p></div><script>var p = document.getElementById('p');"
               "p.insertAdjacentHTML('beforebegin', '<i>1</i>');"
               "p.insertAdjacentHTML('afterbegin', '<i>2</i>');"
               "p.insertAdjacentHTML('beforeend', '<i>3</i>');"
               "p.insertAdjacentHTML('afterend', '<i>4</i>');"
               "var d = document.getElementById('d'); var s = d.innerHTML;"
               "p.outerHTML = '<em>gone</em>';"
               "document.title = s + ' ' + d.textContent;</script></body>"),
        "<i>1</i><p id=\"p\"><i>2</i>p<i>3</i></p><i>4</i> 1gone4");
    oks("a copy is a copy: its attributes are its own, and deep takes the children",
        titled("<body><div id=d class=one><span>x</span></div><script>var d = document.getElementById('d');"
               "var c = d.cloneNode(true), s = d.cloneNode(false);"
               "c.className = 'two'; c.id = 'c';"
               "document.title = d.className + ' ' + c.className + ' ' + c.innerHTML + ' ['"
               " + s.innerHTML + '] ' + d.id;</script></body>"),
        "one two <span>x</span> [] d");
    oks("dataset, hidden and attributes are views of the attributes",
        titled("<body><div id=d data-user-id=7 hidden></div><script>var d = document.getElementById('d');"
               "var a = d.dataset.userId + ' ' + d.hidden; d.dataset.fooBar = 'z'; d.hidden = false;"
               "var names = []; for (var i = 0; i < d.attributes.length; i++) names.push(d.attributes[i].name);"
               "document.title = a + ' ' + d.getAttribute('data-foo-bar') + ' ' + d.hasAttribute('hidden')"
               " + ' ' + names.join(',');</script></body>"),
        "7 true z false id,data-user-id,data-foo-bar");
    oks("style is an object that writes the style attribute",
        titled("<body><div id=d style='color: red'></div><script>var d = document.getElementById('d');"
               "d.style.display = 'none'; d.style.backgroundColor = 'blue'; d.style.color = '';"
               "var r = d.style.display + ' ' + d.style.getPropertyValue('background-color');"
               "d.style.transition = 'x';"
               "document.title = r + ' | ' + d.getAttribute('style') + ' | ' + ('transition' in d.style)"
               " + ' ' + d.style.length;</script></body>"),
        "none blue | display: none; background-color: blue; | true 2");
    {
        /* And the browser is told which elements' styles to read again. */
        load("<body><div id=d></div><p id=q style='color:red'></p>"
             "<script>document.getElementById('d').style.display = 'none';</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        int first = jsdom_next_restyled();
        ok("an element whose style a script wrote is handed back to be read again, once",
           first == dom_by_id(&page, "d") && jsdom_next_restyled() < 0);
    }
    oks("an element taken out of the page is not found in it",
        titled("<body><p id=gone class=g>x</p><script>var p = document.getElementById('gone'); p.remove();"
               "document.title = [document.getElementById('gone'), document.querySelector('.g'),"
               " document.getElementsByClassName('g').length, p.isConnected].join(' ');</script></body>"),
        "  0 false");
    oks("select type follows the presence of multiple, including changes through the property",
        titled("<body><select id=s multiple=false></select><script>"
               "var s=document.getElementById('s'), types=[s.type];"
               "s.multiple=false; types.push(s.type); s.multiple=true; types.push(s.type);"
               "s.removeAttribute('multiple'); types.push(s.type); document.title=types.join(' ');"
               "</script></body>"),
        "select-multiple select-one select-multiple select-one");
    oks("input selection clamps to the value and keeps its direction across focus changes",
        titled("<input id=q value=hello><textarea id=t>book</textarea><script>"
               "var q=document.getElementById('q'),t=document.getElementById('t');q.focus();"
               "q.setSelectionRange(1,4,'backward');t.select();var a=[document.activeElement===t,"
               "q.selectionStart,q.selectionEnd,q.selectionDirection,t.selectionStart,t.selectionEnd];"
               "q.selectionStart=12;a.push(q.selectionStart,q.selectionEnd);q.selectionEnd=2;"
               "a.push(q.selectionStart,q.selectionEnd);q.value='new';a.push(q.selectionStart,q.selectionDirection);"
               "document.title=a.join()</script>"),"true,1,4,backward,0,4,5,5,2,2,3,none");
    oks("textarea selection counts UTF-16 units and input conversion can resize the field",
        titled("<textarea id=q></textarea><input id=c type=checkbox><script>var q=document.getElementById('q'),"
               "c=document.getElementById('c');q.value='a\\uD83D\\uDE42\\nz';q.setSelectionRange(1,3);"
               "var a=[q.textLength,q.selectionStart,q.selectionEnd];q.setSelectionRange(2,{valueOf(){q.value='x';return 7}});"
               "a.push(q.selectionStart,q.selectionEnd,c.selectionStart===null);try{c.setSelectionRange(0,0)}"
               "catch(e){a.push(e.name)}document.title=a.join()</script>"),"5,1,3,1,1,true,InvalidStateError");
    oks("textarea edits keep the default and markup separate until form reset",
        titled("<form id=f><textarea id=t value=unused>\r\none\rtwo</textarea></form><script>"
               "let t=document.getElementById('t'),f=document.getElementById('f'),a=[t.value==='one\\ntwo'];"
               "t.value='A\\r\\nB\\rC';let c=t.cloneNode(true);c.value='clone';"
               "a.push(t.value==='A\\nB\\nC',t.defaultValue==='one\\ntwo',t.getAttribute('value'),t.textLength);"
               "t.defaultValue='reset';function stop(e){e.preventDefault()}f.addEventListener('reset',stop);"
               "f.reset();a.push(t.value==='A\\nB\\nC');f.removeEventListener('reset',stop);f.reset();"
               "a.push(t.value,c.value);document.title=a.join()</script>"),"true,true,true,unused,5,true,reset,clone");
    oks("textarea type stays textarea regardless of the type attribute",
        titled("<body><script>var t=document.createElement('textarea');"
               "t.setAttribute('type','text'); document.title=t.type;</script></body>"),
        "textarea");
    oks("a form's controls are properties of it by name, and a select says what is chosen",
        titled("<body><form id=f><input name=q value=zelr><select id=s><option value=a>A"
               "<option value=b selected>B</select></form><script>var f = document.getElementById('f');"
               "var s = document.getElementById('s');"
               "var r = f.q.value + ' ' + s.value + ' ' + s.selectedIndex + ' ' + f.elements.length;"
               "s.selectedIndex = 0;"
               "document.title = r + ' ' + s.value + ' ' + s.options[1].selected;</script></body>"),
        "zelr b 1 2 a false");
    oks("multiple lists can start empty and keep independent selections",
        titled("<body><select id=s multiple><option>A<option>B</select>"
               "<select id=t multiple><option selected>A<option selected>B</select>"
               "<script>var s=document.getElementById('s'),t=document.getElementById('t');"
               "document.title=[s.selectedIndex,s.value,s.options[0].selected,t.selectedIndex,"
               "t.options[0].selected,t.options[1].selected].join('|');</script></body>"),
        "-1||false|0|true|true");
    oks("a select defaults to its first enabled option and exposes that in selectedOptions",
        titled("<body><select id=s><option disabled>Empty<optgroup disabled><option>Locked"
               "<optgroup><option id=a value=x>North<option value=x>South</select>"
               "<script>var s=document.getElementById('s'),o=s.options,z=s.selectedOptions;"
               "var r=[o.length,s.value,s.selectedIndex,z.length,z[0]===o[2],"
               "o[1].matches(':disabled'),o[2].matches(':checked')];"
               "s.selectedIndex=3;r.push(z[0]===o[3]);s.value='x';r.push(s.selectedIndex,z.length);"
               "document.title=r.join()</script>"),"4,x,2,1,true,true,true,true,2,1");
    oks("an explicit empty selection survives reads and does not change HTML defaults",
        titled("<body><form id=f><select name=flavor id=s><option value=a>A<option selected value=b>B</select></form>"
               "<script>var s=document.getElementById('s'),a=s.options[0],b=s.options[1],z=s.selectedOptions;"
               "s.value='none';var r=[s.selectedIndex,s.value,z.length,b.selected,b.defaultSelected,"
               "new FormData(document.getElementById('f')).has('flavor')];"
               "a.selected=true;r.push(a.selected,b.selected,b.hasAttribute('selected'),a.defaultSelected);"
               "s.selectedIndex=-1;r.push(s.selectedIndex,s.querySelector(':checked')===null);"
               "document.title=r.join()</script>"),"-1,,0,false,true,false,true,false,true,false,-1,true");
    oks("FormData sends multiple selected values in order and skips disabled groups",
        titled("<form id=f><select multiple name=day id=d><option selected>Sun<option selected disabled>Mon"
               "<optgroup disabled><option selected>Tue</optgroup><option value=w>Wed</select></form>"
               "<script>var s=document.getElementById('d'),f=document.getElementById('f');s.options[3].selected=true;"
               "var r=[s.selectedOptions.length,new FormData(f).getAll('day').join('|')];"
               "s.value='w';r.push(s.selectedIndex,s.selectedOptions.length,new FormData(f).get('day'));"
               "document.title=r.join()</script>"),"4,Sun|w,3,1,w");
    oks("FormData respects form owners and collapses only implicit option values",
        titled("<body><select name=a form=f><option>  West  \n  Coast  </select>"
               "<form id=f><select name=a form=g><option>East</select><select name=a>"
               "<option value='  South  '>South</select></form><form id=g></form>"
               "<script>var s=document.querySelector('select'),x=s.options[0];"
               "document.title=[x.text,s.value,x.textContent!==x.text,"
               "new FormData(document.getElementById('f')).getAll('a').join('|')+'!'].join()</script>"),
        "West Coast,West Coast,true,West Coast|  South  !");
    oks("option constructor keeps its current state separate from its default",
        titled("<script>var a=new Option('N','n',true,false),b=new Option('S','s',false,true);"
               "document.title=[a.selected,a.defaultSelected,b.selected,b.defaultSelected].join()</script>"),
        "false,true,true,false");
    oks("DOMRect orders the edges while keeping signed fractional sizes",
        titled("<body><script>var r = new DOMRect(10.5, 4.25, -3.25, -5.5);"
               "document.title = [r.x, r.y, r.width, r.height, r.left, r.right, r.top, r.bottom].join(' ');"
               "</script></body>"),
        "10.5 4.25 -3.25 -5.5 7.25 10.5 -1.25 4.25");
    oks("DOMRectReadOnly defaults undefined coordinates and omitted sizes to zero",
        titled("<body><script>var r = new DOMRectReadOnly(undefined, 2, -4);"
               "document.title = [r.x, r.height, r.left, r.right, r.top, r.bottom].join(' ');"
               "</script></body>"),
        "0 0 -4 0 2 2");
    {
        /* getBoundingClientRect from where the layout put the element, in the
           window's terms: the page scrolled by thirty is thirty higher. */
        jsdom_boxes_with(fake_box);
        jsdom_view(800, 600, 30);
        oks("a box is where the layout put it, less the scroll",
            titled("<body><div id=d></div><script>var r = document.getElementById('d').getBoundingClientRect();"
                   "document.title = [r.left, r.top, r.width, r.height, r.bottom,"
                   " document.documentElement.clientWidth].join(' ');</script></body>"),
            "10 70 50 20 90 800");
        /* elementFromPoint: the element of what was drawn there, the
           document element where nothing was, nothing outside the window.
           Scrolled by thirty, the window's ten is the page's forty. */
        jsdom_points_with(fake_point);
        oks("elementFromPoint is the element drawn at a point of the window, and what it is inside",
            titled("<html><body><p><b id=hit>word</b></p><script>"
                   "var a = document.elementFromPoint(10, 10), b = document.elementFromPoint(10, 90),"
                   " c = document.elementFromPoint(10, 300), d = document.elementFromPoint(-1, 10),"
                   " e = document.elementFromPoint(900, 10);"
                   "document.title = [a && a.id, b === document.documentElement, c === document.documentElement, d, e,"
                   " document.elementsFromPoint(10, 10).map(function(x){ return x.nodeName; }).join(',')].join(' ');"
                   "</script></body></html>"),
            "hit true true   B,P,BODY,HTML");
        jsdom_points_with(0);
        jsdom_boxes_with(0);
        jsdom_view(0, 0, 0);
        oks("and with nothing laid out it is nowhere, with no size",
            titled("<body><div id=d></div><script>var r = document.getElementById('d').getBoundingClientRect();"
                   "document.title = [r.left, r.top, r.width, r.height].join(' ');</script></body>"),
            "0 0 0 0");
    }

    /* --- scripts a page adds, and ones it must not run ----------------------------- */
    oks("a script inside a template does not run",
        titled("<body><template><script>document.title = 'ran';</script></template>"
               "<script>document.title = document.title || 'kept';</script></body>"),
        "kept");
    oks("a template's content is a fragment a script can stamp out",
        titled("<body><template id=t><li class=row>x</li></template><ul id=u></ul><script>"
               "var t = document.getElementById('t'), u = document.getElementById('u');"
               "u.appendChild(t.content.cloneNode(true)); u.appendChild(document.importNode(t.content, true));"
               "document.title = u.querySelectorAll('.row').length + ' ' + t.content.nodeType + ' '"
               " + document.querySelectorAll('template .row').length;</script></body>"),
        "2 11 0");
    oks("a template copied deep brings the contents of a template inside its own",
        titled("<body><script>var t = document.createElement('template'), t2 = document.createElement('template');"
               "t2.content.appendChild(document.createElement('div')); t.content.appendChild(t2);"
               "var c = t.cloneNode(true), d = document.importNode(t, true);"
               "document.title = c.content.childNodes.length + ' ' + c.content.firstChild.content.childNodes.length"
               " + ' ' + d.content.firstChild.content.childNodes.length + ' ' + t.cloneNode(false).content.childNodes.length;"
               "</script></body>"),
        "1 1 1 0");
    oks("markup written <?like this> is a comment of those words, in a page and in a template's markup",
        titled("<body><template id=t><p>a<?lit$1$>b</p><i>c</i></template><script>var f = document.getElementById('t').content,"
               " p = f.firstChild, t2 = document.createElement('template');"
               "t2.innerHTML = '<a>x</a><?lit$2$><b></b>';"
               "document.title = p.childNodes.length + ' ' + p.childNodes[1].nodeType + ' ' + p.childNodes[1].data + ' '"
               " + f.childNodes.length + ' ' + t2.content.childNodes.length + ' ' + t2.content.childNodes[1].data;"
               "</script></body>"),
        "3 8 ?lit$1$ 2 3 ?lit$2$");
    oks("a dataset's entries are its own properties: listed, copied, gone with their attribute, and written through",
        titled("<body><div id=d data-user-id=7 data-x-y=a data-plain=p></div><script>var d = document.getElementById('d');"
               "var first = Object.keys(d.dataset).join(','), copy = JSON.stringify(Object.assign({}, d.dataset));"
               "d.removeAttribute('data-x-y'); d.dataset.newOne = 'n';"
               "var inn = []; for (var k in d.dataset) inn.push(k);"
               "document.title = first + ' ' + copy + ' ' + inn.join(',') + ' ' + d.getAttribute('data-new-one') + ' ' + ('userId' in d.dataset);"
               "</script></body>"),
        "userId,xY,plain {\"userId\":\"7\",\"xY\":\"a\",\"plain\":\"p\"} userId,plain,newOne n true");
    oks("window.visualViewport is the window, at a scale of one, an event target a page cannot make another of",
        titled("<body><script>var v = window.visualViewport, n = 0; v.addEventListener('resize', function () { n++; });"
               "v.dispatchEvent(new Event('resize')); var made = ''; try { new VisualViewport(); } catch (e) { made = e.name; }"
               "document.title = [v.width === innerWidth, v.height === innerHeight, v.scale, v.offsetLeft, n,"
               " v instanceof EventTarget, made].join(' ');</script></body>"),
        "true true 1 0 1 true TypeError");
    /* XPath: htmx 2 compiles this expression as it loads and stopped on the
       missing XPathEvaluator, and OzBargain's script after it. */
    oks("htmx's XPath finds the elements with hx-on attributes, in document order",
        titled("<body><div><p class=x>one</p><button hx-on:click=\"go()\">b</button><i>no</i>"
               "<span data-hx-on-load=\"x\">s</span></div><script>"
               "var e = new XPathEvaluator().createExpression('.//*[@*[ starts-with(name(), \"hx-on:\") or "
               "starts-with(name(), \"data-hx-on:\") or starts-with(name(), \"hx-on-\") or starts-with(name(), \"data-hx-on-\") ]]');"
               "var it = e.evaluate(document.body), n, found = [];"
               "while (n = it.iterateNext()) found.push(n.tagName);"
               "document.title = found.join(',');</script></body>"),
        "BUTTON,SPAN");
    oks("document.evaluate answers node sets, numbers, strings and booleans, on every axis, and refuses bad syntax",
        titled("<body><h1>Headline</h1><ul><li>first</li><li>second</li><li>third</li></ul>"
               "<div id=outer><div id=inner><b>bold</b></div></div><p class=x>p</p><script>var d = document;"
               "var a = d.evaluate('//p[@class=\"x\"]', d, null, XPathResult.ORDERED_NODE_SNAPSHOT_TYPE, null).snapshotLength;"
               "var c = d.evaluate('count(//li)', d, null, XPathResult.NUMBER_TYPE, null).numberValue;"
               "var s = d.evaluate('string(//li[2])', d, null, XPathResult.STRING_TYPE, null).stringValue;"
               "var f = d.evaluate('//b/ancestor::div[1]/@id', d, null, XPathResult.FIRST_ORDERED_NODE_TYPE, null).singleNodeValue.value;"
               "var l = d.evaluate('//li[last()]/text()', d, null, 9, null).singleNodeValue.nodeValue;"
               "var bo = d.evaluate('count(//li) > 2 and contains(//h1, \"Head\")', d, null, 3, null).booleanValue;"
               "var sib = d.evaluate('//li[1]/following-sibling::li', d, null, 7, null).snapshotItem(1).textContent;"
               "var err = ''; try { d.evaluate('//p[', d, null, 0, null); } catch (x) { err = x.name; }"
               "document.title = [a, c, s, f, l, bo, sib, err].join(' ');</script></body>"),
        "1 3 second inner third true third SyntaxError");
    {
        /* FontFace: Duolingo stopped on the undefined and sent itself to its
           page for browsers it does not support. Loading comes to nothing at
           once, as document.fonts has it. */
        load("<body><script>var f = new FontFace('Brand', 'url(brand.woff2)', { weight: '700' }), before = f.status;"
             "var bare = ''; try { FontFace('x', 'y'); } catch (e) { bare = e.name; }"
             "f.load().then(function (x) { document.fonts.add(x);"
             " document.title = [before, x === f, f.status, f.family, f.weight, f.style, bare].join(' '); });"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 300);
        oks("a FontFace is made, loads at once to nothing, and must be made with new",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "",
            "unloaded true loaded Brand 700 normal TypeError");
    }
    {
        /* Element.animate is at its end at once, keeping its last frame when
           its fill says to, and finishes as an animation does: sites test for
           it before they let a page work. */
        load("<body><div id=d></div><script>var d = document.getElementById('d'), n = 0;"
             "var a = d.animate([{ opacity: 0 }, { opacity: 0.5 }], { duration: 300, fill: 'forwards' });"
             "a.onfinish = function () { n++; };"
             "var b = d.animate({ width: ['1px', '9px'] }, 200), frames = b.effect.getKeyframes().length;"
             "a.finished.then(function (x) { document.title = [x === a, a.playState, d.style.opacity, n, d.style.width === '',"
             " frames, a instanceof Animation, a instanceof EventTarget, 'animate' in Element.prototype].join(' '); });"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 300);
        oks("an animation is finished at once, keeps its last frame when it fills forwards, and says it finished once",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "",
            "true finished 0.5 1 true 2 true true true");
    }
    {
        /* An intersection entry is an IntersectionObserverEntry, and what it
           says is on the prototype: lazy loading libraries look there before
           they trust the observer. */
        load("<body><div id=t>seen</div><script>var got = '';"
             "var o = new IntersectionObserver(function (es) { var e = es[0];"
             " got = [e instanceof IntersectionObserverEntry, typeof e.isIntersecting, typeof e.intersectionRatio].join(' '); });"
             "o.observe(document.getElementById('t'));"
             "setTimeout(function () { var p = IntersectionObserverEntry.prototype;"
             " document.title = got + ' ' + ('isIntersecting' in p) + ' ' + ('intersectionRatio' in p); }, 50);"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 400);
        oks("an intersection entry is an IntersectionObserverEntry, and its prototype has what it says",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "",
            "true boolean number true true");
    }
    oks("document.title gives the title with its white space taken off the ends and each run made one space",
        titled("<head><title>\n    Word  of\tthe day | Site\n  </title></head><body><script>"
               "var a = '[' + document.title + ']'; document.title = ' set  again '; document.title = a + '[' + document.title + ']';"
               "</script></body>"),
        "[Word of the day | Site][set again]");
    oks("white space is in the tree as it was written: the page's, a template's space that Svelte fills in, and innerHTML's",
        titled("<body><div id=w>\n  <p>a</p>\n</div><script>function v(s) { return s.replace(/\\n/g, 'N').replace(/ /g, '_'); }"
               "var t = document.createElement('template'); t.innerHTML = '<p> </p>';"
               "var p = t.content.firstChild.cloneNode(true); p.firstChild.nodeValue = 'set';"
               "var d = document.createElement('div'); d.innerHTML = '<p> </p>\\n <i>x</i>'; var w = document.getElementById('w');"
               "document.title = [w.childNodes.length, v(w.firstChild.data), t.content.firstChild.childNodes.length, p.textContent,"
               " d.childNodes.length, v(d.childNodes[1].data)].join(' ');"
               "</script></body>"),
        "3 N__ 1 set 3 N_");
    oks("a built-in the browser wrote as script prints as native code, as every built-in does, and a page's own function as itself",
        titled("<body><script>function mine() { return 1; } function nat(f) { return String(f).indexOf('[native code]') > 0; }"
               "document.title = [nat(ReadableStream), nat(indexedDB.open), nat(Function.prototype.toString.call(IDBFactory)),"
               " nat(fetch), nat(mine), String(mine), String(IDBFactory)].join(' ');"
               "</script></body>"),
        "true true true true false function mine() { return 1; } function IDBFactory() { [native code] }");
    oks("a script a page makes and appends runs when it is put in the page",
        titled("<body><script>var s = document.createElement('script');"
               "s.textContent = 'document.title = \"inserted \" + (document.currentScript === s);';"
               "document.body.appendChild(s);</script></body>"),
        "inserted true");
    {
        jsdom_fetch_with(fake_script);
        load("<body><p id=out>no</p><script>var s = document.createElement('script');"
             "s.src = 'x.js#document.getElementById(\"out\").textContent = \"fetched\";';"
             "s.onload = function(){ document.title = 'loaded'; };"
             "document.head.appendChild(s);</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("and one with a src waits for the next pass rather than running inside appendChild",
            content_of(dom_by_id(&page, "out")), "no");
        pump_until(1, 2000);
        oks("then runs", content_of(dom_by_id(&page, "out")), "fetched");
        oks("and is told it loaded", page.title >= 0 ? page.arena + page.title : "", "loaded");
        jsdom_fetch_with(0);
    }
    {
        /* Fetched without waiting (0.117.0): the inserted scripts' files come
           as asks, the page's timers go on while they do, each runs when its
           file has come (the faster one first, whatever order they were put
           in), then is told load; one that will not come is told error. On
           Imgur the gallery waited behind dozens of ad scripts, each fetched
           while everything else stood still. */
        static char was[sizeof(jd_address)];
        w_copy(was, (int)sizeof(was), jd_address, (int)sizeof(was));
        jsdom_at("https://www.site.test/");
        jsdom_fetch_with(fake_script);
        jsdom_script_asks_with(fake_sask_start, fake_sask_poll, fake_ask_end);
        ask_order[0] = 0;
        load("<body><script>window.order = [];"
             "function put(src, name) { var s = document.createElement('script'); s.src = src;"
             " s.onload = function () { order.push(name + ' load'); };"
             " s.onerror = function () { order.push(name + ' error'); };"
             " document.head.appendChild(s); }"
             "put('https://www.site.test/slow.js#order.push(\"slow ran\");', 'slow');"
             "put('https://www.site.test/fast.js#order.push(\"fast ran\");', 'fast');"
             "put('https://www.site.test/missing.js', 'missing');"
             "setTimeout(function () { order.push('timer'); }, 0); order.push('inserted');"
             "var iv = setInterval(function () { if (order.indexOf('slow load') < 0) return; clearInterval(iv);"
             " var at = function (w) { return order.indexOf(w); };"
             " document.title = [order[0], at('timer') < at('slow ran'), at('fast ran') < at('slow ran'),"
             " at('fast ran') < at('fast load'), at('slow ran') < at('slow load'), at('missing error') >= 0].join(' '); }, 5);"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        for (int k = 0; k < 40 && !(page.title >= 0 && page.arena[page.title]); k++) {
            ask_budget = 100;
            jsdom_timers();
            jsdom_requests();
            sleep_ms(10);
        }
        oks("a script a page puts in is fetched while the page goes on, and run when it has come",
            page.title >= 0 ? page.arena + page.title : "", "inserted true true true true true");

        /* What waits goes in two rounds, the page's own site first: one
           started a pass, so the order they were asked in is the order. */
        ask_order[0] = 0;
        load("<body><script>"
             "['https://ads.other.test/a.js', 'https://cdn.site.test/b.js', '/c.js', '//www.site.test/d.js',"
             " 'https://site.test.other.test/e.js'].forEach(function (u) {"
             " var s = document.createElement('script'); s.src = u; document.head.appendChild(s); });"
             "</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        for (int k = 0; k < 20; k++) {
            ask_budget = 1;
            jsdom_timers();
            jsdom_requests();
            sleep_ms(10);
        }
        oks("the page's own site's scripts are asked for first", ask_order, "b.js c.js d.js a.js e.js");
        /* A deferred interface bundle takes no slot. The player script
           can finish and the interface still runs once when enabled. */
        ask_order[0] = 0;
        load("<body><script>window.order=[];"
             "['slow.js','fast.js'].forEach(function (url) {"
             " var s=document.createElement('script'); s.src=url; document.head.appendChild(s); });"
             "</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jd_defer_script = defer_slow_script;
        ask_budget = 8;
        for (int k = 0; k < 4; k++) {
            jsdom_timers();
            jsdom_requests();
            sleep_ms(10);
        }
        oks("a deferred script leaves the request slot free", ask_order, "fast.js");
        ok("the deferred script stays queued without polling", jd_nsq == 1 && !jd_scripts_waiting());
        jd_defer_script = 0;
        for (int k = 0; k < 5; k++) jsdom_requests();
        oks("the queued script resumes once", ask_order, "fast.js slow.js");
        ok("no script remains queued", !jd_nsq);
        jsdom_script_asks_with(0, 0, 0);

        jsdom_asks_with(fake_ask_start, fake_ask_poll, fake_ask_end);
        ask_order[0] = 0;
        load("<body><script>window.got = [];"
             "['https://ads.other.test/x', 'https://api.site.test/y', 'https://ads.other.test/z', '/w']"
             ".forEach(function (u) { fetch(u).then(function (r) { return r.text(); })"
             " .then(function (t) { got.push(t); if (got.length == 4) document.title = got.join(' '); }); });"
             "</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        for (int k = 0; k < 20; k++) {
            ask_budget = 1;
            jsdom_timers();
            jsdom_requests();
        }
        oks("and so are its requests", ask_order, "y w x z");
        oks("and every one is answered", page.title >= 0 ? page.arena + page.title : "", "ok ok ok ok");
        ask_order[0] = 0;
        ask_budget = 8;
        load("<script>var a=navigator.sendBeacon('/report1','small');"
             "var b=navigator.sendBeacon('/report2','x'.repeat(65531));"
             "var c=navigator.sendBeacon('/extra','x');"
             "fetch('https://cdn.other.test/segment').then(function(){document.title+=' done'});"
             "document.title=[a,b,c].join(' ');</script>");
        run_scripts(&page, err, sizeof(err), 0);
        oks("beacons return immediately and share a 64 KiB quota",
            page.title >= 0 ? page.arena + page.title : "", "true true false");
        jsdom_requests();
        oks("a cross-site video segment starts before a single background report", ask_order, "segment report1");
        jsdom_requests();
        oks("the next report waits for the previous one", ask_order, "segment report1 report2");
        jsdom_requests();
        ok("reports leave no orphaned requests", !jd_requests_waiting() && !jd_requests_under_way());
        oks("ordinary fetch still delivers its promise", page.title >= 0 ? page.arena + page.title : "", "true true false done");
        jsdom_asks_with(0, 0, 0);
        jsdom_fetch_with(0);
        jsdom_at(was);
    }
    oks("the site of an address is its last two names, or three under a country's short one",
        jd_site_part("api.imgur.com"), "imgur.com");
    oks("so a page on news.bbc.co.uk is on bbc.co.uk", jd_site_part("news.bbc.co.uk"), "bbc.co.uk");
    oks("and localhost is its own", jd_site_part("localhost"), "localhost");
    {
        /* A page's <base href> is where its addresses start from: what
           baseURI says, what a link's href gives back and where a module
           inline in the page imports from. PeerTube's scripts sit under
           <base href="/client/en-US/"> and were asked for at the root. */
        static char was_at[sizeof(jd_address)];
        w_copy(was_at, (int)sizeof(was_at), jd_address, (int)sizeof(was_at));
        jsdom_at("https://site.test/");
        jsdom_fetch_with(fake_modules);
        oks("a page's base is where its addresses start from: baseURI, a link and an import",
            titled("<head><base href=\"/sub/\"></head><body><a id=a href=\"x.html\">x</a>"
                   "<script type=module>import v from './based.js';"
                   " document.title = [document.baseURI, document.getElementById('a').href, v,"
                   " location.href].join(' ');</script></body>"),
            "https://site.test/sub/ https://site.test/sub/x.html based https://site.test/");
        jsdom_fetch_with(0);
        jsdom_at(was_at);
    }
    {
        /* crypto.subtle on a page that came encrypted: digest against FIPS
           180's answers (worked out again with Python's hashlib), at the
           lengths where the padding takes another block, and the rest
           refused by name; on a page that did not, no subtle at all. */
        static char was_c[sizeof(jd_address)];
        w_copy(was_c, (int)sizeof(was_c), jd_address, (int)sizeof(was_c));
        jsdom_at("https://site.test/");
        oks("a cached response is reusable with independent headers and Vary checks",
            titled("<script>var q=new Request('/asset?a=1',{headers:{Accept:'one'}}), c, log=[];"
                   "var r=new Response('abc',{headers:{Vary:'Accept','X-Key':'original'}});"
                   "caches.open('a').then(function(cache){c=cache;return c.put(q,r)})"
                   ".then(function(){r.headers.set('X-Key','changed');log.push(r.bodyUsed);"
                   "try{r.clone()}catch(e){log.push(e.name)}return caches.match(q)})"
                   ".then(function(m){log.push(m.headers.get('X-Key'));m.headers.delete('X-Key');return m.text()})"
                   ".then(function(t){log.push(t);return Promise.all([c.match('/asset?a=1'),"
                   " c.match('/asset?b=2',{ignoreVary:true,ignoreSearch:true}),c.keys()])})"
                   ".then(function(a){log.push(!a[0],a[1].headers.get('X-Key'),a[2].length);return c.delete(q)})"
                   ".then(function(ok){log.push(ok);return caches.delete('a')})"
                   ".then(function(ok){log.push(ok);document.title=log.join(' ')})"
                   ".catch(function(e){document.title='cache error '+e});</script>"),
            "true TypeError original abc true original 1 true true");
        oks("partial and uncacheable responses are refused without changing the cache",
            titled("<script>var c;caches.open('b').then(function(x){c=x;return c.put('/p',new Response('p',{status:206}))})"
                   ".catch(function(e){document.title=e.name;return c.put('/p',new Response('x',{headers:{Vary:'*'}}))})"
                   ".catch(function(e){document.title+=' '+e.name;return c.matchAll()})"
                   ".then(function(a){document.title+=' '+a.length});</script>"), "TypeError TypeError 0");
        oks("the page cache is discarded on navigation",
            titled("<script>caches.keys().then(function(a){document.title='keys '+a.length})</script>"), "keys 0");
        oks("crypto.subtle digests as FIPS 180 has it, and refuses what it does not do by name",
            titled("<script>var hex = function (b) { return Array.from(new Uint8Array(b)).map(function (x) {"
                   " return (x < 16 ? '0' : '') + x.toString(16); }).join(''); };"
                   "var e = new TextEncoder(), a = function (n) { return e.encode('a'.repeat(n)); };"
                   "Promise.all([crypto.subtle.digest('SHA-1', e.encode('abc')), crypto.subtle.digest('SHA-256', e.encode('abc')),"
                   " crypto.subtle.digest({ name: 'SHA-384' }, e.encode('abc')), crypto.subtle.digest('SHA-512', e.encode('abc').buffer),"
                   " crypto.subtle.digest('SHA-256', a(55)), crypto.subtle.digest('SHA-256', a(56)),"
                   " crypto.subtle.digest('SHA-512', a(111)), crypto.subtle.digest('SHA-512', new DataView(a(112).buffer))])"
                   ".then(function (r) { var out = r.map(function (b) { return hex(b).length / 2 + ':' + hex(b).slice(0, 16); });"
                   " return crypto.subtle.digest('MD5', e.encode('x')).catch(function (x) { out.push(x.name); }).then(function () {"
                   " return crypto.subtle.importKey('raw', e.encode('k'), 'AES-GCM', false, ['encrypt']).catch(function (x) { out.push(x.name); });"
                   " }).then(function () { document.title = out.join(' '); }); });</script>"),
            "20:a9993e364706816a 32:ba7816bf8f01cfea 48:cb00753f45a35e8b 64:ddaf35a193617aba"
            " 32:9f4390f8d30c2dd9 32:b35439a4ac6f0948 64:fa9121c7b32b9e01 64:c01d080efd492776"
            " NotSupportedError NotSupportedError");
        jsdom_at("http://site.test/");
        oks("a non-secure page has no CacheStorage",
            titled("<script>document.title=typeof caches</script>"), "undefined");
        oks("and a page that did not come encrypted has no crypto.subtle",
            titled("<script>document.title = typeof crypto.subtle + ' ' + typeof crypto.getRandomValues;</script>"),
            "undefined function");
        jsdom_at(was_c);
    }
    oks("document.write while the page is read puts its markup after the script",
        titled("<body><div id=d><script>document.write('<b id=w>written</b>');</script><i>after</i></div>"
               "<script>var d = document.getElementById('d');"
               "document.title = d.children[1].id + ' ' + d.lastChild.textContent;</script></body>"),
        "w after");
    oks("consecutive document.write and writeln calls keep their order before later markup",
        titled("<body><div id=d><script>"
               "document.write('<b>A</b><b>B</b>'); document.write('');"
               "document.writeln('<b>C</b>'); document.write('<b>D</b>');"
               "</script><b>E</b></div><script>"
               "var d=document.getElementById('d'), s='';"
               "for(var i=1;i<d.children.length;i++) s+=d.children[i].textContent;"
               "document.title=s;</script></body>"),
        "ABCDE");
    oks("a nested script has its own document.write position at the end of its parent",
        titled("<body><div id=n></div><div id=d><script>"
               "document.write('<i>A</i>'); var nested=document.createElement('script');"
               "nested.text=\"document.write('<b>B</b>');document.write('<b>C</b>');\";"
               "document.getElementById('n').appendChild(nested); document.write('<i>D</i>');"
               "</script><i>E</i></div><script>"
               "var d=document.getElementById('d'), n=document.getElementById('n');"
               "document.title=d.children[1].textContent+n.children[1].textContent+n.children[2].textContent"
               "+d.children[2].textContent+d.children[3].textContent;</script></body>"),
        "ABCDE");
    {
        /* The order a browser runs a page's scripts in: those the parser
           stops for as it meets them, while the document is loading; then,
           the document read and interactive, the deferred files and the
           modules in the order written; then the async ones. A deferred
           script's document.write is dropped, as in a browser. NHS's
           deferred main.js ran before the inline script below it that sets
           window.NHSUK_SETTINGS. */
        jsdom_fetch_with(fake_script);
        oks("scripts run in a browser's order: the parser's, then the deferred files and modules, then the async ones",
            titled("<head><script src=\"d.js#window.o = (window.o || '') + 'd' + document.readyState[0];\" defer></script>"
                   "<script src=\"a.js#window.o = (window.o || '') + 'a';\" async></script>"
                   "<script type=module>window.o = (window.o || '') + 'm';</script>"
                   "<script>window.o = (window.o || '') + '1' + document.readyState[0];</script>"
                   "<script defer>window.o = (window.o || '') + '2';</script></head>"
                   "<body><p id=p>x</p><script src=\"n.js#window.o = (window.o || '') + 'n' + (document.getElementById('p') ? 'P' : '-');\"></script>"
                   "<script src=\"e.js#window.o = (window.o || '') + 'e'; document.write('<i>w</i>');\" defer></script>"
                   "<script>document.addEventListener('DOMContentLoaded', function () {"
                   " document.title = window.o + ' ' + document.getElementsByTagName('i').length; });</script></body>"),
            "1l2nPdimea 0");
        oks("deferred libraries precede dependent setup without reordering independent inline code",
            titled("<script>var log='',suite={};</script>"
                   "<script defer src=\"lib.js#suite.text={add:function(){log+='A'}};window.query=function(){log+='B';return {ready:function(){log+='C'}}}\"></script>"
                   "<script>suite.text.add();</script><script>log+='X';</script>"
                   "<script src=\"app.js#function setup(){}query(document).ready(setup)\"></script>"
                   "<script>query.flag=true;</script><script defer src=\"last.js#document.title=log+query.flag\"></script>"),
            "XABCtrue");
        oks("script dependency probes do not invoke getters, replay code or delay guarded reads",
            titled("<script>var n=0,o={get tool(){n++;return {run:function(){n++}}}};</script>"
                   "<script src=\"later.js#n=n*10;\" defer></script>"
                   "<script>o.tool.run();</script><script>if(typeof unknown==='undefined')n++;</script>"
                   "<script>document.addEventListener('DOMContentLoaded',function(){document.title=String(n)})</script>"),
            "30");
        jsdom_fetch_with(0);
    }

    /* --- custom elements ------------------------------------------------------------ */
    oks("a custom element defined after it is in the page is upgraded and told it is connected",
        titled("<body><my-thing id=t name=a></my-thing><script>var log = [];"
               "class Thing extends HTMLElement {"
               " static get observedAttributes(){ return ['name']; }"
               " constructor(){ super(); log.push('made'); }"
               " connectedCallback(){ log.push('in'); }"
               " attributeChangedCallback(n, o, v){ log.push(n + ':' + o + '>' + v); } }"
               "customElements.define('my-thing', Thing);"
               "var t = document.getElementById('t'); t.setAttribute('name', 'b');"
               "var made = new Thing(); document.body.appendChild(made);"
               "document.title = log.join(' ') + ' ' + (t instanceof Thing) + ' ' + made.tagName"
               " + ' ' + (customElements.get('my-thing') === Thing);</script></body>"),
        "made name:null>a in name:a>b made in true MY-THING true");

    /* --- events ----------------------------------------------------------------------- */
    listener_lifetime(1);
    oks("an event a page makes goes where it is sent, bubbling when it asks to",
        titled("<body><div id=o><p id=i>x</p></div><script>var log = [];"
               "var o = document.getElementById('o'), i = document.getElementById('i');"
               "o.addEventListener('ping', function(e){ log.push('o:' + e.detail + ':' + (e.target === i) + ':' + e.eventPhase); });"
               "document.addEventListener('ping', function(e){ log.push('doc'); });"
               "var ok = i.dispatchEvent(new CustomEvent('ping', { bubbles: true, detail: 5 }));"
               "i.dispatchEvent(new Event('ping'));"
               "document.title = log.join(' ') + ' ' + ok + ' ' + (new Event('x') instanceof Event);</script></body>"),
        "o:5:true:3 doc true true");
    oks("capture listeners run on the way down, before the target's",
        titled("<body><div id=o><p id=i>x</p></div><script>var log = [];"
               "var o = document.getElementById('o'), i = document.getElementById('i');"
               "o.addEventListener('go', function(){ log.push('bubble'); });"
               "o.addEventListener('go', function(){ log.push('capture'); }, true);"
               "i.addEventListener('go', function(){ log.push('target'); });"
               "i.dispatchEvent(new Event('go', { bubbles: true }));"
               "document.title = log.join(' ');</script></body>"),
        "capture target bubble");
    oks("once, stopImmediatePropagation, preventDefault and a listener object",
        titled("<body><p id=i>x</p><script>var n = 0, log = [];"
               "var i = document.getElementById('i');"
               "i.addEventListener('t', function(){ n++; }, { once: true });"
               "i.addEventListener('t', { handleEvent: function(e){ log.push('obj'); e.preventDefault(); } });"
               "i.addEventListener('t', function(e){ e.stopImmediatePropagation(); log.push('stop'); });"
               "i.addEventListener('t', function(){ log.push('never'); });"
               "var r1 = i.dispatchEvent(new Event('t', { cancelable: true }));"
               "i.dispatchEvent(new Event('t'));"
               "document.title = n + ' ' + log.join(' ') + ' ' + r1;</script></body>"),
        "1 obj stop obj stop false");
    oks("a passive listener cannot refuse the default",
        titled("<body><p id=i>x</p><script>var i = document.getElementById('i');"
               "i.addEventListener('t', function(e){ e.preventDefault(); }, { passive: true });"
               "var e = new Event('t', { cancelable: true });"
               "document.title = i.dispatchEvent(e) + ' ' + e.defaultPrevented;</script></body>"),
        "true false");
    oks("click() runs the handlers and, for a box, ticks it",
        titled("<body><input id=c type=checkbox><script>var c = document.getElementById('c'), log = [];"
               "c.addEventListener('click', function(e){ log.push('click:' + e.isTrusted); });"
               "c.addEventListener('change', function(){ log.push('change'); });"
               "c.click();"
               "document.title = log.join(' ') + ' ' + c.checked;</script></body>"),
        "click:false change true");
    oks("a canceled checkbox click exposes temporary state and restores the original default",
        titled("<body><input id=c type=checkbox checked=0><script>var c=document.getElementById('c'),seen=[];"
               "c.onclick=function(e){seen.push(c.checked,c.matches(':checked'));e.preventDefault()};"
               "c.onchange=function(){seen.push('changed')};c.click();seen.push(c.checked,c.defaultChecked);"
               "c.removeAttribute('checked');seen.push(c.checked);c.checked=true;c.defaultChecked=false;"
               "seen.push(c.checked,c.cloneNode().checked,c.hasAttribute('checked'));document.title=seen.join()</script>"),
        "false,false,true,true,false,true,true,false");
    oks("canceling a radio click restores its group without firing change or touching other forms",
        titled("<body><form><input type=radio id=a name=x checked><input type=radio id=b name=x></form>"
               "<input type=radio id=c name=x checked><script>var find=id=>document.getElementById(id),"
               "a=find('a'),b=find('b'),c=find('c'),r=[];b.onclick=e=>{r.push(a.checked,b.checked,c.checked);e.preventDefault()};"
               "b.oninput=()=>r.push('input');b.click();document.title=r.concat([a.checked,b.checked,c.checked]).join()</script>"),
        "false,true,true,true,false,true");
    oks("radio checked assignments respect the form owner and leave checkboxes alone",
        titled("<body><form id=f><input type=radio name=r id=a checked>"
               "<input type=checkbox name=r id=c checked></form>"
               "<input type=radio name=r id=b form=f>"
               "<form><input type=radio name=r id=d checked></form><script>"
               "function by(id){return document.getElementById(id)}"
               "var b=by('b'), changes=0; b.onchange=function(){changes++};"
               "b.checked=true; var first=[by('a').checked,b.checked,by('c').checked,by('d').checked];"
               "b.checked=false; document.title=first.concat([b.checked,changes]).join(' ');</script></body>"),
        "false true true true false 0");
    oks("radio clicks notify only on a change and keep the group exclusive",
        titled("<body><input type=radio name=r id=a checked><input type=radio name=r id=b>"
               "<script>var a=document.getElementById('a'), b=document.getElementById('b'), log=[];"
               "b.onclick=function(){log.push('click')};"
               "b.oninput=function(){log.push('input')};"
               "b.onchange=function(){log.push('change')};"
               "b.click(); b.click(); document.title=log.join(' ')+' '+a.checked+' '+b.checked;</script></body>"),
        "click input change click false true");
    oks("radio selections stay within their tree and unnamed radios are independent",
        titled("<body><input type=radio id=a name=r checked><input type=radio id=b checked>"
               "<input type=radio id=c><script>var d=document.createElement('div');"
               "d.innerHTML='<input type=radio name=r checked><input type=radio name=r>';"
               "d.lastChild.checked=true; document.getElementById('c').click();"
               "document.title=[d.firstChild.checked,d.lastChild.checked,document.getElementById('a').checked,"
               "document.getElementById('b').checked,document.getElementById('c').checked].join(' ');</script></body>"),
        "false true true true true");
    oks("the old way of making an event still works",
        titled("<body><p id=i>x</p><script>var i = document.getElementById('i'), got = '';"
               "i.addEventListener('old', function(e){ got = e.type + ' ' + e.bubbles; });"
               "var e = document.createEvent('Event'); e.initEvent('old', true, true); i.dispatchEvent(e);"
               "document.title = got;</script></body>"),
        "old true");
    {
        load("<body><form id=f action=/next><input id=q name=q></form><p id=out>no</p>"
             "<script>document.getElementById('f').addEventListener('submit', function(e){"
             " e.preventDefault(); document.getElementById('out').textContent = 'mine'; });</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        ok("a form the reader sends is the page's to cancel", jsdom_submitting(dom_by_id(&page, "f")) == 1);
        oks("and its handler ran", content_of(dom_by_id(&page, "out")), "mine");
    }

    /* --- what the browser says it is ------------------------------------------------
     *
     * Exactly what it sends, and true of this browser: the BBC, Apple and
     * Google stopped at navigator. */
    {
        load("<script>var order=[];"
             "var gone=requestIdleCallback(function(){order.push('wrong')});cancelIdleCallback(gone);"
             "requestIdleCallback(function(d){var left=d.timeRemaining();"
             "order.push(d instanceof IdleDeadline, d.didTimeout,left>=0 && left<=50);"
             "document.title=order.join(' ')});"
             "setTimeout(function(){order.push('timer')},0);</script>");
        char err[128];
        run_scripts(&page, err, sizeof(err), 0);
        /* Both are ready on this pass, independently of host speed. */
        for (int i=0; i<jd_ntimer; i++) if (jd_timer[i].used) jd_timer[i].due=ticks()-1;
        jsdom_timers();
        oks("idle callbacks follow ordinary timers, can be cancelled and have a bounded deadline",
            page.title >= 0 ? page.arena + page.title : "", "timer true false true");
        load("<script>requestIdleCallback(function(d){document.title=d.didTimeout+' '+d.timeRemaining()},"
             "{timeout:10})</script>");
        run_scripts(&page, err, sizeof(err), 0);
        for (int i=0; i<jd_ntimer; i++) if (jd_timer[i].idle) jd_timer[i].due=ticks()-10;
        jsdom_timers();
        oks("an expired idle callback has no time remaining",
            page.title >= 0 ? page.arena + page.title : "", "true 0");
    }
    oks("media capabilities check the codec, size, channels and the selected transport",
        titled("<script>var m=navigator.mediaCapabilities;"
               "function v(width,codec){return m.decodingInfo({type:'media-source',video:{"
               "contentType:'video/mp4; codecs='+codec, width:width,height:720,bitrate:3200000,framerate:30}})}"
               "function a(type,mime,c){return m.decodingInfo({type:type,audio:{contentType:mime,channels:c,samplerate:48000}})}"
               "var aac='audio/mp4; codecs=mp4a.40.2';"
               "Promise.all([v(1280,'avc1.4d401f'),v(4096,'avc1.4d401f'),v(640,'av01.0.04M.08'),"
               "a('file',aac,2),a('file',aac,6),a('media-source','audio/wav',2),a('file','audio/wav',1)])"
               ".then(function(all){document.title=all.map(function(r){return +r.supported}).join('')+' '+"
               "all[0].powerEfficient+' '+(all[0].keySystemAccess===null)});</script>"),
        "1001001 false true");
    oks("malformed media configurations reject their promise",
        titled("<script>navigator.mediaCapabilities.decodingInfo({type:'file',video:{contentType:'video/mp4'}})"
               ".catch(function(e){document.title=e.name});</script>"), "TypeError");
    oks("navigator.userAgent is what every request says (web.h, WEB_USER_AGENT)",
        titled("<script>document.title = navigator.userAgent;</script>"), WEB_USER_AGENT);
    oks("and the rest of navigator is this browser's own",
        titled("<script>var n = navigator;"
               "document.title = [n.platform, n.language, n.languages.length, n.cookieEnabled, n.onLine,"
               " n.webdriver, n.plugins.length, n.mimeTypes.length, n.maxTouchPoints, n.pdfViewerEnabled,"
               " n.javaEnabled(), 'userAgentData' in n, 'serviceWorker' in n, 'geolocation' in n,"
               " n instanceof Navigator, Object.getOwnPropertyNames(n).length,"
               " typeof n.hardwareConcurrency == 'undefined' || n.hardwareConcurrency > 0].join(' ');</script>"),
        "zelr en-GB 1 true true false 0 0 0 false false false true false true 0 true");
    {
        /* A service worker container with nothing in it (jsprelude.h), as a
           browser with them turned off has: no controller, and register()
           refused. Bing read navigator.serviceWorker.controller and stopped
           where there was none. */
        load("<body><script>var sw = navigator.serviceWorker;"
             "sw.register('/sw.js').then(function () { document.title = 'registered'; },"
             " function (e) { document.title = [String(sw.controller), e.name, sw instanceof ServiceWorkerContainer].join(' '); });"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 100);
        oks("navigator.serviceWorker has no controller, and registering one is refused",
            err[0] ? err : page.title >= 0 ? page.arena + page.title : "", "null NotSupportedError true");
    }
    {
        jsdom_request_with(fake_request);
        asked[0] = 0;
        load("<script>document.title = navigator.sendBeacon('https://site.test/log', 'left at 3');</script>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("sendBeacon takes the request", page.title >= 0 ? page.arena + page.title : "", "true");
        jsdom_requests();
        oks("and makes it on the next pass, as a POST of plain text",
            asked, "POST https://site.test/log left at 3 text/plain;charset=UTF-8");
        jsdom_request_with(0);
    }
    {
        url_t session, target;
        url_parse("https://session.example/start", &session);
        ck_forget_all();
        w_copy(ck_top, URL_HOST, session.host, URL_HOST);
        static response_t answer;
        static web_shape sh = {.hlen=-1,.want=0};
        char head[] = "HTTP/1.1 302 Found\r\nLocation: /start\r\nSet-Cookie: sid=one; Secure; HttpOnly; Path=/\r\n\r\n";
        web_read_answer(&session, head, sizeof(head), sizeof(head)-1, &sh, &answer);
        ok("a same-address redirect can establish a secure session",
           web_follow(&session, &answer, 0, 0, &target));
        answer.status = 307;
        ok("a session redirect cannot replay a form to itself",
           !web_follow(&session, &answer, "POST", "form", &target));
        web_read_answer(&session, head, sizeof(head), sizeof(head)-1, &sh, &answer);
        ok("the same cookie twice stops a redirect loop",
           !web_follow(&session, &answer, "GET", 0, &target));
        ok("a POST can redirect to a GET on the same page",
           web_follow(&session, &answer, "POST", "form", &target));
        url_t embedded;
        char isolated[128];
        url_parse("https://media.example.org/video", &embedded);
        ck_forget_all();
        w_copy(ck_top, URL_HOST, "first.example", URL_HOST);
        ck_take_one(&embedded, "player=one; Path=/");
        ck_header(&embedded, isolated, sizeof(isolated));
        oks("embedded player retains cookies on its original host", isolated, "player=one");
        w_copy(ck_top, URL_HOST, "second.example", URL_HOST);
        ck_header(&embedded, isolated, sizeof(isolated));
        oks("embedded cookies do not cross top-level hosts", isolated, "");
        ck_take_one(&embedded, "player=two; Path=/");
        w_copy(ck_top, URL_HOST, "first.example", URL_HOST);
        ck_header(&embedded, isolated, sizeof(isolated));
        oks("another host cannot overwrite the original partition", isolated, "player=one");
        ck_top[0] = 0;
        ck_forget_all();
        url_t sub;
        url_parse("https://shop.example.org/cart/add?return=/account/details", &jar_at);
        url_parse("https://cdn.shop.example.org/cart", &sub);
        ck_take_one(&jar_at, "pref=root; Path=/");
        ck_take_one(&jar_at, "pref=cart");
        ck_take_one(&jar_at, "shared=yes; Domain=.SHOP.example.org; Path=/");
        ck_take_one(&jar_at, "other=no; Domain=elsewhere.org");
        ck_take_one(&jar_at, "top=no; Domain=org");
        ck_header(&sub, isolated, sizeof(isolated));
        oks("subdomains see explicit domain cookies only", isolated, "shared=yes");
        url_parse("https://shop.example.org/cart?q=1", &jar_at);
        ck_header(&jar_at, isolated, sizeof(isolated));
        oks("directory defaults ignore query slashes, specific paths first", isolated,
            "pref=cart; pref=root; shared=yes");
        url_parse("https://shop.example.org/cartoon", &jar_at);
        ck_header(&jar_at, isolated, sizeof(isolated));
        oks("a longer directory name is a distinct path", isolated, "pref=root; shared=yes");
        ck_take_one(&jar_at, "shared=host; Path=/");
        ck_header(&sub, isolated, sizeof(isolated));
        oks("replacing a domain cookie can narrow it to the host", isolated, "");
        ck_forget_all();
        ck_take_one(&jar_at, "__Host-auth=one; Secure; Path=/");
        ck_take_one(&jar_at, "__Host-auth=two; Secure; Domain=shop.example.org; Path=/");
        ck_take_one(&jar_at, "__Host-auth=three; Secure");
        ck_take_one(&jar_at, "__Secure-token=plain");
        ck_take_line(&jar_at, "  __Host-auth=plain; Path=/", 1);
        ck_take_one(&jar_at, "bad name=invalid");
        ck_take_one(&jar_at, "bad=line\r\nbreak");
        url_parse("http://shop.example.org/", &sub);
        ck_take_one(&sub, "plain=bad; Secure");
        ck_header(&sub, isolated, sizeof(isolated));
        oks("secure cookies stay off plain HTTP", isolated, "");
        ck_header(&jar_at, isolated, sizeof(isolated));
        oks("protected prefixes require their scope and secure transport", isolated, "__Host-auth=one");
        ck_forget_all();
        ck_take_one(&jar_at, "id=secure; Secure");
        ck_take_one(&sub, "id=gone; Max-Age=0");
        ck_header(&jar_at, isolated, sizeof(isolated));
        oks("an insecure response cannot delete a secure cookie", isolated, "id=secure");
        ck_forget_all();
        ck_header(&jar_at, isolated, sizeof(isolated));
        oks("forgetting site data empties the cookie jar", isolated, "");
        /* The server's cookies, one of them HttpOnly, then the page's go at
           them. */
        ck_forget_all();
        url_parse("https://shop.example/basket", &jar_at);
        ck_take_one(&jar_at, "sid=s3cret; Path=/; HttpOnly");
        ck_take_one(&jar_at, "theme=dark; Path=/");
        jsdom_cookies_with(jar_get, jar_set);
        oks("document.cookie shows the jar's cookies but not an HttpOnly one",
            titled("<script>var before = document.cookie;"
                   "document.cookie = 'seen=1; path=/';"
                   "document.cookie = 'sid=stolen';"
                   "document.cookie = 'fake=1; HttpOnly';"
                   "document.cookie = 'theme=; expires=Thu, 01 Jan 1970 00:00:00 GMT';"
                   "document.title = before + ' | ' + document.cookie;</script>"),
            "theme=dark | seen=1");
        char sent[512];
        ck_header(&jar_at, sent, (int)sizeof(sent));
        oks("and a script can neither change an HttpOnly cookie nor make one",
            sent, "sid=s3cret; seen=1");
        jsdom_cookies_with(0, 0);
        ck_forget_all();
    }

    /* --- addresses ----------------------------------------------------------------------
     *
     * URL and URLSearchParams as the URL standard reads them: X, python.org
     * and LinkedIn stopped on URL, Reddit and Ars Technica on
     * URLSearchParams. */
    oks("a URL is read into its parts, with the host in lower case and the dots gone",
        titled("<script>var u = new URL('HTTPS://User:Pw@Example.COM:443/a/./b/../c?x=1#f');"
               "document.title = [u.href, u.protocol, u.username, u.host, u.port, u.pathname, u.search,"
               " u.hash, u.origin].join(' ');</script>"),
        "https://User:Pw@example.com/a/c?x=1#f https: User example.com  /a/c ?x=1 #f https://example.com");
    oks("and one written against a base keeps as much of the base as it says",
        titled("<script>var b = 'https://h.test/a/b/c?x#f';"
               "document.title = [new URL('../d?q', b), new URL('//o.test/x', 'http://h.test/'),"
               " new URL('?y', b), new URL('#g', b), new URL('/r', b), new URL('e', b),"
               " new URL('http://h.test:8080/p').host, new URL('mailto:a@b.c').pathname,"
               " new URL('mailto:a@b.c').origin].join(' ');</script>"),
        "https://h.test/a/d?q http://o.test/x https://h.test/a/b/c?y https://h.test/a/b/c?x#g"
        " https://h.test/r https://h.test/a/b/e h.test:8080 a@b.c null");
    oks("an address that is not one is refused, as the standard refuses it",
        titled("<script>var r = 'no';"
               "try { new URL('not an address'); } catch (e) { r = e instanceof TypeError; }"
               "document.title = r + ' ' + URL.canParse('x') + ' ' + URL.canParse('x', 'https://h/');</script>"),
        "true false true");
    oks("a part set writes the whole address, escaped as that part is",
        titled("<script>var u = new URL('https://h.test/p');"
               "u.pathname = 'a b'; u.search = 'q=1 2'; u.hash = 'top'; u.port = '8080';"
               "var one = u.href; u.port = '443'; u.protocol = 'http';"
               "document.title = one + ' ' + u.href;</script>"),
        "https://h.test:8080/a%20b?q=1%202#top http://h.test/a%20b?q=1%202#top");
    oks("searchParams is the URL's query, and writing one writes the other",
        titled("<script>var u = new URL('https://h/?a=1&b=2&a=3');"
               "var p = u.searchParams, all = p.getAll('a').join(',');"
               "p.append('c', 'x y'); var s1 = u.search; p.delete('a');"
               "u.search = '?z=9'; document.title = [all, s1, p.get('z'), p.has('b'), u.searchParams === p].join(' ');"
               "</script>"),
        "1,3 ?a=1&b=2&a=3&c=x+y 9 false true");
    oks("URLSearchParams from a record, pairs and text, sorted and walked",
        titled("<script>var r = [];"
               "r.push(new URLSearchParams({ x: '1', y: 'two words' }).toString());"
               "r.push(new URLSearchParams([['a', 'b']]).get('a'));"
               "var q = new URLSearchParams('?q=%20a+b&k=&z=1&b=2'); r.push('[' + q.get('q') + ']' + q.get('k') + q.size);"
               "q.sort(); r.push([...q.keys()].join(''));"
               "var seen = ''; q.forEach(function(v, k){ seen += k + v; }); r.push(seen);"
               "document.title = r.join(' | ');</script>"),
        "x=1&y=two+words | b | [ a b]4 | bkqz | b2kq a bz1");
    {
        jsdom_at("https://site.test/dir/page?here=1");
        oks("a link's parts are its address made whole against the page's, and setting one writes href",
            titled("<body><a id=a href='/p?x=1#h'>a</a><img id=i src='pic.png'><script>"
                   "var a = document.getElementById('a');"
                   "var r = [a.href, a.pathname, a.search, a.hash, a.host, a.origin, document.getElementById('i').src];"
                   "a.search = '?y=2'; r.push(a.getAttribute('href')); r.push(document.URL);"
                   "document.title = r.join(' ');</script></body>"),
            "https://site.test/p?x=1#h /p ?x=1 #h site.test https://site.test https://site.test/dir/pic.png"
            " https://site.test/p?y=2#h https://site.test/dir/page?here=1");
        jsdom_at("");
    }

    /* --- where the page is, and going somewhere ------------------------------------
     *
     * location and history: python.org, Stack Overflow, CSS-Tricks and The
     * Verge stopped on location. */
    {
        jsdom_at("https://site.test/dir/page?x=1#top");
        jsdom_navigate_with(fake_navigate);
        jsdom_address_with(fake_address);
        jsdom_history_with(fake_history_go, fake_history_length);
        oks("location is the page's address in parts, the one object on window and document",
            titled("<script>var l = location;"
                   "document.title = [l.href, l.protocol, l.host, l.pathname, l.search, l.hash, l.origin,"
                   " String(l), document.location === l, window.location === l, l instanceof Location,"
                   " history.length, history.state].join(' ');</script>"),
            "https://site.test/dir/page?x=1#top https: site.test /dir/page ?x=1 #top https://site.test"
            " https://site.test/dir/page?x=1#top true true true 4 ");
        went[0] = 0;
        titled("<script>location.href = 'next?y=2';</script>");
        oks("setting href sends the browser there, made whole", went, "go https://site.test/dir/next?y=2");
        went[0] = 0;
        titled("<script>location.replace('/other');</script>");
        oks("replace sends it there in the page's place", went, "replace https://site.test/other");
        went[0] = 0;
        titled("<script>location = '/bare';</script>");
        oks("and so does assigning location itself", went, "go https://site.test/bare");
        went[0] = 0;
        titled("<script>location.search = 'q=zelr';</script>");
        oks("a part set goes to the address with that part changed", went, "go https://site.test/dir/page?q=zelr#top");

        went[0] = moved[0] = 0;
        load("<body><p id=out>no</p><script>"
             "window.addEventListener('hashchange', function(e){"
             " document.getElementById('out').textContent = e.oldURL.split('#')[1] + '>' + e.newURL.split('#')[1]; });"
             "location.hash = 'sec'; document.title = location.hash;</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("a new fragment is the same page: nothing is fetched", went, "");
        oks("the address shown is the new one, kept in the history", moved,
            "push https://site.test/dir/page?x=1#sec");
        pump_until(1, 2000);
        oks("and hashchange is sent afterwards", content_of(dom_by_id(&page, "out")), "top>sec");

        moved[0] = went[0] = 0;
        oks("pushState changes the address and the state without loading anything",
            titled("<script>history.pushState({ n: 1 }, '', '/pushed?y');"
                   "var a = location.pathname + location.search + ' ' + history.state.n;"
                   "history.replaceState({ n: 2 }, '');"
                   "var e = 'none'; try { history.pushState(null, '', 'https://elsewhere.test/'); }"
                   " catch (x) { e = x.name; }"
                   "document.title = a + ' ' + history.state.n + ' ' + e;</script>"),
            "/pushed?y 1 2 SecurityError");
        oks("and tells the browser the address to show", moved, "replace https://site.test/pushed?y");
        oks("with nothing fetched", went, "");
        history_moved = 0;
        titled("<script>history.back();</script>");
        ok("history.back is the browser's back button", history_moved == -1);
        jsdom_navigate_with(0);
        jsdom_address_with(0);
        jsdom_history_with(0, 0);
        jsdom_at("");
    }

    /* --- the window ----------------------------------------------------------------------
     *
     * Its clock, frames, size, media queries, screen and messages: Apple
     * stopped on matchMedia. */
    oks("performance counts from the page's start by the machine's clock, and keeps marks",
        titled("<script>var t = performance.now(); performance.mark('a');"
               "performance.measure('m', 'a');"
               "document.title = [typeof t, t >= 0, performance.timeOrigin > 1.7e12,"
               " performance.getEntriesByName('a').length, performance.getEntriesByType('measure')[0].name,"
               " performance.getEntries().length].join(' ');</script>"),
        "number true true 1 m 3");
    oks("a measure with the same name cannot shadow a mark or replace a cleared mark",
        titled("<script>performance.mark('a',{startTime:3}); performance.measure('a',{start:9,end:10});"
               "var m = performance.measure('span','a'), r = 'none'; performance.clearMarks();"
               "try { performance.measure('again','a'); } catch(e) { r=e.name; }"
               "document.title=[m.startTime, r, performance.getEntriesByName('a').length].join(' ')</script>"),
        "3 SyntaxError 1");
    /* The handler properties (jsprelude.h) are there before a page sets one;
       an element's comes from its attribute; one set still fires. React asks
       'oninput' in document, and without it fell back on attachEvent, which
       stopped DuckDuckGo's home page. No touch handlers on a desktop. */
    oks("handler properties are there before a page sets one, and an element's comes from its attribute",
        titled("<body><div id=d oninput='return 1;'></div><script>var d = document.getElementById('d'),"
               " e = document.createElement('div'); e.setAttribute('onclick', 'return;');"
               " var n = 0, p = document.createElement('p'); p.onclick = function () { n++; }; p.click();"
               "document.title = ['oninput' in document, 'onclick' in window, 'ontouchstart' in window,"
               " typeof d.oninput, typeof e.onclick, String(document.body.onkeydown), n].join(' ');</script></body>"),
        "true true false function function null 1");
    /* A measure from one of performance.timing's fields by its name, as the
       standard takes it, and a name that is neither still refused: BBC
       measured from navigationStart and stopped when told no such mark. */
    oks("performance.measure takes a timing field's name, and refuses a name that is neither",
        titled("<script>var m = performance.measure('since', 'navigationStart'), r = 'none';"
               "try { performance.measure('x', 'no-such-mark'); } catch (e) { r = e.name; }"
               "document.title = [m.startTime, m.duration >= 0, r].join(' ');</script>"),
        "0 true SyntaxError");
    /* What the standard keeps as getters on the prototypes is there, and a
       getter taken off reads the object it is called on: Transcend's consent
       manager takes dozens of them before anything else and stopped Vimeo's
       page on Response.prototype's url. A response has no facts of its own. */
    oks("the facts the standard keeps on prototypes are getters there, read from the object they are called on",
        titled("<body><div id=d title=t></div><script>"
               "var miss = [['RegExp', 'source flags'], ['Map', 'size'],"
               " ['Node', 'nodeType childNodes parentNode ownerDocument isConnected'],"
               " ['Document', 'cookie readyState documentElement body head'], ['Element', 'tagName namespaceURI innerHTML'],"
               " ['Response', 'status ok statusText headers url redirected type bodyUsed'],"
               " ['XMLHttpRequest', 'readyState response responseText withCredentials timeout'],"
               " ['Attr', 'name localName namespaceURI ownerElement value'],"
               " ['Event', 'type target currentTarget eventPhase bubbles cancelable defaultPrevented timeStamp'],"
               " ['MouseEvent', 'clientX button ctrlKey'], ['KeyboardEvent', 'key code']].map(function (p) {"
               " return p[1].split(' ').filter(function (n) { var x = Object.getOwnPropertyDescriptor(self[p[0]].prototype, n);"
               " return !x || typeof x.get !== 'function'; }).map(function (n) { return p[0] + '.' + n; }).join(); }).filter(String);"
               "var r = new Response('x', { status: 201 }), x = new XMLHttpRequest(),"
               " at = document.getElementById('d').getAttributeNode('title');"
               "x.withCredentials = true;"
               "var g = function (C, n, o) { return Object.getOwnPropertyDescriptor(C.prototype, n).get.call(o); };"
               "document.title = [miss.length ? miss.join(' ') : 'all', Object.keys(r).length, g(Response, 'status', r),"
               " g(Response, 'ok', r), x.withCredentials, g(Attr, 'name', at), g(Attr, 'ownerElement', at).id,"
               " at.nodeName, g(Event, 'type', new Event('go')), g(MouseEvent, 'clientX', new MouseEvent('click', { clientX: 5 })),"
               " Object.getOwnPropertyDescriptor(window, 'closed').get.call(window),"
               " Object.getOwnPropertyDescriptor(window, 'document').get.call(window) === document].join(' ');</script></body>"),
        "all 0 201 true true title d title go 5 false true");

    {
        /* A script's selector is parsed into the page's sheet, and GitHub's
           sheets fill its tables: every selector but a bare tag name found
           nothing. Here the sheet is filled past its last selector first. */
        int n = CSS_SELS + 8000, cap = n * 10 + 32;
        char *big = (char *)malloc((u64)cap);
        int w = 0;
        for (int i = 0; i < n && w < cap - 32; i++) {
            int v = i;
            big[w++] = '.'; big[w++] = 'k';
            char rev[8]; int r = 0;
            if (!v) rev[r++] = '0';
            while (v) { rev[r++] = (char)('0' + v % 10); v /= 10; }
            while (r) big[w++] = rev[--r];
            big[w++] = (i % 100 == 99) ? '{' : ',';
            if (i % 100 == 99) { big[w++] = 'c'; big[w++] = ':'; big[w++] = '0'; big[w++] = '}'; }
        }
        css_init(&qsheet);
        css_parse(&qsheet, big, w);
        free(big);
        int full = qsheet.overflowed;
        const char *got = titled("<body><b data-t=1 class=x></b><i x-y=2></i><script>"
                                 "document.title = [document.querySelectorAll('[data-t]').length,"
                                 " document.querySelectorAll('i[x-y], b.x').length,"
                                 " document.querySelector('body > b[data-t=1]') ? 'yes' : 'no'].join(' ');</script></body>");
        char keep[64];
        int k = 0;
        for (; got[k] && k < 63; k++) keep[k] = got[k];
        keep[k] = 0;
        css_init(&qsheet);
        oks("a script's selector still finds its elements when the page's sheets have filled the tables",
            full ? keep : "the sheet did not fill", "1 2 yes");
    }
    /* A pseudo-element: getComputedStyle with one, and a selector naming one,
       which finds nothing (it is no element) and is not refused. Netflix
       reads a breakpoint from content and stopped on undefined. */
    oks("content is normal for an element and none for a pseudo-element with no box, and a selector for one finds nothing",
        titled("<body><p id=p>x</p><script>var p = document.getElementById('p');"
               "document.title = [getComputedStyle(p).content, getComputedStyle(p, '::before').content,"
               " getComputedStyle(p, ':after').getPropertyValue('content'), String(document.querySelector('p::before')),"
               " document.querySelectorAll('p::after, #p').length].join(' ');</script></body>"),
        "normal none none null 1");
    /* A frame of the page's own answers with every interface the page has:
       Osano takes HTMLScriptElement, Storage and the rest from one it makes. A
       style in a shadow tree in the page has its sheet: Media Chrome reads it. */
    oks("a frame's window has the page's interfaces, and a style in a shadow tree has its sheet",
        titled("<body><div id=h></div><script>var f = document.createElement('iframe'); document.body.appendChild(f);"
               "var w = f.contentWindow, r = document.getElementById('h').attachShadow({ mode: 'open' });"
               "r.innerHTML = '<style>p { color: red }</style><p>x</p>'; var st = r.querySelector('style');"
               "document.title = [typeof w.HTMLScriptElement, w.Storage === Storage, w.Navigator === Navigator,"
               " w.HTMLIFrameElement === HTMLIFrameElement, !!st.sheet, st.sheet && st.sheet.cssRules.length].join(' ');"
               "</script></body>"),
        "function true true true true 1");
    /* --- a canvas's 2d context (jscanvas.h) -----------------------------------------------
     *
     * getContext('2d') gave null, and Lottie, which makes a canvas and paints
     * on it as its module loads, stopped every page carrying it (Vimeo's).
     * Each check draws and reads the pixels back. */
    oks("a canvas has a 2d context, the same each time, and Lottie's first use of it works",
        titled("<script>var c = document.createElement('canvas'); c.width = 1; c.height = 1;"
               "var x = c.getContext('2d'); x.fillStyle = 'rgba(0,0,0,0)'; x.fillRect(0, 0, 1, 1);"
               "document.title = [x === c.getContext('2d'), x.canvas === c, String(c.getContext('webgl')),"
               " x instanceof CanvasRenderingContext2D, x.fillStyle, c.width, document.createElement('canvas').height].join(' ');"
               "</script>"),
        "true true null true rgba(0, 0, 0, 0) 1 150");
    oks("rectangles are filled in their colours, and a colour is given back as the standard writes it",
        titled("<script>var c = document.createElement('canvas'); c.width = 20; c.height = 10;"
               "var x = c.getContext('2d'); x.fillStyle = '#f00'; x.fillRect(0, 0, 10, 10);"
               "x.fillStyle = 'rgb(0, 0, 255)'; x.fillRect(10, 0, 10, 10);"
               "var d = x.getImageData(0, 0, 20, 10).data, p = (5 * 20 + 15) * 4;"
               "document.title = [d[0], d[1], d[2], d[3], d[p], d[p + 2], d[p + 3], x.fillStyle, d.length,"
               " d instanceof Uint8ClampedArray].join(' ');</script>"),
        "255 0 0 255 0 255 255 #0000ff 800 true");
    oks("a circle's area is what it should be, its middle filled and its corners not",
        titled("<script>var c = document.createElement('canvas'); c.width = 40; c.height = 40;"
               "var x = c.getContext('2d'); x.beginPath(); x.arc(20, 20, 15, 0, Math.PI * 2); x.fill();"
               "var d = x.getImageData(0, 0, 40, 40).data, sum = 0;"
               "for (var i = 3; i < d.length; i += 4) sum += d[i];"
               "document.title = [Math.abs(sum / 255 - Math.PI * 225) < 4, d[(20 * 40 + 20) * 4 + 3],"
               " d[(2 * 40 + 2) * 4 + 3]].join(' ');</script>"),
        "true 255 0");
    oks("a stroke is as wide as lineWidth, on both sides of its line, and leaves the inside alone",
        titled("<script>var c = document.createElement('canvas'); c.width = 40; c.height = 40;"
               "var x = c.getContext('2d'); x.lineWidth = 4; x.strokeStyle = '#00ff00'; x.strokeRect(10, 10, 20, 20);"
               "var a = function (px, py) { var d = x.getImageData(px, py, 1, 1).data; return d[1] + '/' + d[3]; };"
               "document.title = [a(10, 20), a(8, 20), a(11, 20), a(13, 20), a(20, 20), a(7, 20)].join(' ');</script>"),
        "255/255 255/255 255/255 0/0 0/0 0/0");
    oks("transforms move what is drawn, and save and restore bring the state back",
        titled("<script>var c = document.createElement('canvas'); c.width = 30; c.height = 20;"
               "var x = c.getContext('2d'); x.save(); x.translate(10, 0); x.scale(2, 1); x.fillStyle = 'red';"
               "x.fillRect(0, 0, 5, 5); x.restore(); x.fillRect(0, 10, 5, 5);"
               "var a = function (px, py) { return x.getImageData(px, py, 1, 1).data[3]; }, m = x.getTransform();"
               "document.title = [a(15, 2), a(19, 2), a(21, 2), a(5, 2), a(2, 12), x.fillStyle, m.a, m.e,"
               " m instanceof DOMMatrix].join(' ');</script>"),
        "255 255 0 0 255 #000000 1 0 true");
    oks("globalAlpha lays a colour over what is there, and destination-out takes it away",
        titled("<script>var c = document.createElement('canvas'); c.width = 10; c.height = 10;"
               "var x = c.getContext('2d'); x.fillStyle = '#fff'; x.fillRect(0, 0, 10, 10);"
               "x.globalAlpha = 0.5; x.fillStyle = '#000'; x.fillRect(0, 0, 10, 10);"
               "var p = x.getImageData(5, 5, 1, 1).data; x.globalAlpha = 1;"
               "x.globalCompositeOperation = 'destination-out'; x.fillRect(0, 0, 5, 10);"
               "var q = x.getImageData(2, 5, 1, 1).data;"
               "document.title = [Math.abs(p[0] - 128) <= 1, p[3], q[3], x.globalCompositeOperation, x.globalAlpha].join(' ');"
               "</script>"),
        "true 255 0 destination-out 1");
    oks("a clip keeps drawing and clearing inside it",
        titled("<script>var c = document.createElement('canvas'); c.width = 20; c.height = 20;"
               "var x = c.getContext('2d'); x.fillStyle = 'red'; x.fillRect(0, 0, 20, 20);"
               "x.save(); x.beginPath(); x.rect(0, 0, 10, 10); x.clip(); x.fillStyle = 'blue'; x.fillRect(0, 0, 20, 20);"
               "x.clearRect(0, 5, 20, 15); x.restore();"
               "var a = function (px, py) { var d = x.getImageData(px, py, 1, 1).data; return d[0] + ',' + d[2] + ',' + d[3]; };"
               "document.title = [a(5, 2), a(15, 2), a(5, 7), a(15, 15)].join(' ');</script>"),
        "0,255,255 255,0,255 0,0,0 255,0,255");
    oks("a linear gradient runs between its stops, and a radial one from its middle",
        titled("<script>var c = document.createElement('canvas'); c.width = 101; c.height = 101;"
               "var x = c.getContext('2d'); var g = x.createLinearGradient(0, 0, 100, 0);"
               "g.addColorStop(0, '#000'); g.addColorStop(1, '#fff'); x.fillStyle = g; x.fillRect(0, 0, 101, 50);"
               "var r = x.createRadialGradient(50, 75, 0, 50, 75, 20); r.addColorStop(0, '#f00'); r.addColorStop(1, '#00f');"
               "x.fillStyle = r; x.fillRect(0, 51, 101, 50);"
               "var m = x.getImageData(50, 10, 1, 1).data, e = x.getImageData(99, 10, 1, 1).data;"
               "var mid = x.getImageData(50, 75, 1, 1).data, out = x.getImageData(90, 75, 1, 1).data, bad = 'none';"
               "try { g.addColorStop(2, 'red'); } catch (err) { bad = err.name; }"
               "document.title = [Math.abs(m[0] - 128) <= 3, e[0] > 245, mid[0] > 240 && mid[2] < 20, out[2] === 255 && out[0] === 0,"
               " x.fillStyle === r, bad].join(' ');</script>"),
        "true true true true true IndexSizeError");
    /* A maxWidth of undefined is none at all: Chart.js passes one, and no
       chart had a word on it. */
    oks("text is measured and drawn in the browser's faces, and moved by textAlign",
        titled("<script>var c = document.createElement('canvas'); c.width = 200; c.height = 40;"
               "var x = c.getContext('2d'); x.font = 'bold 20px sans-serif';"
               "var w = x.measureText('Hello').width, w2 = x.measureText('Hello Hello').width;"
               "x.fillText('Hello', 10, 30, undefined); var d = x.getImageData(0, 0, 100, 40).data, ink = 0, left = 999;"
               "for (var i = 0; i < 100 * 40; i++) if (d[i * 4 + 3] > 128) { ink++; left = Math.min(left, i % 100); }"
               "x.clearRect(0, 0, 200, 40); x.textAlign = 'center'; x.fillText('Hello', 100, 30);"
               "var e = x.getImageData(0, 0, 200, 40).data, left2 = 999;"
               "for (var j = 0; j < 200 * 40; j++) if (e[j * 4 + 3] > 128) left2 = Math.min(left2, j % 200);"
               "document.title = [w > 30 && w < 80, w2 > w * 2, ink > 50, left >= 9 && left <= 12,"
               " Math.abs(left2 - (100 - w / 2)) <= 3, x.font, x.textAlign].join(' ');</script>"),
        "true true true true true bold 20px sans-serif center");
    oks("a canvas is drawn on another, scaled, and a picture's bytes are put and read as they are",
        titled("<script>var s = document.createElement('canvas'); s.width = 2; s.height = 2;"
               "var sx = s.getContext('2d'); sx.fillStyle = '#00ff00'; sx.fillRect(0, 0, 2, 2);"
               "var c = document.createElement('canvas'); c.width = 20; c.height = 20; var x = c.getContext('2d');"
               "x.drawImage(s, 0, 0, 10, 10); var a = x.getImageData(5, 5, 1, 1).data, b = x.getImageData(15, 15, 1, 1).data;"
               "var id = new ImageData(2, 1); id.data[0] = 9; id.data[3] = 200; id.data[5] = 7; id.data[7] = 100;"
               "x.globalAlpha = 0.1; x.putImageData(id, 18, 0); var p = x.getImageData(18, 0, 2, 1).data;"
               "var made = x.createImageData(3, 2), bad = 'none';"
               "try { x.drawImage({}, 0, 0); } catch (e) { bad = e.name; }"
               "document.title = [a[1], a[3], b[3], p[0], p[3], p[5], p[7], made.width, made.data.length, bad].join(' ');"
               "</script>"),
        "255 255 0 9 200 7 100 3 24 TypeError");
    oks("SVG class and link strings retain identity and track attribute edits",
        titled("<body><div id=plain class=html></div><svg id=icon class=start></svg><script>"
               "var iconNode=document.getElementById('icon'),cls=iconNode.className;"
               "var use=document.createElementNS('http://www.w3.org/2000/svg','use');"
               "var checks=[cls instanceof SVGAnimatedString,cls===iconNode.className,cls.baseVal,"
               "document.getElementById('plain').className,use instanceof SVGUseElement];"
               "cls.baseVal='fresh';checks.push(iconNode.classList.contains('fresh'),cls.animVal);"
               "iconNode.setAttribute('class','changed');checks.push(cls.baseVal);"
               "use.setAttribute('xlink:href','#one');var link=use.href;checks.push(link.animVal);"
               "use.setAttribute('href','#two');checks.push(link.baseVal);link.baseVal='#three';"
               "checks.push(use.getAttribute('href'),use.getAttribute('xlink:href'));"
               "document.title=checks.join(' ');</script>"),
        "true true start html true true fresh changed #one #two #three #one");
    oks("named elements follow the connected tree and leave existing globals alone",
        titled("<body><canvas id=field></canvas><b id=location></b><p id=toString></p><script>"
               "var cv=document.getElementById('field');var a=[field===cv,window.field===cv,'field' in window,"
               "typeof field.getContext,typeof toString,location===document.getElementById('location'),"
               "(function(field){return field})(12)];"
               "cv.id='board';a.push(typeof field,window.board===cv);cv.remove();a.push('board' in window);"
               "document.body.appendChild(cv);a.push(board===cv);document.title=a.join(' ');</script>"),
        "true true true function function false 12 undefined true false true");
    oks("relative queries follow siblings and children without escaping the subtree",
        titled("<body><main id=story><div><span class=caption>x</span></div></main> "
               "<aside></aside><hr><input required><script>"
               "var item=document.getElementById('story');"
               "document.title=[item.matches(':has(.caption)'),item.matches(':has(> .caption)'),"
               "item.matches(':has(> div, img)'),item.matches(':has(+ aside)'),item.matches(':has(+ hr)'),"
               "item.matches(':has(~ input:required)'),item.matches(':has(input)'),"
               "document.querySelectorAll('main:has(> div) span').length].join(' ');</script>"),
        "true false true true false true false 1");
    oks("queries retry nested ancestors and siblings, and relative paths try all branches",
        titled("<body><main><div class=wrap><div class=wrap><b>OK</b></div></div>"
               "<section></section><section><a href='/'>Read</a></section></main>"
               "<aside></aside><i></i><i></i><em>OK</em><script>"
               "document.title=[document.querySelector('main > .wrap b').textContent,"
               "document.querySelector('aside + i ~ em').textContent,"
               "document.querySelector('main').matches(':has(> header, > section > a[href])'),"
               "document.querySelector('main').matches(':has(> section + section a)'),"
               "document.querySelector('main').matches(':has(section em)'),"
               "CSS.supports('selector(:has(> div >))')].join(' ');</script>"),
        "OK OK true true false false");
    oks("scope stays on the query root and focus follows controls",
        titled("<body><div id=area><input id=entry required><div><input></div></div><input type=hidden>"
               "<script>var box=document.getElementById('area'),e=document.getElementById('entry');e.focus();"
               "document.title=[box.querySelectorAll(':scope > input').length,e.matches(':scope'),"
               "box.matches(':focus-within'),document.querySelector(':focus')===e,e.matches(':required'),"
               "document.querySelectorAll(':optional').length].join(' ');</script>"),
        "1 true true true true 1");
    oks("summary activation respects groups, nested targets and cancellation",
        titled("<body><details id=one name=g open><summary>First</summary></details>"
               "<details id=two name=g><summary id=toggleme><b id=child>Next</b></summary>"
               "<summary id=second>Other</summary></details><script>"
               "var d1=document.getElementById('one'),d2=document.getElementById('two');"
               "document.getElementById('child').click();var a=[d1.open,d2.matches(':open'),d2.name];"
               "document.getElementById('second').click();a.push(d2.open);"
               "toggleme.addEventListener('click',e=>e.preventDefault());toggleme.click();a.push(d2.open);"
               "document.title=a.join(' ');</script>"), "false true g true true");
    titled("<body><details id=fold><summary>Title</summary>body</details><script>"
           "var count=0;fold.addEventListener('toggle',function(){document.title=String(++count)});"
           "fold.open=true;fold.open=false;fold.open=true;</script>");
    pump_until(1, 300);
    oks("rapid open changes queue a single toggle", page.title >= 0 ? page.arena + page.title : "", "1");
    jd_image_state = test_image_state;
    img_choice = 0xfedcba98u;
    img_status = 0;
    oks("an image and both decode calls wait for its pixels",
        titled("<body><img id=i src=a><script>var i=document.getElementById('i');document.title=String(i.complete);"
               "i.onload=function(){document.title+=' load'+this.complete};"
               "i.decode().then(function(){document.title+=' decoded'});"
               "i.decode().then(function(){document.title+=' again'});</script>"),
        "false");
    img_status = 1;
    jd_img_settled(dom_by_id(&page, "i"), img_choice);
    pump_until(1, 300);
    oks("load and both decode promises see the completed image",
        page.title >= 0 ? page.arena + page.title : "", "false loadtrue decoded again");
    img_status = 0;
    titled("<body><img id=i src=a><script>var i=document.getElementById('i');document.title='start';"
           "i.onerror=function(){document.title+=' error'+this.complete};"
           "i.decode().catch(function(e){document.title+=' '+e.name});</script>");
    img_status = -1;
    jd_img_settled(dom_by_id(&page, "i"), img_choice);
    pump_until(1, 300);
    oks("an undecodable image is complete and rejects with EncodingError",
        page.title >= 0 ? page.arena + page.title : "", "start errortrue EncodingError");
    img_status = 0;
    titled("<body><img id=i src=a><script>var i=document.getElementById('i');document.title='start';"
           "i.onload=i.onerror=function(){document.title+=' stale'};"
           "i.decode().catch(function(e){document.title+=' '+e.name});</script>");
    jd_img_settled(dom_by_id(&page, "i"), img_choice);
    img_choice++;
    pump_until(1, 300);
    oks("switching image candidates discards stale events and rejects the old decode",
        page.title >= 0 ? page.arena + page.title : "", "start EncodingError");
    jd_image_state = 0;
    jsdom_image_pixels_with(half_pixels);
    jsdom_pictures_with(half_natural);
    oks("a picture kept smaller than it is is drawn on a canvas at its natural size",
        titled("<body><img id=p src=x.png><script>var c = document.createElement('canvas'); c.width = 8; c.height = 4;"
               "var x = c.getContext('2d'); x.imageSmoothingEnabled = false; x.drawImage(document.getElementById('p'), 0, 0);"
               "var at = function (px, py) { var d = x.getImageData(px, py, 1, 1).data; return d[0] + '.' + d[2] + '.' + d[3]; };"
               "document.title = [at(1, 0), at(3, 1), at(5, 0)].join(' ');</script></body>"),
        "255.0.255 0.255.255 0.0.0");
    jsdom_image_pixels_with(0);
    jsdom_pictures_with(0);
    oks("a Path2D is filled where it was drawn, from its own commands or an SVG path's",
        titled("<script>var c = document.createElement('canvas'); c.width = 20; c.height = 20;"
               "var x = c.getContext('2d'); var p = new Path2D('M0 0 L10 0 L10 10 Z'); x.fill(p);"
               "var q = new Path2D(); q.rect(12, 12, 4, 4); x.fill(q);"
               "var a = function (px, py) { return x.getImageData(px, py, 1, 1).data[3]; };"
               "document.title = [a(8, 2), a(2, 8), a(13, 13), a(18, 18), x.isPointInPath(p, 8, 2), x.isPointInPath(p, 2, 8)].join(' ');"
               "</script>"),
        "255 0 255 0 true false");
    oks("setting a canvas's width clears it and its context's state, the same width or not",
        titled("<script>var c = document.createElement('canvas'); c.width = 10; c.height = 10;"
               "var x = c.getContext('2d'); x.fillStyle = 'red'; x.translate(5, 5); x.fillRect(-5, -5, 10, 10);"
               "var before = x.getImageData(2, 2, 1, 1).data[3]; c.width = c.width;"
               "document.title = [before, x.getImageData(2, 2, 1, 1).data[3], x.fillStyle, x.getTransform().e,"
               " c.getAttribute('width')].join(' ');</script>"),
        "255 0 #000000 0 10");
    {
        /* toDataURL as a PNG another decoder reads back: png.h, with what is
           clear laid over green. */
        const char *got = titled("<script>var c = document.createElement('canvas'); c.width = 4; c.height = 2;"
                                 "var x = c.getContext('2d'); x.fillStyle = 'red'; x.fillRect(0, 0, 2, 2);"
                                 "document.title = c.toDataURL();</script>");
        const char *pre = "data:image/png;base64,";
        int ok_pre = 1;
        for (int i = 0; pre[i]; i++) if (got[i] != pre[i]) ok_pre = 0;
        static u8 bytes[256];
        int nb = 0;
        if (ok_pre) {
            u32 acc = 0;
            int bits = 0;
            for (const char *p = got + 22; *p && *p != '=' && nb < (int)sizeof(bytes); p++) {
                int v = *p >= 'A' && *p <= 'Z' ? *p - 'A' : *p >= 'a' && *p <= 'z' ? *p - 'a' + 26
                      : *p >= '0' && *p <= '9' ? *p - '0' + 52 : *p == '+' ? 62 : *p == '/' ? 63 : -1;
                if (v < 0) break;
                acc = acc << 6 | (u32)v;
                bits += 6;
                if (bits >= 8) { bits -= 8; bytes[nb++] = (u8)(acc >> bits); }
            }
        }
        picture pic;
        int rc = nb ? png_decode(bytes, nb, &pic, 0x00FF00) : -1;
        int right = rc == 0 && pic.w == 4 && pic.h == 2 && pic.rgb
                    && pic.rgb[0] == 255 && pic.rgb[1] == 0 && pic.rgb[3 * 3 + 0] == 0 && pic.rgb[3 * 3 + 1] == 255;
        ok("toDataURL is a PNG of the canvas that another decoder reads back, clear where it was not drawn", ok_pre && right);
        if (rc == 0 && pic.rgb) free(pic.rgb);
    }
    {
        load("<body><p id=out>none</p><script>var n = 0;"
             "requestAnimationFrame(function(t){ document.getElementById('out').textContent = typeof t + ' ' + (t >= 0); });"
             "var gone = requestAnimationFrame(function(){ n++; }); cancelAnimationFrame(gone);</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("an animation frame has not come merely for being asked", content_of(dom_by_id(&page, "out")), "none");
        pump_until(1, 2000);
        oks("and comes, with the time", content_of(dom_by_id(&page, "out")), "number true");
        ok("and one cancelled does not", pump_until(1, 200) == 0);
    }
    {
        jsdom_view(800, 600, 40);
        jsdom_scroll_with(fake_scroll);
        scrolled_to = -1;
        oks("matchMedia is the style sheets' reading of a query against the window's width",
            titled("<script>document.title = [matchMedia('(min-width: 600px)').matches,"
                   " matchMedia('(max-width: 500px)').matches, matchMedia('print').matches,"
                   " matchMedia('(prefers-color-scheme: dark)').matches, matchMedia('screen and (min-width:40em)').media,"
                   " innerWidth, innerHeight, devicePixelRatio, scrollY, screen.colorDepth, screen.width > 0].join(' ');"
                   "scrollTo({ top: 250 });</script>"),
            "true false false false screen and (min-width:40em) 800 600 1 40 24 true");
        ok("and scrollTo asks the browser to scroll there", scrolled_to == 250);
        /* With a scroll bar beside the page, the window's width counts it,
           as the sheets' queries do. */
        css_mq_extra = 10;
        jsdom_view(824, 600, 0);
        oks("innerWidth and matchMedia count the scroll bar beside the page",
            titled("<script>document.title = [innerWidth, matchMedia('(min-width: 834px)').matches,"
                   " matchMedia('(max-width: 833px)').matches].join(' ');</script>"),
            "834 true false");
        css_mq_extra = 0;
        jsdom_view(800, 600, 40);
        load("<body><p id=out>none</p><script>var m = matchMedia('(min-width: 1000px)');"
             "m.addListener(function(e){ document.getElementById('out').textContent = 'now ' + e.matches; });"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_view(1200, 600, 0);
        oks("a list being listened to hears when the window's width changes its answer",
            content_of(dom_by_id(&page, "out")), "now true");
        jsdom_view(0, 0, 0);
        jsdom_scroll_with(0);
    }
    oks("CSS.supports checks colour mix spaces, operands and percentages",
        titled("<script>document.title = [CSS.supports('color','color-mix(in oklab,red,blue)'),"
               " CSS.supports('background:color-mix(in srgb, rgb(1,2,3), transparent)'),"
               " CSS.supports('color','color-mix(in lab,red,blue)'),"
               " CSS.supports('color','color-mix(in srgb,red 110%,blue)')].join(' ');</script>"),
        "true true false false");
    oks("CSS.supports probes actual relative selector syntax without adding rules",
        titled("<script>document.title = [CSS.supports('selector(section:has(> b))'),"
               " CSS.supports('selector(:has(> div > b))'),CSS.supports('selector(:unsupported)')].join(' ');</script>"),
        "true true false");
    oks("CSS.supports says what @supports would, and CSS.escape writes an identifier",
        titled("<script>document.title = [CSS.supports('display', 'flex'), CSS.supports('display: grid'),"
               " CSS.escape('1a b')].join(' ');</script>"),
        "true true \\31 a\\ b");
    oks("there are no dialogs and one window, and each says so the standard's way",
        titled("<script>document.title = [alert('x'), confirm('y'), prompt('z'), open('/w'),"
               " window.top === window, window.parent === window, opener].join(' ');</script>"),
        " false   true true ");
    {
        jsdom_at("https://site.test/p");
        load("<body><p id=out>none</p><p id=two>none</p><script>"
             "addEventListener('message', function(e){ document.getElementById('out').textContent = e.data + ' ' + e.origin + ' ' + (e.source === window); });"
             "postMessage('hello', '*');"
             "var ch = new MessageChannel(); ch.port1.onmessage = function(e){ document.getElementById('two').textContent = 'port ' + e.data; };"
             "ch.port2.postMessage(7);</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("postMessage is delivered afterwards", content_of(dom_by_id(&page, "out")), "none");
        pump_until(2, 2000);
        oks("from this page's origin", content_of(dom_by_id(&page, "out")), "hello https://site.test true");
        oks("and a MessageChannel's port hears the other", content_of(dom_by_id(&page, "two")), "port 7");
        jsdom_at("");
    }
    {
        jsdom_styles_with(fake_style);
        oks("getComputedStyle is the style the layout worked out for the element",
            titled("<body><div id=d></div><script>var s = getComputedStyle(document.getElementById('d'));"
                   "document.title = [s.display, s.color, s.getPropertyValue('font-weight'), s.marginTop,"
                   " s.getPropertyValue('flex-wrap'), s.transition].join(' ');</script></body>"),
            "flex rgb(16, 32, 48) 700 12px nowrap ");
        jsdom_styles_with(0);
    }

    /* --- the keyboard ------------------------------------------------------------------
     *
     * keydown, keypress and keyup at whatever has the keyboard, with the
     * fields pages read; a refused key kept from the browser; and the
     * keyboard moved by the browser and by the page alike. */
    {
        load("<body><div contenteditable id=t>x</div></body>");
        char err[128];
        run_scripts(&page,err,sizeof(err),0);
        int host = dom_by_id(&page,"t"), text = page.nodes[host].first;
        int initial = page.used, success = jsdom_live();
        if (success) {
            jsdom_focused(host);
            for (int i=0; i<256; i++) success &= jsdom_edit_key('w',0,0,0);
        }
        ok("typing 256 letters without a script uses less than 1 KiB of additional DOM storage",
           success && text>=0 && w_len(dom_get(&page,page.nodes[text].text))==257 && page.used-initial<1024);
    }
    oks("editing mode inherits through ordinary spans and stops at read-only islands",
        titled("<body><div id=e contenteditable><span><b id=b>A</b></span><i id=i contenteditable=false>"
               "<em id=k contenteditable=plaintext-only></em></i></div><script>"
               "let q=id=>document.getElementById(id),b=q('b'),i=q('i'),k=q('k');"
               "let a=[q('e').contentEditable,b.contentEditable,b.isContentEditable,i.isContentEditable,k.contentEditable,k.isContentEditable];"
               "i.contentEditable='inherit';a.push(i.isContentEditable,i.hasAttribute('contenteditable'));"
               "try{b.contentEditable='invalid'}catch(e){a.push(e.name)}document.title=a.join(',')</script>"),
        "true,inherit,true,false,plaintext-only,true,true,false,SyntaxError");
    oks("selection direction, UTF-16 offsets and range cuts agree",
        titled("<body><p>x&#233;&#x1f680;z</p><script>"
               "let t=document.querySelector('p').firstChild,s=getSelection();s.setBaseAndExtent(t,4,t,1);"
               "let a=[s.anchorOffset,s.focusOffset,s.getRangeAt(0).endOffset,s.toString()];"
               "s.extend(t,2);a.push(s.toString());s.collapseToStart();a.push(s.isCollapsed,s.anchorOffset);"
               "s.extend(t,4);s.deleteFromDocument();a.push(t.data,s.focusOffset);"
               "s.selectAllChildren(t);s.collapseToEnd();a.push(s.focusOffset);document.title=a.join(':')</script>"),
        "4:1:4:\xc3\xa9\xf0\x9f\x9a\x80:\xf0\x9f\x9a\x80:true:2:x\xc3\xa9z:2:3");
    oks("invalid selection arguments and retained text boundaries stay safe",
        titled("<body><p>word</p><script>let t=document.querySelector('p').firstChild,s=getSelection(),a=[];"
               "s.setBaseAndExtent(t,1,t,4);try{s.extend(t,9)}catch(e){a.push(e.name)}"
               "try{s.collapse({},0)}catch(e){a.push(e.name)}t.data='';a.push(s.toString(),s.focusOffset);"
               "s.removeAllRanges();try{s.collapseToEnd()}catch(e){a.push(e.name)}document.title=a.join(':')</script>"),
        "IndexSizeError:TypeError::0:InvalidStateError");
    {
        load("<body><div id=e contenteditable><b>ab</b><i>cd</i></div><p id=o></p><script>"
             "let e=document.getElementById('e'),o=document.getElementById('o'),t=e.firstChild.firstChild,s=getSelection();"
             "e.focus();s.collapse(t,1);let log=[];"
             "e.addEventListener('beforeinput',v=>{log.push(v.inputType);if(v.data==='!')v.preventDefault()});"
             "e.addEventListener('input',v=>{log.push(v.data+':'+s.focusOffset+':'+(t===e.firstChild.firstChild));o.textContent=log.join(',')});"
             "document.addEventListener('selectionchange',()=>document.title='selected '+s.focusOffset)</script>");
        char err[128];
        run_scripts(&page,err,sizeof(err),0);
        int e = dom_by_id(&page,"e");
        jsdom_edit_key('!',0,0,0);
        jsdom_edit_key('z',0,0,0);
        oks("editable beforeinput cancellation, input payload and text identity",
            err[0] ? err : content_of(dom_by_id(&page,"o")), "insertText,insertText,z:2:true");
        oks("typing keeps the surrounding inline elements", content_of(e),"azbcd");
        jsdom_edit_key(KEY_LEFT,1,0,0);
        jsdom_edit_key(0,0,'v',"\xc3\xa9");
        jsdom_edit_key('\b',0,0,0);
        jsdom_edit_key(KEY_RIGHT,0,0,0);
        jsdom_edit_key(KEY_DELETE,0,0,0);
        oks("shift replacement, scalar erase and delete across an inline boundary", content_of(e),"abd");
        jsdom_edit_key(0,0,'a',0);
        jsdom_edit_key('Q',0,0,0);
        oks("select all is scoped to the editor", content_of(e),"Q");
        pump_until(1000,60);
        oks("selectionchange reaches the document after typing", page.title>=0 ? page.arena+page.title : "","selected 1");
    }
    {
        load("<body><div id=e contenteditable>A<span contenteditable=false>locked</span>B</div>"
             "<div id=f contenteditable></div><script>"
             "let e=document.getElementById('e'),f=document.getElementById('f');e.focus();"
             "e.addEventListener('beforeinput',v=>{if(v.data==='z')f.focus()})</script>");
        char err[128];
        run_scripts(&page,err,sizeof(err),0);
        jsdom_edit_key(0,0,'a',0);
        jsdom_edit_key('q',0,0,0);
        jsdom_edit_key('z',0,0,0);
        jsdom_edit_key('x',0,0,0);
        oks("a protected island survives replacing the whole editor",content_of(dom_by_id(&page,"e")),"AlockedB");
        oks("beforeinput can transfer focus without leaking a key",content_of(dom_by_id(&page,"f")),"x");
    }
    {
        load("<body><input id=i><input id=j><button id=b>b</button><p id=x>none</p><script>"
             "var seen = [], put = function(s){ seen.push(s); document.getElementById('x').textContent = seen.join(','); };"
             "document.body.addEventListener('keydown', function(e){ put('down ' + e.key + ' ' + e.code + ' ' + e.keyCode"
             " + (e.shiftKey ? ' shift' : '') + (e.ctrlKey ? ' ctrl' : '') + (e.target.id ? ' at ' + e.target.id : ''));"
             " if (e.key === 'ArrowDown') e.preventDefault(); });"
             "document.addEventListener('keypress', function(e){ put('press ' + e.key + ' ' + e.charCode + ' ' + e.which); });"
             "document.addEventListener('keyup', function(e){ put('up ' + e.key); });"
             "document.getElementById('i').addEventListener('focus', function(){ put('focus i'); });"
             "document.getElementById('i').addEventListener('blur', function(){ put('blur i'); });"
             "document.getElementById('b').onclick = function(){ document.getElementById('j').focus(); };"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        int i = dom_by_id(&page, "i"), j = dom_by_id(&page, "j");
        int took[4];
        took[0] = jsdom_key_down('A');
        jsdom_key_up('A');
        took[1] = jsdom_key_down(KEY_DOWN);
        took[2] = jsdom_key_down('\n');
        jsdom_focused(i);
        took[3] = jsdom_key_down('!');
        jsdom_key_down(KEY_MOD_CTRL | 3);
        oks("keys reach the page as keydown, keypress and keyup, with key, code and keyCode, at what has the keyboard",
            content_of(dom_by_id(&page, "x")),
            "down A KeyA 65 shift,press A 65 65,up A,down ArrowDown ArrowDown 40,down Enter Enter 13,press Enter 13 13,"
            "focus i,down ! Digit1 49 shift at i,press ! 33 33,down c KeyC 67 ctrl at i");
        ok("and one the page refused is kept from the browser", !took[0] && took[1] && !took[2] && !took[3]);
        int active_i = jsdom_active() == i;
        jsdom_click(dom_by_id(&page, "b"));
        ok("the page knows what the browser gave the keyboard to, and the browser what the page gave it to",
           active_i && jsdom_active() == j);
        oks("which the one losing it hears", content_of(dom_by_id(&page, "x")),
            "down A KeyA 65 shift,press A 65 65,up A,down ArrowDown ArrowDown 40,down Enter Enter 13,press Enter 13 13,"
            "focus i,down ! Digit1 49 shift at i,press ! 33 33,down c KeyC 67 ctrl at i,blur i");
    }

    /* --- asking the network ------------------------------------------------------------
     *
     * fetch, Headers, Request, Response, AbortController and FormData, and
     * XMLHttpRequest's headers and kinds of reply, through the same door. */
    {
        jsdom_request_with(fake_request);
        jsdom_at("https://site.test/page");
        load("<body><p id=a>none</p><p id=b>none</p><p id=c>none</p><p id=d>none</p><script>"
             "var put = function(id, v){ document.getElementById(id).textContent = v; };"
             "fetch('/api/json?x=1').then(function(r){ put('a', [r.status, r.ok, r.headers.get('Content-Type'), r.url].join(' '));"
             " return r.json(); }).then(function(j){ put('b', j.n + ' ' + j.list.length); });"
             "fetch('/down').catch(function(e){ put('c', e.name); });"
             "var ac = new AbortController(); fetch('/slow', { signal: ac.signal })"
             ".catch(function(e){ put('d', e.name + ' ' + ac.signal.aborted); }); ac.abort();"
             "document.title = 'sent';</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("fetch hands back a promise and asks nothing until the next pass",
            content_of(dom_by_id(&page, "a")), "none");
        oks("an abort before it is made refuses it at once, as AbortError",
            content_of(dom_by_id(&page, "d")), "AbortError true");
        /* An earlier task finished on its last step. The network reply
           starts a new task, including the chain of promise reactions. */
        jd_J.steps = JS_STEP_CAP - 1;
        for (int k = 0; k < 4; k++) jsdom_requests();
        oks("then the reply comes as a Response", content_of(dom_by_id(&page, "a")),
            "200 true application/json https://site.test/api/json?x=1");
        oks("whose body reads as JSON", content_of(dom_by_id(&page, "b")), "7 2");
        oks("and a request that got no answer is a failed fetch, a TypeError",
            content_of(dom_by_id(&page, "c")), "TypeError");

        asked[0] = 0;
        load("<body><script>"
             "var fd = new FormData(); fd.append('q', 'a b'); fd.append('n', 1);"
             "fetch('/post', { method: 'POST', body: fd });"
             "</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_requests();
        oks("a POST's body and its type go out with it", asked,
            "POST https://site.test/post q=a+b&n=1 application/x-www-form-urlencoded;charset=UTF-8");
        asked[0] = 0;
        oks("a method the standard forbids is refused",
            titled("<script>var r = []; try { var q = new XMLHttpRequest(); q.open('CONNECT', '/x'); } catch (e) { r.push(e.name); }"
                   "try { new XMLHttpRequest().open('BAD METHOD', '/x'); } catch (e) { r.push(e.name); }"
                   "fetch('/x', { method: 'TRACE' }).catch(function(e){ document.title = e.name + ': ' + e.message + ' ' + r.join(' '); });"
                   "</script>"),
            "TypeError: that method may not be sent SecurityError SyntaxError");
        oks("and nothing was sent", asked, "");

        /* Any other method goes as itself; the standard's six in capitals
           whatever their case, others as written; bytes as bytes, saying
           nothing of what they are. */
        load("<body><script>fetch('/put', { method: 'put', body: new Uint8Array([1, 0, 2, 255]) });</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_requests();
        oks("PUT goes as PUT, with a body of bytes and no type", asked, "PUT https://site.test/put \x01 none");
        oks("every byte of it, a NUL among them", asked_bytes, "1,0,2,255");
        load("<body><script>var q = new XMLHttpRequest(); q.open('delete', '/d'); q.send();"
             "fetch('/p', { method: 'patch', body: 'x' });</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_requests();
        oks("delete is DELETE", asked, "DELETE https://site.test/d  -");
        jsdom_requests();
        oks("and patch stays as it was written, as the standard has it", asked, "patch https://site.test/p x text/plain;charset=UTF-8");

        /* The headers the page set go with it, but those the browser keeps
           for itself. */
        load("<body><p id=h>none</p><script>"
             "fetch('/h', { headers: { 'X-Custom': 'a b', 'Cookie': 'no', 'Referer': 'no', 'Sec-Fetch-Mode': 'no',"
             " 'Proxy-Thing': 'no', 'Accept': 'application/json', 'Content-Type': 'text/x-kind', 'X-Bad': 'a\\nb' } })"
             ".then(function (r) { var all = []; r.headers.forEach(function (v, k) { all.push(k + '=' + v); });"
             " document.getElementById('h').textContent = [r.headers.get('x-reply'), r.statusText, String(r.headers.get('set-cookie')),"
             " r.headers.get('x-two'), all.join(',')].join(' '); });</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_requests();
        oks("a fetch carries the headers the page set, but the forbidden ones and those that would end the line",
            asked_headers, "x-custom: a b;accept: application/json;");
        oks("and its reply carries every header the server sent but its cookie",
            content_of(dom_by_id(&page, "h")), "yes OK null spaced content-type=text/plain,x-reply=yes,x-two=spaced");
        load("<body><p id=x>none</p><script>var q = new XMLHttpRequest(); q.open('POST', '/x');"
             "q.setRequestHeader('X-Requested-With', 'XMLHttpRequest'); q.setRequestHeader('Host', 'elsewhere');"
             "q.onload = function () { document.getElementById('x').textContent ="
             " q.getAllResponseHeaders().replace(/\\r\\n/g, ';'); }; q.send('b');</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_requests();
        oks("and so does XMLHttpRequest's", asked_headers, "x-requested-with: XMLHttpRequest;");
        oks("whose reply's headers are all there to read but the cookie", content_of(dom_by_id(&page, "x")),
            "content-type: text/plain;x-reply: yes;x-two: spaced;");

        oks("request clones have separate headers, binary bodies and consumption state",
            titled("<script>var q=new Request('/send',{method:'POST',body:new Uint8Array([0,255,65]),"
                   "headers:{'Content-Type':'X/Y'}}), c=q.clone(), out=[];"
                   "c.headers.set('Content-Type','test/data');"
                   "var p=q.bytes();out.push(q.bodyUsed,c.bodyUsed,q.headers.get('Content-Type'));"
                   "try{q.clone()}catch(e){out.push(e.name)}"
                   "try{Response.prototype.clone.call(c)}catch(e){out.push(e.name)}"
                   "p.then(function(bytes){out.push(bytes instanceof Uint8Array,bytes[0],bytes[1],bytes[2]);"
                   "return c.blob()}).then(function(b){out.push(b instanceof Blob,b.size,b.type,c.bodyUsed);"
                   "return c.text()}).catch(function(e){out.push(e.name);document.title=out.join(' ')})</script>"),
            "true false X/Y TypeError TypeError true 0 255 65 true 3 test/data true TypeError");

        oks("a body locked to a reader cannot be copied or consumed a second way",
            titled("<script>var q=new Request('/u',{method:'POST',body:'abc'}),out=[],r=q.body.getReader();"
                   "try{q.clone()}catch(e){out.push(e.name)}"
                   "q.text().catch(function(e){out.push(e.name,q.bodyUsed);return r.read()})"
                   ".then(function(v){out.push(new TextDecoder().decode(v.value),q.bodyUsed);return r.read()})"
                   ".then(function(v){out.push(v.done);document.title=out.join(' ')})</script>"),
            "TypeError TypeError false abc true true");

        oks("Blob streams expose independent byte views including sliced and empty input",
            titled("<script>async function check(){var b=new Blob([new Uint8Array([0,255,65,66])]).slice(1,3),"
                   "r=b.stream().getReader(),v=await r.read();var a=[v.value instanceof Uint8Array,v.value.join('-'),"
                   "(await r.read()).done];v.value[0]=9;a.push((await b.bytes())[0],"
                   "(await new Blob([]).stream().getReader().read()).done);"
                   "return a.join()}check().then(function(v){document.title=v},function(e){document.title=String(e)})</script>"),
            "true,255-65,true,255,true");
        oks("a Blob can supply more than one pull and a new reader starts at the beginning",
            titled("<script>async function check(){var a=new Uint8Array(65539);a[0]=21;a[65538]=52;var b=new Blob([a]),"
                   "r=b.stream().getReader();var first=await r.read(),last=await r.read();return [first.value.length,"
                   "last.value.length,last.value[2],(await r.read()).done,(await b.stream().getReader().read()).value[0]]."
                   "join()}check().then(function(v){document.title=v},function(e){document.title=String(e)})</script>"),
            "65536,3,52,true,21");
        oks("streamed Responses keep their body and decode UTF-8 across chunks",
            titled("<script>async function check(){var s=new ReadableStream({start:function(c){c.enqueue(new Uint8Array([65,"
                   "195]));c.enqueue(new Uint8Array([169,66]));c.close()}}),r=new Response(s),a=[r.body===s,r.bodyUsed,"
                   "r.headers.get('content-type')===null];var p=r.text();a.push(r.bodyUsed,(await p)==='A\\u00e9B');"
                   "try{await r.text()}catch(e){a.push(e.name)}return a.join()}check().then(function(v){document.title=v},"
                   "function(e){document.title=String(e)})</script>"),
            "true,false,true,true,true,TypeError");
        oks("streamed Response bodies reject locked or used input and respect status",
            titled("<script>async function check(){var s=new Blob(['abc']).stream(),a=[];try{new Response(s,"
                   "{status:204})}catch(e){a.push(e.name)}var r=new Response(s),read=s.getReader();"
                   "try{new Response(s)}catch(e){a.push(e.name)}try{await r.text()}catch(e){a.push(e.name)}a.push(r.bodyUsed);"
                   "await read.read();read.releaseLock();a.push(r.bodyUsed);"
                   "try{r.clone()}catch(e){a.push(e.name)}try{new Response(s)}catch(e){a.push(e.name)}return a.join()}chec"
                   "k().then(function(v){document.title=v},function(e){document.title=String(e)})</script>"),
            "TypeError,TypeError,TypeError,false,true,TypeError,TypeError");
        oks("streamed Response clones copy bytes, status and headers independently",
            titled("<script>async function check(){var r=new Response(new Blob(['abc']).stream(),{status:202,"
                   "headers:{'content-type':'test/example'}}),c=r.clone();c.headers.set('x','copy');var a=[r.bodyUsed,c.bodyUsed,"
                   "c.status,r.headers.has('x')];var data=await r.body.getReader().read();data.value[0]=88;"
                   "var blob=await c.blob();a.push(await blob.text(),blob.type,r.bodyUsed,c.bodyUsed);"
                   "return a.join()}check().then(function(v){document.title=v},function(e){document.title=String(e)})</script>"),
            "false,false,202,false,abc,test/example,true,true");
        oks("streamed Response byte readers reject non-binary chunks and propagate errors",
            titled("<script>async function check(){var a=[],bad=new ReadableStream({start:function(c){c.enqueue('x');c.close()}});"
                   "try{await new Response(bad).bytes()}catch(e){a.push(e.name)}var fail=new ReadableStream({start:functio"
                   "n(c){c.error(new Error('broken'))}});try{await new Response(fail).arrayBuffer()}catch(e){a.push(e.mess"
                   "age)}var s=new Blob(['z']).stream(),r=new Response(s);await s.cancel();a.push(r.bodyUsed);"
                   "return a.join()}check().then(function(v){document.title=v},function(e){document.title=String(e)})</script>"),
            "TypeError,broken,true");
        oks("compression pipelines round trip through Blob and Response bodies",
            titled("<script>async function check(){var text='hello world'.repeat(80),a=[];for(var format of ['deflate','gzip',"
                   "'deflate-raw']){var data=new Blob([text]).stream().pipeThrough(new CompressionStream(format));"
                   "var bytes=await new Response(data).arrayBuffer();var output=new Blob([bytes]).stream().pipeThrough(new"
                   " DecompressionStream(format));var plain=await new Response(output).text();"
                   "a.push(bytes.byteLength<text.length&&plain===text)}return a.join()}check().then(function(v){document.title=v},"
                   "function(e){document.title=String(e)})</script>"),
            "true,true,true");
        oks("WebAssembly streaming accepts a module split across two byte chunks",
            titled("<script>async function check(){var s=new ReadableStream({start:function(c){c.enqueue(new Uint8Array([0,97,115,"
                   "109,1,0,0]));c.enqueue(new Uint8Array([0,1,7,1,96,2,127,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,"
                   "1,106,11]));c.close()}});var r=new Response(s,{headers:{'Content-Type':'application/wasm'}});"
                   "var w=await WebAssembly.instantiateStreaming(r);return [w.instance.exports.f(22,20),"
                   "r.bodyUsed].join()}check().then(function(v){document.title=v},function(e){document.title=String(e)})</script>"),
            "42,true");
        oks("a stream source can defer enqueueing without a microtask spin",
            titled("<script>async function check(){var pulls=0,c,seen,s=new ReadableStream({pull:function(k){c=k;pulls++;"
                   "if(pulls>4)k.error('loop')}}),r=s.getReader(),p=r.read();await Promise.resolve();await Promise.resolve();"
                   "await Promise.resolve();seen=pulls;c.enqueue(7);c.close();return [seen,"
                   "(await p).value].join()}check().then(function(v){document.title=v},"
                   "function(e){document.title=String(e)})</script>"),
            "1,7");
        oks("a failed pipe aborts its writer and releases both locks",
            titled("<script>async function check(){var s=new ReadableStream({start:function(c){c.error('fail')}}),msg='',"
                   "w=new WritableStream({abort:function(reason){msg=reason}}),e;try{await s.pipeTo(w)}catch(x){e=x}return [msg,e,"
                   "s.locked,w.locked].join()}check().then(function(v){document.title=v},"
                   "function(e){document.title=String(e)})</script>"),
            "fail,fail,false,false");
        oks("failed transforms reject readers waiting in a Response",
            titled("<script>async function check(){var a=[];for(var op of ['start','transform','flush']){var tr={};"
                   "tr[op]=function(){if(op==='transform')throw op;return Promise.reject(op)};"
                   "var source=new Blob(['test']).stream(),out=source.pipeThrough(new TransformStream(tr));"
                   "try{await new Response(out).text()}catch(e){a.push(e)}}return a.join()}check().then(function(v){"
                   "document.title=v},function(e){document.title=String(e)})</script>"),
            "start,transform,flush");
        oks("a compressed Wasm module can be decompressed and instantiated through a Response",
            titled("<script>async function check(){var bytes=new Uint8Array([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,"
                   "7,5,1,1,102,0,0,10,6,1,4,0,65,42,11]);var packed=new Blob([bytes]).stream().pipeThrough("
                   "new CompressionStream('gzip'));var data=packed.pipeThrough(new DecompressionStream('gzip'));"
                   "var r=new Response(data,{headers:{'Content-Type':'application/wasm'}});"
                   "var w=await WebAssembly.instantiateStreaming(r);return w.instance.exports.f()}check().then(function(v){"
                   "document.title=v},function(e){document.title=String(e)})</script>"),
            "42");
        oks("a failed stream sink cancels the source and releases both locks",
            titled("<script>async function check(){var msg='',s=new ReadableStream({start:function(c){c.enqueue(1)},"
                   "cancel:function(v){msg=v}}),w=new WritableStream({write:function(){throw 'stop'}}),e;"
                   "try{await s.pipeTo(w)}catch(x){e=x}return [msg,e,s.locked,"
                   "w.locked].join()}check().then(function(v){document.title=v},function(e){document.title=String(e)})</script>"),
            "stop,stop,false,false");
        oks("a JSON Response can be consumed from a delayed byte source",
            titled("<script>async function check(){var obj=await new Response(new Blob([JSON.stringify({n:17})]).stream()).json();"
                   "return obj.n}check().then(function(v){document.title=v},function(e){document.title=String(e)})</script>"),
            "17");

        oks("a cancelled response is consumed, empty bodies differ from missing bodies and text decodes UTF-8",
            titled("<script>var a=new Response(null,{status:204}),b=new Response(''),c=new Response('cancel'),"
                   "t=new Response(new Uint8Array([239,187,191,65,255])),out=[a.body===null,b.body!==null];"
                   "try{new Request('/bad',{body:'data'})}catch(e){out.push(e.name)}"
                   "try{new Response('',{status:204})}catch(e){out.push(e.name)}"
                   "Promise.all([a.text(),b.text(),c.body.cancel(),t.text()]).then(function(v){"
                   "out.push(a.bodyUsed,b.bodyUsed,c.bodyUsed,v[3]);document.title=out.join(' ')})</script>"),
            "true true TypeError TypeError false true true A\xef\xbf\xbd");

        load("<body><p id=x></p><script>"
             "var p=performance,out=[],q=new Request('/raw',{method:'POST',body:new Uint8Array([0,255,65])});"
             "p.setResourceTimingBufferSize(1);p.mark('here');"
             "var po=new PerformanceObserver(function(){});po.observe({type:'resource'});"
             "fetch(q).then(function(r){var e=p.getEntriesByType('resource')[0];"
             "out.push(q.bodyUsed,e instanceof PerformanceResourceTiming,e.initiatorType,e.name,e.decodedBodySize,"
             "e.responseStatus,e.fetchStart===e.startTime,e.responseEnd>=e.fetchStart,e.toJSON().initiatorType);"
             "var x=new XMLHttpRequest();x.open('GET','https://other.test/res');x.onload=function(){"
             "var a=po.takeRecords(),b=a[a.length-1];out.push(b.initiatorType,b.decodedBodySize,b.responseStatus,"
             "p.getEntriesByType('resource').length);p.clearResourceTimings();"
             "out.push(p.getEntriesByType('resource').length,p.getEntriesByType('mark').length);"
             "document.getElementById('x').textContent=out.join(' ')};x.send()})</script>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_requests();
        oks("fetch transfers the bytes of the request, including NUL", asked_bytes, "0,255,65");
        jsdom_requests();
        oks("resource entries are bounded, observed and hide other origins' sizes and status",
            content_of(dom_by_id(&page, "x")),
            "true true fetch https://site.test/raw 2 200 true true fetch xmlhttprequest 0 0 1 0 1");

        oks("Headers keep names in lower case and join a name given twice",
            titled("<script>var h = new Headers({ 'X-One': 'a' }); h.append('x-one', 'b'); h.set('Accept', 'text/html');"
                   "var keys = []; for (var e of h) keys.push(e[0] + '=' + e[1]);"
                   "var r = new Request('/r', { method: 'post', headers: h });"
                   "var s = new Response('hi', { status: 201 });"
                   "document.title = [h.get('X-ONE'), h.has('accept'), keys.join(','), r.method, r.url,"
                   " r.headers.get('accept'), s.status, s.ok].join(' ');</script>"),
            "a, b true accept=text/html,x-one=a, b POST https://site.test/r text/html 201 true");

        load("<body><p id=x>none</p><script>"
             "var q = new XMLHttpRequest(); q.open('GET', '/api/json'); q.responseType = 'json';"
             "q.setRequestHeader('X-Test', '1');"
             "q.onload = function(){ document.getElementById('x').textContent ="
             " [q.status, q.readyState, q.response.n, q.getResponseHeader('content-type'), q.responseURL].join(' '); };"
             "q.send();</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_requests();
        oks("XMLHttpRequest gives its reply as the kind asked for, with its type and address",
            content_of(dom_by_id(&page, "x")), "200 4 7 application/json https://site.test/api/json");

        /* Every state the answer passes through is told, with what each
           handler settled run before the next: Disney's player (National
           Geographic's page waits for it) makes its response at state 2 and
           sets onload there, and waited for ever when this went from 1
           straight to 4. */
        load("<body><p id=x>none</p><script>"
             "var q = new XMLHttpRequest(), seen = [], got = '';"
             "q.onloadstart = function(){ seen.push('start'); };"
             "q.onreadystatechange = function(){ seen.push(q.readyState);"
             " if (q.readyState === 2) { seen.push(q.status + ' ' + q.statusText + ' [' + q.responseText + ']');"
             "  Promise.resolve().then(function(){ seen.push('then'); });"
             "  q.onload = function(e){ got = [q.responseText, e.loaded, e.lengthComputable].join(' '); }; } };"
             "q.onprogress = function(e){ seen.push('progress ' + e.loaded); };"
             "q.onloadend = function(){ document.getElementById('x').textContent = seen.join(',') + ' / ' + got; };"
             "q.open('GET', '/text'); q.send();</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_requests();
        oks("XMLHttpRequest tells each state its answer passes through, its status there from the second",
            content_of(dom_by_id(&page, "x")), "1,start,2,200 OK [],then,3,progress 2,4 / ok 2 true");
        load("<body><p id=x>none</p><script>"
             "var q = new XMLHttpRequest(), seen = [];"
             "q.onreadystatechange = function(){ seen.push(q.readyState); if (q.readyState === 2) q.abort(); };"
             "q.onabort = function(){ seen.push('abort'); }; q.onload = function(){ seen.push('load'); };"
             "q.onloadend = function(){ seen.push('end ' + q.readyState); Promise.resolve().then(function(){"
             " document.getElementById('x').textContent = seen.join(',') + ' ' + q.readyState; }); };"
             "q.open('GET', '/text'); q.send();</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_requests();
        oks("and one aborted there ends there", content_of(dom_by_id(&page, "x")), "1,2,4,abort,end 4 0");

        oks("combined cancellation follows the first real abort and cancels a queued fetch",
            titled("<script>var a=new AbortController(),b=new AbortController(),heard=0,out=[];"
                   "var s=AbortSignal.any([a.signal,b.signal,b.signal]);"
                   "s.addEventListener('abort',function(){heard++});"
                   "b.signal.dispatchEvent(new Event('abort'));out.push(s.aborted);"
                   "fetch('/skip',{signal:s}).catch(function(e){out.push(e);document.title=out.join(' ')});"
                   "b.abort('stop');a.abort('later');out.push(s.aborted,s.reason,heard,"
                   "AbortSignal.any([a.signal,b.signal]).reason,AbortSignal.any([]).aborted);"
                   "try{AbortSignal.any([a.signal,{}])}catch(e){out.push(e.name)}</script>"),
            "false true stop 1 later false TypeError stop");
        oks("an AbortSignal of its own says it was aborted, and why",
            titled("<script>var s = AbortSignal.abort(); var heard = 0;"
                   "var ac = new AbortController(); ac.signal.addEventListener('abort', function(){ heard++; });"
                   "ac.abort('stop'); ac.abort('again');"
                   "document.title = [s.aborted, s.reason.name, ac.signal.reason, heard].join(' ');</script>"),
            "true AbortError stop 1");
        jsdom_request_with(0);
        jsdom_at("");
    }

    /* --- a script the machine has no room for -------------------------------------
     *
     * Running one costs many times its size, and a machine without the
     * memory ended the browser; now it is not run, and the page says so. */
    {
        jsdom_memory_with(little_memory);
        char err[128];
        load("<body><p id=out>no</p><script>document.getElementById('out').textContent = 'ran';</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("a script is not run on a machine without the memory for it", content_of(dom_by_id(&page, "out")), "no");
        oks("and the page says why", err, "a script too large for this machine's memory was not run");
        jsdom_memory_with(much_memory);
        oks("while one with the memory runs it",
            titled("<script>document.title = 'ran';</script>"), "ran");
        jsdom_memory_with(0);
    }

    /* --- comments -------------------------------------------------------------------
     *
     * A comment in the page was thrown away as it was read, so a script that
     * found its place by one found nothing: React's streamed pages move each
     * late part in beside the comment in front of its placeholder, and Yahoo's
     * stopped at "cannot set data of null". What follows does what those do,
     * written here. */
    {
        oks("a comment in the page is a node a script can find",
            titled("<body><p id=a>x</p><!--hello--><p id=b>y</p><script>"
                   "var c = document.getElementById('b').previousSibling;"
                   "document.title = [c.nodeType, c.nodeName, c.data].join(' ');</script></body>"),
            "8 #comment hello");
        oks("and its words can be changed, and it goes into markup and comes back out",
            titled("<body><div id=d>a<!--x-->b</div><script>var d = document.getElementById('d');"
                   "d.childNodes[1].data = 'y'; var before = d.innerHTML; d.innerHTML = 'p<!--q-->r';"
                   "document.title = before + ' ' + d.childNodes.length + ' ' + d.innerHTML;</script></body>"),
            "a<!--y-->b 3 p<!--q-->r");
        oks("a late part moved in where its comment says, as a streamed page does",
            titled("<body><div id=w><!--$?--><template id=B0></template><p>loading</p><!--/$--></div>"
                   "<div hidden id=S0><p>arrived</p></div><script>"
                   "var t = document.getElementById('B0'), s = document.getElementById('S0');"
                   "var mark = t.previousSibling; mark.data = '$';"
                   "var n = t, up = n.parentNode;"
                   "while (n && !(n.nodeType == 8 && n.data == '/$')) { var nx = n.nextSibling; up.removeChild(n); n = nx; }"
                   "while (s.firstChild) up.insertBefore(s.firstChild, n);"
                   "s.parentNode.removeChild(s);"
                   "document.title = document.getElementById('w').textContent;</script></body>"),
            "arrived");

        /* A template's children are its content from the start: until its
           content was first read they were children, and a walk of the page
           went into them. */
        oks("a template has no children, only content, from the start",
            titled("<body><template id=t><p id=in>x</p></template><script>var t = document.getElementById('t');"
                   "document.title = [t.firstElementChild, t.childNodes.length, t.content.firstElementChild.id,"
                   " document.getElementById('in'), t.innerHTML].join(' ');</script></body>"),
            " 0 in  <p id=\"in\">x</p>");

        /* Markup set into a script is its code, as the standard reads it
           there; Next.js sets the scripts it makes this way, and a `<` in the
           code began a tag. In a textarea only the entities are read. */
        oks("markup set into a script is its code, and it runs whole",
            titled("<head></head><body><script>var s = document.createElement('script');"
                   "s.innerHTML = 'document.title = (1 < 2) + \" \" + \"a<b>c\".length;';"
                   "document.head.appendChild(s);</script></body>"),
            "true 5");
        oks("and into a style sheet or a textarea it is text",
            titled("<body><style id=st></style><textarea id=ta></textarea><script>"
                   "var st = document.getElementById('st'), ta = document.getElementById('ta');"
                   "st.innerHTML = 'p > b { color: red }'; ta.innerHTML = 'a &amp; <b>';"
                   "document.title = st.textContent + ' | ' + ta.value + ' ' + ta.childNodes.length;</script></body>"),
            "p > b { color: red } | a & <b> 1");

        /* The first DOM_COMMENT_MAX bytes of a long one, and none at all once
           the document is nearly full: the nodes left go to what is drawn. */
        static char big[6000];
        int n = 0;
        for (const char *h = "<body><div id=d><!--"; *h; h++) big[n++] = *h;
        for (int i = 0; i < 5000; i++) big[n++] = 'c';
        for (const char *h = "--></div></body>"; *h; h++) big[n++] = *h;
        big[n] = 0;
        load(big);
        int d0 = dom_by_id(&page, "d"), c0 = d0 >= 0 ? page.nodes[d0].first : -1, kept = 0;
        if (c0 >= 0 && page.nodes[c0].kind == DN_COMMENT)
            while (page.arena[page.nodes[c0].text + kept]) kept++;
        ok("a long comment keeps its first four kilobytes", kept == DOM_COMMENT_MAX);

        static char many[DOM_NODES * 8];
        n = 0;
        for (int i = 0; i < DOM_NODES - 900; i++)
            for (const char *h = "<i></i>"; *h; h++) many[n++] = *h;
        for (const char *h = "<!--late--><p id=end></p>"; *h; h++) many[n++] = *h;
        many[n] = 0;
        load(many);
        int comments = 0;
        for (int i = 0; i < page.count; i++) if (page.nodes[i].kind == DN_COMMENT) comments++;
        ok("and none once the document is nearly full, and what follows is still read",
           comments == 0 && dom_by_id(&page, "end") >= 0);
    }
    {
        /* A document given a larger arena reads what one of its own cuts off:
           Netflix's page is 3.2 MB, nearly all of it one script, and the 3 MB
           every document had stopped that script in the middle of a string. */
        int want = 3500 * 1024;
        char *big = (char *)malloc((u64)want + 64);
        char *room = (char *)malloc(8u * 1024 * 1024);
        int n = 0;
        if (big && room) {
            for (const char *h = "<body><script>"; *h; h++) big[n++] = *h;
            while (n < want) { big[n++] = 'x'; big[n++] = ';'; }
            for (const char *h = "</script><p id=end>end</p></body>"; *h; h++) big[n++] = *h;
            big[n] = 0;
            load(big);
            int cut = page.overflowed;
            dom_use_arena(&page, room, 8 * 1024 * 1024);
            load(big);
            int s = -1;
            for (int i = 0; i < page.count && s < 0; i++)
                if (page.nodes[i].kind == DN_ELEMENT && page.nodes[i].tag == T_SCRIPT) s = i;
            int t = s >= 0 ? page.nodes[s].first : -1, len = 0;
            if (t >= 0) while (page.arena[page.nodes[t].text + len]) len++;
            ok("a document's own arena stops at 3 MB, and one given a larger arena reads a 3.5 MB script whole",
               cut && !page.overflowed && len == want - 14 && dom_by_id(&page, "end") >= 0);
            dom_use_arena(&page, 0, 0);
        }
        free(big);
        free(room);
    }

    /* --- modules ----------------------------------------------------------------------
     *
     * GitHub, MDN, Reddit, Cloudflare and BBC Sport ran none of their scripts:
     * they are modules, and there were none. */
    {
        jsdom_fetch_with(fake_modules);
        jsdom_at("https://site.test/page");
        oks("a module imports a default, names, renamed names and the namespace",
            titled("<body><script type=module>import d, { a, b as c } from './m.js'; import * as ns from './m.js';"
                   "document.title = [d, a, c, ns.a, Object.keys(ns).sort().join('')].join(' ');</script></body>"),
            "D 1 2 1 abdefault");
        /* X's app is past 300 modules, and its imports past the 256th were
           refused as names that could not be resolved. */
        oks("a page's modules may be more than 256 (one importing 300 others)",
            titled("<body><script type=module>import s from './many.js'; document.title = 'many ' + s;</script></body>"),
            "many 44850");
        /* A module an import() fetches while the script runs: the wait is the
           network's, and the run's clock leaves it out. Counted, the modules
           videojs.com's player imports took the ten seconds. Here the fetch
           takes two seconds and a run may take 0.8, and the script goes on long
           enough after it for the clock to be looked at (and no longer, for a
           guest whose clock runs slow). */
        {
            load("<body><script type=module>const m = await import('https://site.test/slow.js');"
                 " let k = 0; for (let i = 0; i < 40000; i++) k += i & 1;"
                 " document.title = 'imported ' + m.x + ' ' + k;</script></body>");
            script_time_cap = 80;
            char err[128];
            run_scripts(&page, err, (int)sizeof(err), 0);
            pump_until(1000, 300);
            script_time_cap = -1;
            oks("a module fetched while a script runs is not counted against the script's time",
                err[0] ? err : page.title >= 0 ? page.arena + page.title : "", "imported came 20000");
        }
        oks("a binding is live: what the exporter changes, the importer sees",
            titled("<body><script type=module>import { n, bump } from './live.js'; var before = n; bump();"
                   "document.title = before + ' ' + n;</script></body>"),
            "1 2");
        oks("names are passed on with export * and export from",
            titled("<body><script type=module>import { a, z, b } from './re.js';"
                   "document.title = [a, z, b].join(' ');</script></body>"),
            "1 1 2");
        oks("import.meta knows the module's address and resolves against it",
            titled("<body><script type=module>import { url, next } from './meta.js';"
                   "document.title = url + ' ' + next + ' ' + import.meta.url;</script></body>"),
            "https://site.test/meta.js https://site.test/m.js https://site.test/page");
        oks("import() gives a promise of the namespace",
            titled("<body><script type=module>import('./m.js').then(function (ns) { document.title = ns.a + ns.default; });</script></body>"),
            "1D");
        oks("a module runs after what it imports and after the classic scripts, and nomodule does not run",
            titled("<body><script>document.title = 'classic';</script><script nomodule>document.title += ' old';</script>"
                   "<script type=module>import './order.js'; document.title = document.title + ' ' + window.order;</script></body>"),
            "classic 21");
        oks("an address of any length comes back whole from src and href",
            titled("<body><script>var s = document.createElement('script'); s.src = 'data:text/javascript,' + 'x'.repeat(5000);"
                   "var a = document.createElement('a'); a.href = '/?' + 'q'.repeat(3000);"
                   "document.title = [s.src.length, s.src.slice(-3), a.href.length, a.href.slice(0, 20)].join(' ');</script></body>"),
            "5021 xxx 3019 https://site.test/?q");
        oks("and HTMLScriptElement.supports says so",
            titled("<body><script>document.title = ['classic', 'module', 'importmap', 'speculationrules']"
                   ".map(function (k) { return HTMLScriptElement.supports(k); }).join(' ');</script></body>"),
            "true true true false");
        oks("a bare name is found through the import map, and this is undefined at the top",
            titled("<head><script type=importmap>{\"imports\": {\"lib\": \"./m.js\", \"pre/\": \"./dir/\"}}</script></head>"
                   "<body><script type=module>import { a } from 'lib'; import x from 'pre/x.js';"
                   "document.title = a + x + ' ' + (typeof this);</script></body>"),
            "1X undefined");
        oks("a module may await at its top level",
            titled("<body><script type=module>document.title = 'a'; await Promise.resolve(); document.title += 'b';</script></body>"),
            "ab");
        oks("and one that imports a module that awaits runs when that module has finished",
            titled("<body><script type=module>import { v } from './tla.js'; import { seen } from './tlauser.js';"
                   "document.title = v + ' ' + seen;</script></body>"),
            "2 2");
        oks("and import() of one settles when it has finished",
            titled("<body><script>import('./tla2.js').then(function (ns) { document.title = ns.v; });</script></body>"),
            "late");
        oks("a module may come from a data: address, escaped or in base64, and from a blob:",
            titled("<body><script type=module>import { q } from 'data:text/javascript,export%20const%20q%20=%207;';"
                   "import b from 'data:text/javascript;base64,ZXhwb3J0IGRlZmF1bHQgJ0I2NCc7';"
                   "var u = URL.createObjectURL(new Blob(['export const w = 9;'], { type: 'text/javascript' }));"
                   "import(u).then(function (ns) { document.title = [q, b, ns.w].join(' '); });</script></body>"),
            "7 B64 9");
        /* Longer than any address buffer: a data: address is never copied. */
        static char longsrc[2600];
        {
            int w = 0;
            const char *head = "<body><script type=module src=\"data:text/javascript,/*";
            for (const char *q = head; *q; q++) longsrc[w++] = *q;
            for (int k = 0; k < 1500; k++) longsrc[w++] = 'x';
            const char *tail = "*/document.title='from data'\"></script></body>";
            for (const char *q = tail; *q; q++) longsrc[w++] = *q;
            longsrc[w] = 0;
        }
        oks("and a module script's src may be one, however long", titled(longsrc), "from data");
        const char *late = titled("<body><script type=module>import './tlabad.js'; document.title = 'ran';</script></body>");
        ok("and one that throws after it awaited says what, and what imports it does not run",
           strncmp(late, "Error: late", 11) == 0);
        /* A timer is what makes them wait: the jobs an await leaves are run
           before the script's run is over. */
        char merr[128];
        load("<body><script type=module>import './tla3user.js'; document.title = 'after ' + window.seen3;</script></body>");
        run_scripts(&page, merr, (int)sizeof(merr), 0);
        int early = page.title < 0;
        pump_until(1, 2000);
        ok("one that awaits a timer holds back what imports it until the timer has run",
           early && page.title >= 0 && w_same(page.arena + page.title, "after late"));
        load("<body><script>import('./tla3.js').then(function (ns) { document.title = 'got ' + ns.v; });</script></body>");
        run_scripts(&page, merr, (int)sizeof(merr), 0);
        early = page.title < 0;
        pump_until(1, 2000);
        ok("and import() of it settles then", early && page.title >= 0 && w_same(page.arena + page.title, "got late"));
        load("<body><script type=module>import './tlabad3.js'; document.title = 'ran';</script></body>");
        run_scripts(&page, merr, (int)sizeof(merr), 0);
        pump_until(1, 2000);
        ok("and one that throws after the timer says what, and what imports it does not run",
           page.title < 0 && strncmp(jd_err, "Error: later", 12) == 0);
        load("<body><script type=module>import { a } from './missing.js'; document.title = 'ran';</script></body>");
        run_scripts(&page, merr, (int)sizeof(merr), 0);
        ok("and one whose import would not come does not run, and says why",
           (page.title < 0 || !w_same(page.arena + page.title, "ran"))
           && strncmp(merr, "a module would not come", 23) == 0);
        load("<body><script type=module>import './throws.js'; document.title = 'ran';</script></body>");
        run_scripts(&page, merr, (int)sizeof(merr), 0);
        ok("and one whose import threw as it ran does not run, and says what",
           (page.title < 0 || !w_same(page.arena + page.title, "ran")) && strncmp(merr, "Error: boom", 11) == 0);
        load("<body><script type=module>import { a } from 'nowhere';</script></body>");
        run_scripts(&page, merr, (int)sizeof(merr), 0);
        ok("and a bare name no import map gives is said to be one",
           strncmp(merr, "a module name this cannot resolve: nowhere", 42) == 0);
        jsdom_at("");
        jsdom_fetch_with(fake_script);
    }

    /* --- what a page's scripts may have ---------------------------------------------
     *
     * 24 megabytes whatever the machine had, which is where big sites' scripts
     * stopped. A quarter of what is free now, between 24 and 384. The page
     * keeps 30 megabytes of strings, which the collector cannot give back
     * (jsgc.h): it made as much again that it can, and did not count. */
    {
        static const char *big =
            "<script>var s = []; for (var i = 0; i < 300; i++) s.push('ab'.repeat(50000) + i);"
            "document.title = 'made ' + s.length;</script>";
        jsdom_memory_with(much_memory);
        oks("a page's scripts may have more than 24 megabytes on a machine with the memory",
            titled(big), "made 300");
        ok("a quarter of what is free", jd_J.mem_cap == 128u * 1024 * 1024);
        /* More than 128 on a machine with plenty to spare: Tumblr's scripts
           hold 205. Only the cap is read, since a check that filled it would
           need the memory, and the gate's machines have 256 megabytes. */
        jsdom_memory_with(plenty_memory);
        titled("<script>document.title = 'x';</script>");
        ok("and up to 384 on a machine with plenty to spare", jd_J.mem_cap == 384u * 1024 * 1024);
        jsdom_memory_with(some_memory);
        titled("<script>document.title = 'x';</script>");
        ok("and a quarter it is, below that", jd_J.mem_cap == 50u * 1024 * 1024);
        /* In the browser's order: it says what is free after the page has
           opened, and the first page kept 24 megabytes. */
        jsdom_memory_with(0);
        load("<body><script>document.title = 'x';</script></body>");
        if (jsdom_open(&page, &qsheet)) {
            jsdom_memory_with(much_memory);
            char e2[64];
            jsdom_scripts(e2, (int)sizeof(e2));
            jsdom_loaded();
        }
        ok("and it is what is free when the scripts start, told after the page opened",
           jd_J.mem_cap == 128u * 1024 * 1024);
        jsdom_memory_with(a_little_more);
        static const char too_much[] = "this script asked for more memory than a page is allowed";
        const char *stopped = titled(big);
        ok("but no more than 24 on a machine with little to spare",
           strncmp(stopped, too_much, (int)sizeof too_much - 1) == 0);
        jsdom_memory_with(0);
    }

    /* --- storage --------------------------------------------------------------------
     *
     * Strings by name for the page's origin, kept in the browser's memory
     * across pages for as long as it runs. MDN stopped on localStorage. */
    {
        jsdom_at("https://site.test/one");
        oks("localStorage keeps strings by name, and they are strings",
            titled("<script>localStorage.clear(); localStorage.setItem('n', 5); localStorage.theme = 'dark';"
                   "sessionStorage.setItem('n', 'other');"
                   "document.title = [typeof localStorage.getItem('n'), localStorage.getItem('n'), localStorage.theme,"
                   " localStorage.length, localStorage.key(1), localStorage.getItem('none'), sessionStorage.getItem('n'),"
                   " typeof localStorage.getItem, localStorage instanceof Storage].join(' ');</script>"),
            "string 5 dark 2 theme  other function true");
        /* A page later, the world long gone: what it kept is still there. */
        jsdom_at("https://site.test/two");
        oks("and what a page kept is there for the next page of the same site",
            titled("<script>document.title = localStorage.getItem('theme') + ' ' + localStorage.length;</script>"),
            "dark 2");
        jsdom_at("https://elsewhere.test/");
        oks("but not for another site's",
            titled("<script>document.title = localStorage.getItem('theme') + ' ' + localStorage.length;</script>"),
            "null 0");
        oks("and a site may keep a megabyte and is told when it tries to keep more",
            titled("<script>var big = new Array(300001).join('x'), r = 'kept';"
                   "try { for (var i = 0; i < 5; i++) localStorage.setItem('k' + i, big); }"
                   " catch (e) { r = e.name + ' at ' + i; }"
                   "localStorage.clear(); document.title = r + ' ' + localStorage.length;</script>"),
            "QuotaExceededError at 3 0");
        jsdom_at("https://site.test/three");
        titled("<script>localStorage.removeItem('n'); localStorage.clear();</script>");
        jsdom_at("");
    }

    /* --- watching the page --------------------------------------------------------
     *
     * MutationObserver hears of each change once the script that made it has
     * finished; IntersectionObserver reports what the layout drew as in view,
     * once, on the next pass; ResizeObserver reports sizes, and again when a
     * layout changes one. */
    oks("a MutationObserver hears of each change once the script has finished, with the old values",
        titled("<body><div id=d class=a><span id=s>t</span></div><script>"
               "var log = [], d = document.getElementById('d');"
               "var mo = new MutationObserver(function(recs, o){"
               " recs.forEach(function(r){ log.push([r.type, r.target.id || r.target.nodeName,"
               "  r.addedNodes.length, r.removedNodes.length, r.attributeName, r.oldValue].join(':')); });"
               " document.title = log.join(' ') + ' ' + (o === mo) + ' ' + early; });"
               "mo.observe(d, { childList: true, attributes: true, attributeOldValue: true, subtree: true,"
               " characterDataOldValue: true });"
               "d.className = 'b';"
               "d.appendChild(document.createElement('p'));"
               "document.getElementById('s').firstChild.data = 'u';"
               "d.removeChild(document.getElementById('s'));"
               "var early = log.length;</script></body>"),
        "attributes:d:0:0:class:a childList:d:1:0:: characterData:#text:0:0::t childList:d:0:1:: true 0");
    oks("and only what it asked for: a filter, records taken, and nothing after disconnect",
        titled("<body><div id=d></div><script>"
               "var d = document.getElementById('d'), heard = 0;"
               "var mo = new MutationObserver(function(){ heard++; });"
               "mo.observe(d, { attributeFilter: ['title'] });"
               "d.setAttribute('class', 'x'); d.setAttribute('title', 'y'); d.appendChild(document.createElement('i'));"
               "var taken = mo.takeRecords();"
               "d.setAttribute('title', 'z'); mo.disconnect(); d.setAttribute('title', 'w');"
               "var bad = 'none'; try { mo.observe(d, {}); } catch (e) { bad = e.name; }"
               "</script><script>"
               "document.title = [taken.length, taken[0].attributeName, String(taken[0].oldValue), heard, bad].join(' ');"
               "</script></body>"),
        "1 title null 0 TypeError");
    {
        jsdom_boxes_with(fake_box);
        jsdom_view(800, 600, 0);
        load("<body><div id=a></div><div id=b></div><script>"
             "var seen = [];"
             "var io = new IntersectionObserver(function(es){"
             " es.forEach(function(e){ seen.push(e.target.id + ' ' + e.isIntersecting + ' ' + e.intersectionRatio"
             "  + ' ' + e.boundingClientRect.top + ' ' + e.boundingClientRect.width); });"
             " document.title = seen.join(', '); });"
             "io.observe(document.getElementById('a')); io.observe(document.getElementById('b'));"
             "document.title = 'waiting ' + seen.length;</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("an IntersectionObserver says nothing while the script runs",
            page.title >= 0 ? page.arena + page.title : "", "waiting 0");
        pump_until(1, 1000);
        oks("and on the next pass reports what the layout drew as in view, where it drew it",
            page.title >= 0 ? page.arena + page.title : "", "a true 1 100 50, b true 1 100 50");
        pump_until(1, 300);
        oks("once", page.title >= 0 ? page.arena + page.title : "", "a true 1 100 50, b true 1 100 50");

        jsdom_view(800, 600, 121);
        pump_until(1, 1000);
        oks("scrolling past a target reports it outside the viewport",
            page.title >= 0 ? page.arena + page.title : "",
            "a true 1 100 50, b true 1 100 50, a false 0 -21 50, b false 0 -21 50");
        jsdom_view(800, 600, 110);
        load("<body><div id=a></div><script>var seen=[], a=document.getElementById('a');"
             "var io=new IntersectionObserver(function(es){es.forEach(function(e){"
             "seen.push(e.intersectionRect.height+':'+e.intersectionRatio);});"
             "document.title=seen.join(' ');},{threshold:0.75});io.observe(a);io.observe(a);</script></body>");
        run_scripts(&page, err, sizeof(err), 0);
        pump_until(1, 1000);
        oks("repeated observe reports one clipped rectangle", page.title >= 0 ? page.arena + page.title : "", "10:0.5");
        jsdom_view(800, 600, 0);
        pump_until(1, 1000);
        oks("crossing a visibility threshold reports the new area",
            page.title >= 0 ? page.arena + page.title : "", "10:0.5 20:1");
        const char *stop = "io.unobserve(a)";
        js_run(&jd_J, stop, (u32)strlen(stop));
        ok("unobserve releases the last target", jd_iobservers && !js_is_obj(jd_iobservers->items[0]));

        jsdom_view(800, 600, 125);
        load("<body><div id=host></div><script>var h=document.getElementById('host');"
             "var s=h.attachShadow({mode:'open'}), item=document.createElement('span');"
             "s.appendChild(item);new IntersectionObserver(function(es){"
             "document.title=String(es[0].intersectionRect.height);},{rootMargin:'10px'}).observe(item);</script></body>");
        run_scripts(&page, err, sizeof(err), 0);
        pump_until(1, 1000);
        oks("a shadow child intersects the expanded viewport through its host",
            page.title >= 0 ? page.arena + page.title : "", "5");
        jsdom_view(800, 600, 0);

        /* Inside its padding and borders: 50 by 20 less 4 and 1 each side
           across, 2 each side down. */
        jsdom_styles_with(padded_style);
        load("<body><div id=a></div><script>"
             "var n = 0;"
             "new ResizeObserver(function(es){ n++; var e = es[0];"
             " document.title = [n, e.contentRect.left, e.contentRect.width, e.contentRect.height,"
             "  e.borderBoxSize[0].inlineSize].join(' ');"
             "}).observe(document.getElementById('a'));</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1, 1000);
        oks("a ResizeObserver reports the size the layout gave, inside the padding, on the next pass",
            page.title >= 0 ? page.arena + page.title : "", "1 4 40 16 50");
        jsdom_laid_out();
        pump_until(1, 1000);
        oks("and not again while it stays that size", page.title >= 0 ? page.arena + page.title : "", "1 4 40 16 50");
        box_w = 70;
        jsdom_laid_out();
        oks("but again when a layout changes it, on the pass after the layout",
            page.title >= 0 ? page.arena + page.title : "", "1 4 40 16 50");
        pump_until(1, 1000);
        box_w = 50;
        oks("which says the new size", page.title >= 0 ? page.arena + page.title : "", "2 4 60 16 70");
        jsdom_styles_with(0);
        jsdom_boxes_with(0);
        jsdom_view(0, 0, 0);
    }

    /* --- crypto ----------------------------------------------------------------------
     *
     * From the kernel's generator (SYS_RANDOM), and nothing at all without
     * it. The Verge stopped on crypto.randomUUID. */
    {
        jsdom_at("https://site.test/");
        oks("crypto.getRandomValues fills the array it is given, and never the same twice",
            titled("<script>var a = new Uint8Array(64), b = new Uint32Array(16);"
                   "var r = crypto.getRandomValues(a); crypto.getRandomValues(b);"
                   "var zero = true, same = true, b8 = new Uint8Array(b.buffer);"
                   "for (var i = 0; i < 64; i++) { if (a[i]) zero = false; if (b8[i] !== a[i]) same = false; }"
                   "document.title = [r === a, zero, same, typeof crypto.subtle, crypto instanceof Crypto].join(' ');"
                   "</script>"),
            "true false false object true");
        oks("and refuses what the standard refuses",
            titled("<script>var e1 = '', e2 = '';"
                   "try { crypto.getRandomValues(new Float64Array(2)); } catch (e) { e1 = e.name; }"
                   "try { crypto.getRandomValues(new Uint8Array(65537)); } catch (e) { e2 = e.name; }"
                   "document.title = [e1, e2, crypto.getRandomValues(new Uint8Array(65536)).length].join(' ');"
                   "</script>"),
            "TypeMismatchError QuotaExceededError 65536");
        oks("crypto.randomUUID is a random UUID, on a page that came encrypted",
            titled("<script>var u = crypto.randomUUID(), v = crypto.randomUUID();"
                   "document.title = [/^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/.test(u),"
                   " u !== v, u.length].join(' ');</script>"),
            "true true 36");
        jsdom_at("http://site.test/");
        oks("and not on one that did not",
            titled("<script>document.title = typeof crypto.randomUUID + ' ' + typeof crypto.getRandomValues;</script>"),
            "undefined function");
        jsdom_random_with(no_random);
        oks("with no source of randomness it says so, and gives nothing",
            titled("<script>var a = new Uint8Array(4), n = 'none';"
                   "try { crypto.getRandomValues(a); } catch (e) { n = e.name; }"
                   "document.title = n + ' ' + a.join(',');</script>"),
            "OperationError 0,0,0,0");
        jsdom_random_with(0);
        jsdom_at("");
    }

    /* --- documents that are not the page ----------------------------------------------
     *
     * jQuery makes one with document.implementation.createHTMLDocument before
     * it will load at all, and Ars Technica, CSS-Tricks and Microsoft stopped
     * there; DOMParser reads a fetched page into one. */
    {
        jsdom_at("https://site.test/page");
        oks("createHTMLDocument makes a document of its own, as jQuery asks for one",
            titled("<body><script>var d = document.implementation.createHTMLDocument('made');"
                   "d.body.innerHTML = '<form></form><form></form>';"
                   "var base = d.createElement('base'); base.href = document.location.href; d.head.appendChild(base);"
                   "document.title = [d.body.childNodes.length, d.nodeType, d instanceof Document, d.nodeName,"
                   " d.documentElement.nodeName, d.title, d.head.lastChild.nodeName, d.body.parentNode.parentNode === d,"
                   " d.body.firstChild.ownerDocument === d, document.forms.length, d.forms.length,"
                   " document.implementation.hasFeature('anything', '1.0')].join(' ');</script></body>"),
            "2 9 true #document HTML made BASE true true 0 2 true");
        oks("DOMParser reads a whole page into one, with its head, body and title, and runs none of it",
            titled("<body><script>var p = new DOMParser().parseFromString('<!doctype html><html lang=fr><head>"
                   "<title> A  page </title><meta name=x content=y></head><body><p id=q>hi"
                   "<script>window.ran = 1<\\/script></p></body></html>', 'text/html');"
                   "document.title = [p.title, p.documentElement.lang, p.head.children.length, p.body.children.length,"
                   " p.querySelector('meta').getAttribute('content'), p.getElementById('q').firstChild.data,"
                   " typeof window.ran, document.getElementById('q'), p.URL].join('|');</script></body>"),
            "A page|fr|2|1|y|hi|undefined||https://site.test/page");
        oks("and markup with no head or body goes where a page's would",
            titled("<body><script>var s = new DOMParser().parseFromString('<title>t</title><p>x</p>', 'text/html');"
                   "document.title = [s.title, s.head.children.length, s.body.innerHTML, s.documentElement.children.length].join('|');"
                   "</script></body>"),
            "t|1|<p>x</p>|2");
        oks("a document of its own has no window, and what is written to it does not reach the page",
            titled("<body><script>var d = document.implementation.createHTMLDocument();"
                   "d.write('<p id=w>written</p>');"
                   "document.title = [d.defaultView, d.readyState, d.hasFocus(), d.cookie === '', d.currentScript,"
                   " d.URL, document.getElementById('w'), d.title === ''].join('|');</script></body>"),
            "|complete|false|true||about:blank||true");
        oks("XML is refused rather than read as HTML, and a type nobody knows is an error",
            titled("<body><script>var r = [];"
                   "try { new DOMParser().parseFromString('<a/>', 'text/xml'); } catch (e) { r.push(e.name); }"
                   "try { new DOMParser().parseFromString('x', 'text/plain'); } catch (e) { r.push(e.name); }"
                   "document.title = r.join(' ');</script></body>"),
            "NotSupportedError TypeError");
        oks("and a page with no title does not take one from markup its script reads",
            titled("<body><p id=o></p><script>new DOMParser().parseFromString('<title>X</title>', 'text/html');"
                   "document.getElementById('o').innerHTML = '<title>Y</title>';"
                   "var t = document.title; document.title = '[' + t + ']';</script></body>"),
            "[]");
        jsdom_at("");
    }

    /* --- walks, window.event and PerformanceObserver ------------------------------------
     *
     * Yahoo's advertising loader stopped on NodeFilter, a CSS-Tricks script
     * on a bare `event`, and LinkedIn's bundle on PerformanceObserver. */
    oks("a TreeWalker walks the tree the standard's way, through whatToShow and a filter",
        titled("<body><div id=r><p>a<b>b</b></p><i>d</i>e</div><script>var r = document.getElementById('r');"
               "var w = document.createTreeWalker(r, NodeFilter.SHOW_ELEMENT), fwd = [], back = [];"
               "while (w.nextNode()) fwd.push(w.currentNode.nodeName);"
               "while (w.previousNode()) back.push(w.currentNode.nodeName);"
               "var t = document.createTreeWalker(r, NodeFilter.SHOW_TEXT, { acceptNode: function(n){"
               " return n.data === 'b' ? NodeFilter.FILTER_SKIP : NodeFilter.FILTER_ACCEPT; } }), texts = [];"
               "for (var n = t.firstChild(); n; n = t.nextSibling()) texts.push(n.data);"
               "t.currentNode = r.querySelector('b'); var up = t.parentNode();"
               "document.title = [fwd.join(','), back.join(','), texts.join(','), up, t.root === r,"
               " w.whatToShow, t.filter !== null].join(' ');</script></body>"),
        "P,B,I B,P,DIV a,d,e  true 1 true");
    oks("a NodeIterator goes through everything in order, and a walk of the document starts at its element",
        titled("<html><body><div id=r><p>a<b>b</b></p><i>d</i>e</div><script>var r = document.getElementById('r');"
               "var it = document.createNodeIterator(r, NodeFilter.SHOW_ELEMENT | NodeFilter.SHOW_TEXT), all = [], x;"
               "while ((x = it.nextNode())) all.push(x.nodeName);"
               "var last = it.previousNode().nodeName + ' ' + it.pointerBeforeReferenceNode;"
               "var d = document.createTreeWalker(document, NodeFilter.SHOW_ELEMENT); d.nextNode();"
               "var top = d.currentNode === document.documentElement; d.parentNode();"
               "document.title = [all.join(','), last, top, d.currentNode === document.documentElement,"
               " NodeFilter.SHOW_ALL].join(' ');</script></body></html>"),
        "DIV,P,#text,B,#text,I,#text,#text #text true true true 4294967295");
    oks("window.event is the event being handled, and nothing otherwise",
        titled("<body><script>var inside = '';"
               "document.body.addEventListener('click', function(e){ inside = event.type + ' ' + (window.event === e); });"
               "document.body.click();"
               "document.title = [typeof event, inside, typeof window.event].join(' ');</script></body>"),
        "undefined click true undefined");
    {
        load("<body><script>var got = [];"
             "performance.mark('early');"
             "var po = new PerformanceObserver(function(list, o){"
             " got.push(list.getEntries().map(function(e){ return e.name; }).join(',') + ':' + (o === po));"
             " document.title = got.join(' ') + ' ' + PerformanceObserver.supportedEntryTypes.join(','); });"
             "po.observe({ type: 'mark', buffered: true });"
             "new PerformanceObserver(function(){ document.title = 'told of a long task'; })"
             ".observe({ type: 'longtask', buffered: true });"
             "var both = 'none'; try { po.observe({ type: 'mark', entryTypes: ['mark'] }); } catch (e) { both = e.name; }"
             "performance.mark('one'); performance.measure('span', 'early', 'one');"
             "document.title = 'waiting ' + got.length + ' ' + both;</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("a PerformanceObserver says nothing while the script runs",
            page.title >= 0 ? page.arena + page.title : "", "waiting 0 TypeError");
        pump_until(1, 1000);
        oks("and on the next pass is told of the page's own marks, the earlier ones too, and of no type it does not record",
            page.title >= 0 ? page.arena + page.title : "", "early,one:true mark,measure,navigation,resource");
    }

    /* --- shadow roots a script makes --------------------------------------------------
     *
     * Cloudflare's components stopped on attachShadow. (Not "var closed": that
     * is the window's, and a declaration does not take it over.) */
    oks("attachShadow makes a shadow root its element keeps, filled and searched as a fragment",
        titled("<body><div id=h><b>light</b></div><script>var h = document.getElementById('h');"
               "var r = h.attachShadow({ mode: 'open' }); r.innerHTML = '<p id=in>inside</p><slot></slot>';"
               "var shut = document.createElement('x-y').attachShadow({ mode: 'closed' });"
               "var again = 'none'; try { h.attachShadow({ mode: 'open' }); } catch (e) { again = e.name; }"
               "var bad = 'none'; try { document.createElement('img').attachShadow({ mode: 'open' }); } catch (e) { bad = e.name; }"
               "var p = r.querySelector('p');"
               "document.title = [r instanceof ShadowRoot, h.shadowRoot === r, r.host === h, r.mode, r.getElementById('in').textContent,"
               " p.getRootNode() === r, p.getRootNode({ composed: true }) === document, shut.mode, String(shut.host.shadowRoot),"
               " again, bad, String(document.getElementById('in')), h.textContent, r.innerHTML.length > 20].join(' ');</script></body>"),
        "true true true open inside true true closed null NotSupportedError NotSupportedError null light true");

    /* --- shadow trees drawn, connected and crossed ----------------------------------------
     *
     * MSN's page is components inside components, each drawing only in its
     * shadow root: none of those trees was drawn, and a component inside one
     * was never upgraded, since only what was in the document was connected. */
    {
        load("<body><x-card id=h><span id=t slot=title>T</span><p>body</p><i slot=nowhere>gone</i></x-card>"
             "<div id=plain><b>light</b></div><script>"
             "var r = document.getElementById('h').attachShadow({ mode: 'open' });"
             "r.innerHTML = '<h1 id=head data-zs=keep><slot name=title>fallback</slot></h1><div><slot></slot></div><slot name=none>kept</slot>'"
             " + '<slot name=title>second</slot>';"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        int placed = flatten_page();
        int h = dom_by_id(&page, "h"), t = dom_by_id(&page, "t"), head = -1;
        for (int i = 0; i < flat.count; i++)
            if (flat.nodes[i].kind == DN_ELEMENT && flat.nodes[i].tag == T_H1) head = i;
        oks("a shadow tree a script attached is laid out in its element's place, each slot holding what was given to it",
            shape_text(&flat, h), "x-card(h1(slot(span(\"T\"))) div(slot(p(\"body\"))) slot(\"kept\") slot(\"second\"))");
        const char *zh = dom_attr(&flat, h, "data-zh"), *zs = head >= 0 ? dom_attr(&flat, head, "data-zs") : 0;
        const char *zl = dom_attr(&flat, t, "data-zl");
        ok("its element, what is in it and what went into its slots are marked for its sheets; the page is as it was",
           placed == 1 && zh && zs && zl && zh[0] == 't' && zs[0] == 't' && zl[0] == 't'
           && !dom_attr(&page, t, "data-zl") && !dom_attr(&page, h, "data-zh") && head >= 0
           && same_text(dom_attr(&page, head, "data-zs") ? dom_attr(&page, head, "data-zs") : "", "keep")
           && page.nodes[h].first == t && same_text(shape_text(&page, dom_by_id(&page, "plain")), "div(b(\"light\"))")
           && same_text(shape_text(&flat, dom_by_id(&flat, "plain")), "div(b(\"light\"))"));
    }
    oks("a component in a component's shadow root is upgraded and told it is connected, once",
        titled("<body><outer-el></outer-el><script>var log = [];"
               "var inner = function (n) { var e = document.createElement('inner-el'); e.setAttribute('n', n); return e; };"
               "customElements.define('inner-el', class extends HTMLElement {"
               " connectedCallback() { log.push(this.getAttribute('n') + ' ' + this.isConnected); } });"
               "customElements.define('outer-el', class extends HTMLElement {"
               " constructor() { super(); this.attachShadow({ mode: 'open' }).innerHTML = '<inner-el n=s1></inner-el>'; }"
               " connectedCallback() { log.push('outer'); this.shadowRoot.appendChild(inner('s2')); this.appendChild(inner('l3')); } });"
               "var first = log.join(','); log = [];"
               "document.body.appendChild(document.createElement('outer-el'));"
               "var loose = document.createElement('div').attachShadow({ mode: 'open' });"
               "loose.innerHTML = '<inner-el n=x></inner-el>';"
               "document.title = first + ' | ' + log.join(',') + ' | ' + loose.firstChild.isConnected;</script></body>"),
        "s1 true,outer,s2 true,l3 true | outer,s2 true,l3 true,s1 true | false");
    oks("an event from inside a shadow tree goes on to its element if it is composed, which it is the target of beyond it",
        titled("<body><x-b id=h></x-b><script>var h = document.getElementById('h'), r = h.attachShadow({ mode: 'open' });"
               "r.innerHTML = '<button id=in>go</button>'; var b = r.getElementById('in'), got = [];"
               "document.addEventListener('click', function (e) { got.push('doc ' + (e.target === h)); });"
               "r.addEventListener('click', function (e) { got.push('root ' + (e.target === b)); });"
               "h.addEventListener('click', function (e) { got.push('host ' + (e.target === h) + ' ' + e.composedPath().length); });"
               "document.addEventListener('ping', function () { got.push('doc ping'); });"
               "r.addEventListener('ping', function (e) { got.push('root ping ' + (e.target === b)); });"
               "b.click(); b.dispatchEvent(new Event('ping', { bubbles: true }));"
               "b.dispatchEvent(new Event('pong', { bubbles: true, composed: true }));"
               "document.addEventListener('pong', function () {}); document.title = got.join(',');</script></body>"),
        "root true,host true 7,doc true,root ping true");
    oks("an element of a defined name is upgraded when markup, cloneNode or importNode makes it, but not in a template",
        titled("<body><template id=t><x-up></x-up></template><script>var log = [];"
               "class XUp extends HTMLElement { constructor() { super(); this.ready = 'made'; }"
               " set options(v) { log.push('options ' + this.ready); } connectedCallback() { log.push('in'); } }"
               "document.body.insertAdjacentHTML('beforeend', '<template id=t2><x-up></x-up></template>');"
               "customElements.define('x-up', XUp);"
               "var d = document.createElement('div'); d.innerHTML = '<x-up></x-up>'; var a = d.firstChild;"
               "a.options = 1;"
               "var c = a.cloneNode(true), t = document.getElementById('t').content;"
               "var i = document.importNode(t, true).firstChild, raw = t.firstChild, copy = t.cloneNode(true).firstChild;"
               "document.adoptNode(t); var adopted = t.cloneNode(true).firstChild;"
               "document.body.appendChild(d);"
               "var made = function (x) { return x.ready === 'made'; };"
               "document.title = [made(a), made(c), made(i), made(raw), made(copy), made(adopted),"
               " made(document.getElementById('t2').content.firstChild), log.join(',')].join(' ');</script></body>"),
        "true true true false false true false options made,in");
    oks("a slot says what it is given, flattened or not, and an element which slot it went to",
        titled("<body><x-s id=h><b slot=a>one</b>text<i>two</i><u slot=zz>nowhere</u></x-s><x-c id=k><b>shut</b></x-c><script>"
               "var h = document.getElementById('h'), r = h.attachShadow({ mode: 'open' });"
               "r.innerHTML = '<slot name=a id=sa></slot><slot id=sd></slot><slot name=a id=sa2></slot><slot name=e id=se><p>fallback</p></slot>';"
               "var k = document.getElementById('k'), kr = k.attachShadow({ mode: 'closed' }); kr.innerHTML = '<slot></slot>';"
               "var names = function (l) { return l.map(function (n) { return n.nodeType === 3 ? '#' + n.data : n.localName; }).join('+'); };"
               "var g = function (id) { return r.getElementById(id); };"
               "document.title = [names(g('sa').assignedNodes()), names(g('sd').assignedNodes()), names(g('sd').assignedElements()),"
               " names(g('sa2').assignedNodes()), names(g('se').assignedNodes()), names(g('se').assignedNodes({ flatten: true })),"
               " h.firstChild.assignedSlot === g('sa'), h.childNodes[1].assignedSlot === g('sd'), String(h.lastChild.assignedSlot),"
               " String(k.firstChild.assignedSlot), g('sd') instanceof HTMLSlotElement].join(' ');</script></body>"),
        "b #text+i i   p true true null null true");
    /* Past a thousand shadow roots each is still kept: Rotten Tomatoes'
       front page attaches two thousand, and its later components' slots were
       given nothing. */
    oks("the two thousandth shadow root's slot is given its element's children",
        titled("<body><script>var last;"
               "for (var i = 0; i < 2000; i++) { var h = document.createElement('x-many'); h.appendChild(document.createElement('b'));"
               " document.body.appendChild(h); var r = h.attachShadow({ mode: 'open' }); r.innerHTML = '<slot></slot>'; last = r; }"
               "document.title = last.querySelector('slot').assignedElements().length + ' ' + (last.host.shadowRoot === last);"
               "</script></body>"),
        "1 true");
    {
        load("<body><x-w id=h></x-w><script>var h = document.getElementById('h'), r = h.attachShadow({ mode: 'open' }), heard = [];"
             "r.innerHTML = '<slot name=n id=n></slot><slot id=d></slot>';"
             "r.getElementById('d').addEventListener('slotchange', function (e) { heard.push('d ' + e.target.assignedNodes().length); });"
             "r.getElementById('n').addEventListener('slotchange', function () { heard.push('n'); });"
             "h.appendChild(document.createElement('span')); h.appendChild(document.createElement('em'));"
             "document.title = 'waiting ' + heard.length;"
             "setTimeout(function () { document.title = heard.join(','); }, 50);</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("a slot hears slotchange, once, after what it is given has changed", page.title >= 0 ? page.arena + page.title : "",
            "waiting 0");
        pump_until(3, 1000);
        oks("and not the slot of another name", page.title >= 0 ? page.arena + page.title : "", "d 2");
    }
    {
        load("<body><x-p id=h></x-p><script>var h = document.getElementById('h'), r = h.attachShadow({ mode: 'open' });"
             "r.innerHTML = '<p><b id=deep>in the tree</b></p>';"
             "setTimeout(function () { var e = document.elementFromPoint(5, 5), all = document.elementsFromPoint(5, 5);"
             " document.title = [e === h, all[0] === h, e && e.localName].join(' '); }, 10);</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        point_node = -1;
        for (int i = 0; i < page.count; i++)
            if (page.nodes[i].kind == DN_ELEMENT && page.nodes[i].tag == T_B) point_node = i;
        jsdom_points_with(point_at);
        jsdom_view(800, 600, 0);
        pump_until(1, 1000);
        oks("elementFromPoint over a shadow tree's drawing is the tree's element", page.title >= 0 ? page.arena + page.title : "",
            "true true x-p");
        jsdom_points_with(0);
        point_node = -1;
    }
    oks("a sheet made for a component keeps its :host and ::slotted() rules",
        titled("<body><script>var s = new CSSStyleSheet();"
               "s.replaceSync(':host { display: block } ::slotted(em) { color: blue } :host(.wide) p, ::slotted(*) { margin: 0 } ::nonsense( { }');"
               "var r = []; for (var i = 0; i < s.cssRules.length; i++) r.push(s.cssRules[i].selectorText);"
               "s.insertRule('::slotted(p) { color: red }', 0); document.title = r.join('|') + ' ' + s.cssRules.length;</script></body>"),
        ":host|::slotted(em)|:host(.wide) p, ::slotted(*) 4");

    oks("document.fonts is empty and loaded, and what it is asked to load comes to nothing at once",
        titled("<body><script>var f = document.fonts, got = 'waiting';"
               "f.ready.then(function (s) { return f.load('12px serif').then(function (l) { got = (s === f) + ' ' + l.length; }); })"
               ".then(function () { document.title = [got, f.status, f.size, f.check('12px serif'), f.has({}),"
               " Array.from(f).length, f instanceof FontFaceSet, f instanceof EventTarget].join(' '); });</script></body>"),
        "true 0 loaded 0 true false 0 true true");

    /* --- forms that check themselves, ranges and markup ----------------------------------
     *
     * checkValidity said yes to an empty required field, and Mozilla's consent
     * manager stopped on DocumentType, Range and ValidityState. */
    oks("a field's validity is worked out from what it holds, and checkValidity fires invalid",
        titled("<body><form id=f><input id=a required><input id=b type=email value=nope><input id=c type=url value=\"http://x.test/\">"
               "<input id=d pattern=\"[0-9]+\" value=12a><input id=e type=number min=5 max=10 step=2 value=4>"
               "<input id=g type=number min=5 max=10 step=2 value=9><input id=h type=checkbox required>"
               "<input id=i type=radio name=r required><input id=j type=radio name=r>"
               "<select id=k required><option value=\"\">choose</option><option value=1>one</option></select>"
               "<input id=m disabled required><input id=n type=hidden required></form><script>"
               "var $ = function (id) { return document.getElementById(id); }, fired = [];"
               "['a','b','c','d','e','g','h','i','k'].forEach(function (id) { $(id).addEventListener('invalid', function () { fired.push(id); }); });"
               "var r = [$('a').validity.valueMissing, $('a').validity.valid, $('a').validationMessage, $('b').validity.typeMismatch,"
               " $('c').validity.valid, $('d').validity.patternMismatch, $('e').validity.rangeUnderflow, $('e').validity.stepMismatch,"
               " $('g').validity.valid, $('h').validity.valueMissing, $('i').validity.valueMissing, $('j').validity.valueMissing,"
               " $('k').validity.valueMissing, $('k').validationMessage, $('m').willValidate, $('n').willValidate, $('m').checkValidity()];"
               "$('j').checked = true; r.push($('i').validity.valid);"
               "$('b').setCustomValidity('mine'); r.push($('b').validity.customError, $('b').validationMessage); $('b').setCustomValidity('');"
               "r.push($('f').checkValidity(), fired.join(','), $('a').validity instanceof ValidityState, $('a').validity === $('a').validity);"
               "document.title = r.join('|');</script></body>"),
        "true|false|Please fill out this field.|true|true|true|true|true|true|true|true|true|true|Please select an item in the list.|"
        "false|false|true|true|true|mine|false|a,b,d,e,h,k|true|true");
    oks("document.doctype is the page's, and XMLSerializer writes nodes as markup",
        titled("<!DOCTYPE html><body><p id=p class=x>a &amp; <b>b</b></p><script>var s = new XMLSerializer();"
               "document.title = [document.doctype.name, document.doctype instanceof DocumentType, typeof DocumentType.prototype.before,"
               " s.serializeToString(document.getElementById('p')), s.serializeToString(document).slice(0, 15)].join('|');</script></body>"),
        "html|true|function|<p id=\"p\" class=\"x\">a &amp; <b>b</b></p>|<!DOCTYPE html>");
    oks("and without a doctype there is none",
        titled("<body><script>document.title = String(document.doctype);</script></body>"), "null");
    oks("a Range selects, reads, copies and deletes, and its contextual fragment's scripts run when put in the page",
        titled("<body><p id=p>Hello <b>big</b> world</p><div id=d></div><script>"
               "var p = document.getElementById('p'), r = document.createRange(); r.selectNodeContents(p);"
               "var t1 = r.toString(), c1 = r.commonAncestorContainer === p, off = r.endOffset;"
               "r.setStart(p.firstChild, 1); r.setEnd(p.lastChild, 3);"
               "var t2 = r.toString(), col = r.collapsed, cloned = r.cloneContents().textContent;"
               "var f2 = document.createRange().createContextualFragment('<i>x</i><script>window.ran = (window.ran || 0) + 1;<\\/script>');"
               "var before = window.ran; document.getElementById('d').appendChild(f2);"
               "var r2 = new Range(); r2.selectNode(document.getElementById('d'));"
               "var cmp = r.compareBoundaryPoints(Range.START_TO_START, r2);"
               "r.deleteContents();"
               "document.title = [t1, c1, off, t2, col, cloned, String(before), window.ran, document.getElementById('d').innerHTML.slice(0, 8),"
               " cmp, p.textContent, r.collapsed, typeof getSelection(), getSelection().rangeCount].join('|');</script></body>"),
        "Hello big world|true|3|ello big wo|false|ello big wo|undefined|1|<i>x</i>|-1|Hrld|true|object|0");
    oks("and extracts, puts a node in and wraps what it holds",
        titled("<body><p id=q>abcdef</p><script>var q = document.getElementById('q'), r = document.createRange();"
               "r.setStart(q.firstChild, 2); r.setEnd(q.firstChild, 4); var f = r.extractContents();"
               "var b = document.createElement('b'); b.textContent = 'X'; r.insertNode(b);"
               "var r3 = document.createRange(); r3.selectNodeContents(b); r3.surroundContents(document.createElement('i'));"
               "document.title = [f.textContent, q.innerHTML, r.collapsed].join('|');</script></body>"),
        "cd|ab<b><i>X</i></b>ef|true");
    oks("an attribute is made, handed to an element and taken back as a node, and its value is the element's while it holds it",
        titled("<body><script>var a = document.createAttribute('Data-X'); a.value = 'one'; var e = document.createElement('div');"
               "var r = [a.name, a.ownerElement, e.setAttributeNode(a), e.getAttribute('data-x'), a.ownerElement === e];"
               "a.value = 'two'; r.push(e.getAttribute('data-x'));"
               "var b = document.createAttribute('data-x'); b.value = 'three'; var old = e.setAttributeNode(b);"
               "r.push(old.value, old.ownerElement, e.getAttribute('data-x'), e.getAttributeNode('DATA-X').value,"
               " e.attributes.getNamedItem('data-x').value, e.removeAttributeNode(b) === b, e.hasAttribute('data-x'), b.value);"
               "var c = document.createAttributeNS('http://www.w3.org/1999/xlink', 'xlink:href'); r.push(c.prefix, c.localName, c.namespaceURI);"
               "e.attributes.setNamedItem(document.createAttribute('title')); r.push(e.hasAttribute('title'));"
               "try { document.createElement('p').setAttributeNode(e.getAttributeNode('title')); r.push('taken'); } catch (x) { r.push(x.name); }"
               "document.title = r.join('|');</script></body>"),
        "data-x|||one|true|two|two||three|three|three|true|false|three|xlink|href|http://www.w3.org/1999/xlink|true|InUseAttributeError");
    oks("namespaces are looked up through the element and those round it, and no editing command is claimed",
        titled("<body><script>var d = document.implementation.createDocument(null, 'root', null);"
               "var svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');"
               "var g = document.createElement('div'); g.setAttribute('xmlns:foo', 'urn:foo'); var h = document.createElement('span'); g.appendChild(h);"
               "document.title = [d.nodeType, d.documentElement.localName, d.documentElement.parentNode === d,"
               " document.implementation.createDocumentType('html', '', '').name, h.lookupNamespaceURI(null), h.lookupNamespaceURI('foo'),"
               " h.lookupPrefix('urn:foo'), h.lookupNamespaceURI('bar'), svg.lookupNamespaceURI(null),"
               " h.isDefaultNamespace('http://www.w3.org/1999/xhtml'), h.lookupNamespaceURI('xml'),"
               " document.execCommand('copy'), document.queryCommandSupported('bold'), document.queryCommandValue('bold')].join('|');</script></body>"),
        "9|root|true|html|http://www.w3.org/1999/xhtml|urn:foo|foo||http://www.w3.org/2000/svg|true|http://www.w3.org/XML/1998/namespace|false|false|");
    /* Mozilla's consent manager takes getters off the prototypes and calls
       them on its objects, and copies each timing entry through the getters
       of PerformanceEntry.prototype: fields kept on the objects themselves
       were not there to take. */
    oks("an XMLHttpRequest's, a list's and a timing entry's fields are getters on their prototypes",
        titled("<body><p></p><script>var x = new XMLHttpRequest(), nav = performance.getEntriesByType('navigation')[0];"
               "var gd = function (p, n) { var q = Object.getOwnPropertyDescriptor(p, n); return q && typeof q.get; };"
               "document.title = [gd(XMLHttpRequest.prototype, 'readyState'), gd(XMLHttpRequest.prototype, 'responseText'), x.readyState,"
               " x.status, x.responseType, gd(HTMLCollection.prototype, 'length'), gd(NodeList.prototype, 'length'), document.body.children.length,"
               " typeof SecurityPolicyViolationEvent, new PointerEvent('pointerdown').type, new ToggleEvent('toggle') instanceof Event,"
               " gd(PerformanceEntry.prototype, 'startTime'), gd(PerformanceResourceTiming.prototype, 'initiatorType'), nav.initiatorType,"
               " Object.keys(nav).length, nav.toJSON().entryType, performance.mark('m', { detail: 5 }).detail,"
               " performance.mark('n') instanceof PerformanceMark, typeof performance.setResourceTimingBufferSize].join('|');</script></body>"),
        "function|function|0|0||function|function|2|function|pointerdown|true|function|function|navigation|0|navigation|5|true|function");

    /* --- style sheets as objects ----------------------------------------------------------
     *
     * There was no CSSOM: a style element's sheet was null, so emotion and
     * styled-components, which put a production React page's rules in with
     * insertRule, had nowhere to put them. */
    oks("a selection rule leaves the rest of a component stylesheet available for adoption",
        titled("<body><script>var s=new CSSStyleSheet(),r=[];"
               "s.insertRule('.editor .line ::selection, .editor .line::selection {color: transparent}',0);"
               "s.insertRule('input::placeholder {color: gray}',1);"
               "s.insertRule('.editor {display: flex}',2);document.adoptedStyleSheets=[s];"
               "r.push(s.cssRules.length,s.cssRules[0].selectorText,s.cssRules[2].style.display,"
               "document.adoptedStyleSheets[0]===s);try{s.insertRule('p::made-up {color:red}')}"
               "catch(e){r.push(e.name)}document.title=r.join('|')</script></body>"),
        "3|.editor .line ::selection, .editor .line::selection|flex|true|SyntaxError");
    oks("pseudo-elements never leak onto real elements or hide later selectors",
        titled("<body><p id=x>text</p><i id=y>more</i><script>var x=document.getElementById('x');"
               "document.title=[x.matches('p::selection'),document.querySelector('::marker')===null,"
               "document.querySelector('p::first-letter, i').id,document.querySelectorAll('::placeholder').length,"
               "CSS.supports('selector(p::selection)')].join()</script></body>"),
        "false,true,y,0,false");
    oks("a style element's sheet has its rules as objects, each kind with what it holds",
        titled("<head><style id=s>p { color: red } @media (min-width: 600px) { .a > b { margin: 0 } }"
               " @keyframes spin { from { opacity: 0 } to { opacity: 1 } } @font-face { font-family: x; src: url(x.woff) }"
               " @import url(y.css);</style></head><body><script>var s = document.getElementById('s').sheet, R = s.cssRules;"
               "document.title = [s instanceof CSSStyleSheet, s.ownerNode.id, s.href, R.length, R[0].cssText, R[0].type, R[0].style.color,"
               " R[1].conditionText, R[1].media.mediaText, R[1].cssRules[0].selectorText, R[1].cssRules[0].parentRule === R[1], R[2].name,"
               " R[2].findRule('to').style.opacity, R[3] instanceof CSSFontFaceRule, R[3].style.getPropertyValue('font-family'),"
               " R[0].parentStyleSheet === s, document.styleSheets.length, document.styleSheets[0] === s, R === s.cssRules].join('|');</script></body>"),
        "true|s||4|p { color: red; }|1|red|(min-width: 600px)|(min-width: 600px)|.a > b|true|spin|1|true|x|true|1|true|true");
    oks("rules are put in, taken out and rewritten, what is not one rule is refused, and only a made sheet is replaced or adopted",
        titled("<head><style id=s>p { color: red }</style></head><body><script>var r = [], s = document.getElementById('s').sheet, R = s.cssRules;"
               "r.push(s.insertRule('.b { color: blue }', 1), R.length, R[1].cssText); s.deleteRule(0); r.push(R.length, R[0].selectorText);"
               "['p {} q {}', '', 'p ( {', '@nonsense x;'].forEach(function (t) { try { s.insertRule(t); r.push('took ' + t); } catch (e) { r.push(e.name); } });"
               "try { s.insertRule('p {}', 9); } catch (e) { r.push(e.name); }"
               "var b = R[0]; b.style.setProperty('background-color', 'green'); b.style.fontSize = '12px';"
               "r.push(b.cssText, b.style.length, b.style.parentRule === b);"
               "b.selectorText = 'div.x'; r.push(b.selectorText); b.selectorText = '!!'; r.push(b.selectorText);"
               "var m = new CSSStyleSheet(); m.replaceSync('h1 { color: red } @import url(x.css);'); r.push(m.cssRules.length);"
               "try { s.replaceSync('p {}'); } catch (e) { r.push(e.name); }"
               "document.adoptedStyleSheets = [m]; r.push(document.adoptedStyleSheets.length);"
               "try { document.adoptedStyleSheets = [s]; } catch (e) { r.push(e.name); }"
               "s.addRule('em', 'color: red'); r.push(R[R.length - 1].cssText);"
               "var st = document.createElement('style'); r.push(st.sheet); document.head.appendChild(st); st.sheet.insertRule('i { color: teal }');"
               "var keep = st.sheet; r.push(st.sheet === keep, st.textContent.length); st.textContent = 'u {}';"
               "r.push(st.sheet === keep, keep.ownerNode, st.sheet.cssRules[0].selectorText);"
               "document.title = r.join('|');</script></body>"),
        "1|2|.b { color: blue; }|1|.b|SyntaxError|SyntaxError|SyntaxError|SyntaxError|IndexSizeError|"
        ".b { color: blue; background-color: green; font-size: 12px; }|3|true|div.x|div.x|1|NotAllowedError|1|NotAllowedError|"
        "em { color: red; }||true|0|false||u");
    {
        /* What the browser then reads (browser.c, sheets_follow): the changed
           sheet in place of the element's text, until that text changes. */
        titled("<head><style id=s>p { color: red }</style></head><body><script>"
               "var sh = document.getElementById('s').sheet; sh.insertRule('.x { top: 1px }', 1); sh.cssRules[0].style.color = 'blue';"
               "var m = new CSSStyleSheet(); m.replaceSync('h2 { left: 2px }'); document.adoptedStyleSheets = [m];"
               "setTimeout(function () { document.getElementById('s').textContent = 'q {}'; m.cssRules[0].style.left = '3px'; }, 10);</script></body>");
        const char *t = 0;
        int n = 0, s = dom_by_id(&page, "s");
        unsigned v = jsdom_css_version();
        int has = jsdom_sheet_override(s, &t, &n);
        ok("a sheet a script changed, a rule's style included, is what the browser reads in place of the element's text",
           has && n > 0 && find_in(t, "p { color: blue; }") && find_in(t, ".x { top: 1px }") && find_in(t, "p {") < find_in(t, ".x {"));
        has = jsdom_adopted(0, &t, &n);
        ok("and an adopted sheet is read after the rest, and only the ones there are",
           has && n > 0 && find_in(t, "h2 { left: 2px }") && !jsdom_adopted(1, &t, &n));
        ok("and when the element's text is written again, the text is what is read",
           pump_until(1, 1000) == 1 && !jsdom_sheet_override(s, &t, &n));
        ok("and a rule's style changed after the browser read the sheet is told, and read",
           jsdom_css_version() != v && jsdom_adopted(0, &t, &n) && find_in(t, "h2 { left: 3px; }"));
    }
    {
        /* A list can change with no setter or DOM operation. Exercise both
           sides of a 64-root boundary and a later, otherwise idle word. */
        titled("<body><script>var roots=[],m=new CSSStyleSheet();m.replaceSync('p{color:red}');"
               "for(var k=0;k<130;k++)roots.push(document.createElement('div').attachShadow({mode:'open'}));"
               "roots[63].adoptedStyleSheets=[m];var live=roots[64].adoptedStyleSheets;"
               "roots[129].adoptedStyleSheets=[m]</script>");
        const char *text;
        int len;
        u32 a=0,b=0;
        ok("adopted lists stay with their own roots across sparse groups",
           jsdom_shadow_adopted(63,0,&text,&len,&a) && len>0 &&
           !jsdom_shadow_adopted(64,0,&text,&len,0) &&
           jsdom_shadow_adopted(129,0,&text,&len,&b) && a==b);
        unsigned old=jsdom_css_version();
        js_run(&jd_J,"live.push(m)",12);
        unsigned added=jsdom_css_version();
        ok("pushing a shared stylesheet changes the version without a DOM edit",
           old!=added && jsdom_shadow_adopted(64,0,&text,&len,&b) && a==b && len>0);
        js_run(&jd_J,"live.pop()",10);
        ok("removing it in place restores the previous sheet list",
           added!=jsdom_css_version() && !jsdom_shadow_adopted(64,0,&text,&len,0));
    }
    {
        /* A preloaded sheet's onload is what makes it a stylesheet, and
           webpack waits for a chunk's sheet to load before it runs the chunk. */
        load("<head><link id=l rel=preload as=style href=a.css onload=\"this.rel = 'stylesheet'; document.title += 'loaded ' + this.rel\">"
             "<link id=m rel=stylesheet href=b.css onerror=\"document.title += ' failed'\"></head><body><script></script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_link_loaded(dom_by_id(&page, "l"), 1);
        jsdom_link_loaded(dom_by_id(&page, "m"), 0);
        oks("a link's load event waits for a task of its own", page.title >= 0 ? page.arena + page.title : "", "");
        pump_until(2, 1000);
        oks("and then its onload runs, or its onerror for one that did not come",
            page.title >= 0 ? page.arena + page.title : "", "loaded stylesheet failed");
    }

    /* --- workers ------------------------------------------------------------------------
     *
     * MSN's page and OpenStreetMap's stopped at "Worker is not defined". A worker
     * is a context of its own, run as tasks on the page's thread. */
    {
        load("<body><p id=sync></p><p id=err></p><p id=term>quiet</p><script>"
             "var nf = new Intl.NumberFormat('en-US');"
             "var src = \"importScripts('data:text/javascript,var fromImport = 42;');"
             " onmessage = function (e) { var d = e.data; postMessage({ echo: d.n * 2, map: d.m.get('k'), bytes: d.b[2],"
             "  scope: self instanceof WorkerGlobalScope, imp: fromImport, win: typeof window, doc: typeof document,"
             "  fmt: new Intl.NumberFormat('en-US').format(1234.5), u: new URL('x?a=1', 'https://s.test/p/').href,"
             "  q: new URLSearchParams('a=1&b=x+y').get('b'), type: e.constructor.name }); };"
             " var n = 0, iv = setInterval(function () { if (++n === 2) { clearInterval(iv); postMessage('ticked'); } }, 10);\";"
             "var w = new Worker(URL.createObjectURL(new Blob([src]))), got = [];"
             "w.onmessage = function (e) { got.push(typeof e.data === 'string' ? e.data : JSON.stringify(e.data)); document.title = got.join(' | '); };"
             "w.postMessage({ n: 21, m: new Map([['k', 'v']]), b: new Uint8Array([1, 2, 3]) });"
             "var bad = new Worker('data:text/javascript,this is not(');"
             "bad.onerror = function (e) { document.getElementById('err').textContent = 'error ' + (e instanceof ErrorEvent); };"
             "var t = new Worker(URL.createObjectURL(new Blob(['postMessage(1)'])));"
             "t.onmessage = function () { document.getElementById('term').textContent = 'heard'; }; t.terminate();"
             "var refused = ''; try { w.postMessage(function () {}); } catch (x) { refused = x.name; }"
             "document.getElementById('sync').textContent = [w instanceof Worker, w instanceof EventTarget, nf.format(9876.5), refused].join(' ');"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        oks("a page's Intl made before a worker still works after it, and a function will not go in a message",
            content_of(dom_by_id(&page, "sync")), "true true 9,876.5 DataCloneError");
        pump_until(1000, 1500);
        oks("a worker is started from a Blob, imports a script and hears a message copied whole; its answer comes back, and so do its timers",
            page.title >= 0 ? page.arena + page.title : "",
            "{\"echo\":42,\"map\":\"v\",\"bytes\":3,\"scope\":true,\"imp\":42,\"win\":\"undefined\",\"doc\":\"undefined\","
            "\"fmt\":\"1,234.5\",\"u\":\"https://s.test/p/x?a=1\",\"q\":\"x y\",\"type\":\"MessageEvent\"} | ticked");
        oks("a worker whose script does not read is an error event at its Worker",
            content_of(dom_by_id(&page, "err")), "error true");
        oks("and one that was terminated says nothing", content_of(dom_by_id(&page, "term")), "quiet");
    }
    {
        /* A bundler's worker, made from a Blob whose first line gives back its
           own address: Mastodon's stopped there, with no import.meta. */
        load("<body><script>"
             "var src = 'URL.revokeObjectURL(import.meta.url); postMessage(import.meta.url.slice(0, 5) + \" \" + (import.meta === import.meta)"
             " + \" \" + (String(URL.revokeObjectURL).indexOf(\"[native code]\") > 0));';"
             "var w = new Worker(URL.createObjectURL(new Blob([src], { type: 'text/javascript' })), { type: 'module' });"
             "w.onmessage = function (e) { document.title = e.data; };"
             "w.onerror = function (e) { document.title = 'error ' + e.message; };"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 1500);
        oks("a module worker made from a Blob has an import.meta with its address, the same each time, and its built-ins are native code",
            page.title >= 0 ? page.arena + page.title : "", "blob: true true");
    }
    {
        /* IndexedDB, kept for the page's life: Mastodon's app stopped on
           "indexedDB is not defined", and so do the apps that keep a cache in it. */
        load("<body><script>"
             "var log = [], r = indexedDB.open('t', 2);"
             "r.onupgradeneeded = function (e) { var s = r.result.createObjectStore('people', { keyPath: 'id', autoIncrement: true });"
             " s.createIndex('byName', 'name'); s.createIndex('byTag', 'tags', { multiEntry: true }); log.push('up ' + e.oldVersion + '>' + e.newVersion); };"
             "r.onsuccess = function () { var db = r.result, tx = db.transaction('people', 'readwrite'), s = tx.objectStore('people');"
             " s.add({ name: 'b', tags: ['x', 'y'] }); s.add({ name: 'a', tags: ['y'] }); s.put({ id: 10, name: 'c', tags: [] });"
             " var dup = s.add({ id: 10, name: 'd' }); dup.onerror = function (e) { log.push(dup.error.name); e.preventDefault(); };"
             " tx.oncomplete = function () { var t2 = db.transaction(['people']), s2 = t2.objectStore('people'), keys = [];"
             "  s2.getAll().onsuccess = function (e) { log.push(e.target.result.map(function (p) { return p.id + p.name; }).join(',')); };"
             "  s2.index('byName').getAll().onsuccess = function (e) { log.push(e.target.result.map(function (p) { return p.name; }).join('')); };"
             "  s2.index('byTag').count('y').onsuccess = function (e) { log.push('y' + e.target.result); };"
             "  s2.count(IDBKeyRange.bound(1, 2)).onsuccess = function (e) { log.push('r' + e.target.result); };"
             "  s2.openCursor(null, 'prev').onsuccess = function (e) { var c = e.target.result; if (c) { keys.push(c.key); c.continue(); } else log.push(keys.join('')); };"
             "  t2.oncomplete = function () { var t3 = db.transaction('people', 'readwrite'); t3.objectStore('people').clear().onsuccess = function () { t3.abort(); };"
             "   t3.onabort = function () { db.transaction('people').objectStore('people').count().onsuccess = function (e) { log.push('kept' + e.target.result); after(db); }; }; }; }; };"
             "function req(q) { return new Promise(function (ok, no) { q.onsuccess = function () { ok(q.result); }; q.onerror = function () { no(q.error); }; }); }"
             "async function after(db) { var s = db.transaction('people', 'readwrite').objectStore('people');"
             " await req(s.put({ id: 20, name: 'e' })); var v = await req(s.get(20));"
             " log.push(v.name + ' ' + (r instanceof IDBRequest) + ' ' + indexedDB.cmp([1], 'z')); document.title = log.join(' '); }"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 3000);
        oks("IndexedDB: an upgrade makes a store and its indexes; adds, a refused duplicate, reads by key, index, range and a cursor going back; an abort put back; a transaction lives across an await",
            page.title >= 0 ? page.arena + page.title : "",
            "up 0>2 ConstraintError 1b,2a,10c abc y2 r2 1021 kept3 e true 1");
    }
    {
        /* When the key was one for the whole program, a worker's setup put its
           own there, and the page read its Intl objects by a key in the worker's
           memory, freed when the worker ended. The two keys' serial numbers
           agree, so an Intl object still worked until that memory was used
           again: only the key itself shows it. */
        load("<body><script>setTimeout(function () { new Worker('data:text/javascript,1').terminate(); document.title = 'made'; }, 0);"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        jstr *key = js_intl_key(&jd_J);
        pump_until(1, 1000);
        ok("making a worker leaves the key the page's Intl objects are read by as it was",
           key && js_intl_key(&jd_J) == key && page.title >= 0 && page.arena[page.title] == 'm');
    }
    {
        load("<body><script>"
             "var src = \"var ch = new MessageChannel(), ac = new AbortController(), heard = '';"
             " ch.port2.onmessage = function (e) { heard = e.data + heard; };"
             " ac.signal.addEventListener('abort', function () { heard += ' aborted'; }); ac.abort(); ch.port1.postMessage('port');"
             " setTimeout(function () { fetch('data:text/plain,hello%20there').then(function (r) { return r.text(); })"
             "   .then(function (t) { postMessage([heard, t, ac.signal.reason.name].join(', ')); close(); }); }, 20);\";"
             "var w = new Worker(URL.createObjectURL(new Blob([src])));"
             "w.onmessage = function (e) { document.title = e.data; };"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1000, 1500);
        oks("a worker has MessageChannel, AbortController and fetch",
            page.title >= 0 ? page.arena + page.title : "", "port aborted, hello there, AbortError");
    }

    {
        load("<body><script>WebAssembly.pageOnly=1;var src=\"var b=new Uint8Array([0,97,115,109,1,0,0,0,1,7,"
             "1,96,2,127,127,1,127,3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,106,11]);"
             "var m=new WebAssembly.Module(b),i=new WebAssembly.Instance(m);WebAssembly.workerOnly=2;"
             "postMessage([WebAssembly.validate(b),i.exports.f(23,19),typeof WebAssembly.pageOnly,"
             "typeof __wasmDecode].join());close();\";"
             "var w=new Worker(URL.createObjectURL(new Blob([src])));w.onmessage=function(e){"
             "document.title=[e.data,typeof WebAssembly.workerOnly].join()}</script></body>");
        char err[128];
        run_scripts(&page,err,sizeof(err),0);
        pump_until(1000,1500);
        oks("a dedicated worker can compile and execute a Wasm module in its own realm",
            err[0]?err:page.title>=0?page.arena+page.title:"","true,42,undefined,undefined,undefined");
    }

    /* --- the page's geometry ----------------------------------------------------------
     *
     * Apple's animations make a DOMMatrix of each element's computed transform
     * and read its sixteen numbers: "DOMMatrix is not a constructor". */
    oks("DOMMatrix reads a transform, gives its numbers back, and transforms a point",
        titled("<body><script>var m = new DOMMatrix('translate(10px, 20px) scale(2)'), r = new DOMMatrix([1, 2, 3, 4, 5, 6]);"
               "var p = m.transformPoint(new DOMPoint(1, 1));"
               "document.title = [m.a, m.d, m.e, m.f, m.m41, m.m11, m.is2D, new DOMMatrix().isIdentity, r.toString(), p.x, p.y,"
               " new DOMMatrix('rotate(90deg)').transformPoint({ x: 1, y: 0 }).y.toFixed(6), m.inverse().multiply(m).isIdentity,"
               " new DOMMatrix('translateZ(5px)').is2D, new DOMMatrix('none').isIdentity, String(new DOMMatrix('matrix(1, 0, 0, 1, 3, 4)')),"
               " typeof WebKitCSSMatrix, WebKitCSSMatrix === DOMMatrix, new DOMMatrix('rotate(0.25turn)').b.toFixed(3)].join(' ');</script></body>"),
        "2 2 10 20 10 2 true true matrix(1, 2, 3, 4, 5, 6) 12 22 1.000000 true false true matrix(1, 0, 0, 1, 3, 4) function true 1.000");
    oks("and its Self forms change it, a length it cannot measure is refused, and the rest are as the standard has them",
        titled("<body><script>var m = new DOMMatrix(); m.translateSelf(5, 0).scaleSelf(3); m.m42 = 7;"
               "var e = 'none'; try { new DOMMatrix('translate(50%)'); } catch (x) { e = x.name; }"
               "var ro = new DOMMatrixReadOnly('scale(2)'), f = m.toFloat64Array();"
               "var nf = 'none'; try { String(new DOMMatrix([0, 0, 0, 0, 0, 0]).inverse()); } catch (x) { nf = x.name; }"
               "document.title = [m.a, m.e, m.f, e, ro.a, typeof ro.translateSelf, f.length, f[12], f instanceof Float64Array,"
               " JSON.stringify(new DOMPoint(1, 2)), DOMMatrix.fromMatrix({ a: 2, d: 3 }).d, m.m33, new DOMMatrix('skewX(45deg)').c.toFixed(3),"
               " nf, new DOMMatrix('scale(2)').multiply(new DOMMatrix('translate(1px)')).e, ro instanceof DOMMatrix, m instanceof DOMMatrixReadOnly].join(' ');</script></body>"),
        "3 5 7 SyntaxError 2 undefined 16 5 true {\"x\":1,\"y\":2,\"z\":0,\"w\":1} 3 1 1.000 InvalidStateError 2 false true");
    {
        jsdom_styles_with(fake_style_moved);
        jsdom_boxes_with(fake_box);
        oks("a computed transform is what the layout moves the element by, as a matrix",
            titled("<body><div id=d></div><script>var t = getComputedStyle(document.getElementById('d')).transform;"
                   "document.title = t + ' ' + new DOMMatrix(t).f;</script></body>"),
            "matrix(1, 0, 0, 1, 4, 10) 10");
        jsdom_styles_with(fake_style);
        oks("and none when it does not move it",
            titled("<body><div id=d></div><script>document.title = getComputedStyle(document.getElementById('d')).transform;</script></body>"),
            "none");
        jsdom_styles_with(0);
        jsdom_boxes_with(0);
    }

    /* --- the page's own timing ------------------------------------------------------
     *
     * WordPress read the navigation entry and Bing performance.timing as they
     * started, and both stopped on an undefined. */
    {
        jsdom_at("https://site.test/nav");
        load("<script>var e = performance.getEntriesByType('navigation')[0], t = performance.timing;"
             "document.title = [e.responseEnd, performance.now() >= e.responseEnd,"
             " t.responseEnd - t.navigationStart, t.domLoading === t.responseEnd].join(' ');</script>");
        int received = ticks();
        if (jsdom_open_timed(&page, &qsheet, received - 25, received)) {
            char err[128] = {0};
            jsdom_scripts(err, sizeof(err));
            jsdom_loaded();
        }
        oks("the document fetch counts toward page time before the first script runs",
            page.title >= 0 ? page.arena + page.title : "", "250 true 250 true");
        oks("the page's navigation entry and performance.timing are there as its scripts start, what has not happened yet 0",
            titled("<script>var e = performance.getEntriesByType('navigation')[0], t = performance.timing;"
                   "document.title = [e.entryType, e.name, e.type, e.startTime, e.domContentLoadedEventStart, e.loadEventEnd,"
                   " e.duration, t.navigationStart === Math.floor(performance.timeOrigin), t.responseEnd === t.navigationStart,"
                   " t.secureConnectionStart === t.navigationStart, t.redirectStart, t.domContentLoadedEventStart, t.loadEventEnd,"
                   " performance.navigation.type, e instanceof PerformanceNavigationTiming].join(' ');</script>"),
            "navigation https://site.test/nav navigate 0 0 0 0 true true true 0 0 0 0 true");
        load("<body><script>var inload = 'none', told = 'none';"
             "new PerformanceObserver(function (l) { told = l.getEntries()[0].entryType; }).observe({ type: 'navigation' });"
             "addEventListener('load', function () {"
             " var t = performance.timing; inload = (t.loadEventStart > 0) + ' ' + t.loadEventEnd;"
             " setTimeout(function () { setTimeout(function () { var e = performance.getEntriesByType('navigation')[0]; t = performance.timing;"
             "  document.title = [inload, e.domInteractive <= e.domContentLoadedEventStart,"
             "   e.domContentLoadedEventStart <= e.domContentLoadedEventEnd, e.domContentLoadedEventEnd <= e.domComplete,"
             "   e.domComplete <= e.loadEventStart, e.loadEventStart <= e.loadEventEnd, e.duration === e.loadEventEnd,"
             "   t.loadEventEnd >= t.loadEventStart, t.domInteractive > 0, told,"
             "   JSON.parse(JSON.stringify(e)).loadEventEnd === e.loadEventEnd].join(' '); }, 0); }, 0); });</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(3, 1500);
        oks("and once the page has loaded, its moments are recorded in order, and an observer is told of it",
            page.title >= 0 ? page.arena + page.title : "", "true 0 true true true true true true true true navigation true");
        jsdom_at("");
    }

    /* --- data: addresses -------------------------------------------------------------
     *
     * What they name is in them. Instagram writes nearly every script as one,
     * and none ran. */
    oks("a script whose src is a data: address runs what it carries, in base64 or escaped",
        titled("<body><script src='data:text/javascript;base64,d2luZG93LmEgPSAxOw=='></script>"
               "<script src='data:,window.b%20%3D%202%3B'></script>"
               "<script src='data:text/javascript;base64,@@@'>window.c = 3;</script>"
               "<script>document.title = [window.a, window.b, typeof window.c].join(' ');</script></body>"),
        "1 2 undefined");
    {
        jsdom_at("https://site.test/");
        jsdom_request_with(fake_request);
        asked[0] = 0;
        load("<body><p id=x>none</p><script>"
             "fetch('data:application/json,%7B%22n%22%3A5%7D').then(function(r){"
             " return r.json().then(function(j){ document.getElementById('x').textContent ="
             "  [r.status, r.ok, r.headers.get('content-type'), j.n].join(' '); }); });"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        for (int k = 0; k < 4; k++) jsdom_requests();
        oks("and a fetch of one is answered from the address itself", content_of(dom_by_id(&page, "x")),
            "200 true application/json 5");
        oks("without asking the network", asked, "");
        jsdom_request_with(0);
        jsdom_at("");
    }

    /* --- Blob, File and blob: addresses ------------------------------------------------
     *
     * Instagram makes a Blob for every beacon it sends, and stopped on the
     * name. */
    {
        jsdom_at("https://site.test/");
        oks("a Blob is its parts' bytes, with a type, and can be cut and read",
            titled("<body><script>var b = new Blob(['h\xc3\xa9', new Uint8Array([33]), new Blob(['!'])], { type: 'Text/Plain' });"
                   "var s = b.slice(1, -1, 'x/y'), out = [b.size, b.type, s.size, s.type, b instanceof Blob];"
                   "var f = new File(['abc'], 'a.txt', { type: 'text/plain', lastModified: 5 });"
                   "out.push(f.name, f.lastModified, f.size, f instanceof Blob, f instanceof File);"
                   "b.text().then(function(t){ out.push(t); return s.arrayBuffer(); })"
                   ".then(function(ab){ out.push(new Uint8Array(ab).length); document.title = out.join(' '); });"
                   "</script></body>"),
            "5 text/plain 3 x/y true a.txt 5 3 true true h\xc3\xa9!! 3");
        {
            char msg[128];
            load("<body><p id=x></p><script>"
                 "var r = new FileReader(), out = [r instanceof EventTarget, r.readyState === FileReader.EMPTY, r.error];"
                 "r.onloadstart = function(e){out.push('start', e.total, e.loaded, this.readyState === this.LOADING)};"
                 "r.addEventListener('progress', function(e){out.push(e instanceof ProgressEvent, e.target===r, e.loaded)});"
                 "r.onload = function(){out.push(this.result, this.readyState===FileReader.DONE)};"
                 "r.onloadend = function(){out.push('end'); document.getElementById('x').textContent=out.join(':')};"
                 "try { r.readAsText('not a file') } catch(e) { out.push(e.name) }"
                 "r.readAsText(new File([new Uint8Array([239,187,191,65,255])], 'a'), 'latin1');"
                 "try { r.readAsText(new Blob([])) } catch(e) { out.push(e.name) }"
                 "out.push(r.result===null,r.readyState===1);</script>");
            run_scripts(&page, msg, (int)sizeof(msg), 0);
            pump_until(1, 1000);
            oks("FileReader delivers typed progress, a decoded file and loadend in order",
                content_of(dom_by_id(&page, "x")),
                "true:true::TypeError:InvalidStateError:true:true:start:5:0:true:true:true:5:A\xef\xbf\xbd:true:end");

            load("<body><p id=x></p><script>"
                 "var r = new FileReader(), out = [], b = new Blob([new Uint8Array([0,255,128])],{type:'X/Y'});"
                 "r.onabort=function(){out.push('abort',r.readyState,r.result===null)};"
                 "r.onloadend=function(){out.push('end');document.getElementById('x').textContent=out.join(':')};"
                 "r.readAsText(b);r.abort();"
                 "r.onloadstart=function(){r.onloadstart=null; r.abort(); r.readAsDataURL(b)};"
                 "r.onload=function(){out.push(r.result); r.onload=function(){"
                 " out.push(r.result.length,r.result.charCodeAt(1));"
                 " r.onload=function(){out.push(new Uint8Array(r.result)[2])}; r.readAsArrayBuffer(b)"
                 "};r.readAsBinaryString(b)};r.readAsText(b);</script>");
            run_scripts(&page, msg, (int)sizeof(msg), 0);
            pump_until(4, 1000);
            oks("aborting and restarting a read never publishes stale data or a duplicate loadend",
                content_of(dom_by_id(&page, "x")),
                "abort:2:true:end:abort:2:true:end:data:x/y;base64,AP+A:3:255:128:end");
        }
        jsdom_request_with(fake_request);
        asked[0] = 0;
        load("<body><p id=x>none</p><p id=y>none</p><script>"
             "var u = URL.createObjectURL(new Blob(['window.fromBlob = 7;'], { type: 'text/javascript' }));"
             "var sc = document.createElement('script'); sc.src = u; document.body.appendChild(sc);"
             "var j = URL.createObjectURL(new Blob(['{\"k\":1}'], { type: 'application/json' }));"
             "fetch(j).then(function(r){ return r.json().then(function(o){"
             " document.getElementById('x').textContent = [u.indexOf('blob:https://site.test/'), u.length,"
             "  window.fromBlob, o.k, r.headers.get('content-type')].join(' ');"
             " URL.revokeObjectURL(j); fetch(j).catch(function(e){ document.getElementById('y').textContent = e.name; });"
             "}); });</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(1, 1000);                /* the inserted script, on the next pass */
        for (int k = 0; k < 4; k++) jsdom_requests();
        oks("a blob: address is answered from its Blob, for a script and a fetch alike",
            content_of(dom_by_id(&page, "x")), "0 59 7 1 application/json");
        oks("until it is revoked, and never from the network", content_of(dom_by_id(&page, "y")), "TypeError");
        oks("so nothing was sent", asked, "");
        load("<body><script>navigator.sendBeacon('/b', new Blob(['a=1'], { type: 'application/x-www-form-urlencoded' }));"
             "</script></body>");
        run_scripts(&page, err, (int)sizeof(err), 0);
        jsdom_requests();
        oks("and sendBeacon sends a Blob as its bytes, with its type", asked,
            "POST https://site.test/b a=1 application/x-www-form-urlencoded");
        jsdom_request_with(0);
        jsdom_at("");
    }

    oks("Unicode survives markup, attributes and script changes",
        titled("<body><p title='caf&eacute;' id=p>&#x1f600;&mdash;&#x03a9;</p><textarea></textarea><script>"
               "var tag=document.querySelector('p'),area=document.querySelector('textarea');area.innerHTML='&eacute;';"
               "document.title=[tag.textContent==='\\ud83d\\ude00\\u2014\\u03a9',"
               "tag.getAttribute('title')==='caf\\u00e9',area.textContent==='\\u00e9'].join(' ');</script>"),
        "true true true");
    oks("markup tracks keep live labels, cue identity and order beside programmatic tracks",
        titled("<body><video id=film><track id=cap kind=captions srclang=en label=English></video><script>"
               "var media=document.querySelector('video'),el=document.querySelector('track'),t=el.track;"
               "var cue=new VTTCue(0,3,'test');t.mode='hidden';t.addCue(cue);t.addCue(cue);"
               "var extra=media.addTextTrack('metadata');el.label='New';"
               "var r=[t===el.track,t===media.textTracks[0],t.label,t.language,t.kind,t.cues.length,"
               "media.textTracks.getTrackById('cap')===t,el.readyState===HTMLTrackElement.NONE];"
               "el.remove();r.push(media.textTracks.length,media.textTracks[0]===extra);"
               "media.appendChild(el);r.push(media.textTracks[0].cues[0]===cue);document.title=r.join(' ');</script>"),
        "true true New en captions 1 true true 1 true true");
    oks("DOM iterators find the first matching node and stop there",
        titled("<body><b>A</b><b>B</b><b>C</b><script>"
               "var seen=0,iter=document.querySelectorAll('b').values();"
               "var match=iter.find(function(el,i){seen++;return i===1 && el.textContent==='B'});"
               "document.title=[match.textContent,seen,iter instanceof Iterator].join(' ');</script>"),
        "B 2 true");
    oks("iterators stay lazy and close an infinite source on early return",
        titled("<script>var pulls=0,numReturns=0;"
               "var src=Iterator.from({next(){return {value:++pulls,done:false}},"
               "return(){numReturns++;return {done:true}}});"
               "var chain=src.drop(1).map((v,i)=>v+i).filter(x=>x>3).take(2);"
               "var before=pulls,vals=chain.toArray();"
               "document.title=[before,vals.join(','),pulls,numReturns,chain.next().done].join(' ');</script>"),
        "0 4,6 4 1 true");
    oks("iterator reduction, short circuits, flattening and cleanup after a throw",
        titled("<script>var numReturns=0, caught='';"
               "try {Iterator.from({next(){return {value:1}},return(){numReturns++;return {done:true}}})"
               ".map(function(){throw 'stop'}).next()}catch(e){caught=e}"
               "var sum=Iterator.from([1,2]).flatMap(v=>[v,v+1]).reduce((a,b)=>a+b);"
               "var list=[];Iterator.from('ab').forEach((x,i)=>list.push(x+i));"
               "document.title=[sum,numReturns,caught,list.join(','),[1,2].values().some(v=>v===2),"
               "new Set([3,4]).values().every(x=>x>2)].join(' ');</script>"),
        "8 1 stop a0,b1 true true");

    /* --- named characters ---------------------------------------------------
     *
     * Thirty-six names were known, and MSN's weather read "&lrm;72". Every
     * name the standard has is (entities.h), as written, and only the old
     * ones without their semicolon. */
    oks("every named character is read, as written, and only the old names without a semicolon",
        titled("<body><p id=e>a&lrm;b &Eacute;&eacute; &amp &copy2 &notit; &AMP; &Notequaltilde; &bogus; &DoubleRightArrow;"
               "&mdash x</p><script>document.title = document.getElementById('e').textContent;</script></body>"),
        "a\xe2\x80\x8e" "b \xc3\x89\xc3\xa9 & \xc2\xa9" "2 \xc2\xacit; & &Notequaltilde; &bogus; \xe2\x87\x92&mdash x");

    /* --- the collector (jsgc.h) -----------------------------------------------
     *
     * The lists of a page's listeners, timers and observers are in the region,
     * held from the browser's own data; a page that makes much and drops it
     * keeps them all. So does a worker, whose context's own record is in
     * memory from malloc, looked through as the context being collected. */
    {
        load("<body><p id=out></p><script>var heard = [], bs = document.getElementsByTagName('b' + 'ig'.slice(2));"
             "document.addEventListener('ping', function (e) { heard.push('ping ' + e.detail.word); });"
             "new MutationObserver(function (records) { heard.push('changed ' + records.length); })"
             ".observe(document.getElementById('out'), { childList: true });"
             "setTimeout(function () { heard.push('timer ' + ['a', 'b'].join('')); }, 20);"
             "for (var j = 0; j < 400; j++) { var junk = 'w'.repeat(100000) + j; }"
             "document.dispatchEvent(new CustomEvent('ping', { detail: { word: 'pong' } }));"
             "document.getElementById('out').appendChild(document.createElement('b'));"
             "setTimeout(function () { heard.push('bs ' + bs.length); document.title = heard.join(', '); }, 60);</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        pump_until(3, 2000);
        oks("a page that makes 80 megabytes and drops them keeps its listeners, timers, observers and live lists",
            page.title >= 0 ? page.arena + page.title : "", "ping pong, changed 1, timer ab, bs 1");
        ok("and the collector ran, and gave the drops back", jd_J.gc_runs >= 3 && jd_J.allocated < 40u * 1024 * 1024);
    }
    {
        /* Drop snapshots on an open page while retaining one of each kind. */
        oks("a page builds live and static lists before closing",
            titled("<body><b>first</b><script>var live=document.getElementsByTagName('b');"
                   "var total=live.length; for(var i=0;i<70;i++) total+=document.querySelectorAll('b').length;"
                   "document.title=String(total);</script></body>"), "71");
        const char *many = "var saved=document.querySelectorAll('b');"
            "for(var j=0;j<12000;j++) document.querySelectorAll('b');"
            "document.body.appendChild(document.createElement('b'));";
        js_gc(&jd_J);
        u32 before = jd_J.allocated;
        int ran = js_run(&jd_J, many, (u32)strlen(many));
        js_gc(&jd_J);
        ok("discarded query results do not accumulate on an open page",
           ran && jd_J.allocated < before + 512 * 1024);
        const char *check = "saved.length===1 && live.length===2 && saved[0]===live[0]";
        jval result = js_undef();
        ok("collection preserves retained snapshots and live lists",
           js_eval_text(&jd_J, check, (u32)strlen(check), &result) && js_to_bool(result));
        jsdom_close();
        ok("closing releases the list cache and the script region",
           !jd_recent_lists[0] && !jd_list_next && !jd_J.chunks);
        oks("the next page starts with its own lists",
            titled("<body><b>second</b><b>third</b><script>"
                   "document.title=document.getElementsByTagName('b').length+' '+document.querySelectorAll('b')[0].textContent;"
                   "</script></body>"), "2 second");
    }
    {
        load("<body><script>var src = \"var keep = { a: [1, 2, 3], s: 'ke' + 'pt' };"
             " for (var j = 0; j < 250; j++) { var junk = 'v'.repeat(100000) + j; }"
             " postMessage(keep.s + keep.a.join(''));\";"
             "var w = new Worker(URL.createObjectURL(new Blob([src])));"
             "w.onmessage = function (e) { document.title = 'worker ' + e.data; };</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        /* Ten seconds, not three: under QEMU the worker's churn took longer
           than three once the page tests before it had grown (0.121.0). */
        pump_until(3, 10000);
        oks("and a worker that makes 50 megabytes and drops them keeps its own",
            page.title >= 0 ? page.arena + page.title : "", "worker kept123");
    }

    /* --- who is asking (fetch.h, Referer) -----------------------------------
     *
     * The Referrer Policy's default and the others a page can ask for: the
     * whole address to the same site, the origin to another, nothing from
     * https to http, and never a fragment or a user name. */
    {
        static char got[URL_TEXT * 4];
        static const struct { const char *from, *to, *policy, *want; } R[] = {
            { "https://a.test/dir/page?q=1#frag", "https://a.test/other", "", "https://a.test/dir/page?q=1" },
            { "https://a.test/dir/page?q=1#frag", "https://b.test/x", "", "https://a.test/" },
            { "https://a.test/dir/page", "http://a.test/x", "", "" },
            { "http://a.test/dir/page", "https://b.test/x", "", "http://a.test/" },
            { "https://user:secret@a.test:8443/p?x#y", "https://a.test:8443/z", "", "https://a.test:8443/p?x" },
            { "https://a.test?only=query", "https://a.test/z", "", "https://a.test/?only=query" },
            { "https://a.test/p", "https://a.test/z", "no-referrer", "" },
            { "https://a.test/p", "https://b.test/z", "same-origin", "" },
            { "https://a.test/p", "https://a.test/z", "origin", "https://a.test/" },
            { "https://a.test/p", "http://b.test/z", "unsafe-url", "https://a.test/p" },
            { "https://a.test/p", "http://b.test/z", "strict-origin", "" },
            { "https://a.test/p", "https://b.test/z", "no-referrer-when-downgrade", "https://a.test/p" },
            { "https://a.test/p", "https://b.test/z", "unknown, origin-when-cross-origin", "https://a.test/" },
            { "https://a.test/p", "https://a.test/z", "never", "" },
            { "about:blank", "https://a.test/z", "", "" },
        };
        int w = 0;
        for (int i = 0; i < (int)(sizeof(R) / sizeof(R[0])); i++) {
            url_t to;
            url_parse(R[i].to, &to);
            w_copy(web_referrer_from, sizeof(web_referrer_from), R[i].from, sizeof(web_referrer_from));
            int pol = web_policy_of(R[i].policy);
            web_referrer_policy = pol >= 0 ? pol : REF_STRICT_CROSS;
            char one[URL_TEXT];
            web_referrer_for(&to, one, sizeof(one));
            if (!same_text(one, R[i].want)) {
                for (const char *p = R[i].to; *p && w < (int)sizeof(got) - 2; p++) got[w++] = *p;
                got[w++] = '=';
                for (const char *p = one; *p && w < (int)sizeof(got) - 2; p++) got[w++] = *p;
                got[w++] = ' ';
            }
        }
        got[w] = 0;
        web_referrer_from[0] = 0;
        web_referrer_policy = REF_STRICT_CROSS;
        oks("a request's Referer is the asking page as its policy allows (those that differ)", got, "");
        jsdom_referrer("https://a.test/");
        oks("and the page sees what was sent for it as document.referrer",
            titled("<script>document.title = '[' + document.referrer + ']';</script>"), "[https://a.test/]");
        jsdom_referrer("");
        oks("or nothing, for a page nothing sent the browser to",
            titled("<script>document.title = '[' + document.referrer + ']';</script>"), "[]");
    }

    /* --- sound and video (jsmedia.h) -----------------------------------------
     *
     * A page plays the way the players on the web do: a MediaSource given to
     * a <video> by its blob: address, a SourceBuffer for each stream, the
     * segments fetched and appended, then play(). What the element tells is
     * the standard's, in its order; the pictures that come out are Windows'
     * decoding of the stream, every one, in display order (the same answers
     * as h264test and mediatest). Once it has ended, a seek to the half and
     * play() again. */
    {
        jsdom_request_with(media_request);
        jsdom_at("https://site.test/watch");
        media_nseen = 0;
        load("<body><video id=v width=320></video><script>"
             "var v = document.getElementById('v'), log = [], ms = new MediaSource(), info = [], round = 0, first;"
             "var seenFrames=0, frameErrors=0, canceled=0, counts=[], other=document.createElement('video');"
             "function observe(now,md){"
             " if(md.width!==176 || md.height!==144 || md.presentationTime>now || md.expectedDisplayTime<md.presentationTime"
             " || md.presentedFrames!==seenFrames+1 || typeof md.mediaTime!=='number') frameErrors++;"
             " counts.push(Math.round(md.mediaTime*30));seenFrames++;v.requestVideoFrameCallback(observe);}"
             "var handle=v.requestVideoFrameCallback(observe);other.cancelVideoFrameCallback(handle);"
             "v.requestVideoFrameCallback(function(){v.cancelVideoFrameCallback(later);});"
             "var later=v.requestVideoFrameCallback(function(){canceled++;});"
             "var gone=v.requestVideoFrameCallback(function(){canceled++;});v.cancelVideoFrameCallback(gone);"
             "['loadstart','durationchange','loadedmetadata','loadeddata','canplay','canplaythrough','play','playing',"
             " 'waiting','seeking','seeked','timeupdate','pause','ended','resize','error','emptied','abort'].forEach(function (e) {"
             " v.addEventListener(e, function () { if (e !== 'timeupdate' || log[log.length - 1] !== 'timeupdate') log.push(e); }); });"
             "v.addEventListener('seeked', function () { log.push(v.currentTime.toFixed(1)); });"
             "info.push(MediaSource.isTypeSupported('video/mp4; codecs=\"avc1.4d401e\"'),"
             " MediaSource.isTypeSupported('video/webm; codecs=\"vp9\"'), MediaSource.isTypeSupported('audio/mp4; codecs=\"mp4a.40.2\"'),"
             " v.canPlayType('video/mp4; codecs=\"avc1.42E01E, mp4a.40.2\"'), v.canPlayType('video/mp4'), '[' + v.canPlayType('video/webm') + ']',"
             " ms.readyState, v.readyState, v.paused, isNaN(v.duration));"
             "function get(u) { return fetch(u).then(function (r) { return r.arrayBuffer(); }); }"
             "function append(sb, u) { return get(u).then(function (b) { return new Promise(function (ok) {"
             " sb.addEventListener('updateend', function f() { sb.removeEventListener('updateend', f); ok(); }); sb.appendBuffer(b); }); }); }"
             "ms.addEventListener('sourceopen', function () {"
             " info.push(ms.readyState, ms.sourceBuffers.length);"
             " var vb = ms.addSourceBuffer('video/mp4; codecs=\"avc1.4d401e\"'), ab = ms.addSourceBuffer('audio/mp4; codecs=\"mp4a.40.2\"');"
             " info.push(ms.sourceBuffers.length, ms.sourceBuffers[1] === ab, vb.updating, vb.mode);"
             " append(vb, '/v-init').then(function () { return append(ab, '/a-init'); }).then(function () {"
             "  info.push(v.readyState, v.videoWidth, v.videoHeight); return append(vb, '/v-media'); })"
             " .then(function () { return append(ab, '/a-media'); }).then(function () {"
             "  info.push(vb.buffered.length, vb.buffered.end(0).toFixed(2), ab.buffered.end(0).toFixed(2), v.buffered.end(0).toFixed(2));"
             "  ms.endOfStream(); info.push(ms.readyState, v.duration.toFixed(2));"
             "  return v.play(); }).then(function () { log.push('resolved'); });"
             "});"
             "v.addEventListener('ended', function () { var q = v.getVideoPlaybackQuality();"
             " var line = info.join(' ') + '|' + log.join(',') + '|' + [v.currentTime.toFixed(2), v.paused, v.ended,"
             " q.totalVideoFrames, q.droppedVideoFrames].join(' ');"
             " if (++round === 1) { first = line; log = []; info = []; v.fastSeek(0.5); v.play(); return; }"
             " document.title = 'done|' + first + '#' + line; });"
             "v.src = URL.createObjectURL(ms);"
             "</script></body>");
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        media_passes(600);
        const char *said_media = page.title >= 0 ? page.arena + page.title : "";
        oks("a page's MediaSource plays in a <video>: what is supported, the buffers, then what the element tells, in order",
            said_media,
            "done|true false true probably maybe [] closed 0 true true open 0 2 true false segments 1 176 144 1 1.00 1.02 1.00 ended 1.02"
            "|loadstart,loadedmetadata,resize,loadeddata,canplay,canplaythrough,durationchange,play,playing,resolved,timeupdate,pause,ended"
            "|1.02 true true 30 0"
            "#|seeking,play,waiting,timeupdate,seeked,0.5,canplay,playing,canplaythrough,timeupdate,pause,ended|1.02 true true 45 0");
        int inorder = media_nseen == MEDIA_VIDEO_FRAMES + 15;
        for (int i = 0; i < media_nseen && inorder; i++) if (media_seen[i] != (i < 30 ? i : i - 15)) inorder = 0;
        ok("every picture it showed is Windows' decoding of it, in display order, and after the seek from the half on", inorder);
        if (!inorder) { puts("          seen:"); for (int i = 0; i < media_nseen; i++) { putc(' '); putn(media_seen[i]); } putc('\n'); }

        const char *check_frames =
            "seenFrames===45 && frameErrors===0 && counts[0]===0 && counts[29]===29 && counts[30]===15 && counts[44]===29";
        jval result = js_undef();
        ok("video callbacks give decoded timestamps, dimensions and frame counts across a seek",
           js_eval_text(&jd_J, check_frames, (u32)strlen(check_frames), &result) && js_to_bool(result));
        const char *check_cancel = "canceled===0";
        ok("frame cancellation is scoped to the video and can cancel a later handler during dispatch",
           js_eval_text(&jd_J, check_cancel, (u32)strlen(check_cancel), &result) && js_to_bool(result));
        ok("the last subscription waits for another picture without a busy loop",
           jd_video_count == 1 && !jd_video_due() && !jd_video_dispatch());
        jsdom_close();
        ok("navigation releases outstanding video callbacks", !jd_video_count && !jd_video_requests[0].id);

        titled("<body><audio id=v></audio><script>"
               "var v=document.getElementById('v'),ms=new MediaSource(),r=[];"
               "ms.onsourceopen=function(){var sb=ms.addSourceBuffer('audio/mp4'),step=0,end;"
               "function send(url){fetch(url).then(function(x){return x.arrayBuffer()}).then(function(b){sb.appendBuffer(b)})}"
               "sb.onupdateend=function(){step++;if(step===1){send('/a-media');return}"
               "if(step===2){end=sb.buffered.end(0);sb.mode='sequence';send('/a-media');return}"
               "if(step===3){r.push(sb.mode,sb.buffered.length,Math.abs(sb.buffered.end(0)-2*end)<.001,"
               "Math.abs(sb.timestampOffset-end)<.001);sb.timestampOffset=20;send('/a-media');return}"
               "if(step===4){r.push(sb.buffered.length,sb.buffered.start(1));sb.abort();send('/a-media');return}"
               "r.push(Math.abs(sb.buffered.end(1)-20-2*end)<.001);sb.mode='segments';"
               "r.push(sb.mode);document.title=r.join(' ')};send('/a-init')};"
               "v.src=URL.createObjectURL(ms)</script></body>");
        media_passes(65);
        oks("sequence mode joins a repeated audio fragment and respects an explicit restart and abort",
            page.title >= 0 ? page.arena + page.title : "",
            "sequence 1 true true 2 20 true segments");

        titled("<body><audio id=v></audio><script>"
               "var v=document.getElementById('v'),ms=new MediaSource(),r=[];"
               "ms.onsourceopen=function(){ms.duration=Infinity;ms.setLiveSeekableRange(20,80);"
               "var sb=ms.addSourceBuffer('audio/mp4'),step=0;"
               "function send(url){fetch(url).then(function(x){return x.arrayBuffer()}).then(function(b){sb.appendBuffer(b)})}"
               "sb.onupdateend=function(){if(step++===0){"
               "r.push(v.seekable.start(0),v.seekable.end(0));"
               "try{ms.setLiveSeekableRange(9,8)}catch(e){r.push(e.name)}"
               "sb.timestampOffset=10;sb.appendWindowStart=10.2;sb.appendWindowEnd=10.7;send('/a-media');return}"
               "r.push(sb.buffered.length,sb.buffered.start(0)>=10.2,sb.buffered.end(0)<=10.7,"
               "sb.buffered.end(0)-sb.buffered.start(0)>0.4,v.seekable.start(0)===sb.buffered.start(0),v.seekable.end(0));"
               "ms.clearLiveSeekableRange();r.push(v.seekable.start(0),v.seekable.end(0)===sb.buffered.end(0));"
               "ms.duration=120;r.push(v.seekable.end(0));document.title=r.join(' ')};send('/a-init')};"
               "v.src=URL.createObjectURL(ms)</script></body>");
        media_passes(50);
        oks("live ranges include buffered media and append windows clip samples after their offset",
            page.title >= 0 ? page.arena + page.title : "",
            "20 80 TypeError 1 true true true true 80 0 true 120");
        titled("<body><video id=v></video><script>"
               "var v=document.getElementById('v'),ms=new MediaSource(),r=[];"
               "ms.onsourceopen=function(){var sb=ms.addSourceBuffer('video/mp4'),first=true;"
               "sb.appendWindowStart=2;sb.appendWindowEnd=3;"
               "sb.onupdatestart=function(){r.push('start');if(!first)return;first=false;"
               "try{sb.appendWindowEnd=9}catch(e){r.push(e.name)}"
               "sb.abort();r.push(sb.appendWindowStart,sb.appendWindowEnd===Infinity);"
               "sb.appendBuffer(new Uint8Array(4))};"
               "sb.onabort=function(){r.push('abort')};sb.onupdate=function(){r.push('update')};"
               "sb.onupdateend=function(){r.push('end');document.title=r.join(' ')};"
               "sb.appendBuffer(new Uint8Array(4))};v.src=URL.createObjectURL(ms)</script></body>");
        media_passes(20);
        oks("abort during updatestart resets clipping and preserves the next append's events",
            page.title >= 0 ? page.arena + page.title : "",
            "start InvalidStateError 0 true abort end start update end");

        /* What is not MP4 is an error, told as the standard tells it. */
        oks("before it is open a MediaSource takes no buffer and no duration",
            titled("<body><video id=v></video><script>var v = document.getElementById('v'), ms = new MediaSource(), r = [];"
                   "ms.onsourceopen = function () { var sb = ms.addSourceBuffer('video/mp4');"
                   " sb.onerror = function () { r.push('error'); }; sb.onupdateend = function () { r.push('updateend', ms.readyState); };"
                   " v.onerror = function () { r.push('element', v.error.code, v.error instanceof MediaError, MediaError.MEDIA_ERR_DECODE);"
                   "  try { sb.appendBuffer(new Uint8Array(4)); } catch (e) { r.push(e.name); } document.title = 'done ' + r.join(' '); };"
                   " sb.appendBuffer(new Uint8Array([0, 0, 0, 16, 109, 111, 111, 102, 1, 2, 3, 4, 5, 6, 7, 8])); };"
                   "try { ms.addSourceBuffer('video/mp4'); } catch (e) { r.push(e.name); }"
                   "try { ms.duration = 5; } catch (e) { r.push(e.name); }"
                   "document.title = r.join(' '); v.src = URL.createObjectURL(ms);</script></body>"),
            "InvalidStateError InvalidStateError");
        media_passes(20);
        oks("and an append that is not MP4 is an error on the buffer, ends the stream and gives the element a decode error",
            page.title >= 0 ? page.arena + page.title : "",
            "done InvalidStateError InvalidStateError error updateend ended element 3 true 3 InvalidStateError");
        titled("<body><video id=v></video><script>var v = document.getElementById('v'), ms = new MediaSource(), r = [];"
               "ms.onsourceopen = function () { try { ms.addSourceBuffer('video/webm; codecs=\"vp9\"'); } catch (e) { r.push(e.name); }"
               " var sb = ms.addSourceBuffer('audio/mp4; codecs=\"mp4a.40.2\"'); r.push(sb.buffered.length);"
               " try { sb.buffered.start(0); } catch (e) { r.push(e.name); }"
               " ms.removeSourceBuffer(sb); r.push(ms.sourceBuffers.length);"
               " try { sb.appendBuffer(new Uint8Array(1)); } catch (e) { r.push(e.name); }"
               " v.removeAttribute('src'); v.load(); };"
               "ms.onsourceclose = function () { r.push('closed', ms.readyState); document.title = 'done ' + r.join(' '); };"
               "v.src = URL.createObjectURL(ms);</script></body>");
        media_passes(20);
        oks("a type it does not play is refused, TimeRanges say what is out of range, and a load lets the MediaSource go",
            page.title >= 0 ? page.arena + page.title : "",
            "done NotSupportedError 0 IndexSizeError 0 InvalidStateError closed closed");
        titled("<body><video id=v src=/clip.mp4></video><script>var v = document.getElementById('v');"
               "v.load(); v.play().catch(function (e) { document.title = ['done', e.name, v.error && v.error.code, v.networkState].join(' '); });"
               "</script></body>");
        media_passes(20);
        oks("and a src that names something that is not MP4 is refused, and says so", page.title >= 0 ? page.arena + page.title : "",
            "done NotSupportedError 4 3");
        titled("<body><video id=v muted><source src='' ><source id=bad src=/clip.mp4>"
               "<source src=/skip.webm type=video/webm><source src=/file.mp4 type=video/mp4></video>"
               "<script>var v=document.getElementById('v'), misses=0;v.volume=0.5;"
               "document.getElementById('bad').addEventListener('error',function(){misses++});"
               "v.play().then(function(){document.title=['done',misses,v.videoWidth,v.muted,v.volume,"
               "v.currentSrc.endsWith('/file.mp4')].join(' ')});"
               "</script></body>");
        media_passes(80);
        oks("a failed source falls through without rejecting play or losing volume",
            page.title >= 0 ? page.arena + page.title : "", "done 1 176 true 0.5 true");

        /* A file named as the src, as most pages name one: asked for by
           ranges, its pictures and its sound in one, played to the end. */
        media_nseen = 0;
        media_asks = 0;
        titled("<body><video id=v src=/file.mp4></video><script>var v = document.getElementById('v'), log = [];"
               "['loadstart','durationchange','loadedmetadata','loadeddata','canplay','canplaythrough','play','playing',"
               " 'waiting','timeupdate','pause','ended','resize','error'].forEach(function (e) {"
               " v.addEventListener(e, function () { if (e !== 'timeupdate' || log[log.length - 1] !== 'timeupdate') log.push(e); }); });"
               "v.addEventListener('loadedmetadata', function () { log.push(v.duration.toFixed(2), v.videoWidth); v.play(); });"
               "v.addEventListener('ended', function () { document.title = 'done ' + log.join(',') + ' ' + v.currentTime.toFixed(2); });"
               "</script></body>");
        media_passes(200);
        oks("a file named as the src plays: fetched by ranges, told as the standard tells it, to its end",
            page.title >= 0 ? page.arena + page.title : "",
            "done loadstart,durationchange,loadedmetadata,1.02,176,resize,play,waiting,loadeddata,canplay,playing,"
            "canplaythrough,timeupdate,pause,ended 1.02");
        inorder = media_nseen == MEDIA_VIDEO_FRAMES;
        for (int i = 0; i < media_nseen && inorder; i++) if (media_seen[i] != i) inorder = 0;
        ok("every picture of it Windows' decoding, in order, asked for in more than one stretch", inorder && media_asks >= 2);
        titled("<body><video autoplay muted src=/file.mp4></video><audio autoplay src=/file.mp4></audio>"
               "<button id=swap onclick=\"document.title=String(changes);a.volume=0;v.muted=false;\">swap</button>"
               "<button id=clear onclick=\"v.src='';a.volume=0.5;\">clear</button>"
               "<script>var v=document.querySelector('video'), a=document.querySelector('audio'), changes=0;"
               "a.addEventListener('volumechange',function(){changes++});a.volume=1;</script></body>");
        media_passes(12);
        ok("a muted preview leaves the card for an audible player",
           jd_media_sound_owner == 1 && jd_media[0].m.playing && jd_media[1].m.playing);
        jsdom_click(dom_by_id(&page, "swap"));
        oks("setting the default volume to one does not announce a change",
            page.title >= 0 ? page.arena + page.title : "", "0");
        media_passes(5);
        ok("zero volume gives the other player the card", jd_media_sound_owner == 0);
        jsdom_click(dom_by_id(&page, "clear"));
        media_passes(5);
        ok("clearing a playing source returns the card", jd_media_sound_owner == 1);
        titled("<body><video controls src=/file.mp4></video><audio controls src=/file.mp4></audio></body>");
        media_passes(8);
        ok("the controls can reach both players and wrap", jd_player_next(-1)==0 &&
           jd_player_next(0)==1 && jd_player_next(1)==0);
        jd_player_command(0, JM_TOGGLE);
        jd_player_command(0, JM_LESS);
        jd_player_command(0, JM_MUTE);
        ok("starting, lowering volume and muting leave the other player paused",
           !jd_media[0].paused && jd_media[0].m.muted && jd_media[0].m.volume == 0.9 && jd_media[1].paused);
        jd_player_command(0, JM_MORE);
        jd_player_command(0, JM_TOGGLE);
        jd_player_command(0, JM_FORWARD);
        ok("raising volume unmutes and skipping ahead stops at the duration",
           jd_media[0].paused && !jd_media[0].m.muted && jd_media[0].m.volume == 1 &&
           jd_media[0].seek_to > 0 && jd_media[0].seek_to == jd_media[0].m.duration);
        jd_player_command(0, JM_BACK);
        ok("skipping back stops at zero", jd_media[0].seek_to == 0);
        oks("PCM WAVE is a file source, not a MediaSource segment",
            titled("<script>document.title=new Audio().canPlayType('audio/wav')+' '+MediaSource.isTypeSupported('audio/wav');</script>"),
            "maybe false");
        oks("media types accept spaced parameters and skip quoted metadata",
            titled("<script>document.title=new Audio().canPlayType('video/mp4; note=\"a;b\"; codecs = \"avc1.64001F, mp4a.40.2\"');</script>"),
            "probably");
        oks("malformed codecs and unsupported raw AAC cannot claim playback",
            titled("<script>document.title=['video/mp4; codecs=\"avc1.42001e;bad\"','video/mp4; codecs=avc1.4',"
                   "'video/mp4; codecs=avc1.42zzzz','audio/aac','video/mp4; codecs=\"avc1.64001f'].some("
                   "function(t){return MediaSource.isTypeSupported(t)})</script>"), "false");
        if (!inorder) { puts("          seen:"); for (int i = 0; i < media_nseen; i++) { putc(' '); putn(media_seen[i]); } putc('\n'); }
        jsdom_request_with(0);
        jsdom_at("");
    }

    /* --- a page that uses up its memory ---------------------------------------
     *
     * At the cap a string or a property came back as nothing, and places that
     * used it without asking took the browser down with the page. The script
     * stops and says why; the browser goes on; and the page's handlers do not
     * run again, each of which would only have run out again. */
    {
        load("<body><p id=out>no</p><script>"
             "document.addEventListener('click', function(){"
             " document.getElementById('out').textContent = 'ran ' + {}.a; });"
             "var o = {}; for (var i = 0; ; i++) o['key number ' + i] = 'value ' + i;"
             "</script></body>");
        /* Memory is what is asked about, so the clock (js_tick) is not let
           stop the loop first, as it did in the collector's stress build. */
        script_time_cap = 0;
        char err[128];
        run_scripts(&page, err, (int)sizeof(err), 0);
        script_time_cap = -1;
        int said = 0;
        for (int i = 0; err[i]; i++)
            if (err[i] == 'm' && err[i + 1] == 'e' && err[i + 2] == 'm') said = 1;
        ok("a page whose script uses up its memory stops it, and says so, and this is still here", said);
        if (!said) { puts("          it said: "); puts(err); putc('\n'); }
        jsdom_click(dom_by_id(&page, "out"));
        oks("and its handlers do not run again", content_of(dom_by_id(&page, "out")), "no");
        ok("nor is it woken for timers", jsdom_next_due() < 0);
    }

    puts(failed ? "PAGETEST_FAIL\n" : "PAGETEST_PASS\n");
    return failed;
}
