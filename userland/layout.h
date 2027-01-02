/* Turning a styled tree into a list of things to draw.
 *
 * Two kinds of box and one pass. A block box takes the full width it is
 * given, stacks its children down the page, and carries a background, a
 * border and a margin. Inline content flows into lines inside whichever
 * block contains it, and a line is as tall as the tallest thing on it.
 * That is the part of CSS layout that decides whether a page is readable.
 *
 * Around that, the arrangements that turn a page from one column into
 * several: flex rows (which wrap), grids of tracks and named areas, tables
 * with column widths, floats that lines flow round, inline-blocks placed
 * like words, and absolute and relative positioning -- each the short
 * honest version described where it is done, with what it leaves out.
 *
 * The output is a flat display list in document coordinates. Drawing is
 * somebody else's problem and so is scrolling: both are a subtraction.
 */
#pragma once
#include "zelr.h"
#include "web.h"
#include "dom.h"
#include "css.h"
#include "tface.h"

/* One item per box and one per run of text on a line, and one entry per
   link. Set against what a real page costs, measured: an encyclopaedia
   article with sixteen hundred anchors in its markup came out of the
   layout as forty-six thousand items and six and a half thousand link
   entries, which is more than the markup holds and is a separate thing
   to look into -- but until it is looked into, a limit set to the
   markup's own size turns a page that renders into a page that says it
   does not fit.

   Running out is said out loud in the window rather than passed over,
   and a link past the limit is drawn as words: not in the accent, and
   not clickable. */
#define LAY_ITEMS  96000
#define LAY_TEXT   (1024 * 1024)
#define LAY_LINKS  12000
#define LAY_LINE   400
#define LAY_DEPTH  DOM_DEPTH

/* LK_EDGE is a block that draws nothing of its own: where its edges are,
   drawn as nothing, so that what asks where it is (getBoundingClientRect,
   a click on its empty parts) is told its box. */
enum { LK_BOX = 1, LK_TEXT, LK_BULLET, LK_IMAGE, LK_FIELD, LK_EDGE };

/* --- a page that hides itself until its script has run --------------------
 *
 * A framework-built page arrives as
 * `<div style="visibility:hidden">` wrapped round the whole document, and
 * is made visible from script once the framework has rebuilt the page in
 * the browser. This one runs a page's own script; it does not run a
 * framework that rebuilds the page, so the div stays hidden -- and what is
 * on screen is nothing at all, for a document whose every word arrived in
 * the html and is sitting in the tree.
 *
 * So the page is laid out, and if that produced no words at all, it is laid
 * out again with this set and the window says why. Showing a page a moment
 * before its author meant to is a smaller wrong than showing an empty one.
 *
 * It is not on by default: `visibility:hidden` on a menu that is not open
 * means what it says, and a page that works is not improved by having its
 * closed menus drawn over it. */
static int lay_show_hidden;
static int lay_reveal_shell;
static int lay_static_intro;
/* One plus the start node during a reading pass only. The live DOM, inline
   rules and author sheets stay untouched for scripts and the normal view. */
static int lay_reading;

typedef struct {
    int x, y, w, h;               /* y is down the document, not the window */
    union { cposition obj_pos; cshadow shadow; };
    union {
        struct { int at; u32 color; };  /* text offset and foreground ink */
        /* Block boxes have no text of their own. Preserve their padding
           for client sizes without growing the display list. */
        struct { short pad_t, pad_r, pad_b, pad_l; };
    };
    union { struct { u32 bg, border; }; cshadow second_shadow; };
    union {
        int source;               /* LK_TEXT: first byte in the DOM arena, -1 for generated text */
        int mask_layer;           /* LK_BOX: one plus the index of its alpha gradient */
    };
    short face;
    int  node;                    /* which element this came from */
    int  link;                    /* into links, or -1 */
    unsigned char kind, under, strike, radius;
    union { struct { unsigned char bt, br, bb, bl; }; u32 text_rgba; };
    unsigned char has_bg;
    union { unsigned char ofit, field_left, leading, backdrop; }; /* image fit, select inset or text offset in line */
    short bgi;                    /* Box background or text gradient in bgs, or -1 */
    unsigned short zc;            /* its stacking context, in zctx (lay_z_enter) */
    unsigned char zl;             /* and its layer there: ZL_BG, ZL_FLOW or ZL_POS */
    signed char ls;               /* LK_TEXT: letter-spacing, pixels after each letter */
    union { unsigned char bgt, italic, image_blur; }; /* LK_BOX background transparency or LK_TEXT slant */
} litem;

/* A stacking context: a positioned box with a z-index (or an item of a row
   or a grid with one), and the page itself as context 0. Its items, and the
   contexts inside it, are drawn in the order CSS 2's appendix E gives:
   the box's own background (ZL_BG); contexts below 0; what is in the flow
   (ZL_FLOW); positioned boxes with no z-index and contexts at 0, in the
   order they were written; contexts above 0. A positioned box with no
   z-index is drawn as one, its flow together, but what it holds that is
   positioned or a context belongs to the context round it: it is a context
   of its own marked pseudo, which nothing is put inside. ZL_POS marks the
   items of one when the table is full, drawn among the positioned in order. */
#define LAY_ZCTX 8192
enum { ZL_BG = 0, ZL_FLOW, ZL_POS };
typedef struct {
    int parent, z;
    int first;                    /* the first item laid out after it began */
    int node;
    int pseudo;
} lzctx;

/* A box's background picture, or the mask its colour is painted through:
   where it is (url, into the text arena, as written) and how it is drawn,
   which is the browser's to do (css.h, cstyle.bg_img). */
#define LAY_BGS 2048
#define LAY_STOPS 6
typedef struct {
    int url;                      /* -1 for a gradient alone */
    unsigned char mask, fit, rep, swp, shp, ppx, ppy, extra;
    short sw, sh, px, py, dx, dy;
    /* A gradient: how many stops (0 for none), whether it goes under
       the picture, its angle in degrees (0 up, 90 to the right, as CSS
       has them), and each stop's colour, alpha and place in hundredths of
       the gradient's length. */
    unsigned char nstops, under;
    short angle;
    unsigned char radial, circle, closest, side, explicit_size;
    cposition centre, radii;
    u32 stop_c[LAY_STOPS];
    unsigned char stop_a[LAY_STOPS], stop_p[LAY_STOPS];
} lbg;

typedef struct {
    int node;                     /* the anchor */
    int href;                     /* into the text arena */
} llink;

/* A picture that has arrived, as far as the layout is concerned: which
   element it belongs to and how big it is. Not the pixels — those belong to
   whoever fetched it, and the layout has no business decoding anything. */
typedef struct {
    int node;
    int w, h;
} limage;

/* A sticky block stays in normal flow. Its displayed offset is bounded
   by the parent and recomputed on scroll, without reflowing the document. */
#define LAY_STICKY 96
typedef struct {
    int first, end, context, parent, applied;
    short top, bottom;
} lsticky;

typedef struct {
    int first, end, source, width;
} lpopup;

typedef struct {
    litem items[LAY_ITEMS];
    int   nitems;
    char  text[LAY_TEXT];
    int   used;
    llink links[LAY_LINKS];
    int   nlinks;
    lbg   bgs[LAY_BGS];
    int   nbgs;
    /* The page's own background, which fills the whole window behind it:
       the html element's, or failing that the body's, as CSS carries it to
       the canvas. has_canvas is 0 for none (the window's own colour). */
    u32   canvas;
    int   has_canvas;
    int   height;
    int   overflowed;
    int   shell_hidden;          /* the document or body hid its whole subtree */
    int   laid;          /* boxes laid out, trial ones included: the work done */
    int   matched;       /* elements run through selector matching */
    lzctx zctx[LAY_ZCTX];
    int   nzctx;
    /* The order items are drawn in (lay_z_order): zorder[k] is the k'th item
       drawn, when zsorted; when not, nothing was positioned and items are
       drawn as they were laid out. */
    int   zorder[LAY_ITEMS];
    int   zsorted;
    int   viewport_width;
    int   nsticky;
    lsticky sticky[LAY_STICKY];
    int npopup;
    lpopup popup[32];
} ldoc;

/* --- form controls --------------------------------------------------------
 *
 * A control is a box whose contents are a value rather than markup. The
 * layout decides how big one is; what is written inside it is read out of
 * the document at the moment of drawing, because a value changes without
 * the page being laid out again, and somebody typing into a field would
 * otherwise cost a reflow per keystroke.
 *
 * The kinds are named here rather than in the browser because both have to
 * agree about them: the layout decides how much room a checkbox takes and
 * the browser decides what a checkbox looks like, and those are the same
 * checkbox.
 */
enum { CTL_NONE = 0, CTL_TEXT, CTL_PASSWORD, CTL_BUTTON,
       CTL_CHECK, CTL_RADIO, CTL_AREA, CTL_SELECT, CTL_HIDDEN };

static inline int lay_same_fold(const char *a, const char *b) {
    for (int i = 0;; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
        if (!x) return 1;
    }
}

static inline int lay_control_kind(const ddoc *d, int el) {
    if (el < 0 || el >= d->count || d->nodes[el].kind != DN_ELEMENT)
        return CTL_NONE;
    int tag = d->nodes[el].tag;
    if (tag == T_TEXTAREA) return CTL_AREA;
    if (tag == T_SELECT)   return CTL_SELECT;
    if (tag == T_BUTTON)   return CTL_BUTTON;
    if (tag != T_INPUT)    return CTL_NONE;

    /* A type nobody wrote is text, and a type nothing here knows is text
       too: that is what a browser does with the ones invented after it was
       written, and it is the answer that leaves the field usable. */
    const char *t = dom_attr(d, el, "type");
    if (!t || !*t) return CTL_TEXT;
    if (lay_same_fold(t, "hidden"))   return CTL_HIDDEN;
    if (lay_same_fold(t, "password")) return CTL_PASSWORD;
    if (lay_same_fold(t, "checkbox")) return CTL_CHECK;
    if (lay_same_fold(t, "radio"))    return CTL_RADIO;
    if (lay_same_fold(t, "submit") || lay_same_fold(t, "button")
        || lay_same_fold(t, "reset") || lay_same_fold(t, "image"))
        return CTL_BUTTON;
    return CTL_TEXT;
}

/* A <button> with elements in it -- an icon, a span of words -- is laid out
   as the box it is, with what is in it, as it already was as a flex item.
   Drawn as a control it showed only its words, and GOV.UK's search button,
   a magnifying glass with its words hidden, was an empty square. */
static inline int lay_button_box(const ddoc *d, int el) {
    if (el < 0 || el >= d->count || d->nodes[el].kind != DN_ELEMENT || d->nodes[el].tag != T_BUTTON)
        return 0;
    for (int c = d->nodes[el].first; c >= 0; c = d->nodes[c].next)
        if (d->nodes[c].kind == DN_ELEMENT) return 1;
    return 0;
}

/* The words on a control, which are not what it submits: a button carries a
   label and sends a value, and a password shows none of what it holds. */
/* A box drawn from pixels the page's media or its script makes: a video's
   frames, a canvas's bitmap. What is written inside one is for a browser
   that has neither, and is not laid out. */
static inline int lay_painted(int tag) { return tag == T_VIDEO || tag == T_CANVAS || tag == T_IFRAME; }

/* Whether a frame is a player from another site: its address names an embed
 * or a player, as YouTube's, Vimeo's, Dailymotion's, Twitch's, PeerTube's,
 * archive.org's, SoundCloud's and Spotify's do. Such a frame is drawn as a
 * box that opens it (browser.c draws it, sites.h says where it is read).
 * Every other frame is left out, as all of them were: advertising, counting
 * and sign-in more often than anything a reader looks at, and a box for each
 * would be noise. A player was left out too, and an article about a film
 * had a gap where the film was. */
/* A network embed only takes space when the browser has a document.
   The layout module is also used without a script host. */
static int (*lay_frame_available)(int);
static inline int lay_frame_player(const ddoc *d, int at) {
    const char *src = dom_attr(d, at, "src");
    if (!src || !*src) return 0;
    const char *p = src;
    if (w_starts_fold(p, "https://")) p += 8;
    else if (w_starts_fold(p, "http://")) p += 7;
    else if (p[0] == '/' && p[1] == '/') p += 2;
    else p = 0;                                 /* on the page's own site */
    if (p) {
        if (w_starts_fold(p, "player.") || w_starts_fold(p, "embed.") || w_starts_fold(p, "w.soundcloud.")
            || w_starts_fold(p, "www.youtube-nocookie.")) return 1;
        while (*p && *p != '/' && *p != '?' && *p != '#') p++;
    } else p = src;
    for (; *p && *p != '?' && *p != '#'; p++)
        if (*p == '/' && (w_starts_fold(p, "/embed") || w_starts_fold(p, "/player"))) return 1;
    return 0;
}

/* An element's words, leaving out any drawing inside it: an icon's <title>
   ("Chevron Left", "Hamburger") is a name for a screen reader, and written
   as a button's label it read as the button's words. Each run of white
   space is one space and the ends have none, as the words are shown: kept as
   written, Python.org's GO button carried its markup's newlines and
   indentation and was 320 pixels wide. */
static inline void lay_words_of(const ddoc *d, int el, char *out, int cap) {
    int w = 0;
    for (int i = el; i >= 0 && w < cap - 1; ) {
        if (d->nodes[i].kind == DN_ELEMENT && (d->nodes[i].tag == T_SVG || lay_painted(d->nodes[i].tag)) && i != el) {
            int nx = -1;
            for (int up = i; up >= 0 && up != el; up = d->nodes[up].parent)
                if (d->nodes[up].next >= 0) { nx = d->nodes[up].next; break; }
            i = nx;
            continue;
        }
        if (d->nodes[i].kind == DN_TEXT && d->nodes[i].text >= 0) {
            for (const char *s = d->arena + d->nodes[i].text; *s && w < cap - 1; s++) {
                if ((unsigned char)*s > ' ') out[w++] = *s;
                else if (w > 0 && out[w - 1] != ' ') out[w++] = ' ';
            }
        }
        i = dom_next(d, i, el);
    }
    while (w > 0 && out[w - 1] == ' ') w--;
    out[w] = 0;
}

static inline const char *lay_control_label(const ddoc *d, int el, int kind) {
    static char buf[256];
    if (kind == CTL_BUTTON) {
        const char *v = dom_attr(d, el, "value");
        if (v && *v && d->nodes[el].tag != T_BUTTON) return v;
        if (d->nodes[el].tag == T_BUTTON) {
            lay_words_of(d, el, buf, (int)sizeof(buf));
            if (buf[0]) return buf;
            /* A button that is only an icon has its name in aria-label or
               title, which is what a screen reader says for it; with neither
               it is an empty button rather than one that says "Button". */
            v = dom_attr(d, el, "aria-label");
            if (!v || !*v) v = dom_attr(d, el, "title");
            return v ? v : "";
        }
        const char *t = dom_attr(d, el, "type");
        if (t && lay_same_fold(t, "reset")) return "Reset";
        return "Submit";
    }
    if (kind == CTL_SELECT) {
        /* Initial label for layout. The browser reads the selected
           option at paint time and handles the open picker. */
        for (int c = d->nodes[el].first; c >= 0; c = d->nodes[c].next)
            if (d->nodes[c].kind == DN_ELEMENT && d->nodes[c].tag == T_OPTION) {
                dom_text_content(d, c, buf, (int)sizeof(buf));
                return buf;
            }
        return "";
    }
    if (kind == CTL_AREA) return dom_area_value(d,el);
    const char *v = dom_attr(d, el, "value");
    return v ? v : "";
}

/* --- the run of the layout ----------------------------------------------- */

typedef struct {
    const ddoc   *d;
    const csheet *s;
    const cindex *x;
    const cmatch *m;
    const cinline *inl;           /* one per DOM node, or null */

    /* The pictures that arrived, if any. A page laid out before they have
       is laid out with their alt text, which is what happens on the first
       pass and is corrected on the second. */
    const limage *imgs;
    int           nimgs;
    ldoc   *out;
    int     root_px;

    /* the line being built */
    int line_at, line_n;          /* items[line_at ..] are this line's */
    int pen, line_top, line_h, line_base;
    int line_left, line_width;
    int align;
    int pending_space;
    int cell_depth;               /* constrained by neighbouring columns */
    int line_started;

    int cur_link;                 /* into links, or -1 */
    int word_node;                /* the element the words being laid out are in */
    int list_depth;
    int list_count[LAY_DEPTH];
    int cq_depth;
    struct { const char *names; int width; unsigned id; } cq[LAY_DEPTH];

    /* What an absolutely positioned box is measured from.
     *
       Its nearest ancestor that is itself positioned, or the page when
       there is none -- which is the rule, and is why `position: relative`
       with no offsets is the commonest declaration on the web: it does
       nothing to the element and makes it the thing its children are
       placed against. */
    int pos_x, pos_y, pos_w;
    /* Which positioned box that is (0 for the page), and the boxes placed
       against one by their bottom alone, waiting for its height: their
       items, where they were laid out, how tall they came out and how far
       from the bottom they go (lay_block moves them once the height is
       settled). */
    int pos_id, pos_ids;
#define LAY_BOTTOMS 64
    int bot_first[LAY_BOTTOMS], bot_end[LAY_BOTTOMS], bot_top[LAY_BOTTOMS], bot_h[LAY_BOTTOMS],
        bot_off[LAY_BOTTOMS];
    int nbots;
    /* And the boxes placed against one whose height is part of theirs -- a
       percentage height, or a top and a bottom and no height -- laid out
       again once it is known: the node, where it was laid out from, and its
       items, which are then put away. force_node is laid out at force_h,
       the height its top and bottom leave it. relaying is the one being laid
       out again, which is not noted a second time. */
#define LAY_RELAYS 64
    int rl_node[LAY_RELAYS], rl_x[LAY_RELAYS], rl_avail[LAY_RELAYS], rl_y[LAY_RELAYS],
        rl_first[LAY_RELAYS], rl_end[LAY_RELAYS];
    int nrl, force_node, force_h, relaying;

    /* Inside lay_measure, how deep, and the furthest right that a flex row
       being measured rather than laid out would have reached (see lay_flex). */
    int measuring;
    int measure_right;

    /* The flex item being laid out at the width its row settled on, which
       is its width whatever its own width says: that was only where the row
       started from (lay_flex). -1 when there is none. */
    int flex_sized;
    /* A float laid out in the room decided for it, whose percentages are
       still of the room it was floated in (lay_float), and that room. -1
       for none. */
    int pct_node, pct_w;
    /* Which declarations lay_style is applying: 1 font sizes, 2 the rest, 0
       all of them. */
    int font_pass;
    /* Where the words on a line being measured end, for a float to the right
       met after them (lay_float); 0 otherwise. */
    int float_pen;
    /* lay_style's pass over what is written !important (1) or what is not
       (0), and whether a declaration of the first kind was met. */
    int imp_pass, saw_important;
    /* Inline boxes moved by position: relative, kept until the block they
       are in has laid out its lines (lay_block_placed): their items, from
       where each opened to where it closed (-1 while open), and how far. */
#define LAY_RELS 64
    int rel_node[LAY_RELS], rel_first[LAY_RELS], rel_end[LAY_RELS], rel_dx[LAY_RELS], rel_dy[LAY_RELS];
    int nrel;
    /* The absolutely positioned box being measured for how wide its contents
       make it (lay_block): laid out as its body, where it stands. -1 for none. */
    int abs_sizing;
    /* Boxes made wider than the room they were given, inside one that hides
       its overflow (lay_block): only a box that holds one is cut at its sides. */
    int widened;

    /* The element the innermost lay_measure was asked about, which is sized
       from the room it was measured in (lay_pct_cyclic). -1 outside one. */
    int measure_root;

    /* Boxes sitting on the line being built as one piece -- an inline-block,
       laid out as a block and placed like a word -- which the end of the line
       moves together rather than dropping each thing inside onto the
       baseline on its own. Items grp_first[i] up to grp_end[i]; a pinned one
       (something absolutely positioned inside a run of text) is not moved at
       all. The line's own are the last ones: those at or past line_at. */
#define LAY_GROUPS 256
    int grp_first[LAY_GROUPS], grp_end[LAY_GROUPS], grp_h[LAY_GROUPS];
    unsigned char grp_pin[LAY_GROUPS];
    int ngroups;

    /* The room a line was offered before any float took some of it, which is
       what the next line starts from (lay_line_start). */
    int cont_left, cont_width;

    /* Floats placed so far, the last LAY_FLOATS of them, in page
       coordinates: a line that starts beside one is shortened by it. */
#define LAY_FLOATS 64
    int fl_x[LAY_FLOATS], fl_y[LAY_FLOATS], fl_w[LAY_FLOATS], fl_h[LAY_FLOATS];
    unsigned char fl_side[LAY_FLOATS];
    int fl_seq;                   /* how many ever placed */
    int fl_floor;                 /* and the first a measurement sees (lay_measure) */
    int floating;                 /* the float being laid out, not floated again */

    /* The border box of the block lay_block_placed last finished, which is
       what a transform's percentages are of (lay_translate). box_node is -1
       while none is finished, or when the last one was drawn as a picture. */
    int box_node, box_w, box_h;

    /* The stacking context and layer what is laid out now belongs to
       (lay_z_enter), which lay_item notes on every item, and the nearest
       context that is not pseudo, which a new one goes inside. */
    int z_ctx, z_real;
    unsigned char z_layer;
} lctx;

static inline int lay_put(lctx *L, const char *s, int n) {
    ldoc *o = L->out;
    if (o->used + n + 1 >= LAY_TEXT) { o->overflowed = 1; return -1; }
    int at = o->used;
    for (int i = 0; i < n; i++) o->text[o->used++] = s[i];
    o->text[o->used++] = 0;
    return at;
}

/* A number out of an attribute. width="200" is written without a unit,
   and what follows the digits is ignored the way a browser ignores it. */
static inline int lay_number(const char *s) {
    int v = 0, any = 0;
    while (*s == ' ' || *s == '	') s++;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s++ - '0');
        any = 1;
        if (v > 100000) return 100000;
    }
    return any ? v : 0;
}

static inline const limage *lay_image_of(const lctx *L, int node) {
    for (int i = 0; i < L->nimgs; i++)
        if (L->imgs[i].node == node) return &L->imgs[i];
    return 0;
}

static inline litem *lay_item(lctx *L) {
    ldoc *o = L->out;
    if (o->nitems >= LAY_ITEMS) { o->overflowed = 1; return 0; }
    litem *it = &o->items[o->nitems++];
    it->x = it->y = it->w = it->h = 0;
    it->at = it->source = -1;
    it->color = 0x1A1A1A; it->bg = 0xFFFFFF; it->border = 0xD0D0D0;
    it->face = 0; it->node = -1; it->link = -1;
    it->kind = LK_TEXT; it->under = it->strike = it->radius = 0;
    it->bt = it->br = it->bb = it->bl = 0;
    it->has_bg = 0;
    it->ofit = it->image_blur = 0;
    it->obj_pos = (cposition){0};
    it->shadow = (cshadow){0};
    it->bgt = 0;
    it->bgi = -1;
    it->zc = (unsigned short)L->z_ctx;
    it->zl = L->z_layer;
    it->ls = 0;
    return it;
}

/* Into a positioned box (or an item of a row or a grid with a z-index):
   one with a z-index begins a stacking context of its own, inside the one
   laid out now; one without is drawn after the flow around it, with all it
   holds. The context made, or -1. Nothing while measuring, whose items are
   thrown away. */
static int lay_z_enter(lctx *L, int node, const cstyle *st) {
    if (L->measuring) return -1;
    if (L->out->nzctx >= LAY_ZCTX) {
        if (st->position != POS_STATIC) L->z_layer = ZL_POS;
        return -1;
    }
    int c = L->out->nzctx++;
    lzctx *z = &L->out->zctx[c];
    z->parent = L->z_real;
    z->z = st->z_set ? st->zidx : 0;
    z->first = L->out->nitems;
    z->node = node;
    z->pseudo = !st->z_set && !st->isolate && st->position != POS_STICKY && st->position != POS_FIXED;
    L->z_ctx = c;
    if (!z->pseudo) L->z_real = c;
    L->z_layer = ZL_FLOW;
    return c;
}

/* And out of it: the box's own background and border go at the bottom of
   its context, under the contexts below 0 inside it. */
static void lay_z_leave(lctx *L, int c, int from, int ctx, int real, unsigned char layer) {
    if (c >= 0)
        for (int i = from; i < L->out->nitems; i++) {
            litem *it = &L->out->items[i];
            if (it->zc == c && it->node == L->out->zctx[c].node && it->kind == LK_BOX) it->zl = ZL_BG;
        }
    L->z_ctx = ctx;
    L->z_real = real;
    L->z_layer = layer;
}

/* --- lines ---------------------------------------------------------------
 *
 * A line is finished when the next word will not fit, when a block starts,
 * or when the text says so. Finishing it is where alignment happens, because
 * alignment is the only thing that cannot be decided until the width of the
 * line is known, and it is also where every item on the line is dropped onto
 * a common baseline. Text of two sizes on one line sits on one baseline;
 * lining up their tops instead is the thing that makes mixed type look like
 * a ransom note. */
static inline void lay_line_end(lctx *L, int *y) {
    if (!L->line_started) return;
    ldoc *o = L->out;

    int used = L->pen - L->line_left;
    int slack = L->line_width - used;
    if (slack < 0) slack = 0;
    int shift = 0;
    /* Being measured, a line is as wide as its words wherever they would
       sit: centred, it reached halfway across whatever it was measured in,
       and a table column holding a centred heading asked for the whole page. */
    if (L->measuring) shift = 0;
    else if (L->align == A_CENTER) shift = slack / 2;
    else if (L->align == A_RIGHT) shift = slack;

    int g0 = L->ngroups;
    while (g0 > 0 && L->grp_first[g0 - 1] >= L->line_at) g0--;
    int gi = g0;
    for (int i = L->line_at; i < o->nitems; i++) {
        litem *it = &o->items[i];
        while (gi < L->ngroups && L->grp_end[gi] <= i) gi++;
        if (gi < L->ngroups && i >= L->grp_first[gi]) {
            /* One piece: laid out from the top of the line, and moved down
               together so that its bottom sits on the baseline. */
            if (L->grp_pin[gi]) continue;
            it->x += shift;
            int dy = L->line_base - L->grp_h[gi];
            if (dy > 0) it->y += dy;
            continue;
        }
        it->x += shift;
        /* Sit on the baseline rather than on the top of the line. */
        /* lay_line_fit uses the ascent, not the full glyph height.
           Subtract the same ascent so the extra leading is shared
           above and below the text, even with different font sizes. */
        if (it->kind == LK_TEXT)
            it->y = L->line_top + L->line_base - tface_h(it->face)*4/5;
        else
            it->y = L->line_top + L->line_base - it->h;
        if (it->y < L->line_top) it->y = L->line_top;
        if (it->kind==LK_TEXT) {
            int dy=it->y-L->line_top;
            it->leading=(unsigned char)(dy>255 ? 255 : dy);
        }
    }
    L->ngroups = g0;

    *y = L->line_top + L->line_h;
    L->line_started = 0;
    L->line_n = 0;
    L->pending_space = 0;
}

/* The room at height y inside left..left+width once the floats beside it
   have taken theirs: moved in from the side each float is on. */
/* The first float still kept that counts here: one placed before a
   measurement began is outside the box being measured, which is placed
   beside it afterwards. Seen, Python.org's logo, floated left, pushed the
   words of the box floated right beside it along while it was measured, and
   the box came out as wide as the page less nothing. */
static inline int lay_fl_first(const lctx *L) {
    int first = L->fl_seq > LAY_FLOATS ? L->fl_seq - LAY_FLOATS : 0;
    return first > L->fl_floor ? first : L->fl_floor;
}

static inline void lay_float_room(const lctx *L, int y, int *l, int *r) {
    int first = lay_fl_first(L);
    for (int s = first; s < L->fl_seq; s++) {
        int k = s % LAY_FLOATS;
        if (y < L->fl_y[k] || y >= L->fl_y[k] + L->fl_h[k]) continue;
        int fx = L->fl_x[k], fr = L->fl_x[k] + L->fl_w[k];
        if (fr <= *l || fx >= *r) continue;
        if (L->fl_side[k] == 1) { if (fr > *l) *l = fr; }
        else { if (fx < *r) *r = fx; }
    }
}

/* The lowest bottom above which a float still stands at height y, or -1. */
static inline int lay_float_next(const lctx *L, int y, int l, int r) {
    int best = -1;
    int first = lay_fl_first(L);
    for (int s = first; s < L->fl_seq; s++) {
        int k = s % LAY_FLOATS;
        int b = L->fl_y[k] + L->fl_h[k];
        if (y < L->fl_y[k] || y >= b) continue;
        if (L->fl_x[k] + L->fl_w[k] <= l || L->fl_x[k] >= r) continue;
        if (best < 0 || b < best) best = b;
    }
    return best;
}

static inline void lay_line_start(lctx *L, int y, int left, int width,
                                  int align) {
    L->cont_left = left;
    L->cont_width = width;
    /* Beside a float the line is shorter; and where what is left is too
       narrow for a word, the line goes below the float instead. */
    if (L->fl_seq) {
        for (int tries = 0; tries < 8; tries++) {
            int l = left, r = left + width;
            lay_float_room(L, y, &l, &r);
            if (r - l >= 48 || (l == left && r == left + width)) {
                left = l;
                width = r - l;
                break;
            }
            int nb = lay_float_next(L, y, left, left + width);
            if (nb < 0) break;
            y = nb;
        }
    }
    L->line_at = L->out->nitems;
    L->line_n = 0;
    L->line_top = y;
    L->line_h = 0;
    L->line_base = 0;
    L->pen = left;
    L->line_left = left;
    L->line_width = width;
    L->align = align;
    L->line_started = 1;
}

/* Use the greatest distance on each side of the common baseline.
   The largest ascent and descent can come from different runs. */
static inline void lay_line_fit(lctx *L, int h, int line_pct) {
    int box = h * line_pct / 100;
    int base = h * 4 / 5 + (box - h) / 2;
    int below = L->line_h - L->line_base;
    if (box-base > below) below = box-base;
    if (base > L->line_base) L->line_base = base;
    L->line_h = L->line_base + below;
}

/* --- text ---------------------------------------------------------------- */

static inline int lay_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static unsigned lay_utf8(const char **p);

/* Fold only in the display copy. The page keeps its original Unicode.
   A long run or an expansion that exceeds the scratch space stays intact. */
static inline int lay_fold(const char *s, int n, char *out, int cap) {
    int extra = 0, wide = 0;
    for (int i = 0; i < n; i++) {
        if ((u8)s[i] >= 128) wide = 1;
        if ((u8)s[i] == 0xc2) extra += 2;
        if ((u8)s[i] == 0xe2) extra++;
    }
    if (!wide || n+extra > cap-8) return 0;
    int painted = wt_prepare(s,n,out,cap);
    return painted ? painted : -1;
}

/* A word's width with its letter-spacing: the face's, and the spacing after
   each letter (a letter being a character, not a byte). */
static inline int lay_word_w(const char *s, int n, int face, int ls) {
    int w = tface_wn(s, n, face);
    if (ls) {
        int letters = 0;
        for (int i = 0; i < n; i++) if (((unsigned char)s[i] & 0xC0) != 0x80) letters++;
        w += letters * ls;
        if (w < 1) w = 1;
    }
    return w;
}

/* Text does not need box colours or widths. Reuse those slots for the
   other shadow and the uncomposited ink, without enlarging the item list. */
static inline void lay_gradient(lbg *b, const char *g, const cstyle *st, int root_px);

static inline void lay_ink(lctx *L, litem *it, const cstyle *st, const char *s, int n) {
    it->italic = st->italic;
    it->color = css_ink(st);
    it->text_rgba = st->color | ((u32)st->ink_alpha << 24);
    if (st->text_gradient) {
        /* Keep the words readable even when the gradient table fills. */
        if (L->out->nbgs < LAY_BGS) {
            lbg *g = &L->out->bgs[L->out->nbgs];
            g->url = -1;
            g->nstops = 0;
            lay_gradient(g, st->text_gradient, st, L->root_px);
            if (g->nstops) it->bgi = (short)L->out->nbgs++;
        }
        it->text_rgba |= 0xff000000u;
    }
    it->shadow = st->text_shadow[0];
    it->second_shadow = st->text_shadow[1];
    if (it->shadow.spread) it->shadow.rgba = it->text_rgba;
    if (it->second_shadow.spread) it->second_shadow.rgba = it->text_rgba;
    if (st->text_gradient || st->ink_alpha >= 13 || ((it->shadow.rgba | it->second_shadow.rgba) >> 24))
        it->at = lay_put(L, s, n);
}

/* A minimum-width probe has only the layout's 16px floor to work
   with. When CSS permits breaks anywhere, measure the widest character
   instead of the entire URL. Avoid emitting a line per character in this
   pass, particularly for a large code block. */
static inline int lay_min_word(const lctx *L, const cstyle *st) {
    return L->measuring && L->line_width <= 16 && (st->wbreak & 6) &&
           st->white != WS_NOWRAP && st->white != WS_PRE;
}

static inline void lay_word(lctx *L, const char *s, int n, const cstyle *st,
                            int *y, int face, int source) {
    if (n <= 0) return;
    /* Allow long runs without spaces to fit a narrow card even when
       the card is far from the viewport edge. Keep nowrap intact. */
    int unspaced=0;
    if (!L->measuring && n>=6) {
        for (int at=0;at<n;) {
            unsigned cp;
            at+=wt_next(s+at,n-at,&cp);
            if ((cp>=0xe01 && cp<=0xe5b) || (cp>=0x3041 && cp<=0x30ff) ||
                (cp>=0x3400 && cp<=0x9fff) || (cp>=0xff66 && cp<=0xff9f)) {
                unspaced=1;
                break;
            }
        }
    }
    char folded[256];
    int nf = n < (int)sizeof(folded) - 8 ? lay_fold(s, n, folded, (int)sizeof(folded)) : 0;
    if (nf) { s = folded; n = nf; }
    if (n <= 0) return;
    /* These case pairs retain their UTF-8 length. Leave invalid or split
       input untouched rather than expanding a clipped run. */
    char tt[256];
    if (st->ttrans && n < (int)sizeof(tt)) {
        for (int i = 0; i < n;) {
            unsigned cp;
            int k = wt_next(s+i,n-i,&cp);
            if (st->ttrans != 3 || !i) cp = wt_case(cp,st->ttrans != 2);
            char buf[4];
            int count = html_utf8(cp,buf);
            memcpy(tt+i, count == k ? buf : s+i, k);
            i += k;
        }
        s = tt;
    }
    int w = 0;
    if (lay_min_word(L, st)) {
        int part = 0;
        for (int i = 0; i < n;) {
            unsigned cp;
            i += wt_next(s + i, n - i, &cp);
            if (!wth_mark(cp)) part = 0;
            part += tface_advance(face, cp) + st->lspace;
            if (part > w) w = part;
        }
    } else w = lay_word_w(s, n, face, st->lspace);
    int sp = L->pending_space && L->pen > L->line_left
             ? tface_wn(" ", 1, face) + st->lspace : 0;

    if (L->pen + sp + w > L->line_left + L->line_width
        && L->pen > L->line_left && st->white != WS_NOWRAP) {
        int left = L->cont_left, width = L->cont_width, al = L->align;
        lay_line_end(L, y);
        lay_line_start(L, *y, left, width, al);
        sp = 0;
    }
    /* A word wider than a whole line is broken where the line ends, and
       the rest goes on the next, when the page says so (overflow-wrap,
       word-break) or when it would run past the side of the page: nothing
       here scrolls sideways, and a long address in a narrow column ran off
       the side, out of reach, where a browser lets it be scrolled to. A
       word that only overflows its own box stays whole, except where
       it would cover a float or the next table cell. Minimum-width probes account for explicit breaks above. */
    if (!L->measuring && L->pen == L->line_left && w > L->line_width && L->line_width > 0 && n > 1
        && st->white != WS_NOWRAP && st->white != WS_PRE
        && (unspaced || st->wbreak || L->cell_depth || L->line_width < L->cont_width
            || (css_view_w > 0 && L->pen + w > css_view_w))) {
        /* Consume complete characters in one pass. Recursing on the rest
           of a long URL used to remeasure each suffix and exhaust the stack. */
        int start = 0, used = 0;
        for (int k = 0; k < n;) {
            unsigned cp;
            int bytes = wt_next(s+k,n-k,&cp);
            int step = tface_advance(face,cp) + st->lspace;
            if (k > start && used + step > L->line_width && !wth_mark(cp)) {
                lay_word(L, s+start, k-start, st, y, face, source < 0 ? -1 : source+start);
                int left = L->cont_left, width = L->cont_width, al = L->align;
                lay_line_end(L, y);
                lay_line_start(L, *y, left, width, al);
                L->pending_space = 0;
                start = k;
                used = 0;
            }
            used += step;
            k += bytes;
        }
        if (start) {
            s += start;
            if (source >= 0) source += start;
            n -= start;
            w = lay_word_w(s,n,face,st->lspace);
        }
    }
    /* A line that may not break and runs past its room is something made
       wider than it, which a box hiding its overflow cuts at its sides. */
    if (L->pen + sp + w > L->line_left + L->line_width && !L->measuring) L->widened++;
    L->pen += sp;

    litem *it = lay_item(L);
    if (!it) return;
    it->kind = LK_TEXT;
    it->x = L->pen;
    it->w = w;
    it->ls = (signed char)st->lspace;
    it->h = tface_h(face);
    it->face = (short)face;
    lay_ink(L, it, st, s, n);
    it->under = st->underline;
    it->strike = st->strike;
    it->link = L->cur_link;
    it->node = L->word_node;
    it->source = source;
    L->pen += w;
    L->line_n++;
    lay_line_fit(L, tface_h(face), st->line_h);
    L->pending_space = 0;
}

/* Find the narrowest measure with the original line count. Only rebalance
   short, uniform runs with normal word gaps. Preserve explicit breaks,
   floats, replaced content and the full block width for alignment. */
static void lay_balance(ldoc *o, int first, int left, int width, int align) {
    int n = o->nitems-first;
    if (n < 3 || n > 128 || width <= 0) return;
    litem *words = o->items+first;
    int lines = 0, top[6], lo = 1, hi = width;
    int gap = tface_wn(" ",1,words->face)+words->ls;
    if (gap < 0) return;
    for (int i = 0; i < n; i++) {
        const litem *it = words+i;
        if (it->kind != LK_TEXT || it->face != words->face || it->ls != words->ls ||
            it->w <= 0 || it->x < left || it->x+it->w > left+width) return;
        if (!i || it->y != words[i-1].y) {
            if (lines == 6 || (lines && it->y <= top[lines-1])) return;
            top[lines++] = it->y;
        } else if (it->x != words[i-1].x+words[i-1].w+gap) return;
        if (lo < it->w) lo = it->w;
    }
    if (lines < 2) return;
    while (lo < hi) {
        int mid = lo+(hi-lo)/2, used = 0, count = 1;
        for (int i = 0; i < n; i++) {
            if (used && used+gap+words[i].w > mid) { count++; used=0; }
            used += (used ? gap : 0)+words[i].w;
        }
        if (count > lines) lo = mid+1;
        else hi = mid;
    }
    int starts[7], taken[6], count=0;
    for (int i=0;i<n;) {
        if (count == lines) return;
        starts[count]=i;
        int used=words[i++].w;
        while (i<n && used+gap+words[i].w <= lo) used+=gap+words[i++].w;
        taken[count++]=used;
    }
    if (count != lines) return;
    starts[count]=n;
    for (int row=0;row<lines;row++) {
        int spare = width-taken[row];
        int x = left + (align==A_CENTER ? spare/2 : align==A_RIGHT ? spare : 0);
        for (int i=starts[row];i<starts[row+1];i++) {
            words[i].x=x;
            words[i].y=top[row];
            x+=words[i].w+gap;
        }
    }
}

/* Some font families use one named ligature per control. Resolve only
   whole names in icon runs. Both measurement and painting see the same
   symbol, while scripts still read the original text. */
static unsigned lay_icon(const char *s) {
    static const struct { const char *name; unsigned cp; } names[] = {
        {"menu",0x2630},{"menu_open",0x2630},{"close",0x2715},{"cancel",0x2715},
        {"search",0x2315},{"brightness_6",0x25d0},{"contrast",0x25d0},
        {"expand_more",0x2304},{"expand_less",0x2303},{"keyboard_arrow_down",0x2304},
        {"keyboard_arrow_up",0x2303},{"keyboard_arrow_left",0x2039},{"keyboard_arrow_right",0x203a},
        {"chevron_left",0x2039},{"chevron_right",0x203a},{"navigate_next",0x203a},
        {"arrow_drop_down",0x25be},{"arrow_drop_up",0x25b4},{"arrow_back",0x2190},
        {"arrow_forward",0x2192},{"arrow_downward",0x2193},{"arrow_upward",0x2191},
        {"open_in_new",0x2197},{"north_east",0x2197},{"play_arrow",0x25b6},
        {"check",0x2713},{"done",0x2713},{"favorite",0x2665},{"star",0x2605},
        {"bookmark_border",0x1f516},{"bookmark_outline",0x1f516},{"bookmark",0x1f516},
        {"content_copy",0x1f5d0},{"copy_all",0x1f5d0},{"subject",0x1f5b9},{"description",0x1f5b9},
        {"edit",0x270e},{"mode_edit",0x270e},{"refresh",0x21bb},{"replay",0x21ba},
        {"favorite_border",0x2661},{"star_border",0x2606},{"navigate_before",0x2039},
        {"add",'+'},{"remove",0x2212},{"more_horiz",0x2026},{"more_vert",0x22ee}
    };
    while (lay_space(*s)) s++;
    int n=0;
    while (s[n] && !lay_space(s[n])) if (++n>24) return 0;
    const char *end=s+n;
    while (lay_space(*end)) end++;
    if (*end) return 0;
    for (unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++)
        if (css_named(s,n,names[i].name)) return names[i].cp;
    return 0;
}

static inline void lay_text_run(lctx *L, const char *s, const cstyle *st,
                                int *y, int source) {
    if (st->font_px <= 0) return;                 /* font-size: 0 */
    char symbol[5];
    if (st->icon_font) {
        unsigned cp=lay_icon(s);
        if (cp) { symbol[html_utf8(cp,symbol)]=0; s=symbol; source=-1; }
    }
    int face = tface_text(st->font_px, st->bold, st->mono);
    if (st->white == WS_PRE) {
        int i = 0;
        for (;;) {
            int start = i;
            while (s[i] && s[i] != '\n') i++;
            if (i > start) {
                /* One item per line, so the spacing inside it is kept. */
                const char *ls = s + start;
                int ln = i - start;
                char folded[512];
                int nf = ln < (int)sizeof(folded) - 8 ? lay_fold(ls, ln, folded, (int)sizeof(folded)) : 0;
                if (nf) { ls = folded; ln = nf > 0 ? nf : 0; }
                int w = tface_wn(ls, ln, face);
                litem *it = lay_item(L);
                if (!it) return;
                it->kind = LK_TEXT;
                it->x = L->pen;
                it->w = w;
                it->h = tface_h(face);
                it->face = (short)face;
                lay_ink(L, it, st, ls, ln);
                it->link = L->cur_link;
                it->node = L->word_node;
                it->source = source < 0 ? -1 : source+start;
                L->pen += w;
                L->line_n++;
                lay_line_fit(L, tface_h(face), st->line_h);
            } else {
                lay_line_fit(L, tface_h(face), st->line_h);
            }
            if (!s[i]) break;
            i++;
            int left = L->cont_left, width = L->cont_width, al = L->align;
            lay_line_end(L, y);
            lay_line_start(L, *y, left, width, al);
        }
        return;
    }

    /* pre-line: runs of spaces are one, as normally, but a line break is a
       line break. pre-wrap: the spaces are kept too, each run with the word
       after it, and a word that does not fit goes to the next line. */
    if (st->white == WS_PRE_LINE || st->white == WS_PRE_WRAP) {
        int i = 0;
        for (;;) {
            while (s[i] && s[i] != '\n') {
                int start = i;
                while (s[i] == ' ' || s[i] == '\t' || s[i] == '\r') i++;
                if (st->white == WS_PRE_LINE && i > start) { L->pending_space = 1; continue; }
                while (s[i] && s[i] != '\n' && s[i] != ' ' && s[i] != '\t' && s[i] != '\r') i++;
                if (st->white == WS_PRE_LINE) { lay_word(L, s + start, i - start, st, y, face, source < 0 ? -1 : source+start); continue; }
                const char *cs = s + start;
                int cn = i - start;
                char folded[512];
                int nf = cn < (int)sizeof(folded) - 8 ? lay_fold(cs, cn, folded, (int)sizeof(folded)) : 0;
                if (nf) { cs = folded; cn = nf > 0 ? nf : 0; }
                int w = tface_wn(cs, cn, face);
                if (L->pen + w > L->line_left + L->line_width && L->pen > L->line_left) {
                    int left = L->cont_left, width = L->cont_width, al = L->align;
                    lay_line_end(L, y);
                    lay_line_start(L, *y, left, width, al);
                    while (cn > 0 && *cs == ' ') { cs++; cn--; start++; }
                    w = tface_wn(cs, cn, face);
                }
                if (cn <= 0) continue;
                if (lay_min_word(L, st) ||
                    (!L->measuring && st->wbreak && w>L->line_width && L->line_width>0)) {
                    L->pending_space=0;
                    lay_word(L,cs,cn,st,y,face,source < 0 ? -1 : source+start);
                    continue;
                }
                litem *it = lay_item(L);
                if (!it) return;
                it->kind = LK_TEXT;
                it->x = L->pen;
                it->w = w;
                it->h = tface_h(face);
                it->face = (short)face;
                lay_ink(L, it, st, cs, cn);
                it->under = st->underline;
                it->strike = st->strike;
                it->link = L->cur_link;
                it->node = L->word_node;
                it->source = source < 0 ? -1 : source+start;
                L->pen += w;
                L->line_n++;
                lay_line_fit(L, tface_h(face), st->line_h);
                L->pending_space = 0;
            }
            if (!s[i]) break;
            i++;
            lay_line_fit(L, tface_h(face), st->line_h);
            int left = L->cont_left, width = L->cont_width, al = L->align;
            lay_line_end(L, y);
            lay_line_start(L, *y, left, width, al);
            L->pending_space = 0;
        }
        return;
    }

    int i = 0;
    while (s[i]) {
        if (lay_space(s[i])) { L->pending_space = 1; i++; continue; }
        int start = i;
        while (s[i] && !lay_space(s[i])) i++;
        lay_word(L, s + start, i - start, st, y, face, source < 0 ? -1 : source+start);
    }
}

/* --- the walk ------------------------------------------------------------ */

/* Which rules match each element, worked out once a layout.
 *
 * An element's style is asked for two or three times in one layout -- to ask
 * whether it is a block, to lay it out, once more by its box -- and a flex
 * row asks again while it measures. Each time went through the whole of
 * selector matching, and matching was nine tenths of the time a layout took:
 * every rule whose last part named one of the element's classes walked up its
 * ancestors looking for the rest. Which rules match cannot change inside one
 * layout (the document, the sheets and the hover are all fixed for it), so
 * the answer is kept, by rule number in the order they apply, stamped with
 * the layout it belongs to. When the pool is full the rest are worked out
 * every time, as they always were. */
#define LAY_HIT_POOL 131072
static int            lay_hit_pool[LAY_HIT_POOL];
static int            lay_hit_used;
static int            lay_hit_at[DOM_NODES];
static unsigned short lay_hit_n[DOM_NODES];
static unsigned       lay_hit_gen[DOM_NODES];
/* Which rules reach an element depends on the tree, the sheet, the window's
   width and what is hovered, and on nothing a layout changes: so when its
   caller knows none of those has changed since the last layout (a picture
   came, a timer ran and touched nothing), it sets lay_hits_keep and the
   rules found then are kept (lay_hit_epoch stays). CNN's front page is laid
   out twenty times as its pictures come, and each time matched every rule
   against every element again: a third of its time. */
static int            lay_hits_keep;
static unsigned       lay_hit_epoch;

/* Every element's rules forgotten, and the pool they are kept in emptied:
   anything that starts the pool again must move the epoch on with it, or
   an element would be read from slots another has since been given. */
static inline void lay_hits_forget(void) {
    if (!++lay_hit_epoch) lay_hit_epoch = 1;
    lay_hit_used = 0;
}
static unsigned       lay_gen;             /* moved on by every lay_run */

/* Each element's ancestor bits (css.h, cbloom), worked out once a layout from
   its parent's: the parent's own bits and the parent's keys. */
static cbloom   lay_anc[DOM_NODES];
static unsigned lay_anc_gen[DOM_NODES];

/* The keys an element puts into its children's bits: its tag, its id and
   each of its classes, exactly as css_part_matches compares them. */
static inline void lay_keys_of(const ddoc *d, int el, cbloom *b) {
    if (d->nodes[el].kind != DN_ELEMENT) return;
    css_bloom_add(b, css_key_tag(d->nodes[el].tag));
    const char *id = dom_attr(d, el, "id");
    if (id && *id) css_bloom_add(b, css_key_id(id, w_len(id)));
    const char *cl = dom_attr(d, el, "class");
    if (!cl) return;
    for (int i = 0; cl[i]; ) {
        while (cl[i] == ' ' || cl[i] == '\t' || cl[i] == '\n' || cl[i] == '\r') i++;
        if (!cl[i]) break;
        int start = i;
        while (cl[i] && cl[i] != ' ' && cl[i] != '\t' && cl[i] != '\n' && cl[i] != '\r') i++;
        css_bloom_add(b, css_key_cls(cl + start, i - start));
    }
}

/* Up to the nearest ancestor already worked out, then back down filling in.
   Null past a depth this will not follow, which only means no filtering. */
static inline const cbloom *lay_ancestors(const ddoc *d, int el) {
    if (el < 0 || el >= DOM_NODES) return 0;
    if (lay_anc_gen[el] == lay_gen) return &lay_anc[el];
    int chain[96], n = 0;
    for (int at = el; at >= 0 && lay_anc_gen[at] != lay_gen; at = d->nodes[at].parent) {
        if (n == 96) return 0;
        chain[n++] = at;
    }
    while (n--) {
        int node = chain[n], p = d->nodes[node].parent;
        cbloom *b = &lay_anc[node];
        for (int k = 0; k < CSS_BLOOM_W; k++) b->w[k] = p >= 0 ? lay_anc[p].w[k] : 0;
        if (p >= 0) lay_keys_of(d, p, b);
        lay_anc_gen[node] = lay_gen;
    }
    return &lay_anc[el];
}


/* --- custom properties ------------------------------------------------------
 *
 * `--brand: #0969da` on :root and `color: var(--brand)` everywhere below is
 * how most sites written this decade say every colour, space and size they
 * use. None of it was read: a var() was a value nothing understood, so a
 * page lost its colours to the browser's defaults and its spacing to
 * nothing.
 *
 * Custom properties are inherited, so each element's are a chain: its own,
 * then its parent's, down to :root's (cstyle.vars is the chain's head). They
 * are gathered before anything else about the element is applied, because
 * var() refers to the element's final custom properties whatever order they
 * were written in; then each declaration that uses var() has the values put
 * in (lay_var_subst) and is applied as though it had been written that way.
 * Resolved text lives for the whole layout (lay_arena), since a grid's
 * template is read long after it was applied. A cycle, or nesting past
 * eight deep, resolves to nothing. */
#define LAY_VARS 65536
static const char *lay_var_text[LAY_VARS];   /* "--name:value" */
static int lay_var_nlen[LAY_VARS], lay_var_next[LAY_VARS];
static int lay_var_used;
static int lay_var_in[DOM_NODES], lay_var_out[DOM_NODES];
static unsigned lay_var_gen[DOM_NODES];
#define LAY_ARENA (1024 * 1024)
static char *lay_arena;               /* mapped on first use (map, sdk/zelr.h) */
static int lay_arena_used;

/* Trial layouts revisit the same CSS declarations through different
   elements and container widths. Declared text and the parent chain are
   immutable within this pass. Share identical chain links and expanded
   text without caching any pixel sizes or container query decisions. */
#define LAY_VAR_SLOTS 8192
typedef struct { unsigned gen; int index; } lay_link_cache;
typedef struct { const char *value; unsigned gen; int head, at; } lay_text_cache;
static lay_link_cache lay_link_slots[LAY_VAR_SLOTS];
static lay_text_cache lay_text_slots[LAY_VAR_SLOTS];

static inline unsigned lay_var_slot(int head, const char *text) {
    u64 key = ((u64)text ^ (unsigned)head * 2654435761u) * 11400714819323198485ull;
    return (unsigned)(key >> 32) % LAY_VAR_SLOTS;
}

static inline int lay_var_push(int head, const char *txt) {
    unsigned slot = lay_var_slot(head, txt);
    lay_link_cache *save = &lay_link_slots[slot];
    for (unsigned i = 0; i < 4; i++) {
        lay_link_cache *c = &lay_link_slots[(slot+i) % LAY_VAR_SLOTS];
        if (c->gen != lay_gen) { save = c; break; }
        int k = c->index;
        if (k < lay_var_used && lay_var_next[k] == head && lay_var_text[k] == txt) return k;
    }
    if (lay_var_used >= LAY_VARS) return head;
    int n = 0;
    while (txt[n] && txt[n] != ':') n++;
    int k = lay_var_used++;
    lay_var_text[k] = txt;
    lay_var_nlen[k] = n;
    lay_var_next[k] = head;
    save->gen = lay_gen;
    save->index = k;
    return k;
}

/* A custom property whose value is a keyword: 1 for inherit or unset (the
   parent's value, custom properties being inherited), 2 for initial (none),
   else 0. */
static inline int lay_var_keyword(const char *v) {
    while (*v == ' ') v++;
    int k = w_starts_fold(v, "inherit") ? 7 : w_starts_fold(v, "unset") ? 5 : w_starts_fold(v, "initial") ? 7 : 0;
    if (!k) return 0;
    const char *e = v + k;
    while (*e == ' ') e++;
    if (*e) return 0;
    return (v[2] | 32) == 'i' ? 2 : 1;                 /* inItial; inHerit, unSet */
}

/* The entry naming a property, nearest first, or -1; one whose value is a
   keyword is none (lay_var_push_own put the parent's in its place when there
   was one). */
static inline int lay_var_entry(int head, const char *name, int n) {
    for (int k = head; k >= 0; k = lay_var_next[k]) {
        if (lay_var_nlen[k] != n) continue;
        const char *t = lay_var_text[k];
        int i = 0;
        while (i < n && t[i] == name[i]) i++;
        if (i == n) return lay_var_keyword(t + n + 1) ? -1 : k;
    }
    return -1;
}

/* What a name comes to on a chain, kept for the rest of the layout: a chain
   never changes once made (lay_run starts the chains and the generation
   together), and a page with hundreds of custom properties on :root walked
   its whole chain for every var() of every element each time it was styled.
   CNN's front page spent 43% of its time doing that. */
#define LAY_VCACHE 16384
typedef struct { int head, n, k; unsigned h, gen; } lvcache;
static lvcache lay_vcache[LAY_VCACHE];

static inline const char *lay_var_find(int head, const char *name, int n) {
    unsigned h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ (unsigned char)name[i]) * 16777619u;
    lvcache *c = &lay_vcache[(h ^ (unsigned)head * 2654435761u) % LAY_VCACHE];
    int k, same = c->gen == lay_gen && c->head == head && c->n == n && c->h == h;
    if (same && c->k >= 0)
        for (int i = 0; i < n && same; i++) same = lay_var_text[c->k][i] == name[i];
    if (same) {
        k = c->k;
    } else {
        k = lay_var_entry(head, name, n);
        c->gen = lay_gen; c->head = head; c->n = n; c->h = h; c->k = k;
    }
    return k >= 0 ? lay_var_text[k] + n + 1 : 0;
}

/* An element's own custom property onto its chain. Set to inherit (or
   unset), it is its parent's: Bandcamp sizes its sparkles by a property
   each sets to inherit inside the cluster that gives it 96px, and read as
   the word "inherit" the width was nothing and each sparkle filled its
   column. `inherited` is the chain the element was given. */
static inline int lay_var_push_own(int h, int inherited, const char *txt) {
    int n = 0;
    while (txt[n] && txt[n] != ':') n++;
    if (txt[n] == ':' && lay_var_keyword(txt + n + 1) == 1) {
        int k = lay_var_entry(inherited, txt, n);
        if (k >= 0) return lay_var_push(h, lay_var_text[k]);
    }
    return lay_var_push(h, txt);
}

/* v with every var() replaced, into out; how long it came to. */
static int lay_var_subst(int head, const char *v, int vlen, char *out, int cap, int depth) {
    int o = 0;
    for (int i = 0; i < vlen && o < cap - 1; ) {
        if (!(v[i] == 'v' && i + 3 < vlen && v[i + 1] == 'a' && v[i + 2] == 'r' && v[i + 3] == '(')) {
            out[o++] = v[i++];
            continue;
        }
        int j = i + 4;
        while (j < vlen && v[j] == ' ') j++;
        int ns = j;
        while (j < vlen && v[j] != ',' && v[j] != ')' && v[j] != ' ') j++;
        int nlen = j - ns;
        while (j < vlen && v[j] == ' ') j++;
        int fb = -1, fe = -1;
        if (j < vlen && v[j] == ',') {
            fb = ++j;
            int d = 0;
            while (j < vlen && (d || v[j] != ')')) {
                if (v[j] == '(') d++;
                else if (v[j] == ')') d--;
                j++;
            }
            fe = j;
        } else {
            while (j < vlen && v[j] != ')') j++;
        }
        if (j < vlen) j++;                            /* past the ')' */
        const char *val = depth < 8 ? lay_var_find(head, v + ns, nlen) : 0;
        if (val) o += lay_var_subst(head, val, w_len(val), out + o, cap - o, depth + 1);
        else if (fb >= 0 && depth < 8) o += lay_var_subst(head, v + fb, fe - fb, out + o, cap - o, depth + 1);
        i = j;
    }
    out[o] = 0;
    return o;
}

/* Resolved text that lasts the whole layout. */
static inline const char *lay_var_keep(int head, const char *v) {
    /* Do not copy a whole embedded resource for each var(--logo).
       Like plain declarations, the sheet owns this text for the layout. */
    if (w_starts_fold(v,"var(")) {
        int i = 4;
        while (css_space(v[i])) i++;
        int start = i;
        while (css_ident(v[i])) i++;
        int len = i-start;
        while (css_space(v[i])) i++;
        if (len && v[i] == ')' && !v[i+1]) {
            const char *raw = lay_var_find(head,v+start,len);
            if (raw) {
                const char *q = raw;
                while (*q && !(*q == 'v' && q[1]=='a' && q[2]=='r' && q[3]=='(')) q++;
                if (!*q) return raw;
            }
        }
    }
    unsigned slot = lay_var_slot(head, v);
    lay_text_cache *save = &lay_text_slots[slot];
    for (unsigned i = 0; i < 4; i++) {
        lay_text_cache *c = &lay_text_slots[(slot+i) % LAY_VAR_SLOTS];
        if (c->gen != lay_gen) { save = c; break; }
        if (c->head == head && c->value == v && c->at < lay_arena_used)
            return lay_arena + c->at;
    }
    if (!lay_arena) lay_arena = (char *)map(LAY_ARENA, PROT_READ | PROT_WRITE);
    int cap = LAY_ARENA - lay_arena_used;
    if (!lay_arena || cap < 2) return "";
    if (cap > 65536) cap = 65536;
    char *dst = lay_arena + lay_arena_used;
    int n = lay_var_subst(head, v, w_len(v), dst, cap, 0);
    if (n == cap-1) return "";  /* Never use a clipped address. */
    save->value = v;
    save->gen = lay_gen;
    save->head = head;
    save->at = lay_arena_used;
    lay_arena_used += n + 1;
    return dst;
}

/* A part of a font shorthand with var() in it, applied as it is found
   (css.h, css_font_split). */
typedef struct { lctx *L; cstyle *st; int pct_of; } lay_font_put_t;

static void lay_font_put(void *ctx, int prop, const char *v, int n) {
    lay_font_put_t *x = (lay_font_put_t *)ctx;
    char one[256];
    if (n > 255) n = 255;
    for (int i = 0; i < n; i++) one[i] = v[i];
    one[n] = 0;
    if (x->L->font_pass && (x->L->font_pass == 1) != (prop == P_FONT_SIZE || prop == P_COLOR_SCHEME)) return;
    css_apply_v(prop, one, x->st, x->L->root_px, x->pct_of);
}

/* A shorthand whose value had var() in it, split now that it is known. */
static void lay_apply_short(lctx *L, cstyle *st, const char *nv, int pct_of) {
    char name[48];
    int k = 0;
    while (nv[k] && nv[k] != ':' && k < 47) { name[k] = nv[k]; k++; }
    name[k] = 0;
    /* Only the font shorthand holds a font size (lay_style's first pass). */
    if (L->font_pass == 1 && !lay_same_fold(name, "font")) return;
    const char *v = nv[k] == ':' ? nv + k + 1 : "";
    int ps[4], pl[4];
    int n = css_parts(v, w_len(v), ps, pl, 4);
    char part[4][96];
    for (int i = 0; i < n; i++) {
        int m = pl[i] < 95 ? pl[i] : 95;
        for (int c = 0; c < m; c++) part[i][c] = v[ps[i] + c];
        part[i][m] = 0;
    }
    int four = -1;
    if (lay_same_fold(name, "margin")) four = P_MARGIN_T;
    else if (lay_same_fold(name, "padding")) four = P_PADDING_T;
    else if (lay_same_fold(name, "border-width")) four = P_BORDER_T;
    else if (lay_same_fold(name, "inset")) four = P_TOP;
    if (four >= 0 && n > 0) {
        /* top, right, bottom, left, from one to four values */
        const char *t = part[0], *r = n > 1 ? part[1] : part[0];
        const char *b = n > 2 ? part[2] : part[0], *l = n > 3 ? part[3] : r;
        const char *side[4] = { t, r, b, l };
        for (int i = 0; i < 4; i++) css_apply_v(four + i, side[i], st, L->root_px, pct_of);
        return;
    }
    if (css_two_sided(name) && n > 0) {
        int first, second;
        css_two_sides(name, &first, &second);
        css_apply_v(first, part[0], st, L->root_px, pct_of);
        css_apply_v(second, part[n > 1 ? 1 : 0], st, L->root_px, pct_of);
        return;
    }
    if (lay_same_fold(name, "background")) {
        /* Resolve the full layer just like background without variables.
           v is stable sheet or layout storage, unlike the tokens above. */
        css_apply_v(P_BG_LAYER, v, st, L->root_px, pct_of);
        /* Its colour may be any of a dozen parts. None named is transparent,
           as when the sheet split it (css.h). */
        int bs[12], bl[12], bn = css_parts(v, w_len(v), bs, bl, 12);
        for (int i = 0; i < bn; i++) {
            char one[512];
            if (bl[i] >= (int)sizeof(one)) continue;
            int m = bl[i];
            for (int c = 0; c < m; c++) one[c] = v[bs[i] + c];
            one[m] = 0;
            u32 c;
            if (css_color(one, &c)) { css_apply_v(P_BACKGROUND, one, st, L->root_px, pct_of); return; }
            if (w_starts_fold(one, "color-mix(") || w_starts_fold(one, "light-dark(")) return;
        }
        if (!css_bg_undrawn(v, w_len(v))) css_apply_v(P_BACKGROUND, "transparent", st, L->root_px, pct_of);
        return;
    }
    if (w_starts_fold(name, "border")) {
        int sides[4] = { P_BORDER_T, P_BORDER_R, P_BORDER_B, P_BORDER_L }, first = 0, count = 4;
        if (lay_same_fold(name, "border-top")) count = 1;
        else if (lay_same_fold(name, "border-right")) { first = 1; count = 1; }
        else if (lay_same_fold(name, "border-bottom")) { first = 2; count = 1; }
        else if (lay_same_fold(name, "border-left")) { first = 3; count = 1; }
        else if (lay_same_fold(name, "border-radius")) { if (n) css_apply_v(P_RADIUS, part[0], st, L->root_px, pct_of); return; }
        for (int s2 = first; s2 < first + count; s2++) css_apply_v(sides[s2], v, st, L->root_px, pct_of);
        return;
    }
    if (lay_same_fold(name, "font")) {
        lay_font_put_t x = { L, st, pct_of };
        css_font_split(v, w_len(v), lay_font_put, &x);
        return;
    }
    if (lay_same_fold(name, "flex-flow")) {
        lay_font_put_t x = { L, st, pct_of };
        css_flex_flow_split(v, w_len(v), lay_font_put, &x);
        return;
    }
    if (lay_same_fold(name, "flex")) { css_apply_v(P_FLEX_GROW, v, st, L->root_px, pct_of); return; }
    if (lay_same_fold(name, "list-style")) { css_apply_v(P_LIST_STYLE, v, st, L->root_px, pct_of); return; }
}

/* One declaration, with its variables put in first when it has any. */
static inline void lay_apply_decl(lctx *L, const cdecl *dc, cstyle *out, int pct_of) {
    int prop = CSS_PROP(dc->prop);
    if (prop == P_CUSTOM) return;                 /* gathered already */
    if (L->font_pass && prop != P_DEFER && (L->font_pass == 1) != (prop == P_FONT_SIZE || prop == P_COLOR_SCHEME)) return;
    int important = (dc->prop & CSS_IMPORTANT) != 0;
    if (important) L->saw_important = 1;
    if (important != L->imp_pass) return;
    const char *v = L->s->text + dc->value;
    if (dc->prop & CSS_HAS_VAR) v = lay_var_keep(out->vars, v);
    if (prop == P_DEFER) { lay_apply_short(L, out, v, pct_of); return; }
    css_apply_v(prop, v, out, L->root_px, pct_of);
}

/* Some pages pause their entire introduction until a script runs.
   For the static preview, or if a script stopped, allow a reveal on
   an in-flow main heading and its short group of introductory blocks.
   Never change the DOM or play state observed by scripts. */
static int lay_intro(const ddoc *d, int el, const cstyle *st) {
    if (!lay_static_intro || !st->op_hidden || !st->visible || st->display == D_NONE ||
        (st->position != POS_STATIC && st->position != POS_RELATIVE)) return 0;
    int par = d->nodes[el].parent, tag = d->nodes[el].tag;
    if (par < 0 || (tag != T_H1 && tag != T_DIV && tag != T_P)) return 0;
    int up = el;
    for (int i=0; up>=0 && i<LAY_DEPTH; i++, up=d->nodes[up].parent) {
        const char *hidden = dom_attr(d, up, "aria-hidden");
        if ((hidden && w_same_fold(hidden, "true")) || dom_attr(d, up, "hidden") ||
            dom_attr(d, up, "inert") || d->nodes[up].tag == T_NAV) return 0;
    }
    if (tag == T_H1) return 1;
    if (d->nodes[par].tag == T_BODY) return 0;
    int has_heading = 0, count = 0;
    for (int c=d->nodes[par].first; c>=0; c=d->nodes[c].next) {
        if (d->nodes[c].kind != DN_ELEMENT) continue;
        if (++count > 6) return 0;
        if (d->nodes[c].tag == T_H1) has_heading = 1;
    }
    return has_heading;
}

/* Settle opacity and translation once for a forward-filled effect.
   The important pass still overrides animated properties. */
static void lay_animation_end(lctx *L, int el, cstyle *st, int pct_of) {
    if (!st->anim_len || !st->anim_fill || !st->anim_once || st->anim_reverse) return;
    if (st->anim_paused && !lay_intro(L->d, el, st)) return;
    for (int i = L->s->nanimations-1; i >= 0; i--) {
        const css_animation *a = &L->s->animations[i];
        const char *name = L->s->text+a->name;
        int k = 0;
        while (k < st->anim_len && name[k] && name[k] == st->anim_name[k]) k++;
        if (k != st->anim_len || name[k]) continue;
        for (int j = 0; j < a->count; j++) {
            const cdecl *dc = &L->s->decls[a->at+j];
            int prop = CSS_PROP(dc->prop);
            if (!(dc->prop & CSS_IMPORTANT) && (prop == P_OPACITY || prop == P_TRANSFORM))
                lay_apply_decl(L, dc, st, pct_of);
        }
        return;
    }
}

static inline void lay_apply_rule(lctx *L, int rule, cstyle *out, int pct_of) {
    const crule *r = &L->s->rules[rule];
    if (!r->decl_n) return;
    /* A reset rule with only custom properties was already processed
       while building the variable chain. A rule containing only important
       declarations must still schedule its later pass. */
    unsigned pass=L->font_pass==1 ? CSS_PASS_FONT : CSS_PASS_BOX;
    if (r->passes & (pass<<2)) L->saw_important=1;
    if (!(r->passes & (L->imp_pass ? pass<<2 : pass))) return;
    for (int k = 0; k < r->decl_n; k++)
        lay_apply_decl(L, &L->s->decls[r->decl_at + k], out, pct_of);
}

/* --- what the markup says about its own look -------------------------------
 *
 * Before style sheets there were attributes: bgcolor, width, align, valign,
 * cellpadding, border, and <font>. Half the old web and some of the biggest
 * sites' plainest pages still say everything that way -- a news aggregator's
 * orange bar is a bgcolor on a table cell, and its centred column is a table
 * with width="85%" inside a <center>. None of it was read.
 *
 * They count for less than any style sheet a page has and for more than the
 * browser's own, which is where lay_style puts them. */

/* An element this has no T_ for, by name: tbody and font are among them. */
static inline int lay_named(const ddoc *d, int el, const char *name) {
    const dnode *n = &d->nodes[el];
    if (n->kind != DN_ELEMENT || n->tag != T_OTHER || n->text < 0) return 0;
    return lay_same_fold(d->arena + n->text, name);
}

/* A colour as old markup writes one, which is with or without its #. */
static inline int lay_attr_color(const char *v, u32 *out) {
    if (!v) return 0;
    while (*v == ' ') v++;
    if (css_color(v, out)) return 1;
    char with[16];
    int k = 0;
    with[k++] = '#';
    for (; v[k - 1] && k < 15; k++) with[k] = v[k - 1];
    with[k] = 0;
    return css_color(with, out);
}

/* A width or height attribute: pixels, or a percentage of `pct_of`. */
static inline int lay_attr_len(const char *v, int pct_of) {
    if (!v) return -1;
    int n = lay_number(v);
    const char *q = v;
    while (*q == ' ') q++;
    while (*q >= '0' && *q <= '9') q++;
    if (*q == '.') { q++; while (*q >= '0' && *q <= '9') q++; }
    if (*q == '%') return pct_of > 0 ? n * pct_of / 100 : -1;
    if (q == v) return -1;
    return n;
}

static inline int lay_attr_align(const char *v) {
    if (!v) return -1;
    if (lay_same_fold(v, "center") || lay_same_fold(v, "middle")) return A_CENTER;
    if (lay_same_fold(v, "right")) return A_RIGHT;
    if (lay_same_fold(v, "left")) return A_LEFT;
    if (lay_same_fold(v, "justify")) return A_JUSTIFY;
    return -1;
}

/* The table a cell, row or group belongs to, within a few levels. */
static inline int lay_table_of(const ddoc *d, int el) {
    int at = d->nodes[el].parent;
    for (int k = 0; k < 4 && at >= 0; k++, at = d->nodes[at].parent)
        if (d->nodes[at].kind == DN_ELEMENT && d->nodes[at].tag == T_TABLE) return at;
    return -1;
}

/* <font size>, one to seven or a step from three written with a sign: a
   font size, so it is settled with the sheets' before anything else
   (lay_style). */
static inline void lay_font_hint(lctx *L, int el, cstyle *st) {
    const ddoc *d = L->d;
    if (el < 0 || d->nodes[el].kind != DN_ELEMENT || d->nodes[el].attr_n == 0 || !lay_named(d, el, "font")) return;
    const char *v = dom_attr(d, el, "size");
    if (!v) return;
    static const short PX[8] = { 0, 10, 13, 16, 18, 24, 32, 48 };
    const char *q = v;
    while (*q == ' ') q++;
    int step = *q == '+' || *q == '-';
    int n = lay_number(step ? q + 1 : q);
    if (step) n = *q == '+' ? 3 + n : 3 - n;
    if (n < 1) n = 1;
    if (n > 7) n = 7;
    st->font_px = PX[n];
}

static inline void lay_hints(lctx *L, int el, cstyle *st, int pct_of) {
    const ddoc *d = L->d;
    if (el < 0 || d->nodes[el].kind != DN_ELEMENT) return;
    if (d->nodes[el].attr_n == 0) {
        if (d->nodes[el].tag == T_TABLE && !d->standards) st->align = A_LEFT;
        if (lay_named(d, el, "tbody") || lay_named(d, el, "thead") || lay_named(d, el, "tfoot"))
            st->display = D_TABLE_GROUP;
        return;
    }
    int tag = d->nodes[el].tag;
    if (dom_has_class(d,el,"material-icons",14) || dom_has_class(d,el,"material-symbols-outlined",25) ||
        dom_has_class(d,el,"material-symbols-rounded",24) || dom_has_class(d,el,"material-symbols-sharp",22))
        st->icon_font=1;
    u32 c;
    const char *v;

    if (tag == T_BODY || tag == T_TABLE || tag == T_TR || tag == T_TD || tag == T_TH) {
        if (lay_attr_color(dom_attr(d, el, "bgcolor"), &c)) { st->background = c; st->has_bg = 1; }
    }
    if (tag == T_BODY && lay_attr_color(dom_attr(d, el, "text"), &c)) { st->color = c; st->ink_alpha = 255; }

    if (tag == T_TABLE || tag == T_TD || tag == T_TH || tag == T_HR) {
        int w = lay_attr_len(dom_attr(d, el, "width"), pct_of);
        if (w > 0) st->width = (short)(w > 4000 ? 4000 : w);
    }
    if (tag == T_SVG || tag == T_VIDEO || tag == T_IFRAME) {
        /* A drawing's width and height say how big it is drawn unless the
           page's rules say otherwise, the way an image's do (lay_drawing);
           in any unit, since icons say 1em to be the size of their text. */
        v = dom_attr(d, el, "width");
        clen wl = css_len(v ? v : "");
        int w = v ? css_px(wl, st->font_px, L->root_px, pct_of) : -1;
        /* A frame sized nought is a counter's, not something to see: its
           nought is kept (and nothing is drawn), not taken for no size. So is
           a drawing's written as nought, a sheet of symbols for <use> to
           draw from: Engadget's, in its header row, was 300 by 150 and made
           the header that tall. (A drawing's nought from anything else -- a
           percentage of nothing yet -- is still no size.) */
        int least = tag == T_IFRAME ? 0 : 1;
        if (w >= least || (w == 0 && v && v[0] == '0' && wl.unit != U_PCT)) {
            st->width = (short)(w > 4000 ? 4000 : w);
            st->width_pct = (unsigned char)(wl.unit == U_PCT);
        }
        v = dom_attr(d, el, "height");
        clen hl = css_len(v ? v : "");
        int h = v ? css_px(hl, st->font_px, L->root_px, -1) : -1;
        if (h >= least || (h == 0 && v && v[0] == '0' && hl.unit != U_PCT)) st->height = (short)(h > 4000 ? 4000 : h);
    }
    if (tag == T_TABLE || tag == T_TD || tag == T_TH || tag == T_TR) {
        int h = lay_attr_len(dom_attr(d, el, "height"), -1);
        if (h > 0) st->height = (short)(h > 4000 ? 4000 : h);
    }

    if (tag == T_IMG || tag == T_TABLE) {
        /* align="left" on a picture or a table is a float. */
        v = dom_attr(d, el, "align");
        if (v && lay_same_fold(v, "left")) st->floated = 1;
        else if (v && lay_same_fold(v, "right")) st->floated = 2;
    }

    if (tag == T_TABLE) {
        /* Without a doctype a table starts its text from the left whatever
           it sits in -- the quirk a centred page of tables relies on to have
           its rows read from the left. */
        if (!d->standards) st->align = A_LEFT;
        v = dom_attr(d, el, "align");
        if (v && lay_same_fold(v, "center")) st->ml = st->mr = CSS_AUTO_OFF;
        v = dom_attr(d, el, "cellspacing");
        if (v) { int n = lay_number(v); st->spacing = (short)(n > 64 ? 64 : n); }
        v = dom_attr(d, el, "border");
        if (v) {
            int n = *v ? lay_number(v) : 1;
            if (n > 8) n = 8;
            if (n > 0) {
                st->bt = st->br = st->bb = st->bl = (short)n;
                st->border_color = 0x808080;
            }
        }
    }

    if (tag == T_TD || tag == T_TH) {
        int t = lay_table_of(d, el);
        if (t >= 0) {
            v = dom_attr(d, t, "cellpadding");
            if (v) {
                int n = lay_number(v);
                if (n > 64) n = 64;
                st->pt = st->pr = st->pb = st->pl = (short)n;
            }
            v = dom_attr(d, t, "border");
            if (v && (!*v || lay_number(v) > 0)) {
                st->bt = st->br = st->bb = st->bl = 1;
                st->border_color = 0x808080;
            }
        }
        if (dom_attr(d, el, "nowrap")) st->white = WS_NOWRAP;
    }

    if (tag == T_TD || tag == T_TH || tag == T_TR) {
        v = dom_attr(d, el, "valign");
        if (v) {
            if (lay_same_fold(v, "top")) st->valign = VA_TOP;
            else if (lay_same_fold(v, "bottom")) st->valign = VA_BOTTOM;
            else if (lay_same_fold(v, "middle") || lay_same_fold(v, "center")) st->valign = VA_MIDDLE;
        }
    }

    if (tag == T_TD || tag == T_TH || tag == T_TR || tag == T_DIV || tag == T_P
        || (tag >= T_H1 && tag <= T_H6) || tag == T_CAPTION) {
        int a = lay_attr_align(dom_attr(d, el, "align"));
        if (a >= 0) st->align = (unsigned char)a;
    }

    if (lay_named(d, el, "tbody") || lay_named(d, el, "thead") || lay_named(d, el, "tfoot"))
        st->display = D_TABLE_GROUP;

    if (lay_named(d, el, "font")) {
        if (lay_attr_color(dom_attr(d, el, "color"), &c)) { st->color = c; st->ink_alpha = 255; }
        v = dom_attr(d, el, "face");
        if (v) {
            for (const char *q = v; q[0] && q[1] && q[2] && q[3]; q++) {
                char a = w_lower(q[0]), b = w_lower(q[1]), e = w_lower(q[2]), f = w_lower(q[3]);
                if ((a == 'm' && b == 'o' && e == 'n' && f == 'o')
                    || (a == 'c' && b == 'o' && e == 'u' && f == 'r')) { st->mono = 1; break; }
            }
        }
    }
}

/* A whole style copied. Written out, because a struct assignment of this
   size is a call to memcpy and a ring 3 program has no memcpy to call: the
   compiler is within its rights and the linker says so. */
static inline void lay_cs(cstyle *d, const cstyle *s) {
    volatile unsigned long long *a = (volatile unsigned long long *)(void *)d;
    const unsigned long long *b = (const unsigned long long *)(const void *)s;
    for (unsigned k = 0; k < sizeof(cstyle) / 8; k++) a[k] = b[k];
    volatile unsigned char *ac = (volatile unsigned char *)(void *)d;
    const unsigned char *bc = (const unsigned char *)(const void *)s;
    for (unsigned k = sizeof(cstyle) / 8 * 8; k < sizeof(cstyle); k++) ac[k] = bc[k];
}

static int lay_placeholder(const ddoc *d, int node) {
    const char *src = dom_attr(d, node, "src");
    if (!src || w_starts_fold(src, "data:")) return 0;
    const char *file = src;
    for (const char *p = src; *p && *p != '?' && *p != '#'; p++)
        if (*p == '/') file = p + 1;
    for (const char *p = file; *p && *p != '?' && *p != '#'; p++)
        if ((p == file || p[-1] == '-' || p[-1] == '_') && w_starts_fold(p, "placeholder.")) return 1;
    return 0;
}

static inline void lay_container_push(lctx *L, const cstyle *s, int width) {
    if (!s->container_width || L->cq_depth >= LAY_DEPTH) return;
    /* Give an exact chain of query containers a stable measurement
       key. A collision only costs a fresh id, never an incorrect width.
       Without this, nested grids remeasure their entire contents at
       every level, even when each trial gives the same query results. */
    typedef struct { const char *names; int width; unsigned gen, parent, id; } query_key;
    static query_key keys[1024];
    static unsigned serial;
    int i = L->cq_depth++;
    unsigned parent = i ? L->cq[i-1].id : 0;
    if (width < 0) width = 0;
    query_key *key = &keys[(parent * 16777619u ^ (unsigned)width) % 1024];
    if (key->gen != lay_gen || key->parent != parent || key->width != width ||
        key->names != s->container_names || !key->id) {
        key->gen = lay_gen;
        key->names = s->container_names;
        key->parent = parent;
        key->width = width;
        key->id = ++serial;
    }
    L->cq[i].names = s->container_names;
    L->cq[i].width = width;
    L->cq[i].id = key->id;
}

static inline int lay_container_named(const char *list, const char *name) {
    while (list && *list) {
        while (css_space(*list)) list++;
        if (!*list || *list == '/') break;
        int k = 0;
        while (list[k] && !css_space(list[k]) && list[k] != '/') k++;
        if (k == w_len(name)) {
            int i = 0;
            while (i < k && list[i] == name[i]) i++;
            if (i == k) return 1;
        }
        list += k;
    }
    return 0;
}

static inline int lay_container_matches(const lctx *L, int index) {
    while (index > 0) {
        const css_container *q = &L->s->containers[index - 1];
        int at = L->cq_depth - 1;
        if (q->name >= 0)
            while (at >= 0 && !lay_container_named(L->cq[at].names, L->s->text + q->name)) at--;
        /* The nearest qualifying ancestor wins even if too narrow. */
        if (at < 0 || L->cq[at].width < q->lo || L->cq[at].width > q->hi) return 0;
        index = q->parent;
    }
    return 1;
}

/* A grid or flex trial can ask for the same element's full cascade
   dozens of times. Cache only inside a single layout, where the tree,
   sheet and strings backing computed properties cannot change. Compare
   the parent by value: the caller often reuses the same stack address
   for siblings. A different padding byte merely costs a cache miss. */
#define LAY_STYLE_SLOTS 512
typedef struct {
    unsigned gen, query;
    int node, width, root_px;
    cstyle parent, result;
} lay_style_entry;
static lay_style_entry lay_styles[LAY_STYLE_SLOTS];

static inline int lay_same_style(const cstyle *a, const cstyle *b) {
    const unsigned char *p=(const unsigned char *)a, *q=(const unsigned char *)b;
    unsigned k=0;
    for (;k+8<=sizeof(*a);k+=8) {
        unsigned long long x,y;
        __builtin_memcpy(&x,p+k,8);
        __builtin_memcpy(&y,q+k,8);
        if (x!=y) return 0;
    }
    for (;k<sizeof(*a);k++) if (p[k]!=q[k]) return 0;
    return 1;
}

static inline void lay_style(lctx *L, int el, const cstyle *parent,
                             cstyle *out, int pct_of) {
    if (el == L->pct_node) pct_of = L->pct_w;
    css_inherit(out, parent);
    /* A percentage height is of the containing block, and an inline is
       not one: a figure 100% tall inside a link inside a 60 pixel header is
       60 pixels (Al Jazeera's logo), where of the link it was auto. So an
       inline or display: contents parent with no height of its own hands on
       the height its own parent gave it. A flex or grid item is a box
       whatever its display says, and hands on nothing. */
    if ((parent->display == D_INLINE || parent->display == D_CONTENTS) && parent->height < 0)
        css_parent_h = parent->cb_h;
    else
        css_parent_h = parent->height < 0 ? -1
                     : parent->height - (parent->border_box ? parent->pt + parent->pb + parent->bt + parent->bb : 0);
    out->cb_h = parent->display == D_FLEX || parent->display == D_INLINE_FLEX || parent->display == D_GRID
              ? -1 : (short)css_parent_h;
    /* Words have no rules of their own: what they inherit is their style
       (words that are a flex or grid item, lay_items_next). */
    if (el < 0 || el >= L->d->count || L->d->nodes[el].kind != DN_ELEMENT) return;
    /* The query id represents the whole container chain, including
       names and widths. The remaining percentages use the supplied width
       and the height derived from the parent above. Root and body have
       additional visibility bookkeeping. */
    lay_style_entry *entry=0;
    unsigned query=L->cq_depth ? L->cq[L->cq_depth-1].id : 0;
    if (lay_gen && !lay_reading && el!=L->d->root && el!=L->d->body) {
        unsigned slot=((unsigned)el ^ ((unsigned)pct_of*2654435761u>>16)) % LAY_STYLE_SLOTS;
        entry=lay_styles+slot;
        if (entry->gen==lay_gen && entry->node==el && entry->width==pct_of &&
            entry->query==query && entry->root_px==L->root_px && lay_same_style(&entry->parent,parent)) {
            lay_cs(out,&entry->result);
            return;
        }
    }
    /* The browser's own rules, then what the markup says about itself, then
       the page's sheets: an author's rule beats the browser's whatever
       either's specificity, which is the order the cascade has always had
       and which a sorted list of both had lost. */
    int ua = L->s->ua_rules;
    const int *rules;
    int n;
    chit hits[CSS_HITS];
    if (el >= 0 && el < DOM_NODES && lay_hit_gen[el] == lay_hit_epoch) {
        rules = lay_hit_pool + lay_hit_at[el];
        n = lay_hit_n[el];
    } else {
        n = css_collect(L->s, L->x, L->d, el, L->m, lay_ancestors(L->d, el), hits);
        L->out->matched++;
        if (el >= 0 && el < DOM_NODES && lay_hit_used + n <= LAY_HIT_POOL) {
            lay_hit_at[el] = lay_hit_used;
            lay_hit_n[el] = (unsigned short)n;
            lay_hit_gen[el] = lay_hit_epoch;
            for (int i = 0; i < n; i++) lay_hit_pool[lay_hit_used++] = hits[i].rule;
            rules = lay_hit_pool + lay_hit_at[el];
        } else {
            static int loose[CSS_HITS];
            for (int i = 0; i < n; i++) loose[i] = hits[i].rule;
            rules = loose;
        }
    }
    /* Selector hits can be shared between measurements. The assigned
       width can change on the final pass, so filter after that cache and
       before resolving any custom properties. */
    int conditional = 0;
    if (L->s->ncontainers) {
        static int active[CSS_HITS];
        int count = 0;
        for (int i = 0; i < n; i++) {
            int cq = L->s->rules[rules[i]].container;
            if (cq) {
                conditional = 1;
                if (!lay_container_matches(L, cq)) continue;
            }
            active[count++] = rules[i];
        }
        rules = active;
        n = count;
    }
    /* The custom properties first, in the order the cascade applies them,
       worked out once per element for the chain it inherits. */
    int head = out->vars;
    if (!conditional && el >= 0 && el < DOM_NODES && lay_var_gen[el] == lay_gen && lay_var_in[el] == head) {
        head = lay_var_out[el];
    } else {
        int h = head;
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < n; i++) {
                if ((rules[i] < ua) != (pass == 0)) continue;
                const crule *r = &L->s->rules[rules[i]];
                if (!(r->passes & CSS_PASS_VARS)) continue;
                for (int k = 0; k < r->decl_n; k++) {
                    const cdecl *dc = &L->s->decls[r->decl_at + k];
                    if (CSS_PROP(dc->prop) == P_CUSTOM) h = lay_var_push_own(h, head, L->s->text + dc->value);
                }
            }
        if (L->inl && el >= 0 && L->inl[el].n > 0)
            for (int k = 0; k < L->inl[el].n; k++) {
                const cdecl *dc = &L->s->decls[L->inl[el].at + k];
                if (CSS_PROP(dc->prop) == P_CUSTOM) h = lay_var_push_own(h, head, L->s->text + dc->value);
            }
        if (!conditional && el >= 0 && el < DOM_NODES) {
            lay_var_gen[el] = lay_gen;
            lay_var_in[el] = head;
            lay_var_out[el] = h;
        }
        head = h;
    }
    out->vars = head;

    /* Resolve color-scheme before light-dark(), and font size before em.
       Apply the font size first, in cascade order, and then everything
       else: an em of a margin or a padding is of the element's font size,
       whichever rule set it. Applied as they came, the browser's margin of
       0.55em on an h1 was of its 2em when the page's rule after it made the
       heading smaller. */
    /* The browser's dressing for a page with no rules is left off one that
       has them (css.h CSS_UA_PLAIN). */
    int plain_lo = L->s->nrules > ua ? L->s->plain_at : 0, plain_hi = L->s->nrules > ua ? L->s->plain_end : 0;
    /* And in each, what is written !important after everything that is
       not, in the same order: firefox.com hides its menu for old browsers
       with display: none !important in its first layer, and a later
       layer's display: flex had drawn it as a white bar over the page.
       (The order of layers is not turned round for them, as the standard
       has it.) Passed over when nothing matched says it. */
    int old_cq_width = css_container_w;
    css_container_w = L->cq_depth ? L->cq[L->cq_depth - 1].width : -1;
    L->saw_important = 0;
    for (int pass = 1; pass <= 2; pass++)
    for (int imp = 0; imp <= 1; imp++) {
        if (imp && !L->saw_important) continue;
        L->font_pass = pass;
        L->imp_pass = imp;
        for (int i = 0; i < n; i++)
            if (rules[i] < ua && (rules[i] < plain_lo || rules[i] >= plain_hi)) lay_apply_rule(L, rules[i], out, pct_of);
        if (!imp) {
            if (pass == 1) lay_font_hint(L, el, out);
            else lay_hints(L, el, out, pct_of);
        }
        for (int i = 0; i < n; i++) if (rules[i] >= ua) lay_apply_rule(L, rules[i], out, pct_of);

        /* And last, what the element says about itself. A style attribute
           beats every rule in every sheet no matter how specific, which is
           the one part of the cascade that needs no comparison to decide. */
        if (L->inl && L->inl[el].n > 0)
            for (int k = 0; k < L->inl[el].n; k++)
                lay_apply_decl(L, &L->s->decls[L->inl[el].at + k], out, pct_of);
        if (pass == 2 && !imp && out->anim_len) lay_animation_end(L, el, out, pct_of);
    }
    L->font_pass = 0;
    L->imp_pass = 0;
    css_container_w = old_cq_width;
    if (out->bg_clip_text && out->bg_grad) {
        out->text_gradient = out->bg_grad;
        out->bg_grad = 0;
        out->has_bg = 0;
    }
    /* Horizontal scrollports have no scrollbar in this renderer. Keep
       the line breaks and indentation of preformatted examples, but let
       the contents wrap within a narrow grid track. An ordinary pre
       outside a scrolling region retains its original white space. */
    if (out->clip==2 && (out->white==WS_PRE || out->white==WS_PRE_WRAP)) {
        out->white=WS_PRE_WRAP;
        out->wbreak|=1;
    }
    if (out->op_hidden) out->visible = 0;
    /* A startup script may temporarily apply opacity:0 to the body.
       Revealing every invisible descendant in that case exposes closed
       menus and overlays. Restore only the document shell on the retry. */
    if (!out->visible && (el==L->d->root || el==L->d->body)) {
        L->out->shell_hidden=1;
        if (lay_reveal_shell) { out->visible=1; out->op_hidden=0; }
    }
    if (L->d->npop && dom_pop_open(L->d, el)) {
        out->z_set = 1;
        out->zidx = 2000000000 + dom_pop_slot(L->d, el);
    }

    if (lay_reading && out->display != D_NONE && out->visible) {
        int tag = L->d->nodes[el].tag;
        const char *role = dom_attr(L->d, el, "role");
        const char *hidden = dom_attr(L->d, el, "aria-hidden");
        int next = L->d->nodes[el].next;
        if (tag == T_IMG && next >= 0 && L->d->nodes[next].tag == T_IMG &&
            lay_image_of(L, next) && lay_placeholder(L->d, el)) {
            out->display = D_NONE;
            return;
        }
        /* An icon can lose the rule that made it 16 pixels wide. Retain
           article diagrams in figures and explicitly labelled illustrations. */
        int icon = tag == T_SVG && !(role && w_same_fold(role, "img"));
        for (int p = L->d->nodes[el].parent, k = 0; icon && p >= 0 && k < LAY_DEPTH;
             p = L->d->nodes[p].parent, k++)
            if (L->d->nodes[p].tag == T_FIGURE) icon = 0;
        if (tag == T_NAV || tag == T_ASIDE || tag == T_FOOTER || tag == T_IFRAME
            || icon || tag == T_BUTTON || tag == T_INPUT || tag == T_SELECT || tag == T_TEXTAREA
            || (role && (w_same_fold(role, "button") || w_same_fold(role, "toolbar")))
            || (hidden && w_same_fold(hidden, "true"))
            || (role && (w_same_fold(role, "navigation") || w_same_fold(role, "complementary")
                         || w_same_fold(role, "dialog") || w_same_fold(role, "banner")))) {
            out->display = D_NONE;
            return;
        }
        /* Leave hidden content hidden. Reapply the built-in typography to
           visible elements, without columns, sticky bars or fixed widths. */
        css_inherit(out, parent);
        for (int pass = 1; pass <= 2; pass++) {
            L->font_pass = pass;
            for (int i = 0; i < n; i++)
                if (rules[i] < ua) lay_apply_rule(L, rules[i], out, pct_of);
        }
        L->font_pass = 0;
        if (tag == T_PRE) out->white = WS_PRE_WRAP;
        if (tag == T_P || tag == T_LI) out->line_h = 165;
        if (tag >= T_H1 && tag <= T_H6) out->line_h = 125;
        if (el == lay_reading - 1) out->display = D_BLOCK;
    }

    /* What is inside noscript is for a browser that runs no scripts, and
       this one runs them, so it is never drawn whatever the page's rules
       say, as a browser that runs scripts never draws it. The browser's own
       rule hid it until a page's sheet gave it a display: PeerTube's is an
       alert box, and its markup, raw text here, was drawn tags and all. */
    if (el >= 0 && L->d->nodes[el].kind == DN_ELEMENT && L->d->nodes[el].tag == T_NOSCRIPT) out->display = D_NONE;

    /* display: contents is an element with no box: its children are laid
       out as though they were its parent's (a flex row or a grid takes
       them as its own items, lay_items), and nothing of a box -- margins,
       padding, borders, a background, a size -- is drawn for it. What it
       passes down by inheritance it still passes. Elsewhere it is laid out
       as inline, which with no box is the same thing. */
    if (out->display == D_CONTENTS) {
        out->mt = out->mr = out->mb = out->ml = 0;
        out->pt = out->pr = out->pb = out->pl = 0;
        out->bt = out->br = out->bb = out->bl = 0;
        out->has_bg = 0;
        out->width = out->height = out->max_width = -1;
        out->min_width = out->min_height = out->max_height = -1;
        out->position = POS_STATIC;
        out->floated = 0;
    }
    if (entry) {
        entry->gen=lay_gen;
        entry->node=el;
        entry->width=pct_of;
        entry->root_px=L->root_px;
        entry->query=query;
        lay_cs(&entry->parent,parent);
        lay_cs(&entry->result,out);
    }
}

static void lay_block(lctx *L, int node, const cstyle *parent, int x,
                      int avail, int *y);
static int lay_measure(lctx *L, int node, const cstyle *parent, int avail,
                       int *height);

/* A percentage of a width that is being worked out from what is inside it
   cannot be taken, and counts as auto, as pictures' already did: MDN's
   sidebar button is width: 100% inside a host as wide as its contents, and
   measured as 100% of the row it was in it took half of every page's
   breadcrumb bar. What was asked about is sized from the room it was
   measured in, so its own percentage still counts, and so does one inside
   a parent with a width of its own. */
static inline int lay_pct_cyclic(const lctx *L, int node, const cstyle *st, const cstyle *parent) {
    return L->measuring && st->width_pct && node != L->measure_root
        && (!parent || parent->width < 0 || parent->width_pct);
}

/* Something written for a screen reader and not for the eye: clipped to
   nothing, or a box a pixel or two across whose overflow is hidden. */
static inline int lay_unseen(const cstyle *st) {
    if (st->gone) return 1;
    /* Its padding and borders above and below are part of it: Debian's
       banner heading is 0 high with 130 pixels of padding for its picture,
       and as a box of no height that hid its overflow it was taken for one
       hidden on purpose and the picture was never drawn. A border-box height
       cannot be less than its frame. Not at its sides: a box 0 wide shows
       its words cut to its padding, which this layout cannot cut, and drew
       whole down a column (Forbes' carousel, whose script measured nothing
       and made its slides 0 wide). */
    int fh = st->pt + st->pb + st->bt + st->bb;
    int h = st->height < 0 ? -1 : st->border_box ? (st->height > fh ? st->height : fh) : st->height + fh;
    return st->clip && ((st->width >= 0 && st->width <= 2) || (h >= 0 && h <= 2));
}

/* An inline-block, or something absolutely positioned inside a run of
 * text, laid out as a block of its own from the top of the line it lands
 * on and placed on the line as one piece (lctx grp_*).
 *
 * Both used to be walked as though they were inline: an inline-block's
 * width, padding and background were ignored and whatever blocks were in it
 * were run into the words around it, which is how a row of buttons or tabs
 * became one long sentence; and an absolutely positioned label was written
 * into the text it was meant to float over. */
static void lay_inline_piece(lctx *L, int at, const cstyle *parent, int pin, int *y) {
    cstyle st;
    lay_style(L, at, parent, &st, L->line_width);
    int w = L->line_width;
    if (!pin) {
        int frame = st.pl + st.pr + st.bl + st.br;
        int mw = (st.ml > 0 ? st.ml : 0) + (st.mr > 0 ? st.mr : 0);
        if (lay_pct_cyclic(L, at, &st, parent)) st.width = -1;
        if (st.width >= 0) {
            w = st.width + (st.border_box ? 0 : frame) + mw;
        } else if (L->measuring) {
            /* Inside a measurement already, and a box being measured comes
               out as wide as what is in it (lay_block_placed): laying it out
               once in all the room left says how wide it is. Measuring it
               first and then laying it out, at every level of nesting, was
               twice the work per level -- a page header of inline-blocks
               fifteen deep took minutes. */
            /* And one that comes out wider than the room left after what is
               on the line goes on a line of its own, as it does when laid
               out for real: they had all gone on one line, so a table cell
               of Wikipedia's lists of inline-blocks was measured, at its
               narrowest, as wide as the whole list, and its infobox three
               times its own width. */
            int ib_nobreak = (parent->white == WS_NOWRAP || parent->white == WS_PRE)
                             && (parent->clip != 2 || parent->position == POS_FIXED);
            int ib_used = L->out->used, ib_links = L->out->nlinks, ib_bgs = L->out->nbgs;
            int ib_groups = L->ngroups, ib_fl = L->fl_seq;
          relay:
            w = L->line_left + L->line_width - L->pen;
            if (w < 1) w = 1;
            int first = L->out->nitems, s_mr = L->measure_right, yy = L->line_top;
            int s_line_at = L->line_at, s_line_n = L->line_n, s_pen = L->pen;
            int s_top = L->line_top, s_h = L->line_h, s_base = L->line_base;
            int s_cl = L->cont_left, s_cw = L->cont_width;
            int s_left = L->line_left, s_width = L->line_width, s_align = L->align;
            int s_link = L->cur_link, s_space = L->pending_space;
            L->measure_right = 0;
            L->line_started = 0;
            L->flex_sized = at;
            lay_block(L, at, parent, L->pen, w, &yy);
            L->flex_sized = -1;
            int right = L->measure_right;
            for (int i = first; i < L->out->nitems; i++) {
                int r = L->out->items[i].x + L->out->items[i].w;
                if (r > right) right = r;
            }
            L->measure_right = s_mr > right ? s_mr : right;
            L->line_at = s_line_at; L->line_n = s_line_n; L->pen = s_pen;
            L->line_top = s_top; L->line_h = s_h; L->line_base = s_base;
            L->line_left = s_left; L->line_width = s_width;
    L->cont_left = s_cl; L->cont_width = s_cw; L->align = s_align;
            L->cur_link = s_link; L->pending_space = s_space;
            L->line_started = 1;
            int pw = right - s_pen;
            if (pw < 1) pw = 1;
            if (pw > w && s_pen > s_left && !ib_nobreak) {
                L->out->nitems = first;
                L->out->used = ib_used; L->out->nlinks = ib_links; L->out->nbgs = ib_bgs;
                L->ngroups = ib_groups; L->fl_seq = ib_fl;
                L->measure_right = s_mr;
                int left = L->cont_left, width = L->cont_width, al = L->align;
                lay_line_end(L, y);
                lay_line_start(L, *y, left, width, al);
                L->pending_space = 0;
                goto relay;
            }
            int h = yy - s_top;
            if (L->ngroups < LAY_GROUPS && L->out->nitems > first) {
                L->grp_first[L->ngroups] = first;
                L->grp_end[L->ngroups] = L->out->nitems;
                L->grp_h[L->ngroups] = h;
                L->grp_pin[L->ngroups] = 0;
                L->ngroups++;
            }
            L->pen += pw;
            L->line_n++;
            lay_line_fit(L, h > 0 ? h : 1, 100);
            L->pending_space = 0;
            return;
        } else {
            int h0;
            w = lay_measure(L, at, parent, L->line_width, &h0);
        }
        if (w > L->line_width) w = L->line_width;
        if (w < 1) w = 1;

        int sp = 0;
        if (L->pending_space && L->pen > L->line_left)
            sp = tface_wn(" ", 1, tface_text(parent->font_px, parent->bold, parent->mono));
        /* A line that may not break keeps its boxes on it, as words are
           kept, and a box hiding its overflow cuts what runs past it (a row
           of tags or a breadcrumb). Not in a row that would scroll, which is
           wrapped instead, since nothing inside a page scrolls here and what
           it held could not be reached -- unless the row is fixed to the
           window, where the page is laid out round the one line it planned:
           W3Schools' bar of fifty subjects, wrapped to six lines, covered the
           heading below it once its sheet's !important rules were read. */
        int nobreak = (parent->white == WS_NOWRAP || parent->white == WS_PRE)
                      && (parent->clip != 2 || parent->position == POS_FIXED);
        if (L->pen + sp + w > L->line_left + L->line_width && L->pen > L->line_left && !nobreak) {
            int left = L->cont_left, width = L->cont_width, al = L->align;
            lay_line_end(L, y);
            lay_line_start(L, *y, left, width, al);
            sp = 0;
        }
        if (L->pen + sp + w > L->line_left + L->line_width && !L->measuring) L->widened++;
        L->pen += sp;
    }

    int s_line_at = L->line_at, s_line_n = L->line_n;
    int s_pen = L->pen, s_top = L->line_top;
    int s_h = L->line_h, s_base = L->line_base;
    int s_cl = L->cont_left, s_cw = L->cont_width;
            int s_left = L->line_left, s_width = L->line_width;
    int s_align = L->align, s_link = L->cur_link, s_space = L->pending_space;

    int first = L->out->nitems;
    int yy = L->line_top;
    L->line_started = 0;
    if (!pin) L->flex_sized = at;          /* its width was settled here */
    lay_block(L, at, parent, pin ? L->line_left : L->pen, w, &yy);
    L->flex_sized = -1;

    L->line_at = s_line_at; L->line_n = s_line_n;
    L->pen = s_pen; L->line_top = s_top;
    L->line_h = s_h; L->line_base = s_base;
    L->line_left = s_left; L->line_width = s_width;
    L->cont_left = s_cl; L->cont_width = s_cw;
    L->align = s_align; L->cur_link = s_link;
    L->pending_space = s_space;
    L->line_started = 1;

    int h = yy - s_top;
    if (L->out->nitems > first && L->ngroups < LAY_GROUPS) {
        L->grp_first[L->ngroups] = first;
        L->grp_end[L->ngroups] = L->out->nitems;
        L->grp_h[L->ngroups] = h;
        L->grp_pin[L->ngroups] = (unsigned char)pin;
        L->ngroups++;
    }
    if (pin) return;
    L->pen += w;
    L->line_n++;
    lay_line_fit(L, h > 0 ? h : 1, 100);
    L->pending_space = 0;
}

/* --- floats ---------------------------------------------------------------
 *
 * A float goes to one side of what it is in and the lines beside it are
 * shortened to leave it room (lay_line_start): a sidebar, a picture with the
 * text round it, the box of facts at the top of an encyclopaedia article.
 * They were laid out as blocks in the flow, so every sidebar came above the
 * page it was beside and every picture sat alone on a line.
 *
 * What is here: a float is as wide as it was told or as its contents want,
 * goes as far to its side as the floats already there allow, and down past
 * them when there is no room; lines beside it are shorter, a block that
 * clears goes below it, and one that is its own formatting context is laid
 * out beside it (lay_beside_floats). What is not: a block always grows to hold the
 * floats inside it, as though every one were cleared at its end -- the
 * clearfix nearly every page applies, which this cannot see because it is
 * written as an ::after box. */
static void lay_inline(lctx *L, int node, const cstyle *parent, int *y);

static void lay_float(lctx *L, int node, const cstyle *parent, int cleft, int cwidth, int y0) {
    const ddoc *d = L->d;
    cstyle st;
    lay_style(L, node, parent, &st, cwidth);
    int tag = d->nodes[node].tag;
    int replaced = tag == T_IMG || tag == T_SVG || lay_painted(tag) || lay_control_kind(d, node) != CTL_NONE;
    int ml = st.ml == CSS_AUTO_OFF ? 0 : st.ml, mr = st.mr == CSS_AUTO_OFF ? 0 : st.mr;

    /* The box's own width, margins apart. */
    int w;
    if (st.width >= 0) {
        w = st.width + (st.border_box ? 0 : st.pl + st.pr + st.bl + st.br);
    } else if (tag == T_IMG) {
        const limage *pic = lay_image_of(L, node);
        const char *aw = dom_attr(d, node, "width");
        w = aw ? lay_number(aw) : pic ? pic->w : 0;
        if (w <= 0) return;                  /* nothing arrived and no size */
    } else {
        /* Measured as itself, not as a float: measuring lays it out, and
           laid out it would be floated again, and measured again. */
        int h, was = L->floating;
        L->floating = node;
        w = lay_measure(L, node, parent, cwidth, &h) - (ml > 0 ? ml : 0) - (mr > 0 ? mr : 0);
        L->floating = was;
    }
    /* Its max-width and min-width hold, as a box's do: placed at the width
       its contents measured, Wikipedia's search button, floated right with
       a 12-pixel icon and a min-width of 44, was drawn 44 wide from where a
       12-pixel box would stand, 32 pixels past the side it was floated to
       and over the links beside it. */
    int wframe = st.border_box ? 0 : st.pl + st.pr + st.bl + st.br;
    if (st.max_width >= 0 && w > st.max_width + wframe) w = st.max_width + wframe;
    if (st.min_width >= 0 && w < st.min_width + wframe) w = st.min_width + wframe;
    if (w > cwidth) w = cwidth;
    if (w < 1) w = 1;

    /* The room it needs is its margin box, which a negative margin makes
       smaller than the box -- to nothing, for a sidebar pulled back across
       the column floated before it with margin-left: -100%. */
    int need = w + ml + mr;
    if (need < 0) need = 0;

    /* As far to its side as it goes, and down past floats when there is not
       the room beside them. */
    int y = y0, l = cleft, r = cleft + cwidth;
    for (int tries = 0; tries < 16; tries++) {
        l = cleft; r = cleft + cwidth;
        lay_float_room(L, y, &l, &r);
        if (r - l >= need) break;
        int nb = lay_float_next(L, y, cleft, cleft + cwidth);
        if (nb < 0) { l = cleft; r = cleft + cwidth; break; }
        y = nb;
    }
    /* Measured, a float to the right sits at the left as any other does:
       against the far side of the room it was measured in, it made what
       held it as wide as that room. Python.org's search bar, floated right
       inside a box floated right, made the box the page's width, and it went
       under the logo instead of beside it. */
    /* And met after words on a line being measured, it follows them: at the
       line's left it left them no room and went below, and what held them
       measured as wide as the wider of the two, not both. */
    int mx = st.floated == 2 && !L->measuring ? r - need
           : st.floated == 2 && L->float_pen > l && L->float_pen + need <= r ? L->float_pen : l;   /* the margin box */
    int x = mx + ml;                              /* the box */

    int s_line_at = L->line_at, s_line_n = L->line_n, s_pen = L->pen;
    int s_top = L->line_top, s_h = L->line_h, s_base = L->line_base;
    int s_left = L->line_left, s_width = L->line_width, s_align = L->align;
    int s_cl = L->cont_left, s_cw = L->cont_width, s_started = L->line_started;
    int s_link = L->cur_link, s_space = L->pending_space, s_groups = L->ngroups;

    int yy = y, was = L->floating;
    L->line_started = 0;
    L->floating = node;
    if (replaced) {
        lay_line_start(L, yy, x, w, A_LEFT);
        lay_inline(L, node, parent, &yy);
        lay_line_end(L, &yy);
    } else {
        /* Given room that its own margins take back off to leave exactly
           the box decided here. One with a width of its own in pixels keeps
           it: made to fit the room instead, inside a measurement it shrank to
           what it held, and an empty one with a background measured nothing.
           A percentage is fitted as before, since it would be worked out
           again from the room and come out a percentage of itself. */
        if (st.width < 0 || st.width_pct) L->flex_sized = node;
        /* Its percentages, margins too, stay of the room it was floated in.
           Worked out again from the room given here, a slide written width:
           100% and margin-right: -100% (FlexSlider's fade, Python.org's code
           slideshow) was given no room, and its -100% of none came to
           nothing, so it was 0 wide. */
        int pn = L->pct_node, pw = L->pct_w;
        L->pct_node = node; L->pct_w = cwidth;
        lay_block(L, node, parent, x - ml, w + ml + mr, &yy);
        L->pct_node = pn; L->pct_w = pw;
        L->flex_sized = -1;
    }
    L->floating = was;

    L->line_at = s_line_at; L->line_n = s_line_n; L->pen = s_pen;
    L->line_top = s_top; L->line_h = s_h; L->line_base = s_base;
    L->line_left = s_left; L->line_width = s_width; L->align = s_align;
    L->cont_left = s_cl; L->cont_width = s_cw; L->line_started = s_started;
    L->cur_link = s_link; L->pending_space = s_space; L->ngroups = s_groups;

    int k = L->fl_seq % LAY_FLOATS;
    L->fl_x[k] = mx;
    L->fl_y[k] = y;
    L->fl_w[k] = need;
    /* A box's own layout ends past its bottom margin; a picture's line does
       not. Added to both, a float's margin pushed what cleared it, and the
       box holding it, down twice as far. */
    L->fl_h[k] = yy - y + (replaced && st.mb > 0 && st.mb != CSS_AUTO_OFF ? st.mb : 0);
    L->fl_side[k] = st.floated;
    L->fl_seq++;
}

/* A float met with words already on the line: the line is shortened
   beside it, the words moved along when it is on their side, and what the
   float laid out kept out of the line's own placing (a pinned group), which
   moved it along with the words and set every line of it on the baseline.
   When the words do not fit beside it, it goes below the line. Python.org's
   donate button, before its floated search bar in a right-aligned box, sat
   above the bar instead of beside it. */
static void lay_line_beside_float(lctx *L, int first) {
    ldoc *o = L->out;
    if (o->nitems > first && L->ngroups < LAY_GROUPS) {
        L->grp_first[L->ngroups] = first;
        L->grp_end[L->ngroups] = o->nitems;
        L->grp_h[L->ngroups] = 0;
        L->grp_pin[L->ngroups] = 1;
        L->ngroups++;
    }
    if (!L->fl_seq) return;
    int k = (L->fl_seq - 1) % LAY_FLOATS;
    if (L->fl_y[k] != L->line_top) return;
    int l = L->cont_left, r = L->cont_left + L->cont_width;
    lay_float_room(L, L->line_top, &l, &r);
    int used = L->pen - L->line_left;
    if (r - l < used) {
        int dy = L->line_h > 0 ? L->line_h : 1;
        for (int i = first; i < o->nitems; i++) o->items[i].y += dy;
        L->fl_y[k] += dy;
        return;
    }
    int dl = l - L->line_left;
    if (dl)
        for (int i = L->line_at; i < first; i++) o->items[i].x += dl;
    L->pen += dl;
    L->line_left = l;
    L->line_width = r - l;
}

/* Whether a child is floated, and so laid beside the line being filled. */
static int lay_floated_here(lctx *L, int child, const cstyle *parent, int cw) {
    if (L->d->nodes[child].kind != DN_ELEMENT) return 0;
    cstyle fs;
    lay_style(L, child, parent, &fs, cw);
    return fs.floated && fs.display != D_NONE && fs.position != POS_ABSOLUTE && fs.position != POS_FIXED
           && child != L->floating;
}

/* What a box with columns holds, laid out in one column, dealt into its
   columns: the column breaks where the next thing laid out begins after
   each equal share of the height, so a line is not cut, and each part is
   moved across and up to its column's top. A box running past a break is
   cut there. The box is as high as its tallest column. */
static void lay_columns(lctx *L, int first, int ncol, int colw, int gap, int top, int *y) {
    ldoc *o = L->out;
    int total = *y - top;
    if (total <= 0 || ncol < 2) return;
    int per = (total + ncol - 1) / ncol, brk[17];
    brk[0] = top;
    for (int k = 1; k < ncol; k++) {
        int target = top + k * per, best = -1;
        for (int i = first; i < o->nitems; i++) {
            const litem *it = &o->items[i];
            if (it->kind != LK_TEXT && it->kind != LK_IMAGE && it->kind != LK_FIELD && it->kind != LK_BULLET) continue;
            if (it->y >= target && (best < 0 || it->y < best)) best = it->y;
        }
        brk[k] = best < 0 ? *y : best;
        if (brk[k] < brk[k - 1]) brk[k] = brk[k - 1];
    }
    brk[ncol] = *y;
    for (int i = first; i < o->nitems; i++) {
        litem *it = &o->items[i];
        if (it->kind == 0) continue;
        int k = 0;
        while (k + 1 < ncol && it->y >= brk[k + 1]) k++;
        if (it->kind == LK_BOX && it->y + it->h > brk[k + 1]) it->h = brk[k + 1] - it->y;
        it->x += k * (colw + gap);
        it->y -= brk[k] - top;
    }
    int tallest = 0;
    for (int k = 0; k < ncol; k++) if (brk[k + 1] - brk[k] > tallest) tallest = brk[k + 1] - brk[k];
    *y = top + tallest;
}

/* Below every float on the side a box clears, within its width. */
static int lay_cleared(const lctx *L, int y, int clear, int x, int w) {
    int first = lay_fl_first(L);
    for (int s = first; s < L->fl_seq; s++) {
        int k = s % LAY_FLOATS;
        if (!(clear & L->fl_side[k])) continue;
        if (L->fl_x[k] + L->fl_w[k] <= x || L->fl_x[k] >= x + w) continue;
        int b = L->fl_y[k] + L->fl_h[k];
        if (b > y) y = b;
    }
    return y;
}

/* A box that is a formatting context of its own -- overflow other than
   visible, flow-root, a flex box, a grid or a table -- does not run under a
   float as an ordinary block does (only its lines moving aside): it is laid
   out in the room beside the floats, and below them when that room is
   narrower than it needs. The media object, a picture floated left with its
   words in an overflow: hidden box, had the box's background and border
   drawn under the picture. Only the room at its top is looked at. */
static void lay_beside_floats(lctx *L, const cstyle *st, int *x, int *avail, int *y) {
    if (!L->fl_seq || st->floated || st->position == POS_ABSOLUTE || st->position == POS_FIXED) return;
    if (!(st->clip || st->flow_root || st->display == D_FLEX || st->display == D_GRID || st->display == D_TABLE))
        return;
    int need = 48;
    if (st->width >= 0) {
        need = st->width + (st->border_box ? 0 : st->pl + st->pr + st->bl + st->br);
        if (st->ml > 0 && st->ml != CSS_AUTO_OFF) need += st->ml;
        if (st->mr > 0 && st->mr != CSS_AUTO_OFF) need += st->mr;
    }
    for (int tries = 0; tries < 16; tries++) {
        int l = *x, r = *x + *avail;
        lay_float_room(L, *y, &l, &r);
        if (l == *x && r == *x + *avail) return;
        if (r - l >= need) {
            *x = l;
            *avail = r - l;
            return;
        }
        int nb = lay_float_next(L, *y, *x, *x + *avail);
        if (nb < 0) return;
        *y = nb;
    }
}

/* Inline content, which is everything between two blocks. Walked with an
   explicit style stack rather than by recursion, because an inline run can
   be nested as deep as the page is and this is the hot path. */
/* The left of an inline box: its margin, border and padding, walked past
   before any of its words are laid down. The background's slot is taken
   here and filled in when the box closes, so that it lands in the display
   list behind what is written on top of it. */
/* A box's background picture kept for the browser to draw: the address out
   of url("..."), and how it is placed. -1 when there is none or no room. */
/* A radial prelude may specify a shape, a size keyword or explicit
   radii, then an optional centre. Resolve percentages at paint time. */
static int lay_radial(lbg *b, const char *arg, const cstyle *st, int root_px) {
    int start[8], len[8], n = css_parts(arg, w_len(arg), start, len, 8);
    char tok[8][48];
    int nr = 0;
    b->centre = (cposition){50, 50, 1, 1};
    b->circle = b->closest = b->side = b->explicit_size = 0;
    for (int i = 0; i < n; i++) {
        if (len[i] >= 48) return 0;
        memcpy(tok[i], arg+start[i], len[i]);
        tok[i][len[i]] = 0;
    }
    for (int i = 0; i < n; i++) {
        const char *t = tok[i];
        if (w_same_fold(t, "at")) {
            if (i+1 >= n || n-i > 3) return 0;
            b->centre = css_position(tok+i+1, n-i-1, st, root_px);
            break;
        }
        if (w_same_fold(t, "circle")) b->circle = 1;
        else if (w_same_fold(t, "ellipse")) b->circle = 0;
        else if (w_same_fold(t, "closest-side") || w_same_fold(t, "farthest-side") ||
                 w_same_fold(t, "closest-corner") || w_same_fold(t, "farthest-corner")) {
            b->closest = w_starts_fold(t, "closest");
            b->side = w_same_fold(t, "closest-side") || w_same_fold(t, "farthest-side");
        } else if (nr < 2 && ((*t >= '0' && *t <= '9') || *t == '.')) {
            short v;
            unsigned char pct;
            if (!css_bg_one_pos(t, st->font_px, root_px, &v, &pct) || v < 0) return 0;
            if (!nr) b->radii = (cposition){v, v, pct, pct};
            else { b->radii.y = v; b->radii.yp = pct; }
            nr++;
        } else return 0;
    }
    if (nr) { b->explicit_size = 1; b->circle = nr == 1; }
    return n != 0;
}

static inline void lay_gradient(lbg *b, const char *g, const cstyle *st, int root_px) {
    b->nstops = 0;
    b->angle = 180;
    b->radial = w_starts_fold(g, "radial-gradient(");
    int webkit = w_starts_fold(g, "-webkit-");
    while (*g && *g != '(') g++;
    if (!*g) return;
    g++;
    /* The arguments, split at the commas not inside a colour's own. */
    char arg[LAY_STOPS + 2][64];
    int na = 0, depth = 0, k = 0;
    for (; *g && na < LAY_STOPS + 2; g++) {
        if (*g == '(') depth++;
        else if (*g == ')') { if (!depth) break; depth--; }
        if (*g == ',' && !depth) { arg[na][k] = 0; na++; k = 0; continue; }
        if (k < 63) arg[na][k++] = *g;
    }
    if (k && na < LAY_STOPS + 2) { arg[na][k] = 0; na++; }
    if (na < 2) return;
    int first = 0;
    const char *a0 = arg[0];
    while (*a0 == ' ') a0++;
    if (b->radial) {
        first = lay_radial(b, a0, st, root_px);
    } else if (w_starts_fold(a0, "to ")) {
        int up = 0, down = 0, left = 0, right = 0;
        for (const char *q = a0 + 3; *q; q++) {
            if (w_starts_fold(q, "top")) up = 1;
            if (w_starts_fold(q, "bottom")) down = 1;
            if (w_starts_fold(q, "left")) left = 1;
            if (w_starts_fold(q, "right")) right = 1;
        }
        int x = right - left, y = down - up;
        b->angle = (short)(x == 0 ? (y < 0 ? 0 : 180)
                         : y == 0 ? (x > 0 ? 90 : 270)
                         : x > 0 ? (y < 0 ? 45 : 135) : (y < 0 ? 315 : 225));
        first = 1;
    } else if ((*a0 >= '0' && *a0 <= '9') || *a0 == '-' || *a0 == '+' || *a0 == '.') {
        float v;
        if (!css_component(&a0, &v)) return;
        b->angle = (short)((int)(css_degrees(v, a0)+0.5f) % 360);
        first = 1;
    } else if (webkit && (w_starts_fold(a0, "top") || w_starts_fold(a0, "left")
                          || w_starts_fold(a0, "bottom") || w_starts_fold(a0, "right"))) {
        /* The old prefixed form names where it starts, not where it goes. */
        b->angle = (short)(w_starts_fold(a0, "top") ? 180 : w_starts_fold(a0, "left") ? 90
                         : w_starts_fold(a0, "bottom") ? 0 : 270);
        first = 1;
    }
    int n = 0, placed[LAY_STOPS];
    for (int i = first; i < na && n < LAY_STOPS; i++) {
        char *t = arg[i];
        while (*t == ' ') t++;
        /* the colour, then a place if one is written */
        char col[48];
        int c = 0, d2 = 0;
        while (t[c] && c < 47 && (d2 || t[c] != ' ')) {
            if (t[c] == '(') d2++;
            else if (t[c] == ')') d2--;
            col[c] = t[c];
            c++;
        }
        col[c] = 0;
        u32 rgb;
        if (!css_color_at(col, &rgb, st->color, 0, st->dark)) continue;
        b->stop_c[n] = css_last_raw;
        b->stop_a[n] = (unsigned char)css_last_alpha;
        placed[n] = 0;
        const char *p = t + c;
        while (*p == ' ') p++;
        if (*p) {
            clen P = css_len(p);
            if (P.unit == U_PCT) {
                int pc = P.v / 100;
                b->stop_p[n] = (unsigned char)(pc < 0 ? 0 : pc > 100 ? 100 : pc);
                placed[n] = 1;
                /* Two positions on one colour define a solid band. */
                while (*p && !css_space(*p)) p++;
                while (css_space(*p)) p++;
                if (*p && n+1 < LAY_STOPS) {
                    clen second = css_len(p);
                    if (second.unit == U_PCT) {
                        pc = second.v / 100;
                        b->stop_p[n+1] = (unsigned char)(pc < 0 ? 0 : pc > 100 ? 100 : pc);
                        b->stop_a[n+1] = b->stop_a[n];
                        b->stop_c[n+1] = b->stop_c[n];
                        placed[++n] = 1;
                    }
                }
            }
        }
        n++;
    }
    if (n < 2) return;
    /* Unplaced stops: the first at the start, the last at the end, the rest
       spread evenly between the placed ones round them. */
    if (!placed[0]) { b->stop_p[0] = 0; placed[0] = 1; }
    if (!placed[n - 1]) { b->stop_p[n - 1] = 100; placed[n - 1] = 1; }
    for (int i = 1; i < n; i++) {
        if (placed[i]) {
            if (b->stop_p[i] < b->stop_p[i - 1]) b->stop_p[i] = b->stop_p[i - 1];
            continue;
        }
        int j = i;
        while (!placed[j]) j++;
        int from = b->stop_p[i - 1], to = b->stop_p[j];
        if (to < from) to = from;
        for (int m = i; m < j; m++)
            b->stop_p[m] = (unsigned char)(from + (to - from) * (m - i + 1) / (j - i + 1));
        i = j - 1;
    }
    b->nstops = (unsigned char)n;
}

static inline int lay_bg(lctx *L, const cstyle *st) {
    if ((!st->bg_img && !st->bg_grad) || L->out->nbgs >= LAY_BGS) return -1;
    int at = -1;
    if (st->bg_img) {
        const char *u = st->bg_img + 4;              /* past url( */
        while (*u == ' ') u++;
        char q = 0;
        if (*u == '"' || *u == '\'') q = *u++;
        int n = 0;
        while (u[n] && (q ? u[n] != q : (u[n] != ')' && u[n] != ' '))) n++;
        if (n > 0) at = lay_put(L, u, n);
    }
    lbg *b = &L->out->bgs[L->out->nbgs];
    /* Keep adjacent layers in CSS order, front first. Each one uses
       the ordinary page budget. Skip an unrecognised gradient without
       discarding the picture or the colour underneath. */
    int layers = 0;
    b->nstops = 0;
    b->under = 0;
    const char *g = st->bg_mask ? 0 : st->bg_grad;
    for (int i=0; g && i<4 && L->out->nbgs+layers<LAY_BGS; i++, g=css_grad_in(g+1)) {
        lbg *layer = b+layers;
        lay_gradient(layer,g,st,L->root_px);
        if (!layer->nstops) continue;
        layer->under = st->bg_img && g > st->bg_img;
        layer->url = -1;
        layer->extra = 0;
        layers++;
    }
    if (at < 0 && !layers) return -1;
    b->extra = layers ? layers-1 : 0;
    b->url = at;
    b->mask = st->bg_mask;
    b->fit = st->bg_fit;
    b->dx = st->bg_dx; b->dy = st->bg_dy;
    b->rep = st->bg_rep;
    b->sw = st->bg_sw; b->swp = st->bg_swp;
    b->sh = st->bg_sh; b->shp = st->bg_shp;
    b->px = st->bg_px; b->ppx = st->bg_ppx;
    b->py = st->bg_py; b->ppy = st->bg_ppy;
    int first = L->out->nbgs;
    L->out->nbgs += 1+b->extra;
    return first;
}

/* Keep a box's alpha mask separate from its colour layers, including
   when a gradient is both the background and the mask. */
static inline void lay_box_layers(lctx *L,litem *bg,const cstyle *st) {
    bg->bgi=(short)lay_bg(L,st);
    bg->backdrop=st->masked ? 0 : st->backdrop;
    bg->mask_layer=0;
    if (!st->mask_grad || L->out->nbgs>=LAY_BGS) return;
    lbg *g=&L->out->bgs[L->out->nbgs];
    memset(g,0,sizeof(*g));
    g->url=-1;
    lay_gradient(g,st->mask_grad,st,L->root_px);
    if (!g->nstops) return;
    bg->mask_layer=++L->out->nbgs;
    bg->backdrop=st->backdrop;
}

/* A link: its address kept, and everything laid out inside it until it is
   left carries it. */
static inline void lay_link_open(lctx *L, int at) {
    const char *href = dom_attr(L->d, at, "href");
    if (href && *href && L->out->nlinks < LAY_LINKS) {
        L->out->links[L->out->nlinks].node = at;
        L->out->links[L->out->nlinks].href = lay_put(L, href, w_len(href));
        L->cur_link = L->out->nlinks++;
    }
}

static inline void lay_inline_open(lctx *L, int node, const cstyle *st,
                                   int *x0, int *top, int *slot) {
    *x0 = L->pen;
    *top = L->line_top;
    *slot = -1;

    if (st->backdrop || st->has_bg || st->bg_img || st->bg_grad || (st->shadow.rgba >> 24) || st->bt || st->br || st->bb || st->bl) {
        litem *bg = lay_item(L);
        if (bg) {
            *slot = L->out->nitems - 1;
            bg->kind = LK_BOX;
            bg->node = node;
            bg->link = L->cur_link;
            bg->w = 0;
            bg->h = 0;
        }
    }
    L->pen += (st->ml > 0 ? st->ml : 0) + st->bl + st->pl;
}

/* And the right of it. */
static inline void lay_inline_close(lctx *L, const cstyle *st, int x0,
                                    int top, int slot) {
    L->pen += st->pr + st->br + (st->mr > 0 ? st->mr : 0);

    if (slot < 0) return;
    litem *bg = &L->out->items[slot];
    if (top != L->line_top) return;          /* it wrapped: draw nothing */

    bg->x = x0 + (st->ml > 0 ? st->ml : 0);
    bg->y = top;
    bg->w = L->pen - bg->x - (st->mr > 0 ? st->mr : 0);
    bg->h = L->line_h > 0 ? L->line_h : st->font_px;
    if (bg->w < 0) bg->w = 0;
    lay_box_layers(L,bg,st);
    bg->bg = st->background;
    bg->has_bg = st->has_bg && (!st->masked || st->bg_mask || bg->mask_layer);
    bg->shadow = st->shadow;
    if (st->has_bg && st->bg_a < 255) {
        bg->bg = st->bg_raw;
        bg->bgt = (unsigned char)(255 - st->bg_a);
    }
    bg->border = st->border_color;
    bg->bt = (unsigned char)(st->bt > 255 ? 255 : st->bt);
    bg->br = (unsigned char)(st->br > 255 ? 255 : st->br);
    bg->bb = (unsigned char)(st->bb > 255 ? 255 : st->bb);
    bg->bl = (unsigned char)(st->bl > 255 ? 255 : st->bl);
    bg->radius = (unsigned char)(st->radius > 40 ? 40 : st->radius);
}

/* --- the edges of an inline box -------------------------------------------
 *
 * An inline element has a left and a right: padding, a border and a margin,
 * and a background behind the words. None of it was applied, which is why
 * two links written one after another with no space between them in the
 * markup came out as one word -- on a real page the space between them is
 * padding and nothing else, and a page whose navigation reads
 * "GmailImages" is not a page anybody can use.
 *
 * The top and the bottom are deliberately not applied. Padding above and
 * below an inline box does not move the line it is on, it overflows it, and
 * a layout that pushed the line down instead would space every paragraph
 * containing a styled word differently from one without.
 *
 * A box that started on one line and ended on another is drawn as nothing.
 * Splitting it into a piece per line is what a browser does; drawing one
 * rectangle from where it started to where it ended would be a band across
 * everything in between, which is worse than the gap.
 */
/* Where the walk goes after skipping everything under `at`: the next thing
   after it in the document, but never past the end of the run. `at` can be
   the run itself -- a form field or a hidden element laid out on its own --
   and when it was the last thing in its parent, climbing to find what came
   next went up out of the run and on into the rest of the document, which
   was then laid out twice: once flowed on to the line after the field, and
   again where it belonged. Every search form ending in a button did it. */
/* A drawing's proportions, from its viewBox: its width and height in
   hundredths, or nothing when it has none. */
static inline void lay_viewbox(const ddoc *d, int el, int *vw, int *vh) {
    *vw = *vh = 0;
    const char *v = dom_attr_fold(d, el, "viewBox");
    if (!v) return;
    int n[4] = { 0, 0, 0, 0 }, k = 0;
    while (*v && k < 4) {
        while (*v == ' ' || *v == ',' || *v == '\t' || *v == '\n' || *v == '\r') v++;
        int neg = *v == '-';
        if (neg) v++;
        int ip = 0, fp = 0, fd = 0, any = 0;
        while (*v >= '0' && *v <= '9') { if (ip < 1000000) ip = ip * 10 + (*v - '0'); v++; any = 1; }
        if (*v == '.') {
            v++;
            while (*v >= '0' && *v <= '9') { if (fd < 2) { fp = fp * 10 + (*v - '0'); fd++; } v++; any = 1; }
        }
        if (!any) break;
        while (fd < 2) { fp *= 10; fd++; }
        n[k++] = (neg ? -1 : 1) * (ip * 100 + fp);
    }
    if (k == 4 && n[2] > 0 && n[3] > 0) { *vw = n[2]; *vh = n[3]; }
}

static void lay_video(lctx *L, int at, const cstyle *st, int *y);

/* An SVG written into the page: a picture, which the browser draws from the
 * page's own tree at the size given here (svg.h, svg_render_tree). That is
 * the width and height the page's rules or its attributes give it; either
 * one alone and its viewBox's proportions make the other; neither, and it is
 * as wide as the line, which is what other browsers do. Kept to the line,
 * like a picture. Its children are shapes, not the page's, and are never
 * laid out. Carried with it: the backdrop behind it, since the drawing is
 * made opaque on that, and its colour, which is what currentColor means.
 * Laid out as boxes instead, an icon's shapes each took a line and a logo
 * took the whole width of its header, and a row that held one wrapped. */
static void lay_drawing(lctx *L, int at, const cstyle *st, int *y) {
    const ddoc *d = L->d;
    int vw, vh;
    lay_viewbox(d, at, &vw, &vh);
    int w = st->width, h = st->height;
    /* Measured for how wide it wants to be -- a flex item, an inline-block,
       a float -- a percentage cannot be resolved and is auto, and a drawing
       with no size at all is 300 pixels wide, the size every browser gives
       a picture that has none. Laid out in a block, it fills the line. */
    if (L->measuring && st->width_pct) w = -1;
    /* An SVG with two automatic CSS dimensions can still supply its
       intrinsic size. A percentage is relative to the containing box. */
    if (w < 0 && h < 0 && !st->width_pct) {
        const char *aw = dom_attr(d,at,"width"), *ah = dom_attr(d,at,"height");
        if (aw && ah) {
            int iw = css_px(css_len(aw),st->font_px,L->root_px,-1);
            int ih = css_px(css_len(ah),st->font_px,L->root_px,-1);
            if (iw > 0 && ih > 0 && iw <= 4000 && ih <= 4000) { w = iw; h = ih; }
        }
    }
    if (w < 0 && h < 0) {
        w = L->measuring ? 300 : L->line_width;
        h = vw > 0 ? (int)((long long)w * vh / vw) : 150;
    } else if (w < 0) {
        w = vw > 0 ? (int)((long long)h * vw / vh) : 300;
    } else if (h < 0) {
        h = vw > 0 ? (int)((long long)w * vh / vw) : 150;
    }
    if (st->max_width >= 0 && w > st->max_width) {
        if (st->height < 0) h = (int)((long long)h * st->max_width / w);
        w = st->max_width;
    }
    if (st->max_height >= 0 && h > st->max_height) {
        if (st->width < 0) w = (int)((long long)w * st->max_height / h);
        h = st->max_height;
    }
    if (w > L->line_width && L->line_width > 0) {
        h = (int)((long long)h * L->line_width / w);
        w = L->line_width;
    }
    if (w < 1 || h < 1) return;                /* a sprite sheet, or nothing */
    int ml = st->ml == CSS_AUTO_OFF ? 0 : st->ml;
    int mr = st->mr == CSS_AUTO_OFF ? 0 : st->mr;

    if (L->pen + ml + w > L->line_left + L->line_width && L->pen > L->line_left) {
        int left = L->cont_left, width = L->cont_width, al = L->align;
        lay_line_end(L, y);
        lay_line_start(L, *y, left, width, al);
    }
    L->pen += ml;
    litem *it = (st->visible || lay_show_hidden) ? lay_item(L) : 0;
    if (it) {
        it->kind = LK_IMAGE;
        it->x = L->pen;
        it->y = L->line_top;
        it->w = w;
        it->h = h;
        it->node = at;
        it->at = -1;
        it->link = L->cur_link;
        it->color = css_ink(st);
        it->bg = st->background;
    }
    L->pen += w + mr;
    lay_line_fit(L, h, 100);
    L->line_started = 1;
    L->pending_space = 0;
}

/* A <video>: a picture the size the page's rules or its attributes give it,
 * either one alone and the picture's proportions make the other, and with
 * neither the size of the picture -- known once its first frame is (the
 * browser hands it in with the other pictures' sizes) and 300 by 150, every
 * browser's default, before that. Kept to the line like a picture. Its
 * frames are drawn in the box as object-fit says, contain unless the page
 * says otherwise (the browser's own rules). */
static void lay_video(lctx *L, int at, const cstyle *st, int *y) {
    int frame = L->d->nodes[at].tag == T_IFRAME;
    int embedded=frame && (dom_attr(L->d,at,"srcdoc") || (lay_frame_available && lay_frame_available(at)));
    if (frame && !embedded && !lay_frame_player(L->d, at)) return;
    const limage *pic = lay_image_of(L, at);
    int iw = pic && pic->w > 0 ? pic->w : 300, ih = pic && pic->h > 0 ? pic->h : 150;
    if (L->d->nodes[at].tag == T_CANVAS) {
        /* A canvas is as big as its bitmap, which its width and height
           attributes make, unless the page's rules say otherwise. */
        iw = lay_attr_len(dom_attr(L->d, at, "width"), 0);
        ih = lay_attr_len(dom_attr(L->d, at, "height"), 0);
        if (!dom_attr(L->d, at, "width") || iw < 0) iw = 300;
        if (!dom_attr(L->d, at, "height") || ih < 0) ih = 150;
        if (iw < 1 || ih < 1) return;
    }
    int w = st->width, h = st->height;
    if (L->measuring && st->width_pct) w = -1;
    /* The preferred ratio sizes the box, not the bitmap drawn into it. */
    int rw = iw, rh = ih;
    if (embedded && !st->ratio_w) {
        if (w<0) w=300;
        if (h<0) h=150;
    }
    if (st->ratio_w > 0 && st->ratio_h > 0) {
        rw = st->ratio_w;
        rh = st->ratio_h;
    }
    if (w < 0 && h < 0) w = iw;
    if (w < 0) w = (int)((long long)h * rw / rh);
    else if (h < 0) h = (int)((long long)w * rh / rw);
    if (embedded) {
        /* An iframe is a viewport, not a scalable picture. A narrower
           column reflows its contents without shortening the document.
           Only an explicit aspect-ratio can link the two axes. */
        int ratio=st->ratio_w>0 && st->ratio_h>0;
        if (ratio && st->width<0 && st->height>=0) {
            if (st->max_height>=0 && h>st->max_height) h=st->max_height;
            if (h<st->min_height) h=st->min_height;
            w=(int)((long long)h*rw/rh);
        }
        if (st->max_width>=0 && w>st->max_width && !(L->measuring && st->width_pct))
            w=st->max_width;
        if (w<st->min_width) w=st->min_width;
        if (L->line_width>0 && w>L->line_width) w=L->line_width;
        if (ratio && st->height<0) h=(int)((long long)w*rh/rw);
        if (st->max_height>=0 && h>st->max_height) h=st->max_height;
        if (h<st->min_height) h=st->min_height;
    } else {
        if (st->max_width >= 0 && w > st->max_width && !(L->measuring && st->width_pct)) {
            if (st->height < 0) h = (int)((long long)h * st->max_width / (w > 0 ? w : 1));
            w = st->max_width;
        }
        if (st->max_height >= 0 && h > st->max_height) {
            if (st->width < 0) w = (int)((long long)w * st->max_height / h);
            h = st->max_height;
        }
        if (w > L->line_width && L->line_width > 0) {
            h = (int)((long long)h * L->line_width / w);
            w = L->line_width;
        }
    }
    if (w < 1 || h < 1) return;
    int ml = st->ml == CSS_AUTO_OFF ? 0 : st->ml;
    int mr = st->mr == CSS_AUTO_OFF ? 0 : st->mr;
    if (L->pen + ml + w > L->line_left + L->line_width && L->pen > L->line_left) {
        int left = L->cont_left, width = L->cont_width, al = L->align;
        lay_line_end(L, y);
        lay_line_start(L, *y, left, width, al);
    }
    L->pen += ml;
    litem *it = (st->visible || lay_show_hidden) ? lay_item(L) : 0;
    if (it) {
        it->kind = LK_IMAGE;
        it->x = L->pen;
        it->y = L->line_top;
        it->w = w;
        it->h = h;
        it->node = at;
        it->at = -1;
        it->link = L->cur_link;
        if (frame && !embedded && L->out->nlinks < LAY_LINKS) {
            /* The whole box opens the player, the frame its own anchor. */
            const char *src = dom_attr(L->d, at, "src");
            L->out->links[L->out->nlinks].node = at;
            L->out->links[L->out->nlinks].href = lay_put(L, src, w_len(src));
            it->link = L->out->nlinks++;
        }
        it->image_blur = st->image_blur; it->ofit = st->obj_fit; it->obj_pos = st->obj_pos;
        it->radius = (unsigned char)(st->radius > 255 ? 255 : st->radius < 0 ? 0 : st->radius);
        it->color = css_ink(st);
        it->bg = st->background;
    }
    L->pen += w + mr;
    lay_line_fit(L, h, 100);
    L->line_started = 1;
    L->pending_space = 0;
}

static inline int lay_past(const ddoc *d, int at, int node) {
    for (int s = at; s >= 0 && s != node; s = d->nodes[s].parent)
        if (d->nodes[s].next >= 0) return d->nodes[s].next;
    return -1;
}

/* An inline box with position: relative is drawn moved by its offsets, its
   words and background together, with nothing round it moving: Python.org's
   donate button is top: 33px, and sat at the top of its bar. Its lines are
   not placed until they end, so the move is noted here and made when the
   block holding it is done (lay_rel_apply). */
static void lay_rel_open(lctx *L, int node, const cstyle *st) {
    int dx = st->left != CSS_AUTO_OFF ? st->left : st->right_off != CSS_AUTO_OFF ? -st->right_off : 0;
    int dy = st->top != CSS_AUTO_OFF ? st->top : st->bottom != CSS_AUTO_OFF ? -st->bottom : 0;
    if ((!dx && !dy) || L->nrel >= LAY_RELS) return;
    int r = L->nrel++;
    L->rel_node[r] = node;
    L->rel_first[r] = L->out->nitems;
    L->rel_end[r] = -1;
    L->rel_dx[r] = dx;
    L->rel_dy[r] = dy;
}

static void lay_rel_close(lctx *L, int node) {
    for (int r = L->nrel - 1; r >= 0; r--)
        if (L->rel_node[r] == node && L->rel_end[r] < 0) { L->rel_end[r] = L->out->nitems; return; }
}

static void lay_rel_apply(lctx *L, int from) {
    for (int r = from; r < L->nrel; r++) {
        int end = L->rel_end[r] < 0 ? L->out->nitems : L->rel_end[r];
        for (int i = L->rel_first[r]; i < end && i < L->out->nitems; i++) {
            L->out->items[i].x += L->rel_dx[r];
            L->out->items[i].y += L->rel_dy[r];
        }
    }
    L->nrel = from;
}

static inline void lay_inline(lctx *L, int node, const cstyle *parent, int *y) {
    const ddoc *d = L->d;
    cstyle stack[LAY_DEPTH];
    int stack_node[LAY_DEPTH];
    int stack_link[LAY_DEPTH];     /* the link in force outside each */
    int entry_link = L->cur_link;
    int stack_x[LAY_DEPTH];        /* where the box began */
    int stack_top[LAY_DEPTH];      /* and on which line */
    int stack_slot[LAY_DEPTH];     /* its background, taken now, filled later */
    int sp = 0;
    lay_cs(&stack[0], parent);
    stack_node[0] = -1;
    stack_x[0] = 0;
    stack_top[0] = 0;
    stack_slot[0] = -1;

    /* One subtree, in document order, popping styles on the way back up. */
    int at = node;
    while (at >= 0) {
        while (sp > 0 && stack_node[sp] >= 0) {
            /* Pop any style whose element we have left. */
            int owner = stack_node[sp];
            int still_inside = 0;
            for (int p = at; p >= 0; p = d->nodes[p].parent)
                if (p == owner) { still_inside = 1; break; }
            if (still_inside) break;
            L->cur_link = stack_link[sp];
            lay_inline_close(L, &stack[sp], stack_x[sp], stack_top[sp],
                             stack_slot[sp]);
            if (stack[sp].position == POS_RELATIVE) lay_rel_close(L, owner);
            sp--;
        }

        const dnode *n = &d->nodes[at];
        if (n->kind == DN_TEXT && dom_passed_space(d, at)) {
            at = lay_past(d, at, node);
            continue;
        }
        if (n->kind == DN_TEXT) {
            /* Words belong to the element they are in: a click on them is a
               click on it, and it is what is under the pointer for :hover.
               They had no element, so a handler on a <div> round some words
               was never reached by clicking the words. */
            L->word_node = n->parent;
            if ((stack[sp].visible || lay_show_hidden) && n->text >= 0)
                lay_text_run(L, d->arena + n->text, &stack[sp], y, n->text);
        } else {
            cstyle st;
            lay_style(L, at, &stack[sp], &st, L->line_width);
            if (st.display == D_NONE || lay_unseen(&st)) {
                /* Skip the subtree entirely. */
                at = lay_past(d, at, node);
                continue;
            }
            if (st.floated && at != L->floating && st.position != POS_ABSOLUTE
                && st.position != POS_FIXED) {
                /* To the side, from the line it came in on; a line with nothing
                   on it yet is started again beside it. */
                int fl_first = L->out->nitems;
                L->float_pen = L->measuring && L->line_n > 0 ? L->pen : 0;
                lay_float(L, at, &stack[sp], L->cont_left, L->cont_width, L->line_top);
                L->float_pen = 0;
                if (L->line_n == 0)
                    lay_line_start(L, L->line_top, L->cont_left, L->cont_width, L->align);
                else
                    lay_line_beside_float(L, fl_first);
                at = lay_past(d, at, node);
                continue;
            }
            int blockish = st.display == D_BLOCK || st.display == D_FLEX
                        || st.display == D_LIST_ITEM || st.display == D_TABLE
                        || st.display == D_TABLE_ROW || st.display == D_TABLE_GROUP
                        || st.display == D_GRID;
            if (n->tag == T_IMG && at != node && (st.position == POS_ABSOLUTE || st.position == POS_FIXED)) {
                lay_inline_piece(L, at, &stack[sp], 1, y);
                at = lay_past(d, at, node);
                continue;
            }
            if (n->tag != T_BR && n->tag != T_IMG
                && (lay_control_kind(d, at) == CTL_NONE || lay_button_box(d, at))) {
                if ((st.position == POS_ABSOLUTE || st.position == POS_FIXED)
                    && ((n->tag != T_SVG && !lay_painted(n->tag)) || at != node)) {
                    lay_inline_piece(L, at, &stack[sp], 1, y);
                    at = lay_past(d, at, node);
                    continue;
                }
                if (n->tag == T_SVG) {
                    /* A drawing is a picture whatever its display says. */
                    lay_drawing(L, at, &st, y);
                    at = lay_past(d, at, node);
                    continue;
                }
                if (lay_painted(n->tag)) {
                    /* So is a video or a canvas, and what is inside one is
                       for browsers that cannot play or draw it. */
                    lay_video(L, at, &st, y);
                    at = lay_past(d, at, node);
                    continue;
                }
                if (blockish && at != node) {
                    /* A block inside something inline -- a card that is a
                       link round a div, a div inside a span -- ends the line,
                       takes the whole width as a block does, and the words
                       after it start a line of their own. It was run into
                       the text instead, so a card's heading, its picture and
                       its summary came out as one sentence. */
                    int left = L->cont_left, width = L->cont_width, al = L->align;
                    lay_line_end(L, y);
                    lay_block(L, at, &stack[sp], left, width, y);
                    lay_line_start(L, *y, left, width, al);
                    at = lay_past(d, at, node);
                    continue;
                }
                if (st.display == D_INLINE_BLOCK || st.display == D_INLINE_FLEX
                    || st.display == D_TABLE_CELL) {
                    lay_inline_piece(L, at, &stack[sp], 0, y);
                    at = lay_past(d, at, node);
                    continue;
                }
            }
            if (n->tag == T_BR) {
                int left = L->cont_left, width = L->cont_width, al = L->align;
                lay_line_fit(L, st.font_px, st.line_h);
                lay_line_end(L, y);
                /* <br clear="all">, the old way of going on below a picture. */
                const char *cl = dom_attr(d, at, "clear");
                if (cl) {
                    int side = lay_same_fold(cl, "left") ? 1 : lay_same_fold(cl, "right") ? 2
                             : lay_same_fold(cl, "none") ? 0 : 3;
                    if (side) *y = lay_cleared(L, *y, side, left, width);
                }
                lay_line_start(L, *y, left, width, al);
            } else if (n->tag == T_IMG) {
                const limage *pic = lay_image_of(L, at);

                if (pic && pic->w > 0 && pic->h > 0) {
                    /* What the page asked for beats what the file is, and
                       what there is room for beats both: a picture wider
                       than the column would push everything else off it. */
                    int iw = pic->w, ih = pic->h;
                    const char *aw = dom_attr(d, at, "width");
                    const char *ah = dom_attr(d, at, "height");
                    int want_w = aw ? lay_number(aw) : 0;
                    int want_h = ah ? lay_number(ah) : 0;

                    if (want_w > 0 && want_h > 0) { iw = want_w; ih = want_h; }
                    else if (want_w > 0) { ih = ih * want_w / iw; iw = want_w; }
                    else if (want_h > 0) { iw = iw * want_h / ih; ih = want_h; }

                    /* And the page's rules beat the attributes: nearly every
                       site sizes its pictures in its sheet -- width: 100% of
                       the card, a height and the other side from the
                       picture's proportions -- and drawn at the size of the
                       file instead, a card's picture ran over the next card.
                       The proportions are the attributes' when both are
                       given, as other browsers take them, else the file's.
                       A percentage cannot be resolved while the picture is
                       measured for how wide it wants to be, and is left out
                       there. */
                    int rw = iw, rh = ih;
                    int cw_ = (L->measuring && st.width_pct) ? -1 : st.width;
                    int ch_ = st.height;
                    if (st.ratio_w > 0 && st.ratio_h > 0) {
                        rw = st.ratio_w;
                        rh = st.ratio_h;
                        if (cw_ < 0 && ch_ < 0) cw_ = iw;
                    }
                    if (cw_ > 0 && ch_ > 0) { iw = cw_; ih = ch_; }
                    else if (cw_ > 0) { ih = (int)((long long)rh * cw_ / (rw > 0 ? rw : 1)); iw = cw_; }
                    else if (ch_ > 0) { iw = (int)((long long)rw * ch_ / (rh > 0 ? rh : 1)); ih = ch_; }
                    if (st.max_width >= 0 && iw > st.max_width && !(L->measuring && st.width_pct)) {
                        if (ch_ < 0) ih = (int)((long long)ih * st.max_width / (iw > 0 ? iw : 1));
                        iw = st.max_width;
                    }
                    if (st.max_height >= 0 && ih > st.max_height) {
                        if (cw_ < 0) iw = (int)((long long)iw * st.max_height / ih);
                        ih = st.max_height;
                    }

                    /* A positioned one is as big as it says, however wide the
                       line it would have been on: Apple's hero picture is a
                       height and its width from its shape, wider than the
                       window and centred by a translate. */
                    if (iw > L->line_width && iw > 0
                        && st.position != POS_ABSOLUTE && st.position != POS_FIXED) {
                        ih = (int)((long long)ih * L->line_width / iw);
                        iw = L->line_width;
                    }
                    if (ih < 1) ih = 1;
                    if (iw < 1) iw = 1;

                    /* It sits on the line like a very tall word, so text
                       beside it flows the way text beside a picture does. */
                    if (L->pen + iw > L->line_left + L->line_width
                        && L->pen > L->line_left) {
                        int left = L->cont_left, width = L->cont_width;
                        int al = L->align;
                        lay_line_end(L, y);
                        lay_line_start(L, *y, left, width, al);
                    }

                    litem *it = (st.visible || lay_show_hidden) ? lay_item(L) : 0;
                    if (!it) {
                        L->pen += iw;
                        lay_line_fit(L, ih, 100);
                    }
                    if (it) {
                        it->kind = LK_IMAGE;
                        it->x = L->pen;
                        it->y = L->line_top;
                        it->w = iw;
                        it->h = ih;
                        it->node = at;
                        it->at = -1;
                        it->link = L->cur_link;
                        /* How it fills a box of another shape, and its
                           corners: the browser draws both. */
                        /* A replaced image has no separate block paint
                           record. Its own background still shows through
                           transparency and the gaps left by object-fit. */
                        if (st.has_bg && !st.masked) {
                            it->has_bg=1;
                            it->bg=st.bg_a<255 ? st.bg_raw : st.background;
                            it->bgt=255-st.bg_a;
                        }
                        if (!st.masked && (st.bg_grad || st.bg_img)) it->bgi=(short)lay_bg(L,&st);
                        it->image_blur = st.image_blur; it->ofit = st.obj_fit; it->obj_pos = st.obj_pos;
                        it->radius = (unsigned char)(st.radius > 255 ? 255 : st.radius < 0 ? 0 : st.radius);
                        L->pen += iw;
                        /* A hundred per cent of its own height. The second
                           argument is a percentage of the first, so passing
                           the height twice asked for a line of ih*ih/100 --
                           right only for a picture a hundred pixels tall,
                           and too short for every smaller one, which is
                           what put the next line through the bottom of it. */
                        lay_line_fit(L, ih, 100);
                        L->line_started = 1;
                        L->pending_space = 0;
                    }
                } else {
                    /* Nothing arrived. A picture whose size the page gave
                       keeps that room, as an empty frame: its alt text poured
                       into a column the width of a thumbnail was a stack of
                       single words down the page. One whose size is not known
                       is the words it came with, which is what alt text is
                       for and a great deal more use than a gap. */
                    const char *aw = dom_attr(d, at, "width");
                    const char *ah = dom_attr(d, at, "height");
                    int fw = st.width >= 0 ? st.width : aw ? lay_number(aw) : 0;
                    int fh = st.height >= 0 ? st.height : ah ? lay_number(ah) : 0;
                    if (st.ratio_w > 0 && st.ratio_h > 0) {
                        if (fw > 0 && st.height < 0) fh = (int)((long long)fw * st.ratio_h / st.ratio_w);
                        else if (fh > 0 && st.width < 0) fw = (int)((long long)fh * st.ratio_w / st.ratio_h);
                    }
                    if (fw > L->line_width) { if (fh > 0) fh = fh * L->line_width / fw; fw = L->line_width; }
                    const char *alt = dom_attr(d, at, "alt");
                    if (fw >= 24 && fh >= 16) {
                        if (L->pen + fw > L->line_left + L->line_width && L->pen > L->line_left) {
                            int left = L->cont_left, width = L->cont_width, al = L->align;
                            lay_line_end(L, y);
                            lay_line_start(L, *y, left, width, al);
                        }
                        litem *it = lay_item(L);
                        if (it) {
                            it->kind = LK_BOX;
                            it->node = at;
                            it->x = L->pen;
                            it->y = L->line_top;
                            it->w = fw;
                            it->h = fh;
                            it->bt = it->br = it->bb = it->bl = 1;
                            it->border = 0xDDDDDD;
                            it->link = L->cur_link;
                            L->pen += fw;
                            lay_line_fit(L, fh, 100);
                            L->line_started = 1;
                            L->pending_space = 0;
                        }
                    } else if (alt && *alt) {
                        cstyle s2;
                        lay_cs(&s2, &st);
                        s2.color = 0x6B6B6B;
                        s2.ink_alpha = 255;
                        s2.italic = 1;
                        L->word_node = at;
                        lay_text_run(L, alt, &s2, y, -1);
                    }
                }
            } else if (lay_control_kind(d, at) != CTL_NONE) {
                int ck = lay_control_kind(d, at);
                int face = tface_text(st.font_px, st.bold, st.mono);
                int fw = 0, fh = tface_h(face) + 10;

                if (ck == CTL_CHECK || ck == CTL_RADIO) {
                    fw = fh = tface_h(face) + 2;
                } else if (ck == CTL_BUTTON) {
                    fw = tface_w(lay_control_label(d, at, ck), face) + 20;
                } else if (ck == CTL_AREA) {
                    const char *cols = dom_attr(d, at, "cols");
                    const char *rows = dom_attr(d, at, "rows");
                    int nc = cols ? lay_number(cols) : 0;
                    int nr = rows ? lay_number(rows) : 0;
                    if (nc < 1) nc = 28;
                    if (nr < 1) nr = 3;
                    fw = tface_wn("0", 1, face) * nc + 10;
                    fh = tface_h(face) * nr + nr * 4 + 8;
                } else {
                    const char *size = dom_attr(d, at, "size");
                    int nc = size ? lay_number(size) : 0;
                    if (nc < 1) nc = 20;
                    fw = tface_wn("0", 1, face) * nc + 10;
                }

                /* The page's width and height for it, as for a picture: a
                   search box is width: 100% of its form nearly everywhere,
                   and twenty letters wide it left the rest of the bar empty.
                   A percentage of a width still being worked out is the
                   twenty letters; one in a flex row takes what the row gave
                   it. */
                if (ck != CTL_CHECK && ck != CTL_RADIO) {
                    int frame = st.border_box ? 0 : st.pl + st.pr + st.bl + st.br;
                    int vframe = st.border_box ? 0 : st.pt + st.pb + st.bt + st.bb;
                    int sw = lay_pct_cyclic(L, at, &st, &stack[sp]) ? -1 : st.width;
                    if (sw >= 0) fw = sw + frame;
                    if (st.max_width >= 0 && fw > st.max_width + frame) fw = st.max_width + frame;
                    if (st.min_width >= 0 && fw < st.min_width + frame) fw = st.min_width + frame;
                    if (L->flex_sized == at) fw = L->line_width;
                    if (st.height > 0) fh = st.height + vframe;
                }

                if (fw > L->line_width) fw = L->line_width;
                if (fw < 8) fw = 8;

                /* Hidden carries a value and takes no room, which is the
                   whole point of it. Drawn as nothing rather than as an
                   empty box, because an empty box is a field somebody will
                   try to type into. */
                /* An invisible control -- a checkbox made transparent so that
                   a label drawn over it can be clicked instead -- takes no
                   room either: it is always positioned out of the way too. */
                if (!st.visible && !lay_show_hidden) ck = CTL_HIDDEN;
                if (ck != CTL_HIDDEN) {
                    int ml=st.ml>0 ? st.ml : 0, mr=st.mr>0 ? st.mr : 0;
                    if (L->pen + ml + fw + mr > L->line_left + L->line_width
                        && L->pen > L->line_left) {
                        int left = L->cont_left, width = L->cont_width;
                        int al = L->align;
                        lay_line_end(L, y);
                        lay_line_start(L, *y, left, width, al);
                    }

                    litem *it = lay_item(L);
                    if (it) {
                        it->kind = LK_FIELD;
                        it->field_left = ck == CTL_SELECT && st.pl > 5 ?
                            (unsigned char)(st.pl > 255 ? 255 : st.pl) : 5;
                        it->x = L->pen + ml;
                        it->y = L->line_top;
                        it->w = fw;
                        it->h = fh;
                        it->node = at;
                        it->at = -1;
                        it->face = (short)face;
                        it->color = css_ink(&st);
                        it->bg = st.background;
                        it->has_bg = st.has_bg;
                        it->link = L->cur_link;

                        /* A page that rounds its search box gets a rounded
                           search box. Carried through here because a field
                           is drawn by the browser rather than by the block
                           code, so nothing else would ever look at it. */
                        it->radius = (unsigned char)(st.radius > 255 ? 255
                                                     : (st.radius < 0 ? 0
                                                        : st.radius));
                        it->border = st.border_color;
                        it->bt = (unsigned char)(st.bt > 8 ? 8 : st.bt);
                        it->br = (unsigned char)(st.br > 8 ? 8 : st.br);
                        it->bb = (unsigned char)(st.bb > 8 ? 8 : st.bb);
                        it->bl = (unsigned char)(st.bl > 8 ? 8 : st.bl);

                        L->pen += ml + fw + mr + 2;
                        lay_line_fit(L, fh, 100);
                        L->line_started = 1;
                        L->pending_space = 0;
                    }
                }

                /* What is inside a control belongs to the control and not
                   to the page: the text in a button is its label and the
                   text in a textarea is its value, and the box draws both
                   rather than letting them flow out after it. */
                at = lay_past(d, at, node);
                continue;
            } else if (sp + 1 < LAY_DEPTH) {
                /* nowrap binds the words inside the element, not the
                   previous siblings. Decide before opening the link so
                   its box and hit area follow it to the new line. */
                if (!L->measuring && st.display == D_INLINE && st.white == WS_NOWRAP &&
                    stack[sp].white != WS_NOWRAP && stack[sp].white != WS_PRE &&
                    (L->pen > L->line_left || L->cell_depth || L->line_width < L->cont_width) && n->first >= 0) {
                    int h, saved_node = L->word_node;
                    int need = lay_measure(L, at, &stack[sp], L->line_width, &h);
                    L->word_node = saved_node;
                    int gap = L->pending_space ? tface_wn(" ",1,face_pick(st.font_px,st.bold,st.mono)) : 0;
                    if (L->pen > L->line_left && L->pen + gap + need > L->line_left + L->line_width) {
                        int left = L->cont_left, width = L->cont_width, al = L->align;
                        lay_line_end(L,y);
                        lay_line_start(L,*y,left,width,al);
                    }
                    if ((L->cell_depth || L->line_width < L->cont_width) && need > L->line_width)
                        st.white = WS_NORMAL;
                }
                sp++;
                lay_cs(&stack[sp], &st);
                stack_node[sp] = at;
                stack_link[sp] = L->cur_link;
                if (st.position == POS_RELATIVE) lay_rel_open(L, at, &st);
                if (n->tag == T_A) lay_link_open(L, at);
                lay_inline_open(L, at, &st, &stack_x[sp], &stack_top[sp],
                                &stack_slot[sp]);
            }
        }

        /* Next in document order, staying inside the run. */
        if (d->nodes[at].first >= 0) { at = d->nodes[at].first; continue; }
        for (;;) {
            if (at == node) { at = -1; break; }
            if (d->nodes[at].next >= 0) { at = d->nodes[at].next; break; }
            at = d->nodes[at].parent;
            if (at < 0) break;
            if (at == node) { at = -1; break; }
        }
    }

    /* Whatever is still open. The walk stops as soon as there is nowhere
       left to go rather than on the way back up, so the right edge of the
       last box would otherwise never be added and its background never
       filled in. */
    while (sp > 0) {
        lay_inline_close(L, &stack[sp], stack_x[sp], stack_top[sp],
                         stack_slot[sp]);
        if (stack[sp].position == POS_RELATIVE) lay_rel_close(L, stack_node[sp]);
        sp--;
    }
    L->cur_link = entry_link;
}

/* True when a node starts a new block rather than flowing into a line. */
/* A picture, a drawing, a video or a field that is absolutely positioned:
   placed by its offsets, as any positioned box is (lay_block), and not on
   the line the flow would have put it on. Apple's hero picture is
   position: absolute; bottom: 0; left: 50% with a translate, and was drawn
   at the left of the line, over the words above it. */
static inline int lay_positioned_picture(lctx *L, int n, const cstyle *parent) {
    const ddoc *d = L->d;
    if (d->nodes[n].kind != DN_ELEMENT) return 0;
    int tag = d->nodes[n].tag;
    if (tag != T_IMG && tag != T_SVG && !lay_painted(tag)
        && (lay_control_kind(d, n) == CTL_NONE || lay_button_box(d, n)))
        return 0;
    cstyle st;
    lay_style(L, n, parent, &st, L->line_width);
    return st.position == POS_ABSOLUTE || st.position == POS_FIXED;
}

static inline int lay_is_block_node(lctx *L, int n, const cstyle *parent) {
    if (L->d->nodes[n].kind != DN_ELEMENT) return 0;
    cstyle st;
    lay_style(L, n, parent, &st, L->line_width);
    /* A flex container is a block: it takes the width it is given and
       starts on its own line. What is different about it is only what it
       does with its children, and that is decided inside lay_block. Left
       out of here, it was treated as inline and never reached the code
       that knows what a row is. */
    return st.display == D_BLOCK || st.display == D_LIST_ITEM
        || st.display == D_FLEX || st.display == D_TABLE
        || st.display == D_TABLE_ROW || st.display == D_TABLE_GROUP
        || st.display == D_GRID;
}


/* --- laying things out in a row ------------------------------------------
 *
 * Everything above lays out downward: a block starts where the last one
 * ended and takes the whole width. A flex container does not. Its children
 * go along an axis, share out whatever room is spare, and line up against
 * each other on the other axis — and since display:flex used to fall through
 * to block, every row on every modern page came out as a column.
 *
 * The algorithm here is the honest short version of the real one:
 *
 *   measure each child, by laying it out and throwing that away
 *   add up what they want; if it is more than there is, shrink them all in
 *     proportion; if it is less, hand the spare room to whoever asked to
 *     grow, and then position the rest according to justify-content
 *   lay each child out again, for real, at the place and width it ended up
 *     with, and slide it down the cross axis for align-items
 *
 * Measuring by laying out and throwing it away is not how a fast engine does
 * this — a fast one keeps a separate cheap pass that computes intrinsic
 * widths without emitting anything. It is, though, exactly right, because
 * the thing being measured is the thing that will be drawn rather than a
 * second implementation of it that can disagree.
 */

#define LAY_FLEX_MAX 128

/* The items of a flex row or a grid: its children that are drawn and in the
 * flow, with a display: contents child's own children in its place, since
 * it has no box to be an item. `par` says which element each item inherits
 * from: -1 for the container, else the contents element it was found in
 * (a contents element inside another is measured from the container, which
 * is near enough for what a wrapper passes down). Children positioned
 * absolutely go in `placed`, being out of the row altogether. The first
 * child that did not fit goes in `extra`, -1 when all did. Items: how many. */
#define LAY_WRAPS 6
typedef struct {
    int at[LAY_WRAPS], from[LAY_WRAPS], depth;
    cstyle wrap[LAY_WRAPS];
    int order;                     /* the last item's order */
} litems;

static void lay_items_start(lctx *L, litems *it, int node, const cstyle *st) {
    it->depth = 0;
    it->at[0] = L->d->nodes[node].first;
    it->from[0] = -1;
    lay_cs(&it->wrap[0], st);
}

/* The next item, and in `par` what it inherits from; with `positioned` set
   to whether it is out of the flow (to be laid out on its own). -1 at the
   end. */
static int lay_items_next(lctx *L, litems *it, int cw, int *par, int *positioned) {
    const ddoc *d = L->d;
    while (it->depth >= 0) {
        int c = it->at[it->depth];
        if (c < 0) { it->depth--; continue; }
        it->at[it->depth] = d->nodes[c].next;
        /* Words written straight into the row are an item of their own, as
           CSS has them: `<a style="display: flex">Sign in</a>` and W3C's
           menu, words beside an arrow, were dropped whole, the words never
           being an element. Only space between the elements is nothing. */
        if (d->nodes[c].kind == DN_TEXT) {
            const char *t = d->nodes[c].text >= 0 ? d->arena + d->nodes[c].text : "";
            while (*t && css_space(*t)) t++;
            if (!*t) continue;
            *par = it->from[it->depth];
            *positioned = 0;
            it->order = 0;
            return c;
        }
        if (d->nodes[c].kind != DN_ELEMENT) continue;
        cstyle own;
        lay_style(L, c, &it->wrap[it->depth], &own, cw);
        if (own.display == D_NONE || lay_unseen(&own)) continue;
        if (own.display == D_CONTENTS && it->depth + 1 < LAY_WRAPS) {
            int dp = ++it->depth;
            it->at[dp] = d->nodes[c].first;
            it->from[dp] = c;
            lay_cs(&it->wrap[dp], &own);
            continue;
        }
        *par = it->from[it->depth];
        *positioned = own.position == POS_ABSOLUTE || own.position == POS_FIXED;
        it->order = own.order;
        return c;
    }
    return -1;
}

static int lay_items(lctx *L, int node, const cstyle *st, int cw, int *kid, int *par,
                     int *placed, int *nplaced, int *extra) {
    int n = 0, ord[LAY_FLEX_MAX], any = 0;
    *extra = -1;
    *nplaced = 0;
    litems it;
    lay_items_start(L, &it, node, st);
    int c, from, positioned;
    while ((c = lay_items_next(L, &it, cw, &from, &positioned)) >= 0) {
        if (positioned) {
            if (*nplaced < LAY_FLEX_MAX) placed[(*nplaced)++] = c;
            continue;
        }
        if (n >= LAY_FLEX_MAX) { if (*extra < 0) *extra = c; continue; }
        kid[n] = c;
        par[n] = from;
        ord[n] = it.order;
        if (it.order) any = 1;
        n++;
    }
    /* In the order they ask for, those asking alike in the order written:
       how a page moves its sidebar after its article on a narrow window. */
    if (any)
        for (int i = 1; i < n; i++)
            for (int j = i; j > 0 && ord[j - 1] > ord[j]; j--) {
                int t = ord[j]; ord[j] = ord[j - 1]; ord[j - 1] = t;
                t = kid[j]; kid[j] = kid[j - 1]; kid[j - 1] = t;
                t = par[j]; par[j] = par[j - 1]; par[j - 1] = t;
            }
    return n;
}

/* The style an item inherits from: the container's, or the contents element
   it was found in, worked out into `buf`. */
static const cstyle *lay_item_parent(lctx *L, const cstyle *st, int par, int cw, cstyle *buf) {
    if (par < 0) return st;
    lay_style(L, par, st, buf, cw);
    return buf;
}

/* Lays a node out and forgets it, returning how wide its content came out
   and how tall. Everything the layout was in the middle of is put back. */
/* What a measurement came to, kept for the rest of the layout: which
   element, at what width, and whether as a flex item or a table cell whose
   own width does not count. The answer cannot change inside one layout, and
   a table inside a table inside a table measured each cell again at every
   level -- three times over per level -- where once is enough. */
#define LAY_MCACHE 8192
typedef struct { int node, avail, right, h; unsigned gen, query; unsigned char sized; } lmcache;
static lmcache lay_mcache[LAY_MCACHE];

static int lay_measure(lctx *L, int node, const cstyle *parent, int avail,
                       int *height) {
    unsigned char sized = (unsigned char)(L->flex_sized == node);
    unsigned query = L->cq_depth ? L->cq[L->cq_depth-1].id : 0;
    unsigned slot = ((unsigned)node * 2654435761u ^ (unsigned)avail * 40503u ^ query * 977u ^ sized) % LAY_MCACHE;
    lmcache *mc = &lay_mcache[slot];
    if (mc->query == query && mc->gen == lay_gen && mc->node == node && mc->avail == avail && mc->sized == sized) {
        if (sized) L->flex_sized = -1;
        *height = mc->h;
        return mc->right;
    }

    /* Field by field rather than by copying the whole context.
     *
     * A struct assignment of something this size is a call to memcpy, and
     * there is no memcpy to call: this is a program with no library under
     * it. The compiler is within its rights and the linker says so. */
    int s_line_at = L->line_at, s_line_n = L->line_n;
    int s_pen = L->pen, s_top = L->line_top;
    int s_h = L->line_h, s_base = L->line_base;
    int s_cl = L->cont_left, s_cw = L->cont_width;
            int s_left = L->line_left, s_width = L->line_width;
    int s_align = L->align, s_space = L->pending_space;
    int s_started = L->line_started, s_link = L->cur_link;
    int s_depth = L->list_depth;
    int s_count[LAY_DEPTH];
    for (int i = 0; i < LAY_DEPTH; i++) s_count[i] = L->list_count[i];
    int s_groups = L->ngroups, s_floats = L->fl_seq, s_floor = L->fl_floor;
    L->fl_floor = L->fl_seq;

    int items = L->out->nitems, used = L->out->used, links = L->out->nlinks;
    int bgs = L->out->nbgs;

    /* A trial that ran out of room is not a page that ran out of room. The
       items this makes are thrown away a few lines down, so the mark saying
       the page did not fit is thrown away with them -- otherwise a flex row
       measuring a wide child reports the whole document as too big for a
       layout that then fits perfectly well. */
    int spilled = L->out->overflowed;

    int s_mright = L->measure_right, s_root = L->measure_root;
    L->measure_right = 0;
    /* Unless the room it is measured in is itself being worked out: a flex
       item measured while its row is. */
    L->measure_root = L->measuring == 0 || (parent && parent->width >= 0 && !parent->width_pct) ? node : -1;
    L->measuring++;
    int y = 0;
    lay_block(L, node, parent, 0, avail, &y);
    L->measuring--;
    L->measure_root = s_root;

    int right = L->measure_right;
    for (int i = items; i < L->out->nitems; i++) {
        int r = L->out->items[i].x + L->out->items[i].w;
        if (r > right) right = r;
    }
    L->measure_right = s_mright;

    *height = y;

    L->line_at = s_line_at; L->line_n = s_line_n;
    L->pen = s_pen; L->line_top = s_top;
    L->line_h = s_h; L->line_base = s_base;
    L->line_left = s_left; L->line_width = s_width;
    L->cont_left = s_cl; L->cont_width = s_cw;
    L->align = s_align; L->pending_space = s_space;
    L->line_started = s_started; L->cur_link = s_link;
    L->list_depth = s_depth;
    for (int i = 0; i < LAY_DEPTH; i++) L->list_count[i] = s_count[i];

    L->out->nitems = items;
    L->out->used = used;
    L->out->nlinks = links;
    L->out->nbgs = bgs;
    L->out->overflowed = spilled;
    L->ngroups = s_groups;
    L->fl_seq = s_floats;
    L->fl_floor = s_floor;

    mc->gen = lay_gen; mc->query = query; mc->node = node; mc->avail = avail; mc->sized = sized;
    mc->right = right; mc->h = *height;
    return right;
}

/* A flex container. `cx` and `cw` are inside its own padding and border, and
   `y` is where its contents start and where they are finished. */
/* One line of flex items along the row: kid[0..n), with what each would
   like (want, which this changes to what each gets), the narrowest each can
   go (low), its measured height and how much it grows. */
/* Stretch, which is what a row's items do unless they or the row say
   otherwise: an item's own box made taller by what the row's tallest has
   over it, `more`. What is in it stays at the top, as it does in a browser
   for anything but a percentage height inside, so nothing is laid out
   again. An item with a height of its own, or a cap on it, keeps it. Every
   card in a row of them had been as tall as its own words. */
static void lay_stretch(lctx *L, int node, const cstyle *ps, int cw, int align_items,
                        int first, int end, int more) {
    if (more <= 0 || L->d->nodes[node].kind != DN_ELEMENT) return;
    cstyle own;
    lay_style(L, node, ps, &own, cw);
    int al = own.align_self >= 0 ? own.align_self : align_items;
    if (al != AI_STRETCH || own.height >= 0 || own.max_height >= 0) return;
    if (own.display == D_FLEX && !own.flex_wrap &&
        (own.flex_dir == FD_ROW || own.flex_dir == FD_ROW_REVERSE) &&
        (own.align_items == AI_CENTER || own.align_items == AI_END)) {
        int dy = own.align_items == AI_CENTER ? more / 2 : more;
        for (int k = first; k < end; k++) {
            litem *it = &L->out->items[k];
            if (it->node != node) it->y += dy;
        }
    }
    for (int k = first; k < end; k++) {
        litem *it = &L->out->items[k];
        if (it->node == node && (it->kind == LK_BOX || it->kind == LK_EDGE)) { it->h += more; return; }
    }
}

/* How tall a box was told to be inside its padding and border, within its
   least and most: 0 when nothing says. A flex row's one line and a grid's
   one row are that tall. */
static int lay_inner_height(const cstyle *st) {
    int vframe = st->border_box ? st->pt + st->pb + st->bt + st->bb : 0;
    int h = st->height >= 0 ? st->height - vframe : 0;
    if (st->min_height >= 0 && h < st->min_height - vframe) h = st->min_height - vframe;
    if (st->max_height >= 0 && h > st->max_height - vframe) h = st->max_height - vframe;
    return h > 0 ? h : 0;
}

/* Where a grid item goes across its cell and how wide it is. Stretched
   across the cell only when nothing says otherwise: one with a width of its
   own keeps it, at the cell's start unless justify-self or the grid's
   justify-items puts it in the middle or at the end, and one put at the
   start, middle or end is as wide as its contents. Every item was stretched
   across its cell, so a box 32 pixels wide came out as wide as the grid
   (bbc.com's play labels). *x and *w are moved to where it goes; the answer
   is whether it is laid out at that width as its own (flex_sized), and *al
   is how it lines up down the cell. */
static int lay_grid_across(lctx *L, int k, const cstyle *ps, const cstyle *grid, int *x, int *w, int *al) {
    *al = grid->align_items;
    if (L->d->nodes[k].kind != DN_ELEMENT) return 1;
    cstyle own;
    lay_style(L, k, ps, &own, *w);
    if (own.align_self >= 0) *al = own.align_self;
    int js = own.justify_self >= 0 ? own.justify_self : grid->justify_items;
    if (L->measuring) js = AI_START;
    /* One with a width of its own is laid out in the whole cell, which is
       what a percentage of it is of, and only starts further along: given
       its width as the room, usa.gov's calc(100% - 50px) was taken off
       twice. Auto margins place it themselves. */
    if (own.width >= 0 && !lay_pct_cyclic(L, k, &own, ps)) {
        if (own.ml == CSS_AUTO_OFF || own.mr == CSS_AUTO_OFF) return 0;
        int iw = own.width + (own.border_box ? 0 : own.pl + own.pr + own.bl + own.br)
               + (own.ml > 0 ? own.ml : 0) + (own.mr > 0 ? own.mr : 0);
        if (iw < *w && js == AI_CENTER) *x += (*w - iw) / 2;
        else if (iw < *w && js == AI_END) *x += *w - iw;
        return 0;
    }
    if (js != AI_START && js != AI_CENTER && js != AI_END) return 1;
    int h = 0, iw = lay_measure(L, k, ps, *w, &h);
    if (iw <= 0 || iw >= *w) return 1;
    if (js == AI_CENTER) *x += (*w - iw) / 2;
    else if (js == AI_END) *x += *w - iw;
    *w = iw;
    return 1;
}

static void lay_flex_line(lctx *L, const cstyle *st, const int *kid, const int *par, int n,
                          const int *meas, int *want, const int *low,
                          const int *high, const int *grow, const int *aself,
                          const unsigned char *amarg, int cx, int cw,
                          int gap, int reverse, int line_h, int *y) {
    int total = 0, grows = 0, hyp = 0;
    for (int i = 0; i < n; i++) {
        total += want[i]; grows += grow[i];
        hyp += want[i] > low[i] ? want[i] : low[i];
    }
    total += gap * (n - 1);
    hyp += gap * (n - 1);

    /* An item can start below the narrowest it goes (a basis of 0 with
       words in it). Whether the line grows or shrinks is decided by where
       they would stop, and a shrinking line starts those at their floor. */
    if (hyp > cw && hyp > total) {
        for (int i = 0; i < n; i++) if (want[i] < low[i]) want[i] = low[i];
        total = hyp;
    }

    /* Too wide: everything shrinks in proportion to its size, but nothing
       below the narrowest it can go -- its longest word, its picture. Down
       to eight pixels, as it was, set a row of links in overlapping letters
       wherever the row was longer than the window. What will not fit then
       runs over the end, as it does anywhere else. */
    if (total > cw && total > 0) {
        int over = total - cw;
        /* Resolve a single rounding pixel on a shrinkable empty box
           before it makes an otherwise fitting word wrap. A replaced
           image or a non-shrinking decoration must retain its size. */
        if (over==1) for (int i=0; i<n; i++) {
            const dnode *child=&L->d->nodes[kid[i]];
            if (want[i]>low[i]+1 && child->kind==DN_ELEMENT && child->first<0 &&
                (child->tag==T_SPAN || child->tag==T_DIV)) {
                want[i]--;
                over=0;
                break;
            }
        }
        for (int round = 0; round < 3 && over > 0; round++) {
            int give = 0;
            for (int i = 0; i < n; i++) if (want[i] > low[i]) give += want[i];
            if (give <= 0) break;
            int took = 0;
            for (int i = 0; i < n; i++) {
                if (want[i] <= low[i]) continue;
                /* Carry rounding forward, so a row a pixel too wide
                   can still fit without moving its last control outside. */
                int cut = (int)((long long)(over-took) * want[i] / give);
                give -= want[i];
                if (cut > want[i] - low[i]) cut = want[i] - low[i];
                want[i] -= cut;
                took += cut;
            }
            over -= took;
            if (took == 0) break;
        }
        total = gap * (n - 1);
        for (int i = 0; i < n; i++) total += want[i];
    }

    int spare = cw - total;
    if (spare < 0) {
        /* The children can each fit their own line but together extend
           beyond a clipped flex row, e.g. breadcrumbs beside controls. */
        if (!L->measuring) L->widened++;
        spare = 0;
    }

    /* Anything that asked to grow takes the spare room first, and then
       there is none left to justify with — which is what `flex: 1` is for
       and why a page that uses it does not also use space-between. The room
       is shared from where each starts; one whose share leaves it below its
       floor is held there and the rest shared again among the others. */
    if (grows > 0 && spare > 0) {
        int base[LAY_FLEX_MAX];
        unsigned char held[LAY_FLEX_MAX];
        for (int i = 0; i < n; i++) {
            base[i] = want[i];
            held[i] = !grow[i];
            if (held[i] && want[i] < low[i]) want[i] = low[i];
        }
        for (int round = 0; round <= n; round++) {
            int left = cw - gap * (n - 1), g = 0, last = -1;
            for (int i = 0; i < n; i++) {
                if (held[i]) left -= want[i];
                else { left -= base[i]; g += grow[i]; last = i; }
            }
            if (g == 0) break;
            if (left < 0) left = 0;
            int rest = left;
            for (int i = 0; i < n; i++) {
                if (held[i]) continue;
                int add = (int)((long long)left * grow[i] / g);
                if (add > rest) add = rest;
                want[i] = base[i] + add;
                rest -= add;
            }
            want[last] += rest;
            int again = 0;
            for (int i = 0; i < n; i++)
                if (!held[i] && want[i] < low[i]) { want[i] = low[i]; held[i] = 1; again = 1; }
            if (!again) break;
        }
        total = gap * (n - 1);
        for (int i = 0; i < n; i++) total += want[i];
        spare = cw - total;
        if (spare < 0) spare = 0;
    } else {
        int raised = 0;
        for (int i = 0; i < n; i++) if (want[i] < low[i]) { raised += low[i] - want[i]; want[i] = low[i]; }
        spare -= raised;
        if (spare < 0) spare = 0;
    }

    /* Auto margins take what room is left before justify-content does,
       shared evenly among them: margin-left: auto is how a page pushes its
       sign-in link to the far end of its bar, and margin: auto centres an
       item. Read as nothing, the link sat beside the rest. */
    int before[LAY_FLEX_MAX], after[LAY_FLEX_MAX], autos = 0;
    for (int i = 0; i < n; i++) {
        before[i] = after[i] = 0;
        autos += (amarg[i] & 1) + ((amarg[i] >> 1) & 1);
    }
    if (autos > 0 && spare > 0) {
        int share = spare / autos;
        for (int i = 0; i < n; i++) {
            if (amarg[i] & 1) before[i] = share;
            if (amarg[i] & 2) after[i] = share;
        }
        spare = 0;
    }

    /* Where the first one starts and what goes between them. */
    int pen = cx;
    int between = gap;
    if (spare > 0) {
        if (st->justify == JC_CENTER) pen += spare / 2;
        else if (st->justify == JC_END) pen += spare;
        else if (st->justify == JC_BETWEEN && n > 1) between += spare / (n - 1);
        else if (st->justify == JC_AROUND) {
            between += spare / n;
            pen += spare / (n * 2);
        } else if (st->justify == JC_EVENLY) {
            between += spare / (n + 1);
            pen += spare / (n + 1);
        }
    }

    int top = *y;

    /* Being measured rather than laid out, the row stops here.
     *
     * Its height is the tallest child's measured height either way, and what
     * a measurement wants besides is how far right the row reaches, which is
     * each child's place plus the narrower of what it measured and what it
     * was given. Laying the children out again to find that out is what made
     * nesting cost twice as much at every level: a row measured each child by
     * laying it out and then laid it out again, and a row inside it did the
     * same inside both of those, so ten rows deep was a thousand times the
     * work of one. Measured, a row only measures, and the one real layout at
     * the end is still the full one at the widths it settled on. The reach is
     * exact unless a child centres its content or sizes it by percentage,
     * where a measurement was already an estimate. */
    if (L->measuring) {
        int tallest = line_h;
        for (int i = 0; i < n; i++) if (high[i] > tallest) tallest = high[i];
        /* And without the room it would be spread over: a row pushed to its
           end reached the end of whatever it was measured in, and Nature's
           menu, measured so, took the logo's place beside it. */
        pen = cx;
        between = gap;
        for (int idx = 0; idx < n; idx++) {
            int i = reverse ? n - 1 - idx : idx;
            int reach = pen + (meas[i] < want[i] ? meas[i] : want[i]);
            if (reach > L->measure_right) L->measure_right = reach;
            pen += want[i] + between;
        }
        *y = top + tallest;
        return;
    }

    /* Laid out at the widths they settled on, and then lined up against the
       tallest as it actually came out: the height a child measured at the
       width it would have liked is not its height at the one it got, and
       aligning to the first put text that wrapped once more through the row
       under it. */
    int first[LAY_FLEX_MAX + 1], got[LAY_FLEX_MAX];
    int tallest = 0;
    for (int idx = 0; idx < n; idx++) {
        int i = reverse ? n - 1 - idx : idx;
        first[idx] = L->out->nitems;
        int child_y = top;
        cstyle pbuf;
        const cstyle *ps = lay_item_parent(L, st, par[i], cw, &pbuf);
        pen += before[i];
        /* An item stretched across a row given a height (or a least one) is
           that tall before anything in it is laid out, so a percentage height
           inside it is of that height, as in a browser: a link stretched
           across a 100 pixel row with a block 100% tall inside was as tall as
           its words. */
        int al_i = aself[i] >= 0 ? aself[i] : st->align_items;
        if (line_h > 0 && al_i == AI_STRETCH && !(amarg[i] >> 2)
            && L->d->nodes[kid[i]].kind == DN_ELEMENT) {
            cstyle own;
            lay_style(L, kid[i], ps, &own, want[i]);
            if (own.height < 0 && own.max_height < 0) {
                int h = line_h - (own.mt == CSS_AUTO_OFF ? 0 : own.mt) - (own.mb == CSS_AUTO_OFF ? 0 : own.mb);
                if (h > 0) { L->force_node = kid[i]; L->force_h = h; }
            }
        }
        L->flex_sized = kid[i];
        lay_block(L, kid[i], ps, pen, want[i], &child_y);
        L->flex_sized = -1;
        if (L->force_node == kid[i]) L->force_node = -1;
        got[idx] = child_y - top;
        if (got[idx] > tallest) tallest = got[idx];
        pen += want[i] + after[i] + between;
    }
    first[n] = L->out->nitems;
    if (line_h > tallest) tallest = line_h;

    /* Slid down the cross axis afterwards, which is cheaper than laying it
       out somewhere else and gives the same answer. Stretch leaves what is
       in a child where it is and only makes its own box taller
       (lay_stretch). */
    for (int idx = 0; idx < n; idx++) {
        int dy = 0;
        int i = reverse ? n - 1 - idx : idx;
        int al = aself[i] >= 0 ? aself[i] : st->align_items;
        /* Auto margins above and below take the room before align-self
           does: a rule between two items written `margin: auto 2px` sat at
           the top of its row. */
        int am = amarg[i] >> 2;
        if (am == 3) al = AI_CENTER;
        else if (am == 1) al = AI_END;
        else if (am == 2) al = AI_START;
        if (al == AI_CENTER) dy = (tallest - got[idx]) / 2;
        else if (al == AI_END) dy = tallest - got[idx];
        if (dy > 0)
            for (int k = first[idx]; k < first[idx + 1]; k++)
                L->out->items[k].y += dy;
        if (al == AI_STRETCH && got[idx] < tallest) {
            cstyle pbuf;
            const cstyle *ps = lay_item_parent(L, st, par[i], cw, &pbuf);
            lay_stretch(L, kid[i], ps, cw, st->align_items, first[idx], first[idx + 1], tallest - got[idx]);
        }
    }

    *y = top + tallest;
}

/* An absolutely positioned child of a row that gives no offset on an axis
   goes where the row would put it as its only item, its static position:
   centred by align-items: center or justify-content: center, at the end by
   their ends. It went at the row's start: Engadget's name, centred in its
   header that way, sat at the header's top. Across the row only when the
   row's height is set, which is the room it is centred in. Its box and
   everything in it are moved, as laid out at the start (`first` on). */
static void lay_flex_static(lctx *L, int node, const cstyle *st, int first, int cw) {
    if (L->measuring || L->box_node != node || first >= L->out->nitems) return;
    cstyle own;
    lay_style(L, node, st, &own, cw);
    if (own.position != POS_ABSOLUTE) return;
    int column = st->flex_dir == FD_COLUMN || st->flex_dir == FD_COLUMN_REVERSE;
    int ih = lay_inner_height(st);
    int bw = L->box_w + (own.ml == CSS_AUTO_OFF ? 0 : own.ml) + (own.mr == CSS_AUTO_OFF ? 0 : own.mr);
    int bh = L->box_h + (own.mt == CSS_AUTO_OFF ? 0 : own.mt) + (own.mb == CSS_AUTO_OFF ? 0 : own.mb);
    int al = own.align_self >= 0 ? own.align_self : st->align_items;
    int across_room = column ? cw - bw : (ih > 0 ? ih - bh : 0);
    int along_room = column ? (ih > 0 ? ih - bh : 0) : cw - bw;
    int across = al == AI_CENTER ? across_room / 2 : al == AI_END ? across_room : 0;
    int along = st->justify == JC_CENTER ? along_room / 2 : st->justify == JC_END ? along_room : 0;
    int dx = column ? across : along, dy = column ? along : across;
    if (own.left != CSS_AUTO_OFF || own.right_off != CSS_AUTO_OFF) dx = 0;
    if (own.top != CSS_AUTO_OFF || own.bottom != CSS_AUTO_OFF) dy = 0;
    if (!dx && !dy) return;
    for (int i = first; i < L->out->nitems; i++) {
        L->out->items[i].x += dx;
        L->out->items[i].y += dy;
    }
}

/* A definite height transfers through aspect-ratio before a flex row
   distributes space. Use the same box as the specified height. The caller
   adds borders and padding just as it would for a specified width. */
static inline int lay_ratio_width(const cstyle *st) {
    if (st->height < 0 || st->height_pct || st->ratio_w <= 0 || st->ratio_h <= 0) return -1;
    int h = st->height;
    if (st->max_height >= 0 && h > st->max_height) h = st->max_height;
    if (h < st->min_height) h = st->min_height;
    long long w = ((long long)h * st->ratio_w + st->ratio_h/2) / st->ratio_h;
    if (st->max_width >= 0 && w > st->max_width) w = st->max_width;
    return w > 32767 ? 32767 : (int)w;
}

static void lay_flex(lctx *L, int node, const cstyle *st, int cx, int cw,
                     int *y) {
    const ddoc *d = L->d;

    /* Past this many the rest are laid out as a column under the row, which
       is where they would have wrapped to on a page that let them. They used
       to be dropped: a list of fifty links in a flex row showed thirty-two. */
    /* A child that is not drawn is not an item, and one positioned
       absolutely is out of the row altogether, placed from its own offsets
       once the row is done. Counted in, a closed menu written as
       `hidden` with width: 100% took a whole line of the row and pushed
       what came after it onto the next. */
    int kid[LAY_FLEX_MAX], par[LAY_FLEX_MAX], placed[LAY_FLEX_MAX];
    int nplaced = 0, extra = -1, top = *y;
    int n = lay_items(L, node, st, cw, kid, par, placed, &nplaced, &extra);
    for (int i = 0; i < nplaced; i++) {
        int yy = top, at = L->out->nitems;
        lay_block(L, placed[i], st, cx, cw, &yy);
        lay_flex_static(L, placed[i], st, at, cw);
    }
    if (n == 0) return;

    int column = st->flex_dir == FD_COLUMN || st->flex_dir == FD_COLUMN_REVERSE;
    int reverse = st->flex_dir == FD_ROW_REVERSE
               || st->flex_dir == FD_COLUMN_REVERSE;
    int gap = st->gap > 0 ? st->gap : 0;
    int rgap = st->row_gap > 0 ? st->row_gap : 0;

    if (column) {
        /* Lay out in visual order first, including wrapping and row gaps.
           Use actual heights for the remaining space. Absolutely positioned
           children were placed above and do not share in it. */
        int first[LAY_FLEX_MAX+1], autos=0;
        u8 auto_y[LAY_FLEX_MAX];
        for (int i = 0; i < n; i++) {
            first[i]=L->out->nitems;
            int ki = reverse ? n - 1 - i : i;
            cstyle pbuf;
            const cstyle *ps = lay_item_parent(L, st, par[ki], cw, &pbuf);
            if (i) *y += rgap;
            /* Down the page an item is as wide as the column, unless it is
               lined up otherwise -- start, centre or end, by align-items or
               its own align-self -- or has an auto margin: then it is as
               wide as what is in it, placed across the width. A column of
               centred things, a sign-in form or a heading over a button, was
               a stack of blocks the width of the page. */
            cstyle own;
            lay_style(L, kid[ki], ps, &own, cw);
            int al = own.align_self >= 0 ? own.align_self : st->align_items;
            int aml = own.ml == CSS_AUTO_OFF, amr = own.mr == CSS_AUTO_OFF;
            int above=own.mt==CSS_AUTO_OFF, below=own.mb==CSS_AUTO_OFF;
            auto_y[i]=above | (below<<1);
            autos+=above+below;
            if (d->nodes[kid[ki]].kind == DN_ELEMENT
                && (al == AI_START || al == AI_CENTER || al == AI_END || aml || amr)) {
                int h = 0, w;
                if (own.width >= 0 && !lay_pct_cyclic(L, kid[ki], &own, st))
                    w = own.width + (own.border_box ? 0 : own.pl + own.pr + own.bl + own.br)
                      + (own.ml > 0 ? own.ml : 0) + (own.mr > 0 ? own.mr : 0);
                else
                    w = lay_measure(L, kid[ki], ps, cw, &h);
                if (w > cw) w = cw;
                if (w < 1) w = 1;
                int off = 0;
                if (aml && amr) off = (cw - w) / 2;
                else if (aml) off = cw - w;
                else if (amr) off = 0;
                else if (al == AI_CENTER) off = (cw - w) / 2;
                else if (al == AI_END) off = cw - w;
                /* Measured, the room is not the column's width: centred
                   in it, an item reached halfway across whatever it was
                   measured in, and Craigslist's buttons, a column of an icon
                   over a word, each measured a third of the window. */
                if (L->measuring) off = 0;
                L->flex_sized = kid[ki];
                lay_block(L, kid[ki], ps, cx + off, w, y);
                L->flex_sized = -1;
            } else {
                lay_block(L, kid[ki], ps, cx, cw, y);
            }
        }
        first[n]=L->out->nitems;
        int room=lay_inner_height(st)-(*y-top);
        if (room>0 && extra<0 && !L->measuring) {
            int used=0;
            for (int i=0;i<n;i++) {
                int dy=0;
                /* Auto margins consume space before justification. Compute
                   cumulative offsets to keep the final edge exact even
                   when the pixels do not divide evenly. */
                if (autos) {
                    used+=auto_y[i]&1;
                    dy=room*used/autos;
                    used+=auto_y[i]>>1;
                } else if (st->justify==JC_CENTER) dy=room/2;
                else if (st->justify==JC_AROUND) dy=room*(2*i+1)/(2*n);
                else if (st->justify==JC_EVENLY) dy=room*(i+1)/(n+1);
                else if (st->justify==JC_BETWEEN && n>1) dy=room*i/(n-1);
                else if ((st->justify==JC_END)!=reverse) dy=room;
                if (dy) for (int k=first[i];k<first[i+1];k++) L->out->items[k].y+=dy;
            }
        }
    } else {
        /* --- along the line ------------------------------------------------ */
        int want[LAY_FLEX_MAX], high[LAY_FLEX_MAX], grow[LAY_FLEX_MAX];
        int meas[LAY_FLEX_MAX], low[LAY_FLEX_MAX], aself[LAY_FLEX_MAX];
        unsigned char amarg[LAY_FLEX_MAX];

        for (int i = 0; i < n; i++) {
            int h = 0, h2 = 0;
            /* Measured with room to spare, so the answer is how wide the
               child would like to be rather than how wide it was squeezed
               into; and as narrow as it will go, which is as far as it
               shrinks. */
            cstyle pbuf;
            const cstyle *ps = lay_item_parent(L, st, par[i], cw, &pbuf);
            int w = lay_measure(L, kid[i], ps, cw > 0 ? cw : 2000, &h);
            if (w < 1) w = 1;
            /* During a minimum-width probe the container may be just
               one pixel wide. Keep a nested row's intrinsic width here.
               The real pass can still shrink each item to its floor. */
            if (w > cw && cw > 0 && !L->measuring) w = cw;

            cstyle own;
            lay_style(L, kid[i], ps, &own, cw);
            if (lay_pct_cyclic(L, kid[i], &own, st)) own.width = -1;
            int pref = own.width >= 0 ? own.width : lay_ratio_width(&own);
            if (pref >= 0)
                w = pref + (own.border_box ? 0 : own.pl + own.pr + own.bl + own.br)
                  + (own.ml > 0 ? own.ml : 0) + (own.mr > 0 ? own.mr : 0);
            /* A basis is where it starts from, whatever its width says. A
               percentage of a row whose width is still being worked out is
               its contents, as a width's is (lay_pct_cyclic): Spotify's
               cards hold a column of basis 100%, and measured as the whole
               row each card took the width of the page. */
            if (own.basis_pct && L->measuring && (st->width < 0 || st->width_pct)) own.basis = -1;
            if (own.basis >= 0)
                w = own.basis + (own.border_box ? 0 : own.pl + own.pr + own.bl + own.br)
                  + (own.ml > 0 ? own.ml : 0) + (own.mr > 0 ? own.mr : 0);

            /* A flex item's own width is not a floor, as a grid item's is:
               it shrinks to the narrowest its contents allow, so it is
               measured with its own width set aside (and its children's
               kept: a card of 280 pixels inside it cannot go narrower). */
            int lo;
            if (own.min_width >= 0) lo = own.min_width;
            else if (own.clip) lo = 8;
            /* An otherwise empty mask is often the only visible part
               of a separator. Leave up to half an em of ink between
               its margins unless the page sets an explicit minimum. */
            else if (own.bg_mask && own.bg_img && own.width>0 && L->d->nodes[kid[i]].first<0) {
                lo=own.width<own.font_px/2 ? own.width : own.font_px/2;
                lo+=(own.ml>0 ? own.ml : 0)+(own.mr>0 ? own.mr : 0);
            }
            else { L->flex_sized = kid[i]; lo = lay_measure(L, kid[i], ps, 1, &h2); L->flex_sized = -1; }
            /* The narrowest is never more than the width it was given; but a
               basis is only where it starts, not a width, and `flex: 1 1 0`
               beside a long menu left Nature's logo at 0 and then squeezed
               it to a stripe. Such an item starts at its basis and stops at
               its contents (lay_flex_line). */
            if (own.basis < 0 && lo > w) lo = w;
            else if (own.basis >= 0 && own.width >= 0 && own.min_width < 0) {
                int cap = own.width + (own.border_box ? 0 : own.pl + own.pr + own.bl + own.br)
                        + (own.ml > 0 ? own.ml : 0) + (own.mr > 0 ? own.mr : 0);
                if (lo > cap) lo = cap;
            }
            /* One that does not shrink holds its starting width. */
            if (own.shrink == 0 && w > lo) lo = w;
            /* And none starts or ends narrower than its min-width: Craigslist's
               buttons, 44 wide at least round a word of 22, were placed 22
               apart, each over the next. */
            if (own.min_width >= 0) {
                int mn = own.min_width + (own.border_box ? 0 : own.pl + own.pr + own.bl + own.br)
                       + (own.ml > 0 ? own.ml : 0) + (own.mr > 0 ? own.mr : 0);
                if (w < mn) w = mn;
                if (lo < mn) lo = mn;
            }
            if (lo < 1) lo = 1;

            meas[i] = w;
            want[i] = w;
            low[i] = lo;
            high[i] = h;
            grow[i] = own.grow > 0 ? own.grow : 0;
            aself[i] = own.align_self;
            amarg[i] = (unsigned char)((own.ml == CSS_AUTO_OFF) | ((own.mr == CSS_AUTO_OFF) << 1)
                                       | ((own.mt == CSS_AUTO_OFF) << 2) | ((own.mb == CSS_AUTO_OFF) << 3));
        }

        /* Measured for how wide it would like to be, a row is as wide as its
           items and no wider: given all the room it was measured in, an item
           with flex-grow took it, and the row measured as wide as the room.
           Wikipedia's header holds its search box and links in such a row,
           and it went onto a line of its own under the logo. */
        int measured = L->measuring && (st->width < 0 || st->width_pct);
        /* An overflow:auto row can still fit once its flexible items
           shrink. Wrapping at the preferred widths put the line numbers
           above a code editor even when the text could wrap beside them.
           Keep the fallback for a shelf whose minimum widths cannot fit. */
        int wrap = st->flex_wrap;
        if (!wrap && st->clip == 2) {
            long long least = (long long)gap * (n - 1);
            for (int i = 0; i < n; i++) least += low[i];
            wrap = least > cw;
        }
        if (!wrap) {
            /* One line is as tall as the row when the row's height is set,
               within its least and most: items centred in a row 32 high were
               lined up against the tallest of them, at the row's top
               (bbc.com's cards' times), and a hero 100vh high centred
               nothing. */
            int line_h = lay_inner_height(st);
            int lw = cw;
            if (measured) {
                int need = gap * (n - 1);
                for (int i = 0; i < n; i++) need += want[i] > low[i] ? want[i] : low[i];
                if (need < lw) lw = need;
            }
            lay_flex_line(L, st, kid, par, n, meas, want, low, high, grow, aself, amarg, cx, lw, gap, reverse,
                          line_h, y);
        } else {
            /* Wrapping: as many as fit on each line, each line a row of its
               own. Card grids are built this way, and one row of every card
               squeezed to a sliver was the same page with nothing readable
               in it. */
            int i0 = 0;
            while (i0 < n) {
                int i1 = i0, used = 0;
                while (i1 < n) {
                    int wi = want[i1] > low[i1] ? want[i1] : low[i1];
                    int add = wi + (i1 > i0 ? gap : 0);
                    if (i1 > i0 && used + add > cw) break;
                    used += add;
                    i1++;
                }
                if (i0) *y += rgap;
                lay_flex_line(L, st, kid + i0, par + i0, i1 - i0, meas + i0, want + i0, low + i0,
                              high + i0, grow + i0, aself + i0, amarg + i0, cx,
                              measured && used < cw ? used : cw, gap, reverse, 0, y);
                i0 = i1;
            }
        }
    }

    for (int c = extra; c >= 0; c = d->nodes[c].next)
        if (d->nodes[c].kind == DN_ELEMENT) lay_block(L, c, st, cx, cw, y);
}

/* --- tables ---------------------------------------------------------------
 *
 * Rows of cells in columns, each column as wide as the widest thing in it
 * needs and the table as wide as its columns, or as wide as it was told.
 * Tables were laid out as blocks with their cells run together as words,
 * which is readable for one row and wrong for everything else: a table
 * inside a cell -- which is how the old web and some of the biggest sites'
 * plainest pages are built -- ran every row of it into one paragraph.
 *
 * This is the automatic layout, shortened:
 *
 *   each cell is measured twice, as narrow as it will go (its longest word)
 *   and as wide as it would like (nothing wrapped), and each column takes
 *   the most any of its cells asks for; a cell across several columns
 *   shares what it asks for out among them
 *   a table given a width fills it; one that was not is as wide as its
 *   columns would like, or as wide as there is room for when that is less
 *   between the two, the room over the narrowest is handed out in
 *   proportion to how much more each column would like
 *   then each row is laid out cell by cell at those widths, is as tall as
 *   its tallest cell, and each cell's background is stretched to the row
 *
 * Cells spanning rows keep their column clear below them, and a row grows
 * to fit one that ends in it. What is left out: fixed layout (it is treated
 * as automatic), borders collapsing into one line (they are drawn per cell
 * with no room between), and captions anywhere but the top. */
#define LAY_TCOLS 64
#define LAY_TSPANS 128

typedef struct {
    int ncols;
    int col_w[LAY_TCOLS];
    int width;                  /* all the columns and the room around them */
    int spacing;
    int collapse;               /* border-collapse: the cells share borders */
} ltable;

enum { TR_ROW = 0, TR_CELLS, TR_BLOCK };

/* How a child of a table is taken: its display, asked with the table's
   style for a parent (display is not inherited, so that is enough). */
static int lay_display_of(lctx *L, int el, const cstyle *parent) {
    cstyle st;
    lay_style(L, el, parent, &st, L->line_width);
    return st.display;
}

/* Whether an element directly holds rows or cells, which is what makes a
   form or a div between a table and its rows something to look through. */
static int lay_holds_rows(const ddoc *d, int el) {
    for (int c = d->nodes[el].first; c >= 0; c = d->nodes[c].next) {
        int t = d->nodes[c].tag;
        if (d->nodes[c].kind == DN_ELEMENT && (t == T_TR || t == T_TD || t == T_TH
            || lay_named(d, c, "tbody") || lay_named(d, c, "thead") || lay_named(d, c, "tfoot")))
            return 1;
    }
    return 0;
}

/* The row after `at` (-1 for the first) and what kind it is: a tr, a run of
   cells written with no tr round them, or something that is neither, laid
   out across the whole table. Groups and anything holding rows are looked
   through; captions are laid out before the rows and skipped here. */
static int lay_table_next(lctx *L, int table, const cstyle *tst, int at, int *kind) {
    const ddoc *d = L->d;
    int n;
    if (at < 0) {
        n = d->nodes[table].first;
    } else if (*kind == TR_CELLS) {
        n = d->nodes[at].next;
        while (n >= 0 && (d->nodes[n].kind != DN_ELEMENT
                          || lay_display_of(L, n, tst) == D_TABLE_CELL))
            n = d->nodes[n].next;
        if (n < 0) {
            /* The run was the last thing in its parent: on past the parent. */
            int p = d->nodes[at].parent;
            n = p == table ? -1 : lay_past(d, p, table);
        }
    } else {
        n = lay_past(d, at, table);
    }
    while (n >= 0) {
        if (d->nodes[n].kind != DN_ELEMENT) { n = lay_past(d, n, table); continue; }
        if (d->nodes[n].tag == T_CAPTION || dom_other_is(d, n, "colgroup") || dom_other_is(d, n, "col")) {
            n = lay_past(d, n, table);
            continue;
        }
        int disp = lay_display_of(L, n, tst);
        if (disp == D_NONE) { n = lay_past(d, n, table); continue; }
        if (disp == D_TABLE_ROW) { *kind = TR_ROW; return n; }
        if (disp == D_TABLE_CELL) { *kind = TR_CELLS; return n; }
        if ((disp == D_TABLE_GROUP || lay_holds_rows(d, n)) && d->nodes[n].first >= 0) {
            n = d->nodes[n].first;
            continue;
        }
        if (disp == D_TABLE_GROUP) { n = lay_past(d, n, table); continue; }
        *kind = TR_BLOCK;
        return n;
    }
    return -1;
}

/* The cells of a row, in order: the first after `at` (-1 for the first). */
static int lay_row_cell(lctx *L, int row, int kind, const cstyle *rst, int at) {
    const ddoc *d = L->d;
    if (kind == TR_BLOCK) return at < 0 ? row : -1;
    int n;
    if (kind == TR_CELLS) n = at < 0 ? row : d->nodes[at].next;
    else n = at < 0 ? d->nodes[row].first : d->nodes[at].next;
    for (; n >= 0; n = d->nodes[n].next) {
        if (d->nodes[n].kind != DN_ELEMENT) continue;
        int disp = lay_display_of(L, n, rst);
        if (disp == D_NONE) continue;
        if (kind == TR_CELLS && disp != D_TABLE_CELL) return -1;
        return n;
    }
    return -1;
}

static int lay_span_attr(const ddoc *d, int el, const char *name, int most) {
    const char *v = dom_attr(d, el, name);
    int n = v ? lay_number(v) : 1;
    if (n < 1) n = 1;
    if (n > most) n = most;
    return n;
}

/* A row's style, from the table's through whatever lies between. */
static void lay_row_style(lctx *L, int table, const cstyle *tst, int row, cstyle *out) {
    const ddoc *d = L->d;
    int chain[6], n = 0;
    for (int at = row; at >= 0 && at != table && n < 6; at = d->nodes[at].parent) chain[n++] = at;
    cstyle up, st;
    lay_cs(&up, tst);
    while (n--) {
        lay_style(L, chain[n], &up, &st, L->line_width);
        lay_cs(&up, &st);
    }
    lay_cs(out, &up);
}

/* Fixed layout uses column hints, then the first visible row. Later
   data has no say in the widths. In particular a long unbroken cell
   must not shrink every other column as a page fills in asynchronously. */
static int lay_fixed_columns(lctx *L, int table, const cstyle *tst, int avail, ltable *T) {
    const ddoc *d = L->d;
    int n = 0, spacing = T->spacing;
    for (int i = 0; i < LAY_TCOLS; i++) T->col_w[i] = -1;
    for (int group = d->nodes[table].first; group >= 0 && n < LAY_TCOLS; group = d->nodes[group].next) {
        int grouped = dom_other_is(d, group, "colgroup");
        if (!grouped && !dom_other_is(d, group, "col")) continue;
        cstyle gs;
        lay_style(L, group, tst, &gs, avail);
        int before = n;
        if (grouped) {
            for (int c = d->nodes[group].first; c >= 0 && n < LAY_TCOLS; c = d->nodes[c].next) {
                if (!dom_other_is(d, c, "col")) continue;
                cstyle cs;
                lay_style(L, c, &gs, &cs, avail);
                int span = lay_span_attr(d, c, "span", LAY_TCOLS - n);
                for (int k = 0; k < span; k++) T->col_w[n++] = cs.width >= 0 ? cs.width : gs.width;
            }
        }
        if (n == before) {
            int span = lay_span_attr(d, group, "span", LAY_TCOLS - n);
            for (int k = 0; k < span; k++) T->col_w[n++] = gs.width;
        }
    }
    int kind = 0;
    for (int row = lay_table_next(L, table, tst, -1, &kind); row >= 0;
         row = lay_table_next(L, table, tst, row, &kind)) {
        if (kind == TR_BLOCK) continue;
        cstyle rst;
        lay_row_style(L, table, tst, kind == TR_ROW ? row : d->nodes[row].parent, &rst);
        int col = 0;
        for (int cell = lay_row_cell(L, row, kind, &rst, -1); cell >= 0 && col < LAY_TCOLS;
             cell = lay_row_cell(L, row, kind, &rst, cell)) {
            int span = lay_span_attr(d, cell, "colspan", LAY_TCOLS - col);
            cstyle cs;
            lay_style(L, cell, &rst, &cs, avail);
            if (cs.width >= 0) {
                int left = cs.width + (cs.border_box ? 0 : cs.bl + cs.br + cs.pl + cs.pr) - (span-1)*spacing;
                int free = 0;
                for (int k = col; k < col+span; k++)
                    if (T->col_w[k] >= 0) left -= T->col_w[k]; else free++;
                if (left < 0) left = 0;
                for (int k = col; k < col+span; k++) if (T->col_w[k] < 0) {
                    T->col_w[k] = left / free--;
                    left -= T->col_w[k];
                }
            }
            col += span;
        }
        if (col > n) n = col;
        if (col) break;
    }
    if (!n) return 0;
    int used = (n+1)*spacing, free = 0;
    for (int k = 0; k < n; k++) {
        if (T->col_w[k] < 0) free++;
        else used += T->col_w[k];
    }
    int left = avail > used ? avail - used : 0;
    int count = free ? free : n;
    for (int k = 0; k < n; k++) {
        if (free && T->col_w[k] >= 0) continue;
        int extra = left / count--;
        left -= extra;
        T->col_w[k] = (free ? 0 : T->col_w[k]) + extra;
        used += extra;
    }
    T->ncols = n;
    T->width = used;
    return 1;
}

/* The columns: how many, and how wide. `avail` is the room inside the
   table's own padding and border; `fill` says the table was given a width
   and fills it rather than shrinking to its columns. */
static void lay_table_plan(lctx *L, int table, const cstyle *tst, int avail, int fill,
                           ltable *T) {
    const ddoc *d = L->d;
    int spacing = tst->collapse ? 0 : tst->spacing >= 0 ? tst->spacing : 2;
    T->spacing = spacing;
    T->collapse = tst->collapse;
    T->ncols = 0;
    T->width = 0;
    if (fill && tst->table_fixed && lay_fixed_columns(L, table, tst, avail, T)) return;

    int mn[LAY_TCOLS], mx[LAY_TCOLS], fixed[LAY_TCOLS], busy[LAY_TCOLS];
    for (int c = 0; c < LAY_TCOLS; c++) { mn[c] = mx[c] = busy[c] = 0; fixed[c] = -1; }
    struct { int col, span, lo, hi; } sp[LAY_TSPANS];
    int nsp = 0, ncols = 0, whole = 0;

    /* Past this many cells the rest are laid out at the widths the first
       ones settled, which is what a long listing wants anyway. */
    int budget = 1500;
    int kind = 0;
    for (int row = lay_table_next(L, table, tst, -1, &kind); row >= 0 && budget > 0;
         row = lay_table_next(L, table, tst, row, &kind)) {
        cstyle rst;
        if (kind == TR_ROW) lay_row_style(L, table, tst, row, &rst);
        else lay_row_style(L, table, tst, d->nodes[row].parent, &rst);
        int col = 0;
        for (int cell = lay_row_cell(L, row, kind, &rst, -1); cell >= 0;
             cell = lay_row_cell(L, row, kind, &rst, cell)) {
            while (col < LAY_TCOLS && busy[col]) col++;
            if (col >= LAY_TCOLS) break;
            int span = kind == TR_BLOCK ? LAY_TCOLS : lay_span_attr(d, cell, "colspan", LAY_TCOLS);
            int rows = kind == TR_BLOCK ? 1 : lay_span_attr(d, cell, "rowspan", 1000);
            if (kind == TR_BLOCK) col = 0;
            if (col + span > LAY_TCOLS) span = LAY_TCOLS - col;

            cstyle cst;
            lay_style(L, cell, &rst, &cst, avail);
            int h;
            L->flex_sized = cell;
            int lo = lay_measure(L, cell, &rst, 1, &h);
            L->flex_sized = cell;
            int hi = lay_measure(L, cell, &rst, avail, &h);
            L->flex_sized = -1;
            if (hi < lo) hi = lo;
            budget--;
            int want = -1;
            if (cst.width >= 0 && kind != TR_BLOCK)
                want = cst.width + (cst.border_box ? 0 : cst.pl + cst.pr + cst.bl + cst.br);

            if (kind == TR_BLOCK) {
                whole = 1;
                if (nsp < LAY_TSPANS) {
                    sp[nsp].col = 0; sp[nsp].span = LAY_TCOLS; sp[nsp].lo = lo; sp[nsp].hi = hi;
                    nsp++;
                }
                break;
            }
            if (span == 1) {
                if (lo > mn[col]) mn[col] = lo;
                if (hi > mx[col]) mx[col] = hi;
                if (want > fixed[col]) fixed[col] = want;
            } else if (nsp < LAY_TSPANS) {
                sp[nsp].col = col; sp[nsp].span = span; sp[nsp].lo = lo; sp[nsp].hi = hi;
                nsp++;
            }
            for (int k = col; k < col + span && k < LAY_TCOLS; k++) busy[k] = rows;
            col += span;
            if (col > ncols) ncols = col;
        }
        for (int k = 0; k < LAY_TCOLS; k++) if (busy[k] > 0) busy[k]--;
    }
    /* Nothing but rows laid across the whole table: one column. */
    if (ncols == 0 && whole) ncols = 1;
    if (ncols == 0) return;

    /* A width asked for is also what the column would like. */
    for (int c = 0; c < ncols; c++) {
        if (fixed[c] >= 0) mx[c] = fixed[c] > mn[c] ? fixed[c] : mn[c];
        if (mx[c] < mn[c]) mx[c] = mn[c];
    }
    /* Cells across columns: whatever they need beyond what the columns
       already give is shared out evenly. */
    for (int i = 0; i < nsp; i++) {
        int c0 = sp[i].col, span = sp[i].span;
        if (c0 + span > ncols) span = ncols - c0;
        if (span <= 0) continue;
        int slo = spacing * (span - 1);
        for (int c = c0; c < c0 + span; c++) slo += mn[c];
        if (sp[i].lo > slo) {
            int more = sp[i].lo - slo;
            for (int c = c0; c < c0 + span; c++) {
                int add = more / (c0 + span - c);
                mn[c] += add; more -= add;
                if (mx[c] < mn[c]) mx[c] = mn[c];
            }
        }
        int shi = spacing * (span - 1);
        for (int c = c0; c < c0 + span; c++) shi += mx[c];
        if (sp[i].hi > shi) {
            int more = sp[i].hi - shi;
            for (int c = c0; c < c0 + span; c++) {
                int add = more / (c0 + span - c);
                mx[c] += add; more -= add;
            }
        }
    }

    int room = avail - spacing * (ncols + 1);
    if (room < ncols) room = ncols;
    int summin = 0, summax = 0;
    for (int c = 0; c < ncols; c++) { summin += mn[c]; summax += mx[c]; }
    int target = fill ? room : (summax < room ? summax : room);
    if (target < summin) target = summin;

    if (target >= summax) {
        /* Room over: to the columns nobody gave a width, in proportion. */
        int extra = target - summax, share = 0;
        for (int c = 0; c < ncols; c++) if (fixed[c] < 0) share += mx[c] > 0 ? mx[c] : 1;
        int all = share == 0;
        if (all) for (int c = 0; c < ncols; c++) share += mx[c] > 0 ? mx[c] : 1;
        int left = extra;
        for (int c = 0; c < ncols; c++) {
            int wgt = mx[c] > 0 ? mx[c] : 1;
            int add = (all || fixed[c] < 0) && share > 0 ? (int)((long long)extra * wgt / share) : 0;
            T->col_w[c] = mx[c] + add;
            left -= add;
        }
        for (int c = ncols - 1; c >= 0 && left > 0; c--)
            if (all || fixed[c] < 0) { T->col_w[c] += left; left = 0; }
    } else {
        int over = target - summin, want = summax - summin;
        for (int c = 0; c < ncols; c++)
            T->col_w[c] = mn[c] + (want > 0 ? (int)((long long)over * (mx[c] - mn[c]) / want) : 0);
    }
    T->ncols = ncols;
    int w = spacing * (ncols + 1);
    for (int c = 0; c < ncols; c++) w += T->col_w[c];
    T->width = w;
}

/* Where a cell's contents sit in a row taller than they are. */
static int lay_cell_valign(lctx *L, int cell, const cstyle *rst) {
    cstyle cst;
    lay_style(L, cell, rst, &cst, L->line_width);
    if (cst.valign != VA_BASELINE) return cst.valign;
    if (rst->valign != VA_BASELINE) return rst->valign;
    return VA_MIDDLE;
}

/* A cell laid out, then moved down inside its row and its background made
   as tall as the row. */
static void lay_cell_fit(lctx *L, int cell, int first, int end, int h, int rowh, int va) {
    int dy = va == VA_MIDDLE ? (rowh - h) / 2 : va == VA_BOTTOM ? rowh - h : 0;
    for (int i = first; i < end; i++) {
        litem *it = &L->out->items[i];
        if (i == first && (it->kind == LK_BOX || it->kind == LK_EDGE) && it->node == cell) {
            it->h = rowh;
            continue;
        }
        if (dy > 0) it->y += dy;
    }
}

/* A collapsed table's cells share their borders: a cell leaves out the
   side its neighbour (left, above) or the table's own border already
   draws, so a ruled table has lines one border wide. Each had drawn all
   four, which with no room between them is every inner line twice as
   thick as the outer ones, and the outer ones doubled by the table's.
   Only which lines are drawn changes; where the cells go does not, so a
   cell's words sit a border's width from where a browser puts them. */
static void lay_table_share(lctx *L, int cell, int first, int end, const cstyle *tst,
                            int left, int top, int right, int bottom) {
    for (int k = first; k < end; k++) {
        litem *it = &L->out->items[k];
        if (it->node != cell || it->kind != LK_BOX) continue;
        if (left || tst->bl) it->bl = 0;
        if (top || tst->bt) it->bt = 0;
        if (right && tst->br) it->br = 0;
        if (bottom && tst->bb) it->bb = 0;
        return;
    }
}

static void lay_table_rows(lctx *L, int table, const cstyle *tst, int cx, const ltable *T,
                           int *y) {
    const ddoc *d = L->d;
    int spacing = T->spacing;
    int colx[LAY_TCOLS + 1];
    colx[0] = cx + spacing;
    for (int c = 0; c < T->ncols; c++) colx[c + 1] = colx[c] + T->col_w[c] + spacing;

    for (int c = d->nodes[table].first; c >= 0; c = d->nodes[c].next)
        if (d->nodes[c].kind == DN_ELEMENT && d->nodes[c].tag == T_CAPTION)
            lay_block(L, c, tst, cx, T->width, y);
    if (T->ncols == 0) return;
    *y += spacing;

    int busy[LAY_TCOLS];
    for (int c = 0; c < LAY_TCOLS; c++) busy[c] = 0;
    /* Cells still spanning down into rows not laid out yet. */
    struct { int cell, first, end, top, rows, h, va; } tall[LAY_TCOLS];
    int ntall = 0;

    int kind = 0, rowi = 0;
    /* The last row's cells, whose bottoms the table's own border draws. */
    struct { int cell, first, end; } lastrow[LAY_TCOLS];
    int nlast = 0;
    for (int row = lay_table_next(L, table, tst, -1, &kind); row >= 0;
         row = lay_table_next(L, table, tst, row, &kind)) {
        cstyle rst;
        if (kind == TR_ROW) lay_row_style(L, table, tst, row, &rst);
        else lay_row_style(L, table, tst, d->nodes[row].parent, &rst);
        int top = *y;

        int row_slot = -1;
        if (kind == TR_ROW && rst.has_bg && !L->measuring) {
            litem *bg = lay_item(L);
            if (bg) { row_slot = L->out->nitems - 1; bg->kind = LK_BOX; bg->node = row; }
        }

        struct { int cell, first, end, h; } got[LAY_TCOLS];
        int ngot = 0, rowh = 0, col = 0;
        nlast = 0;
        for (int cell = lay_row_cell(L, row, kind, &rst, -1); cell >= 0;
             cell = lay_row_cell(L, row, kind, &rst, cell)) {
            while (col < T->ncols && busy[col]) col++;
            int span, rows;
            if (kind == TR_BLOCK) { col = 0; span = T->ncols; rows = 1; }
            else {
                span = lay_span_attr(d, cell, "colspan", LAY_TCOLS);
                rows = lay_span_attr(d, cell, "rowspan", 1000);
            }
            /* A row with more cells than the table has columns (past the
               cells that were measured) puts the rest in the last one. */
            if (col >= T->ncols) col = T->ncols - 1;
            if (col + span > T->ncols) span = T->ncols - col;
            int x = colx[col];
            int w = colx[col + span] - spacing - x;

            int first = L->out->nitems;
            int cy = top;
            L->flex_sized = cell;
            L->cell_depth++;
            lay_block(L, cell, &rst, x, w, &cy);
            L->cell_depth--;
            L->flex_sized = -1;
            int h = cy - top;
            if (T->collapse && kind != TR_BLOCK) {
                lay_table_share(L, cell, first, L->out->nitems, tst, col > 0, rowi > 0,
                                col + span >= T->ncols, 0);
                if (rows == 1 && nlast < LAY_TCOLS) {
                    lastrow[nlast].cell = cell;
                    lastrow[nlast].first = first;
                    lastrow[nlast].end = L->out->nitems;
                    nlast++;
                }
            }

            if (rows > 1 && ntall < LAY_TCOLS) {
                tall[ntall].cell = cell; tall[ntall].first = first;
                tall[ntall].end = L->out->nitems; tall[ntall].top = top;
                tall[ntall].rows = rows; tall[ntall].h = h;
                tall[ntall].va = lay_cell_valign(L, cell, &rst);
                ntall++;
            } else if (ngot < LAY_TCOLS) {
                got[ngot].cell = cell; got[ngot].first = first;
                got[ngot].end = L->out->nitems; got[ngot].h = h;
                ngot++;
                if (h > rowh) rowh = h;
            }
            for (int k = col; k < col + span && k < LAY_TCOLS; k++) busy[k] = rows;
            col += span;
            if (kind == TR_BLOCK) break;
        }
        if (rst.height > rowh && kind == TR_ROW) rowh = rst.height;

        /* A cell spanning down to this row makes it as tall as it needs. */
        for (int i = 0; i < ntall; i++) {
            if (tall[i].rows != 1) continue;
            int have = top + rowh - tall[i].top;
            if (tall[i].h > have) rowh += tall[i].h - have;
        }

        for (int i = 0; i < ngot; i++)
            lay_cell_fit(L, got[i].cell, got[i].first, got[i].end, got[i].h, rowh,
                         lay_cell_valign(L, got[i].cell, &rst));
        for (int i = 0; i < ntall; ) {
            if (--tall[i].rows > 0) { i++; continue; }
            lay_cell_fit(L, tall[i].cell, tall[i].first, tall[i].end, tall[i].h,
                         top + rowh - tall[i].top, tall[i].va);
            tall[i] = tall[--ntall];
        }

        if (row_slot >= 0) {
            litem *bg = &L->out->items[row_slot];
            bg->x = colx[0];
            bg->y = top;
            bg->w = colx[T->ncols] - spacing - colx[0];
            bg->h = rowh;
            bg->bg = rst.background;
            bg->has_bg = 1;
        }
        *y = top + rowh + spacing;
        for (int k = 0; k < LAY_TCOLS; k++) if (busy[k] > 0) busy[k]--;
        rowi++;
    }
    for (int i = 0; i < nlast; i++)
        lay_table_share(L, lastrow[i].cell, lastrow[i].first, lastrow[i].end, tst, 0, 0, 0, 1);
}

/* Old markup centres a table by what is round it: <center>, or align on
   the element it is in. Neither centres a block; both centre a table. */
static int lay_centres_table(const ddoc *d, int table) {
    int p = d->nodes[table].parent;
    if (p < 0 || d->nodes[p].kind != DN_ELEMENT) return 0;
    if (d->nodes[p].tag == T_CENTER) return 1;
    const char *a = dom_attr(d, p, "align");
    return a && lay_same_fold(a, "center");
}

/* --- grid -----------------------------------------------------------------
 *
 * Columns from grid-template-columns, and the items poured into them a row
 * at a time in the order they are written. Grid used to be laid out as a
 * block, so a page of cards in three columns came out as one card a row.
 *
 * The columns understood: pixels and the other lengths, percentages, fr,
 * auto (taken as 1fr), minmax(a, b) (as b, or its a when b is fr and the
 * room is short), and repeat(N, ...) including repeat(auto-fill, ...) and
 * auto-fit, which make as many as fit at their smallest. An item spans more
 * than one column with grid-column: span N, or 1 / -1 for the whole row.
 * Rows are as tall as their tallest item, with row gap and column gap the
 * one gap there is. What is not here: named areas and placement by line
 * number (items go where the next free place is), rows sized by
 * grid-template-rows, and dense packing. */
#define LAY_GRID_COLS 32

/* Auto columns take their measured width beside flexible tracks. */
enum { GT_PX = 0, GT_PCT, GT_FR, GT_CAP, GT_EMPTY, GT_AUTO, GT_MIN_FR, GT_MIN_CONTENT, GT_MAX_CONTENT };

/* A line of a grid by name: grid-template-columns can name the lines
   between its tracks, [content-start] 1fr [content-end], and an item be
   placed by those names. `line` is 1 before the first track. */
#define LAY_GRID_NAMES 24
typedef struct { char name[32]; short line; } lgline;

/* One track, from `p`: its kind and amount, and the smallest it may be
   (for minmax); where it ended. */
static const char *lay_grid_component(const char *p, const cstyle *st, int root_px, int cw, int rows, int nested,
                                  int *kind, int *v, int *min) {
    while (*p == ' ' || *p == ',') p++;
    *min = 0;
    if (!nested && w_starts_fold(p, "minmax(")) {
        int k2, v2, m2;
        p = lay_grid_component(p + 7, st, root_px, cw, rows, 1, &k2, &v2, &m2);
        *min = k2 == GT_PX ? v2 : k2 == GT_PCT ? v2 * cw / 100 : 0;
        p = lay_grid_component(p, st, root_px, cw, rows, 1, kind, v, &m2);
        /* A length for the most it may be is a cap, not a size: the column
           of a page built as minmax(0, 1200px) between two 1fr margins is
           as wide as the window allows, up to 1200. */
        /* Unlike bare 1fr, minmax(0,1fr) has an explicit minimum.
           Do not turn an oversized descendant into its new minimum. */
        if (*kind == GT_FR && (k2 == GT_PX || k2 == GT_PCT)) *kind = GT_MIN_FR;
        else if (*kind == GT_PX) *kind = GT_CAP;
        else if (*kind == GT_PCT) {
            /* An indefinite grid height cannot resolve a percentage cap.
               Keep the intrinsic height and the explicit minimum. */
            if (rows && !cw && *v > 0) *kind = GT_AUTO;
            else { *kind = GT_CAP; *v = *v * cw / 100; }
        }
        while (*p && *p != ')') p++;
        if (*p) p++;
        return p;
    }
    if (w_starts_fold(p, "fit-content(")) {
        p += 12;
        *kind = GT_FR;
        *v = 100;
        while (*p && *p != ')') p++;
        if (*p) p++;
        return p;
    }
    /* One track, brackets and all: max(1rem, calc(50vw - 720px)) is one
       track with spaces and commas inside it, and read up to the first
       space it was four, which put every named line after it on the wrong
       column. */
    char tok[160];
    int n = 0, depth = 0;
    while (*p && (depth > 0 || (*p != ' ' && *p != ',' && *p != ')'))) {
        if (*p == '(') depth++;
        else if (*p == ')') depth--;
        if (n < (int)sizeof(tok) - 1) tok[n++] = *p;
        p++;
    }
    tok[n] = 0;
    int tl = n;
    if (tl > 2 && w_lower(tok[tl - 2]) == 'f' && w_lower(tok[tl - 1]) == 'r') {
        tok[tl - 2] = 0;                            /* 2fr is a 2 of no unit */
        clen L = css_len(tok);
        *kind = GT_FR;
        *v = L.v > 0 ? L.v : 100;                   /* hundredths */
        return p;
    }
    if (lay_same_fold(tok, "auto") || lay_same_fold(tok, "min-content")
        || lay_same_fold(tok, "max-content")) {
        *kind = nested && !rows ? GT_FR : GT_AUTO;
        if (!nested && !rows && !lay_same_fold(tok,"auto"))
            *kind = lay_same_fold(tok,"min-content") ? GT_MIN_CONTENT : GT_MAX_CONTENT;
        *v = 100;
        return p;
    }
    clen L = css_len_at(tok, st->font_px, root_px, cw);
    /* Invalid tracks, including empty custom property substitutions, do
       not specify a zero-pixel row. Keep its measured content height. */
    if (L.unit == U_AUTO) { *kind = GT_AUTO; *v = 100; return p; }
    if (L.unit == U_PCT) { *kind = GT_PCT; *v = L.v / 100; return p; }
    *kind = GT_PX;
    *v = css_px(L, st->font_px, root_px, cw);
    if (*v < 0) *v = 0;
    return p;
}

static const char *lay_grid_track(const char *p, const cstyle *st, int root_px, int cw, int rows,
                                  int *kind, int *v, int *min) {
    return lay_grid_component(p, st, root_px, cw, rows, 0, kind, v, min);
}

/* A grid's tracks, from grid-template-columns: each one's kind, amount and
   least width; how many there are. With grid-auto-flow: column, `items`
   items make a column each past the ones written, at grid-auto-columns. */
static int lay_grid_tracks(lctx *L, const cstyle *st, int cw, int gap, int items, int rows,
                           int *kind, int *val, int *mins, lgline *names, int *nnames, u32 *fit) {
    int n = 0;
    if (nnames) *nnames = 0;
    const char *p = rows ? st->grid_rows : st->grid_cols;
    if (!p) p = "";
    while (*p && n < LAY_GRID_COLS) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (*p == '[') {
            /* The names of the line before the next track. */
            p++;
            for (;;) {
                while (*p == ' ') p++;
                if (!*p || *p == ']') break;
                char nm[32];
                int k = 0;
                while (*p && *p != ' ' && *p != ']') { if (k < 31) nm[k++] = *p; p++; }
                nm[k] = 0;
                if (names && nnames && *nnames < LAY_GRID_NAMES && k) {
                    w_copy(names[*nnames].name, 32, nm, 32);
                    names[*nnames].line = (short)(n + 1);
                    (*nnames)++;
                }
            }
            if (*p == ']') p++;
            continue;
        }
        if (w_starts_fold(p, "repeat(")) {
            p += 7;
            while (*p == ' ') p++;
            int count = 0, fill = 0;
            if (w_starts_fold(p, "auto-fill") || w_starts_fold(p, "auto-fit")) {
                fill = w_starts_fold(p, "auto-fit") ? 2 : 1;
                while (*p && *p != ',') p++;
            } else {
                while (*p >= '0' && *p <= '9') {
                    if (count < LAY_GRID_COLS) count = count * 10 + (*p - '0');
                    p++;
                }
                while (*p && *p != ',') p++;
            }
            if (*p == ',') p++;
            /* The tracks inside, once. */
            int rk[8], rv[8], rm[8], rn = 0;
            while (*p && *p != ')' && rn < 8) {
                while (*p == ' ') p++;
                if (*p == ')') break;
                if (*p == '[') { while (*p && *p != ']') p++; if (*p) p++; continue; }
                p = lay_grid_track(p, st, L->root_px, cw, rows, &rk[rn], &rv[rn], &rm[rn]);
                rn++;
            }
            if (*p == ')') p++;
            if (!rn) continue;
            if (fill) {
                /* As many as fit, each at the least it may be. */
                int one = 0;
                for (int i = 0; i < rn; i++)
                    one += rk[i] == GT_PX || rk[i] == GT_CAP ? rv[i] : rk[i] == GT_PCT ? rv[i] * cw / 100
                         : (rm[i] > 0 ? rm[i] : 0);
                if (one <= 0) one = 1;
                int room = cw + gap;
                for (int i = 0; i < n; i++)
                    room -= gap + (kind[i] == GT_PX || kind[i] == GT_CAP ? val[i] :
                                   kind[i] == GT_PCT ? val[i] * cw / 100 : mins[i]);
                count = room > 0 ? room / (one + gap * rn) : 1;
                if (count < 1) count = 1;
            }
            for (int c = 0; c < count && n < LAY_GRID_COLS; c++)
                for (int i = 0; i < rn && n < LAY_GRID_COLS; i++) {
                    if (fit && fill == 2) *fit |= 1u << n;
                    kind[n] = rk[i]; val[n] = rv[i]; mins[n] = rm[i]; n++;
                }
            continue;
        }
        const char *was = p;
        p = lay_grid_track(p, st, L->root_px, cw, rows, &kind[n], &val[n], &mins[n]);
        n++;
        if (p == was) p++;
    }
    if (st->gflow_col && items > n) {
        int ak = rows ? GT_FR : GT_AUTO, av = 100, am = 0;
        if (st->grid_auto) lay_grid_track(st->grid_auto, st, L->root_px, cw, 0, &ak, &av, &am);
        while (n < items && n < LAY_GRID_COLS) { kind[n] = ak; val[n] = av; mins[n] = am; n++; }
    }
    /* Auto rows use their measured heights. Treating them as 1fr takes
       space away from the rows that actually requested a fraction. */
    if (!names) {
        for (int j = 0; j < n; j++)
            if ((!rows && (kind[j]==GT_AUTO || kind[j]==GT_MIN_CONTENT ||
                           kind[j]==GT_MAX_CONTENT)) || kind[j]==GT_MIN_FR) kind[j]=GT_FR;
    }
    return n;
}

/* The widths of `n` tracks in `cw`, gaps between them. A flexible track
 * (fr, auto) shares what the fixed ones leave, but never comes out narrower
 * than `base`, the least its items can be drawn in: that is what 1fr means,
 * minmax(auto, 1fr), and a strip of 280 pixel cards in six 1fr columns is
 * six columns of 280 that overflow, not six slivers with the cards
 * squeezed into them. A track held at its least leaves the sharing, and the
 * others share again. */
static void lay_grid_share(int cw, int gap, int n, const int *kind, const int *val,
                           const int *base, int *width) {
    int fixed = gap * (n - 1);
    unsigned char held[LAY_GRID_COLS];
    int cap[LAY_GRID_COLS];
    int frbase = 0, ncap = 0;
    for (int i = 0; i < n; i++) {
        held[i] = 0;
        if (kind[i] == GT_EMPTY) fixed -= gap;
        else if (kind[i] == GT_PX) fixed += val[i];
        else if (kind[i] == GT_PCT) fixed += val[i] * cw / 100;
        else if (kind[i] == GT_CAP) { cap[i] = base[i] > 0 ? base[i] : 0; fixed += cap[i]; ncap++; }
        else frbase += base[i] > 0 ? base[i] : 0;
    }
    /* Capped tracks grow first, evenly, each to its cap, out of what the
       fixed ones and the shares' least leave; the shares then have the
       rest. */
    for (int round = 0; round < 8 && ncap > 0; round++) {
        int spare = cw - fixed - frbase, growing = 0;
        if (spare <= 0) break;
        for (int i = 0; i < n; i++) if (kind[i] == GT_CAP && cap[i] < val[i]) growing++;
        if (!growing) break;
        int each = spare / growing;
        if (each <= 0) each = 1;
        for (int i = 0; i < n && spare > 0; i++) {
            if (kind[i] != GT_CAP || cap[i] >= val[i]) continue;
            int add = val[i] - cap[i];
            if (add > each) add = each;
            if (add > spare) add = spare;
            cap[i] += add;
            fixed += add;
            spare -= add;
        }
    }
    int left = 0, frs = 0;
    for (int pass = 0; pass <= n; pass++) {
        left = cw - fixed;
        frs = 0;
        for (int i = 0; i < n; i++) {
            if (kind[i] != GT_FR) continue;
            if (held[i]) left -= base[i];
            else frs += val[i];
        }
        int again = 0;
        for (int i = 0; i < n && frs > 0; i++) {
            if (kind[i] != GT_FR || held[i]) continue;
            long long share = left > 0 ? (long long)left * val[i] / frs : 0;
            if (share < base[i]) { held[i] = 1; again = 1; }
        }
        if (!again) break;
    }
    /* Round shared edges, not every column separately. Otherwise two
       nested 24-column grids can lose dozens of pixels at their ends. */
    long long edge = 0;
    int previous = 0;
    for (int i = 0; i < n; i++) {
        if (kind[i] == GT_EMPTY) { width[i] = 0; continue; }
        if (kind[i] == GT_PX) width[i] = val[i];
        else if (kind[i] == GT_PCT) width[i] = val[i] * cw / 100;
        else if (kind[i] == GT_CAP) width[i] = cap[i];
        else if (held[i] || frs <= 0) width[i] = base[i];
        else {
            if (left > 0) edge += (long long)left * val[i];
            int end = (int)(edge / frs);
            width[i] = end - previous;
            previous = end;
            if (width[i] < base[i]) width[i] = base[i];
        }
        if (width[i] < 1) width[i] = 1;
    }
}

/* The column widths for a grid `cw` wide, from what is written alone; how
   many there are. */
static int lay_grid_columns(lctx *L, const cstyle *st, int cw, int gap, int *width) {
    int kind[LAY_GRID_COLS], val[LAY_GRID_COLS], mins[LAY_GRID_COLS];
    int n = lay_grid_tracks(L, st, cw, gap, 0, 0, kind, val, mins, 0, 0, 0);
    if (n == 0) { width[0] = cw; return 1; }
    lay_grid_share(cw, gap, n, kind, val, mins, width);
    return n;
}

/* Which line a reference means: a number (negative counts back from the
   last line), or a name -- name-start for a start and name-end for an end
   first, as the rules have it, then the name as written. 0 when it names
   nothing. */
static int lay_grid_line(const char *t, int len, int end_side, int ncols,
                         const lgline *names, int nn) {
    while (len > 0 && *t == ' ') { t++; len--; }
    while (len > 0 && t[len - 1] == ' ') len--;
    if (len <= 0) return 0;
    if ((*t >= '0' && *t <= '9') || (*t == '-' && len > 1 && t[1] >= '0' && t[1] <= '9')) {
        int neg = *t == '-', v = 0;
        for (int i = neg; i < len && t[i] >= '0' && t[i] <= '9'; i++) v = v * 10 + (t[i] - '0');
        if (!v) return 0;
        return neg ? ncols + 2 - v : v;
    }
    char want[40];
    int k = 0;
    for (int i = 0; i < len && k < 32; i++) want[k++] = t[i];
    const char *suffix = end_side ? "-end" : "-start";
    int w = k;
    for (const char *s = suffix; *s && w < 39; s++) want[w++] = *s;
    want[w] = 0;
    for (int i = 0; i < nn; i++) if (w_same(names[i].name, want)) return names[i].line;
    want[k] = 0;
    for (int i = 0; i < nn; i++) if (w_same(names[i].name, want)) return names[i].line;
    return 0;
}

/* The four parts of an item's placement as written -- row start, column
 * start, row end, column end, grid-area's order -- from grid-area written
 * as lines, the grid-row and grid-column shorthands, and their longhands,
 * each later one in that list winning over the earlier. A shorthand of one
 * name (grid-column: content) means that name at both ends. */
typedef struct { const char *p; int n; } lslice;

static void lay_grid_split(const char *v, lslice *start, lslice *end) {
    const char *slash = v;
    while (*slash && *slash != '/') slash++;
    start->p = v;
    start->n = (int)(slash - v);
    if (*slash) { end->p = slash + 1; end->n = w_len(slash + 1); return; }
    const char *q = v;
    while (*q == ' ') q++;
    int ident = ((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || *q == '_' || *q == '-')
             && !w_starts_fold(q, "span") && !w_starts_fold(q, "auto")
             && !(q[0] == '-' && q[1] >= '0' && q[1] <= '9');
    if (ident) *end = *start;
}

static void lay_grid_parts(const cstyle *own, lslice part[4]) {
    for (int i = 0; i < 4; i++) { part[i].p = 0; part[i].n = 0; }
    if (own->gplace) {
        const char *q = own->gplace;
        for (int i = 0; i < 4 && *q; i++) {
            const char *e = q;
            while (*e && *e != '/') e++;
            part[i].p = q;
            part[i].n = (int)(e - q);
            q = *e ? e + 1 : e;
        }
    }
    if (own->grid_row) lay_grid_split(own->grid_row, &part[0], &part[2]);
    if (own->gcol) lay_grid_split(own->gcol, &part[1], &part[3]);
    if (own->grid_row_s) { part[0].p = own->grid_row_s; part[0].n = w_len(own->grid_row_s); }
    if (own->grid_row_e) { part[2].p = own->grid_row_e; part[2].n = w_len(own->grid_row_e); }
    if (own->gcol_s) { part[1].p = own->gcol_s; part[1].n = w_len(own->gcol_s); }
    if (own->gcol_e) { part[3].p = own->gcol_e; part[3].n = w_len(own->gcol_e); }
}

static int lay_grid_spanof(lslice s) {
    const char *q = s.p;
    if (!q) return 0;
    int n = s.n;
    while (n > 0 && *q == ' ') { q++; n--; }
    if (n < 4 || !w_starts_fold(q, "span")) return 0;
    q += 4;
    int k = 0;
    while (*q == ' ') q++;
    while (*q >= '0' && *q <= '9') k = k * 10 + (*q++ - '0');
    return k > 0 ? k : 1;
}

/* One axis of a placement: its first track and how many it spans. 1 when
   the start is a line; 0 when it is left to the flow, with `span` still set
   from a span on either end. */
static int lay_grid_axis(lslice s, lslice e, int ntracks, const lgline *names, int nn,
                         int *start, int *span) {
    *span = 1;
    int ss = lay_grid_spanof(s), es = lay_grid_spanof(e);
    int sl = (s.p && s.n > 0 && !ss) ? lay_grid_line(s.p, s.n, 0, ntracks, names, nn) : 0;
    if (sl <= 0) {
        if (ss) *span = ss;
        else if (es) *span = es;
        return 0;
    }
    int el = sl + 1;
    if (es) el = sl + es;
    else if (e.p && e.n > 0) {
        int got = lay_grid_line(e.p, e.n, 1, ntracks, names, nn);
        if (got > sl) el = got;
    }
    *start = sl - 1;
    *span = el - sl;
    if (*span < 1) *span = 1;
    return 1;
}

/* Where an item placed by line goes along the columns: its first column
   and how many it spans; 0 when it is left to the flow, with the span it
   asks for on either end still given. National Geographic's items are
   `grid-column-end: span 12` with no start, and flowed they took the one
   column, a sliver of the page. */
static int lay_grid_place(const cstyle *own, int ncols, const lgline *names, int nn,
                          int *c0, int *span) {
    lslice part[4];
    lay_grid_parts(own, part);
    int start, sp;
    int placed = lay_grid_axis(part[1], part[3], ncols, names, nn, &start, &sp);
    *span = sp > ncols ? ncols : sp;
    if (!placed) return 0;
    *c0 = start;
    if (*c0 >= ncols) *c0 = ncols - 1;
    if (*c0 < 0) *c0 = 0;
    *span = sp;
    if (*c0 + *span > ncols) *span = ncols - *c0;
    return 1;
}

/* The least an item can be drawn in, as a grid track sees it: the width it
   asks for, else its min-width, else its narrowest content (measured at no
   room at all); nothing for one that hides what overflows, which is what
   the rules say such an item may be squeezed to. Margins count. */
static int lay_grid_least(lctx *L, int k, const cstyle *st, const cstyle *own, int cw) {
    int m;
    if (own->clip) m = 0;
    /* Percentage sizes refer to the final track, not the grid's
       entire width during intrinsic sizing. */
    else if (own->width >= 0 && !own->width_pct)
        m = own->width + (own->border_box ? 0 : own->pl + own->pr + own->bl + own->br);
    else if (own->min_width >= 0)
        m = own->min_width + (own->border_box ? 0 : own->pl + own->pr + own->bl + own->br);
    else {
        int h;
        if (own->width_pct && own->display == D_FLEX && !own->flex_wrap &&
            (own->flex_dir == FD_ROW || own->flex_dir == FD_ROW_REVERSE)) {
            /* Intrinsic width of a single-line menu. Measuring its 100%
               against one pixel shrinks adjacent links over each other. */
            int saved = L->flex_sized;
            L->flex_sized = k;
            m = lay_measure(L, k, st, cw, &h);
            L->flex_sized = saved;
        } else m = lay_measure(L, k, st, 1, &h);
        /* The measured reach already includes both outer margins. */
        return m > 0 ? m : 0;
    }
    m += (own->ml > 0 ? own->ml : 0) + (own->mr > 0 ? own->mr : 0);
    (void)cw;
    return m > 0 ? m : 0;
}


/* --- named areas ---------------------------------------------------------
 *
 * grid-template-areas draws the page as words, a row of names per string:
 * "head head" "side main" "foot foot". Each name is the rectangle its cells
 * make, and an item with that grid-area goes there, whatever order it was
 * written in. It is how a page's header, sidebar, article and footer are put
 * in their places, and poured into columns one each instead, an article
 * found itself in a column the width of a date. Items that name no area
 * follow on rows of their own, across the whole grid. */
#define LAY_AREAS 24
#define LAY_AREA_ROWS 16

typedef struct { char name[24]; int r0, r1, c0, c1; } larea;

/* The areas, from their text; how many there are, and the rows and columns
   the text has. */
static int lay_grid_areas(const char *p, larea *a, int *rows, int *cols) {
    int n = 0, r = 0;
    *rows = *cols = 0;
    while (*p && r < LAY_AREA_ROWS) {
        while (*p && *p != '"' && *p != '\'') p++;
        if (!*p) break;
        char q = *p++;
        int c = 0;
        while (*p && *p != q) {
            while (*p == ' ' || *p == '\t') p++;
            if (!*p || *p == q) break;
            char name[24];
            int k = 0;
            while (*p && *p != q && *p != ' ' && *p != '\t') { if (k < 23) name[k++] = *p; p++; }
            name[k] = 0;
            if (c < LAY_GRID_COLS && !(k == 1 && name[0] == '.') && name[0] != '.') {
                int f = -1;
                for (int i = 0; i < n; i++) if (w_same(a[i].name, name)) f = i;
                if (f < 0 && n < LAY_AREAS) {
                    f = n++;
                    w_copy(a[f].name, 24, name, 24);
                    a[f].r0 = a[f].r1 = r;
                    a[f].c0 = a[f].c1 = c;
                }
                if (f >= 0) {
                    if (r < a[f].r0) a[f].r0 = r;
                    if (r > a[f].r1) a[f].r1 = r;
                    if (c < a[f].c0) a[f].c0 = c;
                    if (c > a[f].c1) a[f].c1 = c;
                }
            }
            c++;
        }
        if (*p) p++;
        if (c > *cols) *cols = c;
        r++;
    }
    *rows = r;
    return n;
}

static void lay_grid_named(lctx *L, int node, const cstyle *st, int cx, int cw, int *y) {
    const ddoc *d = L->d;
    larea a[LAY_AREAS];
    int rows, cols;
    int na = lay_grid_areas(st->grid_areas, a, &rows, &cols);
    int gap = st->gap > 0 ? st->gap : 0;
    int rgap = st->row_gap > 0 ? st->row_gap : 0;
    int width[LAY_GRID_COLS];
    int n = lay_grid_columns(L, st, cw, gap, width);
    /* Fewer columns given than the areas draw: the rest share what is left. */
    if (n < cols) {
        int used = gap * (cols - 1);
        for (int c = 0; c < n; c++) used += width[c];
        if (!st->grid_cols) { used = gap * (cols - 1); n = 0; }
        int each = (cw - used) / (cols - n);
        for (int c = n; c < cols; c++) width[c] = each > 1 ? each : 1;
        n = cols;
    }
    int colx[LAY_GRID_COLS + 1];
    colx[0] = cx;
    for (int c = 0; c < n; c++) colx[c + 1] = colx[c] + width[c] + gap;

    int rowtop[LAY_AREA_ROWS + 1], endbot[LAY_AREA_ROWS];
    rowtop[0] = *y;
    for (int r = 0; r < rows; r++) endbot[r] = -1;
    for (int r = 0; r < rows; r++) {
        for (int k = d->nodes[node].first; k >= 0; k = d->nodes[k].next) {
            if (d->nodes[k].kind != DN_ELEMENT) continue;
            cstyle own;
            lay_style(L, k, st, &own, cw);
            if (own.display == D_NONE || !own.garea) continue;
            char name[24];
            int q = 0;
            for (const char *t = own.garea; *t && *t != ' ' && *t != '/' && q < 23; t++)
                name[q++] = *t;
            name[q] = 0;
            int f = -1;
            for (int i = 0; i < na; i++) if (w_same(a[i].name, name)) f = i;
            if (f < 0 || a[f].r0 != r) continue;
            /* Laid out on the row it starts on; it holds up the row it ends on. */
            int c1 = a[f].c1 < n ? a[f].c1 : n - 1;
            int x = colx[a[f].c0], w = colx[c1 + 1] - gap - x, cy = rowtop[r], al;
            if (lay_grid_across(L, k, st, st, &x, &w, &al)) L->flex_sized = k;
            lay_block(L, k, st, x, w, &cy);
            L->flex_sized = -1;
            if (cy > endbot[a[f].r1]) endbot[a[f].r1] = cy;
        }
        rowtop[r + 1] = endbot[r] > rowtop[r] ? endbot[r] + rgap : rowtop[r];
    }
    int yy = rowtop[rows];
    if (yy > *y) yy -= rgap;

    /* What names no area, on rows of its own below. */
    for (int k = d->nodes[node].first; k >= 0; k = d->nodes[k].next) {
        if (d->nodes[k].kind != DN_ELEMENT) continue;
        cstyle own;
        lay_style(L, k, st, &own, cw);
        if (own.display == D_NONE) continue;
        int f = -1;
        if (own.garea) {
            char name[24];
            int q = 0;
            for (const char *t = own.garea; *t && *t != ' ' && *t != '/' && q < 23; t++)
                name[q++] = *t;
            name[q] = 0;
            for (int i = 0; i < na; i++) if (w_same(a[i].name, name)) f = i;
        }
        if (f >= 0) continue;
        if (yy > *y) yy += rgap;
        lay_block(L, k, st, cx, cw, &yy);
    }
    *y = yy;
}

/* A grid some of whose items name the row they are on, placed the way the
 * rules place them: those with a row first, where they say; then the rest in
 * order into the cells still free, from a cursor, a column earlier than the
 * cursor's starting the next row. Every item is measured at its columns'
 * width before any is laid out, since a row is as tall as its tallest item
 * and an item can be placed ahead of those written before it. The BBC's lead
 * story puts its picture on row 1 at column 9 and its words, which name no
 * row, in columns 1 to 8 beside it; row by row in order, the words went
 * under the picture. 1 when laid out; 0 when there were more items than the
 * records hold, and the caller goes row by row instead. */
#define LAY_GRID_ROWS 128

/* The rows' sizes, from grid-template-rows and grid-auto-rows, given how
   tall what is in each made it (rowh): a length is the row's height, a
   minmax's least a floor and its length a cap, and a share (fr, auto) or a
   percentage is worked out from the grid's own height when it has one and
   is what is in it when it has not. Rows the template names exist with
   nothing in them. Every row was as tall as what was in it. How many rows
   there are. */
static int lay_grid_rows(lctx *L, const cstyle *st, int gap, int *rowh, int nrows) {
    if (!st->grid_rows && !st->grid_auto_rows) return nrows;
    int H = st->height > 0 ? st->height : -1;
    int kind[LAY_GRID_COLS], val[LAY_GRID_COLS], mins[LAY_GRID_COLS], nt = 0;
    if (st->grid_rows) {
        /* The column reader, handed the rows: the same lengths, repeat()
           and minmax(), with the grid's height for its width. (Not by a
           copy of the style: a ring 3 program has no memcpy to copy it.) */
        nt = lay_grid_tracks(L, st, H > 0 ? H : 0, gap, 0, 1, kind, val, mins, 0, 0, 0);
    }
    int ak = GT_AUTO, av = 0, am = 0;
    if (st->grid_auto_rows) lay_grid_track(st->grid_auto_rows, st, L->root_px, H > 0 ? H : 0, 1, &ak, &av, &am);
    if (ak == GT_MIN_FR) ak = GT_FR;
    if (nt > nrows) {
        for (int i = nrows; i < nt && i < LAY_GRID_ROWS; i++) rowh[i] = 0;
        nrows = nt < LAY_GRID_ROWS ? nt : LAY_GRID_ROWS;
    }
    int fixed = gap * (nrows > 0 ? nrows - 1 : 0), shares = 0;
    for (int i = 0; i < nrows; i++) {
        int k = i < nt ? kind[i] : ak, v = i < nt ? val[i] : av, m = i < nt ? mins[i] : am;
        if (k == GT_PX) rowh[i] = v;
        else if (k == GT_PCT) { if (H > 0) rowh[i] = v * H / 100; }
        else if (k == GT_CAP) { if (rowh[i] > v) rowh[i] = v; if (rowh[i] < m) rowh[i] = m; }
        else { if (rowh[i] < m) rowh[i] = m; if (k == GT_FR) shares += v; }
        if (k != GT_FR) fixed += rowh[i];
    }
    if (H > 0 && shares > 0) {
        int left = H - fixed;
        for (int i = 0; i < nrows; i++) {
            int k = i < nt ? kind[i] : ak, v = i < nt ? val[i] : av;
            if (k != GT_FR) continue;
            int share = left > 0 ? (int)((long long)left * v / shares) : 0;
            if (share > rowh[i]) rowh[i] = share;
        }
    }
    return nrows;
}

/* How many rows grid-template-rows writes out, which a negative row line
   counts back from: NPR's card pictures are grid-row: 1 / -1, the height of
   the card, and with nothing to count back from they took the first row,
   and the headline beside them went below. */
static int lay_grid_explicit_rows(lctx *L, const cstyle *st, int gap) {
    if (!st->grid_rows) return 0;
    int kind[LAY_GRID_COLS], val[LAY_GRID_COLS], mins[LAY_GRID_COLS];
    int nt = lay_grid_tracks(L, st, st->height > 0 ? st->height : 0, gap, 0, 1, kind, val, mins, 0, 0, 0);
    return nt;
}

#define LAY_GPOOL 12288
static int lay_gpool[LAY_GPOOL];
static int lay_gpool_top;

static int lay_grid_free(const unsigned *occ, int r, int rs, int c, int cs) {
    unsigned mask = cs >= 32 ? 0xFFFFFFFFu : ((1u << cs) - 1) << c;
    for (int i = r; i < r + rs; i++) {
        if (i >= LAY_GRID_ROWS) return 0;
        if (occ[i] & mask) return 0;
    }
    return 1;
}

static void lay_grid_take(unsigned *occ, int r, int rs, int c, int cs) {
    unsigned mask = cs >= 32 ? 0xFFFFFFFFu : ((1u << cs) - 1) << c;
    for (int i = r; i < r + rs && i < LAY_GRID_ROWS; i++) occ[i] |= mask;
}

enum { GR_NODE, GR_PAR, GR_C0, GR_CS, GR_R0, GR_RS, GR_H, GR_ROW, GR_N };

static int lay_grid_placed(lctx *L, int node, const cstyle *st, int cw, int ncols,
                           const int *colx, int gap, const lgline *names, int nn, int *y) {
    int rgap = st->row_gap > 0 ? st->row_gap : 0;
    litems it;
    int k, from, positioned, n = 0;
    int *rec = lay_gpool + lay_gpool_top;
    int room = (LAY_GPOOL - lay_gpool_top) / GR_N;
    int erows = lay_grid_explicit_rows(L, st, rgap);
    lay_items_start(L, &it, node, st);
    while ((k = lay_items_next(L, &it, cw, &from, &positioned)) >= 0) {
        if (positioned) continue;
        if (n >= room) return 0;
        int *r = rec + n * GR_N;
        cstyle own, pb;
        lay_style(L, k, lay_item_parent(L, st, from, cw, &pb), &own, cw);
        lslice part[4];
        lay_grid_parts(&own, part);
        int c0 = -1, cs = 1, r0 = -1, rs = 1;
        if (!lay_grid_axis(part[1], part[3], ncols, names, nn, &c0, &cs)) c0 = -1;
        if (!lay_grid_axis(part[0], part[2], erows, 0, 0, &r0, &rs)) r0 = -1;
        if (cs > ncols) cs = ncols;
        if (c0 >= ncols) c0 = ncols - 1;
        if (c0 >= 0 && c0 + cs > ncols) cs = ncols - c0;
        if (r0 >= LAY_GRID_ROWS) r0 = LAY_GRID_ROWS - 1;
        if (rs > LAY_GRID_ROWS) rs = LAY_GRID_ROWS;
        r[GR_NODE] = k; r[GR_PAR] = from;
        r[GR_C0] = c0; r[GR_CS] = cs; r[GR_R0] = r0; r[GR_RS] = rs;
        r[GR_H] = 0; r[GR_ROW] = r0 >= 0;
        n++;
    }
    lay_gpool_top += n * GR_N;

    unsigned occ[LAY_GRID_ROWS];
    for (int i = 0; i < LAY_GRID_ROWS; i++) occ[i] = 0;
    for (int i = 0; i < n; i++) {
        int *r = rec + i * GR_N;
        if (!r[GR_ROW]) continue;
        if (r[GR_C0] < 0) {
            int c = 0;
            while (c + r[GR_CS] <= ncols && !lay_grid_free(occ, r[GR_R0], r[GR_RS], c, r[GR_CS])) c++;
            r[GR_C0] = c + r[GR_CS] <= ncols ? c : 0;
        }
        lay_grid_take(occ, r[GR_R0], r[GR_RS], r[GR_C0], r[GR_CS]);
    }
    int cr = 0, cc = 0;
    for (int i = 0; i < n; i++) {
        int *r = rec + i * GR_N;
        if (r[GR_ROW]) continue;
        int cs = r[GR_CS], rs = r[GR_RS];
        if (r[GR_C0] >= 0) {
            if (r[GR_C0] < cc) cr++;
            cc = r[GR_C0];
            while (cr < LAY_GRID_ROWS - 1 && !lay_grid_free(occ, cr, rs, cc, cs)) cr++;
        } else {
            for (;;) {
                if (cc + cs > ncols) { cc = 0; cr++; }
                if (cr >= LAY_GRID_ROWS - 1 || lay_grid_free(occ, cr, rs, cc, cs)) break;
                cc++;
            }
        }
        if (cr >= LAY_GRID_ROWS) cr = LAY_GRID_ROWS - 1;
        r[GR_C0] = cc;
        r[GR_R0] = cr;
        lay_grid_take(occ, cr, rs, cc, cs);
        cc += cs;
    }

    int nrows = 0;
    for (int i = 0; i < n; i++) {
        int *r = rec + i * GR_N;
        int w = colx[r[GR_C0] + r[GR_CS]] - gap - colx[r[GR_C0]], ax = 0, al;
        cstyle pb;
        const cstyle *ps = lay_item_parent(L, st, r[GR_PAR], cw, &pb);
        int h = 0;
        if (lay_grid_across(L, r[GR_NODE], ps, st, &ax, &w, &al)) L->flex_sized = r[GR_NODE];
        lay_measure(L, r[GR_NODE], ps, w, &h);
        L->flex_sized = -1;
        r[GR_H] = h;
        if (r[GR_R0] + r[GR_RS] > nrows) nrows = r[GR_R0] + r[GR_RS];
    }
    if (nrows > LAY_GRID_ROWS) nrows = LAY_GRID_ROWS;
    int rowh[LAY_GRID_ROWS], top[LAY_GRID_ROWS + 1];
    for (int i = 0; i < nrows; i++) rowh[i] = 0;
    for (int i = 0; i < n; i++) {
        int *r = rec + i * GR_N;
        if (r[GR_RS] == 1 && r[GR_R0] < nrows && r[GR_H] > rowh[r[GR_R0]]) rowh[r[GR_R0]] = r[GR_H];
    }
    for (int i = 0; i < n; i++) {
        int *r = rec + i * GR_N;
        if (r[GR_RS] <= 1) continue;
        int last = r[GR_R0] + r[GR_RS] - 1;
        if (last >= nrows) last = nrows - 1;
        int total = rgap * (last - r[GR_R0]);
        for (int j = r[GR_R0]; j <= last; j++) total += rowh[j];
        if (r[GR_H] > total) rowh[last] += r[GR_H] - total;
    }
    nrows = lay_grid_rows(L, st, rgap, rowh, nrows);
    top[0] = *y;
    for (int i = 0; i < nrows; i++) top[i + 1] = top[i] + rowh[i] + rgap;

    for (int i = 0; i < n; i++) {
        int *r = rec + i * GR_N;
        int x = colx[r[GR_C0]], w = colx[r[GR_C0] + r[GR_CS]] - gap - x;
        int last = r[GR_R0] + r[GR_RS];
        if (last > nrows) last = nrows;
        int area = top[last] - rgap - top[r[GR_R0]];
        cstyle pb;
        const cstyle *ps = lay_item_parent(L, st, r[GR_PAR], cw, &pb);
        int first = L->out->nitems, cy = top[r[GR_R0]], al;
        if (lay_grid_across(L, r[GR_NODE], ps, st, &x, &w, &al)) L->flex_sized = r[GR_NODE];
        lay_block(L, r[GR_NODE], ps, x, w, &cy);
        L->flex_sized = -1;
        int got = cy - top[r[GR_R0]];
        int dy = al == AI_CENTER ? (area - got) / 2 : al == AI_END ? area - got : 0;
        if (dy > 0)
            for (int j = first; j < L->out->nitems; j++) L->out->items[j].y += dy;
        lay_stretch(L, r[GR_NODE], ps, cw, st->align_items, first, L->out->nitems, area - got);
    }
    lay_gpool_top -= n * GR_N;
    if (nrows) *y = top[nrows] - rgap;
    return 1;
}

static void lay_grid(lctx *L, int node, const cstyle *st, int cx, int cw, int *y) {
    if (st->grid_areas) { lay_grid_named(L, node, st, cx, cw, y); return; }
    int gap = st->gap > 0 ? st->gap : 0;
    int rgap = st->row_gap > 0 ? st->row_gap : 0;
    int width[LAY_GRID_COLS];

    /* The items (lay_items_next: a display: contents child's own children
       in its place), counted for a grid that makes a column for each; one
       positioned absolutely is laid out on its own, from the grid's top.
       Then the least each column's items can be drawn in. */
    int nitems = 0, top0 = *y;
    litems it;
    int k, from, positioned;
    lay_items_start(L, &it, node, st);
    while ((k = lay_items_next(L, &it, cw, &from, &positioned)) >= 0) {
        if (positioned) {
            cstyle pb;
            int yy = top0;
            lay_block(L, k, lay_item_parent(L, st, from, cw, &pb), cx, cw, &yy);
            continue;
        }
        nitems++;
    }
    int kind[LAY_GRID_COLS], val[LAY_GRID_COLS], base[LAY_GRID_COLS];
    lgline names[LAY_GRID_NAMES];
    int nnames = 0;
    u32 empty = 0;
    int ncols = lay_grid_tracks(L, st, cw, gap, nitems, 0, kind, val, base, names, &nnames, &empty);
    if (ncols == 0) { ncols = 1; kind[0] = GT_PX; val[0] = cw; base[0] = 0; }
    if (ncols==1 && kind[0]==GT_MIN_FR) kind[0]=GT_FR;
    /* A floated badge or a tightly packed group of controls gets its
       width from its contents. Spreading its columns across the trial
       width before measuring it reserves half a line for a small icon. */
    int packed=st->justify==JC_CENTER || st->justify==JC_END ||
               (L->measuring && st->width<0);
    if (ncols>1 || kind[0]==GT_MIN_CONTENT || kind[0]==GT_MAX_CONTENT ||
        (packed && kind[0]==GT_AUTO)) {
        int preferred[LAY_GRID_COLS], has_share=0;
        for (int c = 0; c < ncols; c++) {
            preferred[c] = 0;
            if (kind[c]==GT_FR || kind[c]==GT_MIN_FR) has_share=1;
        }
        int col = 0, most = 0;
        lay_items_start(L, &it, node, st);
        while ((k = lay_items_next(L, &it, cw, &from, &positioned)) >= 0) {
            if (positioned) continue;
            cstyle own, pb;
            const cstyle *ps = lay_item_parent(L, st, from, cw, &pb);
            lay_style(L, k, ps, &own, cw);
            int span = own.gspan < 0 ? ncols : own.gspan > 0 ? own.gspan : 1;
            if (span > ncols) span = ncols;
            int c0, xs;
            if (lay_grid_place(&own, ncols, names, nnames, &c0, &xs)) { col = c0; span = xs; }
            else if (xs > 1 && own.gspan == 0) span = xs;
            if (col + span > ncols) col = 0;
            /* Keep line numbers stable. A spanned track is occupied too.
               Explicit rows use the separate two-dimensional placer. */
            if (empty) {
                lslice part[4];
                lay_grid_parts(&own, part);
                int row, rows;
                if (lay_grid_axis(part[0], part[2], 0, 0, 0, &row, &rows)) empty = 0;
                for (int j = col; j < col + span; j++) empty &= ~(1u << j);
            }
            if (span == 1) {
                int m = lay_grid_least(L, k, ps, &own, cw);
                int track=kind[col];
                if ((track==GT_FR || track==GT_AUTO || track==GT_MIN_CONTENT ||
                     track==GT_MAX_CONTENT) && m>base[col]) base[col]=m;
                /* An auto track beside a flexible track grows toward its
                   preferred width before fr units share the remainder.
                   A one-pixel probe finds the minimum, which may be just
                   one letter for an overflow-wrap:anywhere label. */
                if (track==GT_MAX_CONTENT || (track==GT_AUTO && (has_share || packed))) {
                    int h, saved = L->flex_sized;
                    if (own.width_pct) L->flex_sized = k;
                    int fit = lay_measure(L,k,ps,track==GT_MAX_CONTENT ? 16384 : cw,&h);
                    L->flex_sized = saved;
                    if (fit > preferred[col]) preferred[col] = fit;
                }
                if (m > most) most = m;
            }
            col += span;
        }
        int fractional = 0;
        for (int c = 0; c < ncols; c++) {
            if (kind[c] == GT_MIN_FR) kind[c] = GT_FR;
            if (empty & (1u << c)) kind[c] = GT_EMPTY;
            else if (kind[c]==GT_MIN_CONTENT || kind[c]==GT_MAX_CONTENT) {
                val[c]=kind[c]==GT_MAX_CONTENT && preferred[c]>base[c] ? preferred[c] : base[c];
                kind[c]=GT_PX;
            } else if (kind[c] == GT_FR) fractional = 1;
        }
        for (int c = 0; c < ncols; c++) if (kind[c] == GT_AUTO) {
            if (!fractional && !packed) kind[c] = GT_FR;
            else if (preferred[c] > base[c]) { kind[c] = GT_CAP; val[c] = preferred[c]; }
            else { kind[c] = GT_PX; val[c] = base[c]; }
        }
        lay_grid_share(cw, gap, ncols, kind, val, base, width);

        /* One that would scroll sideways cannot be scrolled inside a page
           here, so, like a scrolling flex row, it wraps: as many columns
           as fit, each at least as wide as its widest item, and the rest
           of the items on the rows below. */
        if (st->clip == 2) {
            int k = ncols;
            while (k > 1) {
                int t = gap * (k - 1);
                for (int c = 0; c < k; c++) t += kind[c] == GT_EMPTY ? -gap : width[c];
                if (t <= cw) break;
                k--;
            }
            if (k < ncols) {
                for (int c = 0; c < k; c++) if (kind[c] == GT_FR && base[c] < most) base[c] = most;
                ncols = k;
                lay_grid_share(cw, gap, ncols, kind, val, base, width);
            }
        }
    } else {
        if (kind[0]==GT_AUTO) kind[0]=GT_FR;
        lay_grid_share(cw, gap, ncols, kind, val, base, width);
    }
    int colx[LAY_GRID_COLS + 1];
    colx[0] = cx;
    for (int c = 0; c < ncols; c++)
        colx[c + 1] = colx[c] + (kind[c] == GT_EMPTY ? 0 : width[c] + gap);

    if (!L->measuring && (st->justify==JC_CENTER || st->justify==JC_END)) {
        int spare=cw-(colx[ncols]-cx-gap);
        if (spare>0) {
            int shift=st->justify==JC_CENTER ? spare/2 : spare;
            for (int c=0;c<=ncols;c++) colx[c]+=shift;
        }
    }

    /* An item that names its row needs the grid placed properly; without
       one, row by row in order is the same answer at half the work. */
    int named_row = 0;
    lay_items_start(L, &it, node, st);
    while (!named_row && (k = lay_items_next(L, &it, cw, &from, &positioned)) >= 0) {
        if (positioned) continue;
        cstyle own, pb;
        lay_style(L, k, lay_item_parent(L, st, from, cw, &pb), &own, cw);
        lslice part[4];
        lay_grid_parts(&own, part);
        int r0, rs;
        if (lay_grid_axis(part[0], part[2], 0, 0, 0, &r0, &rs)) named_row = 1;
    }
    /* Rows given sizes need the whole table of rows too (lay_grid_rows). */
    if ((named_row || st->grid_rows || st->grid_auto_rows)
        && lay_grid_placed(L, node, st, cw, ncols, colx, gap, names, nnames, y)) return;

    struct { int first, end, h, node, from, al; } row[LAY_GRID_COLS];
    int nrow = 0, col = 0, top = *y, rowh = 0, any = 0, start = *y;
    lay_items_start(L, &it, node, st);
    for (;;) {
        k = lay_items_next(L, &it, cw, &from, &positioned);
        if (k >= 0 && positioned) continue;
        int last = k < 0;
        int span = 1, placed_at = -1;
        cstyle own, pb;
        const cstyle *ps = st;
        if (!last) {
            ps = lay_item_parent(L, st, from, cw, &pb);
            lay_style(L, k, ps, &own, cw);
            span = own.gspan < 0 ? ncols : own.gspan > 0 ? own.gspan : 1;
            if (span > ncols) span = ncols;
            int xs;
            if (lay_grid_place(&own, ncols, names, nnames, &placed_at, &xs)) span = xs;
            else if (xs > 1 && own.gspan == 0) span = xs;
        }
        /* A row is finished by the item that will not fit on it, one placed
           in a column the row has already passed, or the end: every item on
           it is then lined up against the tallest. */
        if (nrow && (last || col + span > ncols || (placed_at >= 0 && placed_at < col))) {
            /* The only row stretches to the grid's height, as a row of auto
               height does: `display: grid; place-items: center` in a box a
               window high is how a page centres what is in it, and it sat
               at the top. */
            if (last && top == start) {
                int fill = lay_inner_height(st);
                /* In a positioned header an oversized logo must not push
                   the other cells below a single, explicitly sized row. */
                if (fill > rowh || (st->height >= 0 && fill > 0 && L->pos_id)) rowh = fill;
            }
            for (int i = 0; i < nrow; i++) {
                int dy = row[i].al == AI_CENTER ? (rowh - row[i].h) / 2
                       : row[i].al == AI_END ? rowh - row[i].h : 0;
                if (dy)
                    for (int j = row[i].first; j < row[i].end; j++) L->out->items[j].y += dy;
                cstyle sb;
                lay_stretch(L, row[i].node, lay_item_parent(L, st, row[i].from, cw, &sb), cw, st->align_items,
                            row[i].first, row[i].end, rowh - row[i].h);
            }
            top += rowh + rgap;
            rowh = 0;
            nrow = 0;
            col = 0;
        }
        if (last) break;
        if (placed_at >= 0) col = placed_at;
        if (col + span > ncols) col = ncols - span > 0 ? ncols - span : 0;
        int x = colx[col];
        int w = colx[col + span] - gap - x;
        int first = L->out->nitems, cy = top, al;
        if (lay_grid_across(L, k, ps, st, &x, &w, &al)) L->flex_sized = k;
        lay_block(L, k, ps, x, w, &cy);
        L->flex_sized = -1;
        if (nrow < LAY_GRID_COLS) {
            row[nrow].first = first;
            row[nrow].end = L->out->nitems;
            row[nrow].h = cy - top;
            row[nrow].node = k;
            row[nrow].from = from;
            row[nrow].al = al;
            nrow++;
        }
        if (cy - top > rowh) rowh = cy - top;
        col += span;
        any = 1;
    }
    *y = any ? top - rgap : top;
}

/* The body: a box laid out where it was told, in the flow. */
static void lay_block_placed(lctx *L, int node, const cstyle *parent, int x,
                             int avail, int *y);

/* --- where a box actually goes -------------------------------------------
 *
 * Three answers, and the difference between them is what half the layouts on
 * the web are built out of.
 *
 * static is the flow, and is everything below this function.
 *
 * relative is the flow, drawn somewhere else. The space it would have taken
 * is still taken -- nothing moves up to fill it -- so this lays it out
 * normally and then shifts the items it produced. That is also why
 * `position: relative` with no offsets is the commonest declaration on the
 * web: it changes nothing about the element and makes it the thing its
 * absolutely positioned children are measured from.
 *
 * absolute is out of the flow entirely: measured from the nearest positioned
 * ancestor, and taking no space where it was written, so whatever follows it
 * closes up as though it were not there.
 *
 * fixed is measured from the page rather than the window, which is not what
 * fixed means -- a fixed banner should stay put while the page scrolls under
 * it, and this one scrolls away with everything else. It is the closer of
 * the two wrong answers: the other is to leave it in the flow, which puts a
 * navigation bar in the middle of the text it was meant to sit above.
 */
/* A transform's translation, done once the box is laid out and its size
 * is known: its items moved together, by pixels and by a share of its own
 * width and height. It is how a dialog is centred (left: 50% and then back
 * by half itself) and how a menu that slides in is kept out of sight
 * (translateX(-100%)); read past, the dialog sat half off its place and the
 * closed menu lay over the page. The share is of the box as laid out: of
 * its items instead, a box that draws nothing of its own was as wide as its
 * words, and DuckDuckGo's closed menu, 18em wide, moved by a word's width
 * and stood at the window's edge. */
static void lay_translate(lctx *L, int node, const cstyle *st, int first) {
    if (!st->tx_px && !st->ty_px && !st->tx_pct && !st->ty_pct) return;
    int w = 0, h = 0;
    if (L->box_node == node) {
        w = L->box_w;
        h = L->box_h;
    } else if (first < L->out->nitems && L->out->items[first].node == node
        && (L->out->items[first].kind == LK_BOX || L->out->items[first].kind == LK_EDGE)) {
        w = L->out->items[first].w;
        h = L->out->items[first].h;
    } else {
        int x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
        for (int i = first; i < L->out->nitems; i++) {
            const litem *it = &L->out->items[i];
            if (it->x < x0) x0 = it->x;
            if (it->y < y0) y0 = it->y;
            if (it->x + it->w > x1) x1 = it->x + it->w;
            if (it->y + it->h > y1) y1 = it->y + it->h;
        }
        if (x1 > x0) { w = x1 - x0; h = y1 - y0; }
    }
    int dx = st->tx_px + st->tx_pct * w / 100;
    int dy = st->ty_px + st->ty_pct * h / 100;
    if (!dx && !dy) return;
    for (int i = first; i < L->out->nitems; i++) {
        L->out->items[i].x += dx;
        L->out->items[i].y += dy;
    }
}

static void lay_block(lctx *L, int node, const cstyle *parent, int x,
                      int avail, int *y) {
    L->out->laid++;
    /* Words that are an item of a row or a grid: a line of them, as wide as
       the item was made. */
    if (L->d->nodes[node].kind != DN_ELEMENT) {
        lay_line_start(L, *y, x, avail, parent->align);
        lay_inline(L, node, parent, y);
        lay_line_end(L, y);
        return;
    }
    cstyle probe;
    lay_style(L, node, parent, &probe, avail);
    if (probe.display == D_NONE) return;
    if (!probe.visible && !lay_show_hidden) return;
    if (lay_unseen(&probe)) return;
    int moved_from = L->out->nitems;

    /* A flex or grid item is never floated: the standard sets float aside
       for one. Floated anyway, it was laid out as a float, as wide as what it
       held, in the place its row had given it: the Sydney Morning Herald's
       story tiles, float: left and flex: auto, were each 66 pixels wide in
       a row of thirds, their headlines a letter or two to a line. */
    int in_row = parent && (parent->display == D_FLEX || parent->display == D_INLINE_FLEX
                            || parent->display == D_GRID);
    if (probe.floated && L->floating != node && probe.position != POS_ABSOLUTE
        && probe.position != POS_FIXED && !in_row) {
        lay_float(L, node, parent, x, avail, *y);
        return;
    }

    int z_was = L->z_ctx, zr_was = L->z_real;
    unsigned char zl_was = L->z_layer;
    if (probe.position == POS_ABSOLUTE || probe.position == POS_FIXED) {
        if (node == L->abs_sizing) {
            lay_block_placed(L, node, parent, x, avail, y);
            return;
        }
        int zc = lay_z_enter(L, node, &probe);
        int keep = *y;
        /* A fixed box's box is the window, not the positioned box round it:
           W3Schools' subject bar, fixed at top: 56px, was drawn 113 pixels
           down, where the box round it was. */
        int fixed = probe.position == POS_FIXED;
        int cbx = fixed ? 0 : L->pos_x, cby = fixed ? 0 : L->pos_y;
        int cbw = fixed && css_view_w > 0 ? css_view_w : L->pos_w;
        int aw = cbw > 0 ? cbw : avail;
        if (aw != avail) lay_style(L, node, parent, &probe, aw);
        /* With no width and not both sides given, as wide as what is in it,
           up to the room between where it starts and its box's far side, as
           a browser shrinks one to fit. It was as wide as the room: a label
           of an icon at the corner of a picture was a bar across the whole
           picture (bbc.com's play labels), and a box put at the right by
           right: 0 started at its box's left. */
        int lft = probe.left != CSS_AUTO_OFF, rgt = probe.right_off != CSS_AUTO_OFF, fit = -1;
        if (probe.width < 0 && !(lft && rgt) && !L->measuring) {
            int room0 = lft ? aw - probe.left : rgt ? aw - probe.right_off : (cbx + aw) - x;
            if (room0 > 0) {
                int held = L->abs_sizing, h = 0;
                L->abs_sizing = node;
                fit = lay_measure(L, node, parent, room0, &h);
                L->abs_sizing = held;
                if (fit > room0) fit = room0;
                if (fit <= 0) fit = -1;
            }
        }
        int bw = probe.width >= 0 ? probe.width : fit >= 0 ? fit : aw;
        /* Placed by its right side, it is as wide as its limits and its frame
           make it: go.dev's drawer is 85% wide up to 27rem at right: 0, and
           placed by the 85% it sat a third of the window short of the edge
           its translate moves it past, over the page. */
        if (probe.width >= 0) {
            if (probe.max_width >= 0 && bw > probe.max_width) bw = probe.max_width;
            if (probe.min_width >= 0 && bw < probe.min_width) bw = probe.min_width;
            if (!probe.border_box) bw += probe.pl + probe.pr + probe.bl + probe.br;
        }

        /* Its margins, which a box with a width of its own is placed inside
           of: the margin box's right side is what right: puts at the offset
           (a margin-right of 10 at right: 0 left the box 10 too far right),
           and the room it is given holds them (a margin-left of 20 took 20
           from a box 40 wide). A width it was measured to has them already. */
        int hmargins = probe.width < 0 ? 0
                     : (probe.ml == CSS_AUTO_OFF ? 0 : probe.ml) + (probe.mr == CSS_AUTO_OFF ? 0 : probe.mr);
        int ax = *y >= 0 ? x : x;              /* where the flow left it */
        if (probe.left != CSS_AUTO_OFF) ax = cbx + probe.left;
        else if (probe.right_off != CSS_AUTO_OFF)
            ax = cbx + aw - probe.right_off - bw - hmargins;
        /* Both sides, a width and auto margins: the margins share what is
           left between the sides, so margin: 0 auto centres it, as
           Engadget centres its name in its header (left: 0, right: 0); one
           auto margin takes it all. It sat at the left. */
        if (probe.width >= 0 && lft && rgt && (probe.ml == CSS_AUTO_OFF || probe.mr == CSS_AUTO_OFF)) {
            int spare = aw - probe.left - probe.right_off - bw - hmargins;
            if (spare > 0) ax += probe.ml != CSS_AUTO_OFF ? 0 : probe.mr != CSS_AUTO_OFF ? spare : spare / 2;
        }

        /* A top is an offset from the containing block's top, which is
           known. A bottom is an offset from its bottom, which is not until
           everything inside it has been laid out, this box included: so a
           box with only a bottom is laid out where the flow put it and
           noted, and moved when its containing box's height is settled
           (lay_block). Against the page itself it stays where the flow put
           it, as it did: computing it from the top instead put a footer
           pinned to the bottom of the page above the top of it. */
        int ay = *y;
        if (probe.top != CSS_AUTO_OFF) ay = cby + probe.top;
        int by_bottom = probe.top == CSS_AUTO_OFF && probe.bottom != CSS_AUTO_OFF && L->pos_id && !fixed
                        && !L->measuring && L->nbots < LAY_BOTTOMS;

        /* A percentage is worked out again from the room it is given, so it
           is given its box's width; anything else the width it was placed by. */
        int room = probe.width < 0 ? (fit >= 0 ? fit : (cbx + aw) - ax) : probe.width_pct ? aw : bw + hmargins;
        /* Both sides given and no width: as wide as lies between them, as an
           overlay written inset: 0 is. */
        if (probe.width < 0 && probe.left != CSS_AUTO_OFF && probe.right_off != CSS_AUTO_OFF)
            room -= probe.right_off;
        if (room < 16 && fit < 0) room = 16;

        /* Against the window itself, with a top and a bottom and no height,
           it is as tall as the window leaves between them, as a box inside a
           positioned one is once that one's height is known (lay_block):
           OpenStreetMap's map is a flex item stretched across a box at top:
           55px and bottom: 0, and with no height that box gave the map none.
           (A fixed one is left as it was: overlays a page has not taken away
           would cover the first screen.) */
        if (!L->pos_id && !fixed && !L->measuring && probe.height < 0 && !probe.height_pct
            && probe.top != CSS_AUTO_OFF && probe.bottom != CSS_AUTO_OFF && css_view_h > 0) {
            int h = css_view_h - probe.top - probe.bottom
                  - (probe.mt == CSS_AUTO_OFF ? 0 : probe.mt) - (probe.mb == CSS_AUTO_OFF ? 0 : probe.mb);
            L->force_node = node;
            L->force_h = h > 0 ? h : 0;
        }
        int sub = ay, held_reach = L->measure_right;
        if (fit >= 0) L->flex_sized = node;     /* that width is its own */
        lay_block_placed(L, node, parent, ax, room, &sub);
        if (L->force_node == node) L->force_node = -1;
        if (L->flex_sized == node) L->flex_sized = -1;
        /* A fixed box with only a bottom stands that far above the foot of
           the window, as the page first shows: Wikipedia's appeal, cookie
           notices and an app's bar wait at the bottom of the first screen,
           and were drawn where the flow left them, often at the end of the
           page. (Fixed boxes still scroll with the page here.) */
        if (fixed && probe.top == CSS_AUTO_OFF && probe.bottom != CSS_AUTO_OFF && css_view_h > 0 && !L->measuring) {
            int dy = css_view_h - probe.bottom - (sub - ay) - ay;
            if (dy)
                for (int i = moved_from; i < L->out->nitems; i++) L->out->items[i].y += dy;
        }
        *y = keep;                             /* it took no space */
        /* Out of the flow, it is no part of how wide what holds it is: a
           measurement leaves it out, as a browser's does. Counted, a button
           put at the right of dev.to's search field made the field as wide
           as its row, and the row squeezed everything beside it. */
        if (L->measuring) {
            for (int i = moved_from; i < L->out->nitems; i++) {
                L->out->items[i].x = 0;
                L->out->items[i].w = 0;
            }
            L->measure_right = held_reach;
        }
        if (!L->measuring) lay_translate(L, node, &probe, moved_from);
        if (!L->measuring && L->d->npop && moved_from<L->out->nitems) {
            int slot=dom_pop_slot(L->d,node);
            if (slot>=0 && L->out->npopup<32) {
                lpopup *p=L->out->popup+L->out->npopup++;
                p->first=moved_from; p->end=L->out->nitems;
                p->source=L->d->pop_source[slot]; p->width=css_view_w;
            }
        }
        if (by_bottom) {
            int b = L->nbots++;
            L->bot_first[b] = moved_from;
            L->bot_end[b] = L->out->nitems;
            L->bot_top[b] = ay;
            L->bot_h[b] = sub - ay;
            L->bot_off[b] = probe.bottom;
        }
        /* One whose height its box's decides, noted to be laid out again
           when that is known: the picture filling a box whose height a
           padding gives it (padding-bottom: 56.25%, the picture inset: 0) had
           no height at all, and every such thumbnail drew nothing. */
        /* And one placed by a percentage of that height. */
        if (L->pos_id && !fixed && !L->measuring && node != L->relaying && L->nrl < LAY_RELAYS
            && (probe.off_pct || (probe.height < 0
                && (probe.height_pct || (probe.top != CSS_AUTO_OFF && probe.bottom != CSS_AUTO_OFF))))) {
            int r = L->nrl++;
            L->rl_node[r] = node;
            L->rl_x[r] = x;
            L->rl_avail[r] = avail;
            L->rl_y[r] = keep;
            L->rl_first[r] = moved_from;
            L->rl_end[r] = L->out->nitems;
        }
        lay_z_leave(L, zc, moved_from, z_was, zr_was, zl_was);
        return;
    }

    if (probe.position == POS_STICKY) {
        int zc = lay_z_enter(L, node, &probe);
        ldoc *out = L->out;
        lsticky *pin = 0;
        if (zc >= 0 && out->nsticky < LAY_STICKY &&
            (probe.top != CSS_AUTO_OFF || probe.bottom != CSS_AUTO_OFF)) {
            pin = &out->sticky[out->nsticky++];
            pin->context = zc;
            pin->first = moved_from;
            pin->top = probe.top;
            pin->bottom = probe.bottom;
            pin->parent = -1;
            pin->applied = 0;
            int parent_node = L->d->nodes[node].parent;
            for (int i = moved_from - 1; i >= 0 && parent_node >= 0; i--) {
                const litem *it = out->items+i;
                if (it->node == parent_node && (it->kind == LK_BOX || it->kind == LK_EDGE)) {
                    pin->parent = i;
                    break;
                }
            }
        }
        lay_block_placed(L, node, parent, x, avail, y);
        if (pin) pin->end = out->nitems;
        if (!L->measuring) lay_translate(L, node, &probe, moved_from);
        lay_z_leave(L, zc, moved_from, z_was, zr_was, zl_was);
        return;
    }

    if (probe.position == POS_RELATIVE) {
        int zc = lay_z_enter(L, node, &probe);
        int first = L->out->nitems;
        lay_block_placed(L, node, parent, x, avail, y);

        int dx = probe.left != CSS_AUTO_OFF ? probe.left
               : (probe.right_off != CSS_AUTO_OFF ? -probe.right_off : 0);
        int dy = probe.top != CSS_AUTO_OFF ? probe.top
               : (probe.bottom != CSS_AUTO_OFF ? -probe.bottom : 0);
        if (dx || dy)
            for (int i = first; i < L->out->nitems; i++) {
                L->out->items[i].x += dx;
                L->out->items[i].y += dy;
            }
        if (!L->measuring) lay_translate(L, node, &probe, moved_from);
        lay_z_leave(L, zc, moved_from, z_was, zr_was, zl_was);
        return;
    }

    /* z-index counts on an item of a row or a grid, positioned or not. */
    int zc = -1;
    if (probe.isolate || (probe.z_set && (parent->display == D_FLEX || parent->display == D_INLINE_FLEX || parent->display == D_GRID)))
        zc = lay_z_enter(L, node, &probe);
    lay_block_placed(L, node, parent, x, avail, y);
    if (!L->measuring) lay_translate(L, node, &probe, moved_from);
    if (zc >= 0) lay_z_leave(L, zc, moved_from, z_was, zr_was, zl_was);
}

static void lay_block_placed(lctx *L, int node, const cstyle *parent, int x,
                             int avail, int *y) {
    const ddoc *d = L->d;
    cstyle st;
    L->box_node = -1;
    lay_style(L, node, parent, &st, avail);
    if (st.display == D_NONE) return;
    if (!st.visible && !lay_show_hidden) return;
    if (L->force_node == node) {          /* the height its top and bottom leave it */
        st.height = (short)L->force_h;
        st.border_box = 1;
        L->force_node = -1;
    }

    if (st.clear) *y = lay_cleared(L, *y, st.clear, x, avail);
    lay_beside_floats(L, &st, &x, &avail, y);

    /* A picture or a drawing given a box of its own -- a flex item, a grid
       cell, something positioned -- is still a picture, drawn by the code
       that draws them, on a line of its own. As a box it had no children
       to lay out and came out as nothing, or, for a drawing, as its shapes
       laid out as though they were the page. */
    if (d->nodes[node].tag == T_IMG || d->nodes[node].tag == T_SVG || lay_painted(d->nodes[node].tag)
        || (d->nodes[node].tag != T_BUTTON && lay_control_kind(d, node) != CTL_NONE)) {
        /* With its own margins above and below, and centred by auto ones
           at its sides (img { display: block; margin: 0 auto }). */
        *y += st.mt == CSS_AUTO_OFF ? 0 : st.mt;
        int centre = st.ml == CSS_AUTO_OFF && st.mr == CSS_AUTO_OFF;
        lay_line_start(L, *y, x, avail, centre ? A_CENTER : A_LEFT);
        lay_inline(L, node, parent, y);
        lay_line_end(L, y);
        *y += st.mb == CSS_AUTO_OFF ? 0 : st.mb;
        return;
    }

    int ml = st.ml == CSS_AUTO_OFF ? 0 : st.ml;
    int mr = st.mr == CSS_AUTO_OFF ? 0 : st.mr;
    /* In a narrow flex row a square mask sized to cover can be cropped
       down to two dots. Use its symmetric spacing before losing the
       middle of the icon, keeping the same total footprint. */
    if (!L->measuring && L->flex_sized==node &&
        (parent->display==D_FLEX || parent->display==D_INLINE_FLEX) &&
        st.bg_mask && st.bg_fit==1 && st.width>0 && st.width==st.height &&
        ml>0 && ml==mr && avail-ml-mr<st.width && L->d->nodes[node].first<0)
        ml=mr=avail>st.width ? (avail-st.width)/2 : 0;
    int box_w = avail - ml - mr;

    /* What a width means.
     *
       With border-box it is the whole box, so the padding and borders come
       out of it; with content-box, the default nobody wants, it is what is
       left after them. A browser that ignores box-sizing lays out every
       page written this decade too wide, and the error compounds at every
       level of nesting because each child is given its parent's wrong
       width to work from. */
    /* box_w below is the border box -- the whole thing, padding and borders
       included -- so border-box needs no adjusting and content-box is the
       one that has to grow by its frame. Written the other way round first,
       which made a content-box div come out exactly its frame too narrow
       and a border-box one exactly its frame too wide. */
    int frame = st.pl + st.pr + st.bl + st.br;
    int want = st.width;
    if (lay_pct_cyclic(L, node, &st, parent)) want = -1;
    /* A flex item's width is where its row began, not where it ended: the
       row grew it or shrank it from there and hands over the result as
       avail. Taking the width again undid that -- an item that asked to
       grow stayed its own size, and one shrunk to fit ran over the next --
       and a percentage was a percentage of the share it had been given. */
    int flex_sized = L->flex_sized == node;
    if (want < 0 && !flex_sized && st.display != D_TABLE) want = lay_ratio_width(&st);
    if (flex_sized) {
        want = -1;
        L->flex_sized = -1;
    }
    if (want >= 0 && !st.border_box) want += frame;
    int cap = st.max_width;
    if (cap >= 0 && !st.border_box) cap += frame;
    int floor_w = st.min_width;
    if (floor_w >= 0 && !st.border_box) floor_w += frame;

    /* Centring is where a box sits, not how wide it is, so a box being
       measured is not centred: it reached halfway across whatever it was
       measured in, and that was taken for its width. */
    int centre = st.ml == CSS_AUTO_OFF && st.mr == CSS_AUTO_OFF && !L->measuring;
    /* Laid out, a box is kept to the room it is given, so nothing runs off
       the side of a page that cannot be scrolled sideways. Measured, it is
       as wide as it asks to be, up to the page: the narrowest a card of 280
       pixels can be drawn in is 280, and measured as the room it was given
       it came out as narrow as that, and the grid holding it with it. */
    /* Inside a box that hides what overflows it, a box is as wide as it
       asks, however wide that is: the overflow is cut, not run off the side
       (below). SoundCloud's carousel is a row four times its window's width
       in a box with its overflow hidden, one slide showing; kept to the
       room, the four were squeezed side by side. */
    int overflows = want > box_w && parent && parent->clip == 1 && !L->measuring;
    if (overflows) L->widened++;
    /* And a row that hides its own overflow and asks for twice its room or
       more is a carousel whose slides wait off the side of the window:
       SoundCloud's is 400% wide with its overflow hidden, in a box that
       shows its overflow. Given its width, the slides past the first are
       beyond the window's edge, where a browser has them too. Anything
       narrower is kept to the room, as an old page's 960 pixel wrapper
       with its overflow hidden should be in a narrower window. */
    if (want >= 2 * box_w && box_w > 0 && st.clip == 1 && st.display == D_FLEX && !L->measuring) overflows = 1;
    if (want >= 0 && (want < box_w || overflows || (L->measuring && want <= css_view_w))) {
        /* A width with auto margins is centred, which is how most pages put
           their content in the middle of a wide window. */
        if (centre && want < box_w) ml += (box_w - want) / 2;
        box_w = want;
    }
    if (cap >= 0 && cap < box_w) {
        if (centre) ml += (box_w - cap) / 2;
        box_w = cap;
    }
    /* A floor beats a ceiling, which is what every implementation does and
       what a page relies on when it sets both. */
    if (floor_w >= 0 && box_w < floor_w) box_w = floor_w;
    /* Room for words when nothing said how wide; a box the page sized stays
       the size it said, however narrow. bbc.com's cards part their time and
       their section with a box 1 pixel wide, which came out 16 wide over the
       first letters of the section's name. Its contents still get their 16
       (cw, below). */
    if (box_w < 16 && want < 0 && cap < 0 && !flex_sized) box_w = 16;
    if (box_w < 0) box_w = 0;

    /* A table not given a width is as wide as its columns, so its columns
       are worked out before anything else; and centred the way old markup
       centres one (lay_centres_table). */
    ltable T;
    int is_table = st.display == D_TABLE;
    if (is_table) {
        int fr = st.bl + st.br + st.pl + st.pr;
        lay_table_plan(L, node, &st, box_w - fr, want >= 0, &T);
        if (want < 0 && T.width + fr < box_w) {
            int spare = box_w - (T.width + fr);
            if (!L->measuring && ((st.ml == CSS_AUTO_OFF && st.mr == CSS_AUTO_OFF)
                                  || lay_centres_table(d, node)))
                ml += spare / 2;
            box_w = T.width + fr;
        }
    }

    /* aspect-ratio and no height: the height the width makes is known now,
       before what is in it is laid out, so a percentage height inside is of
       it. Engadget's lead picture is 100% tall in a link kept at 16 / 9, and
       of nothing it was its own shape, which the link cut short. Taller
       still if what is in it needs more (below), unless the box hides its
       overflow, as in a browser. Not while measuring, when the width is not
       yet its own. */
    if (st.height < 0 && st.ratio_w > 0 && st.ratio_h > 0 && !L->measuring && !is_table) {
        int h = (int)((long long)box_w * st.ratio_h / st.ratio_w);
        if (!st.border_box) h -= st.pt + st.pb + st.bt + st.bb;
        st.height = (short)(h < 0 ? 0 : h > 30000 ? 30000 : h);
    }

    /* A gradient mask can fade either edge of a clipped strip over
       nearby content. Until the children can be composited through the
       mask, keep its opaque rows out of the adjacent lines of text. */
    if (st.masked && !st.bg_mask && st.clip == 1) {
        if (st.mt < 0) st.mt = 0;
        if (st.mb < 0) st.mb = 0;
    }
    *y += st.mt == CSS_AUTO_OFF ? 0 : st.mt;
    int box_top = *y;

    /* The background goes in the list before the contents and its size is
       not known until they are laid out, so its slot is taken now and
       filled in at the end. */
    /* A link that is a block -- a card, an item of a menu laid out as a flex
       row -- is a link as one inside a line is: only those were, and every
       menu of block or flex links on the web could not be followed. */
    int held_link = L->cur_link;
    if (d->nodes[node].tag == T_A) lay_link_open(L, node);

    int slot = -1;
    /* Unsupported masks must not turn an icon into a solid square. */
    if (st.masked && !st.mask_grad && !(st.bg_img && st.bg_mask)) st.has_bg = 0;
    if (st.backdrop || st.has_bg || (st.shadow.rgba >> 24) || st.bt || st.br || st.bb || st.bl || st.bg_img || st.bg_grad) {
        litem *bg = lay_item(L);
        if (bg) {
            slot = L->out->nitems - 1;
            bg->kind = LK_BOX;
            bg->node = node;
            bg->link = L->cur_link;
            lay_box_layers(L,bg,&st);
        }
    }
    if (slot < 0) {
        /* A box that draws nothing still has edges. With no item of its own
           a script asking where it was got the run of its words: a div 300
           wide holding "x" was 8 wide, and a page sizing a carousel or a
           player to its container sized it to its contents. The item is
           carried wherever the layout moves the contents after it. */
        litem *e = lay_item(L);
        if (e) {
            slot = L->out->nitems - 1;
            e->kind = LK_EDGE;
            e->node = node;
            e->link = L->cur_link;
            e->bgi = -1;
        }
    }
    int inside_at = L->out->nitems;
    int widened_at = L->widened;
    int floats_at = L->fl_seq, floor_at = L->fl_floor, rel_at = L->nrel;
    /* A float is a formatting context of its own: what is inside it does not
       move aside for floats outside it. Python.org's slides are floats that
       lie over each other (margin-right: -100%), each holding a float of
       code; the second slide's code went below the first's. */
    int own_floats = st.floated && L->floating == node;
    if (own_floats) L->fl_floor = L->fl_seq;
    int held_right = L->measure_right;
    if (L->measuring) L->measure_right = 0;

    int cx = x + ml + st.bl + st.pl;
    int cw = box_w - st.bl - st.br - st.pl - st.pr;
    if (cw < 16) cw = 16;
    *y += st.bt + st.pt;

    /* Columns (column-count, column-width): what the box holds is laid out
       in one column as wide as a column, and dealt into the columns after
       (below, lay_columns). As many as the width allows when a width is
       given, no more than the count; the gap is the column gap, or 1em. */
    int saved_cq = L->cq_depth;
    lay_container_push(L, &st, cw);
    int ncol = 1, colgap = 0, col_top = *y;
    if (!L->measuring && (st.col_n > 1 || st.col_w > 0) && !is_table && st.display != D_FLEX
        && st.display != D_INLINE_FLEX && st.display != D_GRID) {
        colgap = st.gap > 0 ? st.gap : st.font_px;
        int n = st.col_n > 1 ? st.col_n : 16;
        if (st.col_w > 0) {
            int fit = (cw + colgap) / (st.col_w + colgap);
            if (fit < n) n = fit < 1 ? 1 : fit;
        } else if (st.col_n <= 1) n = 1;
        int colw = n > 1 ? (cw - (n - 1) * colgap) / n : cw;
        if (n > 1 && colw >= 16) { ncol = n; cw = colw; }
    }

    int details = !lay_reading && dom_other_is(d, node, "details");
    int summary = details ? dom_first_summary(d, node) : -1;
    int disclosure = !lay_reading && dom_other_is(d, node, "summary")
                     ? dom_details_target(d, node) : -1;
    if (!st.cv_hidden && (disclosure >= 0 || (details && summary < 0))) {
        int fallback = disclosure < 0;
        int open = dom_attr(d, fallback ? node : disclosure, "open") != 0;
        litem *b = lay_item(L);
        if (b) {
            b->kind = LK_BULLET;
            b->node = node;
            b->color = css_ink(&st);
            b->face = (short)face_pick(st.font_px, 0, 0);
            b->x = cx;
            b->y = *y;
            b->w = fallback ? tface_w("v Details", b->face) : 16;
            b->h = tface_h(b->face);
            b->at = fallback ? lay_put(L, open ? "v Details" : "> Details", 9)
                             : lay_put(L, open ? "v" : ">", 1);
            if (fallback) *y += b->h;
        }
        if (!fallback && cw > 18) { cx += 18; cw -= 18; }
    }

    /* A list item's marker sits in the padding its list reserved. */
    if (st.display == D_LIST_ITEM && st.list != LS_NONE) {
        litem *b = lay_item(L);
        if (b) {
            b->kind = LK_BULLET;
            b->node = node;
            b->color = css_ink(&st);
            b->face = (short)face_pick(st.font_px, 0, 0);
            b->x = cx - 18;
            b->y = *y;
            b->w = 14;
            b->h = st.font_px;
            if (st.list == LS_DECIMAL) {
                int idx = ++L->list_count[L->list_depth < LAY_DEPTH
                                         ? L->list_depth : 0];
                char num[12];
                int w = 0, q = idx;
                char tmp[12]; int t = 0;
                if (!q) tmp[t++] = '0';
                while (q) { tmp[t++] = (char)('0' + q % 10); q /= 10; }
                while (t) num[w++] = tmp[--t];
                num[w++] = '.';
                b->at = lay_put(L, num, w);
                b->w = tface_wn(num, w, b->face);
                b->x = cx - b->w - 6;
            } else {
                b->at = -1;
            }
        }
    }
    if (st.display == D_LIST_ITEM && L->list_depth < LAY_DEPTH)
        L->list_count[L->list_depth] = L->list_count[L->list_depth];

    /* A list resets the numbering of the items directly inside it. */
    int tag = d->nodes[node].tag;
    int pushed = 0;
    if (tag == T_UL || tag == T_OL) {
        if (L->list_depth + 1 < LAY_DEPTH) {
            L->list_depth++;
            L->list_count[L->list_depth] = 0;
            pushed = 1;
        }
    }

    /* Absolute insets refer to the padding box, just inside the border.
       The content origin would count the padding twice on a leading icon.
       Saved and put back, because this is a walk and the box two
       levels up is still the right answer for the box after this one. */
    int held_x = L->pos_x, held_y = L->pos_y, held_w = L->pos_w, held_id = L->pos_id;
    int bots_at = L->nbots, rl_at = L->nrl, my_id = 0;
    if (st.position != POS_STATIC) {
        L->pos_x = cx - st.pl;
        L->pos_y = box_top + st.bt;
        L->pos_w = box_w - st.bl - st.br;
        L->pos_id = my_id = ++L->pos_ids;
    }

    /* A flex container lays its children along a line rather than down
       the page, so it does not use the walk below at all. A box whose
       contents are hidden (content-visibility: hidden) has none to lay. */
    if (st.cv_hidden) {
    } else if (details && !dom_attr(d, node, "open")) {
        if (summary >= 0) lay_block(L, summary, &st, cx, cw, y);
    } else if (st.display == D_FLEX || st.display == D_INLINE_FLEX) {
        lay_flex(L, node, &st, cx, cw, y);
    } else if (st.display == D_GRID) {
        lay_grid(L, node, &st, cx, cw, y);
    } else if (is_table) {
        lay_table_rows(L, node, &st, cx, &T, y);
    } else {

    /* The children: consecutive inline ones share a line, each block one
       starts on its own. */
    int child = d->nodes[node].first;
    int inline_open = 0;
    while (child >= 0) {
        int next = d->nodes[child].next;
        if (dom_passed_space(d, child)) { child = next; continue; }
        if (lay_positioned_picture(L, child, &st)) {
            /* Out of the flow: it takes no room, and a line being filled
               goes on round it. */
            if (inline_open) lay_inline_piece(L, child, &st, 1, y);
            else lay_block(L, child, &st, cx, cw, y);
            child = next;
            continue;
        }
        int is_block = lay_is_block_node(L, child, &st);
        if (is_block && (d->nodes[child].tag == T_IMG || d->nodes[child].tag == T_SVG || lay_painted(d->nodes[child].tag)
                         || (lay_control_kind(d, child) != CTL_NONE && !lay_button_box(d, child)))) {
            /* A picture or a field made a block is still a picture or a
               field: on a line of its own, drawn by the code that draws
               them, which is the inline code. As a block it had no children
               and came out as nothing. Its margins above and below are its
               own, and auto ones at its sides centre it. */
            if (inline_open) lay_line_end(L, y);
            cstyle cs;
            lay_style(L, child, &st, &cs, cw);
            *y += cs.mt == CSS_AUTO_OFF ? 0 : cs.mt;
            int centre = cs.ml == CSS_AUTO_OFF && cs.mr == CSS_AUTO_OFF;
            lay_line_start(L, *y, cx, cw, centre ? A_CENTER : st.align);
            lay_inline(L, child, &st, y);
            lay_line_end(L, y);
            *y += cs.mb == CSS_AUTO_OFF ? 0 : cs.mb;
            inline_open = 0;
        } else if (is_block && inline_open && L->line_n > 0 && lay_floated_here(L, child, &st, cw)) {
            /* A float is out of the flow, so the line it comes in on goes on
               beside it, as it does round a float written inline. (A line
               with nothing on it -- opened by a style element, say -- is
               ended as before.) */
            lay_inline(L, child, &st, y);
        } else if (is_block) {
            if (inline_open) { lay_line_end(L, y); inline_open = 0; }
            lay_block(L, child, &st, cx, cw, y);
        } else {
            if (!inline_open) {
                /* The indent is the first line's only, and a negative one
                   -- -9999px, the way text is hidden behind a logo drawn in
                   its place -- takes the words off the page. */
                lay_line_start(L, *y, cx, cw, st.align);
                if (st.indent != CSS_AUTO_OFF) L->pen += st.indent;
                inline_open = 1;
            }
            if (d->nodes[child].kind == DN_TEXT) {
                L->word_node = node;
                if (d->nodes[child].text >= 0)
                    lay_text_run(L, d->arena + d->nodes[child].text, &st, y, d->nodes[child].text);
            } else {
                lay_inline(L, child, &st, y);
            }
        }
        child = next;
    }
    if (inline_open) lay_line_end(L, y);
    if (st.balance && !L->measuring && st.white == WS_NORMAL && !L->fl_seq && ncol <= 1 &&
        (st.indent == CSS_AUTO_OFF || st.indent == 0) && d->nodes[node].first >= 0 &&
        d->nodes[d->nodes[node].first].next < 0 && d->nodes[d->nodes[node].first].kind == DN_TEXT)
        lay_balance(L->out,inside_at,cx,cw,st.align);
    }
    if (L->nrel > rel_at) lay_rel_apply(L, rel_at);
    if (ncol > 1) lay_columns(L, inside_at, ncol, cw, colgap, col_top, y);
    if (pushed) L->list_depth--;

    L->pos_x = held_x;
    L->pos_y = held_y;
    L->pos_w = held_w;
    L->pos_id = held_id;

    /* Tall enough for the floats inside it (lay_float). */
    for (int s2 = floats_at > L->fl_seq - LAY_FLOATS ? floats_at : L->fl_seq - LAY_FLOATS;
         s2 < L->fl_seq; s2++) {
        int k = s2 % LAY_FLOATS;
        if (s2 < 0) continue;
        if (L->fl_y[k] + L->fl_h[k] > *y) *y = L->fl_y[k] + L->fl_h[k];
    }
    /* A box that is a formatting context of its own keeps its floats to
       itself: they are no part of what comes beside it. Debian's slideshow
       is a row of floated slides in a box with its overflow hidden, and
       once the row could be wider than the box its floats reached into the
       next column and pushed its heading down past them. */
    if (st.clip == 1 || st.flow_root || own_floats) L->fl_seq = floats_at;
    L->fl_floor = floor_at;

    /* Measured, a box that was not given a width is as wide as what is in
       it and its own padding and border, not as wide as the room it was
       measured in: that is what a table column or a flex item or an
       inline-block holding it wants to know. */
    int shrunk = -1;
    if (L->measuring) {
        int right = L->measure_right;
        for (int i = inside_at; i < L->out->nitems; i++) {
            int r = L->out->items[i].x + L->out->items[i].w;
            if (r > right) right = r;
        }
        /* So does one whose width its caller settled from a width of its
           own: an inline-block of 176 pixels holding a word of 150, inside
           an inline-block being measured, came out 150, and Wikipedia's
           wordmark, its word put off the side by a text-indent, came out
           the narrowest a box can be. */
        int own_w = want >= 0 || is_table || (flex_sized && st.width >= 0 && !st.width_pct);
        int edge = own_w ? x + ml + box_w : right + st.pr + st.br;
        /* A box with a width of its own ends there; one without ends where
           what is in it ends, and its padding after that, even past the room
           it was measured in: measured as narrow as it goes, a button round
           an icon of 24 pixels is 24 and its padding, and cut to the room it
           lost its padding and was squeezed by that much. */
        if (edge > x + ml + box_w && own_w) edge = x + ml + box_w;
        if (edge < cx) edge = cx + st.pr + st.br;
        shrunk = edge - (x + ml);
        int reach = edge + (st.mr > 0 ? st.mr : 0);
        L->measure_right = held_right > reach ? held_right : reach;
    }

    *y += st.pb + st.bb;
    int box_h = *y - box_top;

    /* The same question as width, and the same answer: with border-box the
       number includes the padding and the borders. */
    /* And the same way round: box_h is the border box too. */
    int vframe = st.pt + st.pb + st.bt + st.bb;
    int want_h = st.height, floor_h = st.min_height, cap_h = st.max_height;
    /* aspect-ratio: with no height of its own, as tall as its width makes
       it -- how a page keeps the room for a picture or a video before
       anything is in it. Taller if what is in it needs more. */
    if (want_h < 0 && st.ratio_w > 0 && st.ratio_h > 0) {
        int bw = shrunk >= 0 ? shrunk : box_w;
        want_h = (int)((long long)bw * st.ratio_h / st.ratio_w);
        if (!st.border_box) want_h -= vframe;
        if (want_h < 0) want_h = 0;
    }
    if (!st.border_box) {
        if (want_h >= 0)  want_h  += vframe;
        if (floor_h >= 0) floor_h += vframe;
        if (cap_h >= 0)   cap_h   += vframe;
    }

    if (want_h >= 0 && want_h > box_h) { *y += want_h - box_h; box_h = want_h; }
    if (floor_h >= 0 && floor_h > box_h) { *y += floor_h - box_h; box_h = floor_h; }
    /* Out of the flow, a box with a height is that high whatever it holds,
       as CSS has it: what overflows still shows, and nothing below moves
       either way. Grown to what it held, Engadget's fixed header, 64 pixels,
       was a white sheet 636 high, drawn above its stories as positioned
       boxes are. */
    if ((st.position == POS_ABSOLUTE || st.position == POS_FIXED) && want_h >= 0) {
        int fixed_h = floor_h > want_h ? floor_h : want_h;
        if (box_h > fixed_h) { *y -= box_h - fixed_h; box_h = fixed_h; }
    }
    /* In the flow, a box that hides its overflow and has a height is that
       high too, and what lies below its foot is not drawn (a box running
       past it is cut there), as its sides already cut. Grown to what it
       held, Wikipedia's wordmark, a 32 pixel window onto a sheet of icons
       whose word is put off the side, showed the icons below the word. A
       box that shows its overflow still grows, so that what it holds does
       not run over what follows it. */
    else if (st.clip == 1 && want_h >= 0 && !L->measuring) {
        int fixed_h = floor_h > want_h ? floor_h : want_h;
        if (box_h > fixed_h) {
            *y -= box_h - fixed_h;
            box_h = fixed_h;
        }
    }

    /* Its height settled, what was placed against this box by its bottom
       alone goes there: everything noted since it began is its own, since
       a positioned box inside it took its own back when it ended. An
       absolutely positioned hero picture with bottom: 0 sat at the top of
       its box, over the words above it. */
    /* With it settled too, what was placed against this box and takes its
       height from it is laid out again (lay_block noted it): what it laid
       out before is put away, and it is laid out at the end of the list,
       above what is in the flow, as positioned boxes are painted. Only a
       child of this box: anything deeper had a parent whose style is gone. */
    if (st.position != POS_STATIC && L->nrl > rl_at) {
        int n_rl = L->nrl;
        int hx = L->pos_x, hy = L->pos_y, hw = L->pos_w, hid = L->pos_id, hrel = L->relaying;
        L->pos_x = cx - st.pl;
        L->pos_y = box_top + st.bt;
        L->pos_w = box_w - st.bl - st.br;
        L->pos_id = my_id;
        cstyle tall;
        lay_cs(&tall, &st);
        tall.height = (short)(box_h - st.bt - st.bb);  /* what a percentage of it is of */
        tall.border_box = 0;
        for (int r = rl_at; r < n_rl; r++) {
            int child = L->rl_node[r];
            if (child < 0 || child >= d->count || d->nodes[child].parent != node) continue;
            for (int i = L->rl_first[r]; i < L->rl_end[r] && i < L->out->nitems; i++) L->out->items[i].kind = 0;
            cstyle cs;
            lay_style(L, child, &tall, &cs, L->rl_avail[r]);
            if (cs.height < 0 && cs.top != CSS_AUTO_OFF && cs.bottom != CSS_AUTO_OFF) {
                int h = tall.height - cs.top - cs.bottom
                      - (cs.mt == CSS_AUTO_OFF ? 0 : cs.mt) - (cs.mb == CSS_AUTO_OFF ? 0 : cs.mb);
                L->force_node = child;
                L->force_h = h > 0 ? h : 0;
            }
            int yy = L->rl_y[r];
            L->relaying = child;
            lay_block(L, child, &tall, L->rl_x[r], L->rl_avail[r], &yy);
            L->relaying = hrel;
            L->force_node = -1;
        }
        L->nrl = rl_at;
        L->pos_x = hx; L->pos_y = hy; L->pos_w = hw; L->pos_id = hid;
    }

    if (st.position != POS_STATIC && L->nbots > bots_at) {
        int floor_y = box_top + box_h - st.bb;
        for (int b = bots_at; b < L->nbots; b++) {
            int dy = floor_y - L->bot_off[b] - L->bot_h[b] - L->bot_top[b];
            if (dy)
                for (int i = L->bot_first[b]; i < L->bot_end[b] && i < L->out->nitems; i++)
                    L->out->items[i].y += dy;
        }
        L->nbots = bots_at;
    }

    /* -webkit-line-clamp: its first lines only, the last ending in an
       ellipsis, as news sites cut their cards' headlines and blurbs. All of
       it ran on, and every card in a row was as tall as its longest blurb. */
    if (st.line_clamp > 0) {
        int lines = 0, bottom = 0, cut = -1, last = -1;
        for (int i = inside_at; i < L->out->nitems; i++) {
            const litem *it = &L->out->items[i];
            if ((it->kind != LK_TEXT && it->kind != LK_IMAGE && it->kind != LK_FIELD) || it->h <= 0) continue;
            if (!lines || it->y >= bottom - 1) {
                if (lines == st.line_clamp) {
                    /* Stop at the next line box, before its top leading. */
                    cut = it->y - (it->kind==LK_TEXT ? it->leading : 0);
                    break;
                }
                lines++;
                bottom = it->y + it->h;
            } else if (it->y + it->h > bottom) bottom = it->y + it->h;
            if (it->kind == LK_TEXT) last = i;
        }
        if (cut >= 0) {
            for (int i = inside_at; i < L->out->nitems; i++)
                if (L->out->items[i].y >= cut) L->out->items[i].kind = 0;
            litem *lt = last >= 0 ? &L->out->items[last] : 0;
            if (lt && lt->at >= 0) {
                char word[96];
                int n = 0;
                const char *q = L->out->text + lt->at;
                while (n < 92 && q[n]) { word[n] = q[n]; n++; }
                while (n && ((u8)q[n] & 192) == 128) n--;
                word[n++] = '.'; word[n++] = '.'; word[n++] = '.';
                lt->at = lay_put(L, word, n);
                lt->w = lay_word_w(word, n, lt->face, lt->ls);
            }
            int keep_h = cut - box_top + st.pb + st.bb;
            int least = want_h > floor_h ? want_h : floor_h;
            if (keep_h < least) keep_h = least;
            if (keep_h < box_h) { *y -= box_h - keep_h; box_h = keep_h; }
        }
    }

    /* A ceiling on height cuts the box rather than the words in it: nothing
       here clips, so the box stops and whatever was under it moves up. That
       is what max-height does on a page that uses it to cap a banner, and it
       is not what it does on one that uses it with overflow. */
    /* Unless the box hides what overflows it, what is in it is shown whole
       and what follows comes after it. A box that scrolls cannot be
       scrolled here, and one whose overflow shows would have it drawn over
       whatever came next: a sidebar capped at the window's height put an
       encyclopaedia's contents on top of the article's title. Hidden, the
       box is cut and what was below the cut is not drawn. */
    if (cap_h >= 0 && cap_h < box_h && st.clip == 1) {
        int cut = box_top + cap_h;
        for (int i = inside_at; i < L->out->nitems; i++)
            if (L->out->items[i].y >= cut) L->out->items[i].kind = 0;
        *y -= box_h - cap_h;
        box_h = cap_h;
    }
    /* And a box whose own room is nothing, its padding all it is: Debian's
       banner heading is 0 high, its padding the room for its picture and
       its word meant to be out of sight. Only such a box: one of some height
       is left as tall as what is in it, since words here can wrap where
       they would not elsewhere. */
    if (st.height >= 0 && st.clip == 1 && (st.border_box ? st.height - vframe : st.height) <= 2) {
        int hh = want_h > vframe ? want_h : vframe;
        if (floor_h >= 0 && hh < floor_h) hh = floor_h;
        if (hh < box_h) {
            int cut = box_top + hh;
            for (int i = inside_at; i < L->out->nitems; i++)
                if (L->out->items[i].y >= cut) L->out->items[i].kind = 0;
            *y -= box_h - hh;
            box_h = hh;
        }
    }
    /* Positioned children can extend above or below an overflow window
       without contributing anything to its measured height. Clip after
       transforms and the bottom/percentage positioning pass, even when
       the parent never had to shrink. Discard offscreen hit targets too. */
    if (st.clip == 1 && !L->measuring && (want_h >= 0 || cap_h >= 0)) {
        int top = box_top + st.bt, foot = box_top + box_h - st.bb;
        for (int i = inside_at; i < L->out->nitems; i++) {
            litem *it = &L->out->items[i];
            if (!it->kind || it->h <= 0) continue;
            int bottom = it->y + it->h;
            if (bottom <= top || it->y >= foot || top >= foot) { it->kind = 0; continue; }
            if (it->kind == LK_BOX && (it->y < top || bottom > foot)) {
                if (it->y < top) it->y = top;
                it->h = (bottom < foot ? bottom : foot) - it->y;
            }
        }
    }
    /* And at its sides: what lies wholly to the left or the right of a box
       that hides its overflow is not drawn, as the slides of a carousel
       waiting their turn are not. A hidden flex row also cuts a label
       crossing its right edge, before the next control starts. Only a
       box holding something made wider than it is cut: anywhere else a box
       is placed after its children are, and cut where it was first laid
       out, Debian's page lost the words and picture of a column. */
    if (st.clip == 1 && !L->measuring && L->widened != widened_at) {
        int left = x + ml, right = left + (shrunk >= 0 ? shrunk : box_w);
        for (int i = inside_at; i < L->out->nitems; i++) {
            litem *it = &L->out->items[i];
            if (it->kind == 0 || it->w <= 0) continue;
            if (it->x >= right || it->x + it->w <= left) { it->kind = 0; continue; }
            if (it->kind == LK_TEXT && it->at >= 0 && it->x + it->w > right &&
                !st.ellipsis && (st.display == D_FLEX || st.display == D_INLINE_FLEX)) {
                /* Keep only whole UTF-8 characters. Bound the search for
                   long unbreakable runs and use the same letter spacing
                   for the painted prefix and its hit target. */
                const char *t = L->out->text + it->at;
                int lo = 0, hi = w_len(t);
                while (lo < hi) {
                    int mid = (lo + hi + 1) / 2, end = mid;
                    while (end && ((u8)t[end] & 192) == 128) end--;
                    if (lay_word_w(t, end, it->face, it->ls) <= right - it->x) lo = mid;
                    else hi = end - 1;
                }
                while (lo && ((u8)t[lo] & 192) == 128) lo--;
                if (!lo || (it->at = lay_put(L, t, lo)) < 0) it->kind = 0;
                else it->w = lay_word_w(t, lo, it->face, it->ls);
            }
            /* A box running out of it is cut at its edges: a carousel's row,
               six slides wide, drew its background over the column beside
               it. */
            if (it->kind == LK_BOX && (it->x < left || it->x + it->w > right)) {
                int x0 = it->x < left ? left : it->x;
                int x1 = it->x + it->w > right ? right : it->x + it->w;
                it->x = x0;
                it->w = x1 - x0;
            }
        }
        /* text-overflow: ellipsis: a word running past the side goes too, and
           a line that lost words ends in dots, its last word cut to fit them:
           a card's one-line title stopped at a whole word with nothing to
           say it went on. */
        if (st.ellipsis) {
            for (int i = inside_at; i < L->out->nitems; i++) {
                litem *it = &L->out->items[i];
                if (it->kind != LK_TEXT && !(it->kind == 0 && it->at >= 0 && it->x >= right)) continue;
                if (it->kind == LK_TEXT && it->x + it->w <= right) continue;
                /* A word that begins its line inside the box is cut itself:
                   docs.rs's long crate names, each alone in a cell, had no
                   word before them to take the dots, and the cells were
                   blank. */
                int first = it->kind == LK_TEXT && it->at >= 0 && it->x < right;
                for (int j = inside_at; first && j < L->out->nitems; j++) {
                    const litem *k = &L->out->items[j];
                    if (k != it && k->kind == LK_TEXT && k->y == it->y && k->x < it->x) first = 0;
                }
                if (!first) it->kind = 0;
                /* The line's last word still shown takes the dots. */
                litem *lastw = first ? it : 0;
                for (int j = inside_at; !first && j < L->out->nitems; j++) {
                    litem *k = &L->out->items[j];
                    if (k->kind == LK_TEXT && k->y == it->y && k->at >= 0 && (!lastw || k->x > lastw->x)) lastw = k;
                }
                if (!lastw) continue;
                const char *t = L->out->text + lastw->at;
                int n = 0;
                while (n < 92 && t[n]) n++;
                while (n && ((u8)t[n] & 192) == 128) n--;
                if (n >= 3 && t[n - 1] == '.' && t[n - 2] == '.' && t[n - 3] == '.') continue;
                int dw = tface_wn("...", 3, lastw->face);
                while (n && lastw->x + lay_word_w(t, n, lastw->face, lastw->ls) + dw > right) n = wt_prev(t,n);
                char word[96];
                for (int c = 0; c < n; c++) word[c] = t[c];
                word[n] = '.'; word[n + 1] = '.'; word[n + 2] = '.';
                lastw->at = lay_put(L, word, n + 3);
                lastw->w = lay_word_w(word, n + 3, lastw->face, lastw->ls);
            }
        }
    }

    /* A horizontal rule is a border on a box with nothing in it, and a box
       with nothing in it is no height at all. */
    if (tag == T_HR && box_h <= 0) box_h = st.bt ? st.bt : 1;

#ifdef LAY_TRACE
    /* Every box as it came out, drawn or not: the host's laydump defines
       this to find which box made a page the shape it is. */
    LAY_TRACE(L, node, x + ml, box_top, shrunk >= 0 ? shrunk : box_w, box_h);
#endif

    if (slot >= 0) {
        litem *bg = &L->out->items[slot];
        bg->x = x + ml;
        bg->y = box_top;
        bg->w = shrunk >= 0 ? shrunk : box_w;
        bg->h = box_h;
        bg->pad_t=st.pt; bg->pad_r=st.pr; bg->pad_b=st.pb; bg->pad_l=st.pl;
    }
    if (slot >= 0 && L->out->items[slot].kind == LK_BOX) {
        litem *bg = &L->out->items[slot];
        bg->bg = st.background;
        bg->has_bg = st.has_bg && (!st.mask_grad || bg->mask_layer);
        /* Partly see-through, it is drawn in its own colour over what is
           drawn under it: laid over its parent's colour instead, AdThrive's
           footer bar, 80% white, hid Engadget's headline under it, and a
           caption's dark band hid the picture it was over. */
        if (st.has_bg && st.bg_a < 255 && !st.bg_mask) {
            bg->bg = st.bg_raw;
            bg->bgt = (unsigned char)(255 - st.bg_a);
        }
        bg->shadow = st.shadow;
        bg->border = st.border_color;
        bg->bt = (unsigned char)(st.bt > 255 ? 255 : st.bt);
        bg->br = (unsigned char)(st.br > 255 ? 255 : st.br);
        bg->bb = (unsigned char)(st.bb > 255 ? 255 : st.bb);
        bg->bl = (unsigned char)(st.bl > 255 ? 255 : st.bl);
        bg->radius = (unsigned char)(st.radius > 40 ? 40 : st.radius);
    }
    L->box_node = node;
    L->cq_depth = saved_cq;
    L->box_w = shrunk >= 0 ? shrunk : box_w;
    L->box_h = box_h;

    L->cur_link = held_link;
    *y += st.mb == CSS_AUTO_OFF ? 0 : st.mb;
}

/* --- ::before and ::after ------------------------------------------------------
 *
 * What a page's rules put before and after an element's own contents, as
 * boxes of their own: a clearfix's empty ::after, which clears the floats
 * above it and so keeps them inside their box; the mark before a list's
 * item; the breakpoint a page writes for its script to read. Every rule
 * naming one was thrown away, so a float ran out of the bottom of the box
 * it was in and over what came after.
 *
 * Each is made in the copy of the page that is laid out, never in the page
 * the scripts see: an element of no tag named "::before" or "::after", its
 * host's first or last child, holding its text. css.h (css_collect) gives it
 * its host's rules for it, and the layout lays it out as any element. */

static void lay_content_put(char *out, int *w, int cap, unsigned cp) {
    /* An icon font's characters are in the private use areas, and this
       browser has no icon font: a box with nothing in it beats a box with
       a wrong letter. */
    if (!cp || (cp >= 0xE000 && cp <= 0xF8FF) || cp >= 0xF0000) return;
    char tmp[8];
    int n = html_utf8(cp, tmp);
    if (*w+n < cap) for (int k = 0; k < n; k++) out[(*w)++] = tmp[k];
}

static unsigned lay_utf8(const char **p) {
    const unsigned char *s = (const unsigned char *)*p;
    unsigned c = s[0];
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    unsigned cp = extra ? c & (0x3F >> extra) : c;
    int k = 1;
    for (; k <= extra && s[k] >= 0x80 && s[k] < 0xC0; k++) cp = (cp << 6) | (s[k] & 0x3F);
    *p += k;
    return cp;
}

static int lay_hex(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* The text a content value makes -- its strings with their escapes, attr(),
   the quotes -- or -1 for none or normal, which make no box. Anything else
   (a counter, a picture, a variable) makes nothing in it. */
static int lay_content_text(const ddoc *d, int host, const char *v, char *out, int cap) {
    while (*v == ' ') v++;
    const char *e = v;
    while (*e && *e != ' ' && *e != '!') e++;
    if ((e - v == 4 && w_starts_fold(v, "none")) || (e - v == 6 && w_starts_fold(v, "normal"))) return -1;
    int w = 0;
    const char *p = v;
    while (*p && w < cap - 8) {
        if (*p == ' ' || *p == '\t' || *p == '\n') { p++; continue; }
        /* A top-level slash starts alternative text for accessibility.
           A slash in a string or function belongs to that value. */
        if (*p == '!' || *p == '/') break;
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            while (*p && *p != q) {
                unsigned cp;
                if (*p == '\\') {
                    p++;
                    if (!*p) break;
                    if (lay_hex(*p) >= 0) {
                        cp = 0;
                        for (int k = 0; k < 6 && lay_hex(*p) >= 0; k++) cp = cp * 16 + (unsigned)lay_hex(*p++);
                        if (*p == ' ') p++;
                    } else if (*p == '\n') { p++; continue; }
                    else cp = lay_utf8(&p);
                } else cp = lay_utf8(&p);
                lay_content_put(out, &w, cap, cp);
            }
            if (*p == q) p++;
            continue;
        }
        if (w_starts_fold(p, "attr(")) {
            p += 5;
            char name[64];
            int k = 0;
            while (*p == ' ') p++;
            while (*p && *p != ')' && *p != ' ' && *p != ',' && k < 63) name[k++] = *p++;
            name[k] = 0;
            while (*p && *p != ')') p++;
            if (*p) p++;
            const char *a = k ? dom_attr(d, host, name) : 0;
            while (a && *a && w < cap - 8) lay_content_put(out, &w, cap, lay_utf8(&a));
            continue;
        }
        if (w_starts_fold(p, "open-quote") || w_starts_fold(p, "close-quote")) {
            lay_content_put(out, &w, cap, '"');
            p += w_starts_fold(p, "open") ? 10 : 11;
            continue;
        }
        /* A word or a function this does not make anything of. */
        int depth = 0;
        while (*p && (depth || (*p != ' ' && *p != '/' && *p != '"' && *p != '\''))) {
            if (*p == '(') depth++;
            else if (*p == ')') depth--;
            p++;
        }
    }
    out[w] = 0;
    return w;
}

/* The boxes for every element's ::before and ::after the sheet says have
   content, made in the copy `out` (inl, when there is one, is cleared for
   each node made). How many were made. */
static int lay_generated(ddoc *out, const csheet *s, const cindex *x, const cmatch *m, cinline *inl) {
    if (!x->npe) return 0;
    int count = out->count, made = 0;
    chit hits[CSS_HITS];
    char txt[512];
    for (int el = 0; el < count; el++) {
        const dnode *n = &out->nodes[el];
        if (n->kind != DN_ELEMENT || n->tag == T_HEAD || dom_raw(n->tag) || html_void(n->tag)) continue;
        /* Pictures, fields and boxes drawn from pixels have none. */
        if (n->tag == T_IMG || n->tag == T_SVG || n->tag == T_IFRAME || n->tag == T_SELECT || lay_painted(n->tag))
            continue;
        for (int pe = 1; pe <= 2; pe++) {
            int nh = css_collect_pe(s, x, out, el, pe, m, 0, hits);
            const char *val = 0;
            for (int i = 0; i < nh; i++) {
                const crule *r = &s->rules[hits[i].rule];
                if (r->container) continue; /* generated before box sizes are known */
                for (int k = 0; k < r->decl_n; k++) {
                    const cdecl *dc = &s->decls[r->decl_at + k];
                    if (CSS_PROP(dc->prop) == P_CONTENT) val = s->text + dc->value;
                }
            }
            if (!val) continue;
            int len = lay_content_text(out, el, val, txt, (int)sizeof(txt));
            if (len < 0) continue;
            int g = dom_create_element(out, pe == 1 ? "::before" : "::after", pe == 1 ? 8 : 7);
            if (g < 0) return made;
            if (inl) { inl[g].at = 0; inl[g].n = 0; }
            if (len > 0) {
                int t = dom_new(out, DN_TEXT, T_OTHER);
                if (t >= 0) {
                    out->nodes[t].text = dom_str(out, txt, len);
                    dom_append(out, g, t);
                    if (inl) { inl[t].at = 0; inl[t].n = 0; }
                }
            }
            if (pe == 1 && out->nodes[el].first >= 0) dom_insert_before(out, el, g, out->nodes[el].first);
            else dom_append(out, el, g);
            made++;
        }
    }
    return made;
}

/* --- the whole page ------------------------------------------------------ */

/* The order to draw in, from each item's context and layer (lay_z_enter):
   context by context from the page down, as CSS 2's appendix E has it.
   Before, everything was drawn as it was laid out, so a glow or a
   decoration written after a link covered it whatever their z-indexes, and
   a watermark at z-index -1 lay over the text it was meant to be under.
   Left unsorted when nothing was positioned. */
static int lay_z_items[LAY_ITEMS], lay_z_start[LAY_ZCTX + 1];
static int lay_z_kids[LAY_ZCTX], lay_z_kid_at[LAY_ZCTX + 1], lay_z_fill[LAY_ZCTX];

static void lay_z_emit(ldoc *o, int c, int *n) {
    const int *its = lay_z_items + lay_z_start[c];
    int cnt = lay_z_start[c + 1] - lay_z_start[c];
    const int *kid = lay_z_kids + lay_z_kid_at[c];
    int nk = lay_z_kid_at[c + 1] - lay_z_kid_at[c], k = 0;
    for (int i = 0; i < cnt; i++)
        if (o->items[its[i]].zl == ZL_BG) o->zorder[(*n)++] = its[i];
    for (; k < nk && o->zctx[kid[k]].z < 0; k++) lay_z_emit(o, kid[k], n);
    for (int i = 0; i < cnt; i++)
        if (o->items[its[i]].zl == ZL_FLOW) o->zorder[(*n)++] = its[i];
    /* Positioned boxes and contexts at 0, in the order they were written. */
    int i = 0;
    for (;;) {
        while (i < cnt && o->items[its[i]].zl != ZL_POS) i++;
        int kz = k < nk && o->zctx[kid[k]].z == 0;
        if (i >= cnt && !kz) break;
        if (kz && (i >= cnt || o->zctx[kid[k]].first <= its[i])) lay_z_emit(o, kid[k++], n);
        else o->zorder[(*n)++] = its[i++];
    }
    for (; k < nk; k++) lay_z_emit(o, kid[k], n);
}

/* Some galleries leave an absolutely positioned placeholder in front of
   its replacement until their script unmounts it. Retire only an explicitly
   named placeholder with a decoded sibling covering the same rectangle.
   Leave the slot in flow, and leave intentional overlays alone. */
static void lay_replaced_images(ldoc *o, const ddoc *d) {
    for (int i = 0; i + 1 < o->nitems; i++) {
        litem *a = &o->items[i];
        if (a->kind != LK_IMAGE || a->node < 0 || a->node >= d->count
            || d->nodes[a->node].tag != T_IMG || !a->zc) continue;
        if (!lay_placeholder(d, a->node)) continue;
        for (int j = i + 1; j < o->nitems && j <= i + 8; j++) {
            const litem *b = &o->items[j];
            if (b->kind != LK_IMAGE) continue;
            if (b->node >= 0 && b->node < d->count && d->nodes[b->node].tag == T_IMG
                && d->nodes[b->node].parent == d->nodes[a->node].parent
                && a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h)
                a->kind = 0;
            break;
        }
    }
}

static void lay_z_order(ldoc *o) {
    int any = o->nzctx > 1;
    for (int i = 0; i < o->nitems && !any; i++) any = o->items[i].zl == ZL_POS;
    o->zsorted = 0;
    if (!any) return;
    /* Each context's items, in the order laid out. */
    for (int c = 0; c <= o->nzctx; c++) lay_z_start[c] = 0;
    for (int i = 0; i < o->nitems; i++) {
        if (o->items[i].zc >= o->nzctx) o->items[i].zc = 0;
        lay_z_start[o->items[i].zc + 1]++;
    }
    for (int c = 0; c < o->nzctx; c++) lay_z_start[c + 1] += lay_z_start[c];
    for (int c = 0; c < o->nzctx; c++) lay_z_kid_at[c] = lay_z_start[c];   /* as a cursor for now */
    for (int i = 0; i < o->nitems; i++) lay_z_items[lay_z_kid_at[o->items[i].zc]++] = i;
    /* Each context's contexts, by z-index and then as written. */
    for (int c = 0; c <= o->nzctx; c++) lay_z_kid_at[c] = 0;
    for (int c = 1; c < o->nzctx; c++) lay_z_kid_at[o->zctx[c].parent + 1]++;
    for (int c = 0; c < o->nzctx; c++) lay_z_kid_at[c + 1] += lay_z_kid_at[c];
    for (int c = 0; c < o->nzctx; c++) lay_z_fill[c] = lay_z_kid_at[c];
    for (int c = 1; c < o->nzctx; c++) lay_z_kids[lay_z_fill[o->zctx[c].parent]++] = c;
    for (int c = 0; c < o->nzctx; c++)
        for (int a = lay_z_kid_at[c] + 1; a < lay_z_kid_at[c + 1]; a++) {
            int v = lay_z_kids[a], b = a;
            while (b > lay_z_kid_at[c] && o->zctx[lay_z_kids[b - 1]].z > o->zctx[v].z) {
                lay_z_kids[b] = lay_z_kids[b - 1];
                b--;
            }
            lay_z_kids[b] = v;
        }
    int n = 0;
    lay_z_emit(o, 0, &n);
    o->zsorted = n == o->nitems;
}

static inline void lay_run(ldoc *out, const ddoc *d, const csheet *s,
                           const cindex *x, const cmatch *m,
                           const cinline *inl, const limage *imgs, int nimgs,
                           int width, int root_px) {
    out->nitems = 0;
    out->used = 0;
    out->nlinks = 0;
    out->nbgs = 0;
    out->overflowed = 0;
    out->shell_hidden = 0;
    out->laid = 0;
    out->matched = 0;

    /* A new layout; the rules found for each element stay only when the
       caller said nothing they depend on has changed. */
    lay_gen++;
    if (!lay_hits_keep || !lay_hit_epoch) lay_hits_forget();
    lay_hits_keep = 0;

    css_view_w = width;              /* what vw is a hundredth of */

    lctx L;
    L.d = d; L.s = s; L.x = x; L.m = m; L.inl = inl;
    L.imgs = imgs; L.nimgs = nimgs;
    L.out = out; L.root_px = root_px;
    L.line_started = 0; L.pending_space = 0; L.cur_link = -1; L.cell_depth = 0;
    L.word_node = -1;
    L.line_at = 0; L.line_n = 0; L.pen = 0;
    L.line_top = 0; L.line_h = 0; L.line_base = 0;
    L.line_left = 0; L.line_width = width; L.align = A_LEFT;
    L.list_depth = 0;
    L.cq_depth = 0;
    for (int i = 0; i < LAY_DEPTH; i++) L.list_count[i] = 0;

    /* With nothing positioned above it, an absolutely positioned box is
       measured from the page. */
    L.pos_x = 0; L.pos_y = 0; L.pos_w = width;
    L.pos_id = L.pos_ids = L.nbots = 0;
    L.nrl = 0;
    L.force_node = L.relaying = -1;
    L.measuring = 0; L.measure_right = 0;
    L.flex_sized = -1;
    L.pct_node = -1; L.pct_w = 0;
    L.font_pass = 0;
    L.float_pen = 0;
    L.imp_pass = L.saw_important = 0;
    L.nrel = 0;
    L.abs_sizing = -1;
    L.measure_root = -1;
    L.ngroups = 0;
    L.cont_left = 0; L.cont_width = width;
    L.fl_seq = L.fl_floor = 0;
    L.floating = -1;
    L.z_ctx = L.z_real = 0;
    L.z_layer = ZL_FLOW;
    out->viewport_width = width;
    out->nsticky = out->npopup = 0;
    out->nzctx = 1;
    out->zctx[0].parent = -1;
    out->zctx[0].z = 0;
    out->zctx[0].first = 0;
    out->zctx[0].node = -1;
    out->zctx[0].pseudo = 0;
    out->zsorted = 0;

    lay_var_used = 0;
    lay_arena_used = 0;

    /* The <html> element's style, which the body inherits from: :root is
       where a page keeps its custom properties and often its colours and
       base size, and the layout started at the body with the browser's
       defaults as its parent, as though :root said nothing. */
    cstyle base, root;
    css_default_style(&base, root_px);
    if (d->root >= 0 && d->body >= 0) lay_style(&L, d->root, &base, &root, width);
    else lay_cs(&root, &base);
    root.display = D_BLOCK;
    /* A rem is the html element's font size, not the browser's: Engadget
       sets 10px and sizes everything in rem, and at 16 its fixed header was
       a third of the window, drawn over its stories, and every headline half
       as big again. */
    if (root.font_px > 0) L.root_px = root.font_px;

    /* The window behind the page takes the page's background: a dark page
       whose body was shorter than the window was dark down to the end of
       its words and white below, and one that coloured html was not
       coloured at all, the html element having no box of its own here. */
    out->has_canvas = 0;
    if (root.has_bg) {
        out->canvas = root.background;
        out->has_canvas = 1;
    } else if (d->body >= 0 && d->body != d->root) {
        cstyle bst;
        lay_style(&L, d->body, &root, &bst, width);
        if (bst.has_bg) { out->canvas = bst.background; out->has_canvas = 1; }
    }

    int y = 0;
    int start = d->body >= 0 ? d->body : d->root;
    if (lay_reading && lay_reading <= d->count) {
        int gap = width > 760 ? (width - 704) / 2 : width > 320 ? 24 : 8;
        int column = width > 2 * gap ? width - 2 * gap : 1;
        y = 20;
        out->has_canvas = 1;
        out->canvas = 0xFCFBF8;
        root.color = 0x222833;
        L.cont_left = gap;
        L.cont_width = column;
        lay_block(&L, lay_reading - 1, &root, gap, column, &y);
        y += 32;
    } else if (start >= 0) lay_block(&L, start, &root, 0, width, &y);
    out->height = y;
    if (d->overflowed) out->overflowed = 1;
    /* Resolve the invoker after grid/flex placement, including buttons
       that occur after their panels in document order. */
    for (int j=0; j<out->npopup; j++) {
        lpopup *p=out->popup+j;
        int node=p->source;
        p->source=-1;
        if (node<0) continue;
        for (int i=0; i<out->nitems; i++) {
            const litem *it=out->items+i;
            if (it->node==node && it->w>0 && it->h>0 &&
                (it->kind==LK_BOX || it->kind==LK_EDGE || it->kind==LK_FIELD)) {
                if (i<p->first || i>=p->end) p->source=i;
                break;
            }
        }
    }
    lay_replaced_images(out, d);
    lay_z_order(out);
}

/* Update the same rectangles used by paint, links and DOM hit tests.
   Parents precede children so a nested block sees its parent's new position.
   Ignore discarded trial layouts and panels too tall for the viewport. */
static inline void lay_scroll_sticky(litem *items,int nitems,lsticky *sticky,int nsticky,
                                     int extent,int viewport_width,int scroll,int height) {
    for (int n = 0; n < nsticky; n++) {
        lsticky *p = sticky+n;
        if (p->first >= p->end || p->end > nitems) continue;
        litem *box = items+p->first;
        if (box->zc != p->context || (box->kind != LK_BOX && box->kind != LK_EDGE)) continue;
        int natural = box->y - p->applied, wanted = natural;
        int start = 0, end = extent;
        if (p->parent >= 0 && p->parent < nitems) {
            const litem *parent = items+p->parent;
            start = parent->y;
            end = start+parent->h;
        }
        /* A transparent sidebar that collapsed onto a row can pin its
           links over the article below. If that unpainted box fills most
           of the viewport, let the whole panel scroll with the page.
           A top inset reserves room for a header. Only the space
           remaining between the insets can be used by the panel. */
        int available=height;
        if (p->top>0) available-=p->top;
        if (p->bottom>0) available-=p->bottom;
        int obscures = box->kind == LK_EDGE && viewport_width > 0 &&
                       (long long)box->w * box->h > (long long)viewport_width * available / 2;
        if (!obscures && box->h > 0 && box->h < available && end-start >= box->h) {
            if (p->bottom != CSS_AUTO_OFF && wanted+box->h > scroll+height-p->bottom)
                wanted = scroll+height-p->bottom-box->h;
            if (p->top != CSS_AUTO_OFF && wanted < scroll+p->top)
                wanted = scroll+p->top;
            if (wanted > end-box->h) wanted = end-box->h;
            if (wanted < start) wanted = start;
        }
        int delta = wanted-box->y;
        if (!delta) continue;
        for (int i = p->first; i < p->end; i++) items[i].y += delta;
        p->applied += delta;
    }
}

static inline void lay_scroll_boxes(ldoc *o, int scroll, int height) {
    lay_scroll_sticky(o->items,o->nitems,o->sticky,o->nsticky,o->height,o->viewport_width,scroll,height);
    /* A button at the right edge can leave its menu outside the
       viewport when CSS anchor placement is unavailable. Align to
       the opposite edge and flip above the button if needed. Move the
       painted children and hit rectangles together, even after scroll. */
    for (int n=o->npopup-1; n>=0; n--) {
        const lpopup *p=o->popup+n;
        if (p->first>=p->end || p->end>o->nitems) continue;
        const litem *b=o->items+p->first;
        if (b->kind!=LK_BOX && b->kind!=LK_EDGE) continue;
        int x=b->x, y=b->y;
        if (p->source>=0 && p->source<o->nitems) {
            const litem *a=o->items+p->source;
            x=a->x; y=a->y+a->h+4;
            if (x+b->w>p->width-4) x=a->x+a->w-b->w;
            if (y+b->h>scroll+height-4 && a->y-b->h-4>=scroll) y=a->y-b->h-4;
        }
        if (x+b->w>p->width-4) x=p->width-4-b->w;
        if (x<4) x=4;
        if (y+b->h>scroll+height-4) y=scroll+height-4-b->h;
        if (y<scroll+4) y=scroll+4;
        int dx=x-b->x, dy=y-b->y;
        if (dx || dy) for (int i=p->first; i<p->end; i++) {
            o->items[i].x+=dx; o->items[i].y+=dy;
        }
    }
}

/* How many words came out of it. Zero from a document with words in it is
   the page above: hidden by a style its script was going to undo. */
static inline int lay_words(const ldoc *o) {
    int n = 0;
    for (int i = 0; i < o->nitems; i++)
        if (o->items[i].kind == LK_TEXT) n++;
    return n;
}

/* --- hit testing --------------------------------------------------------- */

/* The link under a point, or -1. Walked backwards in the order drawn, so the
   thing drawn last, which is the thing on top, is the thing found. */
static inline int lay_link_at(const ldoc *o, int x, int y) {
    for (int k = o->nitems - 1; k >= 0; k--) {
        const litem *it = &o->items[o->zsorted ? o->zorder[k] : k];
        if (it->link < 0) continue;
        /* Words a little generously; a picture or a box inside a link (a
           logo, a card) exactly: only words were, and a site's logo could
           not be clicked. */
        int slop = it->kind == LK_TEXT ? 2 : 0;
        if (it->kind != LK_TEXT && it->kind != LK_IMAGE && it->kind != LK_BOX && it->kind != LK_EDGE) continue;
        if (x >= it->x && x < it->x + it->w
            && y >= it->y - slop && y < it->y + it->h + slop) return it->link;
    }
    return -1;
}

/* A block's DOM rectangle is its own border box. An overflowing menu or
   an out-of-flow child may be much taller than the header that owns it.
   Text fragments and unboxed inline spans use the caller's range path. */
static inline int lay_border_box(const ldoc *o,int node,int *x,int *y,int *w,int *h) {
    for (int i=0;i<o->nitems;i++) {
        const litem *it=&o->items[i];
        if (it->node!=node || (it->kind!=LK_BOX && it->kind!=LK_EDGE && it->kind!=LK_FIELD)) continue;
        *x=it->x; *y=it->y; *w=it->w; *h=it->h;
        return 1;
    }
    return 0;
}

/* And the element, for anything that wants to know what was clicked. */
static inline int lay_node_at(const ldoc *o, int x, int y) {
    for (int k = o->nitems - 1; k >= 0; k--) {
        const litem *it = &o->items[o->zsorted ? o->zorder[k] : k];
        if (it->node < 0) continue;
        if (x >= it->x && x < it->x + it->w
            && y >= it->y && y < it->y + it->h) return it->node;
    }
    return -1;
}
