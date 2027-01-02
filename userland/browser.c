/* A web browser.
 *
 * It fetches a page over a TCP connection this system implements, builds a
 * tree out of the HTML, reads the style sheets the page asks for, works out
 * what every element ends up looking like, lays that out against the width
 * of its own window, and draws it with letterforms this project drew.
 * Nothing in that sentence comes from anywhere else.
 *
 * It used to have no CSS at all, and drew pages the way pages were drawn
 * before there was any: headings bigger, links blue, one column. That is a
 * defensible answer for a document and the wrong one for the web as it is,
 * where the difference between a menu and a list of links, or between a
 * sidebar and the article, exists only in a style sheet. Without one a page
 * is not simplified. It is read in the wrong order, and the reader is not
 * told that is what is happening.
 *
 * https works, which took a certificate parser, a big integer library, two
 * key exchanges and a root store to say so. None of it is borrowed either.
 *
 * The status line says "encrypted" or "NOT encrypted" in words rather than
 * drawing a padlock, because a padlock is a picture people have learned to
 * read as a promise about the site. What this can promise is narrower and
 * worth being exact about: the bytes came from whoever holds the name that
 * was typed, proved by a signature chaining to an authority this machine
 * was built trusting. It says nothing about whether the site is honest.
 */
#include "zelr.h"
#include "draw.h"
#include "ui.h"
#include "web.h"
#include "fetch.h"
#include "sites.h"
#include "dom.h"
#include "css.h"
#include "layout.h"
#include "responsive.h"
#include "deflate.h"  /* Shared scratch tables outside per-tab state. */
static void movie_poll(void *context);
static void movie_sound_poll(void *context);
#define JS_AUDIO_POLL(J) movie_sound_poll(J)
#define JS_PLAYBACK_POLL(J) movie_poll(J)

/* All page code runs on this one event loop. The script engine keeps
   pointers to its own globals, so restore those roots at the same addresses
   between events. The allocator, window, cookie jars and browser settings
   are shared. The large trees and JavaScript allocations stay in place. */
#define TAB_STATE_BEGIN _Pragma("clang section data=\".data.zelr_tab\" bss=\".bss.zelr_tab\"")
#define TAB_STATE_END   _Pragma("clang section data=\"\" bss=\"\"")
TAB_STATE_BEGIN
#include "jsdom.h"
TAB_STATE_END
#include "png.h"
#include "jpeg.h"
#include "gif.h"
#include "webp.h"
#include "svg.h"

/* --- how much room there is ----------------------------------------------
 *
 * These are fixed rather than grown. There is an allocator now — the
 * JavaScript engine below uses it, in quarter megabyte chunks — but the
 * buffers a page is read into are decided once and reused for every page,
 * because a browser that allocated per page would be a browser whose
 * failure to show one depended on which one it showed before. They are
 * sized for a real page: a few hundred kilobytes of source, a handful of
 * style sheets, a few thousand words on the screen.
 *
 * "A real page" was measured rather than guessed, and it is larger than it
 * sounds. An encyclopaedia article is six hundred and seventy kilobytes of
 * html; an ordinary article on an ordinary site is two hundred and forty.
 * At three hundred and twenty the first of those did not fit, and what it
 * looked like was not a page cut short -- it was "the fetch failed",
 * because the page arrives compressed and a decompression that runs out of
 * room fails whole. So: a megabyte, and a decompression that runs out of
 * room now keeps what it has. Then three, and now eight: a streaming
 * service's front page is 3.2 megabytes of html once unpacked, most of it
 * the data its script draws from, and the buffer is mapped, so a page pays
 * only for what it uses (the comment above `src`). */
#define SRC_MAX    (8 * 1024 * 1024)
/* The bar of buttons and the address across the top of the window. */
#define BAR_H (UI_PAD + UI_BTN_H + UI_PAD)
#define TAB_H 32
#define TOOLBAR_H (BAR_H + (tab_count > 1 || private_tab ? TAB_H : 0))
#define DOC_ARENA  (2 * SRC_MAX)
/* A sheet may be 4 MB: Ubuntu's is 1.1 MB, and cut at a megabyte the rule
   that hides its six notices was never read, so all six were drawn. The
   buffer is mapped, and the copy with its addresses made whole is as big
   as the biggest sheet read (sheet_abs), so a page pays for what it reads. */
#define CSS_MAX    (4 * 1024 * 1024)
/* Style sheets a page may link. A site built in pieces links one per
   piece: The Verge links sixty-six, and the rule that keeps its menu drawer
   shut until it is opened was in one past the fortieth, so the drawer and
   the logo inside it were drawn across the page. */
#define SHEETS_MAX 96

/* A script the page did not bring with it. One buffer, reused: each is run
   the moment it arrives, so there is never more than one in hand. The limit
   on how many are followed is the same argument as for sheets -- every one
   is another round trip -- and it is said out loud when it is reached.
 *
 * It was 128 kilobytes and eight files, and a site's bundle is not that: The
 * Verge's two largest are 940 and 890 kilobytes, Instagram's is 3.9
 * megabytes, and fifty files is ordinary. A script cut off at the limit was
 * run anyway and stopped on a syntax error in its middle, which is what
 * Microsoft, Instagram, Yahoo, ESPN, IMDb and Spotify reported. Now the buffer
 * is mapped, so a page pays for the size of what it fetched, and one that
 * does not fit is not run at all. What running one costs is many times its
 * size again, in the engine's tree of it, which lives as long as the page:
 * whether the machine has that is asked before each one runs (jsdom.h,
 * jd_room_for), which on a 64 megabyte machine is about a quarter of a
 * megabyte of script and on a 256 megabyte one several; SCRIPTS_BYTES is a
 * ceiling on what a page's files come to together whatever the machine.
 *
 * A page of modules is many small files rather than a few large ones:
 * GitHub's home page asked for more than 64, and more than 6 megabytes of
 * them together, and the rest would not come. So a page may have 1024 files
 * and 16 megabytes -- X's is past 300 modules, and its imports past the
 * 256th were refused as names that could not be resolved -- and whether the
 * machine can run each one is still asked before it runs (jd_room_for). */
#define SCRIPT_MAX    (16 * 1024 * 1024)
#define SCRIPTS_MAX   1024
#define SCRIPTS_BYTES (16 * 1024 * 1024)

/* And what a script asks for while the page is up. Its own buffer, because
   a reply arriving must not write over the text of the script that asked
   for it -- which is exactly what sharing one would do. Mapped, and as large
   as a script file, because what a page's fetch asks for is as often a
   megabyte of JSON as a line of text, and a reply cut short is JSON that
   will not parse. */
#define REPLY_MAX   (4 * 1024 * 1024)

/* How many a page may make. A page in a loop asking forever is a page
   that holds the machine on the network rather than on the processor,
   and neither is somewhere to leave it. */
#define ASKS_MAX    64
#define HIST_MAX   40

/* The five big things -- the page's source, a sheet's, the tree, the style
   sheet and the laid out page, twenty megabytes between them -- are mapped
   when the browser starts rather than declared, because a declared array
   is memory the loader hands over whole before the first instruction, and a
   mapping is paid for a page at a time as it is used (map, sdk/zelr.h). A
   small page touches a small part of each. Declared, they grew past what
   a 64 megabyte machine had left with a terminal and a calculator open,
   and the browser did not start at all. */
static char *src;
static char *cssbuf;
static char *scriptbuf;              /* mapped, SCRIPT_MAX */
static char *replybuf;               /* mapped, REPLY_MAX */
TAB_STATE_BEGIN
static int  scripts_outside;
static int  scripts_bytes;           /* what they came to, for SCRIPTS_BYTES */
static int  asks_made;

static ddoc   *doc_mem;
static csheet *sheet_mem;
static cindex index_;
static ldoc   *page_mem;
#define doc   (*doc_mem)
#define sheet (*sheet_mem)
#define page  (*page_mem)
static cmatch match;
static cinline inl[DOM_NODES];
TAB_STATE_END

typedef struct { char text[URL_TEXT]; int scroll, recoverable; } hist_t;
#define TAB_MAX 8
#define OPTIONS_ADDRESS "about:settings"
typedef struct {
    struct tab_world *world;
    hist_t *entries;
    int count, at, priv, pending, zoom;
    char name[96];
    char *draft;       /* unsubmitted address, never part of history */
    int cursor;
    jstore session;
} browser_tab;
static hist_t first_history[HIST_MAX];
static hist_t *hist = first_history;
static browser_tab tabs[TAB_MAX];
static int tab_count = 1, tab_index, private_tab;
enum { TAB_NEW = TAB_MAX, TAB_PRIVATE, TAB_CLOSE, TAB_REOPEN, TAB_BACKGROUND, TAB_DUPLICATE, TAB_DISMISS };
static int tab_held = -1, tab_middle = -1, tab_close_hit, tab_focus;
static int links_in_tabs = 1;
/* Compact regular navigation records only. No forms, POST bodies, cookies
   or session storage in the undo list. */
typedef struct {
    int count, at, zoom, bytes;
    int pos[HIST_MAX];
    char urls[];
} closed_tab;
static closed_tab *recent[TAB_MAX];
static int recent_count;
static int tab_request = -1;
static char tab_url[URL_TEXT], tab_label[96];
static cookie_t spare_jar[CK_MAX];
static jstore spare_local;
static int private_count;
static int remember_visits = 1;

/* Browser diagnostics go to the serial console. Keep private addresses,
   suggestions, titles and selection text out of those messages. */
static void browser_log(const char *text) { if (!private_tab) puts(text); }
#define puts browser_log
static int    hist_n, hist_at = -1;

TAB_STATE_BEGIN
static url_t    here;
/* Where the page's own addresses start from: its first <base href> when it
   has one, resolved against here, else here. PeerTube writes its scripts as
   main-7RR2Q2IV.js under <base href="/client/en-US/">, and they were asked
   for at the site's root and came back as its page. Here stays the page's
   own address (what it is, what it tells a server it came from). */
static url_t    base;
static response_t reply;

static char  title[160];
static char  status[URL_TEXT + 96];
static char  address[URL_TEXT];       /* what the bar says; the window's, below */
static int   scroll;
static int   reading, reading_scroll;  /* one plus this tab's reading root */
static int   over_link = -1;
static int   hover_node = -1;
TAB_STATE_END
static int   hover_reach[16], hover_n;   /* what :hover reaches there (css_hover_reach) */

/* The size everything relative is relative to. A page that says 1.2em means
   twenty per cent more than this, and a page that says nothing gets it. */
static int   root_px = 16, default_px = 16;

/* --- the pictures -------------------------------------------------------
 *
 * Fetched after the page is parsed and before it is laid out, because the
 * layout has to know how big each one is to leave room for it. One
 * connection at a time is all this kernel's TCP does, so they arrive one
 * after another and a page of many pictures is slow — visibly so, and
 * honestly so, rather than appearing to hang.
 *
 * A picture that will not decode is not an error: the element falls back to
 * its alt text, which is what that text is for. Only the count of what was
 * skipped is worth saying.
 *
 * A page had room for forty-eight, and a news site's front page has a
 * hundred, most of them sent far bigger than they are drawn: kept as
 * decoded, three bytes a pixel, forty-eight of those were what the memory
 * would stand. So a picture is kept at no more than PIC_KEEP along either
 * side (pic_shrink), which is still sharp drawn the width of a wide window,
 * and its natural size is what the layout, the page's script and a canvas
 * are told.
 */
#define PICS_MAX 128
#define PIC_KEEP 1280

typedef struct {
    int     node;                /* which img element */
    picture pic;                 /* its pixels, or nothing: colour times alpha */
    u8     *alpha;               /* how much of it covers what is behind, or null
                                    for a picture with no clear parts (pic_merge) */
    u32     key;                 /* the address it came from, hashed */
    int     nat_w, nat_h;        /* its size as the file has it, before pic_shrink */
} shown;

TAB_STATE_BEGIN
static shown  pics[PICS_MAX];
static int    npics;
static limage pic_sizes[PICS_MAX];
static int    npic_sizes;
static int    pics_skipped;

/* Drawings written into the page, <svg> in the markup: made from the page's
 * own tree the first time each is shown, at the size the layout gave it and
 * with transparent edges and its own colour (layout.h, lay_drawing; svg.h,
 * svg_render_tree). Kept until the page is laid out again. One that draws
 * nothing is kept as nothing, so it is not tried again every frame. */
#define DRAWINGS_MAX 256
#define DRAWINGS_BYTES (12 * 1024 * 1024)

typedef struct {
    int node, w, h;
    u32 ink;
    u8 *alpha;
    picture pic;
} drawn;

static drawn drawings[DRAWINGS_MAX];
static int   ndrawings, drawings_bytes;

static void drawings_drop(void) {
    for (int i = 0; i < ndrawings; i++) {
        picture_free(&drawings[i].pic);
        free(drawings[i].alpha);
    }
    ndrawings = 0;
    drawings_bytes = 0;
}

static const ddoc *drawn_from(void);
static int style_in_drawn(const ddoc *d, int node, cstyle *out);

/* A paint the sheet said (cstyle.fill_said), as svg.h reads one. */
static void paint_said(int said, u32 c, char *out) {
    static const char HEX[] = "0123456789abcdef";
    if (said == 2) { w_copy(out, 24, "none", 5); return; }
    if (said == 3) { w_copy(out, 24, "currentcolor", 13); return; }
    if (said != 1) { out[0] = 0; return; }
    out[0] = '#';
    for (int k = 0; k < 6; k++) out[1 + k] = HEX[(c >> (20 - 4 * k)) & 15];
    out[7] = 0;
}

static const picture *drawing_of(const litem *it, const u8 **alpha) {
    for (int i = 0; i < ndrawings; i++) {
        const drawn *dr = &drawings[i];
        if (dr->node == it->node && dr->w == it->w && dr->h == it->h
            && dr->ink == it->color) {
            *alpha = dr->alpha;
            return dr->pic.rgb ? &dr->pic : 0;
        }
    }
    if (it->w <= 0 || it->h <= 0 || ndrawings >= DRAWINGS_MAX) return 0;
    int w = it->w < SVG_MAX_SIDE ? it->w : SVG_MAX_SIDE;
    int h = it->h < SVG_MAX_SIDE ? it->h : SVG_MAX_SIDE;
    int bytes = w*h*4;
    if (drawings_bytes + bytes > DRAWINGS_BYTES) return 0;
    drawn *dr = &drawings[ndrawings++];
    dr->node = it->node;
    dr->w = it->w;
    dr->h = it->h;
    dr->ink = it->color;
    /* From what was laid out, where an icon sprite from another file has
       been put in (sprites_into) and a shadow tree is in its place. */
    const ddoc *from = drawn_from();
    /* And with the paint the page's sheet gives its root, which beats the
       root's own attributes. */
    const ddoc *src = it->node < from->count ? from : &doc;
    char fill[24] = "", stroke[24] = "";
    cstyle *st = (cstyle *)malloc(sizeof(cstyle));
    if (st && style_in_drawn(src, it->node, st)) {
        paint_said(st->fill_said, st->fill, fill);
        paint_said(st->stroke_said, st->stroke, stroke);
    }
    if (st) free(st);
    svg_root_paint(fill, stroke);
    svg_render_tree_alpha(src, it->node, w, h, &dr->pic, 0, it->color, &dr->alpha);
    *alpha = dr->alpha;
    svg_root_paint(0, 0);
    if (dr->pic.rgb) drawings_bytes += bytes;
    return dr->pic.rgb ? &dr->pic : 0;
}

/* --- background pictures ------------------------------------------------------
 *
 * A box's background-image, or the mask its colour is painted through
 * (layout.h, lbg): fetched once the page is laid out, since they take no
 * room, and drawn under the box's contents (draw_background). Each is decoded
 * twice, over black and over white, and what differs between the two is how
 * much of whatever is behind shows through: kept as the colour already
 * multiplied by that and the amount itself, a transparent icon lands on what
 * is behind it rather than on a white square. A drawing is kept as its markup
 * and made at the size it is drawn at, the last size kept. One that will not
 * decode is kept as a failure, so it is not fetched again every frame. */
#define BGPICS_MAX 128
#define BGPICS_BYTES (16 * 1024 * 1024)

typedef struct {
    u32 key;
    int keylen;                  /* the url as the page wrote it, hashed */
    int ok;
    int w, h;                    /* the picture's size, or the drawing's own */
    u8 *rgb, *a;                 /* colour times alpha, and alpha (null when opaque) */
    char *svg;                   /* a drawing's markup */
    int svglen, dw, dh;
    int target_w, target_h, top;          /* and the size its pixels were made at */
} bgpic;

static bgpic bgpics[BGPICS_MAX];
static int nbgpics, bgpics_bytes;

/* Pictures asked for and not yet come. The page used to wait for every one
   before it was shown, a server at a time; it is shown first now and each
   picture drawn as it arrives (pictures_pump), a picture element's laid out
   again, a background's only drawn. `bg` is the background's slot, or -1
   for the element `node`; `ask` the request under way, plus one. */
#define PIC_WAIT (PICS_MAX + BGPICS_MAX)
#define PIC_ACCEPT "Accept: image/webp,image/png,image/jpeg,image/gif,image/svg+xml;q=0.9,*/*;q=0.1\r\n"

typedef struct {
    int  node, bg, ask, priority;
    u32  key;                    /* the address, hashed (pic_key) */
    char url[URL_TEXT];
} pic_wait_t;

static pic_wait_t pic_wait[PIC_WAIT];
static int npic_wait;
static int pic_reorder, pic_scroll;

/* Icon sprites in files of their own: <svg><use href="/icons.svg#name"/>,
 * how GitLab and a great many design systems draw every icon. A <use> could
 * name only an element of the page, and each icon was an empty box. The
 * file is fetched as a picture is (a waiting picture whose bg is -2 less
 * its slot here), kept as markup, and put into the copy of the page that is
 * laid out (sprites_into, from page_drawn): read in under <head>, its ids
 * given the slot's prefix so they cannot meet the page's, and each <use>
 * that names it pointed at its prefixed id, where svg.h's sv_use finds it. */
#define SPRITES_MAX 8
static struct { u32 key; char *text; int len; int state; } sprites[SPRITES_MAX];   /* state 0 asked, 1 here, 2 not */
static int nsprites, sprites_here;

static void sprites_drop(void) {
    for (int i = 0; i < nsprites; i++) if (sprites[i].text) free(sprites[i].text);
    nsprites = sprites_here = 0;
}

/* A sprite's file come: kept as it is, to be read into each copy. */
static int sprite_take(int slot, const u8 *body, int len) {
    if (slot < 0 || slot >= nsprites || len <= 0) return 0;
    char *t = (char *)malloc((u32)len + 1);
    if (!t) { sprites[slot].state = 2; return 0; }
    for (int i = 0; i < len; i++) t[i] = (char)body[i];
    t[len] = 0;
    sprites[slot].text = t;
    sprites[slot].len = len;
    sprites[slot].state = 1;
    sprites_here++;
    return 1;
}

/* An address hashed, to tell a picture's source from the one before it. */
static u32 pic_key(const char *s) {
    u32 h = 2166136261u;
    for (; *s; s++) h = (h ^ (u8)*s) * 16777619u;
    return h ? h : 1;
}

static void pic_wait_add(int node, int bg, const url_t *u) {
    if (npic_wait >= PIC_WAIT) return;
    pic_wait_t *w = &pic_wait[npic_wait++];
    w->node = node;
    w->bg = bg;
    w->ask = 0;
    pic_reorder = 1;
    url_text(u, w->url, sizeof(w->url));
    w->key = pic_key(w->url);
}

/* Elements whose picture would not come or not decode, and from where: not
   asked for again every time the page is laid out, unless their source
   changes. */
#define PIC_TRIED (2 * PICS_MAX)
static struct { int node; u32 key; } pic_tried[PIC_TRIED];
static int npic_tried;
static int pics_follow_on;               /* this page's pictures are fetched (build's want_sheets) */
static int pics_moved;                   /* one went to the element that took its old one's place */

static u32 bg_hash(const char *s, int *len) {
    u32 h = 2166136261u;
    int n = 0;
    for (; s[n]; n++) h = (h ^ (u8)s[n]) * 16777619u;
    *len = n;
    return h;
}

static bgpic *bg_find(const char *url) {
    int len;
    u32 k = bg_hash(url, &len);
    for (int i = 0; i < nbgpics; i++)
        if (bgpics[i].key == k && bgpics[i].keylen == len) return &bgpics[i];
    return 0;
}

static void bg_pixels_free(bgpic *b) {
    if (b->rgb) free(b->rgb);
    if (b->a) free(b->a);
    b->rgb = b->a = 0;
}

static void bgpics_drop(void) {
    for (int i = 0; i < nbgpics; i++) {
        bg_pixels_free(&bgpics[i]);
        if (bgpics[i].svg) free(bgpics[i].svg);
        bgpics[i].svg = 0;
    }
    nbgpics = 0;
    bgpics_bytes = 0;
}

/* The same picture over black and over white, made into colour times alpha
   (left in black) and alpha, how much of what is behind it shows: null when
   none does. What differs between the two is exactly what shows through.
   Takes white's pixels; on failure, black's too. */
static int pic_merge(picture *black, picture *white, u8 **alpha) {
    *alpha = 0;
    int ok = black->rgb && white->rgb && black->w == white->w && black->h == white->h;
    int n = ok ? black->w * black->h : 0;
    u8 *a = ok ? (u8 *)malloc((u32)n) : 0;
    if (!a) {
        picture_free(black);
        picture_free(white);
        return 0;
    }
    int opaque = 1;
    for (int i = 0; i < n; i++) {
        int al = 255 - ((int)white->rgb[i * 3 + 1] - (int)black->rgb[i * 3 + 1]);
        if (al < 0) al = 0;
        if (al > 255) al = 255;
        a[i] = (u8)al;
        if (al != 255) opaque = 0;
    }
    picture_free(white);
    if (opaque) free(a);
    else *alpha = a;
    return 1;
}

static int bg_merge(picture *black, picture *white, bgpic *b) {
    u8 *a;
    if (!pic_merge(black, white, &a)) return 0;
    b->rgb = black->rgb;
    black->rgb = 0;
    b->a = a;
    b->w = b->dw = black->w;
    b->h = b->dh = black->h;
    return 1;
}

/* Whether a picture's file says it has clear parts, so that only those are
   decoded the second time pic_merge needs. */
static int pic_may_be_clear(const u8 *b, int n) {
    if (n > 26 && b[0] == 137 && b[1] == 'P') {
        if (b[25] == 4 || b[25] == 6) return 1;            /* grey or colour with alpha */
        for (int i = 8; i + 8 < n; ) {                      /* or a tRNS before the pixels */
            u32 len = ((u32)b[i] << 24) | ((u32)b[i + 1] << 16) | ((u32)b[i + 2] << 8) | b[i + 3];
            if (b[i + 4] == 't' && b[i + 5] == 'R' && b[i + 6] == 'N' && b[i + 7] == 'S') return 1;
            if (b[i + 4] == 'I' && b[i + 5] == 'D' && b[i + 6] == 'A' && b[i + 7] == 'T') return 0;
            if (len > (u32)n) return 0;
            i += 12 + (int)len;
        }
        return 0;
    }
    if (n > 25 && b[0] == 'R' && b[8] == 'W') {
        if (b[12] == 'V' && b[13] == 'P' && b[14] == '8' && b[15] == 'X') return (b[20] & 0x10) != 0;
        if (b[12] == 'V' && b[13] == 'P' && b[14] == '8' && b[15] == 'L') {
            u32 bits = (u32)b[21] | ((u32)b[22] << 8) | ((u32)b[23] << 16) | ((u32)b[24] << 24);
            return (bits >> 28) & 1;
        }
        return 0;
    }
    return 1;                                           /* a GIF or a drawing: see */
}

/* A drawing's pixels at w by h, made now if they were made at another size. */
static int bg_svg_at(bgpic *b, int w, int h) {
    if (b->rgb && b->dw == w && b->dh == h) return 1;
    if ((long long)w * h > 1024 * 1024) return 0;
    int had = b->rgb ? b->dw * b->dh * 4 : 0;
    bg_pixels_free(b);
    bgpics_bytes -= had;
    if (bgpics_bytes + w * h * 4 > BGPICS_BYTES) return 0;
    picture k;
    b->ok = 0;
    if (svg_render_alpha(b->svg, b->svglen, w, h, &k, 0, &b->a) != SVG_OK) return 0;
    b->rgb = k.rgb;
    b->dw = k.w;
    b->dh = k.h;
    b->ok = 1;
    bgpics_bytes += b->dw * b->dh * 4;
    return 1;
}

/* One picture over a backdrop, by what its bytes say it is. */
static int bg_raster(const u8 *body, int len, u32 bg, picture *out) {
    if (len > 8 && body[0] == 137 && body[1] == 'P' && body[2] == 'N' && body[3] == 'G')
        return png_decode(body, len, out, bg) == PNG_OK;
    if (len > 6 && body[0] == 'G' && body[1] == 'I' && body[2] == 'F')
        return gif_decode(body, len, out, bg) == GIF_OK;
    if (len > 12 && body[0] == 'R' && body[1] == 'I' && body[2] == 'F' && body[3] == 'F'
        && body[8] == 'W' && body[9] == 'E' && body[10] == 'B' && body[11] == 'P')
        return webp_decode(body, len, out, bg) == WEBP_OK;
    return 0;
}

static int pic_data_uri(const char *src, char *out, int cap);

static void pic_shrink(picture *p, u8 **alpha, int f);

/* A background's bytes made into what is drawn: 1 when it could be. */
static int bg_take(bgpic *b, const u8 *body, int len) {
    if (len > 3 && body[0] == 0xFF && body[1] == 0xD8) {
        picture p;
        if (jpeg_decode(body, len, &p) != JPG_OK) return 0;
        b->rgb = p.rgb;
        b->w = b->dw = p.w;
        b->h = b->dh = p.h;
        b->ok = 1;
    } else {
        picture k, wh;
        if (bg_raster(body, len, 0x000000, &k)) {
            if (!pic_may_be_clear(body, len)) {
                b->rgb = k.rgb;
                b->w = b->dw = k.w;
                b->h = b->dh = k.h;
                b->ok = 1;
            } else {
                if (!bg_raster(body, len, 0xFFFFFF, &wh)) { picture_free(&k); return 0; }
                b->ok = bg_merge(&k, &wh, b);
            }
        } else {
            int at = 0;
            while (at < len && (body[at] == ' ' || body[at] == '\n' || body[at] == '\r'
                                || body[at] == '\t')) at++;
            if (at >= len || body[at] != '<') return 0;
            b->svg = (char *)malloc((u32)len + 1);
            if (!b->svg) return 0;
            for (int c = 0; c < len; c++) b->svg[c] = (char)body[c];
            b->svg[len] = 0;
            b->svglen = len;
            /* Made once at its own size, which is its size. */
            picture own;
            if (svg_render(b->svg, b->svglen, 0, 0, &own, 0xFFFFFF) != SVG_OK) return 0;
            b->w = own.w;
            b->h = own.h;
            picture_free(&own);
            b->ok = b->w > 0 && b->h > 0;
        }
    }
    if (b->ok && !b->svg) {
        /* Only a picture we keep takes room. Charging one we threw away
           left no room for even the smallest picture after it. */
        /* Retain intrinsic size for cover/contain and tiling. A gallery of
           small cards should not exhaust the budget with full-size photos. */
        if (b->target_w > 0 && b->target_h > 0) {
            int f = b->w / b->target_w;
            if (f > b->h / b->target_h) f = b->h / b->target_h;
            if (f > 1) {
                picture p;
                p.w = b->w; p.h = b->h; p.rgb = b->rgb;
                pic_shrink(&p, &b->a, f);
                b->dw = p.w; b->dh = p.h; b->rgb = p.rgb;
            }
        }
        long long bytes = (long long)b->dw * b->dh * (b->a ? 4 : 3);
        if (bytes > BGPICS_BYTES - bgpics_bytes) { bg_pixels_free(b); b->ok = 0; }
        else bgpics_bytes += (int)bytes;
    }
    return b->ok;
}

/* Every background the layout drew a box for: one written into the page
   made now, one at an address asked for (pictures_pump) and drawn when it
   comes, its slot kept as nothing until then. */
static void gather_backgrounds(void) {
    for (int i = 0; i < page.nitems && nbgpics < BGPICS_MAX; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_BOX || it->bgi < 0 || it->w <= 0 || it->h <= 0) continue;
        if (page.bgs[it->bgi].url < 0) continue;              /* a gradient alone */
        const char *src = page.text + page.bgs[it->bgi].url;
        bgpic *b = bg_find(src);
        if (b) {
            if (it->w > b->target_w) b->target_w = it->w;
            if (it->h > b->target_h) b->target_h = it->h;
            continue;
        }
        b = &bgpics[nbgpics++];
        b->target_w = it->w;
        b->target_h = it->h;
        b->top = it->y;
        b->key = bg_hash(src, &b->keylen);
        b->ok = 0;
        b->w = b->h = b->dw = b->dh = 0;
        b->rgb = b->a = 0;
        b->svg = 0;
        b->svglen = 0;

        if (w_starts_fold(src, "data:")) {
            int dn = pic_data_uri(src, cssbuf, CSS_MAX);
            if (dn > 0) bg_take(b, (const u8 *)cssbuf, dn);
        } else {
            url_t u;
            if (url_join(&base, src, &u)) pic_wait_add(-1, (int)(b - bgpics), &u);
        }
    }
}

/* Sine of a whole number of degrees, in 65536ths: enough to point a
   gradient, with no library under this program to ask. */
static int sin65536(int deg) {
    static const int q[91] = {
        0, 1144, 2287, 3430, 4572, 5712, 6850, 7987, 9121, 10252, 11380, 12505, 13626, 14742,
        15855, 16962, 18064, 19161, 20252, 21336, 22415, 23486, 24550, 25607, 26656, 27697,
        28729, 29753, 30767, 31772, 32768, 33754, 34729, 35693, 36647, 37590, 38521, 39441,
        40348, 41243, 42126, 42995, 43852, 44695, 45525, 46341, 47143, 47930, 48703, 49461,
        50203, 50931, 51643, 52339, 53020, 53684, 54332, 54963, 55578, 56175, 56756, 57319,
        57865, 58393, 58903, 59396, 59870, 60326, 60764, 61183, 61584, 61966, 62328, 62672,
        62997, 63303, 63589, 63856, 64104, 64332, 64540, 64729, 64898, 65048, 65177, 65287,
        65376, 65446, 65496, 65526, 65536 };
    deg = ((deg % 360) + 360) % 360;
    if (deg <= 90) return q[deg];
    if (deg <= 180) return q[180 - deg];
    if (deg <= 270) return -q[deg - 180];
    return -q[360 - deg];
}

static int web_inset(int row, int w, int h, int radius);

typedef struct { float cx, cy, inv_x, inv_y; } radial_box;

static float radial_extent(float pos, int size, int closest) {
    float a = pos < 0 ? -pos : pos, b = pos > size ? pos-size : size-pos;
    return (a < b) == closest ? a : b;
}

/* Normalise to a unit circle once per box. A corner ellipse has the
   same aspect ratio as its side ellipse, stretched to meet the corner. */
static radial_box radial_geometry(const lbg *g, int w, int h) {
    float x = g->centre.x * (g->centre.xp ? w*0.01f : 1);
    float y = g->centre.y * (g->centre.yp ? h*0.01f : 1);
    float rx = radial_extent(x, w, g->closest), ry = radial_extent(y, h, g->closest);
    if (g->explicit_size) {
        rx = g->radii.x * (g->radii.xp ? w*0.01f : 1);
        ry = g->circle ? rx : g->radii.y * (g->radii.yp ? h*0.01f : 1);
    } else if (g->circle) {
        if (g->side) rx = (rx < ry) == g->closest ? rx : ry;
        else rx = sv_sqrt(rx*rx + ry*ry);
        ry = rx;
    } else if (!g->side) {
        rx *= 1.41421356f;
        ry *= 1.41421356f;
    }
    return (radial_box){x, y, rx > 0 ? 1/rx : 0, ry > 0 ? 1/ry : 0};
}

/* Use the same stops, angles, radial geometry and alpha blending for
   backgrounds and for individual covered pixels of a glyph. */
typedef struct { int w, h, sn, cs; long long len; radial_box radial; } gradient_box;

static gradient_box gradient_geometry(const lbg *g, int bw, int bh) {
    int sn = sin65536(g->angle), cs = sin65536(g->angle + 90);
    long long len = ((long long)bw * (sn < 0 ? -sn : sn) + (long long)bh * (cs < 0 ? -cs : cs)) >> 16;
    if (len < 1) len = 1;
    radial_box r = {0};
    if (g->radial) r = radial_geometry(g, bw, bh);
    return (gradient_box){bw, bh, sn, cs, len, r};
}

static inline u32 gradient_sample(const gradient_box *box,const lbg *g,int col,int row,u32 under,int alpha_only) {
    int n = g->nstops, bw = box->w, bh = box->h, sn = box->sn, cs = box->cs;
    long long len = box->len, yy = 2LL * row + 1 - bh;
    radial_box r = box->radial;
    float ry = (row+0.5f-r.cy)*r.inv_y;
    long long t;
    if (g->radial) {
        float rx = (col+0.5f-r.cx)*r.inv_x;
        float d2 = rx*rx + ry*ry;
        t = d2 >= 1 || !r.inv_x || !r.inv_y ? 10000 : (int)(sv_sqrt(d2)*10000);
    } else {
        long long xx = 2LL * col + 1 - bw;
        long long along = (xx * sn - yy * cs) >> 16;
        t = 5000 + along * 5000 / len;
    }
    if (t < 0) t = 0;
    if (t > 10000) t = 10000;
    int k = 0;
    while (k < n - 1 && t > g->stop_p[k + 1] * 100) k++;
    int p0 = g->stop_p[k] * 100, p1 = k < n - 1 ? g->stop_p[k + 1] * 100 : p0;
    int f = p1 > p0 ? (int)((t - p0) * 256 / (p1 - p0)) : 0;
    if (f < 0) f = 0;
    if (f > 256) f = 256;
    int k1 = k < n - 1 ? k + 1 : k;
    u32 c0 = g->stop_c[k], c1 = g->stop_c[k1];
    int a0 = g->stop_a[k], a1 = g->stop_a[k1];
    int al = (a0 * (256 - f) + a1 * f) >> 8;
    if (alpha_only) return (u32)al;
    if (!al) return under;
    /* premultiplied, so a stop that is clear adds no colour of its own */
    int pr = ((int)((c0 >> 16) & 255) * a0 * (256 - f) + (int)((c1 >> 16) & 255) * a1 * f) >> 8;
    int pg = ((int)((c0 >> 8) & 255) * a0 * (256 - f) + (int)((c1 >> 8) & 255) * a1 * f) >> 8;
    int pb = ((int)(c0 & 255) * a0 * (256 - f) + (int)(c1 & 255) * a1 * f) >> 8;
    int back = 255 - al;
    int r2 = (pr + (int)((under >> 16) & 255) * back) / 255;
    int g2 = (pg + (int)((under >> 8) & 255) * back) / 255;
    int b2 = (pb + (int)(under & 255) * back) / 255;
    return ((u32)(r2 > 255 ? 255 : r2) << 16) | ((u32)(g2 > 255 ? 255 : g2) << 8)
       | (u32)(b2 > 255 ? 255 : b2);
}

static inline u32 gradient_pixel(const gradient_box *box,const lbg *g,int col,int row,u32 under) {
    return gradient_sample(box,g,col,row,under,0);
}

/* Sums for red, green and blue occupy separate 16-bit lanes.
   A window of 129 pixels at full brightness fits each lane. */
static u64 web_channels(u32 c) {
    return (c&255) | ((u64)(c&0xff00)<<8) | ((u64)(c&0xff0000)<<16);
}

static u32 web_average(u64 c,u32 count) {
    return ((u32)c&65535)/count | ((((u32)(c>>16)&65535)/count)<<8)
           | (((u32)(c>>32)/count)<<16);
}

/* Each row enters the horizontal filter before the vertical pass
   overwrites it. Keep just one window of rows for the outgoing sums. */
static void web_backdrop(surface *s,const litem *it,int left,int top,int w,int h,int x,int y) {
    int r=it->backdrop,rows=h<2*r+1 ? h : 2*r+1;
    u64 *cols=malloc((u64)w*(sizeof(u64)+rows*sizeof(u32)));
    if (!cols) return;
    u32 *tmp=(u32 *)(cols+w);
    memset(cols,0,w*sizeof(*cols));
    int a=0,b=0;
    for (int j=0;j<h;j++) {
        if (a<j-r) {
            const u32 *out=tmp+(a%rows)*w;
            for (int i=0;i<w;i++) cols[i]-=web_channels(out[i]);
            a++;
        }
        while (b<h && b<=j+r) {
            const u32 *src=s->px+(u64)(top+b)*s->w+left;
            u32 *in=tmp+(b%rows)*w;
            u64 sum=0;
            int lo=0,hi=0;
            for (int i=0;i<w;i++) {
                if (lo<i-r) sum-=web_channels(src[lo++]);
                while (hi<w && hi<=i+r) sum+=web_channels(src[hi++]);
                in[i]=web_average(sum,hi-lo);
                cols[i]+=web_channels(in[i]);
            }
            b++;
        }
        int inset=web_inset(top+j-y,it->w,it->h,it->radius);
        int start=x+inset-left,end=it->w+x-inset-left;
        if (start<0) start=0;
        if (end>w) end=w;
        u32 *row=s->px+(u64)(top+j)*s->w+left;
        for (int i=start;i<end;i++) row[i]=web_average(cols[i],b-a);
    }
}

typedef struct {
    int left,top,w,h;
    u32 *saved;
    const lbg *mask;
} web_layer;

/* Clip before sampling. An iframe can only sample its own surface,
   and a scrolled or oversized box pays only for its visible pixels.
   Save the original backdrop when the box has an alpha gradient. */
static int web_layer_begin(web_layer *layer,surface *s,const litem *it,const lbg *bgs,
                           int count,int x,int y,int ox,int oy,int vw,int vh,int *budget) {
    int mask=it->mask_layer>0;
    if (mask && it->mask_layer>count) return 0;
    int blur=it->backdrop && (!it->has_bg || it->bgt);
    if (!mask && !blur) return 1;
    int l=x<ox ? ox : x,t=y<oy ? oy : y;
    long long right=(long long)x+it->w,bottom=(long long)y+it->h;
    if (right>(long long)ox+vw) right=(long long)ox+vw;
    if (bottom>(long long)oy+vh) bottom=(long long)oy+vh;
    if (l<0) l=0;
    if (t<0) t=0;
    if (right>s->w) right=s->w;
    if (bottom>s->h) bottom=s->h;
    if (right<=l || bottom<=t) return !mask;
    int w=(int)right-l,h=(int)bottom-t;
    if ((long long)w*h>*budget) return !mask;
    *budget-=w*h;
    if (mask) {
        u32 *saved=malloc((u64)w*h*sizeof(*saved));
        if (!saved) return 0;
        for (int j=0;j<h;j++)
            memcpy(saved+j*w,s->px+(u64)(t+j)*s->w+l,w*sizeof(*saved));
        *layer=(web_layer){l,t,w,h,saved,bgs+it->mask_layer-1};
    }
    if (blur) web_backdrop(s,it,l,t,w,h,x,y);
    return 1;
}

static u32 web_composite(u32 src,u32 dst,unsigned a) {
    if (!a) return dst;
    if (a==255) return src;
    unsigned b=255-a;
    return ((((src>>16)&255)*a+((dst>>16)&255)*b)/255<<16)
         | ((((src>>8)&255)*a+((dst>>8)&255)*b)/255<<8)
         | (((src&255)*a+(dst&255)*b)/255);
}

/* A mask applies once to the complete box decoration. Descendants
   still paint separately. A vertical fade needs only one sample per row. */
static void web_layer_finish(const web_layer *layer,surface *s,const litem *it,int x,int y) {
    const lbg *g=layer->mask;
    gradient_box geo=gradient_geometry(g,it->w,it->h);
    int across=g->radial || geo.sn;
    for (int j=0;j<layer->h;j++) {
        int v=layer->top+j-y;
        unsigned a=across ? 0 : gradient_sample(&geo,g,0,v,0,1);
        if (!across && a==255) continue;
        u32 *row=s->px+(u64)(layer->top+j)*s->w+layer->left;
        const u32 *old=layer->saved+j*layer->w;
        if (!across && !a) { memcpy(row,old,layer->w*sizeof(*old)); continue; }
        for (int i=0;i<layer->w;i++) {
            if (across) a=gradient_sample(&geo,g,layer->left+i-x,v,0,1);
            row[i]=web_composite(row[i],old[i],a);
        }
    }
    free(layer->saved);
}

static int bg_offset(int space, int amount, int unit) {
    if (unit == 2) return space - amount;
    return unit ? (int)((long long)space * amount / 100) : amount;
}

static int bg_extent(int size, int value, int percent, int offset, int automatic) {
    if (value < 0) return automatic;
    long long n = percent ? (long long)size * value / 100 + offset : value;
    return n < 0 ? 0 : n > 1000000 ? 1000000 : (int)n;
}

/* Sample at pixel centres, clipping before the loops so a very large
   background costs only the visible part of the viewport. */
static void draw_gradient(surface *s, const litem *it, const lbg *g, int x, int sy, int ox, int oy, int vw, int vh) {
    int bw = it->w, bh = it->h;
    /* A gradient is an image with no intrinsic size. A navigation
       underline can be only two pixels high in a much taller link. */
    int tw = bw, th = bh, x0 = 0, y0 = 0, repeat_x = 0, repeat_y = 0;
    if (g->url < 0 && g == &page.bgs[it->bgi]) {
        tw = bg_extent(bw, g->sw, g->swp, g->dx, bw);
        th = bg_extent(bh, g->sh, g->shp, g->dy, bh);
        if (tw < 1 || th < 1) return;
        x0 = bg_offset(bw-tw, g->px, g->ppx);
        y0 = bg_offset(bh-th, g->py, g->ppy);
        repeat_x = g->rep == 0 || g->rep == 2;
        repeat_y = g->rep == 0 || g->rep == 3;
    }
    gradient_box box = gradient_geometry(g, tw, th);
    int left = ox < 0 ? 0 : ox, top = oy < 0 ? 0 : oy;
    int right = ox+vw > s->w ? s->w : ox+vw;
    int bottom = oy+vh > s->h ? s->h : oy+vh;
    if (bw <= 0 || bh <= 0 || x >= right || sy >= bottom ||
        (long long)x+bw <= left || (long long)sy+bh <= top) return;
    int first = x < left ? left-x : 0, last = bw < right-x ? bw : right-x;
    int end = bh < bottom-sy ? bh : bottom-sy;
    for (int row = sy < top ? top-sy : 0; row < end; row++) {
        int dy = sy + row;
        int ty = row-y0;
        if ((unsigned)ty >= (unsigned)th) {
            if (!repeat_y) continue;
            ty %= th;
            if (ty < 0) ty += th;
        }
        int inset = web_inset(row, bw, bh, it->radius);
        int limit = last < bw-inset ? last : bw-inset;
        for (int col = first > inset ? first : inset; col < limit; col++) {
            u32 *d = &s->px[(u32)dy * s->w + x + col];
            int tx = col-x0;
            if ((unsigned)tx >= (unsigned)tw) {
                if (!repeat_x) continue;
                tx %= tw;
                if (tx < 0) tx += tw;
            }
            *d = gradient_pixel(&box, g, tx, ty, *d);
        }
    }
}

/* A background partly see-through: its colour laid over each pixel already
   drawn, `clear` of 255 being how much of what is under it shows, with the
   corners rounded as round_rect rounds them. */
static void see_through_rect(surface *s, int x, int y, int w, int h, int r, u32 c, int clear) {
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r < 0) r = 0;
    int a = 255 - clear;
    int pr = (int)((c >> 16) & 255) * a, pg = (int)((c >> 8) & 255) * a, pb = (int)(c & 255) * a;
    for (int j = 0; j < h; j++) {
        int dy = y + j;
        if (dy < 0 || dy >= s->h) continue;
        int inset = 0;
        int i = j < r ? j : j >= h - r ? h - 1 - j : -1;
        if (i >= 0) {
            int ry = r - i, rx = r;
            while (rx > 0 && rx * rx + ry * ry > r * r) rx--;
            inset = r - rx;
        }
        int x0 = x + inset, x1 = x + w - inset;
        if (x0 < 0) x0 = 0;
        if (x1 > s->w) x1 = s->w;
        u32 *row = s->px + (u32)dy * s->w;
        for (int dx = x0; dx < x1; dx++) {
            u32 d = row[dx];
            int r2 = (pr + (int)((d >> 16) & 255) * clear) / 255;
            int g2 = (pg + (int)((d >> 8) & 255) * clear) / 255;
            int b2 = (pb + (int)(d & 255) * clear) / 255;
            row[dx] = ((u32)r2 << 16) | ((u32)g2 << 8) | (u32)b2;
        }
    }
}

/* A box's background picture or mask, inside the box and the view: sized,
   placed and repeated as its sheet said. */
static void draw_picture_layer(surface *s, const litem *it, int x, int sy, int ox, int oy, int vw, int vh);

static void draw_background(surface *s, const litem *it, int x, int sy, int ox, int oy, int vw, int vh) {
    const lbg *g = &page.bgs[it->bgi];
    /* CSS lists the top layer first. Draw from the back and insert
       the bitmap once, between the gradients below and above it. */
    int i = g->nstops ? g->extra : -1;
    while (i >= 0 && g[i].under) {
        draw_gradient(s, it, g+i, x, sy, ox, oy, vw, vh);
        i--;
    }
    if (g->url >= 0) draw_picture_layer(s, it, x, sy, ox, oy, vw, vh);
    for (; i >= 0; i--) draw_gradient(s, it, g+i, x, sy, ox, oy, vw, vh);
}

static void draw_picture_layer(surface *s, const litem *it, int x, int sy, int ox, int oy, int vw, int vh) {
    const lbg *g = &page.bgs[it->bgi];
    bgpic *b = bg_find(page.text + g->url);
    if (!b || !b->ok || b->w <= 0 || b->h <= 0) return;
    int bw = it->w, bh = it->h, nw = b->w, nh = b->h, tw, th;
    if (g->fit) {
        long long fx = (long long)bw * 65536 / nw, fy = (long long)bh * 65536 / nh;
        long long f = g->fit == 1 ? (fx > fy ? fx : fy) : (fx < fy ? fx : fy);
        tw = (int)((nw * f) >> 16);
        th = (int)((nh * f) >> 16);
    } else {
        int sw = bg_extent(bw, g->sw, g->swp, g->dx, -1);
        int sh = bg_extent(bh, g->sh, g->shp, g->dy, -1);
        if (sw < 0 && sh < 0) { tw = nw; th = nh; }
        else if (sh < 0) { tw = sw; th = (int)((long long)nh * sw / nw); }
        else if (sw < 0) { th = sh; tw = (int)((long long)nw * sh / nh); }
        else { tw = sw; th = sh; }
    }
    if (tw < 1 || th < 1) return;
    if (b->svg && !bg_svg_at(b, tw, th)) return;
    if (!b->rgb) return;
    int pw = b->dw, ph = b->dh;
    int x0 = bg_offset(bw-tw, g->px, g->ppx);
    int y0 = bg_offset(bh-th, g->py, g->ppy);
    int across = g->rep == 0 || g->rep == 2, down = g->rep == 0 || g->rep == 3;
    u32 c = it->bg;
    int cr = (int)((c >> 16) & 255), cg = (int)((c >> 8) & 255), cb = (int)(c & 255);
    for (int row = 0; row < bh; row++) {
        int dy = sy + row;
        if (dy < oy || dy >= oy + vh || dy < 0 || dy >= s->h) continue;
        int ty = row - y0;
        if (down) { ty %= th; if (ty < 0) ty += th; }
        else if (ty < 0 || ty >= th) continue;
        int src_y = ty * ph / th;
        for (int col = 0; col < bw; col++) {
            int dx = x + col;
            if (dx < ox || dx >= ox + vw || dx < 0 || dx >= s->w) continue;
            int tx = col - x0;
            if (across) { tx %= tw; if (tx < 0) tx += tw; }
            else if (tx < 0 || tx >= tw) continue;
            int at = src_y * pw + tx * pw / tw;
            int al = b->a ? b->a[at] : 255;
            if (!al) continue;
            u32 *d = &s->px[(u32)dy * s->w + dx];
            int dr = (int)((*d >> 16) & 255), dgn = (int)((*d >> 8) & 255), db = (int)(*d & 255);
            int r2, g2, b2;
            if (g->mask) {
                r2 = (cr * al + dr * (255 - al)) / 255;
                g2 = (cg * al + dgn * (255 - al)) / 255;
                b2 = (cb * al + db * (255 - al)) / 255;
            } else {
                const u8 *q = b->rgb + at * 3;
                r2 = q[0] + dr * (255 - al) / 255;
                g2 = q[1] + dgn * (255 - al) / 255;
                b2 = q[2] + db * (255 - al) / 255;
                if (r2 > 255) r2 = 255;
                if (g2 > 255) g2 = 255;
                if (b2 > 255) b2 = 255;
            }
            *d = ((u32)r2 << 16) | ((u32)g2 << 8) | (u32)b2;
        }
    }
}

static void ask_end(int id);

/* What was still coming for the last page, given up. */
static void pic_wait_drop(void) {
    for (int k = 0; k < npic_wait; k++)
        if (pic_wait[k].ask) ask_end(pic_wait[k].ask - 1);
    npic_wait = 0;
}

/* Identical raster requests on a page share immutable pixels. The last
   element holding those pixels frees them, even after a source change. */
static void pic_release(int i) {
    for (int j = 0; j < npics; j++)
        if (j != i && pics[j].pic.rgb == pics[i].pic.rgb) return;
    picture_free(&pics[i].pic);
    if (pics[i].alpha) free(pics[i].alpha);
    pics[i].alpha = 0;
}

static void pics_drop(void) {
    pic_wait_drop();
    while (npics) {
        pic_release(npics - 1);
        npics--;
    }
    npic_sizes = 0;
    pics_skipped = 0;
    npic_tried = 0;
    pics_follow_on = 0;
    drawings_drop();
    bgpics_drop();
    sprites_drop();
}

static const picture *pic_of(int node) {
    for (int i = 0; i < npics; i++)
        if (pics[i].node == node && pics[i].pic.rgb) return &pics[i].pic;
    return 0;
}

/* A <video>'s latest frame, lent by the page's media (jsmedia.h) until the
   next pass. */
static const picture *video_of(int node) {
    static picture v;
    int w, h;
    const u8 *rgb = jsdom_media_picture(node, &w, &h);
    if (!rgb) return 0;
    v.w = w;
    v.h = h;
    v.rgb = (u8 *)rgb;
    return &v;
}

/* A canvas's bitmap and its alpha, lent by the page (jscanvas.h) until it is
   drawn on again. */
static const picture *canvas_of(int node, const u8 **alpha) {
    static picture c;
    int w, h;
    const u8 *rgb = jsdom_canvas_picture(node, &w, &h, alpha);
    if (!rgb) return 0;
    c.w = w;
    c.h = h;
    c.rgb = (u8 *)rgb;
    return &c;
}

/* The sizes the layout is given: the pictures', and each <video>'s once its
   first frame has said what it is. */
static limage lay_sizes[PICS_MAX + 8];
TAB_STATE_END

static int sizes_for_layout(void) {
    int n = 0;
    for (int i = 0; i < npic_sizes; i++) lay_sizes[n++] = pic_sizes[i];
    int node, w, h;
    for (int i = 0; n < PICS_MAX + 8 && jsdom_media_size(i, &node, &w, &h); i++) {
        lay_sizes[n].node = node;
        lay_sizes[n].w = w;
        lay_sizes[n].h = h;
        n++;
    }
    return n;
}

static const u8 *pic_alpha_of(int node) {
    for (int i = 0; i < npics; i++)
        if (pics[i].node == node && pics[i].pic.rgb) return pics[i].alpha;
    return 0;
}

/* A picture's own size, as its file has it, whatever it is kept at; the
   kept size for anything that is not a fetched picture. */
static void pic_natural(int node, const picture *p, int *w, int *h) {
    *w = p->w;
    *h = p->h;
    for (int i = 0; i < npics; i++)
        if (pics[i].node == node && &pics[i].pic == p) { *w = pics[i].nat_w; *h = pics[i].nat_h; return; }
}

/* A picture made f times smaller each way, each f by f block averaged, its
   alpha with it (its colours are already times their alpha, so the
   averages stay right). Left as it was when there is no memory for it. */
static void pic_shrink(picture *p, u8 **alpha, int f) {
    int w = (p->w + f - 1) / f, h = (p->h + f - 1) / f;
    u8 *rgb = (u8 *)malloc((u64)w * (u64)h * 3);
    u8 *a = *alpha ? (u8 *)malloc((u64)w * (u64)h) : 0;
    if (!rgb || (*alpha && !a)) {
        if (rgb) free(rgb);
        if (a) free(a);
        return;
    }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            u32 r = 0, g = 0, b = 0, al = 0, n = 0;
            for (int yy = y * f; yy < y * f + f && yy < p->h; yy++)
                for (int xx = x * f; xx < x * f + f && xx < p->w; xx++) {
                    const u8 *q = p->rgb + ((u64)yy * (u64)p->w + (u64)xx) * 3;
                    r += q[0];
                    g += q[1];
                    b += q[2];
                    if (a) al += (*alpha)[(u64)yy * (u64)p->w + (u64)xx];
                    n++;
                }
            u8 *o = rgb + ((u64)y * (u64)w + (u64)x) * 3;
            o[0] = (u8)(r / n);
            o[1] = (u8)(g / n);
            o[2] = (u8)(b / n);
            if (a) a[(u64)y * (u64)w + (u64)x] = (u8)(al / n);
        }
    free(p->rgb);
    p->rgb = rgb;
    p->w = w;
    p->h = h;
    if (a) { free(*alpha); *alpha = a; }
}

/* --- what is being typed into ---------------------------------------------
 *
 * A control holds its value in the document, as the attribute a page would
 * have written it in, so that there is one answer to what is in a field and
 * everything reads it from the same place: the layout sizes the box, the
 * drawing writes the value into it, a script that asks gets what is on the
 * screen, and submitting sends exactly what can be seen.
 *
 * Keeping it anywhere else means two answers that agree until somebody
 * types.
 */
static int browser_win = -1;

TAB_STATE_BEGIN
static int focus_node = -1;
static int page_active = -1;      /* what the page was last known to give the keyboard to */

/* The same editor the address bar uses, pointed at whichever control has the
   keyboard. One of them, rather than one per field: only one can be typed
   into, and the value is written back to the document on every keystroke, so
   there is nothing to keep for the others. */
static char     focus_buf[1024];
static ui_field focus_field = { focus_buf, sizeof(focus_buf), 0, 0, 0, 0 };
TAB_STATE_END

static int field_checked(int el) { return dom_checked(&doc,el); }

/* A menu belongs to one document. Hold its generation rather than a
   pointer into a child that a timer can replace while the list is open. */
static int picker = -1, pick_frame = -1;
static unsigned pick_serial;
static void pick_open(int el,jframe *frame);
static void pick_key(u32 key,int width);

static const char *option_text(const ddoc *d,int i,int submit) {
    static char label[1024];
    if (i<0) return "";
    const char *v=dom_attr(d,i,submit ? "value" : "label");
    if (v && (submit || *v)) return v;
    dom_text_content(d,i,label,sizeof(label));
    dom_collapse(label,label,sizeof(label));
    return label;
}

static const char *select_caption(const ddoc *d,int el) {
    if (!dom_attr(d,el,"multiple")) return option_text(d,dom_selected_option(d,el),0);
    static char labels[1024];
    int n=0;
    for (int i=el;(i=dom_next_option(d,el,i))>=0 && n<(int)sizeof(labels)-3;) {
        if (!dom_option_marked(d,i)) continue;
        const char *p=option_text(d,i,0);
        if (n) { labels[n++]=','; labels[n++]=' '; }
        while (*p && n<(int)sizeof(labels)-1) labels[n++]=*p++;
        if (*p && ((u8)*p&192)==128) n=wt_prev(labels,n);
    }
    labels[n]=0;
    return labels;
}

static const char *field_value(int el, int kind) {
    if (kind==CTL_SELECT) return select_caption(&doc,el);
    return lay_control_label(&doc, el, kind);
}

static void field_set_value(int el, const char *v) {
    if (doc.nodes[el].tag==T_TEXTAREA) {
        dom_area_set(&doc,el,v);
        return;
    }
    dom_attr_set(&doc, el, "value", v);
    lay_hits_forget();             /* as may [value] selectors */
}

static int form_of(int el) { return dom_form_owner(&doc,el); }

/* Space and a click choose a radio the same way. */
static int activate_choice(int el, int kind) {
    int old=field_checked(el);
    if (kind==CTL_RADIO && old) return 0;
    dom_set_checked(&doc,el,!old);
    lay_hits_forget();
    return 1;
}

TAB_STATE_BEGIN
static int field_anchor = -1, field_first;
TAB_STATE_END

static int field_limit(const ddoc *d,int el) {
    const char *p = dom_attr(d, el, "maxlength");
    int cap = (int)sizeof(focus_buf)-1;
    if (!p) return cap;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p == '+') p++;
    if (*p < '0' || *p > '9') return cap;
    int n = 0;
    while (*p >= '0' && *p <= '9') {
        n = 10*n + (*p++ - '0');
        if (n >= cap) return cap;
    }
    return n;
}

static int field_at(const char *buf,int len,int secret,int first,int x,int width,int face) {
    int offset = x-5, used = 0;
    int j = first < len ? first : len;
    while (j > 0 && j < len && ((u8)buf[j] & 192) == 128) j--;
    while (j < len) {
        unsigned cp;
        int step = wt_next(buf+j,len-j,&cp);
        int advance = secret ? step*tface_wn("*",1,face) : tface_advance(face,cp);
        if (used + advance > width-10 || offset < used + (advance+1)/2) break;
        used += advance;
        j += step;
    }
    return j;
}

/* Byte ranges for display only. Wrapping never edits the stored value.
   A hard break leaves one byte between lines. A soft break shares
   its position with the start of the next row. Keep the empty row
   after a trailing newline so its insertion point is reachable. */
typedef struct { int start,end,next; } area_row;

static area_row area_line(const char *buf,int len,int start,int width,int face) {
    int used=0,split=start;
    for (int j=start;j<len;) {
        if (buf[j]=='\n') return (area_row){start,j,j+1};
        unsigned cp;
        int step=wt_next(buf+j,len-j,&cp);
        int advance=tface_advance(face,cp);
        if (used+advance>width-10 && j>start) {
            int end=split>start ? split : j;
            return (area_row){start,end,end};
        }
        j+=step;
        used+=advance;
        if (cp==' ' || cp=='-') split=j;
    }
    return (area_row){start,len,len+1};
}

static int area_at(const char *buf,int len,int first,int x,int y,int width,int face) {
    if (first<0 || first>len) first=0;
    int skip=(y>4 ? y-4 : 0)/(tface_h(face)+4);
    area_row row=area_line(buf,len,first,width,face);
    while (skip-- && row.next<=len) row=area_line(buf,len,row.next,width,face);
    return field_at(buf,row.end,0,row.start,x,width,face);
}

static int area_move(const ui_field *f,int width,int face,u32 key) {
    int len=f->len,pos=f->cursor;
    const char *val=f->buf;
    if (key==KEY_HOME) {
        while (pos && val[pos-1]!='\n') pos--;
        return pos;
    }
    if (key==KEY_END) {
        while (pos<len && val[pos]!='\n') pos++;
        return pos;
    }
    area_row row=area_line(val,len,0,width,face),prev=row;
    while (row.next<=pos) {
        prev=row;
        row=area_line(val,len,row.next,width,face);
    }
    int x=5+tface_wn(val+row.start,pos-row.start,face);
    if (key==KEY_UP && !row.start) return 0;
    if (key==KEY_DOWN && row.next>len) return len;
    area_row to=key==KEY_UP ? prev : area_line(val,len,row.next,width,face);
    int at=field_at(val,to.end,0,to.start,x,width,face);
    /* The end of a wrapped row belongs to the next row. */
    return at==to.next ? wt_prev(val,at) : at;
}

/* A selection belongs to the current editor. Never send a selected password
   to the clipboard. Compare bytes too, since replacing text can keep its length. */
static int field_edit(const ddoc *d,int node,ui_field *f,int *anchor,u32 raw,int shift,
                      int width,int face) {
    if (!f->focused) return 0;
    int capacity=f->cap;
    if (capacity>(int)sizeof(focus_buf) || f->len>=capacity || f->cursor<0 ||
        f->cursor>f->len || *anchor>f->len) return 0;
    int pos = f->cursor, lo = pos, hi = pos;
    if (*anchor >= 0 && *anchor < pos) lo = *anchor;
    if (*anchor > pos) hi = *anchor;
    int ctrl = KEY_CTRL(raw), letter = ctrl ? key_ctrl_letter(raw) : 0;
    int locked = dom_attr(d, node, "readonly") != 0;
    int area=d->nodes[node].tag==T_TEXTAREA;
    if (area && !ctrl && (raw==KEY_UP || raw==KEY_DOWN || raw==KEY_HOME || raw==KEY_END)) {
        if (!width && d==&doc) {
            for (int i=0;i<page.nitems;i++) {
                const litem *it=page.items+i;
                if (it->kind!=LK_FIELD || it->node!=node) continue;
                width=it->w;
                face=it->face;
                break;
            }
        }
        if (width>0) f->cursor=area_move(f,width,face,raw);
        if (!shift) *anchor=-1;
        else if (*anchor<0) *anchor=pos;
        return 0;
    }
    if (letter == 'a') {
        *anchor = 0;
        f->cursor = f->len;
        return 0;
    }
    if (!ctrl && (raw == KEY_LEFT || raw == KEY_RIGHT || raw == KEY_HOME || raw == KEY_END)) {
        if (!shift && lo < hi && (raw == KEY_LEFT || raw == KEY_RIGHT))
            f->cursor = raw == KEY_LEFT ? lo : hi;
        else if (raw == KEY_LEFT) f->cursor = wt_prev(f->buf,f->cursor);
        else if (raw == KEY_RIGHT && f->cursor < f->len) {
            unsigned cp;
            f->cursor += wt_next(f->buf+pos,f->len-pos,&cp);
        } else ui_field_key(f, raw);
        if (!shift) *anchor = -1;
        else if (*anchor < 0) *anchor = pos;
        return 0;
    }
    if (letter == 'c' || letter == 'x') {
        if (f->secret || lay_control_kind(d, node) == CTL_PASSWORD || lo == hi) return 0;
        clip_set(f->buf + lo, hi - lo);
        if (letter == 'c') return 0;
    } else if (ctrl ? letter != 'v' : raw != '\b' && raw != KEY_DELETE && !(area && raw=='\n') &&
               (raw < 32 || KEY_IS_SPECIAL(raw))) return 0;
    if (locked) return 0;
    int erase = letter == 'x' || raw == '\b' || raw == KEY_DELETE;
    if (erase && lo == hi) {
        if (raw == '\b') lo = wt_prev(f->buf,pos);
        else if (raw == KEY_DELETE && pos < f->len) {
            unsigned cp;
            hi += wt_next(f->buf+pos,f->len-pos,&cp);
        }
    }
    /* maxlength counts UTF-16 units. The storage cap counts bytes.
       Assemble a paste once and move the suffix once, including when
       replacing a backwards selection in the middle of the text. */
    int len=f->len, added=0;
    char insert[sizeof(focus_buf)];
    if (!erase) {
        int room=capacity-1-(len-hi+lo);
        int units=field_limit(d,node)-wt_offset(f->buf,lo,0)-wt_offset(f->buf+hi,len-hi,0);
        if (room<=0 || units<=0) return 0;
        if (letter=='v') {
            char data[4096];
            int n=clip_get(data,sizeof(data));
            for (int j=0;j<n && units>0;) {
                unsigned cp;
                int step=wt_next(data+j,n-j,&cp),size=cp>65535 ? 2 : 1;
                if (cp=='\r' || cp=='\n') {
                    if (!area || added==room) break;
                    insert[added++]='\n';
                    units--;
                    j++;
                    if (cp=='\r' && j<n && data[j]=='\n') j++;
                    continue;
                }
                if (size>units || step+added>room) break;
                if (cp>=32 && !(step==1 && cp>127)) {
                    memcpy(insert+added,data+j,step);
                    added+=step;
                    units-=size;
                }
                j+=step;
            }
        } else {
            if (raw>65535 && units<2) return 0;
            added=html_utf8(raw,insert);
            if (added>room) return 0;
        }
        if (!added) return 0;
    }
    int changed=hi-lo!=added;
    for (int j=0;!changed && j<added;j++) if (f->buf[lo+j]!=insert[j]) changed=1;
    if (lo+added>hi)
        for (int j=len;j>=hi;j--) f->buf[j-hi+lo+added]=f->buf[j];
    else if (lo+added<hi)
        for (int j=hi;j<=len;j++) f->buf[j-hi+lo+added]=f->buf[j];
    if (added) memcpy(f->buf+lo,insert,added);
    f->len=len-hi+lo+added;
    f->cursor=lo+added;
    *anchor = -1;
    return changed;
}

/* Publish native selection changes before firing input. Scripted
   changes are read after keydown and again before the next paint. */
static void field_publish(void) {
    if (!focus_field.focused || !jsdom_live() || jd_doc!=&doc) return;
    jd_caret *p=jd_caret_for(focus_node,1);
    if (!p) return;
    int a=field_anchor<0 ? focus_field.cursor : field_anchor;
    int b=focus_field.cursor;
    p->start=wt_offset(focus_buf,a<b?a:b,0);
    p->end=wt_offset(focus_buf,a<b?b:a,0);
    p->direction=a==b ? 0 : a>b ? -1 : 1;
}

static void field_restore(void) {
    if (!focus_field.focused || !jsdom_live() || jd_doc!=&doc) return;
    const jd_caret *p=jd_caret_for(focus_node,0);
    if (!p || p->start<0) return;
    int start=wt_offset(focus_buf,p->start,1),end=wt_offset(focus_buf,p->end,1);
    focus_field.cursor=p->direction<0 ? start : end;
    field_anchor=start==end ? -1 : p->direction<0 ? end : start;
}

static void field_click(int el, int x, int y, int shift) {
    for (int i = 0; i < page.nitems; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_FIELD || it->node != el) continue;
        int j=doc.nodes[el].tag==T_TEXTAREA
            ? area_at(focus_buf,focus_field.len,field_first,x-it->x,y-it->y,it->w,it->face)
            : field_at(focus_buf,focus_field.len,focus_field.secret,field_first,x-it->x,it->w,it->face);
        if (!shift) field_anchor = -1;
        else if (field_anchor < 0) field_anchor = focus_field.cursor;
        focus_field.cursor = j;
        field_publish();
        return;
    }
}

static void focus_control(int el) {
    picker = -1;
    field_anchor = -1;
    field_first = 0;
    focus_node = el;
    focus_field.focused = 0;
    focus_buf[0] = 0;
    focus_field.len = 0;
    focus_field.cursor = 0;
    if (el < 0) return;

    int ck = lay_control_kind(&doc, el);
    if (ck != CTL_TEXT && ck != CTL_PASSWORD && ck != CTL_AREA) return;

    const char *v=field_value(el,ck);
    if (w_len(v)>=(int)sizeof(focus_buf)) return;
    w_copy(focus_buf,sizeof(focus_buf),v,sizeof(focus_buf));
    focus_field.len = w_len(focus_buf);
    focus_field.cursor = focus_field.len;
    focus_field.focused = 1;
    focus_field.secret = ck == CTL_PASSWORD;
    field_restore();
}

/* Page handlers can rewrite the value (for example, formatting a phone
   number). A later edit or copy must start from the visible value. */
static void field_sync(void) {
    if (focus_node < 0 || !focus_field.focused) return;
    int ck = lay_control_kind(&doc, focus_node);
    if (ck != CTL_TEXT && ck != CTL_AREA && ck != CTL_PASSWORD) {
        focus_control(-1);
        return;
    }
    if (!w_same(field_value(focus_node, ck), focus_buf)) {
        focus_control(focus_node);
    } else field_restore();
    focus_field.secret = ck == CTL_PASSWORD;
}

static int field_word_class(unsigned char c) {
    if (c <= ' ') return 0;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c >= 128) return 1;
    return 2;
}

static void field_word(int all) {
    int start = focus_field.cursor, end = focus_field.len;
    if (!end) return;
    if (all || focus_field.secret) start = 0;
    else {
        if (start == end) start--;
        int group = field_word_class(focus_buf[start]);
        end = start+1;
        while (start && field_word_class(focus_buf[start-1]) == group) start--;
        while (end < focus_field.len && field_word_class(focus_buf[end]) == group) end++;
    }
    field_anchor = start;
    focus_field.cursor = end;
    field_publish();
}

/* --- being searchable ------------------------------------------------------
 *
 * A window is a rectangle of pixels, and there is no text in a picture of
 * text, so the desktop cannot read a page off the screen. What it can read
 * is what the program says it is showing, and this says it.
 *
 * What is published is the words of the laid out page rather than the
 * source: what a reader can see is what they mean when they look for it,
 * and the source is full of markup and script that nobody is looking at.
 *
 * The match is found again here rather than being carried back, because the
 * desktop counts matches in a string and what this needs is the line of the
 * page it fell on. Counting twice over the same text in the same order
 * gives the same answer, which is the only thing the two sides have to
 * agree about.
 */
static int find_item = -1;        /* the run holding the match, or -1 */
static int find_last = -1;

/* Match the spaces between runs that publish_text gives the desktop. */
static int match_run(int i, const char *p, const char *q) {
    while (*q) {
        if (*p) {
            if (w_lower(*p++) != w_lower(*q++)) return -1;
        } else {
            if (*q++ != ' ') return -1;
            if (!*q) break;
            do { i++; } while (i < page.nitems && (page.items[i].kind != LK_TEXT || page.items[i].at < 0));
            if (i >= page.nitems) return -1;
            p = page.text + page.items[i].at;
        }
    }
    return i;
}

static void publish_text(void) {
    if (private_tab) { win_set_text(browser_win, "", 0); return; }
    static char buf[4096];
    int n = 0;
    for (int i = 0; i < page.nitems && n < (int)sizeof(buf) - 2; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_TEXT || it->at < 0) continue;
        for (const char *t = page.text + it->at;
             *t && n < (int)sizeof(buf) - 2; t++)
            buf[n++] = *t;
        buf[n++] = ' ';
    }
    win_set_text(browser_win, buf, n);
}

/* The nth match, scrolled to and remembered so it can be drawn lit. */
static void find_show(int which, int view_h) {
    find_item = -1;

    char q[64];
    int qn = win_find_query(q, sizeof(q));
    if (qn <= 0) return;

    int seen = 0;
    for (int i = 0; i < page.nitems; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_TEXT || it->at < 0) continue;
        const char *t = page.text + it->at;
        for (int k = 0; t[k]; k++) {
            int last = match_run(i, t + k, q);
            if (last < 0) continue;
            if (seen == which) {
                find_item = i;
                find_last = last;
                scroll = it->y - view_h / 3;
                if (scroll < 0) scroll = 0;
                return;
            }
            seen++;
            if (last != i || qn > w_len(t + k)) break;
            k += qn - 1;
        }
    }
}

/* --- sending a form -------------------------------------------------------
 *
 * Everything a form holds, named and escaped, in document order, which is
 * the order a server is entitled to expect.
 *
 * A control with no name sends nothing, which is how a page marks the boxes
 * that are for the reader rather than for the server. A checkbox that is
 * not ticked sends nothing at all rather than sending "off": the absence is
 * the message, and a server reading a ticked box and an unticked one as two
 * different values of the same key is the one thing this must not do.
 */
TAB_STATE_BEGIN
static char go_to[URL_TEXT];
static int  load_post;

/* --- a page that asks to be replaced --------------------------------------
 *
 * <meta http-equiv="refresh" content="0;url=..."> is markup rather than
 * script, and it is how a great many sites send a browser somewhere else --
 * including, as it turns out, google when it does not think it is talking
 * to a browser at all. A page that carries one and is not followed is a
 * page that sits there saying "please click here if you are not
 * redirected", which is the sentence somebody writes for exactly this.
 *
 * Bounded, and not to itself. A page that refreshes to its own address is a
 * loop, and every browser that has ever existed has had to stop one.
 */
#define REFRESH_MAX 3
static int refreshes;
static int go_is_refresh;      /* this load was the page's idea, not a reader's */

/* <meta name="referrer">: the policy the page's own requests go under, from
   here on (fetch.h, web_policy_of). */
static void meta_referrer(void) {
    for (int i = 0; i < doc.count; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_META) continue;
        const char *nm = dom_attr(&doc, i, "name");
        if (!nm || !lay_same_fold(nm, "referrer")) continue;
        int p = web_policy_of(dom_attr(&doc, i, "content"));
        if (p >= 0) web_referrer_policy = p;
    }
}

static int meta_refresh(char *out, int cap) {
    for (int i = 0; i < doc.count; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT) continue;
        if (doc.nodes[i].tag != T_META) continue;

        const char *eq = dom_attr(&doc, i, "http-equiv");
        if (!eq || !lay_same_fold(eq, "refresh")) continue;

        const char *c = dom_attr(&doc, i, "content");
        if (!c) continue;

        /* "5" alone is this page again after five seconds, which is a thing
           status boards do and not something to follow. Only one that names
           somewhere else is worth acting on. */
        int k = 0;
        while (c[k] && c[k] != ';') k++;
        if (!c[k]) continue;
        k++;
        while (c[k] == ' ') k++;
        if (!(c[k] == 'u' || c[k] == 'U')) continue;
        while (c[k] && c[k] != '=') k++;
        if (!c[k]) continue;
        k++;
        while (c[k] == ' ' || c[k] == '"' || c[k] == '\'') k++;

        int w = 0;
        while (c[k] && c[k] != '"' && c[k] != '\'' && w < cap - 1)
            out[w++] = c[k++];
        out[w] = 0;
        return w > 0;
    }
    return 0;
}
static char post_body[4096];
static int  want_go;

/* Who sent the browser to the next page, for its Referer (fetch.h): the page
   it was on when a link, a form or the page's own script did, under that
   page's policy; nothing for an address typed or the history buttons. What
   was sent for the page on the screen is what its document.referrer says. */
static char nav_from[URL_TEXT];
static int  nav_policy;
static char page_referrer[URL_TEXT];

static void nav_from_here(void) {
    w_copy(nav_from, sizeof(nav_from), web_referrer_from, sizeof(nav_from));
    nav_policy = web_referrer_policy;
}
static int  go_is_post;

static void url_encode_into(char *out, int cap, int *at, const char *v) {
    static const char *hex = "0123456789ABCDEF";
    for (const char *q = v; *q && *at < cap - 4; q++) {
        unsigned char c = (unsigned char)*q;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
            || (c >= '0' && c <= '9')
            || c == '-' || c == '_' || c == '.' || c == '~')
            out[(*at)++] = (char)c;
        else if (c == ' ')
            out[(*at)++] = '+';
        else {
            out[(*at)++] = '%';
            out[(*at)++] = hex[c >> 4];
            out[(*at)++] = hex[c & 15];
        }
    }
    out[*at] = 0;
}

static void form_pair(char *out, int cap, int *at, const char *name, const char *value) {
    if (*at && *at < cap - 1) out[(*at)++] = '&';
    url_encode_into(out, cap, at, name);
    if (*at < cap - 1) out[(*at)++] = '=';
    url_encode_into(out, cap, at, value);
}

static int form_query(int form, int sender, char *out, int cap) {
    int at = 0;
    out[0] = 0;
    for (int i = 0; i < doc.count; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT) continue;

        int ck = lay_control_kind(&doc, i);
        if (ck == CTL_NONE || (ck == CTL_BUTTON && i != sender)) continue;
        if (form_of(i) != form || dom_attr(&doc, i, "disabled")) continue;

        const char *name = dom_attr(&doc, i, "name");
        if (!name || !*name) continue;
        if ((ck == CTL_CHECK || ck == CTL_RADIO) && !field_checked(i)) continue;

        if (ck==CTL_AREA) {
            form_pair(out,cap,&at,name,dom_area_value(&doc,i));
            continue;
        }
        char keep[1024];
        if (ck == CTL_BUTTON) {
            const char *value = dom_attr(&doc, i, "value");
            w_copy(keep, sizeof(keep), value ? value : "", sizeof(keep));
        } else if (ck == CTL_SELECT) {
            if (dom_attr(&doc, i, "multiple")) {
                for (int j = i; (j = dom_next_option(&doc,i,j)) >= 0;)
                    if (dom_option_marked(&doc,j) && !dom_option_locked(&doc,j))
                        form_pair(out, cap, &at, name, option_text(&doc,j,1));
                continue;
            }
            int option = dom_selected_option(&doc,i);
            if (option < 0 || dom_option_locked(&doc,option)) continue;
            w_copy(keep, sizeof(keep), option_text(&doc,option,1), sizeof(keep));
        } else if (ck == CTL_CHECK || ck == CTL_RADIO) {
            const char *vv = dom_attr(&doc, i, "value");
            w_copy(keep, sizeof(keep), vv && *vv ? vv : "on", sizeof(keep));
        } else {
            w_copy(keep, sizeof(keep), field_value(i, ck), sizeof(keep));
        }

        form_pair(out, cap, &at, name, keep);
    }
    out[at] = 0;
    return at;
}

static void submit_from(int form, int sender) {
    if (form < 0) return;

    char query[sizeof(post_body)];
    form_query(form, sender, query, (int)sizeof(query));

    const char *action = dom_attr(&doc, form, "action");
    const char *method = dom_attr(&doc, form, "method");
    if (sender >= 0) {
        const char *a = dom_attr(&doc, sender, "formaction");
        const char *m = dom_attr(&doc, sender, "formmethod");
        if (a) action = a;
        if (m) method = m;
    }
    int post = method && lay_same_fold(method, "post");

    /* A form with no action goes back to the page it is on, which is what
       the specification says and what a search box on a site relies on. */
    url_t target;
    if (action && *action) {
        if (!url_join(&base, action, &target)) return;
    } else {
        url_copy(&target, &here);
    }

    url_text(&target, go_to, sizeof(go_to));

    /* GET replaces the query with the fields. POST sends them in the body
       and the action's query still tells the server where they go. */
    if (!post) {
        for (int i = 0; go_to[i]; i++)
            if (go_to[i] == '?') { go_to[i] = 0; break; }
    }

    go_is_post = post;
    post_body[0] = 0;
    if (post) {
        w_copy(post_body, sizeof(post_body), query, sizeof(post_body));
    } else if (query[0]) {
        int n = w_len(go_to);
        if (n < (int)sizeof(go_to) - 2) {
            go_to[n++] = '?';
            go_to[n] = 0;
            w_copy(go_to + n, (int)sizeof(go_to) - n, query,
                   (int)sizeof(go_to) - n);
        }
    }
    want_go = 1;
}

static void submit_form(int form) { submit_from(form, -1); }

static int submit_button(int node) {
    if (lay_control_kind(&doc, node) != CTL_BUTTON) return 0;
    const char *type = dom_attr(&doc, node, "type");
    return !type || (!lay_same_fold(type, "reset") && !lay_same_fold(type, "button"));
}

/* Click handlers may remove a control, disable it or change its form. */
static void button_default(int node) {
    if (node < 0 || node >= doc.count || !submit_button(node) ||
        dom_attr(&doc, node, "disabled")) return;
    int f = form_of(node);
    if (f >= 0 && !jsdom_submitting(f)) submit_from(f, node);
}

/* What the page's own scripts did, for the status line to mention. */
static int   scripts_ran;
static int   scripts_changed;      /* one of them wrote to the document */
static char  script_err[128];
/* A handler that threw is worth saying once, and saying it on every click
   after that would bury whatever the status line was for. */
static int   said_script_err;

/* --- saying what happened ------------------------------------------------- */

static void say(const char *a, const char *b) {
    int n = 0;
    for (const char *p = a; *p && n < (int)sizeof(status) - 1; p++) status[n++] = *p;
    if (b) for (const char *p = b; *p && n < (int)sizeof(status) - 1; p++) status[n++] = *p;
    status[n] = 0;
}

static void say_more(const char *s) {
    int n = 0;
    while (status[n]) n++;
    for (const char *p = s; *p && n < (int)sizeof(status) - 1; p++) status[n++] = *p;
    status[n] = 0;
}

/* The status in two halves around what it says of the pictures, which
   changes as they come. */
static char status_head[sizeof(status)], status_tail[sizeof(status)];
static int  pics_said;                  /* the status has the halves to compose */
TAB_STATE_END

static const char *why(int rc) {
    switch (rc) {
        case WEB_ERR_SCHEME:  return "that is not an address this can fetch";
        case WEB_ERR_DOWN:    return "this machine has no address. It asks for "
                                     "one at startup, so either there is no "
                                     "card or nothing answered; the network "
                                     "panel next to the clock will ask again.";
        case WEB_ERR_RESOLVE: return "that name did not turn into an address. "
                                     "Either it does not exist, or the name "
                                     "server is not answering.";
        case WEB_ERR_BUSY:    return "every connection this machine has "
                                     "is in use";
        case WEB_ERR_TLS:     return "the connection would not prove who it was";
        case WEB_ERR_CONNECT: return "could not connect to that host";
        case WEB_ERR_SEND:    return "the request could not be sent";
        case WEB_ERR_EMPTY:   return "the server said nothing";
        case WEB_ERR_HEADERS: return "the answer was not http";
        case WEB_ERR_ENCODING: return "the answer was compressed in a way "
                                      "this cannot undo";
        default:              return "the fetch failed";
    }
}

/* The heading above the reason. A refused certificate and a machine that
   never got as far as sending a packet are different enough that giving them
   the same heading is how somebody ends up looking at the wrong thing. */
static const char *why_heading(int rc) {
    switch (rc) {
        case WEB_ERR_DOWN:    return "No network address";
        case WEB_ERR_RESOLVE: return "That name did not resolve";
        case WEB_ERR_TLS:     return "This connection was refused";
        default:              return "Cannot show this page";
    }
}

/* --- building the page ---------------------------------------------------
 *
 * Four passes over one tree, in this order because each needs the last: the
 * tree, then every style sheet that applies to it, then an index of those
 * rules, then the layout.
 */

/* Every declaration an element carries in its own style attribute, parsed
   once here instead of on every layout. A resize lays the page out again,
   and re-parsing the same declarations on every frame of a window drag is
   the difference between a reflow and a stutter. */
static void inline_style_of(int i) {
    css_parse_inline(&sheet, &doc, i, &inl[i]);
}

static void gather_inline_styles(void) {
    for (int i = 0; i < doc.count; i++) inline_style_of(i);
}

/* The style attributes a script changed since the page was last laid out,
   read again (jsdom.h, jsdom_next_restyled). They were read once, before
   any script ran, so el.style.display = 'none' changed the attribute and
   nothing on the screen. Each reading adds to the sheet's declarations;
   a page that restyles forever runs them out and its later changes are
   not seen, which the sheet's own overflow already stands for. */
static void restyle_changed(void) {
    for (int i; (i = jsdom_next_restyled()) >= 0; )
        if (i < doc.count) inline_style_of(i);
}

/* Whether an answer is worth asking for again, once: no answer, a server
   too busy to give one, or one cut short. One that said it was too busy is
   asked again after the pause it named (Retry-After), half a second if it
   named none and never more than two: the reader is waiting. */
static int ask_again(int rc, const response_t *r) {
    if (!(rc < 0 || rc == 429 || rc >= 500 || r->cut)) return 0;
    if (rc != 429 && rc != 503) return 1;
    int ms = 500;
    const char *h = r->head;
    for (int i = 0; h && i + 12 < r->hlen; i++) {
        if ((i == 0 || h[i - 1] == '\n') && w_starts_fold(h + i, "Retry-After:")) {
            const char *v = h + i + 12;
            while (*v == ' ') v++;
            if (*v >= '0' && *v <= '9') {
                int s = 0;
                while (*v >= '0' && *v <= '9' && s < 100) s = s * 10 + (*v++ - '0');
                ms = s * 1000;
            }
            break;
        }
    }
    if (ms > 2000) ms = 2000;
    sleep_ms(ms);
    return 1;
}

/* What a link or style element's media attribute allows: 0 when the sheet
   is not for this screen at all (print, a dark scheme), else the window
   widths it is for. A sheet for dark mode was read as though it were the
   page's, and a documentation site came out white on black. */
static int sheet_media(int el, int *lo, int *hi) {
    *lo = *hi = -1;
    const char *m = dom_attr(&doc, el, "media");
    if (!m || !*m) return 1;
    return css_mq(m, w_len(m), lo, hi);
}

/* The sheets the page carries itself: every style element, in order. */
/* Whether an element is inside a <template>, which holds markup a script
   may stamp out later and is otherwise not part of the page: not drawn, and
   its style sheets, links and pictures not the page's. GitHub keeps whole
   menus and dialogs in them, style elements included, and those rules were
   applied to the page. */
static int in_template(int el) {
    for (int p = doc.nodes[el].parent; p >= 0; p = doc.nodes[p].parent)
        if (doc.nodes[p].kind == DN_ELEMENT && doc.nodes[p].tag == T_OTHER
            && w_same_fold(dom_tag_name(&doc, p), "template")) return 1;
    return 0;
}

/* Each style and link element the base read, and what it gave (below,
   sheets_follow). */
static void source_add(int node, int r0, int ok);
static int rel_is_sheet(const char *rel);

static void gather_inline_sheets(void) {
    for (int i = 0; i < doc.count; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_STYLE)
            continue;
        if (in_template(i)) continue;
        int lo, hi, r0 = sheet.nrules;
        if (!sheet_media(i, &lo, &hi)) { source_add(i, r0, 1); continue; }
        const char *scope = dom_attr(&doc, i, "data-zs");      /* dom_shadows */
        int t = doc.nodes[i].first;
        while (t >= 0) {
            if (doc.nodes[t].kind == DN_TEXT && doc.nodes[t].text >= 0) {
                const char *s = doc.arena + doc.nodes[t].text;
                css_parse_style(&sheet, s, w_len(s), lo, hi, scope);
            }
            t = doc.nodes[t].next;
        }
        source_add(i, r0, 1);
    }
}

/* And the sheets it links to, which on a modern page is nearly all of them.
 *
 * Fetched here rather than skipped, because a page whose entire appearance
 * is in one linked file and which is shown without it is not the page. Each
 * one is another round trip, so there is a limit on how many are followed
 * and the limit is said out loud when it is reached rather than leaving
 * somebody wondering why one part of a page is styled and the rest is not. */
/* A linked sheet's url()s are relative to the sheet, and the layout knows
   only the page: each is written out against the sheet's own address before
   the sheet is read, into out. Its length, or -1 when it will not fit. A
   picture's own data: address and a drawing's #fragment are left alone. */
static int css_urls_from(const url_t *base, const char *in, int n, char *out, int cap) {
    int w = 0, i = 0;
    while (i < n) {
        if (i + 4 <= n && (in[i] == 'u' || in[i] == 'U') && w_lower(in[i + 1]) == 'r'
            && w_lower(in[i + 2]) == 'l' && in[i + 3] == '(' && (i == 0 || !css_ident(in[i - 1]))) {
            for (int k = 0; k < 4; k++) { if (w >= cap - 1) return -1; out[w++] = in[i++]; }
            while (i < n && in[i] == ' ') { if (w >= cap - 1) return -1; out[w++] = in[i++]; }
            char q = 0;
            if (i < n && (in[i] == '"' || in[i] == '\'')) { q = in[i]; if (w >= cap - 1) return -1; out[w++] = in[i++]; }
            int s0 = i;
            while (i < n && (q ? in[i] != q : (in[i] != ')' && in[i] != ' '))) i++;
            int len = i - s0;
            char rel[URL_TEXT], whole[URL_TEXT];
            const char *put = in + s0;
            int plen = len;
            if (len > 0 && len < (int)sizeof(rel) && !w_starts_fold(in + s0, "data:") && in[s0] != '#') {
                for (int k = 0; k < len; k++) rel[k] = in[s0 + k];
                rel[len] = 0;
                url_t u;
                if (url_join(base, rel, &u)) {
                    url_text(&u, whole, (int)sizeof(whole));
                    put = whole;
                    plen = w_len(whole);
                }
            }
            if (w + plen >= cap - 1) return -1;
            for (int k = 0; k < plen; k++) out[w++] = put[k];
            continue;
        }
        if (w >= cap - 1) return -1;
        out[w++] = in[i++];
    }
    out[w] = 0;
    return w;
}

/* A sheet read with its urls made whole (css_urls_from), or as it is when
   there is no room to. */
static char *sheet_abs;
static int sheet_abs_cap;
static void css_parse_sheet_in(const url_t *base, const char *css, int len, int lo, int hi, const char *scope) {
    int need = len + len / 4 + 4096;
    if (need > sheet_abs_cap) {
        free(sheet_abs);
        sheet_abs = (char *)malloc((u64)need);
        sheet_abs_cap = sheet_abs ? need : 0;
    }
    int n = sheet_abs ? css_urls_from(base, css, len, sheet_abs, sheet_abs_cap) : -1;
    if (n >= 0) css_parse_style(&sheet, sheet_abs, n, lo, hi, scope);
    else css_parse_style(&sheet, css, len, lo, hi, scope);
}

static void css_parse_sheet(const url_t *base, const char *css, int len, int lo, int hi) {
    css_parse_sheet_in(base, css, len, lo, hi, 0);
}

/* The sheets a sheet imports, fetched and read before it, which is where
   @import puts them in the cascade. One level: an import's own imports are
   not followed. They were skipped, and a site that keeps its whole style in
   one file imported by a small one had none. */
static void gather_imports(const url_t *base, const char *css, int len, int *fetched) {
    int at = 0, lo, hi, got;
    char href[URL_TEXT];
    char *buf = 0;
    while (*fetched < SHEETS_MAX && (got = css_next_import(css, len, &at, href, (int)sizeof(href), &lo, &hi))) {
        if (got < 0) continue;
        url_t u;
        if (!url_join(base, href, &u)) continue;
        if (!buf && !(buf = (char *)malloc(CSS_MAX))) return;
        response_t r;
        int rc = web_get(&u, buf, CSS_MAX, &r);
        if (rc < 200 || rc >= 300 || r.len <= 0) continue;
        css_parse_sheet(&u, r.body, r.len, lo, hi);
        (*fetched)++;
    }
    if (buf) free(buf);
}

/* Whether this address was already read for this page: a page that links
   the same sheet five times (one does) spent five of its slots on it. */
#define SHEETS_SEEN 128
TAB_STATE_BEGIN
static char sheets_seen[SHEETS_SEEN][URL_TEXT];
static int nsheets_seen;

static int sheet_seen(const char *url) {
    for (int k = 0; k < nsheets_seen; k++) if (w_same(sheets_seen[k], url)) return 1;
    if (nsheets_seen < SHEETS_SEEN) w_copy(sheets_seen[nsheets_seen++], URL_TEXT, url, URL_TEXT);
    return 0;
}

static int ahead_take(const url_t *u, const char **out);

static int gather_linked_sheets(int *fetched, int *skipped) {
    *fetched = *skipped = 0;
    nsheets_seen = 0;
    for (int i = 0; i < doc.count; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_LINK)
            continue;
        if (in_template(i)) continue;
        const char *rel = dom_attr(&doc, i, "rel");
        const char *href = dom_attr(&doc, i, "href");
        if (!rel || !href || !*href) continue;

        /* rel can be a list, and "stylesheet alternate" is one this should
           not take: an alternate sheet is one the reader has not chosen. */
        if (!rel_is_sheet(rel)) continue;
        int lo, hi, r0 = sheet.nrules;
        /* One for another medium, or switched off, is fetched only if a
           script makes it one for the screen (sheets_follow). */
        if (!sheet_media(i, &lo, &hi) || dom_attr(&doc, i, "disabled")) { source_add(i, r0, -1); continue; }

        if (*fetched >= SHEETS_MAX) { (*skipped)++; source_add(i, r0, -2); continue; }

        url_t u;
        if (!url_join(&base, href, &u)) { (*skipped)++; source_add(i, r0, 0); continue; }
        char whole[URL_TEXT];
        url_text(&u, whole, (int)sizeof(whole));
        if (sheet_seen(whole)) { source_add(i, r0, 1); continue; }

        /* Asked for already, with the page's other files (files_ahead). */
        const char *text = 0;
        int len = ahead_take(&u, &text);
        if (len <= 0) {
            response_t r;
            int rc = web_get(&u, cssbuf, CSS_MAX, &r);
            /* Asked for again, once, when the answer was no answer, the server
               said it was busy or it stopped short: one sheet that failed on the
               way is a page drawn with none of its style (Wikipedia's, after a
               burst of fetching). */
            if (ask_again(rc, &r)) rc = web_get(&u, cssbuf, CSS_MAX, &r);
            /* An empty sheet is a sheet with no rules in it: Mastodon serves
               its custom one so, and it was told as one not read. */
            if (rc < 200 || rc >= 300 || r.cut) { (*skipped)++; source_add(i, r0, 0); continue; }
            text = r.body;
            len = r.len;
        }
        gather_imports(&u, text, len, fetched);
        css_parse_sheet(&u, text, len, lo, hi);
        (*fetched)++;
        source_add(i, r0, 1);
    }
    return *fetched;
}

/* --- the page's styles as its scripts change them --------------------------------------
 *
 * The sheet is made once, before any script runs (build), and what the
 * scripts did to the page's styles after that never reached it: a style
 * element added or written, a stylesheet link added, a rule put in through
 * the CSSOM (jscssom.h). React pages whose styles emotion or
 * styled-components make in the browser came out with none, and a sheet a
 * page loads the way most do now -- preloaded, made a stylesheet by its
 * onload, or linked for print until its onload says all -- never applied.
 *
 * So what the page's own sheets gave is kept (the base), with each style
 * and link element that gave some and the rules it gave, and whenever the
 * page's styles are no longer what the sheet was made from (styles_print),
 * everything after the base is thrown away and read again: an element that
 * has gone or changed has its base rules switched off, and every style
 * element, link and adopted sheet that is not in the base as it was is read
 * after it, in the page's order. A changed element's rules so come after all
 * the base, where a browser would keep its place among them: which rule wins
 * a tie can differ, which rules there are cannot.
 *
 * A link a script adds is fetched once (links_kept), as is a preloaded sheet
 * and one linked for another medium, and the page is told whether each
 * arrived (jsdom_link_loaded): webpack waits for that before it runs the
 * code the sheet came with. */
typedef struct { int nrules, nsels, ndecls, nnegs, ncontainers, nanimations, used, nlayers, overflowed; } sheet_mark_t;
static sheet_mark_t base_mark;
static int base_decl_n[CSS_RULES];
#define SOURCES_MAX 512
/* ok: 1 fetched, 0 failed, -1 not asked for (another medium), -2 past the
   limit on how many sheets a page may have fetched, and never to be. */
static struct { int node, r0, r1, ok; unsigned hash; } sources[SOURCES_MAX];
static int nsources;
static unsigned styles_made;          /* styles_print when the sheet was last made */
static unsigned styles_dom_seen, styles_css_seen;   /* the tree's and the sheets' versions then */
static int styles_live;               /* the page has scripts, which can change them */

static unsigned mix_text(unsigned h, const char *s) {
    for (; s && *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h * 31u + (s ? 1u : 0u);
}

/* What an element's contribution was read from: a style element's text and
   media, a link's rel, address, medium and whether it is switched off. */
static unsigned source_hash(int i) {
    unsigned h = doc.nodes[i].tag == T_STYLE ? dom_text_hash(&doc, i) : 2166136261u;
    h = mix_text(h, dom_attr(&doc, i, "media"));
    if (doc.nodes[i].tag == T_LINK) {
        h = mix_text(h, dom_attr(&doc, i, "rel"));
        h = mix_text(h, dom_attr(&doc, i, "href"));
        h = mix_text(h, dom_attr(&doc, i, "as"));
        if (dom_attr(&doc, i, "disabled")) h ^= 0x9E3779B9u;
    }
    return h;
}

/* --- shadow trees a script attached -------------------------------------------------
 *
 * The page is laid out from a copy with each in place (dom.h, dom_flat;
 * page_drawn), and each tree's style elements and adopted sheets reach that
 * tree alone, scoped to a name made from what they are: every copy of one
 * component adopts the same sheets, so the copies share a name and one
 * reading of them, where a name each would have read the component's sheets
 * again for every copy of it on the page. A tree with none has no name.
 * As many as jsdom keeps (JD_SHADOWS): with room for 1024, Rotten Tomatoes'
 * header, attached after a thousand other components, was not drawn as a
 * tree, and the red bar its shadow sheet gives it was not there. */
#define TREES_MAX 8192
static int trees_n;
static int tree_host[TREES_MAX], tree_root[TREES_MAX];
static unsigned tree_key[TREES_MAX];          /* what its sheets are, in one number; 0 for none */
static char tree_scope[TREES_MAX][DOM_SCOPE];
static unsigned trees_dom_seen, trees_css_seen;
static int trees_known;

static unsigned tree_sources(int s, int root) {
    unsigned h = 2166136261u;
    int any = 0;
    for (int i = doc.nodes[root].first; i >= 0; i = dom_next(&doc, i, root)) {
        if (doc.nodes[i].kind != DN_ELEMENT) continue;
        int tag = doc.nodes[i].tag;
        if (tag != T_STYLE && tag != T_LINK) continue;
        h = (h ^ source_hash(i)) * 16777619u;
        /* One a script has changed is this tree's alone. */
        if (jsdom_sheet_override(i, 0, 0)) h = (h ^ (unsigned)i ^ 0x5bd1e995u) * 16777619u;
        any = 1;
    }
    const char *t;
    int n;
    u32 id;
    for (int k = 0; jsdom_shadow_adopted(s, k, &t, &n, &id); k++) {
        h = (h ^ id) * 16777619u;
        any = 1;
    }
    return any ? (h ? h : 1) : 0;
}

/* The trees as the scripts have left them, worked out again only when the
   tree or a sheet has changed since. */
static void trees_gather(void) {
    unsigned dv = jsdom_dom_version(), cv = jsdom_css_version();
    if (trees_known && dv == trees_dom_seen && cv == trees_css_seen) return;
    trees_known = 1;
    trees_dom_seen = dv;
    trees_css_seen = cv;
    trees_n = 0;
    int h, r;
    for (int s = 0; trees_n < TREES_MAX && jsdom_shadow(s, &h, &r); s++) {
        unsigned key = tree_sources(s, r);
        tree_host[trees_n] = h;
        tree_root[trees_n] = r;
        tree_key[trees_n] = key;
        char *sc = tree_scope[trees_n];
        sc[0] = 0;
        if (key) {
            static const char hex[] = "0123456789abcdef";
            sc[0] = 'f';
            for (int k = 0; k < 8; k++) sc[1 + k] = hex[(key >> (28 - 4 * k)) & 15];
            sc[9] = 0;
        }
        trees_n++;
    }
}

/* rel="stylesheet", as one word of a list, but not an alternate sheet, which
   is one the reader has not chosen. */
static int rel_is_sheet(const char *rel) {
    int yes = 0, alt = 0;
    for (const char *p = rel; p && *p; ) {
        while (*p == ' ' || *p == '\t' || *p == '\n') p++;
        const char *w = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n') p++;
        int n = (int)(p - w);
        if (n == 10 && w_starts_fold(w, "stylesheet")) yes = 1;
        if (n == 9 && w_starts_fold(w, "alternate")) alt = 1;
    }
    return yes && !alt;
}

static int source_of(int node) {
    for (int k = 0; k < nsources; k++) if (sources[k].node == node) return k;
    return -1;
}

static void source_add(int node, int r0, int ok) {
    if (nsources >= SOURCES_MAX) return;
    sources[nsources].node = node;
    sources[nsources].r0 = r0;
    sources[nsources].r1 = sheet.nrules;
    sources[nsources].ok = ok;
    sources[nsources].hash = source_hash(node);
    nsources++;
}

static int node_in_page(int i) {
    for (int k = 0; i >= 0 && k < DOM_NODES; k++) {
        if (i == doc.root) return 1;
        i = doc.nodes[i].parent;
    }
    return 0;
}

/* The next node in the page's order, leaving out what is inside a template. */
static int next_in_page(int i) {
    const dnode *x = &doc.nodes[i];
    if (x->first >= 0 && !(x->kind == DN_ELEMENT && x->tag == T_OTHER
                           && w_same_fold(dom_tag_name(&doc, i), "template"))) return x->first;
    while (i >= 0) {
        if (doc.nodes[i].next >= 0) return doc.nodes[i].next;
        i = doc.nodes[i].parent;
    }
    return -1;
}

/* Everything the page's styles are made from, in one number. */
static unsigned styles_print(void) {
    unsigned h = 2166136261u ^ jsdom_css_version();
    for (int i = 0; i < doc.count; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT) continue;
        int tag = doc.nodes[i].tag;
        if (tag != T_STYLE && tag != T_LINK) continue;
        int live = node_in_page(i) && !in_template(i);
        h = (h ^ (unsigned)i) * 16777619u;
        h = (h ^ (unsigned)live) * 16777619u;
        if (live) h = (h ^ source_hash(i)) * 16777619u;
    }
    trees_gather();
    for (int t = 0; t < trees_n; t++) h = (h ^ tree_key[t]) * 16777619u;
    return h * 31u + (unsigned)trees_n;
}

/* Linked sheets fetched after the page was built, kept for the page: read
   again at every change to the page's styles, they would otherwise be asked
   for again each time. */
#define LINKS_KEPT 48
#define LINKS_BYTES (3 * 1024 * 1024)
static struct { char url[URL_TEXT]; char *text; int len; } links_kept[LINKS_KEPT];
static int nlinks_kept, links_kept_bytes;

static void links_forget(void) {
    for (int k = 0; k < nlinks_kept; k++) free(links_kept[k].text);
    nlinks_kept = 0;
    links_kept_bytes = 0;
}

/* A linked sheet's text, and its length, or -1 when it would not come. The
   text may be in cssbuf, and last only until that is used again. */
static int link_text(url_t *u, const char **text) {
    char whole[URL_TEXT];
    url_text(u, whole, (int)sizeof(whole));
    for (int k = 0; k < nlinks_kept; k++)
        if (w_same(links_kept[k].url, whole)) {
            *text = links_kept[k].text;
            return links_kept[k].text ? links_kept[k].len : -1;
        }
    response_t r;
    int rc = web_get(u, cssbuf, CSS_MAX, &r);
    if (ask_again(rc, &r)) rc = web_get(u, cssbuf, CSS_MAX, &r);
    /* Empty is a sheet with no rules, not one that failed: its link is told
       load, not error. */
    int ok = rc >= 200 && rc < 300 && r.len >= 0 && !r.cut;
    char *copy = 0;
    if (ok && links_kept_bytes + r.len <= LINKS_BYTES && (copy = (char *)malloc((u64)r.len + 1))) {
        for (int i = 0; i < r.len; i++) copy[i] = r.body[i];
        copy[r.len] = 0;
        links_kept_bytes += r.len;
    }
    if (nlinks_kept < LINKS_KEPT && (copy || !ok)) {
        w_copy(links_kept[nlinks_kept].url, URL_TEXT, whole, URL_TEXT);
        links_kept[nlinks_kept].text = copy;
        links_kept[nlinks_kept].len = ok ? r.len : 0;
        nlinks_kept++;
    } else if (copy) {
        free(copy);
        links_kept_bytes -= r.len;
        copy = 0;
    }
    if (!ok) return -1;
    *text = copy ? copy : r.body;
    return r.len;
}

/* For a script that reads a linked sheet's rules (jscssom.h, jcs_ready). */
static int sheet_text_for_script(const char *href, const char **text) {
    url_t u;
    if (!url_join(&base, href, &u)) return -1;
    return link_text(&u, text);
}

/* Each stylesheet link and preloaded sheet in the page, told once whether
   it arrived; one the base did not fetch is fetched for that. */
#define REPORTED_MAX 256
static struct { int node; unsigned href; } reported[REPORTED_MAX];
static int nreported;

static void links_report(void) {
    if (!styles_live || doc.root < 0) return;
    for (int i = doc.root; i >= 0; i = next_in_page(i)) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_LINK) continue;
        const char *rel = dom_attr(&doc, i, "rel"), *href = dom_attr(&doc, i, "href");
        const char *as = dom_attr(&doc, i, "as");
        if (!rel || !href || !*href || dom_attr(&doc, i, "disabled")) continue;
        int is_sheet = rel_is_sheet(rel);
        if (!is_sheet && !(w_same_fold(rel, "preload") && as && w_same_fold(as, "style"))) continue;
        unsigned h = mix_text(2166136261u, href);
        int k = 0;
        while (k < nreported && !(reported[k].node == i && reported[k].href == h)) k++;
        if (k < nreported) continue;
        int s = source_of(i);
        if (s >= 0 && sources[s].ok == -2) continue;
        if (nreported >= REPORTED_MAX) return;
        reported[nreported].node = i;
        reported[nreported].href = h;
        nreported++;
        int ok;
        if (is_sheet && s >= 0 && sources[s].ok >= 0) ok = sources[s].ok;
        else {
            url_t u;
            const char *t;
            ok = url_join(&base, href, &u) && link_text(&u, &t) >= 0;
        }
        jsdom_link_loaded(i, ok);
    }
}

/* What the page's own sheets gave, before any script ran. */
static void styles_base(void) {
    base_mark.nrules = sheet.nrules;
    base_mark.nsels = sheet.nsels;
    base_mark.ndecls = sheet.ndecls;
    base_mark.nnegs = sheet.nnegs;
    base_mark.ncontainers = sheet.ncontainers;
    base_mark.nanimations = sheet.nanimations;
    base_mark.used = sheet.used;
    base_mark.nlayers = sheet.nlayers;
    base_mark.overflowed = sheet.overflowed;
    for (int r = 0; r < sheet.nrules; r++) base_decl_n[r] = sheet.rules[r].decl_n;
    styles_made = styles_print();
}

/* What one style or link element gives, read into the sheet: for the
   document, or for the shadow tree `scope` names. k is its place in the
   base's sources, or -1. */
static void sheet_read(int i, int k, const char *scope) {
    int lo, hi;
    if (!sheet_media(i, &lo, &hi)) return;
    const char *ov = 0;
    int ovn = 0, has_ov = jsdom_sheet_override(i, &ov, &ovn);
    if (doc.nodes[i].tag == T_STYLE) {
        if (has_ov) { css_parse_style(&sheet, ov, ovn, lo, hi, scope); return; }
        for (int t = doc.nodes[i].first; t >= 0; t = doc.nodes[t].next)
            if (doc.nodes[t].kind == DN_TEXT && doc.nodes[t].text >= 0) {
                const char *s = doc.arena + doc.nodes[t].text;
                css_parse_style(&sheet, s, w_len(s), lo, hi, scope);
            }
        return;
    }
    const char *rel = dom_attr(&doc, i, "rel"), *href = dom_attr(&doc, i, "href");
    if (!rel || !href || !*href || !rel_is_sheet(rel) || dom_attr(&doc, i, "disabled")) return;
    if (k >= 0 && sources[k].ok == -2) return;
    url_t u;
    if (!url_join(&base, href, &u)) return;
    if (has_ov) { css_parse_sheet_in(&u, ov, ovn, lo, hi, scope); return; }
    const char *text;
    int n = link_text(&u, &text);
    if (n > 0) css_parse_sheet_in(&u, text, n, lo, hi, scope);
}

static void sheets_remake(void) {
    sheet.nrules = base_mark.nrules;
    sheet.nsels = base_mark.nsels;
    sheet.ndecls = base_mark.ndecls;
    sheet.nnegs = base_mark.nnegs;
    sheet.ncontainers = base_mark.ncontainers;
    sheet.nanimations = base_mark.nanimations;
    sheet.used = base_mark.used;
    sheet.nlayers = base_mark.nlayers;
    sheet.overflowed = base_mark.overflowed;
    for (int r = 0; r < base_mark.nrules; r++) sheet.rules[r].decl_n = base_decl_n[r];

    /* The base's elements that no longer give what they gave. */
    static unsigned char intact[SOURCES_MAX];
    for (int k = 0; k < nsources; k++) {
        int i = sources[k].node;
        intact[k] = node_in_page(i) && !in_template(i) && source_hash(i) == sources[k].hash
                    && !jsdom_sheet_override(i, 0, 0);
        if (!intact[k])
            for (int r = sources[k].r0; r < sources[k].r1; r++) sheet.rules[r].decl_n = 0;
    }

    /* And everything else, in the page's order. */
    for (int i = doc.root; i >= 0; i = next_in_page(i)) {
        if (doc.nodes[i].kind != DN_ELEMENT) continue;
        int tag = doc.nodes[i].tag;
        if (tag != T_STYLE && tag != T_LINK) continue;
        int k = source_of(i);
        if (k >= 0 && intact[k]) continue;
        sheet_read(i, k, dom_attr(&doc, i, "data-zs"));
    }
    const char *t;
    int n;
    for (int k = 0; jsdom_adopted(k, &t, &n); k++) if (n > 0) css_parse_in(&sheet, t, n, -1, -1);

    /* Each shadow tree's own, for it alone, read once for the trees that
       share them. */
    trees_gather();
    for (int tr = 0; tr < trees_n; tr++) {
        if (!tree_key[tr]) continue;
        int again = 0;
        for (int u = 0; u < tr && !again; u++) again = tree_key[u] == tree_key[tr];
        if (again) continue;
        int r = tree_root[tr];
        for (int i = doc.nodes[r].first; i >= 0; i = dom_next(&doc, i, r))
            if (doc.nodes[i].kind == DN_ELEMENT && (doc.nodes[i].tag == T_STYLE || doc.nodes[i].tag == T_LINK))
                sheet_read(i, -1, tree_scope[tr]);
        for (int k = 0; jsdom_shadow_adopted(tr, k, &t, &n, 0); k++)
            if (n > 0) css_parse_style(&sheet, t, n, -1, -1, tree_scope[tr]);
    }

    /* Style attributes read since the base, whose declarations went with
       everything else after it. */
    for (int i = 0; i < doc.count; i++)
        if (inl[i].n > 0 && inl[i].at >= base_mark.ndecls) inline_style_of(i);
    css_index(&sheet, &index_);
    links_report();
}

/* The sheet made again when the page's styles have changed since. */
static void sheets_follow(void) {
    if (!styles_live) return;
    styles_dom_seen = jsdom_dom_version();
    styles_css_seen = jsdom_css_version();
    unsigned now = styles_print();
    if (now == styles_made) return;
    styles_made = now;
    sheets_remake();
}

/* The same for getComputedStyle, which a script may ask in a loop a thousand
   times over: styles_print walks every node, so it is worked out only when
   the tree or a sheet has changed since it last was. */
static void sheets_follow_if_changed(void) {
    if (!styles_live) return;
    if (jsdom_dom_version() == styles_dom_seen && jsdom_css_version() == styles_css_seen) return;
    sheets_follow();
}


/* A script with a src, fetched. Handed to jsdom.h, which knows how to run
   one and deliberately knows nothing about where it came from.

   Relative to the page, the way every other address on it is: a page at
   /a/b.html asking for c.js means /a/c.js, and resolving that is url_join's
   job and not this one's. */
/* How much memory the machine has free, for jsdom.h to ask before it runs a
   script (jd_room_for): running one costs many times its size, and a
   program that touches a page the machine does not have is ended (a one
   megabyte script did that to the browser on a 64 megabyte machine). The
   host build's kernel cannot say. */
static long long free_memory(void) {
    zelr_sysinfo si;
    if (sysinfo(&si) < 0 || si.mem_total_kb == 0) return -1;
    return (long long)si.mem_free_kb * 1024;
}

static int ahead_take(const url_t *u, const char **out);

static int fetch_script(const char *src, const char **out) {
    if (scripts_outside >= SCRIPTS_MAX || scripts_bytes >= SCRIPTS_BYTES || !scriptbuf) return 0;

    url_t u;
    if (!url_join(&base, src, &u)) return 0;

    /* Asked for already, with the page's other files (scripts_ahead). */
    int got = ahead_take(&u, out);
    if (got > 0) {
        if (scripts_bytes + got > SCRIPTS_BYTES) return 0;
        scripts_outside++;
        scripts_bytes += got;
        return got;
    }

    response_t r;
    int rc = web_get(&u, scriptbuf, SCRIPT_MAX, &r);
    /* Asked for again, once, as a sheet is: PeerTube's app is seventy-odd
       modules, every one of which must come, and one dropped by a busy
       server was the whole page not drawn. */
    if (ask_again(rc, &r)) rc = web_get(&u, scriptbuf, SCRIPT_MAX, &r);
    if (rc >= 200 && rc < 300 && r.len == 0 && !r.cut && scripts_outside < SCRIPTS_MAX) {
        /* An empty file is a script that does nothing, and a module with
           nothing in it a module; nought is what a file that would not come
           is told by, so it is handed over as one space. */
        scripts_outside++;
        *out = " ";
        return 1;
    }
    if (rc < 200 || rc >= 300 || r.len <= 0) return 0;
    /* Half a script is a syntax error somewhere in its middle, and the page
       is better told the file would not come. */
    if (r.truncated || r.cut || scripts_bytes + r.len > SCRIPTS_BYTES) return 0;

    scripts_outside++;
    scripts_bytes += r.len;
    *out = r.body;
    return r.len;
}

/* What a script asked the network for.
 *
 * Same origin is not enforced. The request carries the jar's cookies for
 * the address it goes to, as every request this browser makes does
 * (fetch.h), so a page can ask another site for what that site would show
 * the reader anyway, and read the answer -- which a browser with CORS
 * refuses. This one has no CORS: it is said here rather than pretended, and
 * it is a gap, not a boundary.
 *
 * The address is resolved against the page, so a script may ask for a path
 * the way it would write one in a link. */
/* The page's own lines, and Origin, which the standard sends with a
   request to another site and with any that is not a GET or a HEAD. */
#define REQUEST_LINES (4096 + URL_TEXT)
static void request_lines(const url_t *u, const char *method, const char *headers, char *extra) {
    int sizeof_extra = REQUEST_LINES;
    w_copy(extra, sizeof_extra, headers ? headers : "", sizeof_extra);
    int cross = u->secure != here.secure || u->port != here.port || !w_same_fold(u->host, here.host);
    int plain = !method || w_same_fold(method, "GET") || w_same_fold(method, "HEAD");
    if (cross || !plain) {
        char origin[URL_TEXT];
        int w = 0;
        const char *from = web_referrer_from;
        if (w_starts_fold(from, "http://") || w_starts_fold(from, "https://")) {
            int slashes = 0;
            for (; from[w] && w < (int)sizeof(origin) - 1; w++) {
                if (from[w] == '/' && ++slashes == 3) break;
                if (from[w] == '?' || from[w] == '#') break;
                origin[w] = from[w];
            }
        } else {
            w_copy(origin, sizeof(origin), "null", sizeof(origin));
            w = 4;
        }
        origin[w] = 0;
        int e = w_len(extra);
        if (e + w + 12 < sizeof_extra) {
            w_copy(extra + e, sizeof_extra - e, "Origin: ", sizeof_extra - e);
            e += 8;
            w_copy(extra + e, sizeof_extra - e, origin, sizeof_extra - e);
            e += w;
            w_copy(extra + e, sizeof_extra - e, "\r\n", sizeof_extra - e);
        }
    }
}

/* Each request a page's scripts make, as it starts (a status of nought) and
   as it ends, for a host tool to hear (scriptdump's "net"); on the machine it
   is nothing. */
#ifndef ASK_SEEN
#define ASK_SEEN(method, url, status) ((void)0)
#endif

/* Whether a page's script may be given what is at this address. Never a file
   on the machine, whatever the page: a page saved from the web and opened
   here is a file page, and its script could read the machine's files and
   send them anywhere. A page's own sheets, pictures and script files are the
   browser's to read, through ask_begin's other callers and fetch_script; a
   video's file stretches are read only by the decoder (jd_asking_media).
   Every way a script asks comes through here: fetch and XMLHttpRequest as
   asks (ask_start), a worker's fetch and sendBeacon through do_request. */
static int script_may_ask(const char *url) {
    url_t u;
    return jd_asking_media || !url_join(&base, url, &u) || u.secure != URL_FILE;
}

static int do_request(const char *method, const char *url, const char *body, int blen,
                      const char *type, const char *headers, jd_reply *out) {
    static char landed[URL_TEXT];
    static char ctype[64];
    out->body = 0;
    out->len = 0;
    out->status = 0;
    out->type = 0;
    out->url = 0;
    out->head = 0;
    out->hlen = 0;
    if (asks_made >= ASKS_MAX || !replybuf) return 0;
    if (!script_may_ask(url)) { out->status = WEB_ERR_SCHEME; return 0; }

    url_t u;
    if (!url_join(&base, url, &u)) return 0;
    static char extra[REQUEST_LINES];
    request_lines(&u, method, headers, extra);

    response_t r;
    web_method = method && !w_same_fold(method, "GET") ? method : 0;
    web_body_type = type;
    web_body_len = body ? blen : -1;
    web_extra = extra;
    web_accept = "*/*";
    int rc = body ? web_post(&u, body, replybuf, REPLY_MAX, &r)
                  : web_get(&u, replybuf, REPLY_MAX, &r);
    web_method = 0;
    web_body_type = 0;
    web_body_len = -1;
    web_extra = 0;
    web_accept = 0;

    asks_made++;
    out->status = rc;
    ASK_SEEN(method ? method : "GET", url, rc);
    if (rc <= 0) return 0;
    /* Where it ended up, after any redirect (web_send follows them in u),
       and what the server said it was. */
    url_text(&u, landed, sizeof(landed));
    w_copy(ctype, sizeof(ctype), r.ctype, sizeof(ctype));
    out->url = landed;
    out->type = ctype;
    out->head = r.head;
    out->hlen = r.hlen;
    if (r.len <= 0) return 0;
    out->body = r.body;
    out->len = r.len;
    return r.len;
}

/* --- a page's requests, answered while it goes on --------------------------
 *
 * The same requests, each started on one pass and asked on the next ones
 * for what has come (fetch.h, web_job), so the page's timers, its frames,
 * its video and the reader's input go on while an answer arrives: done the
 * way above, a video's next stretch or a script's fetch() held the whole
 * browser for as long as it took. A few at a time, each slot keeping its
 * connection between requests, since the machine has six sockets in all;
 * one asked for while every slot is busy waits for a later pass. A slot
 * whose connection is to where a new request goes is chosen first. */
#define ASK_SLOTS 3

typedef struct {
    int     used;                       /* a request is under way, or answered and not yet ended */
    web_job job;
    char    method[16], type[96];
    char    extra[REQUEST_LINES];
    char   *body;                       /* a copy: the page's string may go before a retry needs it */
    char    landed[URL_TEXT], ctype[64];
    int     idle_since;                 /* the tick it was last ended */
    int     bundle_since;               /* first poll of a complete large script */
} ask_t;

static ask_t asks[ASK_SLOTS];
static int asks_ready;

static void asks_init(void) {
    if (asks_ready) return;
    for (int i = 0; i < ASK_SLOTS; i++) web_job_init(&asks[i].job);
    asks_ready = 1;
}

/* A connection kept by a slot nobody is using, hung up once it has been
   idle for five seconds -- or now, when a connection is wanted and every
   socket is taken. The machine's six are for everything on it: a page's
   WebSockets, the next page, another program. */
#define ASK_IDLE 500
static void asks_hang_up_idle(int now_too) {
    if (!asks_ready) return;
    int now = ticks();
    for (int i = 0; i < ASK_SLOTS; i++)
        if (!asks[i].used && asks[i].job.sock >= 0 && (now_too || now - asks[i].idle_since > ASK_IDLE))
            web_job_hangup(&asks[i].job);
}

static void asks_tidy(void) { asks_hang_up_idle(0); }

typedef struct {
    const char *source, *accept, *destination;
    int policy, resource;
} frame_fetch;

static int ask_begin_as(const char *method, const char *url, const char *body, int blen,
                        const char *type, const char *headers, int max, int counted, const frame_fetch *frame) {
    asks_init();
    if (counted && asks_made >= ASKS_MAX) return -2;
    url_t u;
    if (!url_join(&base, url, &u)) return WEB_ERR_SCHEME;
    int pick = -1;
    for (int i = 0; i < ASK_SLOTS; i++) {
        if (asks[i].used) continue;
        if (web_job_at(&asks[i].job, &u)) { pick = i; break; }
        if (pick < 0 || (asks[pick].job.sock >= 0 && asks[i].job.sock < 0)) pick = i;
    }
    if (pick < 0) return -1;
    ask_t *a = &asks[pick];
    w_copy(a->method, sizeof(a->method), method ? method : "GET", sizeof(a->method));
    w_copy(a->type, sizeof(a->type), type ? type : "", sizeof(a->type));
    if (frame) {
        /* A frame navigation and its own classic scripts/styles are GETs.
           Keep the parent fetch API's Origin header out of both. */
        const char *meta=u.secure ? frame->destination : "";
        w_copy(a->extra,sizeof(a->extra),meta,sizeof(a->extra));
    } else request_lines(&u, method, headers, a->extra);
    if (a->body) free(a->body);
    a->body = 0;
    if (body) {
        a->body = (char *)malloc((u64)blen + 1);
        if (!a->body) return WEB_ERR_BUSY;
        for (int i = 0; i < blen; i++) a->body[i] = body[i];
        a->body[blen] = 0;
    }
    if (counted) asks_made++;
    a->used = 1;
    a->bundle_since = 0;
    const char *accept=frame ? frame->accept : "*/*";
    const char *source=frame ? frame->source : web_referrer_from;
    int policy=frame ? frame->policy : web_referrer_policy;
    int rc = web_job_start(&a->job, &u, a->method, a->body, blen, type ? a->type : 0, a->extra, accept, max, source, policy);
    if (rc == WEB_ERR_BUSY) {
        asks_hang_up_idle(1);
        rc = web_job_start(&a->job, &u, a->method, a->body, blen, type ? a->type : 0, a->extra, accept, max, source, policy);
    }
    if (rc < 0) {
        a->used = 0;
        return rc < -1 ? rc : -2;
    }
    a->job.stay_on_origin=frame && frame->resource;
    ASK_SEEN(a->method, url, 0);
    return pick;
}

static int ask_begin(const char *method, const char *url, const char *body, int blen,
                     const char *type, const char *headers, int max, int counted) {
    return ask_begin_as(method,url,body,blen,type,headers,max,counted,0);
}

static int frame_start(jframe *f,const char *url,int kind,int node,int max) {
    if (!script_may_ask(url)) return WEB_ERR_SCHEME;
    const ddoc *d=kind ? f->tree : &doc;
    if (kind==JF_NESTED) {
        url_t from,to;
        const char *base=jf_nested_base(f);
        if (!base || !url_parse(base,&from) || !url_parse(url,&to) ||
            from.secure!=to.secure || from.port!=to.port || !w_same_fold(from.host,to.host))
            return WEB_ERR_SCHEME;
    }
    int policy=web_policy_of(dom_attr(d,node,"referrerpolicy"));
    int child=kind && jf_network_ok(f->url);
    /* Do not expose the creator's URL through an inherited document. */
    if (kind==JF_NESTED && !child) policy=REF_NONE;
    if (policy<0 && child) policy=web_policy_of(f->refpol);
    if (policy<0) policy=child ? REF_STRICT_CROSS : web_referrer_policy;
    frame_fetch frame={
        child ? f->url : web_referrer_from,
        kind==JF_IMAGE ? "image/webp,image/png,image/jpeg,image/gif,image/svg+xml" :
        kind==JF_SCRIPT ? "*/*" : kind==JF_STYLE ? "text/css,*/*;q=0.1" : "text/html,*/*;q=0.8",
        kind==JF_IMAGE ? "Sec-Fetch-Dest: image\r\nSec-Fetch-Mode: no-cors\r\n" :
        kind==JF_SCRIPT ? "Sec-Fetch-Dest: script\r\nSec-Fetch-Mode: no-cors\r\n" :
        kind==JF_STYLE ? "Sec-Fetch-Dest: style\r\nSec-Fetch-Mode: no-cors\r\n" :
                         "Sec-Fetch-Dest: iframe\r\nSec-Fetch-Mode: navigate\r\n",
        policy,kind!=0
    };
    return ask_begin_as("GET",url,0,0,0,0,max,1,&frame);
}

static int theater, shell_since, theater_started, watch_styles;
static int watch_verify, watch_notice, watch_segment_at, jump_slot = -1;
static double watch_retry;
/* An unbuffered user seek can precede the first refusal. Remember a
   fallback for that one element and target only, never a page seek. */
static int watch_jump_at, watch_jump_slot, watch_returned;
static double watch_jump_from, watch_jump_to;

/* The desktop shell is separate from the player scripts. Loading it can
   occupy a socket and then the interpreter for seconds. Keep it queued
   briefly so the player can start, then let the page finish starting. */
static int defer_watch_shell(const char *src) {
    if (!theater || !src || !yt_is_watch(&here)) return 0;
    url_t u;
    if (!url_join(&base, src, &u) || !site_is_youtube(&u) ||
        !w_starts_fold(u.path, "/s/_/ytmainappweb/_/js/")) return 0;
    /* Verification and sign-in may depend on the page shell even while
       a video is visible. Never starve it for the length of a lecture. */
    if (theater_started && shell_since) return ticks() - shell_since < 150;
    /* The shell can be queued before the first MediaSource exists. Give
       the player a head start even in that ordering. */
    if (!shell_since) shell_since = ticks();
    return ticks() - shell_since < 500;
}

/* A script element's file, which a page's script put in (jsnet.h,
   jsdom_script_asks_with): counted as the scripts the page was written with
   are, against SCRIPTS_MAX and SCRIPTS_BYTES, and not as a request. */
static int script_ask_start(const char *src) {
    if (scripts_outside >= SCRIPTS_MAX || scripts_bytes >= SCRIPTS_BYTES) return -2;
    return ask_begin("GET", src, 0, 0, 0, 0, SCRIPT_MAX, 0);
}

static int script_ask_poll(int id, const char **text) {
    if (id < 0 || id >= ASK_SLOTS || !asks[id].used) return WEB_ERR_EMPTY;
    ask_t *a = &asks[id];
    int st = web_job_step(&a->job);
    if (st < 0) {
        url_text(&a->job.u, a->landed, sizeof(a->landed));
        ASK_SEEN(a->method, a->landed, st);
    }
    if (st <= 0) return st;
    response_t *r = &a->job.r;
    url_text(&a->job.u, a->landed, sizeof(a->landed));
    ASK_SEEN(a->method, a->landed, r->status);
    /* Half a script is a syntax error somewhere in its middle, as for the
       page's own (fetch_script). */
    if (r->status < 200 || r->status >= 300 || r->len <= 0 || r->truncated || r->cut
        || scripts_bytes + r->len > SCRIPTS_BYTES)
        return WEB_ERR_EMPTY;
    /* A large async script can use the main thread longer than the
       first media fragment lasts. Allow a short, bounded opportunity
       to append more data before starting it. The completed job keeps
       its own response and no script has run yet. */
    int slot=jd_media_sound_owner;
    if (theater && !watch_verify && r->len>=4*1024*1024 &&
        slot>=0 && slot<JD_MEDIA && jd_media[slot].m.playing &&
        !jd_media[slot].paused && !jd_media[slot].seeking) {
        int now=ticks();
        if (!a->bundle_since) a->bundle_since=now;
        int elapsed = now-a->bundle_since;
        if (elapsed < 600) {
            /* Requests are submitted after the script pump. A response
               can also cause the next fragment to be queued by a timer.
               Include both gaps in the same bounded grace period. */
            int media_pending = watch_segment_at && now-watch_segment_at < 100;
            for (int i = 0; !media_pending && i < ASK_SLOTS; i++)
                if (asks+i != a && asks[i].used &&
                    w_starts_fold(asks[i].job.u.path, "/videoplayback")) media_pending = 1;
            for (int i = 0; !media_pending && i < jd_nreq; i++) {
                if (!jd_req[i].waiting || !jd_req[i].self || jd_req[i].kind == JQ_BEACON) continue;
                const char *url = jd_kept_str(jd_req[i].self, jd_k_url, "");
                url_t pending;
                if (url_join(&base, url, &pending) && w_starts_fold(pending.path, "/videoplayback"))
                    media_pending = 1;
            }
            double ranges[64], at=jd_media[slot].m.position;
            int count=jd_media_buffered(slot,ranges,32);
            for (int i=0;i<count;i++) {
                double ahead = ranges[i*2+1]-at;
                if (ranges[i*2]>at+0.05 || ahead<=0) continue;
                if ((elapsed<250 && ahead<30) || (media_pending && ahead<16)) return 0;
            }
        }
    }
    scripts_outside++;
    scripts_bytes += r->len;
    *text = r->body;
    return r->len;
}

/* A page's script's request, counted against what a page may ask. */
static int ask_start(const char *method, const char *url, const char *body, int blen,
                     const char *type, const char *headers, int max) {
    if (!script_may_ask(url)) return WEB_ERR_SCHEME;
    return ask_begin(method, url, body, blen, type, headers, max, 1);
}

static int ask_poll(int id, jd_reply *out) {
    if (id < 0 || id >= ASK_SLOTS || !asks[id].used) return WEB_ERR_EMPTY;
    ask_t *a = &asks[id];
    int st = web_job_step(&a->job);
    if (st < 0) {
        url_text(&a->job.u, a->landed, sizeof(a->landed));
        ASK_SEEN(a->method, a->landed, st);
    }
    if (st <= 0) return st;
    response_t *r = &a->job.r;
    url_text(&a->job.u, a->landed, sizeof(a->landed));
    ASK_SEEN(a->method, a->landed, r->status);
    w_copy(a->ctype, sizeof(a->ctype), r->ctype, sizeof(a->ctype));
    out->status = r->status;
    /* HTTP success also covers control-only replies. Never alter the
       response or the site's own verification and retry handling. */
    if (yt_is_watch(&here) && a->job.u.secure && r->status == 200 && !r->cut && !r->truncated &&
        w_same_fold(r->ctype, "application/vnd.yt-ump") && w_starts_fold(a->job.u.path, "/videoplayback")) {
        const char *host = a->job.u.host;
        int off = w_len(host) - w_len(".googlevideo.com");
        if (off > 0 && w_same_fold(host + off, ".googlevideo.com")) {
            int state = yt_stream_status((const u8 *)r->body, r->len);
            if (r->len > 4096) watch_segment_at = ticks();
            if (state) {
                watch_verify = state == 3 ? ticks() : 0;
                if (!watch_verify) watch_notice = 0;
            }
        }
    }
    out->url = a->landed;
    out->type = a->ctype;
    out->head = r->head;
    out->hlen = r->hlen;
    out->body = r->len > 0 ? r->body : 0;
    out->len = r->len > 0 ? r->len : 0;
    return 1;
}

static int frame_poll(int id,jd_reply *out) {
    if (id<0 || id>=ASK_SLOTS || !asks[id].used) return WEB_ERR_EMPTY;
    int rc=ask_poll(id,out);
    if (rc>0 && (asks[id].job.r.truncated || asks[id].job.r.cut)) return WEB_ERR_EMPTY;
    return rc;
}

static void ask_end(int id) {
    if (id < 0 || id >= ASK_SLOTS || !asks[id].used) return;
    web_job_stop(&asks[id].job);
    asks[id].used = 0;
    asks[id].idle_since = ticks();
}

/* A page left: whatever it had under way given up, and the connections
   with it, which were the old page's to keep. */
static void asks_drop_all(void) {
    if (!asks_ready) return;
    for (int i = 0; i < ASK_SLOTS; i++) {
        web_job_hangup(&asks[i].job);
        web_job_stop(&asks[i].job);
        asks[i].used = 0;
    }
}

/* --- a page's script files, asked for together --------------------------------
 *
 * The scripts a page is written with run one after another in the order
 * written, and each one's file was asked for when its turn came and waited
 * for: Imgur's forty-five took seven seconds on the host, one round trip
 * after another. A browser reads ahead and asks for them together; so does
 * this now. Before the first runs, every script element with a src that
 * will run is put in a list, and each pass asks for as many as there are
 * ways out (the asks above, which keep their connections, so a site's files
 * come over one or two); a script whose turn comes takes its file from the
 * list (fetch_script), waiting only for its own, and the rest go on coming
 * meanwhile. What has not been taken when the scripts are done is let go.
 * A file that would not come this way is asked for the old way, once. */
#define AHEAD_MAX 384

typedef struct {
    char  url[URL_TEXT];
    int   state;                        /* 0 to ask, 1 asked (slot + 1 in ask), 2 here, 3 would not come, 4 taken */
    int   ask, max;                     /* and the most its answer may be: a script's, or a sheet's */
    char *text;
    int   len;
} ahead_t;

static ahead_t ahead[AHEAD_MAX];
static int nahead;
static char *ahead_given;              /* the text fetch_script last handed out, freed at the next */

static void ahead_drop(void) {
    for (int i = 0; i < nahead; i++) {
        if (ahead[i].state == 1) ask_end(ahead[i].ask - 1);
        if (ahead[i].text) free(ahead[i].text);
        ahead[i].text = 0;
    }
    nahead = 0;
    if (ahead_given) free(ahead_given);
    ahead_given = 0;
}

/* One pass: what has come taken out of its slot, and what waits asked for
   while a slot is free, in the order written. */
static void ahead_pump(void) {
    for (int i = 0; i < nahead; i++) {
        ahead_t *a = &ahead[i];
        if (a->state != 1) continue;
        ask_t *k = &asks[a->ask - 1];
        int st = web_job_step(&k->job);
        if (st == 0) continue;
        response_t *r = &k->job.r;
        ASK_SEEN("GET", a->url, st > 0 ? r->status : st);
        a->state = 3;
        if (st > 0 && r->status >= 200 && r->status < 300 && r->len > 0 && !r->truncated && !r->cut) {
            a->text = (char *)malloc((u64)r->len + 1);
            if (a->text) {
                for (int b = 0; b < r->len; b++) a->text[b] = r->body[b];
                a->text[r->len] = 0;
                a->len = r->len;
                a->state = 2;
            }
        }
        ask_end(a->ask - 1);
        a->ask = 0;
    }
    for (int i = 0; i < nahead; i++) {
        if (ahead[i].state != 0) continue;
        int id = ask_begin("GET", ahead[i].url, 0, 0, 0, 0, ahead[i].max, 0);
        if (id == -1) break;
        if (id < 0) { ahead[i].state = 3; continue; }
        ahead[i].state = 1;
        ahead[i].ask = id + 1;
    }
}

static void ahead_add(const url_t *u, int max) {
    if (nahead >= AHEAD_MAX) return;
    url_text(u, ahead[nahead].url, sizeof(ahead[nahead].url));
    ahead[nahead].state = 0;
    ahead[nahead].ask = 0;
    ahead[nahead].max = max;
    ahead[nahead].text = 0;
    ahead[nahead].len = 0;
    nahead++;
}

/* The page's files listed as soon as it is read, and the first ones asked
   for, so that what comes next comes while the sheets are read: its style
   sheets (when they are wanted), as gather_linked_sheets will want them,
   then the scripts the parser made that will run, classic or a module's
   first file, with a src that is an address (a data: or blob: one carries
   its own). */
static void files_ahead(int want_sheets) {
    ahead_drop();
    for (int i = 0; want_sheets && i < doc.count && nahead < AHEAD_MAX; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_LINK || in_template(i)) continue;
        const char *rel = dom_attr(&doc, i, "rel");
        const char *href = dom_attr(&doc, i, "href");
        int lo, hi;
        if (!rel || !href || !*href || !rel_is_sheet(rel)) continue;
        if (!sheet_media(i, &lo, &hi) || dom_attr(&doc, i, "disabled")) continue;
        url_t u;
        if (url_join(&base, href, &u)) ahead_add(&u, CSS_MAX);
    }
    for (int i = 0; i < doc.count && nahead < AHEAD_MAX; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_SCRIPT) continue;
        const char *s = dom_attr(&doc, i, "src");
        if (!s || !*s || w_starts_fold(s, "data:") || w_starts_fold(s, "blob:")) continue;
        if (dom_attr(&doc, i, "nomodule")) continue;
        const char *type = dom_attr(&doc, i, "type");
        if (type && *type && !w_same_fold(type, "module") && !w_starts_fold(type, "text/javascript")
            && !w_starts_fold(type, "application/javascript") && !w_same_fold(type, "text/ecmascript"))
            continue;
        url_t u;
        if (url_join(&base, s, &u)) ahead_add(&u, SCRIPT_MAX);
    }
    if (watch_styles) {
        /* Reserve the first available connection for the player bundle.
           Scripts still execute in document order. */
        for (int i = 1; i < nahead; i++) {
            url_t u;
            if (!url_join(&base, ahead[i].url, &u) || !w_starts_fold(u.path, "/s/player/")) continue;
            char first[URL_TEXT];
            w_copy(first, sizeof(first), ahead[0].url, sizeof(first));
            w_copy(ahead[0].url, URL_TEXT, ahead[i].url, URL_TEXT);
            w_copy(ahead[i].url, URL_TEXT, first, URL_TEXT);
            break;
        }
        ahead_pump();
        return;
    }
    /* And the modules the page says it will import (modulepreload, or a
       script it preloads): a module's own imports are known only once it
       has been read, and these are what it will ask for first. */
    for (int i = 0; i < doc.count && nahead < AHEAD_MAX; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_LINK || in_template(i)) continue;
        const char *rel = dom_attr(&doc, i, "rel"), *href = dom_attr(&doc, i, "href"), *as = dom_attr(&doc, i, "as");
        if (!rel || !href || !*href) continue;
        if (!w_same_fold(rel, "modulepreload") && !(w_same_fold(rel, "preload") && as && w_same_fold(as, "script")))
            continue;
        url_t u;
        if (url_join(&base, href, &u)) ahead_add(&u, SCRIPT_MAX);
    }
    ahead_pump();
}

/* A file a module imports (jsmod.h, jd_want_script), put on the list as
   soon as the module naming it has been read, and asked for while the
   modules before it are still coming. */
static void script_want(const char *src) {
    if (scripts_outside >= SCRIPTS_MAX || scripts_bytes >= SCRIPTS_BYTES || nahead >= AHEAD_MAX) return;
    url_t u;
    if (!url_join(&base, src, &u)) return;
    char t[URL_TEXT];
    url_text(&u, t, sizeof(t));
    for (int i = 0; i < nahead; i++) if (w_same(ahead[i].url, t)) return;
    ahead_add(&u, SCRIPT_MAX);
    ahead_pump();
}

/* A file for fetch_script from the list, waiting for it if it is still
   coming: its length, or 0 when it is not in the list or would not come
   this way. The text is good until the next call. */
static int ahead_take(const url_t *u, const char **out) {
    if (!nahead) return 0;
    char want[URL_TEXT];
    url_text(u, want, sizeof(want));
    int i = 0;
    for (; i < nahead; i++) if (ahead[i].state != 4 && w_same(ahead[i].url, want)) break;
    if (i == nahead) return 0;
    int since = ticks();
    while (ahead[i].state == 0 || ahead[i].state == 1) {
        ahead_pump();
        /* One not yet asked for while none of the list's are on their way,
           with no way out free for a fifth of a second, is fetched the old
           way: the asks are all the page's own requests then, which are taken
           back only between passes, and a script waiting here inside import()
           is in the middle of one. Mastodon's columns, each an import(),
           waited for ever. Behind the list's own, it waits its turn. */
        if (ahead[i].state == 0 && ticks() - since > 20) {
            int going = 0;
            for (int k = 0; k < nahead && !going; k++) going = ahead[k].state == 1;
            if (!going) { ahead[i].state = 4; return 0; }
        }
        if (ahead[i].state == 0 || ahead[i].state == 1) sleep_ms(5);
    }
    if (ahead[i].state != 2) { ahead[i].state = 4; return 0; }
    if (ahead_given) free(ahead_given);
    ahead_given = ahead[i].text;
    ahead[i].text = 0;
    ahead[i].state = 4;
    *out = ahead_given;
    return ahead[i].len;
}

/* The page as it is drawn: itself, or when a script has attached shadow
   trees or the sheet has rules for ::before and ::after, a copy with the
   trees in place (dom.h, dom_flat) and a box for each ::before and ::after
   that has content (layout.h, lay_generated). The copy shares the page's
   strings and writes its own where the page's next string will go, so it
   is made again once the page has changed or added a string; `fresh`
   makes it again anyway, as every layout does (a hover can change which
   rules apply). */
static ddoc *flat_mem;
static unsigned flat_dom_seen, flat_styles_seen;
static int flat_used = -1, flat_count;
static const ddoc *laid;             /* what the last layout walked */

static const ddoc *drawn_from(void) { return laid ? laid : &doc; }

static void sprites_into(ddoc *d);

static const ddoc *page_drawn(int fresh) {
    trees_gather();
    if (!trees_n && !index_.npe && !sprites_here) return &doc;
    if (!flat_mem) return &doc;
    /* Mutating a shadow root's adoptedStyleSheets array can change its
       scope without touching a single DOM node. Never match the new sheet
       against the previous scope marks during getComputedStyle. */
    if (fresh || flat_used != doc.used || flat_count != doc.count || flat_dom_seen != jsdom_dom_version()
        || flat_styles_seen != styles_made) {
        dom_flat(flat_mem, &doc, tree_host, tree_root, (const char (*)[DOM_SCOPE])tree_scope, trees_n);
        if (sprites_here) sprites_into(flat_mem);
        lay_generated(flat_mem, &sheet, &index_, &match, inl);
        flat_used = doc.used;
        flat_count = doc.count;
        flat_dom_seen = jsdom_dom_version();
        flat_styles_seen = styles_made;
    }
    return flat_mem;
}

/* --- what a page's scripts may ask the browser -----------------------------
 *
 * Where the layout put an element, which is every box it drew for the
 * element or for anything inside it, run together: what
 * getBoundingClientRect answers with. In the page's own terms, down the
 * document; jsdom.h takes the scroll off. An element nothing was drawn for
 * has no box, and says so. */
static u8 box_mark[DOM_NODES / 8];
TAB_STATE_END

/* A node of what was laid out as the page's own: a box made for a ::before
   or ::after (layout.h, lay_generated), or the words in one, is its host's,
   since the page has no such element for a script or a click to be told of. */
static int page_node(int n) {
    while (n >= doc.count && laid && n < laid->count) n = laid->nodes[n].parent;
    return n < doc.count ? n : -1;
}

static int text_box(int node, int from, int to, int *x, int *y, int *w, int *h);
static int text_point(int x, int y, int *offset);

/* What the layout drew at a point of the page, for elementFromPoint. */
static int node_at_point(int x, int y) { return page_node(lay_node_at(&page, x, y)); }

static int box_of(int node, int *x, int *y, int *w, int *h) {
    if (node < 0 || node >= doc.count) return 0;
    if (lay_border_box(&page,node,x,y,w,h)) return 1;
    /* A component without its own box holds what its shadow tree drew. */
    const ddoc *d = laid && node < laid->count ? laid : &doc;
    for (int i = node; i >= 0; i = dom_next(d, i, node)) box_mark[i >> 3] |= (u8)(1 << (i & 7));
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0, any = 0;
    for (int k = 0; k < page.nitems; k++) {
        const litem *it = &page.items[k];
        int n = it->node;
        if (!it->kind || n < 0 || n >= doc.count || !(box_mark[n >> 3] & (1 << (n & 7)))) continue;
        if (!any || it->x < x0) x0 = it->x;
        if (!any || it->y < y0) y0 = it->y;
        if (!any || it->x + it->w > x1) x1 = it->x + it->w;
        if (!any || it->y + it->h > y1) y1 = it->y + it->h;
        any = 1;
    }
    for (int i = node; i >= 0; i = dom_next(d, i, node)) box_mark[i >> 3] &= (u8)~(1 << (i & 7));
    *x = x0; *y = y0; *w = x1 - x0; *h = y1 - y0;
    return any;
}

/* An element's style as the layout works it out: the browser's rules, the
   page's, the style attribute, and what it inherits, from the root down to
   it, with the layout's own lay_style (getComputedStyle, jsdom.h). The
   layout's per-element caches are for the page as it was last laid out,
   which a script may have changed since, so they are started again first;
   the next layout starts them again anyway. A percentage is taken of the
   window's width, where the layout would take it of the containing
   block's: the one way this differs. */
static void restyle_changed(void);

static int style_in_drawn(const ddoc *d, int node, cstyle *out);

static unsigned page_loads;      /* moved on by every page built (build) */
static int computed_style(int node, cstyle *out) {
    if (node < 0 || node >= doc.count || doc.nodes[node].kind != DN_ELEMENT) return 0;
    /* An animation often reads ten properties of one element in a row.
       Reuse the last cascade only while its arena, rules and selector
       inputs are unchanged. The generation also changes on layout and
       pseudo-element queries. Never carry the result across page loads. */
    static struct {
        cstyle style;
        const char *arena;
        unsigned dom, css, generation, load_id;
        int node, width, height, root, hover, focus, scope, target;
    } cache;
    unsigned dv=jsdom_dom_version(), cv=jsdom_css_version();
    if (cache.arena && cache.arena==doc.arena && cache.generation==lay_gen && cache.load_id==page_loads &&
        cache.dom==dv && cache.css==cv && cache.node==node && cache.width==css_view_w &&
        cache.height==css_view_h && cache.root==root_px && cache.hover==match.hover &&
        cache.focus==match.focus && cache.scope==match.scope && cache.target==doc.target) {
        lay_cs(out,&cache.style);
        return 1;
    }
    sheets_follow_if_changed();
    /* Only shadow trees change the ancestors used for inheritance.
       Generated ::before and ::after boxes have no place in the source
       tree. Rebuilding all of them on every style mutation is expensive. */
    trees_gather();
    const ddoc *tree=trees_n?page_drawn(0):&doc;
    if (!style_in_drawn(tree,node,out)) return 0;
    cache.arena=doc.arena; cache.load_id=page_loads;
    cache.generation=lay_gen; cache.dom=dv; cache.css=cv; cache.node=node;
    cache.width=css_view_w; cache.height=css_view_h; cache.root=root_px;
    cache.hover=match.hover; cache.focus=match.focus; cache.scope=match.scope; cache.target=doc.target;
    lay_cs(&cache.style,out);
    return 1;
}

/* An element's ::before (pe 1) or ::after (2), for getComputedStyle with a
   pseudo-element: the style of the box made for it (layout.h,
   lay_generated) and what its content says, as the sheet wrote it. 0 when
   no box was made, which is content none. */
static int pseudo_style(int node, int pe, cstyle *out, char *content, int cap) {
    if (node < 0 || node >= doc.count || doc.nodes[node].kind != DN_ELEMENT || cap < 1) return 0;
    sheets_follow_if_changed();
    const ddoc *d = page_drawn(0);
    int g = pe == 1 ? d->nodes[node].first : d->nodes[node].last;
    if (g < 0 || css_pseudo_node(d, g) != pe) return 0;
    chit hits[CSS_HITS];
    int nh = css_collect_pe(&sheet, &index_, d, node, pe, &match, 0, hits);
    const char *val = "";
    for (int i = 0; i < nh; i++) {
        const crule *r = &sheet.rules[hits[i].rule];
        if (r->container) continue;
        for (int k = 0; k < r->decl_n; k++) {
            const cdecl *dc = &sheet.decls[r->decl_at + k];
            if (CSS_PROP(dc->prop) == P_CONTENT) val = sheet.text + dc->value;
        }
    }
    w_copy(content, cap, val, w_len(val) + 1);
    return style_in_drawn(d, g, out);
}

/* An element's custom property for getComputedStyle (jswin.h, jd_custom_of):
   found in the chain computed_style leaves in the layout's tables, var() in
   it put in. */
static int custom_style(int node, const char *name, char *out, int cap) {
    cstyle *s = (cstyle *)malloc(sizeof(cstyle));
    if (!s) return 0;
    const char *v = computed_style(node, s) ? lay_var_find(s->vars, name, w_len(name)) : 0;
    if (v) lay_var_subst(s->vars, v, w_len(v), out, cap, 0);
    free(s);
    return v != 0;
}

static int style_in_drawn(const ddoc *d, int node, cstyle *out) {
    int chain[256], n = 0;
    for (int p = node; p >= 0; p = d->nodes[p].parent) {
        if (n >= (int)(sizeof(chain) / sizeof(chain[0]))) return 0;
        chain[n++] = p;
    }
    if (chain[n - 1] != d->root) return 0;              /* not in the page */
    restyle_changed();
    lay_gen++;
    lay_hits_forget();
    lay_var_used = 0;
    lay_arena_used = 0;

    static lctx L;
    volatile u8 *z = (volatile u8 *)&L;
    for (u32 i = 0; i < sizeof(L); i++) z[i] = 0;
    L.d = d; L.s = &sheet; L.x = &index_; L.m = &match; L.inl = inl;
    L.imgs = lay_sizes; L.nimgs = sizes_for_layout();
    L.out = &page; L.root_px = root_px;
    L.cur_link = -1; L.flex_sized = -1; L.floating = -1; L.pct_node = -1;
    int width = css_view_w > 0 ? css_view_w : 800;
    L.line_width = width; L.pos_w = width; L.cont_width = width;

    static cstyle a, b;
    css_default_style(&a, root_px);
    cstyle *cur = &a, *next = &b;
    for (int i = n - 1; i >= 0; i--) {
        lay_style(&L, chain[i], cur, next, width);
        if ((sheet.ncontainers || next->container_width) && next->display != D_INLINE && next->display != D_CONTENTS) {
            int frame = next->pl + next->pr + next->bl + next->br;
            int margin = (next->ml == CSS_AUTO_OFF ? 0 : next->ml) + (next->mr == CSS_AUTO_OFF ? 0 : next->mr);
            int w = next->width >= 0 ? next->width - (next->border_box ? frame : 0)
                                     : width - frame - margin;
            int max = next->max_width - (next->border_box ? frame : 0);
            if (next->max_width >= 0 && w > max) w = max;
            width = w > 0 ? w : 0;
            lay_container_push(&L, next, width);
        }
        if (i == n - 1 && next->font_px > 0) L.root_px = next->font_px;   /* a rem, as lay_run has it */
        cstyle *t = cur; cur = next; next = t;
    }
    lay_cs(out, cur);
    return 1;
}

/* How big a picture is, as its file has it. */
static int picture_size(int node, int *w, int *h) {
    for (int i = 0; i < npics; i++)
        if (pics[i].node == node && pics[i].pic.rgb) { *w = pics[i].nat_w; *h = pics[i].nat_h; return 1; }
    *w = *h = 0;
    return 0;
}

/* A decoded picture's pixels for a page's canvas to draw (jscanvas.h):
   three bytes each, and their alpha or 0. */
static const u8 *image_pixels(int node, int *w, int *h, const u8 **alpha) {
    const picture *p = pic_of(node);
    if (!p) return 0;
    *w = p->w;
    *h = p->h;
    *alpha = pic_alpha_of(node);
    return p->rgb;
}

static void script_scroll(int y) { if (!reading) scroll = y < 0 ? 0 : y; }

/* document.cookie, from the jar and into it, for the page's address: what a
   request there would send, less what is HttpOnly (fetch.h). */
static int script_cookies(char *out, int cap) { return ck_cookies_for(&here, out, cap, 1); }

/* The cookies a WebSocket's upgrade carries: the jar's for its address, as
   for any request there (HttpOnly ones too: no script reads them here). */
static int socket_cookies(const char *address, char *out, int cap) {
    char http[URL_TEXT];
    int n = 0, secure = w_starts_fold(address, "wss://");
    const char *rest = address + (secure ? 6 : w_starts_fold(address, "ws://") ? 5 : 0);
    for (const char *p = secure ? "https://" : "http://"; *p && n < URL_TEXT - 1; p++) http[n++] = *p;
    for (const char *p = rest; *p && n < URL_TEXT - 1; p++) http[n++] = *p;
    http[n] = 0;
    url_t u;
    out[0] = 0;
    if (!url_parse(http, &u)) return 0;
    return ck_cookies_for(&u, out, cap, 0);
}
static void script_set_cookie(const char *line) { ck_take_line(&here, line, 1); }

/* A page sending the browser somewhere: a link a script clicked, and
   location once it is here. Taken on the loop's next pass, as a form's
   address is. `replace` takes the place of the page in the history rather
   than adding to it. */
static int go_replace;

static void script_navigate(const char *url, int replace) {
    w_copy(go_to, sizeof(go_to), url, sizeof(go_to));
    go_is_post = 0;
    post_body[0] = 0;
    go_replace = replace;
    want_go = 1;
}

/* The address the page says it is at now, without loading anything:
   history.pushState and replaceState, and a move to another place on the
   same page (jsdom.h, jd_location_go). The bar shows it, the history keeps
   it, and relative addresses on the page are taken against it, as they are
   in any browser once a page has moved itself. `push` adds it to the
   history rather than taking the place of the entry there. */
/* Only entries made by this live document may return through popstate.
   Keep their state objects in the active collector's root range. */
TAB_STATE_BEGIN
static u8 local_entry[HIST_MAX];
static jval entry_state[HIST_MAX];
TAB_STATE_END
static int address_moved;             /* the bar is owed a redraw */

static void push_history(const char *address);
static void set_address(const char *s);

static void base_take(void);
static void script_address(const char *url, int push) {
    url_t u;
    if (!url_parse(url, &u) || !w_same_fold(u.host, here.host) || u.secure != here.secure) return;
    url_copy(&here, &u);
    base_take();
    set_address(url);
    if (push) push_history(url);
    else if (hist_at >= 0) w_copy(hist[hist_at].text, URL_TEXT, url, URL_TEXT);
    if (hist_at >= 0) {
        local_entry[hist_at] = 1;
        entry_state[hist_at] = jd_state;
    }
    address_moved = 1;
}

/* window.open from the page, in the reader's click: joined as a link is, so
   a page off the network cannot open a file of the machine's or one of the
   browser's own pages in a window either. */
static void open_window(const char *address);
static void script_open_window(const char *url) {
    url_t u;
    if (!url_join(&base, url, &u)) return;
    char text[URL_TEXT];
    url_text(&u, text, sizeof(text));
    open_window(text);
}

/* history.back, forward and go: the browser's own buttons, pressed on the
   next pass (want_hist). */
static int want_hist;                 /* how far to move, when hist_go is set */
static int hist_go;

static void script_history_go(int delta) { want_hist = delta; hist_go = 1; }
static int script_history_length(void) { return hist_n > 0 ? hist_n : 1; }

static void status_compose(void);
static const char reveal_notice[]="Showing content while the page is hidden, ";
static int page_unhidden;      /* it was laid out a second time, shown anyway */

static int pic_in_page(int el);
static void pictures_follow(void);
static void sprites_follow(void);

/* The DOM keeps the complete title. Use the page typeface for its
   display copy, including in background tabs and the tab switcher. */
static void title_take(void) {
    if (doc.title < 0) { title[0] = 0; return; }
    const char *t = doc.arena + doc.title;
    int n = w_len(t);
    char folded[sizeof(title) * 4];
    int nf = n < (int)sizeof(folded) - 8 ? lay_fold(t, n, folded, (int)sizeof(folded)) : 0;
    if (nf) { folded[nf > 0 ? nf : 0] = 0; t = folded; }
    dom_collapse(t, title, (int)sizeof(title));
    int end = w_len(title);
    if (end) {
        int last = wt_prev(title,end);
        unsigned cp;
        if ((u8)title[last] >= 128 && wt_next(title+last,end-last,&cp) == 1) title[last]=0;
    }
}


/* Select an article from the words the user can already see. On a front
   page with many small articles, keep the main listing instead. The document
   body works for older sites that use neither landmark. */
static int reading_start(void) {
    int article = -1, main = -1, prose = 0, words = 0;
    for (int i = 0; i < page.nitems; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_TEXT || it->at < 0) continue;
        int n = page_node(it->node);
        words++;
        for (int k = 0; n >= 0 && k < LAY_DEPTH; k++, n = doc.nodes[n].parent) {
            int tag = doc.nodes[n].tag;
            if (tag == T_ARTICLE) {
                if (article == -1) article = n;
                if (n != article) article = -2;
                if (it->link < 0) prose++;
            }
            if (tag == T_MAIN) { main = n; break; }
        }
    }
    if (!words) return 0;
    if (article >= 0 && prose >= 30) return article + 1;
    if (main >= 0) return main + 1;
    return (doc.body >= 0 ? doc.body : doc.root) + 1;
}

static int find_reflow, painting_preview;
static void relayout(int width) {
    find_reflow = 1;
    sheets_follow();
    restyle_changed();
    /* And the title, which a script may have written. */
    title_take();
    drawings_drop();                 /* made for the sizes of the last one */
    match.hover = hover_node;
    match.scope = 0;
    match.focus = jsdom_active() + 1;
    lay_show_hidden = 0;
    const ddoc *d = page_drawn(1);
    laid = d;
    int nsizes = sizes_for_layout();
    /* The rules that reach each element are kept from the last layout when
       nothing they are matched against has changed (layout.h, lay_hits_keep):
       the same page and tree, the same sheet, width and hover. */
    static unsigned hit_print;
    unsigned hp = 2166136261u;
    unsigned parts[] = { page_loads, jsdom_live() ? jsdom_dom_version() : 0, jsdom_live() ? jsdom_css_version() : 0,
                         styles_made, (unsigned)sheet.nrules, (unsigned)sheet.ndecls, (unsigned)d->count,
                         (unsigned)(u64)d, (unsigned)width, (unsigned)css_view_h, (unsigned)match.hover, (unsigned)match.focus, (unsigned)d->target };
    for (unsigned k = 0; k < sizeof(parts) / sizeof(parts[0]); k++) hp = (hp ^ parts[k]) * 16777619u;
    lay_hits_keep = hp == hit_print;
    hit_print = hp;
    if (reading && (reading > doc.count || reading > d->count || !pic_in_page(reading - 1))) reading = 0;
    /* Image work can trigger several layouts before an entrance script
       resumes. Do not flash the heading off between these paints. */
    lay_static_intro = painting_preview || script_err[0] || (scripts_ran && npic_wait);
    lay_reading = reading;
    lay_run(&page, d, &sheet, &index_, &match, inl, lay_sizes, nsizes,
            width, root_px + (reading ? 2 : 0));
    lay_reading = 0;
    if (reading && !lay_words(&page)) {
        reading = 0;
        scroll = reading_scroll;
        lay_run(&page, d, &sheet, &index_, &match, inl, lay_sizes, nsizes, width, root_px);
    }

    /* A page that hides its whole self until its script has rebuilt it.
       Measured rather than guessed at: not a word came out of a document
       with words in it, which is what `<div style="visibility:hidden">`
       around everything does to a browser that is not going to run the
       framework that takes it off again. */
    int was_hidden=page_unhidden;
    page_unhidden = 0;
    if (lay_words(&page) == 0 && dom_has_words(d)) {
        lay_reveal_shell=page.shell_hidden;
        lay_show_hidden=!lay_reveal_shell;
        lay_run(&page, d, &sheet, &index_, &match, inl, lay_sizes,
                nsizes, width, root_px);
        lay_show_hidden = lay_reveal_shell = 0;
        page_unhidden = lay_words(&page) > 0;
    }
    /* Drop the startup notice once the author's styles reveal the
       page. Never replace an unrelated message from a user action. */
    if (was_hidden && !page_unhidden && w_starts_fold(status,reveal_notice))
        status_compose();
    lay_static_intro = 0;
    /* Sizes may have changed, which a page's ResizeObserver hears of on the
       next pass (jsdom.h). */
    jsdom_laid_out();
    /* And pictures a script has added or moved since. */
    if (jsdom_live()) pictures_follow();
    sprites_follow();
    /* And the background pictures of boxes laid out for the first time: they
       were gathered once, after the first layout, so a background a script
       set, or a box an app drew later, never had its picture fetched
       (SoundCloud's carousel slides). Those already asked for are passed
       over. */
    if (pics_follow_on) gather_backgrounds();
    pic_reorder = 1;
}

/* What this system thinks a link looks like, which is the accent the rest of
   the desktop uses.
 *
 * Parsed after the browser's own defaults and before anything the page says,
 * so it beats the default and loses to the page. A site that has chosen its
 * link colour has chosen it; a site that has not gets the one colour this
 * machine uses everywhere else for the thing you can press. */
static void accent_sheet(void) {
    ui_theme t = ui_load_theme();
    char rule[64];
    static const char hex[] = "0123456789abcdef";
    int n = 0;
    const char *head = "a{color:#";
    for (const char *p = head; *p; p++) rule[n++] = *p;
    u32 c = t.accent;
    for (int shift = 20; shift >= 0; shift -= 4)
        rule[n++] = hex[(c >> shift) & 0xF];
    const char *tail = "}";
    for (const char *p = tail; *p; p++) rule[n++] = *p;
    rule[n] = 0;
    css_parse(&sheet, rule, n);
}

/* Every img in the document, fetched and decoded in the order they appear.
 *
 * The buffer is the one the style sheets use: by this point every sheet has
 * been parsed into the cascade and what is in it is no longer needed, and a
 * second buffer of this size is a megabyte that is idle on every page
 * without a picture on it. */
/* Which address a picture is really at.
 *
 * A page that loads its pictures as they scroll into view puts a
 * placeholder in src -- nothing, or a one-pixel image written into the
 * address itself -- and the real one in data-src or one of its spellings,
 * for its script to swap in. A responsive one may have only a srcset. */
static int image_target(int source, int img) {
    const char *sizes = dom_attr(&doc, source, "sizes");
    if (!sizes) sizes = dom_attr(&doc, source, "data-sizes");
    const char *width = dom_attr(&doc, img, "width");
    if (width) for (const char *p = width; *p; p++)
        if (*p == '%') { width = 0; break; }
    return image_slot(sizes, width ? lay_number(width) : 0);
}

/* A picture element's source for this window: the first <source> before the
   img whose media query holds and whose type can be drawn, and its srcset's
   candidate for one pixel a pixel. Apple's hero has a source for each width
   of window and an img of the smallest, which was drawn blown up to fill
   its place. 0 when none is chosen. */
static const char *pic_from_sources(int el, char *out, int cap) {
    int par = doc.nodes[el].parent;
    if (par < 0 || !w_same_fold(dom_tag_name(&doc, par), "picture")) return 0;
    for (int c = doc.nodes[par].first; c >= 0 && c != el; c = doc.nodes[c].next) {
        if (doc.nodes[c].kind != DN_ELEMENT || !w_same_fold(dom_tag_name(&doc, c), "source")) continue;
        const char *type = dom_attr(&doc, c, "type");
        if (type && *type && !(w_starts_fold(type, "image/jpeg") || w_starts_fold(type, "image/jpg")
                               || w_starts_fold(type, "image/png") || w_starts_fold(type, "image/gif")
                               || w_starts_fold(type, "image/webp") || w_starts_fold(type, "image/svg")))
            continue;
        const char *media = dom_attr(&doc, c, "media");
        if (media && *media) {
            int lo, hi, w = css_view_w + css_mq_extra;
            if (!css_mq(media, w_len(media), &lo, &hi)) continue;
            if ((lo >= 0 && w < lo) || (hi >= 0 && w > hi)) continue;
        }
        const char *ss = dom_attr(&doc, c, "srcset");
        if (!ss) ss = dom_attr(&doc, c, "data-srcset");
        if (ss && srcset_pick(ss, image_target(c, el), 0, out, cap) > 0 && !w_starts_fold(out, "data:")) return out;
    }
    return 0;
}

static const char *pic_source(int el) {
    static char pick[URL_TEXT];
    if (pic_from_sources(el, pick, (int)sizeof(pick))) return pick;
    const char *src = dom_attr(&doc, el, "src");
    int placeholder = !src || !*src || w_starts_fold(src, "data:");
    static const char *const LAZY[] = { "data-src", "data-lazy-src", "data-original",
                                        "data-url", "data-hi-res-src", 0 };
    if (placeholder) {
        for (int k = 0; LAZY[k]; k++) {
            const char *v = dom_attr(&doc, el, LAZY[k]);
            if (v && *v && !w_starts_fold(v, "data:")) { src = v; placeholder = 0; break; }
        }
    }
    const char *ss = dom_attr(&doc, el, "srcset");
    if (!ss || !*ss) ss = dom_attr(&doc, el, "data-srcset");
    if (ss && srcset_pick(ss, image_target(el, el), !placeholder, pick, sizeof(pick)))
        return pick;
    if (placeholder && (!src || !*src)) return 0;
    if (w_starts_fold(src, "data:")) return src;       /* decoded where it is */
    int n = w_len(src);
    if (src != pick) {
        if (n >= URL_TEXT) return 0;
        w_copy(pick, sizeof(pick), src, sizeof(pick));
    }
    return pick;
}

/* A picture written into its own address: data:image/png;base64,... or an
   SVG with its markup escaped. Decoded into `out`; its length, or 0. */
static int pic_data_uri(const char *src, char *out, int cap) {
    const char *comma = src;
    while (*comma && *comma != ',') comma++;
    if (!*comma) return 0;
    int b64 = 0;
    for (const char *q = src; q < comma; q++)
        if (w_starts_fold(q, ";base64")) b64 = 1;
    const char *p = comma + 1;
    int n = 0;
    if (!b64) {
        while (*p && n < cap - 1) {
            if (p[0] == '%' && p[1] && p[2]) {
                int hi = p[1] <= '9' ? p[1] - '0' : (w_lower(p[1]) - 'a' + 10);
                int lo = p[2] <= '9' ? p[2] - '0' : (w_lower(p[2]) - 'a' + 10);
                out[n++] = (char)(hi * 16 + lo);
                p += 3;
            } else {
                out[n++] = *p++;
            }
        }
        out[n] = 0;
        return n;
    }
    unsigned acc = 0;
    int bits = 0;
    for (; *p && n < cap - 1; p++) {
        char c = *p;
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+' || c == '-') v = 62;
        else if (c == '/' || c == '_') v = 63;
        else if (c == '=') break;
        else continue;
        acc = (acc << 6) | (unsigned)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out[n++] = (char)((acc >> bits) & 0xFF); }
    }
    out[n] = 0;
    return n;
}

/* The k'th picture let go, and the size the layout was told for it. */
static void pic_drop(int k) {
    int node = pics[k].node;
    pic_release(k);
    for (int m = k + 1; m < npics; m++) {
        pics[m - 1].node = pics[m].node;
        pics[m - 1].pic = pics[m].pic;
        pics[m - 1].alpha = pics[m].alpha;
        pics[m - 1].key = pics[m].key;
        pics[m - 1].nat_w = pics[m].nat_w;
        pics[m - 1].nat_h = pics[m].nat_h;
    }
    npics--;
    for (int m = 0; m < npic_sizes; m++)
        if (pic_sizes[m].node == node) {
            for (int j = m + 1; j < npic_sizes; j++) {
                pic_sizes[j - 1].node = pic_sizes[j].node;
                pic_sizes[j - 1].w = pic_sizes[j].w;
                pic_sizes[j - 1].h = pic_sizes[j].h;
            }
            npic_sizes--;
            break;
        }
}

/* Decode into a caller-owned image. The node and the SVG size
   attributes must come from the document that requested it. */
static int pic_decode(const ddoc *tree,int i,const u8 *body,int len,int keep,shown *s) {
    long long room=free_memory();
    if (room>=0 && room<6LL*1024*1024 && len>65536) return 0;
    s->node=i;
    /* Which kind it is, from the bytes rather than from what the
       server said it was. A server that labels a PNG as an octet stream
       is common; a PNG that does not start with the PNG signature is
       not, so the bytes are the better authority. One whose file says
       it may have clear parts is decoded twice, over black and over
       white, so they show what is behind them (pic_merge): flattened
       onto white, a logo on a dark header sat in a white box. */
    int ok = 0;
    int clear = pic_may_be_clear(body, len);
    u32 under = clear ? 0x000000 : 0xFFFFFF;
    picture white;
    white.rgb = 0;

    if (len > 8 && body[0] == 137 && body[1] == 'P'
        && body[2] == 'N' && body[3] == 'G') {
        ok = png_decode(body, len, &s->pic, under) == PNG_OK;
        if (ok && clear) ok = png_decode(body, len, &white, 0xFFFFFF) == PNG_OK;
    } else if (len > 3 && body[0] == 0xFF && body[1] == 0xD8) {
        ok = jpeg_decode(body, len, &s->pic) == JPG_OK;
        clear = 0;
    } else if (len > 6 && body[0] == 'G' && body[1] == 'I' && body[2] == 'F') {
        ok = gif_decode(body, len, &s->pic, under) == GIF_OK;
        if (ok && clear) ok = gif_decode(body, len, &white, 0xFFFFFF) == GIF_OK;
    } else if (len > 12 && body[0] == 'R' && body[1] == 'I' && body[2] == 'F'
               && body[3] == 'F' && body[8] == 'W' && body[9] == 'E'
               && body[10] == 'B' && body[11] == 'P') {
        /* What a server sends a browser that says it takes WebP, and
           what some send whatever the browser says. */
        ok = webp_decode(body, len, &s->pic, under) == WEBP_OK;
        if (ok && clear) ok = webp_decode(body, len, &white, 0xFFFFFF) == WEBP_OK;
    } else {
        /* A drawing, which is markup and so can start with an XML
           declaration, a comment, or the element itself. */
        int at = 0;
        while (at < len && (body[at] == ' ' || body[at] == '\n'
                            || body[at] == '\r' || body[at] == '\t')) at++;
        if (at < len && body[at] == '<') {
            /* What the page asked for, so a drawing lands at the size
               the layout is about to leave for it rather than at
               whatever size it happens to describe. */
            const char *aw = dom_attr(tree, i, "width");
            const char *ah = dom_attr(tree, i, "height");
            int want_w = aw ? lay_number(aw) : 0;
            int want_h = ah ? lay_number(ah) : 0;
            ok = svg_render_alpha((const char *)body, len, want_w, want_h,
                                  &s->pic, 0, &s->alpha) == SVG_OK;
            clear = 0;  /* Coverage came directly from the scan converter. */
        }
    }

    if (ok && clear && white.rgb) ok = pic_merge(&s->pic, &white, &s->alpha);
    else if (white.rgb) picture_free(&white);
    if (!ok) { picture_free(&s->pic); return 0; }
    s->nat_w = s->pic.w;
    s->nat_h = s->pic.h;
    int side = s->pic.w > s->pic.h ? s->pic.w : s->pic.h;
    /* Keep intrinsic dimensions for layout. Under pressure reduce only
       the backing bitmap, leaving space for scripts and the next image. */
    long long available=free_memory();
    if (keep>768 && available>=0 && available<48LL*1024*1024) keep=768;
    if (keep>384 && available>=0 && available<20LL*1024*1024) keep=384;
    if (side>keep) pic_shrink(&s->pic,&s->alpha,(side+keep-1)/keep);

    return 1;
}

static int frame_image_decode(jframe *f,jf_picture *pic,const char *data,int len) {
    char *raw=0;
    if (!data) {
        const char *uri=f->tree->arena+pic->source;
        int cap=w_len(uri)+1;
        if (cap>JF_BYTES-f->bytes+1 || cap<2) return 0;
        raw=malloc(cap);
        if (!raw) return 0;
        len=pic_data_uri(uri,raw,cap);
        data=raw;
        f->bytes+=len;
    }
    shown image={0};
    int ok=len>0 && pic_decode(f->tree,pic->node,(const u8 *)data,len,384,&image);
    free(raw);
    if (!ok) return 0;
    /* A shrink can fail for lack of space. Never keep a large original
       in a child when that happens. */
    if (image.pic.w>384 || image.pic.h>384) {
        picture_free(&image.pic);
        free(image.alpha);
        return 0;
    }
    pic->rgb=image.pic.rgb;
    pic->alpha=image.alpha;
    pic->w=image.pic.w;
    pic->h=image.pic.h;
    pic->natural_w=image.nat_w;
    pic->natural_h=image.nat_h;
    return 1;
}

/* A picture's bytes made into what is drawn for the element: 1 when they
   could be. */
static int pic_take(int i, const u8 *body, int len) {
    /* Retain the current image until its responsive replacement decodes. */
    int old = -1;
    for (int k = 0; k < npics; k++)
        if (pics[k].node == i) { old = k; break; }
    if ((npics>=PICS_MAX || npic_sizes>=PICS_MAX) && old<0) return 0;
    shown fresh={0};
    shown *s=&fresh;
    if (!pic_decode(&doc,i,body,len,PIC_KEEP,s)) { pics_skipped++; return 0; }
    if (old >= 0) pic_drop(old);
    if (npic_sizes>=PICS_MAX) {
        picture_free(&s->pic);
        if (s->alpha) free(s->alpha);
        return 0;
    }
    memcpy(&pics[npics], s, sizeof(*s));
    pic_sizes[npic_sizes].node = i;
    pic_sizes[npic_sizes].w = s->nat_w;
    pic_sizes[npic_sizes].h = s->nat_h;
    npic_sizes++;
    npics++;
    return 1;
}

/* Whether an element is in the page, its shadow trees included. A script
   that rebuilds the page leaves what it took out in the tree. */
static int pic_in_page(int el) {
    if (jd_doc == &doc) return jd_connected_deep(el);
    for (int k = 0; el >= 0 && k < DOM_NODES; k++) {
        if (el == doc.root) return 1;
        el = doc.nodes[el].parent;
    }
    return 0;
}

/* Every picture element: one written into the page made now, one at an
   address asked for (pictures_pump) and laid out when it comes. */
static void gather_pictures(void) {
    for (int i = 0; i < doc.count && npics + npic_wait < PICS_MAX; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_IMG)
            continue;
        if (in_template(i)) continue;          /* a slot for one that is drawn */
        if (!pic_in_page(i)) continue;

        const char *src = pic_source(i);
        if (!src) continue;

        if (w_starts_fold(src, "data:")) {
            /* Small icons and spacer GIFs can be shorter than 100 bytes. */
            int dn = pic_data_uri(src, cssbuf, CSS_MAX);
            u32 key = pic_key(src);
            if (dn > 0 && pic_take(i, (const u8 *)cssbuf, dn)) pics[npics - 1].key = key;
            else if (npic_tried < PIC_TRIED) { pic_tried[npic_tried].node = i; pic_tried[npic_tried++].key = key; }
        } else {
            url_t u;
            if (!url_join(&base, src, &u)) { pics_skipped++; continue; }
            pic_wait_add(i, -1, &u);
        }
    }
}

/* Whether an element's picture from this address is drawn, coming, or has
   been tried and would not come. */
static int pic_known(int node, u32 key) {
    for (int k = 0; k < npics; k++) if (pics[k].node == node && pics[k].key == key) return 1;
    for (int k = 0; k < npic_wait; k++) if (pic_wait[k].node == node && pic_wait[k].key == key) return 1;
    for (int k = 0; k < npic_tried; k++) if (pic_tried[k].node == node && pic_tried[k].key == key) return 1;
    return 0;
}

/* Pictures a page's script added, or pointed at another address, after the
   page was shown -- a picture loaded as it comes into view starts with no
   source, or a stand-in, and its script gives it the real one later. Asked
   for as the page's first ones were, after every layout a script's change
   brings. Only gathering at build saw pictures before. */
/* The address and the name a <use> points at in another file: 0 for one
   that names an element of the page. */
static int sprite_ref(const ddoc *d, int el, url_t *u, const char **frag) {
    const char *href = dom_attr(d, el, "href");
    if (!href) href = dom_attr(d, el, "xlink:href");
    if (!href || href[0] == '#' || !href[0]) return 0;
    int h = 0;
    while (href[h] && href[h] != '#') h++;
    if (!href[h] || !href[h + 1] || h >= URL_TEXT) return 0;
    char addr[URL_TEXT];
    for (int i = 0; i < h; i++) addr[i] = href[i];
    addr[h] = 0;
    if (!url_join(&base, addr, u)) return 0;
    *frag = href + h + 1;
    return 1;
}

static int sprite_slot(u32 key) {
    for (int i = 0; i < nsprites; i++) if (sprites[i].key == key) return i;
    return -1;
}

static void sprites_follow(void) {
    if (!pics_follow_on) return;
    for (int i = 0; i < doc.count && nsprites < SPRITES_MAX && npic_wait < PIC_WAIT; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_OTHER) continue;
        if (!w_same_fold(dom_tag_name(&doc, i), "use")) continue;
        url_t u;
        const char *frag;
        if (!sprite_ref(&doc, i, &u, &frag)) continue;
        char text[URL_TEXT];
        url_text(&u, text, sizeof(text));
        u32 key = pic_key(text);
        if (sprite_slot(key) >= 0) continue;
        sprites[nsprites].key = key;
        sprites[nsprites].text = 0;
        sprites[nsprites].len = 0;
        sprites[nsprites].state = 0;
        pic_wait_add(-1, -2 - nsprites, &u);
        nsprites++;
    }
}

/* Each sprite a <use> of the copy names, read in under <head> once, and the
   use pointed at it. */
static void sprites_into(ddoc *d) {
    int holder = -1, count = d->count;
    u8 in[SPRITES_MAX] = { 0 };
    for (int i = 0; i < count; i++) {
        if (d->nodes[i].kind != DN_ELEMENT || d->nodes[i].tag != T_OTHER) continue;
        if (!w_same_fold(dom_tag_name(d, i), "use")) continue;
        url_t u;
        const char *frag;
        if (!sprite_ref(d, i, &u, &frag)) continue;
        char text[URL_TEXT];
        url_text(&u, text, sizeof(text));
        int s = sprite_slot(pic_key(text));
        if (s < 0 || sprites[s].state != 1) continue;
        char prefix[8] = { 'z', 's', (char)('0' + s), '-', 0 };
        if (!in[s]) {
            if (holder < 0) {
                int at = d->head >= 0 ? d->head : d->root;
                holder = dom_create_element(d, "svg", 3);
                if (holder < 0) return;
                dom_append(d, at, holder);
            }
            int first = d->count;
            dom_parse_into(d, sprites[s].text, sprites[s].len, holder);
            for (int k = first; k < d->count; k++) {
                if (d->nodes[k].kind != DN_ELEMENT) continue;
                const char *id = dom_attr(d, k, "id");
                if (!id || !id[0]) continue;
                char named[160];
                int w = 0;
                for (const char *q = prefix; *q; q++) named[w++] = *q;
                for (const char *q = id; *q && w < (int)sizeof(named) - 1; q++) named[w++] = *q;
                named[w] = 0;
                dom_flat_mark(d, k, "id", named);
            }
            in[s] = 1;
        }
        char to[160];
        int w = 0;
        to[w++] = '#';
        for (const char *q = prefix; *q; q++) to[w++] = *q;
        for (const char *q = frag; *q && w < (int)sizeof(to) - 1; q++) to[w++] = *q;
        to[w] = 0;
        dom_flat_mark(d, i, "href", to);
    }
}

/* Canvas libraries use a detached Image to decode embedded textures.
   Keep that bitmap until the page goes away or its source is replaced.
   Only local sources get this exception to the connected-element rule. */
static int pic_detached_local(int i) {
    if (!jsdom_live() || i < 0 || i >= doc.count || !jd_wrap || !jd_wrap[i]) return 0;
    const char *src = dom_attr(&doc, i, "src");
    return src && (jd_is_blob_url(src) || w_starts_fold(src, "data:"));
}

static int pic_active(int i) {
    return pic_in_page(i) || pic_detached_local(i);
}

/* The picture an img element in the page wants, hashed: 0 for none. */
static u32 pic_wanted(int i, url_t *u) {
    if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_IMG) return 0;
    if (in_template(i) || !pic_active(i)) return 0;
    const char *src = pic_source(i);
    if (!src) return 0;
    if (w_starts_fold(src, "data:") || jd_is_blob_url(src)) return pic_key(src);
    if (!pic_in_page(i)) return 0;
    if (!url_join(&base, src, u)) return 0;
    char text[URL_TEXT];
    url_text(u, text, sizeof(text));
    return pic_key(text);
}

/* The DOM queries the selected URL, not the old bitmap retained while
   another candidate downloads. An empty or broken image is complete too. */
static int picture_state(int node, u32 *key) {
    url_t u;
    *key = pics_follow_on ? pic_wanted(node, &u) : 0;
    if (!*key) return -1;
    int replacing = 0;
    for (int i = 0; i < npics; i++) if (pics[i].node == node) {
        if (pics[i].key == *key) return 1;
        replacing = 1;
    }
    for (int i = 0; i < npic_tried; i++)
        if (pic_tried[i].node == node && pic_tried[i].key == *key) return -1;
    for (int i = 0; i < npic_wait; i++)
        if (pic_wait[i].node == node && pic_wait[i].key == *key) return 0;
    /* A script can set src and call decode() before the next layout. */
    return (replacing || npics + npic_wait < PICS_MAX) && npic_wait < PIC_WAIT ? 0 : -1;
}

/* Recompute priorities when the page or viewport moves. Pending requests
   stay in front so a full socket pool cannot prevent them being polled.
   An image awaiting its first layout may only have an alt text run. */
static void pic_priorities(void) {
    static u8 band[DOM_NODES];
    pic_reorder = 0;
    pic_scroll = scroll;
    for (int k = 0; k < npic_wait; k++) {
        int n = pic_wait[k].node;
        if (n >= 0 && n < doc.count) band[n] = 2;
    }
    int height = css_view_h > 0 ? css_view_h : 600;
    for (int k = 0; k < page.nitems; k++) {
        const litem *it = &page.items[k];
        int n = it->node;
        if (!it->kind || n < 0 || n >= doc.count || doc.nodes[n].tag != T_IMG) continue;
        int y = it->y - scroll;
        if (y + it->h <= 0 || y >= height * 2) continue;
        int b = y < height ? 0 : 1;
        if (b < band[n]) band[n] = (u8)b;
    }
    for (int k = 0; k < npic_wait; k++) {
        pic_wait_t *w = &pic_wait[k];
        w->priority = 3;
        if (w->bg >= 0 && w->bg < nbgpics) {
            bgpic *b = &bgpics[w->bg];
            int y = b->top - scroll;
            w->priority = y + b->target_h <= 0 || y >= 2 * height ? 10 : y < height ? 2 : 6;
        }
        if (w->node < 0 || w->node >= doc.count) continue;
        const char *hint = dom_attr(&doc, w->node, "fetchpriority");
        const char *lazy = dom_attr(&doc, w->node, "loading");
        int rank = hint && w_same_fold(hint, "high") ? 0 :
                   hint && w_same_fold(hint, "low") ? 2 : 1;
        w->priority = band[w->node] * 4 + rank;
        if (band[w->node] && lazy && w_same_fold(lazy, "lazy")) w->priority++;
    }
}

static void pic_wait_copy(pic_wait_t *to, const pic_wait_t *from) {
    to->node = from->node;
    to->bg = from->bg;
    to->ask = from->ask;
    to->key = from->key;
    to->priority = from->priority;
    w_copy(to->url, URL_TEXT, from->url, URL_TEXT);
}

static void pic_wait_remove(int k) {
    for (int m = k + 1; m < npic_wait; m++)
        pic_wait_copy(&pic_wait[m - 1], &pic_wait[m]);
    npic_wait--;
}

/* Pictures and asks whose elements a script took out of the page: handed to
   an element put in with the same address, which a framework that renders
   the page again on top of the server's copy does with every picture
   (bbc.com: 70 img elements in the page, 210 taken out), and let go
   otherwise. They kept every slot, so the elements drawn got none, and
   were drawn as their alt text. */
static void pics_rehome(void) {
    u8 out[PICS_MAX];
    int any = 0;
    for (int k = 0; k < npics; k++) {
        out[k] = !pic_active(pics[k].node);
        any |= out[k];
    }
    for (int k = 0; k < npic_wait; k++)
        if (pic_wait[k].bg == -1 && !pic_in_page(pic_wait[k].node)) any = 1;
    if (!any) return;
    for (int i = 0; i < doc.count; i++) {
        url_t u;
        u32 key = pic_wanted(i, &u);
        if (!key || pic_known(i, key)) continue;
        int k;
        for (k = 0; k < npics; k++)
            if (out[k] && pics[k].key == key) {
                for (int m = 0; m < npic_sizes; m++)
                    if (pic_sizes[m].node == pics[k].node) pic_sizes[m].node = i;
                jd_img_settled(pics[k].node, key);
                pics[k].node = i;
                jd_img_settled(i, key);
                out[k] = 0;
                pics_moved = 1;
                break;
            }
        if (k < npics) continue;
        for (k = 0; k < npic_wait; k++)
            if (pic_wait[k].bg == -1 && pic_wait[k].key == key && !pic_in_page(pic_wait[k].node)) {
                jd_img_settled(pic_wait[k].node, key);
                pic_wait[k].node = i;
                break;
            }
    }
    for (int k = npics - 1; k >= 0; k--)
        if (out[k]) { jd_img_settled(pics[k].node, pics[k].key); pic_drop(k); }
    /* An ask not yet started for an element gone is not started. */
    for (int k = 0; k < npic_wait; k++) {
        pic_wait_t *w = &pic_wait[k];
        if (w->bg != -1 || w->ask || pic_in_page(w->node)) continue;
        jd_img_settled(w->node, w->key);
        pic_wait_remove(k--);
    }
}

static void pictures_follow(void) {
    if (!pics_follow_on) return;
    pics_rehome();
    for (int i = 0; i < doc.count && npic_wait < PIC_WAIT; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_IMG) continue;
        if (in_template(i) || !pic_active(i)) continue;
        const char *src = pic_source(i);
        if (!src) continue;
        if (w_starts_fold(src, "data:") || jd_is_blob_url(src)) {
            u32 key = pic_key(src);
            if (pic_known(i, key)) continue;
            int dn = 0;
            const u8 *data = (const u8 *)cssbuf;
            if (jd_is_blob_url(src)) {
                jstr *bytes, *type;
                if (jsdom_live() && jd_blob_lookup(src, &bytes, &type) && bytes && bytes->len <= CSS_MAX) {
                    data = (const u8 *)bytes->s;
                    dn = (int)bytes->len;
                }
            } else dn = pic_data_uri(src, cssbuf, CSS_MAX);
            if (dn > 0 && pic_take(i, data, dn)) pics[npics - 1].key = key;
            else if (npic_tried < PIC_TRIED) { pic_tried[npic_tried].node = i; pic_tried[npic_tried++].key = key; }
            jd_img_settled(i, key);
            continue;
        }
        if (!pic_in_page(i)) continue;
        url_t u;
        if (!url_join(&base, src, &u)) continue;
        char text[URL_TEXT];
        url_text(&u, text, sizeof(text));
        if (pic_known(i, pic_key(text))) continue;
        if (npics + npic_wait >= PICS_MAX) {
            /* No room unless it replaces the element's own picture. */
            int had = 0;
            for (int k = 0; k < npics; k++) if (pics[k].node == i) had = 1;
            if (!had) continue;
        }
        pic_wait_add(i, -1, &u);
    }
}

/* One URL can occur hundreds of times on a gallery page. Compare the
   complete resolved URL and share only raster results. SVGs can be rendered
   at different sizes for different elements. */
static void pic_share_waiting(int k) {
    pic_wait_t *from = &pic_wait[k];
    for (int m = k + 1; m < npic_wait && npics < PICS_MAX && npic_sizes < PICS_MAX; m++) {
        pic_wait_t *w = &pic_wait[m];
        if (w->bg != -1 || w->key != from->key || !w_same(w->url, from->url)) continue;
        url_t u;
        int n = w->node;
        if (n < 0 || n >= doc.count || pic_of(n) || pic_wanted(n, &u) != w->key) continue;
        if (w->ask) ask_end(w->ask - 1);
        memcpy(&pics[npics], &pics[npics-1], sizeof(shown));
        pics[npics].node = n;
        pic_sizes[npic_sizes].node = n;
        pic_sizes[npic_sizes].w = pics[npics].nat_w;
        pic_sizes[npic_sizes].h = pics[npics].nat_h;
        npic_sizes++;
        npics++;
        jd_img_settled(n, w->key);
        pic_wait_remove(m--);
    }
}

/* The pictures waiting, a pass at a time: each started as a way out comes
   free, each that has come made. Bit 1 when an element's came (the page is
   laid out again), 2 when a background's did (only drawn), 4 when any was
   settled either way (the status says so). */
static int pictures_pump(void) {
    int what = 0;
    if (pic_reorder || pic_scroll != scroll) pic_priorities();
    for (int k = 0; k < npic_wait; k++) {
        pic_wait_t *w = &pic_wait[k];
        if (!w->ask) {
            int best = k;
            for (int j = k + 1; j < npic_wait; j++)
                if (pic_wait[j].priority < pic_wait[best].priority) best = j;
            if (best != k) {
                pic_wait_t next;
                pic_wait_copy(&next, &pic_wait[best]);
                for (int j = best; j > k; j--) pic_wait_copy(&pic_wait[j], &pic_wait[j-1]);
                pic_wait_copy(w, &next);
            }
        }
        int done = 0, ok = 0;
        /* A resize or script may have selected a different candidate while
           this request was queued. Never replace the current picture with it. */
        url_t wanted;
        if (w->bg == -1 && (w->node < 0 || w->node >= doc.count || pic_wanted(w->node, &wanted) != w->key)) {
            if (w->ask) ask_end(w->ask - 1);
            goto remove_wait;
        }
        if (!w->ask) {
            int id = ask_begin("GET", w->url, 0, 0, 0, PIC_ACCEPT, CSS_MAX, 0);
            if (id == -1) break;                 /* every way out busy: a later pass */
            if (id >= 0) { w->ask = id + 1; continue; }
            done = 1;
        } else {
            jd_reply rp = { 0, 0, 0, 0, 0, 0, 0 };
            int st = ask_poll(w->ask - 1, &rp);
            if (st == 0) continue;
            done = 1;
            if (st > 0 && rp.status < 400 && rp.len > 0) {
                if (w->bg >= 0) ok = bg_take(&bgpics[w->bg], (const u8 *)rp.body, rp.len);
                else if (w->bg <= -2) ok = sprite_take(-2 - w->bg, (const u8 *)rp.body, rp.len);
                else if ((ok = pic_take(w->node, (const u8 *)rp.body, rp.len)) != 0) {
                    pics[npics - 1].key = w->key;
                    u8 first = (u8)rp.body[0];
                    if (first == 137 || first == 255 || first == 'G' || first == 'R')
                        pic_share_waiting(k);
                }
            }
            ask_end(w->ask - 1);
        }
        if (!done) continue;
        if (w->bg <= -2) {
            /* A sprite: laid out again when it came, to be drawn from. */
            if (!ok && -2 - w->bg < nsprites) sprites[-2 - w->bg].state = 2;
            if (ok) what |= 1;
            what |= 4;
        } else if (!ok && w->bg < 0) {
            pics_skipped++;
            if (npic_tried < PIC_TRIED) { pic_tried[npic_tried].node = w->node; pic_tried[npic_tried++].key = w->key; }
        }
        if (w->bg > -2) {
            if (ok) what |= w->bg >= 0 ? 2 : 1;
            what |= 4;
        }
remove_wait:
        if (w->bg == -1) jd_img_settled(w->node, w->key);
        pic_wait_remove(k--);
    }
    return what;
}

/* The address a link goes to: its own, or for a player from another site
   (a frame, layout.h lay_frame_player) the page it is read from, when the
   site's reader knows one (sites.h site_frame_page). */
static int link_target(int li, url_t *u) {
    if (!url_join(&base, page.text + page.links[li].href, u)) return 0;
    int node = page_node(page.links[li].node);
    if (node >= 0 && doc.nodes[node].tag == T_IFRAME) {
        char to[URL_TEXT];
        url_t v;
        if (site_frame_page(u, to, sizeof(to)) && url_parse(to, &v)) url_copy(u, &v);
    }
    return 1;
}

/* The page's base, from its first <base> element with an href. */
static void base_take(void) {
    url_copy(&base, &here);
    for (int i = 0; i < doc.count; i++) {
        if (doc.nodes[i].kind != DN_ELEMENT || doc.nodes[i].tag != T_OTHER) continue;
        if (!w_same(dom_tag_name(&doc, i), "base")) continue;
        const char *h = dom_attr(&doc, i, "href");
        if (!h) continue;
        url_t b;
        if (url_join(&here, h, &b)) url_copy(&base, &b);
        return;
    }
}

/* Only an explicit foreground navigation may publish a loading frame.
   A background tab or a cached page must never paint over the active one. */
static int loading_frame;
static void first_paint(int width);

static int frame_available(int x) {
    jframe *f=jf_get(x);
    return f && (f->tree || f->request || f->waiting || f->unavailable);
}

/* Editors often insert a container and immediately read its dimensions
   to decide how many lines to create. A previous paint cannot answer this.
   While loading scripts there is no active hit test or paint borrowing the
   page array, so use it for layout without painting, fetching images or
   invoking observers. Reuse the result for reads with no intervening write.
   Bound write/read loops independently of the script time limit. */
static struct {
    unsigned dom, css;
    int width, passes, nodes, dispatching;
    u64 spent;
} startup_layout;

static int startup_box(int node,int *x,int *y,int *w,int *h) {
    if (node<0 || node>=doc.count) return 0;
    /* Leave room in the same budget for load handlers and for the
       preview pane inserted after an editor measures its text. */
    int limit=doc.nodes[node].tag==T_IFRAME ? 12 : startup_layout.dispatching ? 11 : 10;
    if (startup_layout.passes>=limit || doc.count>4096 ||
        startup_layout.nodes+doc.count>16000 || startup_layout.spent>=20)
        return laid && box_of(node,x,y,w,h);
    unsigned dom=jsdom_dom_version(), css=jsdom_css_version();
    if (!startup_layout.passes || dom!=startup_layout.dom || css!=startup_layout.css) {
        u64 start=ticks();
        startup_layout.passes++;
        startup_layout.nodes+=doc.count;
        startup_layout.dom=dom;
        startup_layout.css=css;
        sheets_follow_if_changed();
        restyle_changed();
        const ddoc *d=page_drawn(0);
        cmatch state=match;
        state.scope=0;
        state.hover=-1;
        state.focus=jsdom_active()+1;
        lay_hits_keep=0;
        lay_run(&page,d,&sheet,&index_,&state,inl,lay_sizes,sizes_for_layout(),
                startup_layout.width,root_px);
        laid=d;
        startup_layout.spent+=ticks()-start;
    }
    return laid && box_of(node,x,y,w,h);
}

static void build_document(const char *html, int len, int width, int want_sheets,
                           int *fetched, int *skipped, int started, int received) {
    /* Before the tree it is bound to is taken apart under it. */
    jsdom_close();
    css_view_w = width;  /* picture media queries run before the first layout */
    page_loads++;
    reading = reading_scroll = 0;
    nsources = 0;
    nreported = 0;
    styles_live = 0;
    styles_dom_seen = 0xFFFFFFFFu;
    links_forget();
    trees_known = 0;
    trees_n = 0;
    laid = 0;
    flat_used = -1;
    dom_parse(&doc, html, len);
    dom_html_parts(&doc);
    dom_shadows(&doc);
    meta_referrer();
    base_take();
    /* The old page's pictures let go before its asks are, since each holds
       the number of a slot that is about to be another file's. */
    pics_drop();
    watch_verify = watch_notice = watch_segment_at = 0;
    watch_jump_at = watch_returned = 0;
    jump_slot = -1;
    asks_made = 0;
    asks_drop_all();
    /* The player depends on the page scripts, but the window-sized
       picture does not need the desktop styles or suggested thumbnails. */
    watch_styles = want_sheets && theater && yt_is_watch(&here);
    if (watch_styles) want_sheets = 0;
    files_ahead(want_sheets);

    css_init(&sheet);
    css_parse(&sheet, CSS_UA, (int)sizeof(CSS_UA) - 1);
    sheet.plain_at = sheet.nrules;
    css_parse(&sheet, CSS_UA_PLAIN, (int)sizeof(CSS_UA_PLAIN) - 1);
    sheet.plain_end = sheet.nrules;
    accent_sheet();
    sheet.ua_rules = sheet.nrules;        /* the page's own count for more */
    gather_inline_sheets();
    if (want_sheets) gather_linked_sheets(fetched, skipped);
    else { *fetched = 0; *skipped = 0; }
    gather_inline_styles();
    styles_base();
    css_index(&sheet, &index_);

    /* The pictures, before the layout so it can leave room for them. */
    if (want_sheets) gather_pictures();
    pics_follow_on = want_sheets;
    sprites_follow();                    /* and the icon sprites the markup names */

    /* And then whatever the page brought with it, before any of it is laid
       out: a script that writes to an element is writing to the document
       the layout is about to read, so running them afterwards would show
       the page as it was and correct it a frame later. */
    focus_control(-1);
    page_active = -1;
    script_err[0] = 0;
    said_script_err = 0;
    scripts_ran = 0;
    scripts_changed = 0;
    scripts_outside = 0;
    scripts_bytes = 0;
    /* The page's address for its scripts, with the fragment the reader asked
       for, which is never sent and so is not in `here`. */
    char at[URL_TEXT];
    url_text(&here, at, sizeof(at));
    {
        int h = 0, n = w_len(at);
        while (address[h] && address[h] != '#') h++;
        if (address[h] == '#' && n + w_len(address + h) < (int)sizeof(at))
            w_copy(at + n, (int)sizeof(at) - n, address + h, (int)sizeof(at) - n);
    }
    lay_frame_available=frame_available;
    jf_player=lay_frame_player;
    jf_fetch_start=frame_start;
    jf_picture_take=frame_image_decode;
    jf_ask_poll=frame_poll;
    jsdom_at(at);
    int frag=0;
    while (at[frag] && at[frag]!='#') frag++;
    int target=dom_fragment(&doc,at+frag);
    doc.target=target>=0 ? target+1 : 0;
    jsdom_referrer(page_referrer);
    jsdom_view(width, css_view_h, 0);
    if (jsdom_open_timed(&doc, &sheet, started, received)) {
        jsdom_fetch_with(fetch_script);
        jsdom_want_with(script_want);
        jsdom_request_with(do_request);
        jsdom_asks_with(ask_start, ask_poll, ask_end);
        shell_since = theater_started = 0;
        jd_defer_script = defer_watch_shell;
        jsdom_script_asks_with(script_ask_start, script_ask_poll, ask_end);
        jsdom_boxes_with(box_of);
        jsdom_points_with(node_at_point);
        jd_text_box = text_box;
        jd_text_point = text_point;
        jsdom_pictures_with(picture_size);
        jd_image_state = picture_state;
        /* Embedded images were decoded before this document had a script
           environment. Post their events after handlers can be registered. */
        for (int i = 0; i < npics; i++) jd_img_settled(pics[i].node, pics[i].key);
        for (int i = 0; i < npic_tried; i++) jd_img_settled(pic_tried[i].node, pic_tried[i].key);
        jsdom_image_pixels_with(image_pixels);
        jsdom_scroll_with(script_scroll);
        jsdom_navigate_with(script_navigate);
        jsdom_windows_with(script_open_window);
        jsdom_submit_with(submit_form);
        jsdom_cookies_with(script_cookies, script_set_cookie);
        jsdom_websockets_with(socket_cookies);
        jsdom_address_with(script_address);
        jsdom_history_with(script_history_go, script_history_length);
        jsdom_styles_with(computed_style);
        jsdom_pseudo_with(pseudo_style);
        jsdom_custom_with(custom_style);
        jsdom_memory_with(free_memory);
        jsdom_sheet_text_with(sheet_text_for_script);
        styles_live = want_sheets;
        links_report();
        if (loading_frame && want_sheets && !theater && doc.count>100) {
            int scripts=0;
            for (int i=0;i<doc.count;i++)
                if (doc.nodes[i].kind==DN_ELEMENT && doc.nodes[i].tag==T_SCRIPT && ++scripts==4) {
                    first_paint(width);
                    break;
                }
        }
        memset(&startup_layout,0,sizeof(startup_layout));
        startup_layout.width=width;
        jsdom_boxes_with(startup_box);
        scripts_ran = jsdom_scripts(script_err, (int)sizeof(script_err));
        ahead_drop();
        startup_layout.dispatching=1;
        jsdom_loaded();
        jsdom_boxes_with(box_of);
        if (watch_styles && !shell_since) shell_since = ticks();
        scripts_changed = jsdom_changed();
    }

    hover_node = -1;
    hover_n = 0;
    /* Keep introductory text readable until the first real layout has
       delivered dimensions to intersection and resize observers. */
    painting_preview = loading_frame && scripts_ran;
    relayout(width);
    painting_preview = 0;
    if (want_sheets) gather_backgrounds();
    find_item = -1;
    publish_text();

    title_take();
}

static void build(const char *html, int len, int width, int want_sheets,
                  int *fetched, int *skipped) {
    build_document(html, len, width, want_sheets, fetched, skipped, 0, 0);
}

/* Builds a page of our own, for when there is nothing to show. Written as
   html and put through the same reader, so the one path that draws anything
   is the path that is used. */
static void show_message(const char *heading, const char *body, int width) {
    int n = 0;
    const char *bits[8] = {
        "<style>body{padding:28px 32px;max-width:640px}"
        "h1{font-size:1.7em;color:#333}p{color:#555;line-height:1.55}</style>"
        "<h1>", heading, "</h1><p>", body, "</p>", 0 };
    for (int i = 0; bits[i] && n < SRC_MAX - 1; i++)
        for (const char *p = bits[i]; *p && n < SRC_MAX - 1; p++) src[n++] = *p;
    src[n] = 0;
    int f, sk;
    build(src, n, width, 0, &f, &sk);
    scroll = 0;
}

/* Plain text, shown as plain text: one preformatted block, which is what it
   is, rather than run through a markup reader that would eat the indentation
   and every angle bracket in it. */
static void show_plain(const char *body, int len, int width) {
    static const char head[] = "<style>body{padding:16px}"
                               "pre{font-size:14px;line-height:1.45}</style><pre>";
    static const char tail[] = "</pre>";
    /* The response usually lives inside src. Pack its fitting prefix at
       the front, then expand backwards so no escape eats unread text. */
    int used = 0, n = (int)sizeof(head) - 1;
    while (used < len) {
        char c = body[used];
        int size = c == '<' ? 4 : c == '&' ? 5 : 1;
        if (n + size > SRC_MAX - (int)sizeof(tail)) break;
        src[used++] = c;
        n += size;
    }
    if (used < len) reply.truncated = 1;
    int w = n;
    while (used) {
        char c = src[--used];
        if (c == '<' || c == '&') {
            const char *e = c == '<' ? "&lt;" : "&amp;";
            for (int k = w_len(e); k; ) src[--w] = e[--k];
        } else src[--w] = c;
    }
    for (int i = 0; i < w; i++) src[i] = head[i];
    for (const char *p = tail; *p; p++) src[n++] = *p;
    src[n] = 0;
    int f, sk;
    build(src, n, width, 0, &f, &sk);
}

static void number_into(char *out, int v) {
    char tmp[16];
    int t = 0;
    if (!v) tmp[t++] = '0';
    while (v > 0) { tmp[t++] = (char)('0' + v % 10); v /= 10; }
    int w = 0;
    while (t) out[w++] = tmp[--t];
    out[w] = 0;
}

/* --- a file and not a page ------------------------------------------------
 *
 * A link to an archive, a document or a program brings something that is
 * not a page, and read as one it was a screen of garbage. It is saved in
 * /home/downloads, under the name the server gives it or the last part of
 * its address, and read back before the page says it was: a disk that is
 * full says so only by holding less. A picture is shown on a page of its
 * own and an MP4 played on one (media.h's file mode); text, JSON and pages
 * are what they were. Anything the server calls an attachment is saved
 * whatever it is. */
#define DOWNLOADS "/home/downloads"

enum { BODY_PAGE, BODY_FILE, BODY_PICTURE, BODY_VIDEO, BODY_AUDIO };

static int body_kind(const response_t *r) {
    char cd[128];
    if (r->head && r->hlen > 0 && wh_header(r->head, r->hlen, "content-disposition", cd, sizeof(cd))
        && w_starts_fold(cd, "attachment"))
        return BODY_FILE;
    const char *t = r->ctype;
    if (!t[0]) return BODY_PAGE;
    if (w_starts_fold(t, "image/")) return BODY_PICTURE;
    if (w_starts_fold(t, "video/mp4")) return BODY_VIDEO;
    if (w_starts_fold(t, "audio/mp4") || w_starts_fold(t, "audio/x-m4a") ||
        w_starts_fold(t, "audio/wav") || w_starts_fold(t, "audio/x-wav")) return BODY_AUDIO;
    if (w_starts_fold(t, "text/") || w_starts_fold(t, "application/json") || w_starts_fold(t, "application/ld+json")
        || w_starts_fold(t, "application/xhtml") || w_starts_fold(t, "application/xml")
        || w_starts_fold(t, "application/rss") || w_starts_fold(t, "application/atom")
        || w_starts_fold(t, "application/javascript") || w_starts_fold(t, "application/ecmascript"))
        return BODY_PAGE;
    return BODY_FILE;
}

/* A name to keep it under: the one in Content-Disposition, else the last
   part of the address with its escapes undone, with nothing in it that a
   path or the page saying where it went would read as something else. */
static void download_name(const response_t *r, const url_t *u, char *out, int cap) {
    char cd[256], raw[256];
    int n = 0;
    raw[0] = 0;
    if (r->head && r->hlen > 0 && wh_header(r->head, r->hlen, "content-disposition", cd, sizeof(cd))) {
        for (const char *p = cd; *p; p++) {
            if (!w_starts_fold(p, "filename=")) continue;
            p += 9;
            char q = *p == '"' ? *p++ : 0;
            while (*p && n < (int)sizeof(raw) - 1 && (q ? *p != q : (*p != ';' && *p != ' '))) raw[n++] = *p++;
            raw[n] = 0;
            break;
        }
    }
    if (!raw[0]) {
        const char *path = u->path, *last = path;
        for (const char *p = path; *p && *p != '?' && *p != '#'; p++) if (*p == '/') last = p + 1;
        n = 0;
        for (const char *p = last; *p && *p != '?' && *p != '#' && n < (int)sizeof(raw) - 1; p++) {
            if (p[0] == '%' && p[1] && p[2]) {
                int hi = p[1] <= '9' ? p[1] - '0' : (w_lower(p[1]) - 'a' + 10);
                int lo = p[2] <= '9' ? p[2] - '0' : (w_lower(p[2]) - 'a' + 10);
                raw[n++] = (char)(hi * 16 + lo);
                p += 2;
            } else {
                raw[n++] = *p;
            }
        }
        raw[n] = 0;
    }
    int w = 0;
    for (int i = 0; raw[i] && w < cap - 1 && w < 80; i++) {
        char c = raw[i];
        if ((u8)c < 32 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"'
            || c == '<' || c == '>' || c == '|' || c == '&')
            c = '_';
        out[w++] = c;
    }
    while (w > 0 && (out[w - 1] == '.' || out[w - 1] == ' ')) w--;
    out[w] = 0;
    if (!w) w_copy(out, cap, "download", cap);
}

/* A name in the downloads folder nothing there has yet ("name (2).ext"). */
#define DOWNLOAD_NO_NAME (-4)
static int download_path(const char *name, char *path, int cap) {
    mkdir("/home");
    mkdir(DOWNLOADS);
    const char *dot = 0;
    for (const char *p = name; *p; p++) if (*p == '.') dot = p;
    if (!dot || dot == name) dot = name + w_len(name);
    for (int k = 1; k < 100; k++) {
        int w = 0;
        for (const char *p = DOWNLOADS "/"; *p && w < cap - 1; p++) path[w++] = *p;
        for (const char *p = name; p < dot && w < cap - 1; p++) path[w++] = *p;
        if (k > 1) {
            char num[16];
            number_into(num, k);
            for (const char *p = " ("; *p && w < cap - 1; p++) path[w++] = *p;
            for (const char *p = num; *p && w < cap - 1; p++) path[w++] = *p;
            if (w < cap - 1) path[w++] = ')';
        }
        for (const char *p = dot; *p && w < cap - 1; p++) path[w++] = *p;
        path[w] = 0;
        zelr_stat st;
        if (stat(path, &st) < 0) return 1;
    }
    /* Every candidate exists. Never pass the last one to O_TRUNC. */
    return 0;
}

/* All of it written, a megabyte a call at most: the call refuses more
   (syscall.c sys_fwrite), and a download past a megabyte was "not saved"
   until 0.170.0. A write may also take less than it is given. */
#define WRITE_PIECE (1024 * 1024)
static int write_all(int fd, const char *p, int n) {
    int done = 0;
    while (done < n) {
        int piece = n - done > WRITE_PIECE ? WRITE_PIECE : n - done;
        int got = zelr_fwrite(fd, p + done, piece);
        if (got <= 0) return 0;
        done += got;
    }
    return 1;
}

/* Saved under such a name, and read back; how many bytes went, or -1. */
static int save_download(const char *body, int len, const char *name, char *path, int cap) {
    if (!download_path(name, path, cap)) return DOWNLOAD_NO_NAME;
    int fd = open(path, O_WRITE | O_CREATE | O_TRUNC);
    if (fd < 0) return -1;
    int ok = write_all(fd, body, len);
    close(fd);
    if (!ok) return -1;
    fd = open(path, O_READ);
    if (fd < 0) return -1;
    static char back[64 * 1024];
    int at = 0, same = 1;
    while (at < len && same) {
        int want = len - at < (int)sizeof(back) ? len - at : (int)sizeof(back);
        int got = zelr_fread(fd, back, want);
        if (got <= 0) { same = 0; break; }
        for (int i = 0; i < got; i++) if (back[i] != body[at + i]) { same = 0; break; }
        at += got;
    }
    close(fd);
    return same && at == len ? len : -1;
}

/* A file more than src holds (8 megabytes): what came first, then the rest
   asked for a stretch at a time with Range and written on as it comes. Its
   length is the first answer's Content-Length; a server that answers a
   stretch with all of it again (200, not 206) cannot be asked this way.
   Read back after, against a sum kept as it was written. How many bytes, or
   -1 not written, -2 not sent in parts, -3 stopped partway (and what was
   written is deleted). */
#define RANGE_STEP (4 * 1024 * 1024)

static u32 sum_on(u32 sum, const char *p, int n) {
    u32 a = sum & 0xFFFF, b = sum >> 16;
    for (int i = 0; i < n; i++) {
        a = (a + (unsigned char)p[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

/* How far a download in stretches has got: drawn in the window, which
   otherwise waits with nothing in it until all of it has come, and said on
   the console for anything driving the machine over its serial line
   ("browser bar:", not "browser:", which is a page's). */
static void saving_shown(const char *name, long long at, long long total) {
    char line[160];
    int w = 0;
    for (const char *p = "saving "; *p; p++) line[w++] = *p;
    for (const char *p = name; *p && w < 100; p++) line[w++] = *p;
    for (const char *p = ": "; *p; p++) line[w++] = *p;
    char n[24];
    number_into(n, (int)((at + (1 << 19)) >> 20));          /* to the nearest megabyte */
    for (const char *p = n; *p; p++) line[w++] = *p;
    for (const char *p = " of "; *p; p++) line[w++] = *p;
    number_into(n, (int)((total + (1 << 19)) >> 20));
    for (const char *p = n; *p; p++) line[w++] = *p;
    for (const char *p = " MB"; *p; p++) line[w++] = *p;
    line[w] = 0;
    puts("browser bar: ");
    puts(line);
    putc('\n');
    int win = browser_win;
    int ww = win_width(win), wh = win_height(win);
    u32 *px = win_surface(win);
    if (!px || ww <= 0 || wh <= 0) return;
    surface s = { px, ww, wh };
    ui_theme t = ui_load_theme();
    fill(&s, t.bg);
    ui_toolbar(&s, &t, ww, TOOLBAR_H);
    ui_label(&s, &t, UI_PAD, TOOLBAR_H + 20, line);
    win_commit(win);
}

static int save_download_rest(url_t *u, const response_t *first, const char *name, char *path, int cap) {
    char clen[24];
    long long total = -1;
    if (first->head && first->hlen > 0 && wh_header(first->head, first->hlen, "content-length", clen, sizeof(clen))) {
        total = 0;
        for (const char *p = clen; *p >= '0' && *p <= '9'; p++) total = total * 10 + (*p - '0');
    }
    if (total <= first->len || total > 0x7FFFFFFF) return -2;
    if (!download_path(name, path, cap)) return DOWNLOAD_NO_NAME;
    int fd = open(path, O_WRITE | O_CREATE | O_TRUNC);
    if (fd < 0) return -1;
    u32 sum = sum_on(1, first->body, first->len);
    int ok = write_all(fd, first->body, first->len);
    long long at = first->len;
    int why = 0;
    while (ok && at < total) {
        saving_shown(name, at, total);
        long long to = at + RANGE_STEP - 1;
        if (to >= total) to = total - 1;
        char range[80];
        int w = 0;
        for (const char *p = "Range: bytes="; *p; p++) range[w++] = *p;
        long long nums[2] = { at, to };
        for (int k = 0; k < 2; k++) {
            char t[24];
            int n = 0;
            long long v = nums[k];
            do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
            while (n) range[w++] = t[--n];
            if (!k) range[w++] = '-';
        }
        range[w++] = '\r'; range[w++] = '\n'; range[w] = 0;
        response_t r;
        url_t v;
        url_copy(&v, u);
        web_extra = range;
        int rc = web_get(&v, src, SRC_MAX, &r);
        web_extra = 0;
        if (rc != 206) { why = rc == 200 ? -2 : -3; break; }
        if (r.len <= 0 || r.len > to - at + 1 || r.cut) { why = -3; break; }
        sum = sum_on(sum, r.body, r.len);
        if (!write_all(fd, r.body, r.len)) { ok = 0; break; }
        at += r.len;
    }
    close(fd);
    if (why || !ok) { unlink(path); return why ? why : -1; }
    /* Read back, a stretch at a time, against the sum. */
    fd = open(path, O_READ);
    if (fd < 0) return -1;
    u32 back = 1;
    long long got = 0;
    for (int n; (n = zelr_fread(fd, src, WRITE_PIECE)) > 0; got += n) back = sum_on(back, src, n);
    close(fd);
    return got == total && back == sum ? (int)total : -1;
}

/* --- a page kept ---------------------------------------------------------
 *
 * ctrl+S keeps the page in /home/downloads as TITLE.html: its own markup,
 * asked for again (what was fetched to show it is gone by then), with a
 * <base> at the top of its head naming where it came from, so that opened
 * from the disk its sheets, pictures and links still go to the site. Its
 * scripts run there as on any page on the disk, which is given no file
 * (script_may_ask). The browser's own pages, and pages already on the
 * disk, are not kept. */
static char saved_said[200];
static int bm_put(char *out, int w, int cap, const char *s, int n);

static void save_page(void) {
    if (!replybuf) { say("Out of memory for this download", 0); return; }
    if (hist_at < 0) return;
    const char *addr = hist[hist_at].text;
    url_t u;
    if (w_starts_fold(addr, "about:")) { say("the browser's own pages are not saved", 0); return; }
    if (!url_parse(addr, &u)) { say("this page could not be saved", 0); return; }
    if (u.secure == URL_FILE) { say("this page is on the machine already", 0); return; }
    response_t r;
    web_accept = "text/html,*/*";
    int rc = web_get(&u, replybuf, REPLY_MAX, &r);
    web_accept = 0;
    if (rc <= 0 || rc >= 400 || r.truncated || r.cut || r.len <= 0) {
        say("the page could not be asked for again to save it", 0);
        return;
    }
    /* Where the base goes: after <head ...>, else after <html ...>, else at
       the top. */
    int at = 0;
    for (const char *tag = "<head", *again = "<html"; tag; tag = again, again = 0) {
        int k = 0, tl = w_len(tag);
        while (k + tl <= r.len && !(w_starts_fold(r.body + k, tag) && (r.body[k + tl] == '>' || r.body[k + tl] == ' '
                                                                       || r.body[k + tl] == '\n' || r.body[k + tl] == '\t')))
            k++;
        if (k + tl > r.len) continue;
        while (k < r.len && r.body[k] != '>') k++;
        if (k < r.len) { at = k + 1; break; }
    }
    char where[URL_TEXT];
    url_text(&u, where, sizeof(where));      /* after any redirect */
    char *out = (char *)malloc((u64)r.len + URL_TEXT * 6 + 32);
    if (!out) { say("the page could not be saved", 0); return; }
    int n = 0;
    for (int i = 0; i < at; i++) out[n++] = r.body[i];
    for (const char *p = "<base href=\""; *p; p++) out[n++] = *p;
    n = bm_put(out, n, n + URL_TEXT * 6, where, w_len(where));
    for (const char *p = "\">"; *p; p++) out[n++] = *p;
    for (int i = at; i < r.len; i++) out[n++] = r.body[i];
    /* Named after its title, with nothing in it a path would read as
       something else. */
    char name[96];
    int k = 0;
    for (const char *p = title; *p && k < 60; p++) {
        char ch = *p;
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>'
            || ch == '|' || (unsigned char)ch < ' ')
            ch = ' ';
        if (ch == ' ' && (!k || name[k - 1] == ' ')) continue;
        name[k++] = ch;
    }
    while (k && name[k - 1] == ' ') k--;
    if (!k) for (const char *p = "page"; *p; p++) name[k++] = *p;
    for (const char *p = ".html"; *p; p++) name[k++] = *p;
    name[k] = 0;
    char path[160];
    int got = save_download(out, n, name, path, (int)sizeof(path));
    free(out);
    if (got == DOWNLOAD_NO_NAME) { say("no free name for ", name); return; }
    if (got < 0) { say("the page could not be written to " DOWNLOADS, 0); return; }
    const char *leaf = path;
    for (const char *p = path; *p; p++) if (*p == '/') leaf = p + 1;
    int w = 0;
    for (const char *p = "saved "; *p; p++) saved_said[w++] = *p;
    for (const char *p = leaf; *p && w < 120; p++) saved_said[w++] = *p;
    for (const char *p = " in " DOWNLOADS; *p; p++) saved_said[w++] = *p;
    saved_said[w] = 0;
    say(saved_said, 0);
    desktop_notice(saved_said);
}

/* --- looking something up ------------------------------------------------
 *
 * Where a search goes, and why it is not Google.
 *
 * Google's results are not in the page it sends. Asked for
 * /search?q=anything it returns ninety kilobytes with no result in it at
 * all -- no headings, no outbound links -- and builds the page from script
 * afterwards. Measured across three user agents and four sets of
 * parameters, including the ones that used to mean "no script": every one
 * came back the same way. It is not a check on what this browser is, it is
 * that the answer is not sent.
 *
 * So a search here goes somewhere that sends its answers. DuckDuckGo's lite
 * endpoint is HTML -- a table of links and snippets, nothing to run to read
 * it -- and it renders in this browser as it stands.
 *
 * That is a limitation stated rather than a preference. A browser that
 * cannot run a search engine's application cannot use that search engine,
 * and naming the one it can use is more useful than failing at the one it
 * cannot. A search asked of Google -- from its own home page, whose form
 * still works, or typed as an address -- is sent here too, and the page says
 * so at the top (sites.h, site_google_search).
 */
#define SEARCH_PREFIX "https://lite.duckduckgo.com/lite/?q="

/* --- where it starts ------------------------------------------------------
 *
 * A page of its own. The browser used to open on example.com, which is a page
 * about being an example, and on a machine with no network it opened on an
 * error saying so. This one needs nothing from outside: a search box, and the
 * sites this browser does well, each said plainly -- YouTube and Twitch are
 * listed and not played, and that is written next to them rather than found
 * out. */
#define START_ADDRESS "about:start"

/* --- bookmarks ------------------------------------------------------------
 *
 * ctrl+D keeps the page in /home/bookmarks, or lets it go if it was kept
 * already, and the start page lists what is kept above everything else. A
 * line each, the address and the title with a tab between, so the file reads
 * as what it is in Notes or the terminal. Kept on the disk, they outlast the
 * browser and the machine being turned off. */
#define BOOKMARKS "/home/bookmarks"
#define BOOKMARKS_MAX (64 * 1024)

static char bm_text[BOOKMARKS_MAX + 1];
static int  bm_len;

static void bm_read(void) {
    bm_len = 0;
    int fd = open(BOOKMARKS, O_READ);
    if (fd >= 0) {
        int got;
        while (bm_len < BOOKMARKS_MAX && (got = zelr_fread(fd, bm_text + bm_len, BOOKMARKS_MAX - bm_len)) > 0)
            bm_len += got;
        close(fd);
    }
    bm_text[bm_len] = 0;
}

static int bm_write(void) {
    mkdir("/home");
    int fd = open(BOOKMARKS, O_WRITE | O_CREATE | O_TRUNC);
    if (fd < 0) return 0;
    int done = 0;
    while (done < bm_len) {
        int got = zelr_fwrite(fd, bm_text + done, bm_len - done);
        if (got <= 0) break;
        done += got;
    }
    close(fd);
    return done == bm_len;
}

/* Where the line for an address starts, or -1. */
static int bm_find(const char *addr) {
    int n = w_len(addr);
    for (int i = 0; i < bm_len; ) {
        int e = i;
        while (e < bm_len && bm_text[e] != '\n') e++;
        if (e - i > n && bm_text[i + n] == '\t') {
            int k = 0;
            while (k < n && bm_text[i + k] == addr[k]) k++;
            if (k == n) return i;
        }
        i = e + 1;
    }
    return -1;
}

static int bm_count(void) {
    int n = 0;
    for (int i = 0; i < bm_len; i++) if (bm_text[i] == '\n') n++;
    return n;
}

/* Kept, or let go if it was kept: 1 kept, 0 let go, -1 not written. */
static int bm_toggle(const char *addr, const char *name) {
    bm_read();
    int at = bm_find(addr);
    if (at >= 0) {
        int e = at;
        while (e < bm_len && bm_text[e] != '\n') e++;
        if (e < bm_len) e++;
        for (int i = e; i <= bm_len; i++) bm_text[at + i - e] = bm_text[i];
        bm_len -= e - at;
        return bm_write() ? 0 : -1;
    }
    int need = w_len(addr) + w_len(name) + 2;
    if (bm_len + need > BOOKMARKS_MAX) return -1;
    for (const char *p = addr; *p; p++) bm_text[bm_len++] = *p;
    bm_text[bm_len++] = '\t';
    for (const char *p = name; *p; p++) bm_text[bm_len++] = *p == '\n' || *p == '\t' ? ' ' : *p;
    bm_text[bm_len++] = '\n';
    bm_text[bm_len] = 0;
    return bm_write() ? 1 : -1;
}

/* Text put into the start page's markup with nothing in it read as markup. */
static int bm_put(char *out, int w, int cap, const char *s, int n) {
    for (int i = 0; i < n && w < cap - 8; i++) {
        char c = s[i];
        if (c == '<') { out[w++] = '&'; out[w++] = 'l'; out[w++] = 't'; out[w++] = ';'; }
        else if (c == '&') { out[w++] = '&'; out[w++] = 'a'; out[w++] = 'm'; out[w++] = 'p'; out[w++] = ';'; }
        else if (c == '"') { out[w++] = '&'; out[w++] = '#'; out[w++] = '3'; out[w++] = '4'; out[w++] = ';'; }
        else out[w++] = c;
    }
    return w;
}

/* --- what was visited ---------------------------------------------------
 *
 * Every page that loads is a line at the end of /home/history: when, in the
 * machine's local time (/sys/time), its address and its title, a tab
 * between. about:history lists them newest first, a day at a time, and the
 * bar suggests them with the bookmarks as an address is typed. Kept to
 * HISTORY_MAX: past that the older half goes. The browser's own pages are
 * not kept. */
#define HISTORY "/home/history"
#define HISTORY_MAX (64 * 1024)
#define HISTORY_ADDRESS "about:history"

static char hs_text[HISTORY_MAX + 1];
static int  hs_len;

static void hs_read(void) {
    hs_len = 0;
    if (private_tab) { hs_text[0] = 0; return; }
    int fd = open(HISTORY, O_READ);
    if (fd >= 0) {
        int got;
        while (hs_len < HISTORY_MAX && (got = zelr_fread(fd, hs_text + hs_len, HISTORY_MAX - hs_len)) > 0)
            hs_len += got;
        close(fd);
    }
    hs_text[hs_len] = 0;
}

/* The local time as "YYYY-MM-DD HH:MM", from /sys/time's local line. */
static void hs_when(char *out) {
    char t[512];
    int n = slurp("/sys/time", t, (int)sizeof(t) - 1);
    const char *none = "0000-00-00 00:00";
    for (int i = 0; i < 16; i++) out[i] = none[i];
    out[16] = 0;
    if (n <= 0) return;
    t[n] = 0;
    for (int i = 0; i < n; i++) {
        if ((i && t[i - 1] != '\n') || !w_starts_fold(t + i, "local ")) continue;
        int k = i + 6;
        while (t[k] == ' ') k++;
        for (int j = 0; j < 16 && t[k + j] && t[k + j] != '\n'; j++) out[j] = t[k + j];
        return;
    }
}

static void hs_note(const char *addr, const char *ttl) {
    if (private_tab || !remember_visits) return;
    if (!addr[0] || w_starts_fold(addr, "about:")) return;
    char line[URL_TEXT + 256];
    int n = 0;
    hs_when(line);
    n = 16;
    line[n++] = '\t';
    for (const char *p = addr; *p && n < URL_TEXT + 16; p++) line[n++] = *p;
    line[n++] = '\t';
    /* Nothing in a title that would end its field or its line. */
    for (const char *p = ttl; *p && n < (int)sizeof(line) - 2; p++)
        line[n++] = *p == '\t' || *p == '\n' || *p == '\r' ? ' ' : *p;
    line[n++] = '\n';
    mkdir("/home");
    hs_read();
    int fd;
    if (hs_len + n > HISTORY_MAX) {
        /* The older half goes, from a line's start. */
        int cut = hs_len / 2;
        while (cut < hs_len && hs_text[cut - 1] != '\n') cut++;
        int k = 0;
        for (int i = cut; i < hs_len; i++) hs_text[k++] = hs_text[i];
        hs_len = k;
        for (int i = 0; i < n; i++) hs_text[hs_len++] = line[i];
        hs_text[hs_len] = 0;
        fd = open(HISTORY, O_WRITE | O_CREATE | O_TRUNC);
        if (fd < 0) return;
        for (int done = 0, got; done < hs_len; done += got)
            if ((got = zelr_fwrite(fd, hs_text + done, hs_len - done)) <= 0) break;
    } else {
        fd = open(HISTORY, O_WRITE | O_CREATE | O_APPEND);
        if (fd < 0) return;
        zelr_fwrite(fd, line, n);
    }
    close(fd);
}

/* The line before *e in hs_text, so newest first, moving *e to its start:
   where its time, address and title are. 0 when there is none left; a line
   that does not read is passed over. */
typedef struct { int when, addr, alen, ttl, tlen; } hs_line;

static int hs_prev(int *e, hs_line *l) {
    while (*e > 0) {
        int a = *e - 1;
        while (a > 0 && hs_text[a - 1] != '\n') a--;
        int end = *e;
        if (end > a && hs_text[end - 1] == '\n') end--;
        *e = a;
        int t1 = a;
        while (t1 < end && hs_text[t1] != '\t') t1++;
        int t2 = t1 + 1;
        while (t2 < end && hs_text[t2] != '\t') t2++;
        if (t1 - a < 16 || t1 >= end || t2 <= t1 + 1) continue;
        l->when = a;
        l->addr = t1 + 1;
        l->alen = t2 - t1 - 1;
        l->ttl = t2 < end ? t2 + 1 : end;
        l->tlen = t2 < end ? end - t2 - 1 : 0;
        return 1;
    }
    return 0;
}

static void recent_drop(int i) {
    closed_tab *entry = recent[i];
    memset(entry, 0, entry->bytes);
    free(entry);
    recent_count--;
    for (; i < recent_count; i++) recent[i] = recent[i+1];
    recent[recent_count] = 0;
}

/* Forget also applies to tabs that happen to be open when the user
   clears history. Preserve Back and Forward in those live tabs only. */
static void recent_clear(void) {
    while (recent_count) recent_drop(recent_count-1);
    for (int i = 0; i < tab_count; i++) {
        hist_t *list = i == tab_index ? hist : tabs[i].entries;
        int n = i == tab_index ? hist_n : tabs[i].count;
        for (int j = 0; j < n; j++) list[j].recoverable = 0;
    }
}

static void recent_save(const browser_tab *tab) {
    int at = tab->at;
    const hist_t *list = tab->entries;
    if (!remember_visits || tab->priv || at < 0 || at >= tab->count ||
        !list[at].recoverable || w_starts_fold(list[at].text, "about:")) return;
    /* Never jump across a gap in recorded visits. */
    int first = at, end = at+1;
    while (first && list[first-1].recoverable) first--;
    while (end < tab->count && list[end].recoverable) end++;
    int bytes = sizeof(closed_tab);
    for (int i = first; i < end; i++) bytes += w_len(list[i].text)+1;
    closed_tab *copy = malloc(bytes);
    if (!copy) return;
    copy->count = end-first;
    copy->at = at-first;
    copy->zoom = tab->zoom;
    copy->bytes = bytes;
    char *dst = copy->urls;
    for (int i = first; i < end; i++) {
        int size = w_len(list[i].text)+1;
        memcpy(dst, list[i].text, size);
        dst += size;
        copy->pos[i-first] = list[i].scroll;
    }
    if (recent_count == TAB_MAX) recent_drop(0);
    recent[recent_count++] = copy;
}

static void recent_restore(browser_tab *tab) {
    closed_tab *copy = recent[recent_count-1];
    tab->count = copy->count;
    tab->at = copy->at;
    tab->zoom = copy->zoom;
    const char *src = copy->urls;
    for (int i = 0; i < copy->count; i++) {
        int size = w_len(src)+1;
        memcpy(tab->entries[i].text, src, size);
        tab->entries[i].scroll = copy->pos[i];
        tab->entries[i].recoverable = 1;
        src += size;
    }
    recent_drop(recent_count-1);
}

static void hs_forget(void) {
    if (private_tab) return;
    recent_clear();
    mkdir("/home");
    int fd = open(HISTORY, O_WRITE | O_CREATE | O_TRUNC);
    if (fd >= 0) close(fd);
    hs_len = 0;
    hs_text[0] = 0;
}

/* The pages, newest first, a day to a heading, each address once a day. */
static int show_history(int width) {
    static const char *const MONTHS[] = { "January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December" };
    static char out[HISTORY_MAX * 3 + 4096];
    static int seen_at[1024], seen_len[1024];
    int cap = (int)sizeof(out) - 512;
    hs_read();
    int w = 0, shown = 0;
    const char *head =
        "<html><head><title>history</title><style>"
        "body{padding:22px 30px;max-width:760px}"
        "h1{font-size:1.7em;color:#333;margin-bottom:0.5em}"
        "h2{font-size:1.15em;color:#444;margin-top:1.4em}"
        "li{margin:0.35em 0}small{color:#666}"
        "a.forget{display:inline-block;padding:5px 12px;background:#f3dede;color:#8a1f1f;text-decoration:none}"
        "</style></head><body><h1>history</h1>";
    for (const char *p = head; *p; p++) out[w++] = *p;
    char day[11] = "";
    int nseen = 0, open_list = 0;
    int e = hs_len;
    hs_line l;
    while (w < cap && hs_prev(&e, &l)) {
        const char *when = hs_text + l.when;
        int same_day = day[0] != 0;
        for (int i = 0; i < 10 && same_day; i++) same_day = when[i] == day[i];
        if (!same_day) {
            for (int i = 0; i < 10; i++) day[i] = when[i];
            day[10] = 0;
            nseen = 0;
            if (open_list) for (const char *p = "</ul>"; *p; p++) out[w++] = *p;
            int y = 0, m = 0, d = 0;
            for (int i = 0; i < 4; i++) y = y * 10 + (when[i] - '0');
            m = (when[5] - '0') * 10 + (when[6] - '0');
            d = (when[8] - '0') * 10 + (when[9] - '0');
            char h[48];
            int hn = 0;
            if (d >= 10) h[hn++] = (char)('0' + d / 10);
            h[hn++] = (char)('0' + d % 10);
            h[hn++] = ' ';
            for (const char *p = m >= 1 && m <= 12 ? MONTHS[m - 1] : "?"; *p; p++) h[hn++] = *p;
            h[hn++] = ' ';
            for (int i = 0; i < 4; i++) h[hn++] = when[i];
            h[hn] = 0;
            (void)y;
            for (const char *p = "<h2>"; *p; p++) out[w++] = *p;
            for (const char *p = h; *p; p++) out[w++] = *p;
            for (const char *p = "</h2><ul>"; *p; p++) out[w++] = *p;
            open_list = 1;
        }
        int dup = 0;
        for (int i = 0; i < nseen && !dup; i++) {
            if (seen_len[i] != l.alen) continue;
            int same = 1;
            for (int k = 0; k < l.alen && same; k++) same = hs_text[seen_at[i] + k] == hs_text[l.addr + k];
            dup = same;
        }
        if (dup) continue;
        if (nseen < 1024) { seen_at[nseen] = l.addr; seen_len[nseen] = l.alen; nseen++; }
        for (const char *p = "<li><a href=\""; *p; p++) out[w++] = *p;
        w = bm_put(out, w, cap, hs_text + l.addr, l.alen);
        out[w++] = '"';
        out[w++] = '>';
        if (l.tlen) w = bm_put(out, w, cap, hs_text + l.ttl, l.tlen);
        else w = bm_put(out, w, cap, hs_text + l.addr, l.alen);
        for (const char *p = "</a> <small>"; *p; p++) out[w++] = *p;
        w = bm_put(out, w, cap, when + 11, 5);
        out[w++] = ' ';
        w = bm_put(out, w, cap, hs_text + l.addr, l.alen);
        for (const char *p = "</small></li>"; *p; p++) out[w++] = *p;
        shown++;
    }
    if (open_list) for (const char *p = "</ul>"; *p; p++) out[w++] = *p;
    const char *tail = shown
        ? "<p><a class=\"forget\" href=\"about:history?forget\">forget all of it</a></p></body></html>"
        : "<p>nothing yet: the pages you visit are kept here</p></body></html>";
    for (const char *p = tail; *p; p++) out[w++] = *p;
    out[w] = 0;
    int fetched, skipped;
    build(out, w, width, 0, &fetched, &skipped);
    scroll = 0;
    return shown;
}

/* --- what the bar suggests --------------------------------------------------
 *
 * While an address is typed, the bookmarks and then the history, newest
 * first, whose address or title holds every word typed, each address once,
 * in a list under the bar: up and down choose, return goes, a click goes.
 * Read from the disk once each time the bar is given the keyboard. */
#define SUGGEST_MAX 6
static const char *switch_address(int i);
static int sg_tab[SUGGEST_MAX], sg_bookmark[SUGGEST_MAX];
static char sg_addr[SUGGEST_MAX][URL_TEXT];
static char sg_title[SUGGEST_MAX][100];
static int  sg_n, sg_at = -1, sg_read;
static char sg_for[URL_TEXT];
static int  sg_bar_x, sg_bar_w;          /* where the bar was last drawn */
#define SUGGEST_ROW 26

/* Whether a run of text holds a word, letters folded. */
static int sg_holds(const char *s, int n, const char *word, int wn) {
    for (int i = 0; i + wn <= n; i++) {
        int k = 0;
        while (k < wn) {
            char a = s[i + k], b = word[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            k++;
        }
        if (k == wn) return 1;
    }
    return 0;
}

static void sg_offer(const char *typed, const char *addr, int an, const char *ttl, int tn) {
    if (sg_n >= SUGGEST_MAX || an <= 0 || an >= URL_TEXT) return;
    for (int i = 0; i < sg_n; i++) {
        int k = 0;
        while (k < an && sg_addr[i][k] == addr[k]) k++;
        if (k == an && !sg_addr[i][an]) return;
    }
    for (const char *p = typed; *p; ) {
        while (*p == ' ') p++;
        const char *q = p;
        while (*q && *q != ' ') q++;
        if (q > p && !sg_holds(addr, an, p, (int)(q - p)) && !sg_holds(ttl, tn, p, (int)(q - p))) return;
        p = q;
    }
    for (int k = 0; k < an; k++) sg_addr[sg_n][k] = addr[k];
    sg_addr[sg_n][an] = 0;
    int k = 0;
    for (; k < tn && k < (int)sizeof(sg_title[0]) - 1; k++) sg_title[sg_n][k] = ttl[k];
    sg_title[sg_n][k] = 0;
    sg_tab[sg_n] = -1;
    sg_bookmark[sg_n] = 0;
    sg_n++;
}

static void suggest_find(const char *typed) {
    w_copy(sg_for, sizeof(sg_for), typed, sizeof(sg_for));
    sg_n = 0;
    sg_at = -1;
    for (int i = 0; i < tab_count && sg_n < SUGGEST_MAX; i++) {
        if (i == tab_index || tabs[i].priv != private_tab) continue;
        const char *url = switch_address(i);
        if (w_starts_fold(url, "about:")) continue;
        int before = sg_n;
        sg_offer(typed, url, w_len(url), tabs[i].name, w_len(tabs[i].name));
        if (sg_n > before) sg_tab[before] = i;
    }
    /* Neither read regular history nor print private matches to serial. */
    if (private_tab) return;
    if (!sg_read) { bm_read(); hs_read(); sg_read = 1; }
    for (int a = 0; a < bm_len && sg_n < SUGGEST_MAX; ) {
        int e = a;
        while (e < bm_len && bm_text[e] != '\n') e++;
        int t = a;
        while (t < e && bm_text[t] != '\t') t++;
        int before = sg_n;
        sg_offer(typed, bm_text + a, t - a, bm_text + (t < e ? t + 1 : e), t < e ? e - t - 1 : 0);
        if (sg_n > before) sg_bookmark[before] = 1;
        a = e + 1;
    }
    hs_line l;
    for (int e = hs_len; sg_n < SUGGEST_MAX && hs_prev(&e, &l); )
        sg_offer(typed, hs_text + l.addr, l.alen, hs_text + l.ttl, l.tlen);
    /* Said on the console, for anything driving the machine over its serial
       line (historycheck); not as "browser: ", which is a page that finished
       arriving to anything counting them (sitecheck took a suggestion for
       the next page). */
    if (sg_n && remember_visits && sg_tab[0]<0) {
        puts("browser bar: suggests ");
        putn(sg_n);
        for (int i = 0; i < sg_n; i++) { puts(i ? " | " : ": "); puts(sg_addr[i]); }
        putc('\n');
    }
}

static void suggest_clear(void) {
    sg_n = 0;
    sg_at = -1;
    sg_for[0] = 0;
    sg_read = 0;
}

static int suggest_switch(int row) {
    int i = sg_tab[row];
    if (i < 0 || i >= tab_count || tabs[i].priv != private_tab ||
        !w_same(switch_address(i), sg_addr[row])) return 0;
    tab_request = i;
    suggest_clear();
    return 1;
}

static int suggest_row_at(int mx, int my) {
    int y0 = TOOLBAR_H + 1;
    if (!sg_n || mx < sg_bar_x || mx >= sg_bar_x + sg_bar_w || my < y0 || my >= y0 + sg_n * SUGGEST_ROW) return -1;
    return (my - y0) / SUGGEST_ROW;
}

static void draw_suggestions(surface *s, const ui_theme *t) {
    int x = sg_bar_x, y = TOOLBAR_H, w = sg_bar_w, h = sg_n * SUGGEST_ROW + 2;
    rect(s, x, y, w, h, t->stroke);
    rect(s, x + 1, y + 1, w - 2, h - 2, t->well);
    int fh = face_h(UI_FACE_BODY);
    for (int i = 0; i < sg_n; i++) {
        int ry = y + 1 + i * SUGGEST_ROW;
        u32 fg = t->fg, dim = t->dim;
        if (i == sg_at) {
            rect(s, x + 1, ry, w - 2, SUGGEST_ROW, t->accent);
            fg = dim = t->accent_fg;
        }
        int tx = x + UI_PAD, ty = ry + (SUGGEST_ROW - fh) / 2;
        const char *name = sg_title[i][0] ? sg_title[i] : sg_addr[i];
        const char *kind = sg_tab[i] >= 0 ? "Switch tab" : sg_bookmark[i] ? "Bookmark" : "History";
        int badge = w > 390 || sg_tab[i] >= 0 ? 86 : 0;
        if (badge) face_draw_clip(s, tx, ty+1, tx, tx+badge-4, kind,
                                  dim, UI_FACE_SMALL);
        tx += badge;
        int half = (w+badge) / 2;
        face_draw_clip(s, tx, ty, tx, x + half - 8, name, fg, UI_FACE_BODY);
        face_draw_clip(s, x + half, ty, x + half, x + w - UI_PAD, sg_addr[i], dim, UI_FACE_BODY);
    }
}

/* How many of the pages visited last the start page lists, and did. */
#define START_RECENT 5
static int start_recent;

static void show_start(int width) {
    static const char head[] =
        "<html><head><title>start</title><style>"
        "body{padding:18px 24px;max-width:900px;color:#223154;background:#f2f5fd}"
        "h1{font-size:1.55em;margin:0 0 10px}h2{font-size:1.1em;margin:20px 0 10px}"
        "a{color:#3852ac}li{margin:8px 0}small{color:#465573}"
        ".intro{padding:20px;border-radius:18px;background:linear-gradient(115deg,#e6edff,#d6f4ef)}"
        ".private{background:linear-gradient(115deg,#eee6ff,#e0e9fd);color:#453382}"
        ".quick{display:grid;grid-template-columns:repeat(4,1fr);gap:10px}"
        ".quick a{display:block;text-decoration:none;background:white;padding:15px 10px;"
        "border-radius:12px;box-shadow:0 2px 6px #20325716;text-align:center;font-weight:bold}"
        ".quick a:hover{background:#e5edff}form{margin:10px 0}input{max-width:95%}"
        "@media(max-width:680px){.quick{grid-template-columns:repeat(2,1fr)}body{padding:12px}}"
        "@media(max-width:360px){.quick{grid-template-columns:1fr}}"
        "</style></head><body>";
    static const char search[] =
        "<form action='https://lite.duckduckgo.com/lite/' method='get'>"
        "<input type='text' name='q' size='34' placeholder='Search DuckDuckGo'> "
        "<input type='submit' value='Search'></form>"
        "<a href='about:settings'>Browser settings</a></div>"
        "<h2>Quick links</h2><div class='quick'>"
        "<a style='color:#b12e45' href='https://www.youtube.com/'>YouTube</a>"
        "<a style='color:#6843b4' href='https://www.twitch.tv/'>Twitch</a>"
        "<a style='color:#24686a' href='https://en.wikipedia.org/'>Wikipedia</a>"
        "<a style='color:#9c4d21' href='https://news.ycombinator.com/'>Hacker News</a></div>";
    static const char tail[] =
        "<p><small>Ctrl+L edits the address. Ctrl+T opens a tab. Ctrl+Shift+P opens a private tab. Ctrl+Shift+A searches open tabs.</small></p>"
        "</body></html>";
    /* Reserve space for the closing markup even if escaping a large
       bookmarks file fills the variable part of the page. */
    static char page_with[sizeof(head)+sizeof(search)+sizeof(tail)+1024+
                          BOOKMARKS_MAX*3+START_RECENT*(URL_TEXT*10+600)];
    const char *parts[] = {head, private_tab ?
        "<div class='intro private'><h1>Private tab</h1>"
        "Visits stay out of history. Bookmarks and saved files remain. Sites can still see your activity." :
        "<div class='intro'><h1>Start</h1><a href='about:history'>History</a> &nbsp; "
        "<a href='about:start?private' style='color:#554294'>New private tab</a>", search};
    int w = 0;
    for (int i = 0; i < 3; i++)
        for (const char *p = parts[i]; *p; p++) page_with[w++] = *p;
    bm_read();
    if (bm_len > 0) {
        const char *heading = "<h2>Bookmarks</h2><ul>";
        for (const char *p = heading; *p; p++) page_with[w++] = *p;
        int cap = (int)sizeof(page_with) - (int)sizeof(tail) - 256;
        for (int a = 0; a < bm_len && w < cap; ) {
            int e = a;
            while (e < bm_len && bm_text[e] != '\n') e++;
            int t = a;
            while (t < e && bm_text[t] != '\t') t++;
            const char *open_ = "<li><a href=\"";
            for (const char *p = open_; *p; p++) page_with[w++] = *p;
            w = bm_put(page_with, w, cap, bm_text + a, t - a);
            page_with[w++] = '"';
            page_with[w++] = '>';
            int has_name = t + 1 < e;
            w = has_name ? bm_put(page_with, w, cap, bm_text + t + 1, e - t - 1) : bm_put(page_with, w, cap, bm_text + a, t - a);
            const char *mid = "</a> <small>";
            for (const char *p = mid; *p; p++) page_with[w++] = *p;
            w = bm_put(page_with, w, cap, bm_text + a, t - a);
            const char *close_ = "</small></li>";
            for (const char *p = close_; *p; p++) page_with[w++] = *p;
            a = e + 1;
        }
        const char *after = "</ul><p><small>Ctrl+D adds or removes a bookmark.</small></p>";
        for (const char *p = after; *p; p++) page_with[w++] = *p;
    } else {
        const char *none = "<p><small>Press Ctrl+D on a page to bookmark it here.</small></p>";
        for (const char *p = none; *p; p++) page_with[w++] = *p;
    }
    start_recent = 0;
    hs_read();
    {
        int rcap = (int)sizeof(page_with) - (int)sizeof(tail) - 256;
        int seen_at[START_RECENT], seen_len[START_RECENT];
        hs_line l;
        for (int e = hs_len; start_recent < START_RECENT && w < rcap && hs_prev(&e, &l); ) {
            int dup = 0;
            for (int i = 0; i < start_recent && !dup; i++) {
                if (seen_len[i] != l.alen) continue;
                int same = 1;
                for (int k = 0; k < l.alen && same; k++) same = hs_text[seen_at[i] + k] == hs_text[l.addr + k];
                dup = same;
            }
            if (dup) continue;
            seen_at[start_recent] = l.addr;
            seen_len[start_recent] = l.alen;
            if (!start_recent) for (const char *p = "<h2>Recently visited</h2><ul>"; *p; p++) page_with[w++] = *p;
            for (const char *p = "<li><a href=\""; *p; p++) page_with[w++] = *p;
            w = bm_put(page_with, w, rcap, hs_text + l.addr, l.alen);
            page_with[w++] = '"';
            page_with[w++] = '>';
            w = l.tlen ? bm_put(page_with, w, rcap, hs_text + l.ttl, l.tlen)
                       : bm_put(page_with, w, rcap, hs_text + l.addr, l.alen);
            for (const char *p = "</a> <small>"; *p; p++) page_with[w++] = *p;
            w = bm_put(page_with, w, rcap, hs_text + l.addr, l.alen);
            for (const char *p = "</small></li>"; *p; p++) page_with[w++] = *p;
            start_recent++;
        }
        if (start_recent) {
            const char *after = "</ul><p><small><a href=\"about:history\">Show all history</a></small></p>";
            for (const char *p = after; *p; p++) page_with[w++] = *p;
        }
    }
    for (const char *p = tail; *p; p++) page_with[w++] = *p;
    page_with[w] = 0;
    int fetched, skipped;
    build(page_with, w, width, 0, &fetched, &skipped);
    scroll = 0;
}

/* What a page read another way (sites.h) is built from: YouTube's pages are
   a megabyte and a half of data around a few kilobytes of page, more than
   src holds, and they are the only pages that big worth reading whole, so
   the room for them is asked for only when one is fetched. */
#define SITE_SRC_MAX (4 * 1024 * 1024)

/* A page with a line of our own at the top, saying what was done to get it.
   Written into a buffer of its own, because the page is in src. */
static void build_noted(const char *note, const char *html, int len, int width,
                        int *fetched, int *skipped) {
    int nl = w_len(note);
    char *both = (char *)malloc((u64)(nl + len + 1));
    if (!both) {
        build(html, len, width, 1, fetched, skipped);
        return;
    }
    /* Just inside the page's body. Put in front of everything, it came before
       the page's <html>, and the reader put it in the head, which is never
       shown: the page was right and the line saying why was not there. */
    int at = 0;
    for (int i = 0; i + 5 < len; i++) {
        if (html[i] == '<' && w_lower(html[i + 1]) == 'b' && w_lower(html[i + 2]) == 'o'
            && w_lower(html[i + 3]) == 'd' && w_lower(html[i + 4]) == 'y'
            && (html[i + 5] == '>' || html[i + 5] == ' ' || html[i + 5] == '\t' || html[i + 5] == '\n')) {
            int k = i + 5;
            while (k < len && html[k] != '>') k++;
            if (k < len) at = k + 1;
            break;
        }
    }
    volatile char *d = both;
    for (int i = 0; i < at; i++) d[i] = html[i];
    for (int i = 0; i < nl; i++) d[at + i] = note[i];
    for (int i = at; i < len; i++) d[nl + i] = html[i];
    d[nl + len] = 0;
    build(both, nl + len, width, 1, fetched, skipped);
    free(both);
}

/* The site's own page instead of what sites.h reads out of it, for the
   next load only: YouTube's or Twitch's application, run as it is. */
TAB_STATE_BEGIN
static int site_readers_off;
static int youtube_reader;
static int reader_once, watch_click, watch_start;
TAB_STATE_END

/* The pictures, as many as have come and how many are still coming,
   between the halves load said. */
static void status_compose(void) {
    if (!pics_said) return;
    say(page_unhidden ? reveal_notice : "",status_head);
    int coming = 0;
    for (int k = 0; k < npic_wait; k++) if (pic_wait[k].bg < 0) coming++;
    char n[16];
    if (npics || coming) {
        number_into(n, npics);
        say_more(", ");
        say_more(n);
        say_more(npics == 1 ? " picture" : " pictures");
        if (coming) {
            number_into(n, coming);
            say_more(" (");
            say_more(n);
            say_more(" more coming)");
        }
        if (pics_skipped) say_more(" (more would not show)");
    } else if (pics_skipped) {
        say_more(", no picture on it would show");
    }
    say_more(status_tail);
}

static void tab_dispose_store(jstore *store) {
    while (store->n) jd_store_drop(store, store->n-1);
    if (store->items) free(store->items);
    *store = (jstore){0};
}

/* Regular and private tabs have separate jars and local storage. Leave
   the inactive profile untouched, including its suspended sessions. */
static void clear_site_data(void) {
    ck_forget_all();
    tab_dispose_store(&jd_stores[0]);
    tab_dispose_store(&jd_stores[1]);
    for (int i = 0; i < tab_count; i++)
        if (tabs[i].priv == private_tab) tab_dispose_store(&tabs[i].session);
}

/* Save only explicit preferences. A private group always starts with
   partitioning on, independently of a regular group's exceptions. */
#define WEB_PREFS "/home/webprefs.cfg"
static int spare_partition = 1;
static const char prefs_format[] = "history ?\npartition ?\ntabs ?\ntext ??\n";

static void prefs_load(void) {
    char buf[sizeof(prefs_format)];
    int digits[5], at = 0;
    int n = slurp(WEB_PREFS, buf, sizeof(buf));
    if (n != (int)sizeof(buf)-1) return;
    for (int i = 0; i < n; i++) {
        if (prefs_format[i] != '?') {
            if (buf[i] != prefs_format[i]) return;
        } else {
            if (buf[i] < '0' || buf[i] > (at < 3 ? '1' : '9')) return;
            digits[at++] = buf[i]-'0';
        }
    }
    int size = digits[3]*10 + digits[4];
    if (size < 10 || size > 28 || size%2) return;
    remember_visits = digits[0];
    ck_partitioned = digits[1];
    links_in_tabs = digits[2];
    root_px = default_px = size;
}

static int prefs_save(void) {
    if (private_tab) return 0;
    int values[] = {remember_visits, ck_partitioned, links_in_tabs, default_px/10, default_px%10};
    char buf[sizeof(prefs_format)], verify[sizeof(prefs_format)];
    int n = (int)sizeof(buf)-1, at = 0;
    for (int i = 0; i < n; i++)
        buf[i] = prefs_format[i] == '?' ? '0'+values[at++] : prefs_format[i];
    if (spit(WEB_PREFS, buf, n) != n || slurp(WEB_PREFS, verify, sizeof(verify)) != n) return 0;
    for (int i = 0; i < n; i++) if (buf[i] != verify[i]) return 0;
    return 1;
}

enum { DATA_IDLE, DATA_CONFIRM, DATA_CLEARED, PREF_SAVED, PREF_FAILED };
static int data_action;

static void browser_settings(int width) {
    char buf[4096];
    char size[] = {'0'+default_px/10, '0'+default_px%10, 0};
    int n = 0;
    const char *parts[] = {
        "<title>Browser settings</title><style>body{padding:24px;max-width:680px;background:#f3f5fc;color:#202941}"
        "div{padding:16px;margin:12px 0;background:white;border-radius:14px;box-shadow:0 3px 8px #13214418}"
        "a{color:#3454ae}h1{font-size:26px}</style><h1>Browser settings</h1>",
        "<div><b>", private_tab ? "Private tabs" : "Regular tabs",
        "</b> &nbsp; &middot; &nbsp; This window<p>",
        data_action == DATA_CONFIRM ?
            "Clear cookies, local storage and session storage for these tabs? This can sign you out and erase unsaved site data.</p>"
            "<a style='color:#ba3145' href='about:settings?confirm'>Clear now</a> &nbsp; "
            "<a style='color:#426ab2' href='about:settings?cancel'>Cancel</a>" :
        data_action == DATA_CLEARED ?
            "<span style='color:#167856'>Site data cleared.</span> History and bookmarks are unchanged.</p>" :
            "Remove cookies and website storage. History and bookmarks stay in place.</p>"
            "<a style='color:#5341b3' href='about:settings?clear'>Clear site data...</a>",
        "</div><div><b>Cross-site cookies</b> &nbsp; ",
        ck_partitioned ? "<a style='color:#236053' href='about:settings?cookies'>Protected</a>" :
                         "<a style='color:#a04b29' href='about:settings?cookies'>Shared</a>",
        "<p>Click to switch. Sharing can help embedded players sign in, but allows more tracking.</p>",
        private_tab ? "<b>Private history is always off.</b> Private cookie settings expire with the last private tab." :
                      "<b>History</b> &nbsp; ",
        private_tab ? "" : remember_visits ?
            "<a style='color:#3561ae' href='about:settings?visits'>Saving visits - pause</a>" :
            "<a style='color:#a34460' href='about:settings?visits'>Paused - resume</a>",
        private_tab ? "" : " &nbsp; <a href='about:history'>Manage history</a>",
        "</div><div>",
        private_tab ? "<b>Private links</b> open in this window. Settings here are temporary." :
            "<b>New tabs</b> &nbsp; Text size &nbsp; <a style='color:#493e93' href='about:settings?smaller'>Smaller</a> &nbsp; ",
        private_tab ? "" : size,
        private_tab ? "" : " px &nbsp; <a style='color:#2c6093' href='about:settings?larger'>Larger</a>"
            "<p>Middle-click or Ctrl+click links to open them in ",
        private_tab ? "" : links_in_tabs ? "<a style='color:#545ca4' href='about:settings?links'>background tabs</a>" :
                        "<a style='color:#147362' href='about:settings?links'>new windows</a>",
        private_tab ? "" : ".</p><a style='color:#4538a8' href='about:settings?save'>Save defaults</a> &nbsp; "
            "<a style='color:#756144' href='about:settings?reset'>Reset this window</a>",
        data_action == PREF_SAVED ? "<p style='color:#13714e'>Saved for new windows.</p>" :
        data_action == PREF_FAILED ? "<p style='color:#a32c44'>Could not save /home/webprefs.cfg.</p>" :
        private_tab ? "" : "<p>Save to use these preferences in future windows. Existing windows keep their settings.</p>",
        "</div><div><b>Tab shortcuts</b><p>Background tabs load when selected. "
        "Drag tabs to reorder. Right-click a tab or + for actions. Middle-click a tab to close it. "
        "Ctrl+T opens a tab. Ctrl+W closes it. Ctrl+Tab, Ctrl+Page Up and Ctrl+Page Down switch tabs. "
        "Ctrl+1 through Ctrl+8 select a tab. Ctrl+9 selects the last tab. "
        "Inactive tabs keep the page and form entries in memory. Playback pauses until you return.</p>"
        "<p>Right-click a link to open it in a tab. Ctrl+Shift+K duplicates a tab. "
        "Ctrl+Shift+T restores up to eight recently closed regular tabs, newest first, while history is on. "
        "Each tab keeps its own text zoom.</p>"
        "<p>Press F9 on an article for a simpler reading view. Press F9 again to return to your place.</p>"
        "<a href='about:settings?private'>New private tab</a> (Ctrl+Shift+P)"
        "<p>Private tabs share temporary cookies until the last private tab closes. "
        "Bookmarks and saved files remain. Sites and your network can still see visits.</p></div>"
        "<p>Press Ctrl+, to open Settings. Ctrl+0 uses your default text size.</p>"
    };
    for (int i = 0; i < (int)(sizeof(parts)/sizeof(parts[0])); i++)
        for (const char *p = parts[i]; *p && n < (int)sizeof(buf)-1; p++) buf[n++] = *p;
    buf[n] = 0;
    int fetched, skipped;
    build(buf, n, width, 0, &fetched, &skipped);
    scroll = 0;
    say("Browser settings", 0);
}

static void load(const char *address, int width, int keep_scroll) {
    memset(local_entry, 0, sizeof(local_entry));
    memset(entry_state, 0, sizeof(entry_state));
    if (hist_at >= 0) {
        local_entry[hist_at] = 1;
        entry_state[hist_at] = js_null();
    }
    int readers = !site_readers_off;
    int prefer_reader = reader_once, clicked = watch_click;
    reader_once = watch_click = watch_start = theater = 0;
    site_readers_off = 0;
    youtube_reader = 0;
    /* What was still coming for the last page is not this one's. */
    pic_wait_drop();
    /* Fetch scratch space has no lifetime across navigations. */
    if (scriptbuf) discard_pages(scriptbuf, SCRIPT_MAX);
    if (replybuf) discard_pages(replybuf, REPLY_MAX);
    if (cssbuf) discard_pages(cssbuf, CSS_MAX);
    ck_top[0] = 0;
    pics_said = 0;
    /* The browser's own pages are no site's: a link on one may go anywhere,
       a file on this machine included, and says nothing of where it came
       from. */
    if (w_starts_fold(address, "about:")) {
        url_parse("file:///", &here);
        web_referrer_from[0] = 0;
        web_files_ok = 0;
    }
    if (w_same_fold(address, OPTIONS_ADDRESS)) { browser_settings(width); return; }
    data_action = DATA_IDLE;
    if (w_starts_fold(address, HISTORY_ADDRESS)) {
        if (w_starts_fold(address, HISTORY_ADDRESS "?forget")) {
            hs_forget();
            set_address(HISTORY_ADDRESS);
        }
        int shown = show_history(width);
        char n[16];
        number_into(n, shown);
        say("history, kept on this machine: ", n);
        say_more(shown == 1 ? " page" : " pages");
        return;
    }
    if (w_same_fold(address, START_ADDRESS)) {
        show_start(width);
        char shown[16];
        number_into(shown, page.nlinks);
        say("the start page, which needs no network: ", shown);
        say_more(" links");
        int nb = bm_count();
        if (nb) {
            number_into(shown, nb);
            say_more(", ");
            say_more(shown);
            say_more(nb == 1 ? " bookmark" : " bookmarks");
        }
        if (start_recent) {
            number_into(shown, start_recent);
            say_more(", ");
            say_more(shown);
            say_more(" visited lately");
        }
        return;
    }

    url_t u;
    if (!url_parse(address, &u)) {
        show_message("Not an address", "That is not something this can go to.",
                     width);
        say("nothing to go to", 0);
        return;
    }

    /* A search asked of Google is asked where the answer comes as a page
       (sites.h). The address shown stays the one that was asked for. */
    static char words[URL_TEXT];
    int from_google = 0;
    if (!load_post && site_google_search(&u, words, (int)sizeof(words))) {
        char q[URL_TEXT], full[URL_TEXT];
        url_escape(words, q, (int)sizeof(q));
        int w = 0;
        for (const char *p = SEARCH_PREFIX; *p && w < (int)sizeof(full) - 1; p++) full[w++] = *p;
        for (const char *p = q; *p && w < (int)sizeof(full) - 1; p++) full[w++] = *p;
        full[w] = 0;
        if (url_parse(full, &u)) from_google = 1;
    }

    if (!load_post) {
        yt_watch_address(&u);
        if (yt_is_watch(&u) && !prefer_reader) {
            theater = readers || clicked;
            watch_start = clicked;
            readers = 0;
        }
    }
    url_copy(&here, &u);
    w_copy(ck_top, URL_HOST, here.host, URL_HOST);
    /* A file is read only for a page that is itself one (fetch.h). */
    web_files_ok = here.secure == URL_FILE;
    say("fetching ", address);

    /* Asked for from the page that sent the browser here, if one did; then
       everything the page asks for is asked from the page itself, under the
       default policy until it says another. */
    w_copy(web_referrer_from, sizeof(web_referrer_from), nav_from, sizeof(web_referrer_from));
    web_referrer_policy = nav_policy;
    web_referrer_for(&here, page_referrer, sizeof(page_referrer));
    nav_from[0] = 0;
    nav_policy = REF_STRICT_CROSS;

    /* Twitch sends no page worth fetching, only its application; what it
       would show comes from its API, and is written as a page here. */
    if (!load_post && readers && site_is_twitch(&here)) {
        say("asking Twitch who is live", 0);
        int n = site_twitch(&here, src, SRC_MAX);
        url_text(&here, web_referrer_from, sizeof(web_referrer_from));
        web_referrer_policy = REF_STRICT_CROSS;
        if (n > 0) {
            int fetched, skipped;
            build(src, n, width, 1, &fetched, &skipped);
            if (!keep_scroll) scroll = 0;
            say("read from Twitch's API; a live channel plays from its watch link", 0);
            return;
        }
        if (n < 0) {
            show_message(why_heading(n), why(n), width);
            say(why(n), 0);
            title[0] = 0;
            return;
        }
    }

    /* A YouTube page is fetched into room of its own (SITE_SRC_MAX), freed
       once it has been read. */
    char *into = src;
    int room = SRC_MAX;
    char *big = 0;
    if (!load_post && site_is_youtube(&here)) {
        big = (char *)malloc(SITE_SRC_MAX);
        if (big) { into = big; room = SITE_SRC_MAX; }
    }

    /* A form sent with POST is the one fetch that carries something, and
       it is spent once: going back to it afterwards asks again with GET
       rather than sending the form a second time. */
    int rc, started = ticks();
    if (load_post) {
        load_post = 0;
        rc = web_post(&here, post_body, into, room, &reply);
    } else {
        rc = web_get(&here, into, room, &reply);
    }
    int received = ticks();
    if (rc < 0) {
        if (big) free(big);
        web_referrer_from[0] = 0;
        /* A refused certificate has a reason worth reading, and it is the
           one kind of failure where the difference between "expired" and
           "for a different site" is the whole story. Anything that failed
           before the handshake has no such reason, and printing the empty
           one said "refused: no error" on a machine that had no address. */
        if (rc == WEB_ERR_TLS && reply.how[0]) {
            show_message(why_heading(rc), reply.how, width);
            say("refused: ", reply.how);
        } else {
            show_message(why_heading(rc), why(rc), width);
            say(why(rc), 0);
        }
        title[0] = 0;
        return;
    }

    /* Capture this before the response buffer is reused for the page.
       A verification interstitial has its own scripts and markup. Keep
       those intact and distinguish it from a missing or forbidden page. */
    jf_policy_from(reply.head,reply.hlen);
    char mitigation[32];
    int verifying=reply.head && wh_header(reply.head,reply.hlen,"cf-mitigated",
                                          mitigation,sizeof(mitigation)) &&
                  w_same_fold(mitigation,"challenge");
    /* From here on the page is the one asking, under the policy it gave
       if it gave one. */
    w_copy(ck_top, URL_HOST, here.host, URL_HOST);
    url_text(&here, web_referrer_from, sizeof(web_referrer_from));
    web_referrer_policy = REF_STRICT_CROSS;
    {
        int pol = web_policy_of(reply.refpol);
        if (pol >= 0) web_referrer_policy = pol;
    }

    if (here.secure != URL_FILE && (rc == 301 || rc == 302 || rc == 303 || rc == 307 || rc == 308
        || reply.len == 0)) {
        int redirect = rc >= 300 && rc < 400;
        const char *heading = redirect ? "Redirect stopped" : "Empty response";
        show_message(heading, redirect
            ? "The address repeated or the site sent too many redirects. Go back or try the site's home page."
            : "The server returned no page content. Use Reload to try again or go back.", width);
        say(heading, 0);
        w_copy(title, sizeof(title), heading, sizeof(title));
        if (big) free(big);
        return;
    }
    int kind = rc < 400 ? body_kind(&reply) : BODY_PAGE;
    if (kind == BODY_FILE) {
        char name[96], path[160], n[16];
        download_name(&reply, &here, name, (int)sizeof(name));
        int got = reply.cut ? -3 : reply.truncated ? save_download_rest(&here, &reply, name, path, (int)sizeof(path))
                                                   : save_download(reply.body, reply.len, name, path, (int)sizeof(path));
        if (got == DOWNLOAD_NO_NAME) {
            show_message("Not saved", "All 99 names are taken. Rename a copy in " DOWNLOADS " and try again.", width);
            say("not saved, no free name: ", name);
        } else if (got == -2 || got == -3) {
            show_message("Not saved", got == -2
                         ? "It is more than this can hold at once (8 megabytes), and the server will not send it in "
                           "parts."
                         : "The server stopped before the end of it, and only part of it would be saved.", width);
            say(got == -2 ? "not saved, not sent in parts: " : "not saved, it stopped short: ", name);
        } else {
            if (got < 0) {
                show_message("Not saved", "It could not be written to " DOWNLOADS ": the disk is full, or "
                             "there is no disk.", width);
                say("not saved: ", name);
            } else {
                number_into(n, got);
                static char said[320];
                int w = 0;
                for (const char *p = path; *p && w < 200; p++) said[w++] = *p;
                for (const char *p = ", "; *p; p++) said[w++] = *p;
                for (const char *p = n; *p; p++) said[w++] = *p;
                for (const char *p = " bytes, read back the same"; *p; p++) said[w++] = *p;
                said[w] = 0;
                show_message("Saved", said, width);
                say("saved ", said);
                /* Said on the desktop too: the page that says so is gone as
                   soon as anything else is opened. */
                static char told[160];
                int k = 0;
                for (const char *p = "saved "; *p; p++) told[k++] = *p;
                for (const char *p = name; *p && k < 80; p++) told[k++] = *p;
                for (const char *p = " in " DOWNLOADS; *p; p++) told[k++] = *p;
                told[k] = 0;
                desktop_notice(told);
            }
        }
        w_copy(title, sizeof(title), name, sizeof(title));
        if (big) free(big);
        big = 0;
        return;
    }
    if (kind == BODY_PICTURE || kind == BODY_VIDEO || kind == BODY_AUDIO) {
        /* On a page of its own, asked for again by the page's own picture
           or video; the address escaped for the attribute it goes in. */
        int w = 0;
        const char *base_name = here.path;
        for (const char *p = here.path; *p && *p != '?'; p++) if (*p == '/') base_name = p + 1;
        for (const char *p = "<title>"; *p; p++) src[w++] = *p;
        for (const char *p = base_name; *p && *p != '?' && *p != '#' && w < 300; p++)
            src[w++] = *p == '<' || *p == '&' ? '_' : *p;
        for (const char *p = "</title>"; *p; p++) src[w++] = *p;
        const char *open_ = kind == BODY_PICTURE
            ? "<style>body{margin:0;background:#202124}img{display:block;margin:0 auto;max-width:100%}</style><img src=\""
            : kind == BODY_AUDIO ? "<style>body{background:#192332;color:#edf3fc;padding:32px}</style>"
              "<h1>Audio</h1><p>Use the controls below. Ctrl+K pauses or resumes. Ctrl+M mutes.</p>"
              "<audio controls autoplay src=\""
            : "<style>body{margin:0;background:#000}video{display:block;width:100%}</style><video controls autoplay src=\"";
        for (const char *p = open_; *p && w < SRC_MAX - 64; p++) src[w++] = *p;
        for (const char *p = address; *p && w < SRC_MAX - 64; p++) {
            if (*p == '"') { src[w++] = '%'; src[w++] = '2'; src[w++] = '2'; }
            else if (*p == '<') { src[w++] = '%'; src[w++] = '3'; src[w++] = 'C'; }
            else if (*p == '&') { for (const char *q = "&amp;"; *q; q++) src[w++] = *q; }
            else src[w++] = *p;
        }
        const char *end = kind == BODY_PICTURE ? "\" alt=\"\">" : kind == BODY_AUDIO ? "\"></audio>" : "\"></video>";
        for (const char *p = end; *p; p++) src[w++] = *p;
        src[w] = 0;
        int f2, s2;
        build(src, w, width, 1, &f2, &s2);
        if (!keep_scroll) scroll = 0;
        say(kind == BODY_PICTURE ? "a picture: " : kind == BODY_AUDIO ? "audio: " : "a video: ", reply.ctype);
        if (big) free(big);
        big = 0;
        return;
    }

    int plain = w_starts_fold(reply.ctype, "text/plain")
             || w_starts_fold(reply.ctype, "application/json");

    int fetched = 0, skipped = 0;
    int read_site = 0;
    if (plain) {
        show_plain(reply.body, reply.len, width);
        w_copy(title, sizeof(title), here.path, sizeof(title));
    } else if (big && readers && rc < 400
               && (read_site = site_youtube(&here, reply.body, reply.len, src, SRC_MAX)) > 0) {
        /* A video's comments are a second question, asked with the token the
           page carries for them, while the page is still in hand; and a
           channel whose page listed none of its videos has them in its feed. */
        static char extra[64 * 1024];
        /* Signed-out home pages often contain no suggestions. Show a
           labelled, non-personalized shelf using actual search results. */
        if (yt_empty_home) {
            url_t explore;
            response_t results;
            if (url_parse("https://www.youtube.com/results?search_query=nature+documentaries", &explore)
                && web_get(&explore, big, SITE_SRC_MAX, &results) == 200) {
                site_page cards = { extra, 0, sizeof(extra) };
                sp_raw(&cards, "<h2>Explore nature documentaries</h2><div class=\"feed\">");
                if (yt_videos(&cards, results.body, results.len, 12, 0)) {
                    sp_raw(&cards, "</div>");
                    int at = yt_empty_home;
                    if (at < read_site) {
                        site_page tail = { src, at, SRC_MAX };
                        sp_raw(&tail, extra);
                        sp_raw(&tail, "<p class=\"foot\">YouTube search results for nature documentaries. "
                            "No personal recommendations were returned.</p></body></html>\n");
                        read_site = tail.n;
                    }
                }
            }
        }
        if (w_starts_fold(here.path, "/watch")) {
            int cn = site_youtube_comments(reply.body, reply.len, extra, (int)sizeof(extra));
            if (cn > 0) read_site = site_append(src, read_site, SRC_MAX, extra, cn);
        } else if (site_youtube_feed_for[0]) {
            int fn = site_youtube_feed(site_youtube_feed_for, extra, (int)sizeof(extra));
            if (fn > 0) read_site = site_append(src, read_site, SRC_MAX, extra, fn);
        }
        youtube_reader = 1;
        build(src, read_site, width, 1, &fetched, &skipped);
    } else if (from_google) {
        build_noted("<p style=\"background:#fff4d6;padding:6px 10px\">Google shows its results "
                    "only to its own script, which this browser cannot run, so these are "
                    "DuckDuckGo's for the same words.</p>",
                    reply.body, reply.len, width, &fetched, &skipped);
    } else {
        build_document(reply.body, reply.len, width, 1, &fetched, &skipped, started, received);
    }
    if (big) free(big);
    big = 0;

    if (!keep_scroll) scroll = 0;

    char shown[16];
    number_into(shown, page.nlinks);

    if (verifying) say("This site requires browser verification. Zelr may not support this check.",0);
    else if (rc >= 400) {
        char code[16];
        number_into(code,rc);
        say("HTTP ",code);
        say_more(rc==401 ? " - Sign in to access this page" :
                 rc==403 ? " - Access denied by the site" :
                 rc==404 ? " - Page not found" :
                 rc==410 ? " - This page has been removed" :
                 rc==429 ? " - Too many requests. Try again later" :
                 rc>=500 ? " - Server error. Try again later" : " - Request rejected");
    }
    else if (read_site > 0)
        say("read from the data in YouTube's page", 0);
    /* Three different things, said differently: which one it was decides
       what could be done about it, and one sentence for all three told
       nobody anything -- including the person writing this, who spent an
       afternoon working out which limit a page had reached. */
    else if (reply.truncated)
        say("shown as far as it fits: more page arrived than this can hold", 0);
    else if (reply.cut)
        say("shown as far as it came: the server stopped before the end of the page", 0);
    else if (doc.overflowed)
        say("shown as far as it fits: more markup than this can hold", 0);
    else if (page.overflowed)
        say("shown as far as it fits: more on the page than this can lay out", 0);
    else say(shown, page.nlinks == 1 ? " link on this page"
                                     : " links on this page");

    if (fetched) {
        char n[16];
        number_into(n, fetched);
        say_more(", ");
        say_more(n);
        say_more(fetched == 1 ? " style sheet" : " style sheets");
    }
    if (skipped) say_more(" (more were not read)");
    if (from_google) say_more(", DuckDuckGo's answer to a Google search");

    /* The pictures are said in between, as they come (status_compose). */
    w_copy(status_head, sizeof(status_head), status, sizeof(status_head));
    status[0] = 0;

    /* And what the page's own scripts did. A script that threw is worth
       saying out loud: the page will look like the one it was before it
       ran, and without this there is nothing to tell the two apart. */
    if (script_err[0]) {
        say_more(", a script stopped: ");
        say_more(script_err);
    } else if (scripts_ran) {
        char n[16];
        number_into(n, scripts_ran);
        say_more(", ");
        say_more(n);
        say_more(scripts_ran == 1 ? " script ran" : " scripts ran");

        /* Which of them were files of their own, because a page whose work
           is in one file it links to and which runs without it is not the
           page -- the same argument as for a style sheet, and the same
           silence to avoid. */
        if (jsdom_outside()) {
            number_into(n, jsdom_outside());
            say_more(" (");
            say_more(n);
            say_more(jsdom_outside() == 1 ? " from a file)" : " from files)");
        }
        if (jsdom_outside_failed()) say_more(", one would not come");
    }

    /* And whether it asked to be somewhere else. */
    if (rc >= 200 && rc < 400 && refreshes < REFRESH_MAX) {
        char where[URL_TEXT];
        if (meta_refresh(where, sizeof(where))) {
            url_t next;
            if (url_join(&base, where, &next)) {
                char text_of[URL_TEXT];
                url_text(&next, text_of, sizeof(text_of));
                char now[URL_TEXT];
                url_text(&here, now, sizeof(now));
                if (!w_same(text_of, now)) {
                    refreshes++;
                    go_is_refresh = 1;
                    w_copy(go_to, sizeof(go_to), text_of, sizeof(go_to));
                    go_is_post = 0;
                    post_body[0] = 0;
                    want_go = 1;
                    say_more(", following the page's own redirect");
                }
            }
        }
    }

    /* Whether anybody in between could have read it, said either way.
       Marking only the encrypted case trains people to read a missing mark
       as nothing in particular, and the case worth noticing is the other
       one. */
    say_more(reply.secure ? ", encrypted" : ", NOT encrypted");
    w_copy(status_tail, sizeof(status_tail), status, sizeof(status_tail));
    pics_said = 1;
    status_compose();
}

static void push_history(const char *address) {
    if (hist_at >= 0 && hist_at < hist_n) hist[hist_at].scroll = scroll;
    /* A new branch drops Forward before deciding whether Back is full. */
    hist_n = hist_at + 1;
    if (hist_n >= HIST_MAX) {
        for (int i = 1; i < HIST_MAX; i++) {
            for (int k = 0; k < URL_TEXT; k++)
                hist[i - 1].text[k] = hist[i].text[k];
            hist[i - 1].scroll = hist[i].scroll;
            hist[i - 1].recoverable = hist[i].recoverable;
            local_entry[i - 1] = local_entry[i];
            entry_state[i - 1] = entry_state[i];
        }
        hist_n--;
        if (hist_at > 0) hist_at--;
    }
    hist_at++;
    for (int i = hist_at; i < HIST_MAX; i++) {
        local_entry[i] = 0;
        entry_state[i] = js_undef();
    }
    w_copy(hist[hist_at].text, URL_TEXT, address, URL_TEXT);
    hist[hist_at].scroll = 0;
    hist[hist_at].recoverable = remember_visits && !private_tab;
    hist_n = hist_at + 1;
}

/* --- drawing -------------------------------------------------------------- */

/* The same blitter as draw.h's, against the browser's own larger set of
   faces. Written out rather than shared because draw.h's table is the one
   every other program carries and this one is thirty three faces. */
static void tface_draw_sp(surface *s, int x, int y, const char *str, u32 fg, int which, int spacing);
static void tface_draw(surface *s, int x, int y, const char *str, u32 fg,
                       int which) {
    tface_draw_sp(s, x, y, str, fg, which, 0);
}

/* Separable running sums keep a wide blur linear in the mask size.
   Only one glyph of scratch space is needed, independent of page width.
   A second pass gives the soft shoulder of a text shadow. */
static void glyph_blur(u8 *mask, int w, int h, int r) {
    u8 line[96];
    for (int pass = 0; pass < 4; pass++) {
        int step = pass & 1 ? w : 1, rows = pass & 1 ? w : h, cols = pass & 1 ? h : w;
        for (int j = 0; j < rows; j++) {
            u8 *p = mask + j*(pass & 1 ? 1 : w);
            int sum = 0;
            for (int i = 0; i < cols; i++) line[i] = p[i*step];
            for (int i = -r; i < cols; i++) {
                if (i+r < cols) sum += line[i+r];
                if (i > r) sum -= line[i-r-1];
                if (i >= 0) p[i*step] = (u8)((sum+r)/(2*r+1));
            }
        }
    }
}

/* Enlarge only visible glyphs. Interpolate coverage between neighbouring
   sample centres and retain a single scratch tile instead of another font. */
static int glyph_sample(int i,int src,int dst) {
    int pos=((2*i+1)*src*128)/dst-128;
    return pos<0 ? 0 : pos>(src-1)*256 ? (src-1)*256 : pos;
}

static void glyph_enlarge(const u8 **pixels,const u32 **colours,int w,int h,int dw,int dh) {
    static u8 mask[160*160];
    static u32 ink[160*160];
    int xs[160];
    for (int i=0;i<dw;i++) xs[i]=glyph_sample(i,w,dw);
    for (int j=0;j<dh;j++) {
        int y=glyph_sample(j,h,dh), y0=y>>8, y1=y0+1<h ? y0+1 : y0, v=y&255;
        const u8 *a=*pixels+y0*w, *b=*pixels+y1*w;
        for (int i=0;i<dw;i++) {
            int x=xs[i], x0=x>>8, x1=x0+1<w ? x0+1 : x0, u=x&255;
            int top=a[x0]*(256-u)+a[x1]*u, bottom=b[x0]*(256-u)+b[x1]*u;
            mask[j*dw+i]=(top*(256-v)+bottom*v+32768)>>16;
            if (*colours) ink[j*dw+i]=(*colours)[((y+128)>>8)*w+((x+128)>>8)];
        }
    }
    *pixels=mask;
    if (*colours) *colours=ink;
}

static void glyph_run(surface *s, int x, int y, const char *str, u32 rgba, int which, int spacing,
                      int blur, const litem *gradient_text, int italic, int shadow) {
    const lbg *gradient = gradient_text ? &page.bgs[gradient_text->bgi] : 0;
    gradient_box box;
    int left = x;
    if (gradient) box = gradient_geometry(gradient, gradient_text->w, gradient_text->h);
    int alpha = rgba >> 24;
    if (!alpha) return;
    u32 fg = rgba & 0xffffff;
    const face_t *f = tface_of(which);
    int height=tface_h(which);
    int baseline = y + (height * 4) / 5;
    int r = blur > 18 ? 6 : (blur+2)/3;
    int length = w_len(str);
    for (int at = 0; at < length;) {
        unsigned cp;
        at += wt_next(str+at,length-at,&cp);
        const u8 *px;
        const u32 *colours=0;
        const face_glyph *g = wt_glyph_colour(f,cp,&px,shadow ? 0 : &colours);
        int gx = x+g->left, gy = baseline-g->top;
        int gw = g->w, gh = g->h;
        if (height!=f->size) {
            gx=x+tface_scale(g->left,height,f->size);
            gy=baseline-tface_scale(g->top,height,f->size);
            gw=tface_scale(gw,height,f->size);
            gh=tface_scale(gh,height,f->size);
            x+=tface_scale(g->advance,height,f->size)+spacing;
        } else x+=g->advance+spacing;
        if (!gw || !gh || gx+gw+2*r <= 0 || gx-2*r >= s->w || gy+gh+2*r <= 0 || gy-2*r >= s->h) continue;
        if (height!=f->size) {
            if (gw>160 || gh>160) continue;
            glyph_enlarge(&px,&colours,g->w,g->h,gw,gh);
        }
        if (r && !colours && gw+4*r <= 96 && gh+4*r <= 96) {
            static u8 mask[96*96];
            int stride = gw+4*r;
            memset(mask, 0, stride*(gh+4*r));
            for (int j = 0; j < gh; j++)
                memcpy(mask+(j+2*r)*stride+2*r, px+j*gw, gw);
            px = mask;
            gx -= 2*r; gy -= 2*r;
            gw = stride; gh += 4*r;
            glyph_blur(mask, gw, gh, r);
        }
        for (int j = 0; j < gh; j++) {
            int sy = gy+j;
            if (sy < 0 || sy >= s->h) continue;
            int shift = italic && !colours ? (baseline-sy+2)/5 : 0;
            for (int i = 0; i < gw; i++) {
                int a = px[j*gw+i], sx = gx+i+shift;
                if (!a || sx < 0 || sx >= s->w) continue;
                if (alpha != 255) a = (a*alpha+127)/255;
                u32 *slot = &s->px[(u32)sy*s->w+sx];
                u32 ink = colours ? colours[j*gw+i] :
                          gradient ? gradient_pixel(&box, gradient, sx-left, sy-y, *slot) : fg;
                *slot = a == 255 ? ink : mix(*slot, ink, a);
            }
        }
    }
}

static void tface_draw_sp(surface *s, int x, int y, const char *str, u32 fg, int which, int spacing) {
    glyph_run(s, x, y, str, fg | 0xff000000u, which, spacing, 0, 0, 0, 0);
}

/* Fit by whole glyphs. The desktop status bar and its metrics are
   shared with applications whose chrome only needs the ASCII face. */
static int web_label(surface *s, const char *text, int x, int y, int room, u32 ink, int right) {
    int face = face_pick(15,0,0), len = w_len(text), used = 0, end = 0;
    int full = tface_wn(text,len,face);
    char fit[256];
    int dots = full > room || len >= (int)sizeof(fit) ? tface_w("...",face) : 0;
    while (end < len) {
        unsigned cp;
        int step = wt_next(text+end,len-end,&cp), advance = tface_advance(face,cp);
        if (used+advance+dots > room || end+step > (int)sizeof(fit)-1-(dots ? 3 : 0)) break;
        for (int i=0;i<step;i++) { fit[end] = text[end]; end++; }
        used += advance;
    }
    if (dots && dots <= room) { fit[end++]='.'; fit[end++]='.'; fit[end++]='.'; used += dots; }
    fit[end] = 0;
    if (s) tface_draw(s,right ? x-used : x,y,fit,ink,face);
    return used;
}

static void browser_status(surface *s, const ui_theme *theme, int w, int h, const char *left) {
    if (!*title) { ui_statusbar(s,theme,w,h,left,"zelr"); return; }
    int room = w-44, max = theme->modern ? room - face_w(left,UI_FACE_BODY) : UI_STATUS_RIGHT_W;
    if (theme->modern && max < room/3) max = room/3;
    int width = web_label(0,title,0,0,max,0,0);
    char shortened[512];
    if (theme->modern && face_w(left,UI_FACE_BODY) > room-width) {
        ui_fit_text(left,room-width,UI_FACE_BODY,shortened,sizeof(shortened));
        left = shortened;
    }
    ui_statusbar(s,theme,w,h,left,"");
    web_label(s,title,w-(theme->modern ? 10 : 6),h-UI_ROW+(UI_ROW-15)/2,
              max,theme->modern ? theme->dim : theme->fg,1);
}

/* Run the normal cascade and layout engine at the child viewport size.
   Child nodes and link indices belong only to the child document. */
typedef struct { u16 left,top,right,bottom,node; } frame_hit;
typedef struct {
    int w,h,revision,nhit,scroll_y,rows;
    frame_hit hit[512];
    u32 px[];
} frame_raster;
typedef struct {
    csheet rules;
    cindex idx;
    /* Each source element may add two pseudo-elements with text.
       Only the pages actually used are committed in this mapping. */
    cinline inline_rules[DOM_NODES];
    ldoc boxes;
} frame_work;

/* Read final positions, after the child layout has moved items for
   alignment and wrapping. Use the union of text runs only for inline
   elements with no block box. Never clip a measurement to the viewport. */
static void frame_measure(jframe *f,const litem *items,int count,int w,int h) {
    const ddoc *d=f->tree;
    if (d->count<1 || d->count>8192) return;
    if (f->slot<0 && !d->target) {
        int i=0;
        while (i<count && items[i].kind!=LK_FIELD) i++;
        if (i==count) return;
    }
    jf_box *boxes=malloc((u64)d->count*sizeof(*boxes));
    if (!boxes) return;
    memset(boxes,0,(u64)d->count*sizeof(*boxes));
    for (int i=0;i<count;i++) {
        const litem *it=items+i;
        int n=it->node;
        if (n<0 || n>=d->count || it->w<0 || it->h<0) continue;
        jf_box *b=boxes+n;
        if (it->kind==LK_BOX || it->kind==LK_EDGE || it->kind==LK_FIELD || it->kind==LK_IMAGE) {
            if (b->kind==2) continue;
            b->kind=2;
            if (it->kind==LK_FIELD) b->face=it->face;
            b->x=it->x; b->y=it->y; b->w=it->w; b->h=it->h;
            if (it->kind==LK_BOX || it->kind==LK_EDGE) {
                /* Inline backgrounds have no block padding record. */
                if (it->at!=-1) {
                    b->pt=it->pad_t; b->pr=it->pad_r; b->pb=it->pad_b; b->pl=it->pad_l;
                }
                b->bt=it->bt; b->br=it->br; b->bb=it->bb; b->bl=it->bl;
            }
        } else if (it->kind==LK_TEXT) {
            if (d->nodes[n].kind==DN_TEXT) n=d->nodes[n].parent;
            for (int depth=0;n>=0 && depth<32;n=d->nodes[n].parent,depth++) {
                b=boxes+n;
                if (b->kind==2) break;
                if (!b->kind) {
                    b->kind=1; b->x=it->x; b->y=it->y; b->w=it->w; b->h=it->h;
                } else {
                    int r=b->x+b->w, bot=b->y+b->h;
                    if (it->x<b->x) b->x=it->x;
                    if (it->y<b->y) b->y=it->y;
                    if (it->x+it->w>r) r=it->x+it->w;
                    if (it->y+it->h>bot) bot=it->y+it->h;
                    b->w=r-b->x; b->h=bot-b->y;
                }
            }
        }
    }
    jf_measured(f,boxes,d->count,w,h);
}

/* Like the top-level page, child documents scroll their display lists.
   Copy just the populated prefixes into one bounded allocation for a long
   child. Short pages retain only their pixels and visible hit targets. */
typedef struct {
    litem *items;
    lsticky *sticky;
    lbg *bgs;
    int *order;
    const char *text;
    int nitems,nsticky,nbgs,height;
    u32 canvas;
} frame_scene;

static frame_scene *frame_keep_scene(frame_scene *v,int used) {
    u64 items=sizeof(litem)*v->nitems, sticky=sizeof(lsticky)*v->nsticky;
    u64 bg=sizeof(lbg)*v->nbgs, order=v->order ? sizeof(int)*v->nitems : 0;
    u64 bytes=sizeof(*v)+items+sticky+bg+order+used;
    if (bytes>1024*1024) return 0;
    frame_scene *s=malloc(bytes);
    if (!s) return 0;
    *s=*v;
    u8 *p=(u8 *)(s+1);
    s->items=(litem *)p;
    memcpy(p,v->items,items); p+=items;
    s->sticky=(lsticky *)p;
    memcpy(p,v->sticky,sticky); p+=sticky;
    s->bgs=(lbg *)p;
    memcpy(p,v->bgs,bg); p+=bg;
    if (order) {
        s->order=(int *)p;
        memcpy(p,v->order,order); p+=order;
    }
    s->text=(char *)p;
    memcpy(p,v->text,used);
    return s;
}

static void web_border(surface *s, int x, int y, int w, int h, int r, int t, u32 color);

/* Use the child's own gradient table. Image indices belong to other
   resource pools and must never refer back into the embedding page. */
static void frame_box(surface *s,const frame_scene *v,const litem *it,int y) {
    int x=it->x,w=it->w,h=it->h;
    const lbg *g=it->bgi>=0 && it->bgi<v->nbgs ? v->bgs+it->bgi : 0;
    if (it->has_bg && !(g && g->mask)) {
        if (it->bgt) see_through_rect(s,x,y,w,h,it->radius,it->bg,it->bgt);
        else if (it->radius) round_rect(s,x,y,w,h,it->radius,it->bg);
        else rect(s,x,y,w,h,it->bg);
    }
    if (g && g->nstops && !g->mask) draw_gradient(s,it,g,x,y,0,0,s->w,s->h);
    if (it->radius && it->bt && it->bt==it->bb && it->bt==it->bl && it->bt==it->br) {
        web_border(s,x,y,w,h,it->radius,it->bt,it->border);
        return;
    }
    if (it->bt) rect(s,x,y,w,it->bt,it->border);
    if (it->bb) rect(s,x,y+h-it->bb,w,it->bb,it->border);
    if (it->bl) rect(s,x,y,it->bl,h,it->border);
    if (it->br) rect(s,x+w-it->br,y,it->br,h,it->border);
}

static void frame_notice(surface *s,int x,int y,int w,int h,int status);

/* Reserve the CSS box without looking up a child index in the parent
   frame registry. No network requests are made at this depth. */
static int frame_nested_available(int node) {
    (void)node;
    return 1;
}

static void web_draw_image(surface *s,const litem *it,const picture *p,const u8 *alpha,
                           int nw,int nh,int x,int sy,int ox,int oy,int vw,int vh,int *blur_budget);

static void frame_image(surface *s,const jframe *f,const litem *it,int y,int *blur,int *vectors) {
    if (it->w<=0 || it->h<=0) return;
    if (f->tree->nodes[it->node].tag==T_SVG) {
        /* Use only this child's tree, never the parent's drawing cache. */
        if (*vectors<=0 || it->w>768 || it->h>768) return;
        (*vectors)--;
        picture p={0};
        u8 *alpha=0;
        if (svg_render_tree_alpha(f->tree,it->node,it->w,it->h,&p,0,it->color,&alpha)==SVG_OK && p.rgb)
            web_draw_image(s,it,&p,alpha,p.w,p.h,it->x,y,0,0,s->w,s->h,blur);
        picture_free(&p);
        free(alpha);
        return;
    }
    const jf_picture *img=jf_picture_of(f,it->node);
    if (!img || !img->rgb) return;
    picture p={.w=img->w,.h=img->h,.rgb=img->rgb};
    web_draw_image(s,it,&p,img->alpha,img->natural_w,img->natural_h,it->x,y,0,0,s->w,s->h,blur);
}

/* Document-independent control drawing. The caller supplies the
   document that owns the node and a surface clipped to its viewport. */
static u32 field_plate(surface *s,const ddoc *d,const litem *it,int ck,int x,int sy,int focused) {
    u32 edge = focused ? 0x3B6FD6 : 0xA9A9A9;
    int w = it->w, h = it->h;

    /* A page that styles its fields gets the fields it styled.
       Without a colour of its own a text box is paper and a button
       is the colour of a button. */
    u32 inside = it->has_bg ? it->bg
               : (ck == CTL_BUTTON ? 0xE6E6EA : 0xFFFFFF);

    if (ck==CTL_CHECK || ck==CTL_RADIO) {
        int side=w<h?w:h;
        if (side<=0) return inside;
        if (side>96) side=96;
        int left=x+(w-side)/2, top=sy+(h-side)/2;
        int radio=ck==CTL_RADIO, rad=radio ? side/2 : side/5;
        int checked=dom_checked(d,it->node), disabled=dom_attr(d,it->node,"disabled")!=0;
        u32 accent=disabled ? 0x929dab : 0x2868cd;
        int stroke=side>=18 ? 2 : 1;
        if (focused && !disabled)
            ui_round(s,left-2,top-2,side+4,side+4,rad+2,0x9ec6fa,255);
        ui_round(s,left,top,side,side,rad,checked ? accent : edge,255);
        if (radio || !checked) {
            int core=side-2*stroke;
            ui_round(s,left+stroke,top+stroke,core,core,rad-stroke,
                     disabled ? 0xe8edf3 : inside,255);
            if (checked) {
                int dot=side/2, p=(side-dot)/2;
                ui_round(s,left+p,top+p,dot,dot,dot/2,accent,255);
            }
        } else if (side>=6) {
            int thick=side/9+1;
            for (int j=0;j<thick;j++) {
                int y=top+j-thick/2;
                line(s,left+side/5,y+side/2,left+side*2/5,y+side*7/10,0xffffff);
                line(s,left+side*2/5,y+side*7/10,left+side*4/5,y+side*3/10,0xffffff);
            }
        }
        return inside;
    }

    /* Rounded when the page asked for it, which the search box on
       every site written this decade does. A field drawn square on
       a page that rounded it does not look like a slightly wrong
       field, it looks like a different era. */
    int rad = it->radius;
    if (rad * 2 > h) rad = h / 2;
    if (rad > 0) {
        /* The edge is the shape in the line colour with the inside
           drawn on top of it a pixel in, which is how everything
           else here draws a hairline round a curve. */
        u32 line = !focused && (it->bt || it->br || it->bb || it->bl) ? it->border
                                                          : edge;
        ui_round(s, x, sy, w, h, rad, line, 255);
        ui_round(s, x + 1, sy + 1, w - 2, h - 2, rad - 1, inside, 255);
    } else {
        u32 line = !focused && (it->bt || it->br || it->bb || it->bl) ? it->border
                                                          : edge;
        rect(s, x, sy, w, h, inside);
        rect(s, x, sy, w, 1, line);
        rect(s, x, sy + h - 1, w, 1, line);
        rect(s, x, sy, 1, h, line);
        rect(s, x + w - 1, sy, 1, h, line);
    }
    return inside;
}

/* One field renderer for the top document and embedded documents. The
   caller supplies only the selection belonging to that document. */
static void area_caption(surface *s,const litem *it,int x,int y,char *val,int len,
                         int focused,int caret,int anchor,int *first,u32 ink) {
    int face=it->face,th=tface_h(face),pitch=th+4;
    int rows=(it->h-4)/pitch;
    if (rows<1 && it->h>=th+4) rows=1;
    if (rows<1 || it->w<=10) return;
    int from=0;
    if (focused) {
        area_row scan=area_line(val,len,0,it->w,face);
        int index=0,top=0;
        while (scan.next<=caret) {
            scan=area_line(val,len,scan.next,it->w,face);
            index++;
            if (scan.start<=*first) top=index;
        }
        if (index-top>=rows) top=index-rows+1;
        /* Backfill after deleting rows at the bottom. */
        int count=index+1;
        while (count<top+rows && scan.next<=len) {
            scan=area_line(val,len,scan.next,it->w,face);
            count++;
        }
        if (top+rows>count) top=count>rows ? count-rows : 0;
        while (top-- > 0) from=area_line(val,len,from,it->w,face).next;
        *first=from;
    }
    int tx=x+5,ty=y+4;
    for (int k=0;k<rows && from<=len;k++,ty+=pitch) {
        area_row row=area_line(val,len,from,it->w,face);
        int end=row.end,lo=caret<anchor ? caret : anchor,hi=caret>anchor ? caret : anchor;
        if (lo<from) lo=from;
        if (hi>end) hi=end;
        int show=focused && caret>=from && caret<row.next;
        int cx=show ? tx+tface_wn(val+from,caret-from,face) : 0;
        /* Never draw a glyph across the border of a very narrow field. */
        if (end>from && tface_wn(val+from,end-from,face)>it->w-10) {
            from=row.next;
            continue;
        }
        char saved=val[end];
        val[end]=0;
        if (focused && anchor>=0 && lo<hi) {
            int left=tx+tface_wn(val+from,lo-from,face);
            int width=tface_wn(val+lo,hi-lo,face);
            rect(s,left,ty,width,th,0x265AC4);
            tface_draw(s,left+width,ty,val+hi,ink,face);
            val[hi]=0;
            tface_draw(s,left,ty,val+lo,0xffffff,face);
            val[lo]=0;
        }
        tface_draw(s,tx,ty,val+from,ink,face);
        val[end]=saved;
        if (show) rect(s,cx,ty,1,th,it->color);
        from=row.next;
    }
}

static void field_caption(surface *s,const ddoc *d,const litem *it,int ck,int x,int sy,
                          u32 inside,const char *val,int focused,int cursor,int anchor,int *first) {
    int w=it->w,h=it->h;
    const char *hint = !*val && ck != CTL_BUTTON ? dom_attr(d, it->node, "placeholder") : 0;
    if (hint) val = hint;
    char shown[sizeof(focus_buf)];
    int n = 0;
    while (val[n] && n < (int)sizeof(shown)-1) {
        char ch = val[n];
        if (ck==CTL_AREA) shown[n++]=ch;
        else shown[n++] = ck == CTL_PASSWORD && !hint ? '*' : ch == '\n' || ch == '\r' ? ' ' : ch;
    }
    /* Keep the insertion point visible, then fill the rest from
       the right. Hints are display-only and never move the caret. */
    int room = w-10, inset = 5;
    if (ck == CTL_SELECT && w >= 28) {
        room -= 16;
        /* Leave space for an icon in the page's left padding.
           Only use the surplus after the selected label fits. */
        if (it->field_left > 5) {
            int spare = room - tface_wn(shown,n,it->face);
            int extra = it->field_left - 5;
            if (extra > spare) extra = spare;
            if (extra > 0) { inset += extra; room -= extra; }
        }
        for (int r = 0; r < 5; r++)
            rect(s, x+w-16+r, sy+h/2-2+r, 9-2*r, 1, it->color);
    }
    if (room <= 0) return;
    int caret = focused && !hint && ck != CTL_BUTTON ? cursor : 0;
    if (caret > n) caret = n;
    while (caret && caret < n && ((u8)shown[caret] & 192) == 128) caret--;
    if (ck==CTL_AREA) {
        u32 ink=it->color;
        if (hint || dom_attr(d,it->node,"disabled")) ink=((ink & 0xfefefe)>>1)+((inside & 0xfefefe)>>1);
        shown[n]=0;
        area_caption(s,it,x,sy,shown,n,focused,caret,hint ? -1 : anchor,first,ink);
        return;
    }
    int from = caret, end = caret, before = 0;
    while (from > 0) {
        int prev = wt_prev(shown,from);
        int advance = tface_wn(shown+prev, from-prev, it->face);
        if (before+advance > room) break;
        before += advance;
        from = prev;
    }
    /* Preserve the viewport when moving left inside a long value. */
    if (focused && *first > from && *first <= caret) {
        while (from < *first) {
            unsigned cp;
            int step = wt_next(shown+from,caret-from,&cp);
            before -= tface_advance(it->face,cp);
            from += step;
        }
    }
    int used = before;
    while (end < n) {
        unsigned cp;
        int step = wt_next(shown+end,n-end,&cp);
        int advance = tface_advance(it->face,cp);
        if (used+advance > room) break;
        used += advance;
        end += step;
    }
    if (focused) {
        while (end == n && from > 0) {
            int prev = wt_prev(shown,from);
            int advance = tface_wn(shown+prev, from-prev, it->face);
            if (used+advance > room) break;
            used += advance;
            before += advance;
            from = prev;
        }
        *first = from;
    }
    shown[end] = 0;
    int th = tface_h(it->face);
    int ty = sy+(h-th)/2;
    int tx = ck == CTL_BUTTON ? x+(w-used)/2 : x+inset;
    u32 ink = it->color;
    if (hint || dom_attr(d,it->node,"disabled")) ink = ((ink & 0xfefefe) >> 1) + ((inside & 0xfefefe) >> 1);
    if (focused && !hint && anchor >= 0 && anchor <= n && anchor != caret) {
        int lo = anchor < caret ? anchor : caret;
        int hi = anchor > caret ? anchor : caret;
        if (lo < from) lo = from;
        if (hi > end) hi = end;
        int left = tx + tface_wn(shown+from, lo-from, it->face);
        int width = tface_wn(shown+lo, hi-lo, it->face);
        rect(s, left, ty, width, th, 0x265AC4);
        tface_draw(s, left+width, ty, shown+hi, ink, it->face);
        shown[hi] = 0;
        tface_draw(s, left, ty, shown+lo, 0xffffff, it->face);
        shown[lo] = 0;
        tface_draw(s, tx, ty, shown+from, ink, it->face);
    } else tface_draw(s, tx, ty, shown+from, ink, it->face);
    if (focused && ck != CTL_BUTTON && ck != CTL_SELECT)
        rect(s, tx+before, ty, 1, th, it->color);
}

static void frame_control(surface *s,jframe *f,const litem *it,int y) {
    const ddoc *d=f->tree;
    int i=it->node, ck=lay_control_kind(d,i);
    if (jf_control(d,i)!=i) return;
    int focused=i==f->focus && !dom_attr(d,i,"disabled");
    u32 bg=field_plate(s,d,it,ck,it->x,y,focused);
    if (ck==CTL_CHECK || ck==CTL_RADIO) return;
    int first=0;
    jf_field *e=focused && jf_text_input(d,i) ? jf_editor(f,i,0) : 0;
    const char *val=ck==CTL_BUTTON ? lay_control_label(d,i,ck) :
                    ck==CTL_SELECT ? select_caption(d,i) : jf_value(f,i);
    field_caption(s,d,it,ck,it->x,y,bg,val,focused,e?e->cursor:0,e?e->anchor:-1,e?&e->first:&first);
}

static frame_raster *frame_paint(jframe *f, int w, int h, int extra);

static void frame_copy(surface *s,const frame_raster *frame,int x,int sy) {
    int w=frame->w, h=frame->h;
    int left=x<0?-x:0, right=x+w>s->w?s->w-x:w;
    if (left>=right) return;
    /* A normal frame is already painted at its scroll position. An
       inert example can instead cache the rows below its viewport. */
    int offset=frame->rows>h ? frame->scroll_y : 0;
    for (int y=sy<0?-sy:0;y<h && sy+y<s->h;y++)
        memcpy(s->px+(sy+y)*s->w+(x+left),frame->px+(offset+y)*w+left,4u*(right-left));
    if (frame->rows>h && w>=48 && h>=32) {
        int thumb=h*h/frame->rows;
        if (thumb<16) thumb=16;
        int y=(h-thumb)*offset/(frame->rows-h);
        see_through_rect(s,x+w-6,sy+y,4,thumb,2,0x546980,62);
    }
}

/* A tutorial can put a self-contained example inside its embedded editor.
   Parse markup only, with no VM, requests, frame registration or event
   delivery. Never descend again or relax a document's policy. Cache both
   successes and failures so a scroll does not repeatedly parse markup. */
static frame_raster *frame_preview(jframe *f,const litem *it,const char *html) {
    int node=it->node,w=it->w,h=it->h;
    if (f->el<0 || f->inline_only || !jf_creator_allows_inline() ||
        w<=0 || h<=0 || w>4096 || h>4096) return 0;
    for (int i=0;i<f->npreviews;i++)
        if (f->previews[i].node==node) return f->previews[i].paint;
    if (f->npreviews>=JF_PREVIEWS || w*h>512*1024-f->preview_pixels) return 0;
    int slot=f->npreviews++;
    f->previews[slot].node=node;
    f->previews[slot].paint=0;
    int len=w_len(html);
    if (len>JF_NESTED_BYTES || jf_meta_policy(f->tree) || dom_attr(f->tree,node,"csp")) return 0;
    ddoc *sub=(ddoc *)map(sizeof(ddoc),PROT_READ|PROT_WRITE);
    if (!sub) return 0;
    dom_use_arena(sub,0,0);
    dom_parse(sub,html,len);
    dom_html_parts(sub);
    int ix=jf_nested_index(f,node);
    int ok=!sub->overflowed && sub->count<=1024 && !jf_meta_policy(sub);
    if (ok && ix>=0 && f->nested[ix].html==html && f->nested[ix].block_embeds) {
        for (int j=0;j<sub->count;j++) {
            if (sub->nodes[j].kind!=DN_ELEMENT) continue;
            const char *name=dom_tag_name(sub,j);
            if (w_same_fold(name,"base") || w_same_fold(name,"object") || w_same_fold(name,"embed")) {
                ok=0;
                break;
            }
        }
    }
    if (ok) {
        jframe *nest=malloc(sizeof(*nest));
        if (nest) {
            memset(nest,0,sizeof(*nest));
            nest->el=nest->slot=-1;
            nest->tree=sub;
            nest->inline_only=1;
            const char *mode=dom_attr(f->tree,node,"scrolling");
            int budget=mode && w_same_fold(mode,"no") ? 0 : 256*1024-f->preview_extra;
            frame_raster *r=frame_paint(nest,w,h,budget);
            f->previews[slot].paint=r;
            if (r) {
                f->preview_pixels+=w*h;
                f->preview_extra+=w*(r->rows-h);
            }
            free(nest->boxes);
            free(nest->scene);
            free(nest);
        }
    }
    unmap(sub,sizeof(ddoc));
    return f->previews[slot].paint;
}

static void frame_render(jframe *f,frame_raster *cache,frame_scene *v) {
    int w=cache->w,h=cache->h,pos=f->scroll_y;
    int blur=512*1024,vectors=12,back_pixels=512*1024;
    f->refresh=0;
    cache->scroll_y=pos;
    cache->nhit=0;
    const ddoc *d=f->tree;
    surface child={cache->px,w,h};
    fill(&child,v->canvas);
    if (v->nsticky) {
        lay_scroll_sticky(v->items,v->nitems,v->sticky,v->nsticky,v->height,w,pos,h);
        frame_measure(f,v->items,v->nitems,w,h);
    }
    for (int k=0;k<v->nitems;k++) {
        const litem *it=v->items+(v->order ? v->order[k] : k);
        int y=it->y-pos;
        if (y>=h || y+it->h<=0 || it->x>=w || it->x+it->w<=0) continue;
        if (it->kind==LK_BOX) {
            web_layer layer;
            if ((it->backdrop || it->mask_layer>0) &&
                !web_layer_begin(&layer,&child,it,v->bgs,v->nbgs,it->x,y,0,0,w,h,&back_pixels)) continue;
            frame_box(&child,v,it,y);
            if (it->mask_layer>0) web_layer_finish(&layer,&child,it,it->x,y);
        }
        else if (it->kind==LK_FIELD) frame_control(&child,f,it,y);
        else if (it->kind==LK_IMAGE && it->node>=0 && it->node<d->count && d->nodes[it->node].tag==T_IFRAME) {
            const char *src=dom_attr(d,it->node,"src");
            const char *html=dom_attr(d,it->node,"srcdoc");
            if (!html) html=jf_nested_text(f,it->node);
            frame_raster *sub=html && *html ? frame_preview(f,it,html) : 0;
            if (sub) frame_copy(&child,sub,it->x,y);
            else if (html ? *html!=0 : (src && *src && !w_same_fold(src,"about:blank"))) {
                int loading=f->request && f->external==JF_NESTED && f->nnested &&
                            f->nested[f->nnested-1].node==it->node;
                frame_notice(&child,it->x,y,it->w,it->h,loading ? 0 : -3);
            }
            else rect(&child,it->x,y,it->w,it->h,0xffffff);
        } else if (it->kind==LK_IMAGE && it->node>=0 && it->node<d->count) {
            if (it->has_bg || it->bgi>=0) frame_box(&child,v,it,y);
            frame_image(&child,f,it,y,&blur,&vectors);
        } else if (it->kind==LK_TEXT && it->at>=0 && (it->text_rgba>>24)) {
            glyph_run(&child,it->x,y,v->text+it->at,it->text_rgba,it->face,it->ls,0,0,it->italic,0);
            if (it->under) rect(&child,it->x,y+it->h-1,it->w,1,it->color);
            if (it->strike) rect(&child,it->x,y+it->h/2,it->w,1,it->color);
        }
    }
    /* Hit testing uses the identical viewport transform and z order. */
    for (int k=v->nitems-1;k>=0 && cache->nhit<512;k--) {
        const litem *it=v->items+(v->order ? v->order[k] : k);
        int n=it->node,y=it->y-pos;
        if (n<=-2) n=-2-n;  /* generated box belongs to its originating element */
        if (n<0 || n>=d->count) continue;
        if (it->kind!=LK_BOX && it->kind!=LK_TEXT && it->kind!=LK_EDGE &&
            !(it->kind==LK_FIELD && jf_control(d,n)) &&
            !(it->kind==LK_IMAGE && (d->nodes[n].tag==T_IMG || d->nodes[n].tag==T_SVG ||
                                      d->nodes[n].tag==T_IFRAME))) continue;
        if (d->nodes[n].kind==DN_TEXT) n=d->nodes[n].parent;
        if (n<0 || it->w<=0 || it->h<=0 || it->x>=w || y>=h) continue;
        int right=it->x+it->w, bottom=y+it->h;
        if (right<=0 || bottom<=0) continue;
        cache->hit[cache->nhit++]=(frame_hit){it->x<0?0:it->x,y<0?0:y,
                                              right>w?w:right,bottom>h?h:bottom,n};
    }
    const char *mode=f->el<0 ? "no" : jd_attr(f->el,"scrolling");
    if (f->content_h>h && w>=48 && h>=32 && !(mode && w_same_fold(mode,"no"))) {
        int thumb=(int)((long long)h*h/f->content_h);
        if (thumb<16) thumb=16;
        int y=(int)((long long)(h-thumb)*pos/(f->content_h-h));
        see_through_rect(&child,w-6,y,4,thumb,2,0x546980,62);
    }
}

static frame_raster *frame_paint(jframe *f, int w, int h, int extra) {
    frame_raster *cache=f->paint;
    if (cache && cache->w==w && cache->h==h && cache->revision==f->revision) {
        if (cache->scroll_y==f->scroll_y && !f->refresh) return cache;
        if (f->scene) {
            frame_render(f,cache,f->scene);
            return cache;
        }
    }
    if (w<1 || h<1 || w>4096 || h>4096 || w*h>1536*1024) return 0;
    frame_work *work=(frame_work *)map(sizeof(frame_work),PROT_READ|PROT_WRITE);
    if (!work) return 0;
    jf_clear_previews(f);
    free(f->paint);
    free(f->scene);
    f->paint=f->scene=0;
    ddoc *d=f->tree;
    csheet *rules=&work->rules;
    ldoc *p=&work->boxes;
    int oldw=css_view_w, oldh=css_view_h, keep=lay_hits_keep;
    css_view_w=w;css_view_h=h;
    css_init(rules);
    css_parse(rules,CSS_UA,sizeof(CSS_UA)-1);
    rules->plain_at=rules->nrules;
    css_parse(rules,CSS_UA_PLAIN,sizeof(CSS_UA_PLAIN)-1);
    rules->plain_end=rules->ua_rules=rules->nrules;
    for (int i=0;i<d->count;i++) {
        int child=d->nodes[i].first;
        const char *text=0;
        if (d->nodes[i].tag==T_LINK) {
            for (int k=0;k<f->nsheets;k++)
                if (f->sheet_at[k]==i) { text=f->sheets[k]; break; }
        } else if (d->nodes[i].tag==T_STYLE && child>=0 && d->nodes[child].text>=0) {
            text=d->arena+d->nodes[child].text;
        }
        if (text && dom_contains(d,d->root,i)) css_parse_style(rules,text,w_len(text),-1,-1,0);
    }
    for (int i=0;i<d->count;i++) css_parse_inline(rules,d,i,&work->inline_rules[i]);
    css_index(rules,&work->idx);
    cmatch child_state={0};
    child_state.hover=-1;
    int focus=jf_focused(f);
    child_state.focus=focus ? focus+1 : 0;
    lay_hits_keep=0;
    /* A node in a child document cannot index the parent's frame list. */
    int (*available)(int)=lay_frame_available;
    lay_frame_available=frame_nested_available;
    limage sizes[JF_PICTURES];
    int found=0;
    for (int i=0;i<f->nimages;i++) {
        const jf_picture *img=f->images+i;
        if (img->rgb && jf_picture_current(f,img))
            sizes[found++]=(limage){img->node,img->natural_w,img->natural_h};
    }
    /* Generate into a transient copy, as in the outer page. Keep the
       script-visible node list and measured host boxes unchanged. */
    ddoc *flat=work->idx.npe ? (ddoc *)map(sizeof(ddoc),PROT_READ|PROT_WRITE) : 0;
    if (flat) {
        dom_flat(flat,d,0,0,0,0);
        lay_generated(flat,rules,&work->idx,&child_state,work->inline_rules);
    }
    lay_run(p,flat ? flat : d,rules,&work->idx,&child_state,work->inline_rules,sizes,found,w,16);
    if (flat) {
        for (int i=0;i<p->nitems;i++) {
            int n=p->items[i].node;
            if (n<d->count) continue;
            while (n>=d->count) n=flat->nodes[n].parent;
            p->items[i].node=n<0 ? -1 : -2-n;
        }
        unmap(flat,sizeof(ddoc));
    }
    lay_frame_available=available;
    lay_hits_forget();
    lay_hits_keep=keep;
    css_view_w=oldw;css_view_h=oldh;
    /* The viewport determines CSS lengths, including vh. Keep overflow
       only for a complete, static example under the parent's shared
       pixel budget. Never retain a second tree or reparse on wheel input. */
    int rows=h;
    if (extra>0 && p->height>h && p->height<=4096 && !p->nsticky && p->height-h<=extra/w)
        rows=p->height;
    cache=malloc(sizeof(*cache)+4u*w*rows);
    if (!cache && rows>h) {
        rows=h;
        cache=malloc(sizeof(*cache)+4u*w*h);
    }
    if (!cache) { unmap(work,sizeof(*work));return 0; }
    f->paint=cache;
    cache->w=w;cache->h=cache->rows=rows;cache->revision=f->revision;cache->nhit=0;
    frame_measure(f,p->items,p->nitems,w,h);
    jf_scroll_layout(f,h,p->height);
    frame_scene v={p->items,p->sticky,p->bgs,p->zsorted ? p->zorder : 0,p->text,
                   p->nitems,p->nsticky,p->nbgs,p->height,p->has_canvas ? p->canvas : 0xffffff};
    frame_render(f,cache,&v);
    cache->h=h;
    if (f->el>=0 && (p->height>h || f->nfields || f->preview_extra))
        f->scene=frame_keep_scene(&v,p->used);
    unmap(work,sizeof(*work));
    return cache;
}

/* A click and a wheel event must agree on the topmost visible box. */
static int frame_hit_at(const frame_raster *r,int cx,int cy,int fallback) {
    for (int i=0;i<r->nhit;i++) {
        const frame_hit *hit=&r->hit[i];
        if (cx>=hit->left && cy>=hit->top && cx<hit->right && cy<hit->bottom) return hit->node;
    }
    return fallback;
}

/* A child click never bubbles into the parent document. Discard input
   against a stale raster instead of sending it to a replacement node. */
static int frame_click(int node,int x,int y) {
    jframe *f=jf_get(node);
    if (!f || (!f->tree && !(f->request || f->waiting || f->unavailable))) return 0;
    focus_control(-1);
    if (!f->tree) return 1;
    frame_raster *r=f->paint;
    if (!r || r->revision!=f->revision || r->scroll_y!=f->scroll_y) return 1;
    for (int k=0;k<page.nitems;k++) {
        const litem *it=&page.items[k];
        if (it->node!=node || it->kind!=LK_IMAGE) continue;
        int cx=x-it->x,cy=y-it->y;
        if (cx<0 || cy<0 || cx>=r->w || cy>=r->h) continue;
        f->interacting=1;
        int target=frame_hit_at(r,cx,cy,f->tree->body);
        if (target>=0 && f->tree->nodes[target].tag==T_IFRAME) return 1;
        /* Position the insertion point before the click handler gets
           a chance to change the selection. A label focuses at the end. */
        if (jf_text_input(f->tree,target) && target<f->nboxes && !dom_attr(f->tree,target,"disabled")) {
            const jf_box *box=f->boxes+target;
            const char *val=jf_value(f,target);
            jf_field *e=jf_editor(f,target,1);
            if (e && w_len(val)<JF_FIELD_CAP) {
                jf_leave(f,target);
                if (target==jf_focused(f)) {
                    val=jf_value(f,target);
                    int ck=lay_control_kind(f->tree,target);
                    e->cursor=ck==CTL_AREA
                        ? area_at(val,w_len(val),e->first,cx-box->x,cy+f->scroll_y-box->y,box->w,box->face)
                        : field_at(val,w_len(val),ck==CTL_PASSWORD,e->first,cx-box->x,box->w,box->face);
                    e->anchor=-1;
                    jf_redraw(f);
                }
            }
        }
        int control=jf_click(f,target,cx,cy);
        if (control>0 && control==jf_focused(f) && f->tree->nodes[control].tag==T_SELECT)
            pick_open(control,f);
        break;
    }
    return 1;
}

/* At either end the outer page gets the wheel or key, so an embedded
   panel cannot trap a reader. The legacy scrolling attribute does not
   affect programmatic scroll requests. */
static int frame_move(int node,int delta) {
    if (node<0 || node>=doc.count || doc.nodes[node].tag!=T_IFRAME) return 0;
    jframe *f=jf_get(node);
    const char *mode=dom_attr(&doc,node,"scrolling");
    if (!f || !f->tree || f->content_h<=f->height || (mode && w_same_fold(mode,"no"))) return 0;
    long long target=(long long)f->scroll_y+delta;
    return jf_scroll_to(f,target<=0 ? 0 : target>f->content_h ? f->content_h : (int)target);
}

/* A nested example never receives script events. Move its cached
   viewport first, passing the wheel out at either end. */
static int frame_wheel(int node,int x,int y,int delta) {
    if (node<0 || node>=doc.count || doc.nodes[node].tag!=T_IFRAME) return 0;
    jframe *f=jf_get(node);
    frame_raster *r=f ? f->paint : 0;
    if (r && f->tree && f->scene && f->preview_extra && r->revision==f->revision &&
        r->scroll_y==f->scroll_y) {
        for (int i=0;i<page.nitems;i++) {
            const litem *it=&page.items[i];
            if (it->node!=node || it->kind!=LK_IMAGE) continue;
            int target=frame_hit_at(r,x-it->x,y-it->y,-1);
            for (int k=0;k<f->npreviews;k++) {
                if (f->previews[k].node!=target) continue;
                frame_raster *sub=f->previews[k].paint;
                if (!sub || sub->rows<=sub->h) break;
                int end=sub->rows-sub->h;
                long long pos=(long long)sub->scroll_y+delta;
                int next=pos<0 ? 0 : pos>end ? end : (int)pos;
                if (next==sub->scroll_y) break;
                sub->scroll_y=next;
                jf_redraw(f);
                return 1;
            }
        }
    }
    return frame_move(node,delta);
}

/* Walk actual tree order, including elements inserted before older
   siblings. At either edge hand Tab back to the outer document. */
static int frame_tab(jframe *f,int shift) {
    ddoc *d=f->tree;
    int active=jf_focused(f),previous=0,target=0,after=!active;
    for (int i=d->root;i>=0;i=dom_next(d,i,d->root)) {
        if (i==active) {
            if (shift) {target=previous;break;}
            after=1;
            continue;
        }
        if (!i || i>=f->nboxes || !f->boxes[i].kind || !f->boxes[i].w || !f->boxes[i].h ||
            jf_control(d,i)!=i || dom_attr(d,i,"disabled")) continue;
        const char *tab=dom_attr(d,i,"tabindex");
        if (tab && *tab=='-') continue;
        if (!shift && after) {target=i;break;}
        previous=i;
    }
    if (shift && !active) target=previous;
    if (!active && !target) return 0;
    jf_leave(f,target);
    if (!target) return 0;
    if (target==jf_focused(f)) jf_reveal(f,target,3);
    return 1;
}

/* Default text editing runs after the child's cancelable handlers.
   Read the current value and selection again after each dispatch. A
   handler may disable, remove or replace the field, or move focus. */
static void frame_edit(jframe *f,int i,u32 key,int shift) {
    jd_keyinfo ki;
    jd_key_info(key,&ki);
    ki.shift|=shift;
    if (jf_key_event(f,i,"keydown",&ki,0) || i!=jf_focused(f) || !jf_text_input(f->tree,i)) goto done;
    if (key==27) { jf_leave(f,0); return; }
    if (key=='\n' && f->tree->nodes[i].tag!=T_TEXTAREA) {
        if (jf_commit_edit(f,i)) jf_key_event(f,i,"change",0,0);
        goto done;
    }
    int letter=ki.ctrl ? key_ctrl_letter(key) : 0;
    const char *kind=letter=='v' ? "insertFromPaste" : letter=='x' ? "deleteByCut" :
        ki.ctrl ? 0 : key=='\b' ? "deleteContentBackward" : key==KEY_DELETE ? "deleteContentForward" :
        key=='\n' ? "insertLineBreak" : ki.charcode>=32 ? "insertText" : 0;
    if (kind && !dom_attr(f->tree,i,"readonly") && jf_key_event(f,i,"beforeinput",&ki,kind)) goto done;
    if (i!=jf_focused(f) || !jf_text_input(f->tree,i)) goto done;
    jf_field *e=jf_editor(f,i,1);
    if (!e) goto done;
    const char *v=jf_value(f,i);
    int len=w_len(v);
    if (len>=JF_FIELD_CAP) goto done;
    if (!e->dirty) w_copy(e->text,JF_FIELD_CAP,v,JF_FIELD_CAP);
    if (e->cursor>len || e->anchor>len) { e->cursor=len; e->anchor=-1; }
    ui_field editor={e->text,JF_FIELD_CAP,len,e->cursor,1,lay_control_kind(f->tree,i)==CTL_PASSWORD};
    const jf_box *box=i<f->nboxes ? f->boxes+i : 0;
    int changed=field_edit(f->tree,i,&editor,&e->anchor,key,shift,box ? box->w : 0,box ? box->face : 0);
    e->cursor=editor.cursor;
    jf_redraw(f);
    if (changed) {
        e->dirty=f->edited=1;
        jf_key_event(f,i,"input",&ki,kind);
    }
done:
    if (i==jf_focused(f)) jf_key_event(f,i,"keyup",&ki,0);
}

static int frame_has_focus(void) {
    int x=jsdom_active();
    jframe *f=x>=0 ? jf_get(x) : 0;
    return f && f->tree && f->interacting && jf_focused(f);
}

static int frame_key(u32 key,int shift) {
    int x=jsdom_active();
    jframe *f=x>=0 ? jf_get(x) : 0;
    if (!f || !f->tree || !f->interacting) return 0;
    int pg=f->height>56 ? f->height-32 : f->height;
    int active=jf_focused(f),code=KEY_CODE(key);
    if (!KEY_CTRL(key) && code=='\t') return frame_tab(f,shift);
    if (active && f->tree->nodes[active].tag==T_SELECT && !KEY_CTRL(key)) {
        jd_keyinfo ki;
        jd_key_info(key,&ki);
        ki.shift|=shift;
        if (!jf_key_event(f,active,"keydown",&ki,0) && active==jf_focused(f)) {
            if (code==27) jf_leave(f,0);
            else if (code==' ' || code=='\n' || code==KEY_HOME || code==KEY_END ||
                     code==KEY_DOWN || code==KEY_UP || code==KEY_LEFT || code==KEY_RIGHT ||
                     (code>=33 && code<=126)) {
                pick_open(active,f);
                if (code!=' ' && code!='\n') pick_key(code,0);
            }
        }
        if (active==jf_focused(f)) jf_key_event(f,active,"keyup",&ki,0);
        return 1;
    }
    if (active && jf_text_input(f->tree,active)) {
        frame_edit(f,active,key,shift);
        return 1;
    }
    if (KEY_CTRL(key)) return 0;
    if (active && (code==' ' || (code=='\n' && lay_control_kind(f->tree,active)==CTL_BUTTON))) {
        jf_click(f,active,0,0);
        return 1;
    }
    switch (code) {
        case KEY_DOWN: return frame_move(x,40);
        case KEY_UP: return frame_move(x,-40);
        case KEY_PAGE_DOWN: return frame_move(x,pg);
        case KEY_PAGE_UP: return frame_move(x,-pg);
        case KEY_HOME: return frame_move(x,-f->content_h);
        case KEY_END: return frame_move(x,f->content_h);
        case ' ': return frame_move(x,shift ? -pg : pg);
    }
    return 0;
}

/* Status is drawn by the browser, outside the DOM and the script realm.
   A refused or missing embed is not a video and has no play button. */
static void frame_notice(surface *s,int x,int y,int w,int h,int status) {
    if (w<160 || h<56) return;
    int label=face_pick(14,1,0), detail=face_pick(13,0,0);
    char code[24]="HTTP ";
    const char *title=status ? "Embedded page unavailable" : "Loading embedded page";
    const char *why=status==-1 ? "The request failed." : "This content could not be displayed.";
    if (status==-3) why="Nested page unavailable.";
    if (status>0) {
        number_into(code+5,status);
        why=code;
    }
    int a=tface_w(title,label),b=tface_w(why,detail);
    if (a>w-16) {
        title=status ? "Page unavailable" : "Loading...";
        a=tface_w(title,label);
    }
    int two=status && b<=w-16;
    int top=y+(h-tface_h(label)-(two ? tface_h(detail)+4 : 0))/2;
    round_rect(s,x,y,w,h,8,0xf2f5f9);
    if (a<=w-16) tface_draw(s,x+(w-a)/2,top,title,0x314761,label);
    if (two) tface_draw(s,x+(w-b)/2,top+tface_h(label)+4,why,0x576b86,detail);
}

static void draw_frame_box(surface *s, const litem *it, int x, int sy, int vw) {
    int w = it->w > vw ? vw : it->w, h = it->h;
    jframe *f=jf_get(it->node);
    if (f && !f->tree && (f->request || f->waiting || f->unavailable)) {
        frame_notice(s,x,sy,w,h,f->unavailable);
        return;
    }
    if ((f && f->tree) || dom_attr(&doc,it->node,"srcdoc")) {
        frame_raster *frame=f && f->tree ? frame_paint(f,w,h,0) : 0;
        if (!frame) return;
        frame_copy(s,frame,x,sy);
        return;
    }
    rect(s, x, sy, w, h, 0x202124);
    int r = (w < h ? w : h) / 6;
    if (r > 30) r = 30;
    if (r < 6) return;
    int face = face_pick(14, 0, 0);
    int words = h >= 2 * r + tface_h(face) + 24;
    int cx = x + w / 2, cy = sy + h / 2 - (words ? (tface_h(face) + 8) / 2 : 0);
    disc(s, cx, cy, r, 0xE8E8EA);
    /* A triangle pointing right, a third of the circle each side of the
       middle: rows narrowing from its left edge. */
    int t = r / 2;
    for (int row = -t; row <= t; row++) {
        int len = (t - (row < 0 ? -row : row)) * 7 / 4;
        if (len > 0) rect(s, cx - t * 2 / 3, cy + row, len, 1, 0x202124);
    }
    if (!words) return;
    url_t u;
    char line[URL_HOST + 32];
    line[0] = 0;
    const char *src = dom_attr(&doc, it->node, "src");
    w_copy(line, sizeof(line), "open the player", 16);
    if (src && url_join(&base, src, &u) && u.host[0]) {
        int n = w_len(line);
        w_copy(line + n, (int)sizeof(line) - n, " from ", 7);
        n = w_len(line);
        w_copy(line + n, (int)sizeof(line) - n, u.host, URL_HOST);
    }
    if (tface_w(line, face) > w - 8) line[15] = 0;          /* just "open the player" */
    if (tface_w(line, face) > w - 8) return;
    tface_draw(s, x + (w - tface_w(line, face)) / 2, cy + r + 8, line, 0xE8E8EA, face);
}

/* Items wholly left or right of these (in the surface's columns) are not
   drawn: a video's frame redraws only what crosses its box. */
static int draw_x0 = -0x7FFFFFFF, draw_x1 = 0x7FFFFFFF;

#define CLIP_TEXT_MAX (64 * 1024 - 1)
#define SEL_COLOUR 0xACCEF7     /* behind words selected, as other browsers draw it */
#define DOUBLE_TICKS 50         /* a second press within half a second is a double click */

/* --- words selected ----------------------------------------------------------
 *
 * Dragging across the page selects the words between where the button went
 * down and where the pointer is, whole words in the order the layout put
 * them; ctrl+A selects them all, ctrl+C copies them to the clipboard, a line
 * apart where the page puts them on lines apart, and the right button's menu
 * offers to copy them or look them up.
 *
 * Kept as two points on the page, not as two words: the page is laid out
 * again under a selection (a hover, a script, a picture arriving) and every
 * word's number can change, but the words under two points mostly do not.
 * sel_lo and sel_hi are worked out from the points once a frame
 * (sel_range), for drawing and copying. */
static int sel_on, sel_all;            /* there is one; ctrl+A's, every word */
static int sel_ax, sel_ay, sel_bx, sel_by;   /* the two points, on the page */
static int sel_lo = -1, sel_hi = -1;   /* the words between them, this frame */

/* The word at a point, or the nearest: on its line first, then the first
   word below. -1 when the page has none. */
static int word_near(int x, int y) {
    int best = -1, best_score = 0x7FFFFFFF;
    for (int i = 0; i < page.nitems; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_TEXT || it->at < 0) continue;
        int dy = y < it->y ? it->y - y : y >= it->y + it->h ? y - (it->y + it->h) + 1 : 0;
        int dx = x < it->x ? it->x - x : x >= it->x + it->w ? x - (it->x + it->w) + 1 : 0;
        if (!dx && !dy) return i;
        /* A line away counts for more than any distance along a line. */
        int score = dy * 4096 + dx;
        if (score < best_score) { best_score = score; best = i; }
    }
    return best;
}

static void sel_range(void) {
    sel_lo = sel_hi = -1;
    if (!sel_on) return;
    if (sel_all) {
        for (int i = 0; i < page.nitems; i++) {
            if (page.items[i].kind != LK_TEXT || page.items[i].at < 0) continue;
            if (sel_lo < 0) sel_lo = i;
            sel_hi = i;
        }
        return;
    }
    int a = word_near(sel_ax, sel_ay), b = word_near(sel_bx, sel_by);
    if (a < 0 || b < 0) return;
    sel_lo = a < b ? a : b;
    sel_hi = a < b ? b : a;
}

/* The words selected as text: a space between two on a line, a new line
   where the next starts below the last or back to its left. How long. */
static int sel_text(char *out, int cap, int *words) {
    int n = 0, last = -1;
    if (words) *words = 0;
    for (int i = sel_lo; i >= 0 && i <= sel_hi && n < cap - 1; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_TEXT || it->at < 0) continue;
        if (last >= 0) {
            const litem *p = &page.items[last];
            out[n++] = it->y >= p->y + p->h || it->x < p->x ? '\n' : ' ';
        }
        for (const char *t = page.text + it->at; *t && n < cap - 1; t++) out[n++] = *t;
        last = i;
        if (words) (*words)++;
    }
    out[n] = 0;
    return n;
}

/* The word holding a point, and only that: a double click between words
   selects nothing. -1 for none. */
static int word_at(int x, int y) {
    for (int i = 0; i < page.nitems; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_TEXT || it->at < 0) continue;
        if (x >= it->x && x < it->x + it->w && y >= it->y && y < it->y + it->h) return i;
    }
    return -1;
}

/* Words a to b as the selection, by the middles of their boxes: kept as
   two points, as a drag's is. */
static void sel_words(int a, int b) {
    const litem *p = &page.items[a], *q = &page.items[b];
    sel_on = 1;
    sel_all = 0;
    sel_ax = p->x + p->w / 2;
    sel_ay = p->y + p->h / 2;
    sel_bx = q->x + q->w / 2;
    sel_by = q->y + q->h / 2;
}

static int node_within(const ddoc *d, int n, int anc) {
    for (int depth = 0; n >= 0 && n < d->count && depth < 512; depth++, n = d->nodes[n].parent)
        if (n == anc) return 1;
    return 0;
}

/* A triple click's paragraph: the run of words around one, in the order
   laid out, inside the nearest block holding it (dom_is_block). */
static void sel_paragraph(int i) {
    const ddoc *ld = laid ? laid : &doc;
    int blk = page.items[i].node;
    while (blk >= 0 && blk < ld->count
           && !(ld->nodes[blk].kind == DN_ELEMENT && dom_is_block(ld->nodes[blk].tag)))
        blk = ld->nodes[blk].parent;
    int a = i, b = i;
    for (int k = i - 1; k >= 0; k--) {
        const litem *it = &page.items[k];
        if (it->kind != LK_TEXT || it->at < 0) continue;
        if (!node_within(ld, it->node, blk)) break;
        a = k;
    }
    for (int k = i + 1; k < page.nitems; k++) {
        const litem *it = &page.items[k];
        if (it->kind != LK_TEXT || it->at < 0) continue;
        if (!node_within(ld, it->node, blk)) break;
        b = k;
    }
    sel_words(a, b);
}

/* Said on the console as a selection is made, on one line. */
static void sel_say(void) {
    static char text[200];
    int words;
    int n = sel_text(text, (int)sizeof(text), &words);
    for (int i = 0; i < n; i++) if (text[i] == '\n') text[i] = '/';
    char num[16];
    number_into(num, words);
    puts("browser selection: ");
    puts(num);
    puts(words == 1 ? " word: " : " words: ");
    puts(text);
    putc('\n');
}

static void sel_copy(void) {
    static char text[CLIP_TEXT_MAX];
    int n = sel_text(text, (int)sizeof(text), 0);
    if (n <= 0) return;
    clip_set(text, n);
    char num[16];
    number_into(num, n);
    say("copied ", n == 1 ? "a character" : "the words selected");
    puts("browser selection: copied ");
    puts(num);
    puts(" characters\n");
}

/* Width cut away at each end of a rounded scanline. */
static int web_inset(int row, int w, int h, int radius) {
    if (radius > w/2) radius = w/2;
    if (radius > h/2) radius = h/2;
    int edge = row < h-1-row ? row : h-1-row;
    if (edge >= radius) return 0;
    int y = radius-edge;
    return radius - (int)sv_sqrt((float)((long long)radius*radius - (long long)y*y));
}

/* Interpolate a soft edge with nested rounded silhouettes. Exclude the
   original box even when it has no background. Work only on visible rows. */
static void web_shadow(surface *s, const litem *it, int x, int y, int w, int top, int bottom) {
    cshadow sh = it->shadow;
    int alpha = sh.rgba >> 24, h = it->h;
    if (!alpha || w <= 0 || h <= 0) return;
    int layers = sh.blur > 0 ? 6 : 1;
    int remain = 255;
    for (int k = 0; k < layers; k++) {
        int spread = sh.spread + sh.blur * (layers-1-2*k) / 6;
        int sx = x+sh.x-spread, sy = y+sh.y-spread;
        int sw = w+2*spread, height = h+2*spread;
        if (sw <= 0 || height <= 0) break;
        int weight = layers == 1 ? 255 : (int[]){9, 34, 84, 171, 221, 255}[k];
        int target = 255 - (alpha*weight+127)/255;
        int clear = remain ? target*255/remain : 255;
        remain = target;
        if (clear == 255) continue;
        int r = it->radius + spread;
        for (int j = sy > top ? sy : top; j < sy+height && j < bottom; j++) {
            int inset = web_inset(j-sy, sw, height, r);
            int a = sx+inset, b = sx+sw-inset;
            if (j < y || j >= y+h) {
                if (b > a) see_through_rect(s, a, j, b-a, 1, 0, sh.rgba, clear);
                continue;
            }
            int hole = web_inset(j-y, w, h, it->radius);
            int l = x+hole < b ? x+hole : b, right = x+w-hole > a ? x+w-hole : a;
            if (l > a) see_through_rect(s, a, j, l-a, 1, 0, sh.rgba, clear);
            if (b > right) see_through_rect(s, right, j, b-right, 1, 0, sh.rgba, clear);
        }
    }
}

static void web_border(surface *s, int x, int y, int w, int h, int r, int t, u32 color) {
    for (int j = y < 0 ? -y : 0; j < h && y+j < s->h; j++) {
        int outer = web_inset(j, w, h, r);
        if (j < t || j >= h-t || 2*t >= w) {
            if (w > 2*outer) rect(s, x+outer, y+j, w-2*outer, 1, color);
        } else {
            int inner = t + web_inset(j-t, w-2*t, h-2*t, r-t);
            if (inner <= outer) continue;
            rect(s, x+outer, y+j, inner-outer, 1, color);
            rect(s, x+w-inner, y+j, inner-outer, 1, color);
        }
    }
}

/* A blur belongs to the painted image. Never change the page's canvas,
   decoded pixels or hit area. Average premultiplied colours in a small
   grid, smooth both axes and interpolate back at paint time. Work and
   scratch space are bounded even for a very large CSS box. */
typedef struct { u8 r, g, b, a; } web_sample;
enum { WEB_GRID_W = 384, WEB_GRID_H = 256 };
static web_sample web_grid[WEB_GRID_W*WEB_GRID_H], web_line[WEB_GRID_W];

static void web_smooth(web_sample *v, int n, int stride) {
    web_sample prev = *v;
    for (int i = 0; i < n; i++) {
        web_sample cur = *v, next = i+1 < n ? v[stride] : cur;
        v->r = (prev.r+2*cur.r+next.r+2)/4;
        v->g = (prev.g+2*cur.g+next.g+2)/4;
        v->b = (prev.b+2*cur.b+next.b+2)/4;
        v->a = (prev.a+2*cur.a+next.a+2)/4;
        prev = cur;
        if (i+1 < n) v += stride;
    }
}

static void web_blur_grid(const picture *p, const u8 *alpha, int w, int h) {
    for (int j = 0; j < h; j++) {
        int y0 = j*p->h/h, y1 = (j+1)*p->h/h;
        for (int i = 0; i < w; i++) {
            int x0 = i*p->w/w, x1 = (i+1)*p->w/w;
            unsigned r=0, g=0, b=0, a=0, n=(y1-y0)*(x1-x0);
            for (int y = y0; y < y1; y++) {
                int k = y*p->w+x0;
                for (int x = x0; x < x1; x++, k++) {
                    r += p->rgb[k*3]; g += p->rgb[k*3+1]; b += p->rgb[k*3+2];
                    a += alpha ? alpha[k] : 255;
                }
            }
            web_grid[j*w+i] = (web_sample){ (r+n/2)/n, (g+n/2)/n, (b+n/2)/n, (a+n/2)/n };
        }
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int j = 0; j < h; j++) web_smooth(web_grid+j*w, w, 1);
        for (int i = 0; i < w; i++) web_smooth(web_grid+i, h, w);
    }
}

static inline web_sample web_lerp(web_sample a, web_sample b, int f) {
    return (web_sample){ (a.r*(256-f)+b.r*f+128)>>8, (a.g*(256-f)+b.g*f+128)>>8,
                         (a.b*(256-f)+b.b*f+128)>>8, (a.a*(256-f)+b.a*f+128)>>8 };
}

static inline int web_grid_pos(int n, int size, int cells) {
    int pos = (int)(((long long)n*256+128)*cells/size)-128;
    return pos < 0 ? 0 : pos > (cells-1)*256 ? (cells-1)*256 : pos;
}

/* The hit target of a painted word is still its element. Its arena
   address locates the exact text child, even in "one <b>two</b> one".
   Skip synthetic and transformed runs with no matching source bytes. */
static int edit_run(const litem *it, int *start, int *end) {
    if (it->kind != LK_TEXT || it->at < 0 || it->source < 0 ||
        it->node < 0 || it->node >= doc.count || it->source >= doc.used) return -1;
    int n = w_len(page.text + it->at);
    if (n <= 0 || n > doc.used-it->source) return -1;
    for (int x=doc.nodes[it->node].first; x>=0; x=doc.nodes[x].next) {
        const dnode *t = &doc.nodes[x];
        if (t->kind != DN_TEXT || t->text < 0 || t->text > it->source) continue;
        int at = it->source - t->text;
        if (at+n > (int)w_len(doc.arena+t->text)) continue;
        if (!jd_same_n(doc.arena+it->source,page.text+it->at,n)) return -1;
        *start = at;
        *end = at+n;
        return x;
    }
    return -1;
}

static int edit_at_x(const litem *it, int dx) {
    const char *s = page.text + it->at;
    int k=0, pen=it->x, n=w_len(s);
    while (k < n) {
        unsigned cp;
        int step = wt_next(s+k,n-k,&cp);
        int w = tface_advance(it->face,cp)+it->ls;
        if (dx < pen + (w+1)/2) break;
        pen += w;
        k += step;
    }
    return k;
}

static int text_point(int x, int y, int *offset) {
    int i = word_near(x,y);
    if (i < 0) return -1;
    const litem *it = &page.items[i];
    if (y < it->y || y >= it->y+it->h || x < it->x-6 || x > it->x+it->w+6) return -1;
    int start, end;
    int node = edit_run(it,&start,&end);
    if (node < 0) return -1;
    *offset = start+edit_at_x(it,x);
    return node;
}

static int edit_point(int host, int dx, int dy, int *offset) {
    int target = host, best = 0x7fffffff;
    *offset = 0;
    for (int i=0; i<page.nitems; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_TEXT || it->source < 0) continue;
        int y = dy < it->y ? it->y-dy : dy >= it->y+it->h ? dy-it->y-it->h+1 : 0;
        int x = dx < it->x ? it->x-dx : dx > it->x+it->w ? dx-it->x-it->w : 0;
        if (y > best/4096 || y*4096+x >= best || jd_edit_host(it->node) != host) continue;
        int start, end;
        int node = edit_run(it,&start,&end);
        if (node < 0) continue;
        target = node;
        best = y*4096+x;
        *offset = start+edit_at_x(it,dx);
        if (!best) break;
    }
    return target;
}

static int edit_width(const litem *it, int n) {
    return n > 0 ? lay_word_w(page.text+it->at,n,it->face,it->ls) : 0;
}

static int text_box(int node, int from, int to, int *x, int *y, int *w, int *h) {
    if (node < 0 || node >= doc.count) return 0;
    int base = doc.nodes[node].text, parent = doc.nodes[node].parent;
    int seen = 0, left=0, right=0, top=0, bottom=0;
    if (base < 0 || parent < 0) return 0;
    for (int i=0; i<page.nitems; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_TEXT || it->node != parent || it->source < base ||
            it->source > base+to || it->at < 0) continue;
        int start = it->source-base, end = start+(int)w_len(page.text+it->at);
        if (end < from || (from != to && (end == from || start == to))) continue;
        int a = it->x + edit_width(it,from > start ? from-start : 0);
        int b = it->x + edit_width(it,to < end ? to-start : end-start);
        if (!seen || a < left) left = a;
        if (!seen || b > right) right = b;
        if (!seen || it->y < top) top = it->y;
        if (!seen || it->y+it->h > bottom) bottom = it->y+it->h;
        seen = 1;
        if (from == to) break;
    }
    if (!seen) return 0;
    *x=left; *y=top; *w=right-left; *h=bottom-top;
    return 1;
}

static int edit_keyboard(u32 raw, int shift) {
    int host = jd_edit_active();
    if (host < 0) return 0;
    int letter = KEY_CTRL(raw) ? key_ctrl_letter(raw) : 0;
    if (KEY_CTRL(raw) && !letter) return 0;
    char buf[4097];
    if (letter == 'c' || letter == 'x') {
        jrange r;
        if (!jd_edit_range(host,&r) || (r.sn == r.en && r.so == r.eo)) return 1;
        jval v = nat_sel_tostring(&jd_J,js_undef(),0,0);
        if (v.t != JS_STR || !v.str->len || clip_set(v.str->s,(int)v.str->len) < 0 || letter == 'c') return 1;
    } else if (letter == 'v') {
        int n = clip_get(buf,sizeof(buf)-1), size = 0;
        for (int i=0; i<n;) {
            unsigned cp;
            int step = wt_next(buf+i,n-i,&cp);
            if (step == 1 && (u8)buf[i] >= 128) break;
            if (cp >= 32 || cp == '\t' || cp == '\n') {
                for (int k=0; k<step; k++) buf[size++]=buf[i+k];
            }
            i += step;
        }
        buf[size]=0;
    }
    return jsdom_edit_key(KEY_CODE(raw),shift,letter,letter == 'v' ? buf : 0);
}

static void web_draw_image(surface *s,const litem *it,const picture *p,const u8 *alpha,
                           int nw,int nh,int x,int sy,int ox,int oy,int vw,int vh,int *blur_budget) {
    /* Nearest neighbour, chosen rather than settled for. A
       picture on a page is usually drawn at or near its own
       size, where every filter agrees; where it is not, the
       difference is a page that draws now against one that
       draws in a moment.

       Drawn at tw by th inside the box, sized as object-fit
       says: stretched to it; its shape kept and all of it
       showing (contain) or all of the box covered (cover); its
       own size; or the smaller of that and contain. Stretched,
       every card's thumbnail was a squashed picture. */
    int tw = it->w, th = it->h;
    if (it->ofit && nw > 0 && nh > 0) {
        long long fx = (long long)it->w * 65536 / nw, fy = (long long)it->h * 65536 / nh;
        long long f = it->ofit == 2 ? (fx > fy ? fx : fy) : (fx < fy ? fx : fy);
        if (it->ofit == 3 || (it->ofit == 4 && f > 65536)) f = 65536;
        tw = (int)((nw * f) >> 16);
        th = (int)((nh * f) >> 16);
        if (tw < 1) tw = 1;
        if (th < 1) th = 1;
    }
    int bw = 0, bh = 0;
    if (it->image_blur && p->w > 0 && p->h > 0 && (long long)p->w*p->h <= *blur_budget) {
        *blur_budget -= p->w*p->h;
        bw = 1 + (tw-1)/it->image_blur;
        bh = 1 + (th-1)/it->image_blur;
        if (bw > WEB_GRID_W) bw = WEB_GRID_W;
        if (bh > WEB_GRID_H) bh = WEB_GRID_H;
        if (bw > p->w) bw = p->w;
        if (bh > p->h) bh = p->h;
        web_blur_grid(p, alpha, bw, bh);
    }
    cposition pos = it->obj_pos;
    int x0 = pos.xp ? (int)((long long)(it->w-tw)*pos.x/100) : pos.x;
    int y0 = pos.yp ? (int)((long long)(it->h-th)*pos.y/100) : pos.y;
    int rad = it->radius;
    if (rad * 2 > it->w) rad = it->w / 2;
    if (rad * 2 > it->h) rad = it->h / 2;
    /* Clip once before resampling. Oversized images often
       contribute only a sliver to a scrolled viewport. */
    int left=ox>0?ox:0, top=oy>0?oy:0;
    int right=ox+vw<s->w?ox+vw:s->w, bottom=oy+vh<s->h?oy+vh:s->h;
    int x1=left>x?left-x:0, x2=right-x<it->w?right-x:it->w;
    int y1=top>sy?top-sy:0, y2=bottom-sy<it->h?bottom-sy:it->h;
    if (x2<=x1 || y2<=y1) return;
    for (int row = y1; row < y2; row++) {
        int dy = sy + row;
        int ty = row - y0;
        if (ty < 0 || ty >= th) continue;
        int src_y = (int)((long long)ty * p->h / th);
        if (bw) {
            int fy = web_grid_pos(ty, th, bh), iy = fy >> 8;
            const web_sample *a = web_grid + iy*bw, *b = iy+1 < bh ? a+bw : a;
            for (int j = 0; j < bw; j++) web_line[j] = web_lerp(a[j], b[j], fy&255);
        }
        for (int col = x1; col < x2; col++) {
            int dx = x + col;
            int tx = col - x0;
            if (tx < 0 || tx >= tw) continue;
            if (rad > 0) {
                /* Outside a rounded corner is not the picture. */
                int cx = col < rad ? rad - col : col >= it->w - rad ? col - (it->w - rad - 1) : 0;
                int cy = row < rad ? rad - row : row >= it->h - rad ? row - (it->h - rad - 1) : 0;
                if (cx && cy && cx * cx + cy * cy > rad * rad) continue;
            }
            int at = src_y * p->w + (int)((long long)tx * p->w / tw);
            const u8 *q = p->rgb + at * 3;
            u32 *d = &s->px[(u32)dy * s->w + dx];
            int al = alpha ? alpha[at] : 255;
            web_sample sample;
            if (bw) {
                int fx = web_grid_pos(tx, tw, bw), ix = fx >> 8;
                sample = web_lerp(web_line[ix], web_line[ix+1 < bw ? ix+1 : ix], fx&255);
                q = (const u8 *)&sample;
                al = sample.a;
            }
            if (al == 255) {
                *d = ((u32)q[0] << 16) | ((u32)q[1] << 8) | q[2];
            } else if (al) {
                /* Colour times alpha, and what is behind
                   through what it does not cover. */
                int back = 255 - al;
                int r2 = q[0] + (int)((*d >> 16) & 255) * back / 255;
                int g2 = q[1] + (int)((*d >> 8) & 255) * back / 255;
                int b2 = q[2] + (int)(*d & 255) * back / 255;
                *d = ((u32)(r2 > 255 ? 255 : r2) << 16)
                   | ((u32)(g2 > 255 ? 255 : g2) << 8) | (u32)(b2 > 255 ? 255 : b2);
            }
        }
    }
}

static void draw_page(surface *s, int ox, int oy, int vw, int vh) {
    jrange edit = {0};
    int host = reading ? -1 : jd_edit_active();
    if (!jd_edit_range(host,&edit)) host = -1;
    int caret = host >= 0 && edit.sn == edit.en && edit.so == edit.eo;
    int cx = 0, cy = 0, ch = 0;
    int blur_budget = 4 * 1024 * 1024, back_pixels=1024*1024;
    /* In the order the layout worked out from z-indexes (lay_z_order). */
    for (int k = 0; k < page.nitems; k++) {
        int i = page.zsorted ? page.zorder[k] : k;
        const litem *it = &page.items[i];
        /* What the layout put away (kind 0: cut off by a box that hides its
           overflow, or the first layout of a box laid out again) is not
           drawn. A word was drawn whatever its kind, at the end of this
           loop, so Debian's hidden banner word showed under the banner and
           a box laid out again drew its words twice. */
        if (!it->kind) continue;
        int y = it->y - scroll;
        int margin = it->kind == LK_BOX && (it->shadow.rgba >> 24) ? 280 : 8;
        if (it->kind == LK_TEXT && ((it->shadow.rgba | it->second_shadow.rgba) >> 24)) margin = 148;
        if (y + it->h < -margin || y > vh + margin) continue;
        int x = ox + it->x;
        int sy = oy + y;
        if (x + it->w + margin < draw_x0 || x - margin > draw_x1) continue;

        if (it->kind == LK_BOX || (it->kind == LK_IMAGE && (it->has_bg || it->bgi>=0))) {
            int w = it->w, h = it->h;
            if (w > vw) w = vw;
            web_layer layer;
            int box=it->kind==LK_BOX;
            if (box && (it->backdrop || it->mask_layer>0) &&
                !web_layer_begin(&layer,s,it,page.bgs,page.nbgs,x,sy,ox,oy,vw,vh,&back_pixels)) continue;
            if (it->shadow.rgba >> 24) web_shadow(s, it, x, sy, w, oy, oy+vh);
            /* A mask's colour is painted only through its picture. */
            int masked = it->bgi >= 0 && page.bgs[it->bgi].mask;
            if (it->has_bg && !masked && it->bgt) see_through_rect(s, x, sy, w, h, it->radius, it->bg, it->bgt);
            else if (it->has_bg && !masked) {
                if (it->radius) round_rect(s, x, sy, w, h, it->radius, it->bg);
                else rect(s, x, sy, w, h, it->bg);
            }
            if (it->bgi >= 0) draw_background(s, it, x, sy, ox, oy, vw, vh);
            if (it->radius && it->bt && it->bt == it->bb && it->bt == it->bl && it->bt == it->br) {
                web_border(s, x, sy, w, h, it->radius, it->bt, it->border);
                if (!box) continue;
            } else {
                if (it->bt) rect(s, x, sy, w, it->bt, it->border);
                if (it->bb) rect(s, x, sy + h - it->bb, w, it->bb, it->border);
                if (it->bl) rect(s, x, sy, it->bl, h, it->border);
                if (it->br) rect(s, x + w - it->br, sy, it->br, h, it->border);
            }
            if (box && it->mask_layer>0) web_layer_finish(&layer,s,it,x,sy);
            if (box) continue;
        }

        if (it->kind == LK_IMAGE && it->node >= 0 && it->node < doc.count && doc.nodes[it->node].tag == T_IFRAME) {
            draw_frame_box(s, it, x, sy, vw);
            continue;
        }

        if (it->kind == LK_IMAGE) {
            const picture *p = pic_of(it->node);
            const u8 *alpha = p ? pic_alpha_of(it->node) : 0;
            if (!p && it->node >= 0 && it->node < doc.count && doc.nodes[it->node].tag == T_SVG)
                p = drawing_of(it, &alpha);
            if (!p && it->node >= 0 && it->node < doc.count && doc.nodes[it->node].tag == T_VIDEO)
                p = video_of(it->node);
            if (!p && it->node >= 0 && it->node < doc.count && doc.nodes[it->node].tag == T_CANVAS)
                p = canvas_of(it->node, &alpha);
            if (p && p->rgb && it->w > 0 && it->h > 0) {
                int nw,nh;
                pic_natural(it->node,p,&nw,&nh);
                web_draw_image(s,it,p,alpha,nw,nh,x,sy,ox,oy,vw,vh,&blur_budget);
            }
            continue;
        }

        if (it->kind == LK_FIELD) {
            int ck = lay_control_kind(&doc, it->node);
            int focused = (it->node == focus_node);
            u32 inside=field_plate(s,&doc,it,ck,x,sy,focused);
            if (ck==CTL_CHECK || ck==CTL_RADIO) continue;

            /* Read out of the document now rather than held from when the
               page was laid out, because typing changes it and typing does
               not lay the page out again. */
            if (focused) field_sync();
            const char *val = field_value(it->node, ck);
            field_caption(s,&doc,it,ck,x,sy,inside,val,focused,focus_field.cursor,field_anchor,&field_first);
            continue;
        }

        if (it->kind == LK_BULLET) {
            if (it->at >= 0)
                tface_draw(s, x, sy, page.text + it->at, it->color, it->face);
            else
                disc(s, x + 6, sy + it->h / 2, 3, it->color);
            continue;
        }

        if (find_item >= 0 && i >= find_item && i <= find_last && it->kind == LK_TEXT && it->at >= 0) {
            /* Behind the words rather than over them, so they stay
               readable: a find that hides what it found is a find that
               makes somebody scroll back to it. */
            rect(s, x - 2, sy - 1, tface_w(page.text + it->at, it->face) + 4,
                 tface_h(it->face) + 3, 0xFFE58F);
        }
        if (i >= sel_lo && i <= sel_hi && sel_lo >= 0 && it->at >= 0) {
            /* Across the space to the next word when it is selected too and
               on the same line, so a selection reads as one run. */
            int hw = it->w;
            if (i + 1 <= sel_hi && page.items[i + 1].kind == LK_TEXT && page.items[i + 1].y == it->y
                && page.items[i + 1].x > it->x)
                hw = page.items[i + 1].x - it->x;
            rect(s, x, sy, hw, it->h, SEL_COLOUR);
        }

        if (it->at < 0) continue;
        const char *str = page.text + it->at;
        if (host >= 0 && jd_edit_host(it->node) == host) {
            int start, end;
            int node = edit_run(it,&start,&end);
            if (node >= 0 && caret && edit.sn == node && edit.so >= start && edit.so <= end) {
                cx = x + edit_width(it,edit.so-start);
                cy = sy;
                ch = it->h;
            } else if (node >= 0 && !caret) {
                int all = edit.sn == host && edit.en == host && !edit.so && edit.eo == jd_node_len(host);
                int lo = all ? start : edit.sn == node ? edit.so :
                    jd_cmp_points(edit.sn,edit.so,node,start) <= 0 ? start : end;
                int hi = all ? end : edit.en == node ? edit.eo :
                    jd_cmp_points(edit.en,edit.eo,node,end) >= 0 ? end : start;
                if (lo < start) lo = start;
                if (hi > end) hi = end;
                if (hi > lo) {
                    int left = edit_width(it,lo-start);
                    rect(s,x+left,sy,edit_width(it,hi-start)-left,it->h,SEL_COLOUR);
                }
            }
        }

        u32 col = it->color;
        /* The link under the pointer, and only that one. A whole page of
           links changing colour at once is what happens when the hover is
           tracked by href rather than by which run it is. */
        if (it->link >= 0 && it->link == over_link) col = 0x0842A0;

        cshadow back = it->second_shadow, front = it->shadow;
        if (back.rgba >> 24) glyph_run(s, x+back.x, sy+back.y, str, back.rgba, it->face, it->ls, back.blur, 0, it->italic, 1);
        if (front.rgba >> 24) glyph_run(s, x+front.x, sy+front.y, str, front.rgba, it->face, it->ls, front.blur, 0, it->italic, 1);
        if (!(it->text_rgba >> 24)) continue;
        const litem *gradient = it->kind == LK_TEXT && it->bgi >= 0 && col == it->color ? it : 0;
        u32 rgba = col == it->color ? it->text_rgba : col | 0xff000000u;
        glyph_run(s, x, sy, str, rgba, it->face, it->ls, 0, gradient, it->italic, 0);

        if (it->under || (it->link >= 0 && it->link == over_link)) {
            /* Carried across the space to the next word when that word is
               the same link. A link underlined word by word looks like
               several links, which is what it looked like. */
            int uw = it->w;
            if (i + 1 < page.nitems && page.items[i + 1].link == it->link
                && it->link >= 0 && page.items[i + 1].y == it->y
                && page.items[i + 1].x > it->x)
                uw = page.items[i + 1].x - it->x;
            rect(s, x, sy + it->h - 1, uw, 1, col);
        }
        if (it->strike)
            rect(s, x, sy + it->h / 2, it->w, 1, col);
    }
    if (caret && !ch && (edit.sn == host || !jd_node_len(edit.sn))) {
        int x,y,w,h;
        if (box_of(host,&x,&y,&w,&h)) {
            cx = ox+x+3;
            cy = oy+y-scroll+3;
            ch = h < 20 ? h-4 : 16;
        }
    }
    if (ch > 0 && cy >= oy && cy+ch <= oy+vh && cx >= ox && cx < ox+vw)
        rect(s,cx,cy,2,ch,0x357AF3);
}

/* Paint the styled document while the parser still has scripts to run.
   Use the landed URL after redirects. Never show content that needs the
   hidden-page fallback before its scripts have had a chance to run. */
static void first_paint(int width) {
    int win=browser_win;
    if (win<0 || here.secure==URL_FILE) return;
    hover_node=-1; hover_n=0;
    find_item=-1;
    painting_preview = 1;
    relayout(width);
    painting_preview = 0;
    if (page_unhidden || !lay_words(&page)) return;
    int ww=win_width(win), wh=win_height(win);
    int vw=ww-6-UI_SCROLL_W, y=TOOLBAR_H+5, vh=wh-y-UI_ROW-5;
    u32 *px=win_surface(win);
    if (!px || vw!=width+2*UI_PAD || vh<36) return;
    surface s={px,ww,wh}, area={px+(u32)y*ww,ww,vh};
    ui_theme theme=ui_load_theme();
    fill(&s,theme.bg);
    ui_toolbar(&s,&theme,ww,TOOLBAR_H);
    char url[URL_TEXT];
    url_text(&here,url,sizeof(url));
    ui_label(&s,&theme,UI_PAD,TOOLBAR_H-UI_ROW+4,url);
    fill(&area,page.has_canvas?page.canvas:0xffffff);
    int old=scroll;
    scroll=0;
    sel_lo=sel_hi=-1;
    lay_scroll_boxes(&page,0,vh);
    draw_page(&area,3+UI_PAD,0,vw,vh);
    scroll=old;
    ui_label(&s,&theme,UI_PAD,wh-UI_ROW,"Loading scripts...");
    win_commit(win);
}


/* --- the window ----------------------------------------------------------- */

static char address[URL_TEXT];
static ui_field bar = { address, sizeof(address), 0, 0, 0, 0 };

/* The keyboard given to a control, or taken away (-1), by the reader: the
   page hears of it as blur and focus (jsdom.h, jsdom_focused). */
static void give_focus(int el) {
    focus_control(el);
    jsdom_focused(el);
    page_active = el;
}

/* Editors often own their pointer selection and cancel mousedown. Let
   them place the caret before the release and the subsequent click. */
static int edit_mouse(int node, int down, int x, int y, int ctrl, int shift, int clicks) {
    if (!jsdom_live() || jd_spent() || node < 0 || node >= doc.count || !jd_connected(node)) return 0;
    jobj *ev = jd_mouse_event(down ? "mousedown" : "mouseup",node,1,x,y,0);
    if (!ev) return 0;
    js_set(&jd_J,ev,"ctrlKey",js_bool(ctrl));
    js_set(&jd_J,ev,"shiftKey",js_bool(shift));
    js_set(&jd_J,ev,"buttons",js_num(down));
    js_set(&jd_J,ev,"detail",js_num(clicks));
    jval tv = jd_el_value(&jd_J,node);
    return jd_dispatch_to(ev,tv,tv);
}

static void edit_focus(int host, int an, int ao, int fn, int fo) {
    bar.focused = 0;
    sel_on = sel_all = 0;
    focus_control(-1);
    jsdom_focused(host);
    page_active = jsdom_active();
    if (jd_edit_active() == host && jd_edit_host(an) == host && jd_edit_host(fn) == host &&
        ao <= jd_node_len(an) && fo <= jd_node_len(fn))
        jd_sel_set(&jd_J,an,ao,fn,fo);
}

/* The popup uses only the visible rows. A large country list does not
   need a second copy in memory. Re-read it if the page changes it. */
#define PICK_ROWS 8
static int pick_x, pick_y, pick_w, pick_rows, pick_count, pick_top, pick_at;
static int pick_options[PICK_ROWS];

static ddoc *pick_document(void) {
    if (picker<0) return 0;
    ddoc *d=&doc;
    if (pick_frame>=0) {
        jframe *f=jf_get(pick_frame);
        if (!f || f->serial!=pick_serial || !f->tree || !f->interacting ||
            jsdom_active()!=pick_frame || jf_focused(f)!=picker) return 0;
        d=f->tree;
    } else if (picker!=focus_node) return 0;
    if (picker>=d->count || d->nodes[picker].tag!=T_SELECT || dom_attr(d,picker,"disabled") ||
        !dom_contains(d,d->root,picker)) return 0;
    return d;
}

static int pick_layout(int vx, int vy, int vw, int vh) {
    const ddoc *d=pick_document();
    if (!d || vh<UI_ROW+2*UI_GAP) return 0;
    int embedded=pick_frame>=0;
    int node=embedded ? pick_frame : picker;
    const litem *box=0;
    for (int j=0;j<page.nitems;j++)
        if (page.items[j].kind==(embedded ? LK_IMAGE : LK_FIELD) && page.items[j].node==node) {
            box=page.items+j;
            break;
        }
    if (!box) return 0;
    int left=vx+UI_PAD+box->x,top=vy+box->y-scroll,bw=box->w,bh=box->h;
    if (embedded) {
        jframe *f=jf_get(pick_frame);
        if (!f || picker>=f->nboxes) return 0;
        const jf_box *child=f->boxes+picker;
        int y=child->y-f->scroll_y;
        if (!child->kind || child->w<=0 || child->h<=0 || y>=bh || y+child->h<=0 ||
            child->x>=bw || child->x+child->w<=0) return 0;
        /* Draw and hit-test in the intersection of both viewports. */
        int right=left+bw, bottom=top+bh;
        if (right>vx+vw) right=vx+vw;
        if (bottom>vy+vh) bottom=vy+vh;
        if (vx<left) vx=left;
        if (vy<top) vy=top;
        vw=right-vx; vh=bottom-vy;
        left+=child->x; top+=y;
        bw=child->w; bh=child->h;
        if (vw<48 || vh<UI_ROW+2*UI_GAP || top+bh<=vy || top>=bottom ||
            left+bw<=vx || left>=right) return 0;
    }
    pick_count = 0;
    for (int i = picker; (i = dom_next_option(d,picker,i)) >= 0;) pick_count++;
    if (!pick_count) return 0;
    pick_rows = (vh-2*UI_GAP)/UI_ROW;
    if (pick_rows > PICK_ROWS) pick_rows = PICK_ROWS;
    if (pick_rows > pick_count) pick_rows = pick_count;
    if (pick_at >= pick_count) pick_at = pick_count-1;
    if (pick_top > pick_count-pick_rows) pick_top = pick_count-pick_rows;
    if (pick_top < 0) pick_top = 0;
    int i = picker;
    for (int j = 0; j < pick_top+pick_rows; j++) {
        i = dom_next_option(d,picker,i);
        if (j >= pick_top) pick_options[j-pick_top] = i;
    }
    pick_w = bw < 180 ? 180 : bw;
    if (pick_w > vw) pick_w = vw;
    pick_x = left;
    if (pick_x > vx+vw-pick_w) pick_x = vx+vw-pick_w;
    if (pick_x < vx) pick_x = vx;
    int height = pick_rows*UI_ROW+UI_GAP*2;
    pick_y = top+bh;
    if (pick_y+height > vy+vh) pick_y = top-height;
    if (pick_y < vy) pick_y = vy;
    if (pick_y+height > vy+vh) pick_y = vy+vh-height;
    return 1;
}

static void pick_open(int el,jframe *frame) {
    const ddoc *d=frame ? frame->tree : &doc;
    picker=el;
    pick_frame=frame ? frame->el : -1;
    pick_serial=frame ? frame->serial : 0;
    pick_at=dom_option_index(d,el,dom_selected_option(d,el));
    pick_top=pick_at<0 ? 0 : pick_at;
    pick_rows=1;
}

static void remove_page_attr(int i, const char *name) {
    if (jsdom_live()) { jd_attr_remove(i, name); return; }
    dnode *n = &doc.nodes[i];
    dattr *attrs = &doc.attrs[n->attr_at];
    for (int j = 0; j < n->attr_n; j++) {
        if (!w_same_fold(doc.arena+attrs[j].name, name)) continue;
        for (; j+1 < n->attr_n; j++) attrs[j] = attrs[j+1];
        n->attr_n--;
        break;
    }
}

static void pick_commit(int option, int width) {
    ddoc *d=pick_document();
    int el=picker;
    if (!d || option<0 || option>=d->count || d->nodes[option].tag!=T_OPTION ||
        dom_option_owner(d,option)!=el || dom_option_locked(d,option)) return;
    int multiple=dom_attr(d,el,"multiple")!=0;
    if (!multiple) {
        picker=-1;
        if (option==dom_selected_option(d,el)) return;
    }
    dom_set_selected(d,option,!multiple || !dom_option_marked(d,option));
    if (pick_frame>=0) {
        jframe *f=jf_get(pick_frame);
        jf_change(f);
        jf_key_event(f,el,"input",0,0);
        if (!f->stale && dom_contains(d,d->root,el)) jf_key_event(f,el,"change",0,0);
        return;
    }
    lay_hits_forget();
    if (jsdom_live()) jd_touched();
    jsdom_toggled(el);
    relayout(width);
}

static void pick_key(u32 key, int width) {
    const ddoc *d=pick_document();
    if (!d) { picker=-1; return; }
    if (key == '\n' && dom_attr(d, picker, "multiple")) {
        picker = -1;
        return;
    }
    int chosen = -1, at = 0, index = -1;
    int up = key == KEY_UP || key == KEY_LEFT, down = key == KEY_DOWN || key == KEY_RIGHT;
    for (int i = picker; (i = dom_next_option(d,picker,i)) >= 0; at++) {
        if (dom_option_locked(d,i)) continue;
        if (key == '\n' || key == ' ') {
            if (at == pick_at) { pick_commit(i, width); return; }
            continue;
        }
        if ((up && at >= pick_at) || (down && at <= pick_at)) continue;
        if (!up && !down && key != KEY_HOME && key != KEY_END) {
            if (key < 33 || key > 126) return;
            const char *label = option_text(d,i,0);
            if (!*label || w_lower(*label) != w_lower((char)key)) continue;
            if (at <= pick_at && chosen >= 0) continue;
        }
        index = at;
        chosen = i;
        if (key == KEY_HOME || down || (at > pick_at && !up && key != KEY_END)) break;
    }
    if (chosen < 0) return;
    pick_at = index;
    if (index < pick_top) pick_top = index;
    if (index >= pick_top+pick_rows) pick_top = index-pick_rows+1;
}

static void pick_draw(surface *s, const ui_theme *t, ui_input *in) {
    const ddoc *d=pick_document();
    if (!d) return;
    int height = pick_rows*UI_ROW+2*UI_GAP;
    ui_round_outline(s, pick_x, pick_y, pick_w, height, 8, t->panel, t->stroke);
    for (int j = 0; j < pick_rows; j++) {
        int y = pick_y+UI_GAP+j*UI_ROW, i = pick_options[j];
        int locked = dom_option_locked(d,i);
        int active = !locked && pick_top+j == pick_at;
        int hover = !locked && ui_hit(in, pick_x, y, pick_w, UI_ROW);
        if (active || hover)
            round_rect(s, pick_x+4, y, pick_w-10, UI_ROW, 5,
                       active ? t->accent : mix(t->panel, t->accent, 55));
        int multiple = dom_attr(d, picker, "multiple") != 0;
        if (multiple) {
            int on = dom_option_marked(d,i);
            ui_round_outline(s, pick_x+10, y+7, 12, 12, 3,
                             on ? (active ? 0xffffff : t->accent) : t->well, t->stroke);
            if (on) rect(s, pick_x+14, y+11, 4, 4, active ? t->accent : 0xffffff);
        }
        face_draw_clip(s, pick_x+(multiple ? 28 : 10), y+(UI_ROW-face_h(UI_FACE_BODY))/2, pick_x+6,
                       pick_x+pick_w-10, option_text(d,i,0),
                       locked ? t->dim : active ? 0xffffff : t->fg, UI_FACE_BODY);
    }
    if (pick_count > pick_rows) {
        int track = pick_rows*UI_ROW;
        int thumb = track*pick_rows/pick_count;
        if (thumb < 8) thumb = 8;
        rect(s, pick_x+pick_w-5, pick_y+UI_GAP+(track-thumb)*pick_top/(pick_count-pick_rows),
             3, thumb, t->dim);
    }
}

/* Tab: the keyboard to the next field drawn on the page after the one that
   has it -- something to type in or tick -- from the top when none has it
   or the last is passed. Where it is drawn, so the page can be scrolled to
   it, or -1 when the page has none. Buttons share the pointer activation path. */
static int tab_next(int backwards) {
    int i = focus_node >= 0 ? focus_node : page_active;
    if (i < 0 || i >= doc.count) i = backwards ? 0 : -1;
    for (int left = doc.count; left; left--) {
        i += backwards ? -1 : 1;
        if (i < 0) i = doc.count-1;
        if (i >= doc.count) i = 0;
        int ck = lay_control_kind(&doc, i);
        int editor = jsdom_live() && doc.nodes[i].kind == DN_ELEMENT &&
                     dom_attr(&doc,i,"contenteditable") && jd_edit_host(i) == i;
        if (!editor && ck != CTL_TEXT && ck != CTL_PASSWORD && ck != CTL_AREA && ck != CTL_CHECK && ck != CTL_RADIO && ck != CTL_SELECT && ck != CTL_BUTTON)
            continue;
        const char *tab = dom_attr(&doc, i, "tabindex");
        if (dom_attr(&doc, i, "disabled") || (tab && *tab == '-')) continue;
        if (editor) {
            int x,y,w,h;
            if (box_of(i,&x,&y,&w,&h)) {
                int p, node = edit_point(i,x,y,&p);
                edit_focus(i,node,p,node,p);
                return y;
            }
            continue;
        }
        for (int k = 0; k < page.nitems; k++)
            if (page.items[k].node == i && (page.items[k].kind == LK_FIELD ||
                                            (ck == CTL_BUTTON && lay_button_box(&doc,i)))) {
                give_focus(i);
                return page.items[k].y;
            }
    }
    return -1;
}

/* The page moved the keyboard itself (el.focus(), el.blur()): a field it
   gave it to takes what is typed next, and one it took it from gives it
   up. Never while the address bar is being typed in. Whether it moved. */
static int follow_page_focus(void) {
    if (bar.focused || !jsdom_live()) return 0;
    int a = jsdom_active();
    if (a == page_active) {
        if (!jd_caret_dirty) return 0;
        jd_caret_dirty=0;
        field_sync();
        return 1;
    }
    int was = page_active;
    page_active = a;
    int ck = a >= 0 && a < doc.count ? lay_control_kind(&doc, a) : CTL_NONE;
    if (ck == CTL_TEXT || ck == CTL_PASSWORD || ck == CTL_AREA || ck == CTL_SELECT || ck == CTL_BUTTON ||
        ck == CTL_CHECK || ck == CTL_RADIO) focus_control(a);
    else if (focus_node >= 0 && focus_node == was) focus_control(-1);
    return 1;
}

/* Set when the bar has just been clicked into, and cleared by the first
   thing typed after that.
 *
 * Clicking an address bar and typing replaces what was there, which is what
 * every browser does and the only reason anybody can change an address
 * without reaching for the backspace key sixty times. It is a selection in
 * everything but drawing: there is nothing here that can show one yet.
 *
 * It used to be set when the bar became focused, which is not the same
 * thing and is wrong in the ordinary case: the bar keeps the keyboard after
 * an address is entered, so the second address somebody types is clicked
 * into a field that already has it, no transition happens, and what they
 * type is appended to what was there. Two addresses run together into one
 * and the page does not change. */
static int bar_fresh;

static void set_address(const char *s) {
    w_copy(address, sizeof(address), s, sizeof(address));
    bar.len = w_len(address);
    bar.cursor = bar.len;
}

static const char *hash_part(const char *u) {
    while (*u && *u != '#') u++;
    return u;
}

/* Network URLs omit the fragment. Keep it in the bar and in history. */
static void attach_hash(char *url, const char *href) {
    const char *hash = hash_part(href);
    if (!*hash || *hash_part(url)) return;
    int len = w_len(url);
    if (len + w_len(hash) < URL_TEXT) w_copy(url + len, URL_TEXT - len, hash, URL_TEXT - len);
}

static void scroll_to_hash(const char *hash) {
    int el=dom_fragment(&doc,hash);
    int x,y,w,h;
    if (el==-2) scroll=0;
    else if (el>=0 && box_of(el,&x,&y,&w,&h)) script_scroll(y);
}

/* A fragment can reveal its own destination via :target. Recompute
   those boxes before scrolling. Plain jumps keep the current layout. */
static void target_changed(const char *hash) {
    int el=dom_fragment(&doc,hash), next=el>=0 ? el+1 : 0;
    if (next==doc.target) return;
    doc.target=next;
    for (int i=0;i<sheet.nsels;i++)
        if (sheet.sels[i].pseudo==PS_TARGET) { relayout(css_view_w); return; }
    for (int i=0;i<sheet.nnegs;i++)
        if (sheet.negs[i].pseudo==PS_TARGET) { relayout(css_view_w); return; }
}

static void history_event_due(jval state) {
    jobj *ev = jd_new_event(jd_evkind("PopStateEvent"), "popstate", 0, 0);
    if (!ev) return;
    js_set(&jd_J, ev, "state", state);
    js_set(&jd_J, ev, "isTrusted", js_bool(1));
    jd_dispatch_to(ev, js_from_obj(jd_J.global_obj), js_from_obj(jd_J.global_obj));
}

static void restore_location(const char *old, const char *next, int traversal) {
    url_t u;
    if (url_parse(next, &u)) { url_copy(&here, &u); base_take(); }
    jsdom_at(next);
    target_changed(hash_part(next));
    address_moved = 1;
    if (!jsdom_live() || jd_spent()) return;
    if (traversal) {
        jd_state = entry_state[hist_at];
        jd_later_native(history_event_due, jd_state, 1);
    }
    if (!w_same(hash_part(old), hash_part(next))) {
        jobj *args = js_array(&jd_J);
        if (args) {
            js_arr_push(&jd_J, args, jd_str(old));
            js_arr_push(&jd_J, args, jd_str(next));
            jd_later_native(jd_hashchange_due, js_from_obj(args), 1);
        }
    }
}

static int same_document(const char *next, int link) {
    if (hist_at < 0 || !local_entry[hist_at] || w_starts_fold(next, "about:")) return 0;
    const char *old = hist[hist_at].text, *hash = hash_part(next);
    int n = hash - next;
    if (hash_part(old) - old != n || !jd_same_n(old, next, n)) return 0;
    if (!*hash && !link) return 0; /* submitting the bar can still reload */
    if (!w_same(old, next)) {
        /* push_history can shift the array when it reaches its limit. */
        char previous[URL_TEXT];
        w_copy(previous, sizeof(previous), old, sizeof(previous));
        push_history(next);
        local_entry[hist_at] = 1;
        entry_state[hist_at] = js_null();
        jd_state = js_null();
        restore_location(previous, next, 0);
    }
    set_address(hist[hist_at].text);
    if (*hash) scroll_to_hash(hash);
    else scroll = 0;
    return 1;
}

/* Navigation always starts from the committed page, even while an
   unfinished search is in the address field. Zero reloads that entry. */
static int visit_history(int delta) {
    if (hist_at < 0 || delta < -hist_at || delta >= hist_n - hist_at) return 0;
    hist[hist_at].scroll = scroll;
    const char *old = hist[hist_at].text;
    hist_at += delta;
    set_address(hist[hist_at].text);
    bar.focused = bar_fresh = 0;
    suggest_clear();
    if (delta && local_entry[hist_at]) {
        restore_location(old, hist[hist_at].text, 1);
        scroll = hist[hist_at].scroll;
        return 0;
    }
    return 1;
}

static void set_search(const char *what) {
    char q[URL_TEXT];
    url_escape(what, q, (int)sizeof(q));

    char full[URL_TEXT];
    int w = 0;
    for (const char *p = SEARCH_PREFIX; *p && w < (int)sizeof(full) - 1; p++)
        full[w++] = *p;
    for (const char *p = q; *p && w < (int)sizeof(full) - 1; p++)
        full[w++] = *p;
    full[w] = 0;
    set_address(full);
}

/* What was typed: somewhere to go, or something to look for. A path, as
   Files hands one over or a person types it, is a file on this machine. */
static void go_or_search(const char *typed) {
    char clean[URL_TEXT];
    while (*typed && (unsigned char)*typed <= 32) typed++;
    w_copy(clean, sizeof(clean), typed, sizeof(clean));
    int n = w_len(clean);
    while (n && (unsigned char)clean[n-1] <= 32) clean[--n] = 0;
    typed = clean;
    if (!n) { set_address(START_ADDRESS); return; }
    if (w_same_fold(typed, OPTIONS_ADDRESS) || w_same_fold(typed, START_ADDRESS) || w_starts_fold(typed, HISTORY_ADDRESS)) set_address(typed);
    else if (typed[0] == '/' && typed[1] != '/') {
        char full[URL_TEXT];
        int w = 0;
        for (const char *p = "file://"; *p; p++) full[w++] = *p;
        for (const char *p = typed; *p && w < (int)sizeof(full) - 1; p++) full[w++] = *p;
        full[w] = 0;
        set_address(full);
    }
    else if (url_looks_like_address(typed)) set_address(typed);
    else set_search(typed);
}

/* --- a video's frame, alone -----------------------------------------------
 *
 * A new frame changes nothing but the pixels in its video's box, and the
 * whole page was drawn for it: on a page of any size, most of what a frame
 * cost. So when a frame is all that changed, each video's box is drawn on
 * its own, into a surface just that size -- the page's background, then
 * every item that crosses the box, in order, so what lies over the video (its
 * controls, a caption) stays over it -- and only that box is committed
 * (win_commit_rect). A box that meets the well's rounded corners or its
 * edges, or a page laid out again, is drawn whole as before. */
static u32 *frame_buf;
static int frame_cap;
static int frames_whole, frames_alone;        /* for the console, per page */

TAB_STATE_BEGIN
static int player = -1, scrub = -1;
static int jump_error, jump_len;
static char jump_text[16];
TAB_STATE_END

static int watch_picture(void) {
    if (!jd_open || player < 0 || player>=JD_MEDIA || youtube_reader || !yt_is_watch(&here)) return 0;
    jdmedia *d = &jd_media[player];
    return d->el && d->ms && !d->error && d->pic && d->pic_w > 0 && d->pic_h > 0;
}

/* A site may detach its player after requesting verification. Keep a
   path back to the real page in that case. Never click site controls
   or retry a refused request on the user's behalf. */
static int watch_blocked(void) {
    if (!theater || !watch_verify || !yt_is_watch(&here)) return 0;
    return !watch_picture() || jd_media[player].waiting || jd_media[player].seeking;
}

/* A failed jump can leave currentTime pointing into an empty gap.
   Find the latest complete ten seconds the element still has, using
   the overlap of its active tracks rather than the requested time. */
static double watch_replay_target(void) {
    if (!watch_picture()) return -1;
    double ranges[64];
    int count = jd_media_buffered(player, ranges, 32);
    for (int i = count - 1; i >= 0; i--) {
        double start = ranges[2*i+1] - 10;
        if (start >= 0 && start >= ranges[2*i]) return start;
    }
    return -1;
}

static int watch_resume(double start) {
    if (start < 0) return 0;
    jdmedia *d = &jd_media[player];
    jval at = js_num(start);
    nat_media_set_time(&jd_J, js_from_obj(d->el), &at, 1);
    if (d->paused) jd_player_command(player, JM_TOGGLE);
    /* The data is already here. Resolve the seek and restart the audio
       clock before yielding to page timers, just as the main bar does. */
    if (d->seeking) jd_media_judge(player);
    watch_notice = 0;
    return 1;
}

static int watch_replay(void) { return watch_resume(watch_replay_target()); }

/* A long video can compress a minute of available media to a few pixels
   on the main bar. Expand one continuous range here. Never map clicks
   across a gap, or to the exclusive end of the buffered interval. */
typedef struct { double start, end; int x, y, width; } watch_range;

static int watch_available(watch_range *area, int x, int y, int w, int h) {
    if (w < 390 || h < 222 || !watch_picture()) return 0;
    double ranges[64];
    int count = jd_media_buffered(player, ranges, 32);
    double longest = 0;
    for (int i = count-1; i >= 0; i--) {
        double a = ranges[2*i], b = ranges[2*i+1];
        if (!(a >= 0 && b < 3600000 && b-a > longest)) continue;
        longest = b-a;
        area->start = a;
        area->end = b;
    }
    if (longest < 2) return 0;
    area->width = w < 610 ? w-68 : 542;
    area->x = x+(w-area->width)/2;
    area->y = y+h/2+84;
    return 1;
}

/* At most HHH:MM:SS, for positions below a thousand hours. */
static int player_time(char *out, int sec) {
    int n = 0;
    if (sec >= 3600) {
        number_into(out, sec / 3600);
        n = strlen(out);
        out[n++] = ':';
        sec %= 3600;
        if (sec < 600) out[n++] = '0';
    }
    number_into(out+n, sec / 60);
    n += strlen(out+n);
    out[n++] = ':';
    out[n++] = '0' + sec % 60 / 10;
    out[n++] = '0' + sec % 10;
    out[n] = 0;
    return n;
}

static void watch_message(surface *s,int x,int y,int w,int h) {
    rect(s,x,y,w,h,0x141720);
    if (w<250 || h<84) {
        face_centred(s,x,y,w,h,"Open page",0xffffff,UI_FACE_BODY);
        return;
    }
    int mid=y+h/2;
    face_centred(s,x,mid-40,w,23,"YouTube needs verification",0xffffff,UI_FACE_BODY);
    if (w>=380 && h>=128)
        face_centred(s,x,mid-15,w,21,"Open the page to check for a prompt.",0xbcc8e0,UI_FACE_BODY);
    int row=mid+(h>=128 ? 16 : 4);
    int replay = w >= 370 && watch_replay_target() >= 0;
    int left = x+w/2 - (replay ? 171 : 112);
    const char *label[] = {"Open page", "Reload video", "Replay 10s"};
    for (int i = 0; i < 2 + replay; i++) {
        rect(s,left+118*i,row,106,30,i ? 0x343947 : 0x435cbf);
        face_centred(s,left+118*i,row,106,30,label[i],0xffffff,UI_FACE_BODY);
    }
    watch_range area;
    if (watch_available(&area,x,y,w,h)) {
        char from[16], to[16];
        player_time(from, (int)area.start);
        player_time(to, (int)area.end);
        face_centred(s,area.x-22,area.y-27,78,22,from,0xbcc8e0,UI_FACE_BODY);
        face_centred(s,area.x+area.width-56,area.y-27,78,22,to,0xbcc8e0,UI_FACE_BODY);
        face_centred(s,area.x,area.y-27,area.width,22,"Click to replay buffered video",0xe1e7f9,UI_FACE_BODY);
        rect(s,area.x,area.y-3,area.width,6,0x748fee);
        rect(s,area.x,area.y-5,3,10,0xd6e0ff);
        rect(s,area.x+area.width-3,area.y-5,3,10,0xd6e0ff);
    }
}

/* One viewport for the live frame and its hit target. Leave page mode
   available for the site's menus, captions and other controls. */
static void theater_frame(surface *s, int x, int y, int w, int h) {
    jdmedia *d = &jd_media[player];
    if (x < 0 || y < 0 || x + w > s->w || y + h > s->h || w <= 0 || h <= 0) return;
    if (watch_verify && (d->waiting || d->seeking)) {
        watch_message(s,x,y,w,h);
        return;
    }
    int dw = w, dh = (int)((long long)w * d->pic_h / d->pic_w);
    if (dh > h) { dh = h; dw = (int)((long long)h * d->pic_w / d->pic_h); }
    if (dw <= 0 || dh <= 0) return;
    theater_started = 1;
    /* Only clear the letterbox bars. A full clear followed by a division
       per pixel cost more than decoding some low resolution frames. */
    int left = (w - dw) / 2, top = (h - dh) / 2;
    if (w > dw) {
        rect(s, x, y, left, h, 0);
        rect(s, x + left + dw, y, w - dw - left, h, 0);
    }
    if (h > dh) {
        rect(s, x, y, w, top, 0);
        rect(s, x, y + top + dh, w, h - dh - top, 0);
    }
    x += left;
    y += top;
    int last = -1;
    for (int j = 0; j < dh; j++) {
        int sy = j * d->pic_h / dh;
        u32 *out = s->px + (y + j) * s->w + x;
        if (sy == last) {
            memcpy(out,out-s->w,(u64)dw*4);
            continue;
        }
        last = sy;
        const u8 *q = d->pic + 3 * sy * d->pic_w;
        int phase = 0, step = 3 * (d->pic_w / dw), rem = d->pic_w % dw;
        for (int i = 0; i < dw; i++) {
            out[i] = ((u32)q[0] << 16) | ((u32)q[1] << 8) | q[2];
            q += step;
            phase += rem;
            if (phase >= dw) { phase -= dw; q += 3; }
        }
    }
}

/* Keep buffered playback and outstanding sockets moving during large
   scripts. Only progress jobs whose storage belongs to the browser.
   No page callbacks, event dispatch or layout until the VM returns. */
static int movie_win, movie_slot = -1, movie_due;
static double movie_limit;
static int movie_credit;

static void movie_progress(surface *s);

/* Collection can outlast a sound buffer. Refill from already decoded or
   demuxed samples only. Never allocate a JS object, touch the DOM, draw
   a window, dispatch an event or pump the network from the collector. */
static void movie_sound_poll(void *context) {
    static int due;
    if (context != &jd_J || movie_slot < 0 || movie_slot != jd_media_sound_owner) return;
    int now = ticks();
    if (now < due) return;
    due = now + 5;
    media_t *m = &jd_media[movie_slot].m;
    if (m->playing && m->a_open && !m->no_sound && !m->ended && media_clock(m) < movie_limit)
        media_sound_step(m);
}

static void movie_poll(void *context) {
    /* A long module load can outlive a second socket's send window. */
    if (context != &jd_J || !jd_open || (!theater && !jd_J.wasm_depth)) return;
    int now = ticks();
    static int net_due, cursor;
    if (now>=net_due) {
        net_due=now+2;
        for (int i=0;i<ASK_SLOTS;i++) {
            ask_t *a=&asks[cursor];
            cursor=(cursor+1)%ASK_SLOTS;
            if (!a->used || (a->job.state!=WJ_READING && a->job.state!=WJ_CONNECTING)) continue;
            web_job_step(&a->job);
            break;
        }
    }
    if (!theater) return;
    /* A slow frame should never delay a refill until another frame is due. */
    movie_sound_poll(context);
    if (movie_slot < 0 || movie_slot!=player || player!=jd_media_sound_owner ||
        now<movie_due || !watch_picture()) return;
    movie_due = now + 2;
    jdmedia *d = &jd_media[player];
    media_t *m = &d->m;
    if (!m->playing || d->paused || d->seeking || m->seek_picture || !m->a_open ||
        m->on_picture || m->no_sound || m->ended || media_clock(m) >= movie_limit) return;
    double at = media_clock(m);
    if (at > m->position && at < movie_limit) m->position = at;
    int frame = media_video_step(m);
    if (frame) {
        /* A rendition change queues a resize notification. Keep feeding
           sound and pictures until the interpreter can dispatch it. */
        jd_video_present(player);
        int w = win_width(movie_win), h = win_height(movie_win);
        surface s = {win_surface(movie_win), w, h};
        int y = TOOLBAR_H + 3, height = h-y-UI_ROW-3;
        if (s.px && w > 6 && height > 0) {
            theater_frame(&s, 3, y, w-6, height);
            win_commit_rect(movie_win, 3, y, w-6, height);
            movie_progress(&s);
        }
    }
    /* Charge neither the decoder nor the display copy to the running
       script. The credit is bounded and never applies to parser time. */
    int elapsed=ticks()-now;
    /* If decoding alone used the frame interval, the next interpreter
       poll used to immediately start another decode. Leave the page time
       to finish requests and supply the next fragments. */
    if (elapsed >= 2) movie_due = now + elapsed + 1;
    if (elapsed>movie_credit) elapsed=movie_credit;
    if (elapsed>0 && jd_J.steps) {
        jd_J.run_since+=elapsed;
        movie_credit-=elapsed;
    }
}

static int draw_video_frames(surface *win_s, int win, int view_x, int view_y, int view_w, int view_h, u32 well) {
    if (view_x < 0 || view_y < 0 || view_x+view_w+UI_SCROLL_W > win_s->w ||
        view_y+view_h > win_s->h) return -1;
    if (theater && watch_picture()) {
        theater_frame(win_s, view_x, view_y, view_w + UI_SCROLL_W, view_h);
        win_commit_rect(win, view_x, view_y, view_w + UI_SCROLL_W, view_h);
        return 1;
    }
    int drawn = 0;
    int ix0 = view_x + 2, ix1 = view_x + view_w + UI_SCROLL_W - 2;
    int iy0 = view_y + 2, iy1 = view_y + view_h - 2;
    /* A filter can sample beyond a partial video repaint. Collect
       the affected viewport bounds once for all moving images. */
    int l=ix1,r=ix0,t=iy1,b=iy0;
    for (int i=0;i<page.nitems;i++) {
        const litem *it=page.items+i;
        if (it->kind!=LK_BOX || !it->backdrop || (it->has_bg && !it->bgt)) continue;
        int x=view_x+UI_PAD+it->x,y=iy0+it->y-scroll;
        if (x>=ix1 || y>=iy1 || x+it->w<=ix0 || y+it->h<=iy0) continue;
        if (x<l) l=x;
        if (y<t) t=y;
        if (x+it->w>r) r=x+it->w;
        if (y+it->h>b) b=y+it->h;
    }
    for (int i = 0; i < page.nitems; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_IMAGE || it->node < 0 || it->node >= doc.count || !lay_painted(doc.nodes[it->node].tag)
            || doc.nodes[it->node].tag == T_IFRAME) continue;
        int rx = view_x + UI_PAD + it->x, ry = view_y + 2 + it->y - scroll, rw = it->w, rh = it->h;
        if (rx < ix0) { rw -= ix0 - rx; rx = ix0; }
        if (ry < iy0) { rh -= iy0 - ry; ry = iy0; }
        if (rx + rw > ix1) rw = ix1 - rx;
        if (ry + rh > iy1) rh = iy1 - ry;
        if (rw <= 0 || rh <= 0) continue;                  /* scrolled out of sight */
        if (l<rx+rw && t<ry+rh && r>rx && b>ry) return -1;
        /* Not where the well's corners are rounded. */
        if ((ry < iy0 + 8 || ry + rh > iy1 - 8) && (rx < ix0 + 8 || rx + rw > ix1 - 8)) return -1;
        if (rw * rh > frame_cap) {
            if (frame_buf) free(frame_buf);
            frame_buf = (u32 *)malloc((u64)rw * rh * 4);
            frame_cap = frame_buf ? rw * rh : 0;
            if (!frame_buf) return -1;
        }
        surface fs = { frame_buf, rw, rh };
        rect(&fs, 0, 0, rw, rh, page.has_canvas ? page.canvas : well);
        /* The box's top made the surface's: the page as drawn, moved up. */
        int keep = scroll;
        scroll += ry - (view_y + 2);
        draw_x0 = 0;
        draw_x1 = rw;
        draw_page(&fs, view_x + UI_PAD - rx, 0, view_w + rx - (view_x + UI_PAD), rh);
        draw_x0 = -0x7FFFFFFF;
        draw_x1 = 0x7FFFFFFF;
        scroll = keep;
        for (int y = 0; y < rh; y++) {
            u32 *d = win_s->px + (u32)(ry + y) * win_s->w + rx;
            memcpy(d,frame_buf+y*rw,(u64)rw*4);
        }
        win_commit_rect(win, rx, ry, rw, rh);
        drawn++;
    }
    return drawn;
}

/* Asleep until something arrives for the window, the page has a timer due or
   a request waiting, or something drawn is due to change -- rather than
   looking sixty times a second at a page nobody is touching. */
/* What the console is told of a page once it is all there: where it
   landed, its title and the status. */
TAB_STATE_BEGIN
static char announce_at[URL_TEXT];
static int  announce_owed, pics_relayout, pics_laid_at;
TAB_STATE_END

/* Another browser, on an address or (0) the start page: a program of its
   own, so each window's page, scripts and memory are its own, and closing
   one leaves the rest. */
static void open_window(const char *address) {
    if (private_tab) {
        tab_request = TAB_PRIVATE;
        if (address) w_copy(tab_url, URL_TEXT, address, URL_TEXT);
        return;
    }
    /* "browser window:", not "browser:": a line that begins "browser: " is
       a page that finished arriving, and harnesses count them so
       (sitecheck, browsercheck). */
    if (spawn_arg("/bin/browser", address) < 0) {
        say("a new window could not be started", 0);
        puts("browser window: a new one could not be started\n");
        return;
    }
    say("opened in a new window: ", address ? address : START_ADDRESS);
    puts("browser window: a new one for ");
    puts(address ? address : START_ADDRESS);
    putc('\n');
}

/* A link followed, from a click or the right button's menu: a stream to the
   player (play.c, a program of its own, so the page stays where it is and
   the stream's waiting is not its), one of the browser's own pages only from
   another of them (a site's link cannot forget the history), anything else
   to the address it was joined to. Whether there is a page to load. */
static int follow_link(const char *href, const char *joined) {
    if (youtube_reader && w_same(href, "#zelr-watch")) {
        site_readers_off = 1;
        watch_click = 1;
        return 1;
    }
    if (w_starts_fold(href, "play:")) {
        if (spawn_arg("/bin/play", href + 5) < 0) puts("browser: the player could not be started\n");
        return 0;
    }
    if (w_starts_fold(href, "about:") && hist_at >= 0 && w_starts_fold(hist[hist_at].text, "about:")) {
        if (w_same_fold(hist[hist_at].text, START_ADDRESS) && w_same(href, START_ADDRESS "?private")) {
            tab_request = TAB_PRIVATE;
            return 0;
        }
        if (w_same_fold(hist[hist_at].text, OPTIONS_ADDRESS)) {
            hist[hist_at].scroll = scroll;
            if (w_same(href, OPTIONS_ADDRESS "?clear")) { data_action = DATA_CONFIRM; return 1; }
            if (data_action == DATA_CONFIRM && w_same(href, OPTIONS_ADDRESS "?confirm")) {
                clear_site_data();
                data_action = DATA_CLEARED;
                return 1;
            }
            data_action = DATA_IDLE;
            if (w_same(href, OPTIONS_ADDRESS "?cancel")) return 1;
            if (!private_tab) {
                if (w_same(href, OPTIONS_ADDRESS "?save")) {
                    data_action = prefs_save() ? PREF_SAVED : PREF_FAILED;
                    return 1;
                }
                if (w_same(href, OPTIONS_ADDRESS "?reset")) {
                    remember_visits = ck_partitioned = links_in_tabs = 1;
                    default_px = 16;
                    return 1;
                }
                if (w_same(href, OPTIONS_ADDRESS "?smaller")) { if (default_px > 10) default_px -= 2; return 1; }
                if (w_same(href, OPTIONS_ADDRESS "?larger")) { if (default_px < 28) default_px += 2; return 1; }
                if (w_same(href, OPTIONS_ADDRESS "?links")) { links_in_tabs = !links_in_tabs; return 1; }
                if (w_same(href, OPTIONS_ADDRESS "?visits")) {
                    remember_visits = !remember_visits;
                    recent_clear();
                    return 1;
                }
            }
            if (w_same(href, OPTIONS_ADDRESS "?cookies")) { ck_partitioned = !ck_partitioned; return 1; }
            if (w_same(href, OPTIONS_ADDRESS "?private")) { tab_request = TAB_PRIVATE; return 0; }
        }
        set_address(href);
        push_history(href);
        return 1;
    }
    if (!joined || !joined[0]) return 0;
    char full[URL_TEXT];
    w_copy(full, sizeof(full), joined, sizeof(full));
    attach_hash(full, href);
    if (same_document(full, 1)) return 0;
    joined = full;
    watch_click = 1;
    set_address(joined);
    push_history(joined);
    nav_from_here();
    return 1;
}

/* --- the right button's menu -----------------------------------------------
 *
 * What is under the pointer decides what it offers: a link (open it, open it
 * in a window of its own, copy its address, save what it links to), a
 * picture (open it, copy its address, save it), and always the page (back,
 * forward, reload, save it, copy its address). What a row acts on is taken
 * as the menu opens, because the page can be laid out again under it before
 * a row is chosen and a link's number is then another link's. The page
 * hears contextmenu first and may keep the press for a menu of its own
 * (jsdom_context_menu).
 *
 * The rows are said on the console as it opens ("browser menu: open the
 * link; ...") and what a row did once chosen ("browser menu: copied ..."),
 * which is how menucheck.py finds a row and knows what it did. */

enum { MA_LINK_OPEN, MA_LINK_WINDOW, MA_LINK_COPY, MA_LINK_SAVE, MA_LINK_TAB,
       MA_PIC_OPEN, MA_PIC_COPY, MA_PIC_SAVE,
       MA_BACK, MA_FORWARD, MA_RELOAD, MA_PAGE_SAVE, MA_PAGE_COPY,
       MA_SEL_COPY, MA_SEL_LOOKUP, MA_NEW, MA_PRIVATE, MA_DUPLICATE,
       MA_REOPEN, MA_SWITCH, MA_CLOSE, MA_SEARCH_TABS, MA_COUNT };
static const char *const MENU_LABEL[MA_COUNT] = {
    "open the link", "open it in a new window", "copy the link's address", "save what it links to", "open in a new tab",
    "open the picture", "copy the picture's address", "save the picture",
    "back", "forward", "reload", "save the page", "copy the page's address",
    "copy", "look it up", "New regular tab", "New private tab", "Duplicate tab",
    "Reopen closed tab", "Switch to tab", "Close tab", "Search open tabs",
};
static int menu_tab;
static int  menu_open, menu_x, menu_y, menu_n, menu_w;
static int  menu_swallow;              /* the release after a press that put it away */
static int  menu_act[MA_COUNT];
static const char *menu_rows[MA_COUNT];
static char menu_href[URL_TEXT];       /* the link as the page wrote it */
static char menu_link[URL_TEXT];       /* and joined to the page */
static char menu_pic[URL_TEXT];

static void menu_add(int act) {
    if (menu_n >= MA_COUNT) return;
    menu_act[menu_n] = act;
    menu_rows[menu_n++] = MENU_LABEL[act];
}

/* Where it is drawn: where it was asked for, pulled in from the window's
   edges as ui_menu pulls it. */
static void menu_place(int w, int h, int *x, int *y) {
    int mh = menu_n * UI_ROW + UI_GAP * 2;
    *x = menu_x + menu_w > w ? w - menu_w : menu_x;
    *y = menu_y + mh > h ? h - mh : menu_y;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
}

static void menu_show(int x, int y) {
    /* As wide as its longest row in the toolkit's face, and a little. */
    menu_w = 160;
    for (int i = 0; i < menu_n; i++) {
        int rw = face_w(menu_rows[i], UI_FACE_BODY) + UI_PAD * 3;
        if (rw > menu_w) menu_w = rw;
    }
    menu_x = x;
    menu_y = y;
    menu_open = 1;
    puts("browser menu: ");
    for (int i = 0; i < menu_n; i++) {
        if (i) puts("; ");
        puts(menu_rows[i]);
    }
    putc('\n');
}

static void tab_menu(int target, int x, int y) {
    menu_tab = target;
    menu_n = 0;
    suggest_clear();
    if (target != tab_index) {
        menu_add(MA_SWITCH);
        menu_add(MA_CLOSE);
    } else {
        if (tab_count < TAB_MAX) {
            menu_add(MA_NEW);
            menu_add(MA_PRIVATE);
            menu_add(MA_DUPLICATE);
            if (!private_tab && recent_count) menu_add(MA_REOPEN);
        }
        menu_add(MA_RELOAD);
        menu_add(MA_CLOSE);
        menu_add(MA_SEARCH_TABS);
    }
    menu_show(x, y);
}

static void menu_build(int li, int node, int x, int y) {
    menu_n = 0;
    menu_href[0] = menu_link[0] = menu_pic[0] = 0;
    url_t u;
    /* Words selected come first: copied, or looked up as a search is. */
    sel_range();
    if (sel_lo >= 0) {
        menu_add(MA_SEL_COPY);
        menu_add(MA_SEL_LOOKUP);
    }
    if (li >= 0) {
        w_copy(menu_href, sizeof(menu_href), page.text + page.links[li].href, sizeof(menu_href));
        if (link_target(li, &u)) { url_text(&u, menu_link, sizeof(menu_link)); attach_hash(menu_link, menu_href); }
        int play = w_starts_fold(menu_href, "play:"), about = w_starts_fold(menu_href, "about:");
        if (play || menu_link[0]) menu_add(MA_LINK_OPEN);
        if (!play && !about && menu_link[0]) {
            if (!private_tab) menu_add(MA_LINK_WINDOW);
            menu_add(MA_LINK_COPY);
            menu_add(MA_LINK_SAVE);
            menu_add(MA_LINK_TAB);
        }
    }
    /* The picture the page draws there, from the source it chose (srcset,
       a lazy loader's data-src); one written into the page as data has no
       address to give. */
    if (node >= 0 && node < doc.count && doc.nodes[node].kind == DN_ELEMENT && doc.nodes[node].tag == T_IMG) {
        const char *s = pic_source(node);
        if (s && !w_starts_fold(s, "data:") && url_join(&base, s, &u)) {
            url_text(&u, menu_pic, sizeof(menu_pic));
            menu_add(MA_PIC_OPEN);
            menu_add(MA_PIC_COPY);
            menu_add(MA_PIC_SAVE);
        }
    }
    if (hist_at > 0) menu_add(MA_BACK);
    if (hist_at + 1 < hist_n) menu_add(MA_FORWARD);
    menu_add(MA_RELOAD);
    /* save_page keeps neither the browser's own pages nor a file. */
    if (hist_at >= 0 && !w_starts_fold(hist[hist_at].text, "about:")
        && !w_starts_fold(hist[hist_at].text, "file:"))
        menu_add(MA_PAGE_SAVE);
    if (hist_at >= 0) menu_add(MA_PAGE_COPY);
    menu_show(x, y);
}

static void menu_copy(const char *what, const char *addr) {
    clip_set(addr, w_len(addr));
    say("copied ", what);
    puts("browser menu: copied ");
    puts(addr);
    putc('\n');
}

/* What an address holds, kept in the downloads folder without going to it:
   a picture, or what a link links to. Asked for as the page would ask for
   it and saved as a download followed to is (a stretch at a time past what
   one answer holds), and said the same way. */
static void save_address(const char *addr) {
    if (!replybuf) { say("Out of memory for this download", 0); return; }
    url_t u;
    response_t r;
    char name[96], path[160];
    int rc = -1;
    if (url_parse(addr, &u)) {
        web_accept = "*/*";
        rc = web_get(&u, replybuf, REPLY_MAX, &r);
        web_accept = 0;
    }
    if (rc <= 0 || rc >= 400 || r.cut) {
        say("it could not be asked for to save it: ", addr);
        puts("browser menu: not saved: ");
        puts(addr);
        putc('\n');
        return;
    }
    download_name(&r, &u, name, (int)sizeof(name));
    int got = r.truncated ? save_download_rest(&u, &r, name, path, (int)sizeof(path))
                          : save_download(r.body, r.len, name, path, (int)sizeof(path));
    if (got < 0) {
        say(got == DOWNLOAD_NO_NAME ? "not saved, no free name: " : "not saved: ", name);
        puts("browser menu: not saved: ");
        puts(name);
        putc('\n');
        return;
    }
    char n[16], said[240];
    number_into(n, got);
    int w = 0;
    for (const char *p = path; *p && w < 160; p++) said[w++] = *p;
    for (const char *p = ", "; *p; p++) said[w++] = *p;
    for (const char *p = n; *p; p++) said[w++] = *p;
    for (const char *p = " bytes, read back the same"; *p; p++) said[w++] = *p;
    said[w] = 0;
    say("saved ", said);
    puts("browser menu: saved ");
    puts(said);
    putc('\n');
    char told[160];
    int k = 0;
    for (const char *p = "saved "; *p; p++) told[k++] = *p;
    for (const char *p = name; *p && k < 80; p++) told[k++] = *p;
    for (const char *p = " in " DOWNLOADS; *p; p++) told[k++] = *p;
    told[k] = 0;
    desktop_notice(told);
}

/* A row chosen. Whether there is a page to load. */
static void switch_open(void);

static int menu_do(int act) {
    switch (act) {
    case MA_SEARCH_TABS: switch_open(); return 0;
    case MA_NEW:         tab_request = TAB_NEW; return 0;
    case MA_PRIVATE:     tab_request = TAB_PRIVATE; return 0;
    case MA_DUPLICATE:   tab_request = TAB_DUPLICATE; return 0;
    case MA_REOPEN:      tab_request = TAB_REOPEN; return 0;
    case MA_SWITCH:      tab_request = menu_tab; return 0;
    case MA_CLOSE:       tab_request = menu_tab == tab_index ? TAB_CLOSE : TAB_DISMISS; return 0;
    case MA_LINK_OPEN:   return follow_link(menu_href, menu_link);
    case MA_LINK_WINDOW: open_window(menu_link); return 0;
    case MA_LINK_TAB:
        tab_request = private_tab ? TAB_PRIVATE : TAB_NEW;
        w_copy(tab_url, URL_TEXT, menu_link, URL_TEXT);
        return 0;
    case MA_LINK_COPY:   menu_copy("the link's address", menu_link); return 0;
    case MA_LINK_SAVE:   save_address(menu_link); return 0;
    case MA_PIC_OPEN:    return follow_link(menu_pic, menu_pic);
    case MA_PIC_COPY:    menu_copy("the picture's address", menu_pic); return 0;
    case MA_PIC_SAVE:    save_address(menu_pic); return 0;
    case MA_BACK:
    case MA_FORWARD:     return visit_history(act == MA_BACK ? -1 : 1);
    case MA_RELOAD:      return visit_history(0);
    case MA_PAGE_SAVE:   save_page(); return 0;
    case MA_PAGE_COPY:
        if (hist_at >= 0) menu_copy("the page's address", hist[hist_at].text);
        return 0;
    case MA_SEL_COPY:
        sel_range();
        if (sel_lo >= 0) sel_copy();
        return 0;
    case MA_SEL_LOOKUP: {
        static char q[200];
        sel_range();
        int n = sel_text(q, (int)sizeof(q), 0);
        for (int i = 0; i < n; i++) if (q[i] == '\n') q[i] = ' ';
        if (n <= 0) return 0;
        puts("browser menu: looked up ");
        puts(q);
        putc('\n');
        set_search(q);
        push_history(address);
        return 1;
    }
    }
    return 0;
}

static void announce_page(void) {
    if (announce_owed) hs_note(announce_at, title);
    announce_owed = 0;
    puts("browser: ");
    puts(announce_at);
    puts(" -- ");
    puts(title);
    puts(" -- ");
    puts(status);
    putc('\n');
}

/* Capture the link caption at click time. The next round of page scripts
   can remove the link before the background tab is created. */
static void tab_queue(int link, const char *address) {
    tab_request = TAB_BACKGROUND;
    w_copy(tab_url, URL_TEXT, address, URL_TEXT);
    int n = 0, cap = (int)sizeof(tab_label);
    for (int i = 0; !private_tab && i < page.nitems && n < cap-2; i++) {
        const litem *it = &page.items[i];
        if (it->kind != LK_TEXT || it->link != link || it->at < 0) continue;
        const char *p = page.text + it->at;
        if (!*p) continue;
        if (n) tab_label[n++] = ' ';
        while (*p && n < cap-1) tab_label[n++] = *p++;
    }
    tab_label[n] = 0;
}

/* An inactive tab owns its history and session. Never touch the live
   renderer when closing a neighbour or rearranging the strip. */
static void tab_clear_draft(browser_tab *tab) {
    if (!tab->draft) return;
    memset(tab->draft, 0, w_len(tab->draft));
    free(tab->draft);
    tab->draft = 0;
}

/* Demand-paged backing for one document. JS objects and the document
   trees are never copied. Only the active renderer roots move, while no
   script, GC or network callback is on the stack. */
extern u8 __tab_init_lo[], __tab_init_hi[], __tab_zero_lo[], __tab_zero_hi[];
static u8 *initial_roots;
static u64 init_bytes, zero_bytes;

typedef struct tab_world {
    ddoc tree, flat;
    csheet styles;
    ldoc layout;
    char html[SRC_MAX], arena[DOC_ARENA], vars[LAY_ARENA];
    char top[URL_HOST], ref[URL_TEXT];
    int files, policy, layout_used, paused[JD_MEDIA];
    u64 stored;
    u8 roots[];
} tab_world;

/* The engine has large, mostly unused tables. Compact the occupied
   blocks so a small page does not commit nine MiB on each switch. */
#define TAB_BLOCK 4096
static u64 world_blocks(void) { return (zero_bytes + TAB_BLOCK - 1) / TAB_BLOCK; }
static u64 world_size(void) { return sizeof(tab_world) + init_bytes + world_blocks() + zero_bytes; }

static tab_world *world_new(void) {
    return map(world_size(), PROT_READ | PROT_WRITE);
}

static void world_store(tab_world *w) {
    memcpy(w->roots, __tab_init_lo, init_bytes);
    u8 *used = w->roots + init_bytes, *packed = used + world_blocks();
    u64 n = 0;
    for (u64 off = 0; off < zero_bytes; off += TAB_BLOCK) {
        u64 len = zero_bytes - off < TAB_BLOCK ? zero_bytes - off : TAB_BLOCK;
        const u8 *block = __tab_zero_lo + off;
        u64 bits = 0, i = 0;
        typedef u64 word __attribute__((may_alias));
        for (; i + 8 <= len; i += 8) bits |= *(const word *)(block + i);
        for (; i < len; i++) bits |= block[i];
        used[off / TAB_BLOCK] = !!bits;
        if (bits) { memcpy(packed + n, block, len); n += len; }
    }
    if (n < w->stored) {
        u64 first = ((u64)(packed+n)+4095) & ~4095ull;
        u64 end = ((u64)(packed+w->stored)+4095) & ~4095ull;
        if (end > first) discard_pages((void *)first, end-first);
    }
    w->stored = n;
    w_copy(w->top, sizeof(w->top), ck_top, sizeof(ck_top));
    w_copy(w->ref, sizeof(w->ref), web_referrer_from, sizeof(web_referrer_from));
    w->policy = web_referrer_policy;
    w->files = web_files_ok;
    w->layout_used = lay_arena_used;
}

static void world_enter(tab_world *w, int live) {
    /* Session storage is moved by tab_activate, local storage by the
       private/regular boundary. Neither belongs to the document. */
    jstore stores[] = {jd_stores[0], jd_stores[1]};
    memcpy(__tab_init_lo, live ? w->roots : initial_roots, init_bytes);
    if (live || doc_mem) memset(__tab_zero_lo, 0, zero_bytes);
    if (live) {
        const u8 *used = w->roots + init_bytes, *packed = used + world_blocks();
        for (u64 off = 0; off < zero_bytes; off += TAB_BLOCK) {
            if (!used[off / TAB_BLOCK]) continue;
            u64 len = zero_bytes - off < TAB_BLOCK ? zero_bytes - off : TAB_BLOCK;
            memcpy(__tab_zero_lo + off, packed, len);
            packed += len;
        }
    }
    jd_stores[0] = stores[0];
    jd_stores[1] = stores[1];
    src = w->html;
    doc_mem = &w->tree;
    flat_mem = &w->flat;
    sheet_mem = &w->styles;
    page_mem = &w->layout;
    lay_arena = w->vars;
    lay_arena_used = w->layout_used;
    if (!live) dom_use_arena(doc_mem, w->arena, DOC_ARENA);
    w_copy(ck_top, sizeof(ck_top), w->top, sizeof(w->top));
    w_copy(web_referrer_from, sizeof(web_referrer_from), w->ref, sizeof(w->ref));
    web_referrer_policy = w->policy;
    web_files_ok = w->files;
}

static int world_start(void) {
    init_bytes = (u64)__tab_init_hi - (u64)__tab_init_lo;
    zero_bytes = (u64)__tab_zero_hi - (u64)__tab_zero_lo;
    if (!init_bytes || !zero_bytes) return 0;
    initial_roots = malloc(init_bytes);
    if (!initial_roots) return 0;
    memcpy(initial_roots, __tab_init_lo, init_bytes);
    tab_world *w = world_new();
    if (!w) return 0;
    tabs[0].world = w;
    world_enter(w, 0);
    return 1;
}

static void world_pause(tab_world *w) {
    asks_hang_up_idle(1);
    for (int i = 0; i < JD_MEDIA; i++) {
        media_t *m = &jd_media[i].m;
        w->paused[i] = m->playing;
        if (m->playing) media_pause(m);
    }
    world_store(w);
}

static void world_resume(tab_world *w) {
    for (int i = 0; i < JD_MEDIA; i++) {
        if (w->paused[i]) media_play(&jd_media[i].m);
        w->paused[i] = 0;
    }
}

/* Closing an inactive tab runs its normal destructors, then restores
   the active roots without pausing or restarting the foreground player. */
static void world_dispose(int index) {
    tab_world *w = tabs[index].world;
    if (!w) return;
    tab_world *active = tabs[tab_index].world;
    if (index != tab_index) {
        world_store(active);
        world_enter(w, 1);
        for (int i = 0; i < JD_MEDIA; i++) jd_media[i].m.no_sound = 1;
    }
    pics_drop();
    jsdom_close();
    ahead_drop();
    asks_drop_all();
    links_forget();
    free(js_gc_stack);
    free(jc_svg_scratch);
    if (index != tab_index) world_enter(active, 1);
    unmap(w, world_size());
    tabs[index].world = 0;
}

static void tab_remove(int index) {
    browser_tab *gone = &tabs[index];
    world_dispose(index);
    if (gone->priv) private_count--;
    else recent_save(gone);
    tab_clear_draft(gone);
    tab_dispose_store(&gone->session);
    if (gone->entries == first_history) memset(first_history, 0, sizeof(first_history));
    else {
        if (gone->priv) memset(gone->entries, 0, sizeof(first_history));
        free(gone->entries);
    }
    tab_count--;
    for (int i = index; i < tab_count; i++) memcpy(&tabs[i], &tabs[i+1], sizeof(browser_tab));
    tabs[tab_count] = (browser_tab){0};
    if (index < tab_index) tab_index--;
    if (!private_count && !private_tab) {
        spare_partition = 1;
        memset(spare_jar, 0, sizeof(spare_jar));
        tab_dispose_store(&spare_local);
    }
}

static void tab_move(int from, int to) {
    if (from == to) return;
    browser_tab moved;
    memcpy(&moved, &tabs[from], sizeof(moved));
    int step = from < to ? 1 : -1;
    for (int i = from; i != to; i += step)
        memcpy(&tabs[i], &tabs[i+step], sizeof(moved));
    memcpy(&tabs[to], &moved, sizeof(moved));
    if (tab_index == from) tab_index = to;
    else if (from < tab_index && tab_index <= to) tab_index--;
    else if (to <= tab_index && tab_index < from) tab_index++;
}

/* 1 loads a new destination, 2 changes only the strip and 3 resumes
   the page at its last event boundary without submitting a request. */
static int tab_activate(int request) {
    tab_held = tab_middle = -1;
    if (request < 0 || request == tab_index) return 0;
    if (request == TAB_DISMISS) {
        if (menu_tab < 0 || menu_tab >= tab_count || menu_tab == tab_index) return 0;
        tab_remove(menu_tab);
        return 2;
    }
    int reopen = request == TAB_REOPEN;
    int duplicate = request == TAB_DUPLICATE;
    if (duplicate && hist_at < 0) return 0;
    if (reopen && (private_tab || !recent_count)) {
        say("No recently closed tab available", 0);
        return 0;
    }
    int create = request == TAB_NEW || request == TAB_PRIVATE || request == TAB_BACKGROUND || reopen || duplicate;
    if (create && tab_count >= TAB_MAX) { say("Close a tab before opening another", 0); return 0; }
    if (request == TAB_CLOSE && tab_count == 1) return -1;
    if (request < TAB_MAX && request >= tab_count) return 0;
    hist_t *entries = create ? malloc(sizeof(first_history)) : 0;
    if (create && !entries) { say("Not enough memory for another tab", 0); return 0; }
    if (request == TAB_BACKGROUND) {
        /* Store only the destination. Opening links this way keeps forms,
           timers and media on the current page running without interruption. */
        browser_tab *next = &tabs[tab_count++];
        *next = (browser_tab){.entries = entries, .count = 1, .priv = private_tab, .pending = 1};
        entries[0].scroll = 0;
        entries[0].recoverable = remember_visits && !private_tab;
        w_copy(entries[0].text, URL_TEXT, tab_url, URL_TEXT);
        url_t dest;
        const char *label = tab_label;
        if (!label[0] && !private_tab && url_parse(tab_url, &dest)) {
            label = dest.host;
            if (w_starts_fold(tab_url, "file:")) {
                label = dest.path;
                for (const char *p = dest.path; *p; p++) if (*p == '/' && p[1]) label = p+1;
            }
        }
        w_copy(next->name, sizeof(next->name), private_tab ? "Private" :
               label[0] ? label : "New tab", sizeof(next->name));
        if (private_tab) private_count++;
        say("Link ready in a background tab", 0);
        return 2;
    }
    if (announce_owed) announce_page();
    if (hist_at >= 0) hist[hist_at].scroll = scroll;
    /* Reserve the target before touching the current document. */
    int target = request;
    if (request == TAB_CLOSE) {
        /* Prefer a neighbour in the same privacy group. Reserve a still
           unopened destination before destroying the current page. */
        target = tab_index + 1 < tab_count ? tab_index + 1 : tab_index - 1;
        for (int d = 1; d < tab_count; d++) {
            int right = tab_index+d, left = tab_index-d;
            if (right < tab_count && tabs[right].priv == private_tab) { target = right; break; }
            if (left >= 0 && tabs[left].priv == private_tab) { target = left; break; }
        }
    }
    tab_world *fresh = 0;
    if (create || !tabs[target].world) {
        fresh = world_new();
        if (!fresh) {
            free(entries);
            say("Not enough memory to keep another page open", 0);
            return 0;
        }
    }
    browser_tab *old = &tabs[tab_index];
    old->entries = hist;
    old->count = hist_n;
    old->at = hist_at;
    old->priv = private_tab;
    old->zoom = root_px;
    tab_clear_draft(old);
    if (request != TAB_CLOSE && bar.focused && !bar_fresh && hist_at >= 0 &&
        !w_same(address, hist[hist_at].text)) {
        int bytes = w_len(address)+1;
        old->draft = malloc(bytes);
        if (!old->draft) {
            if (entries) free(entries);
            if (fresh) unmap(fresh, world_size());
            say("Not enough memory to keep this draft", 0);
            return 0;
        }
        memcpy(old->draft, address, bytes);
        old->cursor = bar.cursor;
    }
    w_copy(old->name, sizeof(old->name), title, sizeof(old->name));
    if (request != TAB_CLOSE) world_pause(old->world);
    old->session = jd_stores[1];
    jd_stores[1] = (jstore){0};
    if (create) {
        int priv = request == TAB_PRIVATE || (duplicate && private_tab);
        if (priv) private_count++;
        request = tab_count++;
        tabs[request] = (browser_tab){ .entries = entries, .at = -1, .priv = priv };
        if (reopen) recent_restore(&tabs[request]);
        if (duplicate) {
            memcpy(entries, hist, hist_n * sizeof(hist_t));
            tabs[request].at = hist_at;
            tabs[request].count = hist_n;
            tabs[request].zoom = root_px;
        }
    } else if (request == TAB_CLOSE) {
        request = target > tab_index ? target-1 : target;
        tab_remove(tab_index);
    }
    data_action = DATA_IDLE;
    tab_index = request;
    browser_tab *next = &tabs[tab_index];
    if (private_tab != next->priv) {
        int previous_partition = ck_partitioned;
        ck_partitioned = spare_partition;
        spare_partition = previous_partition;
        u8 *current = (u8 *)ck_jar, *spare = (u8 *)spare_jar;
        for (int i = 0; i < (int)sizeof(ck_jar); i++) {
            u8 byte = current[i];
            current[i] = spare[i];
            spare[i] = byte;
        }
        jstore tmp = jd_stores[0];
        jd_stores[0] = spare_local;
        spare_local = tmp;
    }
    if (!private_count) {
        spare_partition = 1;
        memset(spare_jar, 0, sizeof(spare_jar));
        tab_dispose_store(&spare_local);
    }
    private_tab = next->priv;
    int live = next->world != 0;
    if (!live) next->world = fresh;
    world_enter(next->world, live);
    if (live) world_resume(next->world);
    tab_focus = create && !reopen && !duplicate && !tab_url[0];
    next->pending = 0;
    jd_stores[1] = next->session;
    next->session = (jstore){0};
    hist = next->entries;
    hist_n = next->count;
    hist_at = next->at;
    if (!live) scroll = 0;
    root_px = next->zoom ? next->zoom : default_px;
    if (create && !reopen && !duplicate) push_history(tab_url[0] ? tab_url : START_ADDRESS);
    set_address(hist[hist_at].text);
    if (!live) nav_from[0] = page_referrer[0] = web_referrer_from[0] = 0;
    want_go = hist_go = go_is_post = load_post = go_replace = go_is_refresh = 0;
    picker = jump_slot = scrub = -1;
    if (!live) focus_node = player = -1;
    sg_read = bar.focused = bar_fresh = menu_open = 0;
    suggest_clear();
    win_set_text(browser_win, "", 0);
    if (live && next->draft) {
        set_address(next->draft);
        bar.cursor = next->cursor > bar.len ? bar.len : next->cursor;
        bar.focused = 1;
        tab_clear_draft(next);
    }
    return live ? 3 : 1;
}

static int tab_width(int w) {
    int width = (w-8) / tab_count;
    return width > 220 ? 220 : width;
}

static int tab_at(const ui_input *in, int width) {
    if (width < 4 || in->my < BAR_H || in->my >= BAR_H+TAB_H-2 || in->mx < 5) return -1;
    int index = (in->mx-5) / width;
    return index < tab_count && (in->mx-5)%width < width-3 ? index : -1;
}

static int tab_pointer(ui_input *in, int w) {
    if (TOOLBAR_H == BAR_H || menu_open || (bar.focused && sg_n)) {
        tab_held = tab_middle = -1;
        return 0;
    }
    int width = tab_width(w), over = tab_at(in, width);
    if (in->right_pressed && over >= 0) {
        tab_held = tab_middle = -1;
        in->right_pressed = 0;
        tab_menu(over, in->mx, in->my);
        return 1;
    }
    int close_hit = over >= 0 && width >= 72 && in->mx >= 5+(over+1)*width-28;
    int close = -1;
    if (in->middle_pressed) tab_middle = over;
    if (in->middle_released && tab_middle >= 0) {
        if (over == tab_middle) close = over;
        tab_middle = -1;
        in->middle_released = 0;
    }
    if (in->pressed) {
        tab_held = over;
        tab_close_hit = close_hit;
    }
    if (tab_held >= 0) {
        in->pressed = 0;
        if (in->released) {
            in->released = 0;
            if (over == tab_held) {
                if (tab_close_hit && close_hit) close = over;
                else if (!tab_close_hit && !close_hit) tab_request = over;
            } else if (!tab_close_hit && over >= 0) tab_move(tab_held, over);
            tab_held = -1;
        }
        if (close < 0) return 1;
    }
    if (close < 0) return 0;
    tab_held = tab_middle = -1;
    if (close == tab_index) tab_request = TAB_CLOSE;
    else tab_remove(close);
    return 1;
}

static void tab_strip(surface *s, ui_input *in, ui_theme *t, int w) {
    if (TOOLBAR_H == BAR_H) return;
    int width = tab_width(w), hover = tab_at(in, width);
    if (width < 8) return;
    for (int i = 0; i < tab_count; i++) {
        int x = 5+i*width, y = BAR_H;
        int priv = tabs[i].priv;
        int active = i == tab_index;
        const char *label = active ? title : tabs[i].name;
        int over = hover == i;
        int close = width >= 72 && (active || over || width >= 128);
        ui_round_outline(s, x, y, width-3, TAB_H-3, 9, active ? t->well : t->panel,
                         active || over ? t->accent : t->stroke);
        if (priv && width >= 14) rect(s, x+6, y+7, 3, 15, 0x966be0);
        else if (tabs[i].pending && width >= 24) ui_round(s, x+5, y+12, 5, 5, 2, t->accent, 255);
        if (active && width >= 38) rect(s, x+12, y+TAB_H-5, width-27, 2, priv ? 0x966be0 : t->accent);
        if (width >= 58) web_label(s,priv ? "Private" : label,x+13,y+6,width-(close ? 41 : 21),t->fg,0);
        else if (width >= 22) {
            char digit[2] = {(char)('1'+i), 0};
            face_centred(s, x+4, y, width-5, 28, digit, t->fg, UI_FACE_BODY);
        }
        if (close) {
            int cx = x+width-17, cy = y+14;
            int hot = over && in->mx >= x+width-28;
            if (hot) ui_round(s, cx-9, cy-9, 18, 18, 9, t->accent, 50);
            for (int j = -3; j <= 3; j++) {
                rect(s, cx+j, cy+j, 2, 2, t->dim);
                rect(s, cx+j, cy-j, 2, 2, t->dim);
            }
        }
        if (over && tab_held >= 0 && i != tab_held && !tab_close_hit)
            rect(s, x+(i > tab_held ? width-5 : 0), y+3, 3, TAB_H-8, t->accent);
    }
}

/* Search open tabs without reloading any candidates. Keep both the query
   and the results out of history, diagnostics and the page's key handlers.
   A regular tab must never disclose a private title or address. */
static char switch_text[128];
static ui_field switch_field = { switch_text, sizeof(switch_text), 0, 0, 0, 0 };
static int switch_rows[TAB_MAX], switch_n, switch_at, switch_top;
enum { SWITCH_ROW = 42, SWITCH_HEAD = 76 };

static const char *switch_address(int i) {
    if (i == tab_index) return hist_at >= 0 ? hist[hist_at].text : "";
    browser_tab *b = &tabs[i];
    return b->entries && b->at >= 0 && b->at < b->count ? b->entries[b->at].text : "";
}

static void switch_filter(void) {
    switch_at = switch_top = switch_n = 0;
    for (int step = 1; step <= tab_count; step++) {
        int i = (tab_index+step)%tab_count;
        if (i != tab_index && tabs[i].priv != private_tab) continue;
        const char *a = switch_address(i), *name = i == tab_index ? title : tabs[i].name;
        int matched = 1;
        for (const char *p = switch_text; *p; ) {
            while (*p == ' ') p++;
            const char *end = p;
            while (*end && *end != ' ') end++;
            if (end > p && !sg_holds(a, w_len(a), p, end-p) && !sg_holds(name, w_len(name), p, end-p)) {
                matched = 0;
                break;
            }
            p = end;
        }
        if (matched) switch_rows[switch_n++] = i;
    }
}

static void switch_hide(void) {
    switch_field.focused = switch_field.cursor = switch_field.len = 0;
    memset(switch_text, 0, sizeof(switch_text));
    switch_n = switch_at = switch_top = 0;
}

static void switch_open(void) {
    menu_open = 0;
    picker = jump_slot = scrub = tab_held = tab_middle = -1;
    switch_hide();
    switch_field.focused = 1;
    switch_filter();
}

static void switch_panel(surface *s, ui_input *in, const ui_theme *t) {
    int w = s->w > 544 ? 520 : s->w-16;
    int x = (s->w-w)/2, y = 10;
    int rows = (s->h-SWITCH_HEAD-28)/SWITCH_ROW;
    if (rows < 1) rows = 1;
    if (rows > tab_count) rows = tab_count;
    if (switch_at >= switch_top+rows) switch_top = switch_at-rows+1;
    if (switch_at < switch_top) switch_top = switch_at;
    int shown = switch_n > rows ? rows : switch_n;
    if (switch_top+shown > switch_n) switch_top = switch_n-shown;
    int h = SWITCH_HEAD+(shown ? shown : 1)*SWITCH_ROW+8;
    if (!t) {
        if (in->released) {
            int dy = in->my-y-SWITCH_HEAD;
            if (ui_hit(in, x, y, w, h) && dy >= 0 && dy < shown*SWITCH_ROW) {
                tab_request = switch_rows[switch_top+dy/SWITCH_ROW];
                switch_hide();
            } else if (!ui_hit(in, x, y, w, h)) switch_hide();
        }
        return;
    }
    ui_round_outline(s, x, y, w, h, 12, t->panel, t->stroke);
    face_draw_clip(s, x+14, y+10, x+10, x+w-12,
                   private_tab ? "Search private tabs" : "Search open tabs", t->fg, UI_FACE_BOLD);
    if (w >= 320) face_draw(s, x+w-102, y+11, "Esc to close", t->dim, UI_FACE_SMALL);
    ui_input idle = {0};
    ui_field_draw(s, &idle, t, x+10, y+34, w-20, &switch_field, "Title or address");
    if (!shown) face_centred(s, x, y+SWITCH_HEAD, w, SWITCH_ROW, "No matching tabs", t->dim, UI_FACE_BODY);
    for (int j = 0; j < shown; j++) {
        int row = switch_top+j, i = switch_rows[row], ry = y+SWITCH_HEAD+j*SWITCH_ROW;
        int chosen = row == switch_at;
        if (chosen || ui_hit(in, x+6, ry, w-12, SWITCH_ROW))
            round_rect(s, x+6, ry, w-12, SWITCH_ROW, 7, chosen ? t->accent : t->soft);
        u32 fg = chosen ? t->accent_fg : t->fg;
        char number[2] = {(char)('1'+i), 0};
        face_centred(s, x+10, ry, 28, SWITCH_ROW, number, fg, UI_FACE_BOLD);
        const char *name = i == tab_index ? title : tabs[i].name;
        web_label(s,*name ? name : "Untitled",x+42,ry+4,w-56,fg,0);
        face_draw_clip(s, x+42, ry+23, x+42, x+w-14, switch_address(i),
                       chosen ? fg : t->dim, UI_FACE_SMALL);
        if (i == tab_index) rect(s, x+10, ry+12, 3, 18, fg);
    }
}

static void switch_key(u32 raw, int shift) {
    u32 k = KEY_CODE(raw);
    if (k == 27 || (KEY_CTRL(raw) && shift && key_ctrl_letter(raw) == 'a')) switch_hide();
    else if (k == '\n') {
        if (switch_n) {
            tab_request = switch_rows[switch_at];
            switch_hide();
        }
    } else if (k == KEY_UP || k == KEY_DOWN || k == '\t') {
        int back = k == KEY_UP || (k == '\t' && shift);
        if (switch_n) switch_at = (switch_at+(back ? switch_n-1 : 1))%switch_n;
    } else {
        int before = switch_field.len;
        ui_field_key(&switch_field, raw);
        if (switch_field.len != before) switch_filter();
    }
}

/* The watch page can spend seconds rebuilding itself in the middle
   of a short clip. Let the native decoder present buffered frames in
   between. Yield for input, resizing, new data or a page timer pass. */
TAB_STATE_BEGIN
static int watch_until, watch_owner = -1;
static double watch_end;
TAB_STATE_END

static int watch_turn(int win, surface *s, int x, int y, int w, int h, int *frames) {
    int slot = jd_media_sound_owner;
    if (slot < 0 && theater && watch_picture() && jd_media[player].m.no_sound &&
        !jd_media_audible(&jd_media[player])) slot = player;
    if (!jd_open || slot < 0 || slot>=JD_MEDIA || youtube_reader || !site_is_youtube(&here)) return 0;
    jdmedia *d = &jd_media[slot];
    media_t *m = &d->m;
    if (!d->ms || !d->pic || !m->playing || d->seeking || d->paused || d->error || m->ended) return 0;
    int now = ticks();
    if (watch_owner != slot) {
        double r[64];
        int n = jd_media_buffered(slot, r, 32);
        double end = 0;
        for (int i = 0; i < n; i++)
            if (r[2*i] <= m->position + 0.05 && r[2*i+1] > m->position) end = r[2*i+1];
        /* If the tail is already here, play through it. Otherwise leave
           time for the page to append the following segment. */
        int tail = m->duration > 0 && end >= m->duration - 0.1;
        /* Ask the player for more while there are still seconds left.
           A single late timeupdate used to arrive after the audio ran dry. */
        watch_end = tail ? m->duration : end - 2.5 * (m->speed > 1 ? m->speed : 1);
        /* Keep progress events and completed fetches moving even when
           the entire current clip is buffered. */
        watch_until = now + (jd_requests_under_way() ? 8 : 20);
        watch_owner = slot;
    }
    if (jd_video_due() || now >= watch_until || m->position >= watch_end || jd_mq_n > JD_MQ / 2) return 0;
    /* Drain in-flight sockets between frames. Network completion callbacks
       stay in the normal event loop, outside the decoder. */
    for (int i = 0; i < ASK_SLOTS; i++) {
        web_job *j = &asks[i].job;
        if (asks[i].used && (j->state == WJ_READING || j->state == WJ_CONNECTING))
            web_job_step(j);
    }
    if (theater && !m->replay_budget) {
        /* Share a single history allowance across successive players.
           Leave space for page scripts, compressed segments and the OS. */
        for (int i = 0; i < JD_MEDIA; i++) {
            media_t *other = &jd_media[i].m;
            if (other == m || !other->replay_budget) continue;
            replay_clear(other);
            other->replay_budget = 0;
        }
        long long available = free_memory();
        m->replay_budget = available > 256LL * 1024 * 1024 ? 64 * 1024 * 1024 :
                           available > 128LL * 1024 * 1024 ? 16 * 1024 * 1024 : -1;
    }
    m->long_audio = theater;
    if (media_step(m)) {
        /* Long streams need more than one page's worth of segment requests.
           Earn back at most one request per second of visible playback. */
        static int credit_at;
        if (theater && now - credit_at >= 100) {
            credit_at = now;
            if (asks_made > 0) asks_made--;
        }
        if (jd_video_present(slot)) return 0;
        u32 well = theater && watch_picture() ? 0 : ui_load_theme().well;
        if (draw_video_frames(s, win, x, y, w, h, well) <= 0) {
            jd_media_frames_new = 1;
            return 0;
        }
        (*frames)++;
    }
    return 1;
}

static void browser_wait(int win) {
    /* A tick at the least, even for a timer already due: a page that sets
       a zero timeout from inside one would otherwise have the processor to
       itself, where the old sixteen milliseconds held it to sixty a second. */
    int due = jsdom_next_due();
    if (theater && !theater_started && shell_since && ticks() - shell_since < 2000)
        ui_due(shell_since + 2000);
    if (due >= 0) ui_due(ticks() + (due > 0 ? due : 1));
    /* Pictures still coming are asked after every tick. */
    if (npic_wait) ui_due(ticks() + 1);
    /* And when a kept connection is due to be let go. */
    for (int i = 0; asks_ready && i < ASK_SLOTS; i++)
        if (!asks[i].used && asks[i].job.sock >= 0) ui_due(asks[i].idle_since + ASK_IDLE + 1);
    ui_wait(win);
}

/* Search only the laid-out words. A phrase may cross a line wrap or a
   change of style. A match selects the same words a drag would select. */
static char find_text[128];
static ui_field find_field = { find_text, sizeof(find_text), 0, 0, 0, 0 };
static int find_index = -1, find_current, find_total;

static void find_close(void) {
    find_field.focused = find_field.cursor = find_field.len = 0;
    memset(find_text, 0, sizeof(find_text));
    find_index = -1;
    find_current = find_total = 0;
    sel_on = 0;
}

static const char *find_status(void) {
    static char label[48];
    if (!find_text[0]) return "Find on this page";
    if (!find_total) return "No match";
    number_into(label, find_current);
    strcpy(label + strlen(label), " of ");
    number_into(label + strlen(label), find_total);
    return label;
}

static int find_end(int i, const char *q) {
    if (page.items[i].kind != LK_TEXT || page.items[i].at < 0) return -1;
    const char *word = page.text + page.items[i].at;
    for (; *word; word++) {
        int last = match_run(i, word, q);
        if (last >= 0) return last;
    }
    return -1;
}

/* One stop per matching word, just as for a word selection. Count
   only after edits or layout changes. Repeated Next/Previous need no
   table of offsets, even on very long pages. */
static void find_word(int direction, int height) {
    int i = find_index;
    sel_on = sel_all = 0;
    if (find_reflow || i < 0) {
        find_reflow = 0;
        find_total = find_current = 0;
        int first = -1, last = -1;
        if (find_text[0]) for (int n = 0; n < page.nitems; n++) {
            if (find_end(n, find_text) < 0) continue;
            if (first < 0) first = n;
            last = n;
            find_total++;
            if (n <= i) find_current++;
        }
        if (!find_total) { find_index = -1; return; }
        if (i < 0 || i >= page.nitems || find_end(i, find_text) < 0) {
            i = direction < 0 ? last : first;
            find_current = direction < 0 ? find_total : 1;
            direction = 0;
        }
    }
    for (int n = 0; n < page.nitems; n++) {
        i += direction;
        if (i < 0) i = page.nitems - 1;
        if (i >= page.nitems) i = 0;
        int end = find_end(i, find_text);
        if (end < 0) continue;
        find_index = i;
        find_current += direction;
        if (find_current < 1) find_current = find_total;
        if (find_current > find_total) find_current = 1;
        const litem *a = &page.items[i], *b = &page.items[end];
        sel_ax = a->x + a->w / 2; sel_ay = a->y + a->h / 2;
        sel_bx = b->x + b->w / 2; sel_by = b->y + b->h / 2;
        sel_on = 1;
        if (height > 0) {
            scroll = a->y - height / 3;
            if (scroll < 0) scroll = 0;
        }
        return;
    }
}

/* Media controls live below the page, so even an audio element with no
   layout box is reachable. The selected slot lasts only for this page. */

/* Sites with custom controls omit the HTML controls attribute. Keep a
   browser-owned timeline for the watch page's connected video. */
static int browser_player_next(int after) {
    if (jd_open && !youtube_reader && yt_is_watch(&here)) {
        int pick = -1;
        for (int i = 0; i < JD_MEDIA; i++) {
            jdmedia *d = &jd_media[i];
            if (!d->el || !d->ms || !d->vw || d->error || !jd_connected(d->node)) continue;
            if (i == jd_media_sound_owner) return i;
            if (pick < 0 || (jd_media[pick].paused && !d->paused)) pick = i;
        }
        if (pick >= 0) return pick;
    }
    return jd_player_next(after);
}
/* If the site just refused more media, keep the current picture and
   audio on the first jump into an empty range. A second jump to the
   same point explicitly retries. Never intercept the page's own seeks. */
static int watch_hold_jump(double at) {
    watch_jump_at = watch_returned = 0;
    if (!theater || !watch_picture()) return 0;
    jdmedia *d = &jd_media[player];
    if (d->seeking || d->waiting || d->m.ended) return 0;
    if (at < 0) at = 0;
    double r[64];
    int n = jd_media_buffered(player, r, 32);
    int playing_here = 0;
    for (int i = 0; i < n; i++) {
        if (at >= r[i*2] - 0.001 && at < r[i*2+1]) { watch_notice = 0; return 0; }
        if (d->m.position >= r[i*2] - 0.001 && d->m.position < r[i*2+1]) playing_here = 1;
    }
    if (!playing_here) return 0;
    if (!watch_verify || ticks() - watch_verify > 1500) {
        if (!d->paused && d->m.playing) {
            watch_jump_slot = player;
            watch_jump_from = jd_media_now(player);
            watch_jump_to = at;
            watch_jump_at = ticks();
        }
        return 0;
    }
    if (watch_notice && ticks() - watch_notice < 300 && at > watch_retry - 3 && at < watch_retry + 3) {
        watch_notice = 0;
        return 0;
    }
    watch_retry = at;
    watch_notice = ticks();
    return 1;
}

/* Wait for an actual refusal. Never infer one from a slow download.
   A new position, pause, tab navigation or a completed seek wins. */
static int watch_recover_jump(void) {
    if (!watch_jump_at) return 0;
    if (!theater || !watch_picture() || player != watch_jump_slot || ticks()-watch_jump_at > 2500) {
        watch_jump_at = 0;
        return 0;
    }
    jdmedia *d = &jd_media[player];
    if (d->paused || !d->seeking || d->seek_to < watch_jump_to-0.01 || d->seek_to > watch_jump_to+0.01) {
        watch_jump_at = 0;
        return 0;
    }
    if (!watch_verify || watch_verify < watch_jump_at) return 0;
    watch_jump_at = 0;
    double r[64];
    int n = jd_media_buffered(player, r, 32), safe = 0;
    for (int i = 0; i < n; i++) {
        if (watch_jump_to >= r[2*i]-0.001 && watch_jump_to < r[2*i+1]) return 0;
        if (watch_jump_from >= r[2*i] && watch_jump_from+1.05 < r[2*i+1]) safe = 1;
    }
    if (!safe || !watch_resume(watch_jump_from)) return 0;
    watch_returned = ticks();
    return 1;
}

static void player_command(int cmd) {
    if ((cmd == JM_BACK || cmd == JM_FORWARD) &&
        watch_hold_jump(jd_media_now(player) + (cmd == JM_BACK ? -10 : 10))) return;
    /* A gain change must also replace samples queued with the old gain.
       Keep keyboard and pointer controls on the same audio clock. */
    jdmedia *d = &jd_media[player];
    int refill = (cmd == JM_MUTE || cmd == JM_LESS || cmd == JM_MORE) &&
                 d->m.long_audio && d->m.playing && !d->m.no_sound;
    if (refill) media_pause(&d->m);
    jd_player_command(player, cmd);
    if (refill) jd_media_clock(player);
}

/* Accept seconds, m:ss and h:mm:ss without rounding to a pixel. */
static int jump_seconds(const char *p) {
    int total = 0, part = 0, fields = 0, digits = 0;
    for (;; p++) {
        if (*p >= '0' && *p <= '9') {
            if (++digits > (fields ? 2 : 7)) return -1;
            part = part * 10 + *p - '0';
            continue;
        }
        if (!digits || (fields && part >= 60) || (*p && *p != ':')) return -1;
        total = total * 60 + part;
        if (total >= 3600000) return -1;
        if (!*p) return total;
        if (++fields > 2) return -1;
        digits = part = 0;
    }
}

/* Resolve relative jumps at confirmation, so typing time and a moving
   live window cannot leave the target tied to stale timestamps. */
static double jump_target(const char *p, double start, double end, double now) {
    int relative = *p == '+' ? 1 : *p == '-' ? -1 : 0;
    if (relative) p++;
    if (!(end > start && end - start < 3600000)) return -1;
    int n = strlen(p);
    double delta;
    if (n > 1 && p[n-1] == '%') {
        int percent = 0;
        for (int i = 0; i < n-1; i++) {
            if (p[i] < '0' || p[i] > '9') return -1;
            percent = percent*10 + p[i]-'0';
            if (percent > 100) return -1;
        }
        delta = (end - start) * (percent / 100.0);
    } else {
        delta = jump_seconds(p);
        if (delta < 0) return -1;
    }
    double target = relative ? now + relative*delta : start + delta;
    if (relative && target < start) target = start;
    return target >= start && target <= end ? target : -1;
}

static void jump_open(void) {
    jump_slot = player;
    jump_text[0] = jump_len = jump_error = 0;
}

static void jump_key(u32 k) {
    if (k == 27) { jump_slot = -1; return; }
    if (k == '\n' || k == '\r') {
        jdmedia *d = &jd_media[player];
        double bounds[2];
        double time = jd_seek_bounds(player, bounds) ?
            jump_target(jump_text, bounds[0], bounds[1], jd_media_now(player)) : -1;
        if (time < 0) {
            jump_error = 1;
            return;
        }
        if (watch_hold_jump(time)) { jump_error = 2; return; }
        jval target = js_num(time);
        nat_media_set_time(&jd_J, js_from_obj(d->el), &target, 1);
        jump_slot = -1;
        return;
    }
    if (k == 8 && jump_len) jump_len--;
    else if (((k >= '0' && k <= '9') || k == ':' || k == '%' ||
              (!jump_len && (k == '+' || k == '-'))) && jump_len < (int)sizeof(jump_text)-1)
        jump_text[jump_len++] = (char)k;
    jump_text[jump_len] = jump_error = 0;
}

/* Use the same setter as the page so a site's controls see ratechange.
   A click cycles through the presets. Brackets stop at either end. */
static void player_speed(int direction) {
    jdmedia *d = &jd_media[player];
    int quarter = (int)(d->m.speed * 4 + 0.5);
    if (!direction) quarter = quarter >= 8 ? 2 : quarter + 1;
    else quarter += direction;
    if (quarter < 2) quarter = 2;
    if (quarter > 8) quarter = 8;
    jval rate = js_num(quarter / 4.0);
    nat_media_set_rate(&jd_J, js_from_obj(d->el), &rate, 1);
}

static void player_speed_label(double speed, char *label) {
    int n = 0, value = (int)(speed * 100 + 0.5);
    label[n++] = '0' + value / 100;
    if (value % 100) {
        label[n++] = '.';
        label[n++] = '0' + value / 10 % 10;
        if (value % 10) label[n++] = '0' + value % 10;
    }
    label[n++] = 'x';
    label[n] = 0;
}

static int player_key(u32 raw) {
    if (player < 0 || player>=JD_MEDIA) return 0;
    int key = KEY_CODE(raw);
    if (!KEY_CTRL(raw)) {
        if (!theater || !watch_picture() || focus_node>=0 || menu_open || jump_slot>=0) return 0;
        if ((key == 'r' || key == 'R') && watch_blocked()) return watch_replay();
        if (key>='0' && key<='9') {
            double bounds[2];
            if (!jd_seek_bounds(player,bounds)) return 0;
            double at=bounds[0]+(bounds[1]-bounds[0])*(key-'0')/10;
            if (!watch_hold_jump(at)) {
                jval target=js_num(at);
                nat_media_set_time(&jd_J,js_from_obj(jd_media[player].el),&target,1);
            }
            return 1;
        }
        int cmd=key==' ' || key=='k' ? JM_TOGGLE : key=='m' ? JM_MUTE :
                key==KEY_LEFT || key=='j' ? JM_BACK : key==KEY_RIGHT || key=='l' ? JM_FORWARD :
                key==KEY_UP ? JM_MORE : key==KEY_DOWN ? JM_LESS : -1;
        if (cmd<0) return 0;
        player_command(cmd);
        return 1;
    }
    if (key == '[' || key == ']') {
        player_speed(key == '[' ? -1 : 1);
        return 1;
    }
    int cmd = key_ctrl_letter(raw) == 'k' ? JM_TOGGLE : key_ctrl_letter(raw) == 'm' ? JM_MUTE :
              key == KEY_LEFT ? JM_BACK : key == KEY_RIGHT ? JM_FORWARD :
              key == KEY_UP ? JM_MORE : key == KEY_DOWN ? JM_LESS : -1;
    if (cmd < 0) return 0;
    player_command(cmd);
    return 1;
}

static int player_bar(surface *s, ui_input *in, const ui_theme *t, int w, int h) {
    jdmedia *d = &jd_media[player];
    int next = browser_player_next(player), mode = watch_picture(), changed = 0;
    const char *labels[] = { d->paused ? (d->m.ended ? "Replay" : "Play") : "Pause",
                             d->m.muted ? "Unmute" : "Mute", "-", "+", "-10s", "+10s", mode ? (theater ? "Page" : "Video") : "Next" };
    static const int widths[] = { 68, 78, 34, 34, 54, 54, 56 };
    int x = 4, y = h - UI_ROW;
    rect(s, 0, y, w, UI_ROW, t->panel);
    if (player >= 0 && jump_slot == player) {
        ui_label(s, t, 8, y + 4, d->m.duration == 1.0/0.0 ? "From start" : "Jump to");
        rect(s, 82, y + 2, 134, UI_ROW - 4, t->well);
        ui_label(s, t, 88, y + 4, jump_len ? jump_text : "1:12   +30   50%");
        ui_label(s, t, 224, y + 4, jump_error == 1 ? "Time outside video or invalid format" :
                 jump_error == 2 ? "Unbuffered. Enter to retry" : "Enter to seek   Esc to cancel");
        return 0;
    }
    for (int i = 0; i < 7; i++) {
        if (i == 6 && !mode && next == player) break;
        if (i >= 2 && w < 480) break;
        if (i >= 4 && w < 620) break;
        int bw = widths[i];
        if (x + bw >= w) break;
        int over = ui_hit(in, x, y, bw, UI_ROW);
        rect(s, x, y + 1, bw, UI_ROW - 2, over ? t->accent : t->raised);
        face_centred(s, x, y, bw, UI_ROW, labels[i], t->fg, UI_FACE_BODY);
        if (over && in->released && scrub < 0) {
            in->released = 0;
            if (i == 6 && mode) theater = !theater;
            else if (i == 6) player = next;
            else player_command(i);
            changed = 1;
        }
        x += bw + 3;
    }
    int info_w = d->m.duration >= 3600 ? 246 : 204;
    if (w - x >= info_w + 150) {
        char label[8];
        player_speed_label(d->m.speed, label);
        int over = ui_hit(in, x, y, 60, UI_ROW);
        rect(s, x, y + 1, 60, UI_ROW - 2, over ? t->accent : t->raised);
        face_centred(s, x, y, 60, UI_ROW, label, t->fg, UI_FACE_BODY);
        if (over && in->released && scrub < 0) {
            in->released = 0;
            player_speed(0);
            changed = 1;
        }
        x += 63;
    }
    if (w - x >= 150) {
        int show_info = w - x >= info_w + 86;
        int left = x + (show_info ? info_w : 10), span = w - left - 14;
        double bounds[2] = {0, 0};
        int known = jd_seek_bounds(player, bounds);
        double origin = known ? bounds[0] : 0;
        double duration = known ? bounds[1]-origin : d->m.duration;
        double at = jd_media_now(player);
        int live = d->m.duration == 1.0/0.0;
        int seekable = known && !d->error && span >= 72 && duration > 0 && duration < 3600000;
        if (!seekable && scrub == player) scrub = -1;
        if (show_info && seekable && in->released && scrub < 0 &&
            ui_hit(in, x, y, info_w - 4, UI_ROW)) {
            in->released = 0;
            jump_open();
            return 1;
        }
        int hit = ui_hit(in, left - 4, y, span + 9, UI_ROW);
        int offset = in->mx - left;
        if (offset < 0) offset = 0;
        if (offset > span) offset = span;
        int preview = seekable && hit && scrub < 0 && !in->down && !in->released;
        double pointed = seekable ? duration * ((double)offset / span) : 0;
        if (seekable && hit && in->pressed) scrub = player;
        if (seekable && (scrub == player || (hit && in->released))) {
            at = origin + pointed;
            if (in->released) {
                scrub = -1;
                in->released = 0;
                if (watch_hold_jump(at)) at = jd_media_now(player);
                else {
                    jval target = js_num(at);
                    nat_media_set_time(&jd_J, js_from_obj(d->el), &target, 1);
                }
                changed = 1;
            }
        }
        /* Live streams use absolute media timestamps. The controls show
           seconds from the beginning of the current seekable window. */
        at = at > origin ? at-origin : 0;
        char info[80], value[16];
        int n = 0;
        if (preview) {
            strcpy(info, "Seek");
            n = 4;
        } else {
            if (live) for (const char *p = "Live "; *p; p++) info[n++] = *p;
            number_into(value, (int)(100 * d->m.volume + 0.5));
            for (char *p = value; *p; p++) info[n++] = *p;
            info[n++] = '%';
        }
        for (int i = 0; i < 2; i++) {
            double seconds = i ? duration : preview ? pointed : at;
            if (!(seconds >= 0 && seconds < 3600000)) break;
            int sec = (int)seconds;
            info[n++] = ' ';
            if (i) info[n++] = '/';
            info[n++] = ' ';
            n += player_time(info+n, sec);
        }
        info[n] = 0;
        if (show_info) ui_label(s, t, x + 4, y + (UI_ROW - face_h(UI_FACE_BODY)) / 2,
                 d->error ? "Cannot play media" : !media_have_sound ? "No sound card" :
                 watch_returned && mode && ticks() - watch_returned < 300 ? "Jump blocked" :
                 watch_notice && mode && ticks() - watch_notice < 300 ? "Repeat to retry" :
                 watch_verify && mode && (d->seeking || d->waiting) ? "Verification needed" :
                 d->seeking ? "Seeking..." : d->waiting ? "Buffering..." : info);
        if (seekable) {
            int fill = at >= duration ? span : at > 0 ? (int)(span * (at / duration)) : 0;
            int cy = y + UI_ROW / 2;
            rect(s, left, cy - 2, span, 4, t->stroke);
            if (d->ms) {
                double ranges[64];
                int n = jd_media_buffered(player, ranges, 32);
                for (int i = 0; i < n; i++) {
                    double lo = ranges[2*i]-origin, hi = ranges[2*i+1]-origin;
                    if (!(hi > lo && hi > 0 && lo < duration)) continue;
                    int a = lo <= 0 ? 0 : (int)(span * (lo / duration));
                    int b = hi >= duration ? span : (int)(span * (hi / duration));
                    if (b > a) rect(s, left + a, cy - 2, b - a, 4, t->soft);
                }
            }
            rect(s, left, cy - 2, fill, 4, mode ? 0xe50025 : t->accent);
            /* Mark the part that can be replayed without a decoder restart. */
            media_replay *r = d->m.replay;
            if (mode && r && r->count) {
                double lo = r->picture[r->first].pts / 1000000.0 - origin;
                double hi = r->picture[(r->first + r->count - 1) % r->capacity].pts / 1000000.0 - origin;
                int a = lo <= 0 ? 0 : lo >= duration ? span : (int)(span * (lo / duration));
                int b = hi <= 0 ? 0 : hi >= duration ? span : (int)(span * (hi / duration));
                if (b > a) rect(s, left + a, cy + 4, b - a, 2, t->accent);
            }
            if (preview) rect(s, left + offset - 1, cy - 9, 2, 18, t->fg);
            rect(s, left + fill - 2, cy - 6, 5, 12, t->fg);
        }
    }
    return changed;
}

/* Keep the elapsed time and slider current during a long page task.
   No input handling or script callbacks here. */
static void movie_progress(surface *s) {
    static int last;
    int now = ticks();
    if (now-last < 50 || scrub >= 0 || jump_slot >= 0 || menu_open || switch_field.focused) return;
    last = now;
    ui_input passive = {0};
    passive.mx = passive.my = -1;
    ui_theme theme = ui_load_theme();
    player_bar(s, &passive, &theme, s->w, s->h);
    win_commit_rect(movie_win, 0, s->h-UI_ROW, s->w, UI_ROW);
}

int main(int argc, char **argv) {
    cssbuf = (char *)map(CSS_MAX, PROT_READ | PROT_WRITE);
    scriptbuf = (char *)map(SCRIPT_MAX, PROT_READ | PROT_WRITE);
    replybuf = (char *)map(REPLY_MAX, PROT_READ | PROT_WRITE);
    if (!cssbuf || !world_start()) exit(1);

    int win = win_create("Browser", 860, 620);
    if (win < 0) exit(1);
    browser_win = win;
    prefs_load();
    win_allow_resize(win);
    win_want_hover(win);
    win_want_escape(win);                   /* it has a use for Escape */

    ui_input in;
    memset(&in, 0, sizeof(in));

    const char *arg = argc > 1 ? argv[1] : "";
    int have_arg = arg[0] != 0;

    int laid_for = 0, laid_height = 0;
    int want_load = 1;
    css_view_h = 600;                    /* until the window has been drawn */
    css_mq_extra = UI_SCROLL_W;          /* the page's scroll bar, which a viewport counts */
    int want_width = 0;
    int last_mx = -1, last_my = -1, last_scroll = -1;
    int last_hover = -2;
    int dirty = 1;              /* something changed and a frame is owed */
    int video_due = 0;          /* a video has a new frame (draw_video_frames) */
    int player_stamp = -1, speed_stamp = -1, verification_stamp = 0;

    /* Started on something, which may equally be an address or a thing to
       look for: `browser an operating system` should search for one. */
    if (have_arg) {
        char joined[URL_TEXT];
        int w = 0;
        for (int i = 1; i < argc && w < (int)sizeof(joined) - 1; i++) {
            if (i > 1 && w < (int)sizeof(joined) - 1) joined[w++] = ' ';
            for (const char *p = argv[i]; *p && w < (int)sizeof(joined) - 1; p++)
                joined[w++] = *p;
        }
        joined[w] = 0;
        go_or_search(joined);
    } else {
        set_address(START_ADDRESS);
    }
    push_history(address);

    for (;;) {
        int w,h;
        if (!win_begin_frame(win,&w,&h)) break;
        u32 *px = win_surface(win);
        if (!px || w <= 0 || h <= 0) break;
        surface s = { px, w, h };

        int view_x = 3;
        int view_y = TOOLBAR_H + 3;
        int view_w = w - 6 - UI_SCROLL_W;
        int view_h = h - view_y - UI_ROW - 3;
        if (view_w < 80 || view_h < 40) {
            win_event small;
            while (win_poll(win,&small)==1) if (small.type==WIN_EV_CLOSE) { win_close(win); exit(0); }
            fill(&s,0x182639);
            face_centred(&s,0,0,w,h,"Enlarge the window",0xffffff,UI_FACE_SMALL);
            win_commit(win);
            win_wait(win,500);
            dirty=1;
            continue;
        }
        css_view_h = view_h;             /* what vh is a hundredth of */

        /* The page is laid out against the width it is shown at, so making
           the window wider reflows it rather than revealing more margin. */
        if ((view_w != laid_for || view_h != laid_height) && !want_load) want_width = 1;

        ui_begin(&in);
        win_event ev;
        int closing = 0;
        int scrolled = 0;
        while (win_poll(win, &ev)==1) {
            if (ev.type == WIN_EV_CLOSE) { closing = 1; break; }
            if (ev.type == WIN_EV_FIND) {
                find_show(ev.y, view_h);
                dirty = 1;
                continue;
            }
            if (ev.type == WIN_EV_HOVER) {
                in.mx = ev.x;
                in.my = ev.y;
                continue;
            }
            if (ev.type == WIN_EV_SCROLL) scrolled += ev.y;
            ui_feed(&in, &ev);
            /* Commit a click with its own coordinates. A hover arriving
               in the same batch can then update the next frame. */
            if (in.released || in.middle_released || in.right_pressed) break;

            /* One frame holds sixteen keys and this loop drains the whole
               queue, so everything past the sixteenth used to be read out
               of the queue and thrown away. Nothing reports that: what it
               looks like is an address bar that loses most of a long
               address, which reads as the keyboard or the network rather
               than as this.
             *
             * Left in the queue instead. There is a frame owed already --
             * keys arrived -- and the next pass takes the next sixteen. */
            if (in.nkeys >= UI_KEYS) break;
        }
        if (closing) break;
        if (picker >= 0 && (want_load || want_width || in.right_pressed || in.middle_pressed ||
                            scrolled || in.released || in.pressed)) {
            dirty = 1;
            if (want_load || want_width || in.right_pressed || in.middle_pressed ||
                !pick_layout(view_x, view_y, view_w, view_h)) picker = -1;
            else {
                if (scrolled) {
                    pick_top -= scrolled*3;
                    scrolled = 0;
                    pick_layout(view_x, view_y, view_w, view_h);
                }
                if (in.released) {
                    int row = in.my-pick_y-UI_GAP;
                    if (in.mx >= pick_x && in.mx < pick_x+pick_w && row >= 0 && row < pick_rows*UI_ROW) {
                        int option = pick_options[row/UI_ROW];
                        const ddoc *owner=pick_document();
                        if (owner && !dom_option_locked(owner,option)) {
                            pick_at=pick_top+row/UI_ROW;
                            pick_commit(option,view_w-2*UI_PAD);
                        }
                    } else picker = -1;
                }
                in.pressed = in.released = 0;
            }
        }
        if (switch_field.focused) {
            if (want_load) switch_hide();
            else {
                if (scrolled && switch_n) {
                    switch_at -= scrolled;
                    if (switch_at < 0) switch_at = 0;
                    if (switch_at >= switch_n) switch_at = switch_n-1;
                }
                if (scrolled || in.released || in.pressed) dirty = 1;
                switch_panel(&s, &in, 0);
                scrolled = in.pressed = in.released = in.right_pressed = 0;
                in.middle_pressed = in.middle_released = 0;
            }
        }
        if (tab_pointer(&in, w)) {
            dirty = 1;
            view_y = TOOLBAR_H+3;
            view_h = h-view_y-UI_ROW-3;
            if (view_h < 40) view_h = 40;
            css_view_h = view_h;
        }
        /* Pointer motion over a movie must not turn a buffered frame into
           a full page script and layout pass. Handle the native controls
           here, before timers, and dispatch page events on the next pass. */
        if (in.pressed || want_load || player != jump_slot || bar.focused || find_field.focused) jump_slot = -1;
        int cinema = !switch_field.focused && tab_request < 0 && theater && watch_picture() && !menu_open && !bar.focused &&
                     !find_field.focused && !want_width && !want_load && !dirty;
        if (cinema && (in.pressed || in.down || in.released) &&
            (scrub >= 0 || in.my >= h - UI_ROW)) {
            ui_theme theme = ui_load_theme();
            if (player_bar(&s, &in, &theme, w, h)) {
                if (!theater) dirty = 1;
                else if (jd_media[player].seeking) {
                    watch_owner = -1;
                    jd_media_judge(player);
                }
            }
            win_commit_rect(win, 0, h - UI_ROW, w, UI_ROW);
        }
        if (!switch_field.focused && tab_request < 0 && !want_load && !want_width && !dirty && !in.nkeys && !scrolled &&
            (!in.down || (cinema && scrub >= 0)) &&
            !in.released && !in.right_pressed && !in.middle_released && !menu_open &&
            (cinema || (in.mx == last_mx && in.my == last_my)) &&
            watch_turn(win, &s, view_x, view_y, view_w, view_h, &frames_alone)) {
            static int bar_due;
            if (player >= 0 && !find_field.focused && ticks() >= bar_due) {
                ui_theme theme = ui_load_theme();
                player_bar(&s, &in, &theme, w, h);
                win_commit_rect(win, 0, h - UI_ROW, w, UI_ROW);
                bar_due = ticks() + 10;
            }
            ui_due(ticks() + 1);
            ui_wait(win);
            continue;
        }
        watch_owner = -1;

        /* What a script asking about the window is told this pass. */
        jsdom_view(view_w - UI_PAD * 2, view_h, scroll);
        jsdom_window(w, h);

        /* A reflow costs a pass over the whole page, so it happens once the
           dragging has stopped rather than on every frame of it. */
        if ((want_load || want_width) && frame_buf) {
            free(frame_buf);
            frame_buf=0;
            frame_cap=0;
        }
        if (want_width && !in.down) {
            relayout(view_w - UI_PAD * 2);
            if (!jsdom_live()) pictures_follow();
            laid_for = view_w;
            laid_height = view_h;
            want_width = 0;
            publish_text();
            dirty = 1;
        }

        /* A field the page gave the keyboard to since (a search box opened
           by a script) is typed into from now on. */
        if (follow_page_focus()) dirty = 1;

        /* --- what the keyboard does ----------------------------------------
         *
         * Every key that arrived this frame, not just the first. Somebody
         * typing an address puts two or three into one frame and an address
         * with letters missing out of it goes to the wrong place, or to
         * nowhere, and looks like the network failing. */
        for (int ki = 0; ki < in.nkeys; ki++) {
            u32 raw = in.keys[ki];
            u32 k = KEY_CODE(raw);
            if (switch_field.focused && KEY_CTRL(raw) && key_ctrl_letter(raw) == 'l') {
                switch_hide();
                dirty = 1;
            }
            if (switch_field.focused) {
                switch_key(raw, in.key_shift[ki]);
                dirty = 1;
                if (tab_request >= 0) break;
                continue;
            }
            if (picker >= 0) {
                dirty = 1;
                if (KEY_CTRL(raw) || k == '\t' || !pick_document()) picker = -1;
                else {
                    if (k == 27) picker = -1;
                    else pick_key(k, view_w-2*UI_PAD);
                    continue;
                }
            }
            if (KEY_CTRL(raw)) {
                int letter = key_ctrl_letter(raw);
                if (k == ',') {
                    suggest_clear();
                    data_action = DATA_IDLE;
                    set_address(OPTIONS_ADDRESS);
                    push_history(address);
                    want_load = 1;
                    break;
                }
                if (letter == 'a' && in.key_shift[ki]) {
                    switch_open();
                    dirty = 1;
                    continue;
                }
                if (in.key_shift[ki] && (k == KEY_PAGE_UP || k == KEY_PAGE_DOWN)) {
                    tab_move(tab_index, (tab_index + (k == KEY_PAGE_UP ? tab_count-1 : 1))%tab_count);
                    dirty = 1;
                    continue;
                }
                if (letter == 't' && in.key_shift[ki]) tab_request = TAB_REOPEN;
                else if (letter == 'k' && in.key_shift[ki]) tab_request = TAB_DUPLICATE;
                else if (k == KEY_PAGE_UP) tab_request = (tab_index+tab_count-1)%tab_count;
                else if (k == KEY_PAGE_DOWN) tab_request = (tab_index+1)%tab_count;
                else if (k == '9') tab_request = tab_count - 1;
                else if (k >= '1' && k <= '8' && (int)(k - '1') < tab_count) tab_request = k - '1';
                else if (letter == 't') tab_request = private_tab ? TAB_PRIVATE : TAB_NEW;
                else if (letter == 'p' && in.key_shift[ki]) tab_request = TAB_PRIVATE;
                else if (letter == 'w') tab_request = TAB_CLOSE;
                else if (k == '\t') tab_request = (tab_index + (in.key_shift[ki] ? tab_count-1 : 1)) % tab_count;
                if (tab_request >= 0) { dirty = 1; break; }
            }
            if (jump_slot >= 0 && jump_slot == player) {
                if (!KEY_CTRL(raw)) { jump_key(k); dirty = 1; continue; }
                jump_slot = -1;
            }
            if (player >= 0 && KEY_CTRL(raw) && key_ctrl_letter(raw) == 'j' &&
                !bar.focused && !find_field.focused && jd_media[player].m.duration > 0) {
                jump_open();
                dirty = 1;
                continue;
            }
            if (KEY_CTRL(raw) && (k == '+' || k == '=' || k == '-' || k == '0')) {
                int size = k == '0' ? default_px : root_px + (k == '-' ? -2 : 2);
                if (size >= 10 && size <= 28 && size != root_px) {
                    root_px = size;
                    laid_for = -1;
                    want_width = dirty = 1;
                }
                continue;
            }
            if (k == KEY_F1 + 8 && !theater && !want_load) {
                int next = reading ? 0 : reading_start();
                if (!reading && !next) { say("No readable text on this page", 0); dirty = 1; continue; }
                if (focus_node >= 0 || jd_edit_active() >= 0 || frame_has_focus()) give_focus(-1);
                if (find_field.focused) find_close();
                bar.focused = bar_fresh = 0;
                suggest_clear();
                sel_on = menu_open = 0;
                if (next) { reading_scroll = scroll; scroll = 0; }
                else scroll = reading_scroll;
                reading = next;
                relayout(view_w - UI_PAD * 2);
                /* Skip decorative lead-ins taller than the reading area.
                   Scrolling up still reaches the original lead image. */
                if (reading) {
                    for (int i = 0; i < page.nitems; i++) {
                        const litem *it = &page.items[i];
                        if (it->kind != LK_TEXT || it->at < 0 || it->w <= 0) continue;
                        if (it->y >= view_h - 40) scroll = it->y - 24;
                        break;
                    }
                }
                publish_text();
                dirty = 1;
                continue;
            }
            /* Ctrl+F is the desktop's search. Ctrl+G searches the entire
               page, including words beyond the desktop's 4 KiB sample. */
            if (KEY_CTRL(raw) && key_ctrl_letter(raw) == 'g') {
                if (find_field.focused) {
                    find_word(in.key_shift[ki] ? -1 : 1, view_h);
                    dirty = 1;
                    continue;
                }
                if (focus_node >= 0 || jd_edit_active() >= 0 || frame_has_focus()) give_focus(-1);
                bar.focused = bar_fresh = 0;
                suggest_clear();
                find_field.focused = 1;
                find_field.len = find_field.cursor = 0;
                find_item = find_index = -1;
                find_text[0] = 0;
                sel_on = menu_open = 0;
                dirty = 1;
                continue;
            }
            if (KEY_CTRL(raw) && key_ctrl_letter(raw) == 'l' && find_field.focused) {
                find_close();
            }
            if (find_field.focused) {
                if (k == 27) find_close();
                else if (k == '\n' || k == KEY_DOWN || k == KEY_UP)
                    find_word(k == KEY_UP || in.key_shift[ki] ? -1 : 1, view_h);
                else {
                    char prior[sizeof(find_text)];
                    strcpy(prior, find_text);
                    ui_field_key(&find_field, raw);
                    if (strcmp(prior, find_text)) {
                        find_index = -1;
                        find_word(1, view_h);
                    }
                }
                dirty = 1;
                continue;
            }
            if (k == KEY_F1 + 4 || (KEY_CTRL(raw) &&
                (key_ctrl_letter(raw) == 'r' || key_ctrl_letter(raw) == 'u'))) {
                if (visit_history(0)) {
                    site_readers_off = in.key_shift[ki] || key_ctrl_letter(raw) == 'u';
                    reader_once = !site_readers_off && !yt_is_watch(&here);
                    watch_click = !site_readers_off && yt_is_watch(&here);
                    want_load = dirty = 1;
                }
                continue;
            }
            if (KEY_CTRL(raw) && key_ctrl_letter(raw) == 'y' && in.key_shift[ki] && watch_picture()) {
                theater = !theater;
                dirty = 1;
                continue;
            }
            if (!bar.focused && (theater || (focus_node < 0 && !frame_has_focus())) && player_key(raw)) {
                dirty = 1;
                continue;
            }
            /* Escape puts the right button's menu away and does nothing
               else: the page and the bar never hear it. */
            if (menu_open && k == 27) {
                menu_open = 0;
                dirty = 1;
                continue;
            }
            /* ctrl+L is the address bar's, whatever has the keyboard: what
               is typed next replaces the address, as after a click. */
            if (KEY_CTRL(raw) && key_ctrl_letter(raw) == 'l') {
                if (focus_node >= 0 || jd_edit_active() >= 0 || frame_has_focus()) give_focus(-1);
                bar.focused = 1;
                bar_fresh = 1;
                dirty = 1;
                continue;
            }
            /* ctrl+N is another window, on the start page. */
            /* ctrl+S keeps the page in the downloads folder. */
            if (KEY_CTRL(raw) && key_ctrl_letter(raw) == 's') {
                save_page();
                dirty = 1;
                continue;
            }
            if (KEY_CTRL(raw) && key_ctrl_letter(raw) == 'n') {
                open_window(0);
                dirty = 1;
                continue;
            }
            /* ctrl+D keeps the page in the bookmarks, or lets it go, and says
               so on the status line and the console. */
            if (KEY_CTRL(raw) && key_ctrl_letter(raw) == 'd' && hist_at >= 0
                && !w_same_fold(hist[hist_at].text, START_ADDRESS)) {
                int kept = bm_toggle(hist[hist_at].text, title[0] ? title : hist[hist_at].text);
                say(kept > 0 ? "kept in the bookmarks: " : kept == 0 ? "let go from the bookmarks: "
                                                                     : "the bookmarks could not be written: ",
                    title[0] ? title : hist[hist_at].text);
                announce_page();
                dirty = 1;
                continue;
            }
            if (bar.focused) {
                if (k=='\t') {
                    if (sg_n) {
                        sg_at=(sg_at+(in.key_shift[ki] ? (sg_at<0 ? 0 : -1) : 1)+sg_n)%sg_n;
                    } else {
                        bar.focused=bar_fresh=0;
                        if (hist_at>=0) set_address(hist[hist_at].text);
                        int y=tab_next(in.key_shift[ki]);
                        if (y>=0 && (y<scroll || y>scroll+view_h-40)) scroll=y-view_h/3;
                    }
                    dirty=1;
                } else if (KEY_CTRL(raw) && key_ctrl_letter(raw) == 'a') {
                    bar_fresh = 1;
                    bar.cursor = bar.len;
                    dirty = 1;
                } else if (KEY_CTRL(raw) && (key_ctrl_letter(raw) == 'c' || key_ctrl_letter(raw) == 'x')) {
                    clip_set(address, bar.len);
                    if (key_ctrl_letter(raw) == 'x') {
                        set_address("");
                        suggest_clear();
                        dirty = 1;
                    }
                } else if (bar_fresh && (k == 8 || k == KEY_DELETE)) {
                    set_address("");
                    suggest_clear();
                    bar_fresh = 0;
                    dirty = 1;
                } else if (k == '\n') {
                    bar.focused = 0;
                    bar_fresh = 0;
                    if (sg_at >= 0 && sg_at < sg_n) {
                        if (suggest_switch(sg_at)) { dirty = 1; break; }
                        set_address(sg_addr[sg_at]);
                    }
                    suggest_clear();
                    /* A sentence rather than an address is something to
                       look for, which is what an address bar has meant for
                       twenty years. */
                    go_or_search(address);
                    if (!same_document(address, 0)) { push_history(address); want_load = 1; }
                } else if ((k == KEY_DOWN || k == KEY_UP) && sg_n > 0) {
                    if (k == KEY_DOWN) sg_at = sg_at + 1 < sg_n ? sg_at + 1 : sg_at;
                    else sg_at = sg_at >= 0 ? sg_at - 1 : -1;
                } else if (k == 27) {
                    bar.focused = 0;
                    bar_fresh = 0;
                    suggest_clear();
                    set_address(hist_at >= 0 ? hist[hist_at].text : address);
                } else {
                    int pasting = KEY_CTRL(raw) && key_ctrl_letter(raw) == 'v';
                    if (bar_fresh && ((!KEY_IS_SPECIAL(k) && k >= ' ' && !KEY_CTRL(raw)) || pasting)) {
                        address[0] = 0;
                        bar.len = 0;
                        bar.cursor = 0;
                    }
                    bar_fresh = 0;
                    ui_field_key(&bar, raw);
                }
                continue;
            }
            /* The page hears the key first and may keep it (jsdom.h,
               jsdom_key_down); a handler may give one of its fields the
               keyboard, which then takes the key, as in a browser. */
            if (!reading && jsdom_live() && frame_key(raw,in.key_shift[ki])) { dirty=1; continue; }
            int kept = jsdom_live() && jsdom_key_down(raw);
            if (follow_page_focus()) dirty = 1;
            field_sync();
            if (kept) {
                dirty = 1;
            } else if (k == 27 && doc.npop && jd_pop_dismiss(&doc,-1,1)) {
                lay_hits_forget();
                relayout(view_w - UI_PAD * 2);
                dirty = 1;
            } else if (k == '\t') {
                int at = tab_next(in.key_shift[ki]);
                if (at >= 0 && (at < scroll || at > scroll + view_h - 40)) scroll = at - view_h / 3;
                dirty = 1;
            } else if (focus_node < 0 && !reading && edit_keyboard(raw,in.key_shift[ki])) {
                dirty = 1;
            } else if (focus_node >= 0) {
                int ck = lay_control_kind(&doc, focus_node);
                if (k == 27 || dom_attr(&doc, focus_node, "disabled")) {
                    give_focus(-1);
                } else if (ck == CTL_SELECT) {
                    if (!KEY_CTRL(raw)) {
                        pick_open(focus_node,0);
                        if (!pick_layout(view_x, view_y, view_w, view_h)) picker = -1;
                        else if (k != ' ' && k != '\n') pick_key(k, view_w-2*UI_PAD);
                    }
                } else if (ck == CTL_BUTTON) {
                    int node = focus_node;
                    if ((k == ' ' || k == '\n') && !KEY_CTRL(raw) &&
                        !jsdom_click_with(node, 0, 0, 0, in.key_shift[ki]))
                        button_default(node);
                } else if (k == '\n' && ck != CTL_AREA) {
                    /* Return in a field sends the form it is in, which is
                       how a search box has always worked and the only way
                       to use one that has no button beside it. */
                    int f = form_of(focus_node);
                    focus_control(-1);
                    /* The page hears of it first, and may send it its own
                       way instead (jsdom.h, jsdom_submitting). */
                    int sender = -1;
                    for (int j = 0; f >= 0 && j < doc.count; j++)
                        if (submit_button(j) && form_of(j) == f) { sender = j; break; }
                    if (sender < 0) {
                        if (f >= 0 && !jsdom_submitting(f)) submit_form(f);
                    } else if (!dom_attr(&doc, sender, "disabled") &&
                               !jsdom_click_with(sender, 0, 0, 0, 0))
                        button_default(sender);
                } else if (ck == CTL_CHECK || ck == CTL_RADIO) {
                    if (k == ' ' && activate_choice(focus_node, ck)) {
                        jsdom_toggled(focus_node);
                        relayout(view_w - UI_PAD * 2);    /* as a click does */
                    }
                } else if (focus_field.focused) {
                    int changed=field_edit(&doc,focus_node,&focus_field,&field_anchor,raw,in.key_shift[ki],0,0);
                    if (changed) field_set_value(focus_node,focus_buf);
                    field_publish();
                    if (changed) jsdom_typed(focus_node);
                }
                dirty = 1;
            } else if (KEY_CTRL(raw) && key_ctrl_letter(raw) == 'c') {
                /* The page's words: a field's own are copied by the field. */
                sel_range();
                if (sel_lo >= 0) sel_copy();
                dirty = 1;
            } else if (KEY_CTRL(raw) && key_ctrl_letter(raw) == 'a') {
                sel_on = 1;
                sel_all = 1;
                sel_range();
                if (sel_lo >= 0) sel_say();
                dirty = 1;
            } else if (k == 27 && sel_on) {
                sel_on = 0;
                dirty = 1;
            } else {
                int pg = view_h - 40;
                if (k == KEY_DOWN)       scroll += 40;
                else if (k == KEY_UP)    scroll -= 40;
                else if (k == KEY_PAGE_DOWN) scroll += pg;
                else if (k == KEY_PAGE_UP)   scroll -= pg;
                else if (k == KEY_HOME)  scroll = 0;
                else if (k == KEY_END)   scroll = page.height;
                else if (k == ' ')       scroll += pg;
                else if (k == '+' || k == '=') {
                    if (root_px < 28) { root_px += 2; want_width = 1; laid_for = -1; }
                } else if (k == '-') {
                    if (root_px > 10) { root_px -= 2; want_width = 1; laid_for = -1; }
                } else if (k == KEY_LEFT || k == KEY_RIGHT) {
                    if (visit_history(k == KEY_LEFT ? -1 : 1)) want_load = 1;
                }
            }
            if (jsdom_live()) jsdom_key_up(raw);
        }

        /* What the bar suggests for what is typed in it, found again when
           that changes, and gone when the bar has not the keyboard. */
        if (bar.focused && !bar_fresh && address[0]) {
            if (!w_same(address, sg_for)) { suggest_find(address); dirty = 1; }
        } else if (sg_n || sg_for[0]) {
            suggest_clear();
            dirty = 1;
        }

        /* A handler for what was typed may have changed the page. */
        if (jsdom_live() && jsdom_changed()) {
            relayout(view_w - UI_PAD * 2);
            dirty = 1;
        }

        /* Anything the page asked to have done later. A page that calls
           setTimeout and is never called back is not slow: it is stopped
           part of the way through whatever it was doing. */
        if (watch_styles && jsdom_live() && (!theater ||
            (!theater_started && shell_since && ticks() - shell_since >= 2000))) {
            watch_styles = 0;
            styles_live = pics_follow_on = 1;
            sheets_remake();
            gather_pictures();
            relayout(view_w - UI_PAD * 2);
            gather_backgrounds();
            dirty = 1;
        }
        jd_timer_slice = theater ? 2 : 0;
        /* A completed response gets its turn before a delayed timeout
           can abort it. Only one request pump per pass. */
        if (theater && watch_picture() && player == jd_media_sound_owner && jd_media[player].m.playing) {
            double ranges[64], pos = jd_media[player].m.position;
            int n = jd_media_buffered(player, ranges, 32);
            for (int k = 0; k < n; k++) {
                if (ranges[2*k] > pos + 0.05 || ranges[2*k+1] <= pos + 0.3) continue;
                movie_slot = player;
                movie_win = win;
                movie_limit = ranges[2*k+1] - 0.15;
                movie_due = ticks() + 4;
                movie_credit = 500;
                break;
            }
        }
        int early_network = theater && jsdom_live() && (jd_requests_under_way() || jd_requests_waiting());
        int page_changed = early_network && jsdom_requests() && jsdom_changed();
        if (jsdom_live() && jsdom_timers() && jsdom_changed()) page_changed = 1;
        movie_slot = -1;
        if (watch_recover_jump()) dirty = 1;
        if (page_changed) {
            relayout(view_w - UI_PAD * 2);
            /* This pass already included pictures decoded since the
               previous layout. Publish the updated text just once. */
            if (pics_relayout) {
                pics_relayout = 0;
                pics_laid_at = ticks();
                publish_text();
            }
            dirty = 1;
        }
        /* One play request for a clicked video. Never restart a pause
           or change the user's mute or volume settings. */
        if (watch_start && jsdom_live() && yt_is_watch(&here)) {
            int attached = 0;
            for (int i = 0; i < JD_MEDIA; i++) {
                jdmedia *d = &jd_media[i];
                if (!d->el || !d->ms || !jd_connected(d->node)) continue;
                attached = 1;
                if (!d->vw) continue;
                watch_start = 0;
                if (d->paused && !d->error && !d->m.ended && d->m.position == 0)
                    jd_player_command(i, JM_TOGGLE);
                break;
            }
            /* Some watch pages wait at the poster without attaching any
               source. Forward the user's video choice once to the player's
               own Play button, never to an overlay or unrelated control. */
            if (!attached && here.secure && theater && shell_since &&
                ticks() - shell_since >= 75 && ticks() - shell_since < 2000 && !in.pressed && !in.released) {
                int root = jd_by_id("movie_player");
                static const char play[] = "ytp-large-play-button";
                for (int el = root; el >= 0; el = dom_next(&doc, el, root)) {
                    if (doc.nodes[el].kind != DN_ELEMENT || !w_same(dom_tag_name(&doc, el), "button") ||
                        !dom_has_class(&doc, el, play, sizeof(play) - 1)) continue;
                    watch_start = 0;
                    jd_fire_click(el, 0, 0, 0);
                    dirty = 1;
                    break;
                }
            }
        }

        /* A video's new frame is drawn, on its own when nothing else
           changed; one whose size changed is laid out again first
           (jsmedia.h). A canvas drawn on is drawn the same way. */
        if (jsdom_live()) {
            int resized = 0;
            if (jsdom_media_frames(&resized)) video_due = 1;
            if (jsdom_canvas_drawn()) video_due = 1;
            if (resized) { relayout(view_w - UI_PAD * 2); dirty = 1; }
        }

        /* And anything it asked the network for: started, and the answers
           that have come handed over (asks, below). */
        if (!early_network && jsdom_live() && jsdom_requests() && jsdom_changed()) {
            relayout(view_w - UI_PAD * 2);
            dirty = 1;
        }
        asks_tidy();

        /* And the page's pictures, drawn as they come: laid out again at
           most four times a second while more are coming, and once when the
           last has. */
        if (pics_moved) { pics_moved = 0; pics_relayout = 1; }
        if (npic_wait) {
            int came = pictures_pump();
            if (came & 1) pics_relayout = 1;
            if (came & 2) dirty = 1;
            if (came & 4) { status_compose(); dirty = 1; }
        }
        /* Animating pages can change on every pass. While pictures
           remain, the queue schedules another pass, so fold new sizes
           into that layout instead of walking the tree twice per frame.
           Always finish the last batch before announcing the page. */
        if (pics_relayout && (!npic_wait || (!page_changed && ticks() - pics_laid_at >= 25))) {
            pics_relayout = 0;
            pics_laid_at = ticks();
            relayout(view_w - UI_PAD * 2);
            publish_text();
            dirty = 1;
        }
        if (announce_owed && !npic_wait) announce_page();

        /* Where a form asked to go, once the click or the key that sent
           it has been dealt with. */
        /* The history buttons, pressed by a script. */
        if (hist_go) {
            hist_go = 0;
            if (visit_history(want_hist)) want_load = 1;
            dirty = 1;
        }
        if (address_moved) { address_moved = 0; dirty = 1; }

        if (want_go) {
            want_go = 0;
            nav_from_here();
            load_post = go_is_post;
            set_address(go_to);
            if (go_replace && hist_at >= 0) w_copy(hist[hist_at].text, URL_TEXT, go_to, URL_TEXT);
            else push_history(go_to);
            go_replace = 0;
            want_load = 1;
            dirty = 1;
        }

        if (tab_request >= 0) {
            switch_hide();
            int changed = tab_activate(tab_request);
            tab_request = -1;
            tab_url[0] = tab_label[0] = 0;
            if (changed < 0) break;
            if (changed) {
                dirty = 1;
                if (changed == 1) want_load = 1;
                view_y = TOOLBAR_H + 3;
                view_h = h - view_y - UI_ROW - 3;
                if (view_h < 40) view_h = 40;
                css_view_h = view_h;
                if (changed == 3) {
                    want_load = 0;
                    want_width = 0;
                    last_hover = -2;
                    find_close();
                    css_view_w = view_w - UI_PAD * 2;
                    ++page_loads;   /* shared layout scratch belongs to the last tab */
                    relayout(css_view_w);
                    jsdom_view(css_view_w, view_h, scroll);
                    publish_text();
                    laid_for = view_w;
                    laid_height = view_h;
                    player_stamp = speed_stamp = -1;
                }
                in.pressed = in.released = in.middle_released = 0;
                scrolled = 0;
            }
        }
        /* Focusing or blurring a control can reveal a menu entirely in
           CSS, without a DOM mutation. Use the same state as matches(). */
        if (!want_load && match.focus != jsdom_active() + 1) {
            relayout(view_w - UI_PAD * 2);
            dirty = 1;
        }
        if (scrolled && !reading && !menu_open && !want_load && jsdom_live() &&
            in.mx>=view_x && in.mx<view_x+view_w && in.my>=view_y && in.my<view_y+view_h) {
            int x=in.mx-view_x-UI_PAD,y=in.my-view_y+scroll;
            if (frame_wheel(page_node(lay_node_at(&page,x,y)),x,y,-scrolled*48)) scrolled=0;
        }
        if (jf_repaint) { dirty=1; jf_repaint=0; }
        scroll -= scrolled * 48;

        if (find_field.focused && find_reflow) find_word(0, 0);
        int limit = page.height - view_h;
        if (limit < 0) limit = 0;
        if (scroll > limit) scroll = limit;
        if (scroll < 0) scroll = 0;

        /* --- is there anything to redraw ------------------------------------
         *
         * Drawing a page of a few thousand words takes long enough that the
         * window manager can composite the window halfway through one, and
         * what it puts on the screen is then a page with no toolbar over it.
         * Every frame was a chance at that, sixty times a second, for a
         * window nobody was touching.
         *
         * So a frame is drawn when something happened and not otherwise, and
         * the chrome is drawn before the page rather than after it, so that
         * the half a frame anybody can catch is a window with its toolbar and
         * part of a page rather than a page with no window around it. */
        int slot = browser_player_next(player < 0 ? -1 : player - 1);
        if (slot != player || (!in.down && !in.released) || find_field.focused) scrub = -1;
        if (slot != player) { jump_slot = -1; player = slot; dirty = 1; }
        /* A verification response or recovery can change the overlay
           without a new frame, DOM mutation or change in whole seconds. */
        int verification = watch_blocked() ? (watch_replay_target() >= 0 ? 2 : 1) : 0;
        if (verification_stamp != verification) { verification_stamp = verification; dirty = 1; }
        if (player >= 0) {
            jdmedia *d = &jd_media[player];
            double pos = jd_media_now(player);
            int stamp = (pos >= 0 && pos < 3600000 ? (int)pos : 0) * 256 +
                        d->paused + 2 * d->m.muted + 4 * d->waiting + 8 * !!d->error +
                        16 * (int)(d->m.volume * 10);
            int speed = (int)(d->m.speed * 100 + 0.5);
            if (player_stamp != stamp || speed_stamp != speed) {
                dirty = 1;
                player_stamp = stamp;
                speed_stamp = speed;
            }
        }
        if (in.mx != last_mx || in.my != last_my) dirty = 1;
        if (in.nkeys || in.pressed || in.released || in.middle_pressed || in.middle_released || in.right_pressed
            || scrolled)
            dirty = 1;
        if (scroll != last_scroll || want_load) dirty = 1;
        last_mx = in.mx;
        last_my = in.my;
        last_scroll = scroll;

        if ((picker >= 0 || switch_field.focused) && video_due) dirty = 1;
        if (!dirty && video_due && !want_load) {
            ui_theme vt = ui_load_theme();
            int alone = draw_video_frames(&s, win, view_x, view_y, view_w, view_h, vt.well);
            if (alone > 0) { video_due = 0; frames_alone++; browser_wait(win); continue; }
            if (alone == 0) video_due = 0;            /* no video in sight: nothing to draw */
            else dirty = 1;                           /* drawn with the page, and counted so */
        }
        if (!dirty) { browser_wait(win); continue; }
        if (video_due) frames_whole++;
        dirty = 0;
        video_due = 0;

        /* The theme comes off the disk, so it is read on a frame that is
           being drawn rather than on every pass of this loop. */
        ui_theme t = ui_load_theme();

        if (want_load) {
            want_load = 0;
            sel_on = 0;
            if (announce_owed) announce_page();  /* the last page, as far as it got */
            /* A reader asking for an address starts the count again; a page
               asking on their behalf does not, or a pair of pages pointing
               at each other would go round for ever. */
            if (!go_is_refresh) refreshes = 0;
            go_is_refresh = 0;
            /* Internal pages and local files have no network wait. */
            if (w_starts_fold(address, "https://") || w_starts_fold(address, "http://")) {
                fill(&s, t.bg);
                ui_toolbar(&s, &t, w, TOOLBAR_H);
                ui_label(&s, &t, UI_PAD, TOOLBAR_H + 20, "Loading page...");
                win_commit(win);
            }

            int restore = hist_at >= 0 ? hist[hist_at].scroll : 0;
            loading_frame = !restore && (w_starts_fold(address, "https://") || w_starts_fold(address, "http://"));
            load(address, view_w - UI_PAD * 2, 0);
            loading_frame = 0;
            if (restore > 0) {
                int max_scroll = page.height - view_h;
                scroll = max_scroll <= 0 ? 0 : restore < max_scroll ? restore : max_scroll;
            }
            scrub = -1;
            player = browser_player_next(-1);
            find_close();

            /* Where it landed, which is not always where it was sent: a
               redirect is a different address and the bar has to say so, or
               every relative link on the page is resolved against a page
               nobody is looking at. */
            char landed[URL_TEXT];
            if (w_starts_fold(address, "about:"))
                w_copy(landed, sizeof(landed), address, sizeof(landed));
            else
                url_text(&here, landed, sizeof(landed));
            if (!w_starts_fold(address, "about:")) attach_hash(landed, address);
            set_address(landed);
            if (!restore && *hash_part(landed)) scroll_to_hash(hash_part(landed));
            if (hist_at >= 0) w_copy(hist[hist_at].text, URL_TEXT, landed,
                                     URL_TEXT);
            w_copy(announce_at, sizeof(announce_at), landed, sizeof(announce_at));

            /* And what it came to, on the console, where nobody on the
               desktop sees it: a machine driven over its serial line has no
               other way to know what a page turned into (sitecheck.py). */
            /* What the last page's videos cost: frames drawn on their own,
               and with the whole page (frame_cost.py looks). */
            if (frames_alone || frames_whole) {
                puts("browser: video frames drawn alone ");
                putn(frames_alone);
                puts(", with the page ");
                putn(frames_whole);
                putc('\n');
            }
            frames_alone = frames_whole = 0;
            /* Said once its pictures are in too (announce_page), which is
               what anything reading the console takes this line to mean. */
            if (tab_focus) {
                if (focus_node >= 0 || jd_edit_active() >= 0 || frame_has_focus()) give_focus(-1);
                bar.focused = bar_fresh = 1;
                tab_focus = 0;
            }
            announce_owed = 1;
            if (!npic_wait) announce_page();
            laid_for = view_w;
            laid_height = view_h;
            want_width = 0;
        }

        fill(&s, t.bg);

        int dx = in.mx - (view_x + UI_PAD);
        int dy = in.my - view_y + scroll;
        over_link = -1;
        int node_under = -1;
        if (watch_blocked() && ui_hit(&in,view_x,view_y,view_w+UI_SCROLL_W,view_h)) {
            if (in.released && scrub<0 && !menu_open && !switch_field.focused && !(bar.focused && sg_n>0)) {
                int wide=view_w+UI_SCROLL_W, mid=view_x+wide/2;
                int row=view_y+view_h/2+(view_h>=128 ? 16 : 4);
                int replay = wide >= 370 && watch_replay_target() >= 0;
                int left = mid - (replay ? 171 : 112);
                watch_range area;
                if (watch_available(&area,view_x,view_y,wide,view_h) &&
                    ui_hit(&in,area.x,area.y-12,area.width,24)) {
                    double f = (in.mx-area.x) / (double)area.width;
                    double at = area.start + f*(area.end-area.start);
                    /* A stopped player needs a full second to resume.
                       Leave a small margin for track timestamp rounding. */
                    if (at > area.end-1.05) at = area.end-1.05;
                    if (watch_resume(at)) dirty=1;
                } else if (wide<250 || view_h<84 || ui_hit(&in,left,row,106,30)) {
                    theater=0;
                    dirty=1;
                } else if (ui_hit(&in,left+118,row,106,30) && visit_history(0)) {
                    watch_click=1;
                    want_load=dirty=1;
                } else if (replay && ui_hit(&in,left+236,row,106,30)) {
                    if (watch_replay()) dirty=1;
                }
                in.released=0;
            }
            in.pressed=in.right_pressed=0;
        } else if (theater && watch_picture() && ui_hit(&in, view_x, view_y, view_w + UI_SCROLL_W, view_h)) {
            if (in.released && scrub < 0 && !menu_open && !(bar.focused && sg_n > 0)) {
                jd_player_command(player, JM_TOGGLE);
                in.released = 0;
                dirty = 1;
            }
            in.pressed = in.right_pressed = 0;
        } else if (in.my > view_y && in.my < view_y + view_h) {
            over_link = lay_link_at(&page, dx, dy);
            node_under = page_node(lay_node_at(&page, dx, dy));
        }

        /* The right button's menu takes the pointer while it is open: a row
           released on is chosen, a press anywhere else puts it away (and
           the release that follows it is nobody's), and what is under it is
           not the page's to hover or click. A right press elsewhere opens
           another, below. */
        int menu_on = 0, menu_pick = -1;
        if (menu_open) {
            int mx, my;
            menu_place(w, h, &mx, &my);
            int mh = menu_n * UI_ROW + UI_GAP * 2;
            menu_on = in.mx >= mx && in.mx < mx + menu_w && in.my >= my && in.my < my + mh;
            if (menu_on) {
                over_link = -1;
                node_under = -1;
                in.right_pressed = 0;
            }
            if (in.released && menu_on) {
                int row = (in.my - my - UI_GAP) / UI_ROW;
                if (in.my - my >= UI_GAP && row >= 0 && row < menu_n) {
                    menu_pick = menu_act[row];
                    menu_open = 0;
                }
                in.released = 0;
                in.pressed = 0;
            } else if ((in.pressed && !menu_on) || in.middle_pressed || scrolled) {
                menu_open = 0;
                menu_swallow = in.pressed || in.middle_pressed;
                in.pressed = 0;
                in.middle_pressed = 0;
            }
            if (!menu_open) dirty = 1;
        }
        if (menu_swallow && (in.released || in.middle_released)) {
            in.released = 0;
            in.middle_released = 0;
            menu_swallow = 0;
        }
        if (menu_pick >= 0) {
            if (menu_do(menu_pick)) want_load = 1;
            dirty = 1;
        }

        /* The right button on the page: the page hears contextmenu first,
           and a page that draws a menu of its own keeps the press. */
        if (in.right_pressed && in.my > view_y && in.my < view_y + view_h
            && in.mx > view_x && in.mx < view_x + view_w + UI_SCROLL_W) {
            in.right_pressed = 0;
            int kept = node_under >= 0 && jsdom_live() && jsdom_context_menu(node_under, dx, in.my - view_y);
            if (jsdom_live() && jsdom_changed()) {
                relayout(view_w - UI_PAD * 2);
                over_link = lay_link_at(&page, dx, dy);
            }
            if (kept) {
                menu_open = 0;
                puts("browser menu: kept by the page\n");
            } else {
                menu_build(over_link, node_under, in.mx, in.my);
            }
            dirty = 1;
        }

        /* Words selected by dragging. A press in the page's view starts one
           once the pointer has gone five pixels with the button held, and
           the release that ends it is the selection's, not a click on what
           is under it (a link where the drag began is not followed). A
           press and a release in place is a click, and puts a selection
           away. */
        static int sel_press, sel_drag, sel_px, sel_py, sel_kept;
        static int drag_field = -1, drag_edit = -1, drag_an = -1, drag_ao, edit_down = -1;
        /* Presses counted while each comes within half a second of the last
           and where it was: the second selects the word under the pointer,
           the third its paragraph, and the release after either keeps it. */
        static int clicks, click_tick, click_x, click_y;
        int dbl_node = -1;
        if (in.pressed && !menu_on && !(bar.focused && suggest_row_at(in.mx,in.my)>=0)
            && in.my > view_y && in.my < view_y + view_h
            && in.mx > view_x && in.mx < view_x + view_w) {
            int now = ticks();
            int near = (dx - click_x) * (dx - click_x) + (dy - click_y) * (dy - click_y) <= 25;
            clicks = now - click_tick <= DOUBLE_TICKS && near ? clicks + 1 : 1;
            click_tick = now;
            click_x = dx;
            click_y = dy;
            sel_press = 1;
            sel_drag = 0;
            sel_px = dx;
            sel_py = dy;
            sel_kept = 0;
            int type = lay_control_kind(&doc, node_under);
            drag_field = (type == CTL_TEXT || type == CTL_AREA || type == CTL_PASSWORD)
                       && !dom_attr(&doc, node_under, "disabled") ? node_under : -1;
            drag_edit = reading || drag_field >= 0 ? -1 : jd_edit_host(node_under);
            edit_down = drag_edit;
            if (drag_edit >= 0) {
                int kept = edit_mouse(node_under,1,dx,in.my-view_y,in.ctrl,in.shift,clicks);
                bar.focused = 0;
                sel_on = sel_all = 0;
                if (!kept && !in.ctrl && jd_edit_host(node_under)==drag_edit && jd_connected(drag_edit)) {
                    int p, node = edit_point(drag_edit,dx,dy,&p);
                    jrange prior;
                    drag_an=node;
                    drag_ao=p;
                    if (in.shift && jd_edit_active()==drag_edit && jd_edit_range(drag_edit,&prior)) {
                        drag_an=jd_sel_reverse ? prior.en : prior.sn;
                        drag_ao=jd_sel_reverse ? prior.eo : prior.so;
                    }
                    edit_focus(drag_edit,drag_an,drag_ao,node,p);
                } else {
                    sel_press = 0;
                    follow_page_focus();
                }
                dirty = 1;
            }
            int wd = clicks >= 2 && drag_field < 0 && drag_edit < 0 ? word_at(dx, dy) : -1;
            if (wd >= 0) {
                if (clicks == 2) sel_words(wd, wd);
                else sel_paragraph(wd);
                sel_range();
                if (sel_lo >= 0) sel_say();
                sel_kept = 1;
            }
        }
        if (sel_press && in.down && !sel_drag
            && (dx - sel_px) * (dx - sel_px) + (dy - sel_py) * (dy - sel_py) >= 25) {
            sel_drag = 1;
            if (drag_field >= 0 && drag_field < doc.count) {
                bar.focused = 0;
                if (focus_node != drag_field) give_focus(drag_field);
                field_sync();
                if (focus_node == drag_field) field_click(drag_field, sel_px, sel_py, 0);
            }
            sel_on = drag_field < 0 && drag_edit < 0;
            sel_all = 0;
            sel_ax = sel_px;
            sel_ay = sel_py;
        }
        if (edit_down >= 0 && (in.released || !in.down)) {
            edit_mouse(node_under>=0 ? node_under : edit_down,0,dx,in.my-view_y,in.ctrl,in.shift,clicks);
            edit_down = -1;
            dirty = 1;
        }
        if (sel_drag && drag_edit >= 0) {
            if (jsdom_live() && drag_edit < doc.count && jd_connected(drag_edit)) {
                int p, node = edit_point(drag_edit,dx,dy,&p);
                jrange prior;
                if (jd_edit_active() != drag_edit || !jd_edit_range(drag_edit,&prior) ||
                    node != (jd_sel_reverse ? prior.sn : prior.en) || p != (jd_sel_reverse ? prior.so : prior.eo))
                    edit_focus(drag_edit,drag_an,drag_ao,node,p);
                dirty = 1;
            }
            if (in.released || !in.down) {
                in.released = sel_press = sel_drag = 0;
                drag_edit = -1;
            }
        }
        if (sel_drag && drag_field >= 0) {
            if (drag_field == focus_node && focus_field.focused) {
                field_click(drag_field, dx, dy, 1);
                dirty = 1;
            }
            if (in.released || !in.down) {
                in.released = sel_press = sel_drag = 0;
                drag_field = -1;
            }
        } else if (sel_drag) {
            sel_bx = dx;
            sel_by = dy;
        }
        if (in.released && sel_press) {
            if (sel_drag) {
                in.released = 0;
                sel_range();
                if (sel_lo >= 0) sel_say();
                else sel_on = 0;
            } else {
                if (sel_on && !sel_kept) sel_on = 0;
                if (clicks == 2) dbl_node = node_under;
            }
            sel_press = sel_drag = 0;
            dirty = 1;
        }

        /* :hover is a style, so an element coming under the pointer changes
           what the page looks like and the page has to be laid out again.
           Only when the element actually changed: doing it per frame lays
           out a whole document sixty times a second for a pointer that has
           not left the word it was on. */
        if (!menu_on && node_under != last_hover) {
            last_hover = node_under;
            hover_node = node_under;
            int reach[16], nr = css_hover_reach(&sheet, laid ? laid : &doc, node_under, reach, 16);
            int same = nr == hover_n;
            for (int k = 0; same && k < nr; k++) same = reach[k] == hover_reach[k];
            if (!same) {
                hover_n = nr;
                for (int k = 0; k < nr; k++) hover_reach[k] = reach[k];
                relayout(view_w - UI_PAD * 2);
                over_link = lay_link_at(&page, dx, dy);
            }
        }

        /* A suggestion clicked goes there, and the page under the list
           never hears of the click. */
        if (in.released && sg_n > 0 && bar.focused) {
            int row = suggest_row_at(in.mx, in.my);
            if (row >= 0) {
                in.released = 0;
                if (!suggest_switch(row)) {
                    set_address(sg_addr[row]);
                    suggest_clear();
                    push_history(address);
                    want_load = 1;
                }
                bar.focused = 0;
                bar_fresh = 0;
                dirty = 1;
            }
        }

        /* A click goes to the page before it goes to the browser.
         *
         * Which order that happens in is the whole behaviour of a menu, a
         * tab strip and every link that is really a button: the page gets
         * to say the ordinary consequence should not follow, and if it says
         * so, the link under the pointer is not followed. A browser that
         * navigated first would run the handler on a page that was already
         * leaving. */
        if (scrub >= 0 && in.released) {
            player_bar(&s, &in, &t, w, h);
            in.released = 0;
            scrub = -1;
            dirty = 1;
        }
        if (in.released) {
            for (int up = node_under; up >= 0; up = doc.nodes[up].parent) {
                if (lay_control_kind(&doc, up) != CTL_NONE && dom_attr(&doc, up, "disabled")) {
                    in.released = 0;
                    break;
                }
            }
        }
        if (in.released && !reading && node_under>=0 && doc.nodes[node_under].tag==T_IFRAME &&
            frame_click(node_under,dx,dy)) {
            bar.focused=0;
            jsdom_focused(node_under);
            page_active=jsdom_active();
            in.released=0;
            dirty=1;
        }
        /* In reading view, ordinary links follow their actual destination
           even on pages with a JavaScript router that cannot render it. */
        url_t reading_url;
        int direct = reading && in.released && over_link >= 0 && link_target(over_link, &reading_url);
        if (in.released && node_under >= 0 && jsdom_live() && !direct) {
            int stop = jsdom_click_with(node_under, dx, in.my - view_y, in.ctrl, in.shift);

            /* A handler that changed the document changed what is on the
               screen, and nothing else in this loop would notice: the
               layout is rebuilt on a resize, a hover or a load, and a click
               is none of those. */
            if (jsdom_changed()) {
                relayout(view_w - UI_PAD * 2);
                over_link = lay_link_at(&page, dx, dy);
                dirty = 1;
            }
            if (jsdom_error()[0] && !said_script_err) {
                said_script_err = 1;
                say("a script stopped: ", jsdom_error());
            }
            if (stop) in.released = 0;
        }
        if (in.released && !reading && jsdom_live() && node_under >= 0) {
            int host = jd_edit_host(node_under);
            if (host >= 0 && jd_connected(host) && !in.ctrl) {
                /* Focus and the DOM selection were settled on the press. */
                in.released = 0;
                dirty = 1;
            } else if (host < 0 && jd_edit_active() >= 0 && page_active == jsdom_active()) {
                give_focus(-1);
                dirty = 1;
            }
        }
        if (in.released && !reading && !jsdom_live() && node_under>=0) {
            int old=doc.npop;
            int hit=jd_pop_click(&doc,node_under,1);
            if (hit || old!=doc.npop) {
                lay_hits_forget();
                relayout(view_w - UI_PAD * 2);
                dirty=1;
            }
            if (hit) in.released=0;
        }
        /* A label activates its control only after the original click has
           bubbled without cancellation. Give the control its own cancellable
           click, then use the ordinary focus, checked and change paths. */
        if (in.released && !reading && node_under>=0) {
            int ctl=dom_label_target(&doc,node_under);
            if (ctl>=0) {
                node_under=ctl;
                if (jsdom_live()) {
                    if (jsdom_click_with(ctl,dx,in.my-view_y,in.ctrl,in.shift) ||
                        !jd_connected(ctl) || dom_attr(&doc,ctl,"disabled")) in.released=0;
                    if (jsdom_changed()) {
                        relayout(view_w - UI_PAD * 2);
                        dirty=1;
                    }
                }
            }
        }
        /* Native disclosure also works on pages with scripts disabled. */
        if (in.released && !reading && node_under >= 0) {
            int details = dom_details_target(&doc, node_under);
            if (details >= 0) {
                if (jsdom_live()) jd_toggle_details(details);
                else if (dom_attr(&doc, details, "open")) remove_page_attr(details, "open");
                else dom_attr_set(&doc, details, "open", "");
                lay_hits_forget();
                relayout(view_w - UI_PAD * 2);
                dirty = 1;
                in.released = 0;
            }
        }
        /* And after the second click in a place, dblclick. */
        if (dbl_node >= 0 && jsdom_live()) {
            jsdom_dblclick(dbl_node, dx, in.my - view_y);
            if (jsdom_changed()) {
                relayout(view_w - UI_PAD * 2);
                over_link = lay_link_at(&page, dx, dy);
                dirty = 1;
            }
        }

        /* A control takes the click before a link does. It comes after the
           page has had it, so a handler that says the ordinary thing should
           not happen has already cleared the release and neither the field
           nor the link sees it. */
        /* What is drawn inside a button -- its icon, its words -- is the
           button as far as a click goes. */
        for (int up = node_under; up >= 0; up = doc.nodes[up].parent)
            if (lay_button_box(&doc, up)) { node_under = up; break; }
        if (in.released && node_under >= 0) {
            int ck = lay_control_kind(&doc, node_under);
            if (ck != CTL_NONE && ck != CTL_HIDDEN) {
                in.released = 0;
                bar.focused = 0;
                dirty = 1;
                /* A box ticked or a choice made is laid out again even on a
                   page with no script: :checked rules (the menus pages open
                   with a hidden checkbox) follow it, and did not. */
                int toggled = 0;

                if (ck == CTL_CHECK || ck == CTL_RADIO) {
                    toggled = activate_choice(node_under, ck);
                    give_focus(node_under);
                    if (toggled) jsdom_toggled(node_under);
                } else if (ck == CTL_SELECT) {
                    give_focus(node_under);
                    pick_open(node_under,0);
                } else if (ck == CTL_BUTTON) {
                    give_focus(node_under);
                    button_default(node_under);
                } else {
                    int same = focus_node == node_under && focus_field.focused;
                    if (!same) give_focus(node_under);
                    field_sync();
                    if (focus_field.focused && focus_node == node_under) {
                        field_click(node_under, dx, dy, same && in.shift);
                        if (clicks >= 2 && !in.shift) field_word(clicks > 2);
                    }
                }
                if (toggled | (jsdom_live() && jsdom_changed())) {
                    relayout(view_w - UI_PAD * 2);
                    over_link = lay_link_at(&page, dx, dy);
                }
            }
        }

        /* Clicking anywhere else puts the field down, so that what is typed
           next scrolls the page rather than going into a box nobody is
           looking at. */
        if (in.released && (focus_node >= 0 || (node_under < 0 && jd_edit_active() >= 0) ||
            (page_active>=0 && jf_get(page_active)))
            && (node_under < 0
                || lay_control_kind(&doc, node_under) == CTL_NONE))
            give_focus(-1);

        /* Middle-click or Ctrl+click leaves this page in place. The page
           has had a ctrl click already, told it was one, and may have kept
           it; a middle click is never a page's click. */
        if (over_link >= 0 && (in.middle_released || (in.released && (in.ctrl || in.shift)))) {
            in.released = 0;
            url_t next;
            const char *href = page.text + page.links[over_link].href;
            if (!w_starts_fold(href, "play:") && link_target(over_link, &next)) {
                char text_of[URL_TEXT];
                url_text(&next, text_of, sizeof(text_of));
                attach_hash(text_of, href);
                if ((private_tab || links_in_tabs) && !in.shift) tab_queue(over_link, text_of);
                else open_window(text_of);
                dirty = 1;
            }
        }

        if (over_link >= 0 && in.released) {
            in.released = 0;
            url_t next;
            char text_of[URL_TEXT];
            text_of[0] = 0;
            if (link_target(over_link, &next)) url_text(&next, text_of, sizeof(text_of));
            if (follow_link(page.text + page.links[over_link].href, text_of)) want_load = 1;
        }

        /* --- the toolbar --------------------------------------------------- */
        ui_toolbar(&s, &t, w, TOOLBAR_H);
        tab_strip(&s, &in, &t, w);
        int bx = UI_PAD;
        if (w >= 260) {
            if (ui_button(&s, &in, &t, bx, UI_PAD, 34, "<") && visit_history(-1)) want_load = 1;
            bx += 34 + 4;
            if (ui_button(&s, &in, &t, bx, UI_PAD, 34, ">") && visit_history(1)) want_load = 1;
            bx += 34 + UI_GAP;
        }
        if (w >= 340) {
            if (ui_button(&s, &in, &t, bx, UI_PAD, 62, "Reload") && visit_history(0)) {
                site_readers_off = in.shift;
                reader_once = !in.shift && !yt_is_watch(&here);
                watch_click = !in.shift && yt_is_watch(&here);
                want_load = 1;
            }
            bx += 62 + UI_GAP;
        }

        int finding = find_field.focused;
        int go_w = finding ? 58 : 40;
        int field_w = w - bx - go_w - UI_GAP - UI_PAD;
        int find_buttons = finding && field_w >= 230;
        if (find_buttons) field_w -= 58 + 34 + UI_GAP*2;
        int history_button = !finding && w >= 660;
        if (history_button) field_w -= 70 + UI_GAP;
        int extra = !finding && w >= 530;
        if (extra) field_w -= 110 + UI_GAP*2;
        if (field_w < 40) field_w = 40;
        sg_bar_x = bx;
        sg_bar_w = field_w;
        if (finding) {
            ui_field_draw(&s, &in, &t, bx, UI_PAD, field_w, &find_field,
                          field_w >= 160 ? "Find on this page" : "Find");
            if (find_buttons) {
                bx += 58 + UI_GAP;
                if (ui_button(&s, &in, &t, bx + field_w - 58, UI_PAD, 58, "Prev")) {
                    find_field.focused = 1;
                    find_word(-1, view_h);
                    dirty = 1;
                }
                if (ui_button(&s, &in, &t, bx + field_w + go_w + UI_GAP*2, UI_PAD, 34, "X")) {
                    find_close();
                    dirty = 1;
                }
            }
        } else {
            /* Keep the origin visible when the field is idle. */
            ui_field display = bar;
            if (!bar.focused || bar_fresh) display.cursor = 0;
            if (ui_field_draw(&s, &in, &t, bx, UI_PAD, field_w, &display,
                              field_w >= 196 ? "Search or enter address" : "URL"))
                bar_fresh = 1;
            bar.focused = display.focused;
            if (bar.focused && bar_fresh && bar.len) {
                int ty = UI_PAD + (UI_BTN_H - face_h(UI_FACE_BODY)) / 2;
                int width = face_w(address, UI_FACE_BODY);
                if (width > field_w - UI_PAD * 2) width = field_w - UI_PAD * 2;
                rect(&s, bx + 2, ty - 2, field_w - 4, face_h(UI_FACE_BODY) + 4, t.well);
                rect(&s, bx + UI_PAD - 2, ty - 2, width + 4, face_h(UI_FACE_BODY) + 4, t.soft);
                face_draw_clip(&s, bx + UI_PAD, ty, bx + 2, bx + field_w - 2,
                               address, t.fg, UI_FACE_BODY);
            }
        }
        if (extra) {
            if (in.right_pressed && ui_hit(&in, bx + field_w + UI_GAP, UI_PAD, 30, UI_BTN_H)) {
                in.right_pressed = 0;
                tab_menu(tab_index, in.mx, in.my);
            }
            if (ui_button(&s, &in, &t, bx + field_w + UI_GAP, UI_PAD, 30, "+"))
                tab_request = private_tab ? TAB_PRIVATE : TAB_NEW;
            bx += 30 + UI_GAP;
            if (ui_button(&s, &in, &t, bx + field_w + UI_GAP, UI_PAD, 80, "Settings")) {
                suggest_clear();
                data_action = DATA_IDLE;
                set_address(OPTIONS_ADDRESS);
                push_history(address);
                want_load = 1;
            }
            bx += 80 + UI_GAP;
        }
        if (history_button) {
            if (ui_button(&s, &in, &t, bx + field_w + UI_GAP, UI_PAD, 70, "History")) {
                suggest_clear();
                set_address(HISTORY_ADDRESS);
                push_history(address);
                want_load = 1;
            }
            bx += 70 + UI_GAP;
        }
        if (ui_button_primary(&s, &in, &t, bx + field_w + UI_GAP, UI_PAD,
                              go_w, finding ? "Next" : "Go")) {
            if (finding) {
                find_field.focused = 1;
                find_word(1, view_h);
                dirty = 1;
            } else {
                suggest_clear();
                go_or_search(address);
                if (!same_document(address, 0)) { push_history(address); want_load = 1; }
            }
        }

        /* --- and what it is doing ------------------------------------------ */
        {
            const char *left = watch_verify && yt_is_watch(&here) ?
                "YouTube requires verification for more video." :
                reading ? "Reading view   /   F9 to return" : status;
            char hover[URL_TEXT];
            if (over_link >= 0) {
                url_t u;
                if (link_target(over_link, &u)) {
                    url_text(&u, hover, sizeof(hover));
                    attach_hash(hover, page.text + page.links[over_link].href);
                    left = hover;
                }
            }
            if (find_field.focused)
                ui_statusbar(&s, &t, w, h, find_status(),
                             "Enter next  /  Up previous  /  Esc close");
            else if (player >= 0) {
                if (player_bar(&s, &in, &t, w, h)) dirty = 1;
            } else browser_status(&s, &t, w, h, left);
        }

        /* --- and the page under it ------------------------------------------ */
        if (watch_blocked()) {
            watch_message(&s,view_x,view_y,view_w+UI_SCROLL_W,view_h);
        } else if (theater && watch_picture()) {
            theater_frame(&s, view_x, view_y, view_w + UI_SCROLL_W, view_h);
        } else {
            ui_well(&s, &t, view_x, view_y, view_w + UI_SCROLL_W, view_h, 0, 0, 0, 0);
            if (page.has_canvas) {
                /* The page's own background, behind everything on it, inside
                   the well's edge. */
                if (t.modern) ui_round(&s, view_x + 1, view_y + 1, view_w + UI_SCROLL_W - 2, view_h - 2, 7,
                                       page.canvas, 255);
                else rect(&s, view_x + 2, view_y + 2, view_w + UI_SCROLL_W - 4, view_h - 4, page.canvas);
            }
            {
                /* Drawn into a surface that is only the rows inside the well, so
                   everything is clipped at both edges by the surface's own. It
                   used to start at the top of the window and stop at the bottom
                   of the well, with the bevel put back over the top afterwards --
                   but a line or a box half scrolled off the top, which is always
                   drawn, landed on the toolbar above the bevel. */
                surface pg = { px + (u32)(view_y + 2) * (u32)w, w, view_h - 4 };
                lay_scroll_boxes(&page, scroll, view_h - 4);
                sel_range();
                draw_page(&pg, view_x + UI_PAD, 0, view_w, view_h - 4);
            }
            ui_sunken(&s, &t, view_x, view_y, view_w + UI_SCROLL_W, view_h);
            ui_scrollbar(&s, &t, view_x + view_w + 2, view_y + 2, view_h - 4,
                         scroll, view_h,
                         page.height < view_h ? view_h : page.height);
        }
        if (picker >= 0) {
            if (pick_layout(view_x, view_y, view_w, view_h)) pick_draw(&s, &t, &in);
            else picker = -1;
        }
        /* Over everything, under the bar. */
        if (sg_n > 0 && bar.focused) draw_suggestions(&s, &t);
        /* And the right button's menu over that: drawn only, since what it
           was pointed at was settled before the page was. */
        if (menu_open) {
            int mx, my;
            menu_place(w, h, &mx, &my);
            in.released = 0;          /* a row is chosen above, not here */
            ui_menu(&s, &in, &t, mx, my, menu_w, menu_rows, menu_n);
        }

        if (switch_field.focused) switch_panel(&s, &in, &t);
        win_commit(win);
        if (tab_request >= 0 || want_load) { dirty = 1; continue; }
        browser_wait(win);
    }

    win_close(win);
    exit(0);
}
