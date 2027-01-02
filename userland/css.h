/* Style sheets: reading them, matching them, and working out what a given
 * element ends up looking like.
 *
 * The browser used to draw a page the way pages were drawn before there was
 * any CSS: headings bigger, links blue, everything in one column. That is a
 * defensible answer for a document, and it is the wrong answer for the web
 * as it is, where the difference between a menu and a list of links, or
 * between a sidebar and the article, exists only in a style sheet. Without
 * one, a page is not simplified. It is read in the wrong order.
 *
 * What is here is the part of CSS that decides what a page looks like:
 * selectors with the three combinators that matter, the cascade in
 * specificity and then source order, inheritance for the properties that
 * inherit, and the box model. What is not here is everything whose absence
 * changes where a box sits rather than whether the page makes sense:
 * floats, positioning, grid, transitions, media queries beyond width.
 *
 * Nothing is allocated, here or anywhere in this program.
 */
#pragma once
#include "zelr.h"
#include "web.h"
#include "dom.h"

/* Measured against what a real site sends rather than guessed. One
   encyclopaedia article's two sheets are two hundred and seventeen
   kilobytes and eleven hundred rules between them; the rule and selector
   counts had room for that and the text did not, and a sheet whose text
   ran out halfway is a page styled by the first half of its stylesheet --
   which looks like a layout bug and is not one. GitHub's repository page
   sends twenty-five thousand rules: at sixteen thousand the rest were
   lost, its visually hidden headings and its closed menu's rules among
   them, and the page showed its navigation drawer open. The tables are
   zero data, given memory only as a page fills them. */
#define CSS_RULES   32000
#define CSS_SELS    80000
#define CSS_DECLS   160000
#define CSS_TEXT    (6 * 1024 * 1024)
#define CSS_MAXCLS  4
/* The insides of every :not() in the sheets. CNN's page has more than six
   thousand, and a selector past the 2048 there were room for was dropped
   whole: the bars between its ribbon's headlines, and whatever else came
   late in its sheet. The sheet is mapped, so room not used costs nothing. */
#define CSS_NEGS    16384
/* What the page's own sheets leave at the end of the tables for a script's
   selector (querySelector parses into the sheet, jsdom.h jd_sel_open):
   GitHub's sheets filled them, and every selector a script asked with but
   a bare tag name found nothing. Used only while csheet.query is set. */
#define CSS_QUERY_SELS 512
#define CSS_QUERY_NEGS 64
#define CSS_QUERY_TEXT (32 * 1024)
#define CSS_LAYERS  64
#define CSS_UNLAYERED 0x7FFF      /* a rule in no layer, stronger than any in one */

/* --- what can be said about a box ---------------------------------------- */

enum {
    P_NONE = 0,
    P_COLOR, P_COLOR_SCHEME, P_BACKGROUND, P_BG_CLIP, P_CONTAINER, P_CONTAINER_NAME, P_CONTAINER_TYPE, P_DISPLAY, P_FONT_SIZE, P_FONT_WEIGHT,
    P_FONT_STYLE, P_FONT_FAMILY, P_TEXT_ALIGN, P_TEXT_DECORATION,
    P_MARGIN_T, P_MARGIN_R, P_MARGIN_B, P_MARGIN_L,
    P_PADDING_T, P_PADDING_R, P_PADDING_B, P_PADDING_L,
    P_BORDER_T, P_BORDER_R, P_BORDER_B, P_BORDER_L, P_BORDER_COLOR,
    P_WIDTH, P_MAX_WIDTH, P_HEIGHT, P_LINE_HEIGHT, P_WHITE_SPACE, P_TEXT_WRAP, P_WRAP_STYLE, P_WRAP_MODE,
    P_LIST_STYLE, P_RADIUS, P_TEXT_INDENT, P_VISIBILITY, P_OPACITY,
    P_ANIMATION, P_ANIM_NAME, P_ANIM_FILL, P_ANIM_COUNT, P_ANIM_STATE, P_ANIM_DIRECTION,
    P_FLEX_DIR, P_JUSTIFY, P_ALIGN_ITEMS, P_FLEX_WRAP, P_GAP, P_FLEX_GROW,
    P_MIN_WIDTH, P_MIN_HEIGHT, P_MAX_HEIGHT, P_BOX_SIZING,
    P_POSITION, P_TOP, P_RIGHT, P_BOTTOM, P_LEFT,
    P_VALIGN, P_SPACING, P_COLLAPSE, P_TABLE_LAYOUT, P_OVERFLOW, P_CLIP, P_FLOAT, P_CLEAR, P_TRANSFORM,
    P_GRID_COLS, P_GRID_COLUMN, P_GRID_AREAS, P_GRID_AREA, P_GRID_FLOW, P_GRID_AUTO_COLS,
    P_GRID_COL_START, P_GRID_COL_END, P_GRID_ROW, P_GRID_ROW_START, P_GRID_ROW_END, P_GRID_ROWS, P_GRID_AUTO_ROWS,
    P_TEXT_TRANSFORM, P_ORDER, P_ALIGN_SELF, P_FLEX, P_FLEX_BASIS, P_FLEX_SHRINK, P_ASPECT,
    P_MASK,
    P_BG_IMAGE, P_BG_LAYER, P_BG_SIZE, P_BG_POS, P_BG_REPEAT, P_MASK_LAYER, P_FILTER, P_BACKDROP, P_OBJECT_FIT,
    P_CONTENT,       /* what a ::before or ::after says, read by the layout (lay_generated) */
    P_CUSTOM,        /* --name: value, kept as the text "--name:value" */
    P_DEFER,         /* a shorthand whose value has var() in it: "name:value" */
    P_CONTENT_VIS,   /* content-visibility */
    P_ROW_GAP, P_COL_GAP,
    P_JUSTIFY_ITEMS, P_JUSTIFY_SELF, P_PLACE_ITEMS, P_PLACE_SELF,
    P_FILL, P_STROKE,
    P_Z_INDEX, P_ISOLATION,
    P_LINE_CLAMP,
    P_TEXT_OVERFLOW,
    P_OVERFLOW_WRAP, P_WORD_BREAK,
    P_LETTER_SPACING,
    P_COLUMN_COUNT, P_COLUMN_WIDTH, P_COLUMNS,
    P_OBJECT_POS, P_BOX_SHADOW, P_TEXT_SHADOW,
    P_COUNT
};

/* Where an element sits.

   STATIC is the flow. RELATIVE is the flow, drawn somewhere else, and
   the space it would have taken is still taken. ABSOLUTE and FIXED are
   out of the flow entirely, measured from an ancestor and from the
   window respectively, and take no space at all. */
enum { POS_STATIC = 0, POS_RELATIVE, POS_ABSOLUTE, POS_FIXED, POS_STICKY };

/* What an offset of `auto` is, which is not the same as zero: an
   absolute box with no top and no bottom stays where the flow put it. */
#define CSS_AUTO_OFF ((short)-32768)

enum { D_INLINE = 0, D_BLOCK, D_INLINE_BLOCK, D_LIST_ITEM, D_NONE,
       D_TABLE_CELL, D_FLEX, D_TABLE, D_TABLE_ROW, D_TABLE_GROUP,
       D_INLINE_FLEX, D_GRID, D_CONTENTS };

/* Where a table cell's contents sit when the row is taller than they are.
   Baseline is what nothing asked for, and a cell treats it as the middle,
   which is what a row does for its cells unless told otherwise. */
enum { VA_BASELINE = 0, VA_TOP, VA_MIDDLE, VA_BOTTOM };

/* A flex container's own settings, and a flex item's one of them.
 *
 * display:flex used to fall through to block, which is not a small
 * difference: every row on every modern page came out as a column. A menu
 * across the top of a site became the menu down the side of nothing, and no
 * amount of getting the pictures right was going to fix it. */
enum { FD_ROW = 0, FD_ROW_REVERSE, FD_COLUMN, FD_COLUMN_REVERSE };
enum { JC_START = 0, JC_CENTER, JC_END, JC_BETWEEN, JC_AROUND, JC_EVENLY };
enum { AI_STRETCH = 0, AI_START, AI_CENTER, AI_END, AI_BASELINE };
enum { A_LEFT = 0, A_CENTER, A_RIGHT, A_JUSTIFY };
enum { WS_NORMAL = 0, WS_PRE, WS_NOWRAP, WS_PRE_WRAP, WS_PRE_LINE };
enum { LS_DISC = 0, LS_DECIMAL, LS_NONE, LS_CIRCLE, LS_SQUARE };

/* A length, kept as it was written and resolved when the thing it is
   relative to is known. Resolving at parse time means guessing the font size
   and the containing width, and a guess that is wrong is a layout that is
   wrong everywhere the guess was used. */
enum { U_PX = 0, U_EM, U_REM, U_PCT, U_VW, U_VH, U_AUTO };

/* The window, for the units that are a fraction of it. Set by the layout
   before it runs, because the page is measured against the window it is
   being laid out in and nothing here can ask.

   Without these, `width:100vw` is a hundred pixels: the unit is dropped and
   the number is taken as it stands. An overlay meant to cover the window
   comes out an inch wide, and everything the page put inside it is folded
   into a column one word across. */
static int css_view_w;
static int css_container_w = -1;    /* content width while applying a declaration */
static int css_view_h;
/* What a media query's width adds to it: a viewport's width counts the
   scroll bar drawn beside it, as the standard has it and as every browser
   on a desktop does. The browser's window of 860 laid its page out in 828
   and answered max-width: 833px, so Apple's bar was its narrow one, where a
   browser with the same room answers no. The browser sets it; 0 elsewhere. */
static int css_mq_extra;

/* What a percentage height is a percentage of: the parent's content height
   when the parent was given a height of its own, -1 when it was not. The
   layout sets it before an element's rules are applied (layout.h,
   lay_style), since nothing here can see the parent. */
static int css_parent_h = -1;

typedef struct {
    /* Hundredths of the unit, and an int rather than a short because a
       short holds 327.67 of anything. Pages are full of `width:960px` and
       `max-width:1140px`, which at a hundredth each are 96000 and 114000
       and do not fit: the first came back as 304 and the second as a
       negative number, so one box was a third of the width it asked for
       and the other had no ceiling at all. Both on a page whose markup and
       stylesheet were perfectly ordinary. */
    int v;
    unsigned char unit;
} clen;

typedef struct {
    short x, y;
    unsigned char xp, yp;   /* percentages of the remaining space */
} cposition;

typedef struct {
    u32 rgba;
    signed char x, y, spread;
    unsigned char blur;
} cshadow;

typedef struct {
    cposition obj_pos;
    cshadow shadow, text_shadow[2];
    u32 color, background, border_color;
    short font_px;
    short font_up;                       /* the parent's, which an em of a font size is of */
    unsigned char display_up;            /* the parent's display, for display: inherit */
    const char *anim_name;
    unsigned short anim_len;
    unsigned char anim_fill, anim_once, anim_paused, anim_reverse;
    unsigned char opacity_pct;
    unsigned char op_hidden;             /* an opacity near nothing (lay_style makes it hidden) */
    unsigned char bold, italic, mono, icon_font;
    unsigned char underline, strike;
    unsigned char display, align, white, list, visible, balance;
    unsigned char has_bg;
    /* A background partly see-through: its own colour and how much of it
       (255 all). `background` is that laid over the parent's, for what is
       drawn on it; the box itself is drawn over whatever is under it. */
    unsigned char bg_a;
    u32 bg_raw;
    short mt, mr, mb, ml;
    short pt, pr, pb, pl;
    short bt, br, bb, bl;
    short width, max_width, height;      /* -1 for auto */
    short min_width, min_height, max_height;
    /* The height a percentage inside resolves against when this box is a
       link or other inline, which is no box: its containing block's, passed
       through (layout.h, lay_style). -1 when that is auto. */
    short cb_h;

    /* Whether width means the content box or the whole box.

       border-box is what nearly every page written this decade sets on
       everything, because content-box makes a box with padding wider
       than the number you asked for. A browser that ignores it lays
       every such page out too wide, compounding at every nesting. */
    unsigned char border_box, parent_border_box;

    /* Taken out of the flow, or offset from where it would have been.
       See lay_positioned in layout.h. */
    unsigned char position;
    short top, right_off, bottom, left;  /* -32768 for auto */
    short line_h;                        /* per cent of the font size */
    short radius, indent;

    /* Set on a flex container, and read by its children's layout rather
       than by their own style. */
    unsigned char flex_dir, justify, align_items, flex_wrap;
    short gap, row_gap;                  /* between columns, and between rows */
    short grow;                          /* this element's own flex-grow */

    /* A table's: the room between its cells (-1 when nothing said, which is
       two pixels, or cellspacing), inherited the way border-spacing is;
       whether its cells share their borders (border-collapse, inherited);
       and a cell's own vertical-align. */
    short spacing;
    unsigned char collapse, table_fixed;
    unsigned char valign;

    /* Something written to be read aloud and not seen: clipped to nothing,
       or a box a pixel across with its overflow hidden. Screen readers get
       "skip to content" and the rest of a page's labels from these, and
       drawn they are words scattered over the top of every page. */
    unsigned char clip, gone;

    /* Floated to one side (1 left, 2 right) and cleared past floats (1 left,
       2 right, 3 both). See layout.h, lay_float. flow_root: display:
       flow-root, a block that is a formatting context of its own
       (lay_beside_floats). cv_hidden: content-visibility: hidden, a box
       drawn with nothing inside it, which a display rule does not undo. */
    unsigned char floated, clear, flow_root, cv_hidden;

    /* Painted through a mask this cannot draw: an icon is often a square of
       the text colour with the icon's shape as its mask, and drawn without
       the mask it is a black square. Its background is left out, unless the
       mask is a picture (bg_mask) or a supported gradient. */
    unsigned char masked;

    /* A background picture: the url(...) as written, or null. With bg_mask
       it is a mask instead, the background colour painted through it (an
       icon drawn as a square of colour in the shape of a picture). How big
       it is drawn (bg_fit: 0 by bg_sw and bg_sh, pixels or with bg_swp and
       bg_shp percentages of the box, -1 for auto; 1 cover; 2 contain), where
       (bg_px and bg_py, percentages when bg_ppx and bg_ppy are set, else
       pixels) and whether it repeats (0 both ways, 1 not, 2 across, 3 down):
       the drawing is the browser's (browser.c, draw_background). */
    /* How a picture fills its box when their shapes differ (object-fit): 0
       stretched to it, 1 contain, 2 cover, 3 its own size, 4 scale-down. */
    unsigned char obj_fit, image_blur, backdrop;

    const char *bg_img;
    /* And a linear or radial gradient among the layers: its text, or null, and
       whether it is under the picture (written after it) or over it. */
    const char *bg_grad, *text_gradient, *mask_grad;
    unsigned char bg_clip_text;
    unsigned char bg_mask, bg_fit, bg_rep, bg_swp, bg_shp, bg_ppx, bg_ppy;
    short bg_sw, bg_sh, bg_px, bg_py, bg_dx, bg_dy;

    /* Preserve straight text colour until the background has cascaded. */
    unsigned char ink_alpha;
    /* The parent's colour and opacity, for color: inherit and unset, which
       must undo a rule that came before them (the browser's link colour);
       and the parent's background, what is behind a box whose own background
       a later rule takes away (the browser's button grey). */
    unsigned char ink_alpha_up;
    unsigned char dark, dark_up;  /* used color scheme and inherited value */
    u32 color_up, background_up;

    /* A transform's translation: pixels, plus a percentage of the box's own
       width or height (layout.h, lay_translate). Nothing else a transform
       does is drawn. */
    short tx_px, ty_px, tx_pct, ty_pct;

    /* A grid's columns, as the text of grid-template-columns (an offset into
       the sheet's text, -1 for none), read by lay_grid; and how many columns
       an item spans (0 one, -1 all of them). */
    const char *container_names;
    unsigned char container_width;
    const char *grid_cols, *grid_areas, *garea;  /* the texts, or null; the layout keeps them alive */

    /* grid-auto-columns, the size of a column the items make for
       themselves (null: auto); and whether grid-auto-flow is column, which
       lays the items out along one row, a new column each. */
    const char *grid_auto;
    unsigned char gflow_col;

    /* grid-template-rows and grid-auto-rows, as written (null: none, auto):
       the rows' sizes, where they were each as tall as what is in it. */
    const char *grid_rows, *grid_auto_rows;

    /* Where an item is placed along a grid's columns, as written:
       grid-column, and its two longhands (layout.h, lay_grid_place). */
    const char *gcol, *gcol_s, *gcol_e;
    /* And along its rows, and grid-area written as lines (1 / 2 / 3 / 4)
       rather than a name. */
    const char *grid_row, *grid_row_s, *grid_row_e, *gplace;

    /* text-transform (1 upper, 2 lower, 3 capitalise), inherited; a flex or
       grid item's order; its align-self (-1 for the container's); its flex
       basis in pixels (-1 for auto) and shrink; and aspect-ratio as a
       width and a height in hundredths (0 for none). */
    unsigned char ttrans;
    signed char align_self;
    /* Across a grid's cells: the grid's justify-items, and an item's
       justify-self (-1 for the grid's). The same values as align-items. */
    unsigned char justify_items;
    signed char justify_self;
    /* A drawing's paint as the sheet gives it, inherited as CSS has it: 0
       when nothing said, 1 the colour here, 2 none, 3 currentColor (svg.h
       takes it for the root of a drawing written into the page). */
    u32 fill, stroke;
    unsigned char fill_said, stroke_said;
    /* z-index: z_set is 0 for auto, which makes no stacking context
       (layout.h, lay_z_enter). Not inherited. */
    unsigned char z_set, isolate;
    int zidx;
    /* -webkit-line-clamp: how many lines are shown, 0 for all; and
       text-overflow: ellipsis. Neither inherited. */
    short line_clamp;
    /* overflow-wrap: break-word or anywhere (bit 1), word-break: break-all
       or break-word (bit 2): a word wider than its line may be broken.
       Bit 4 distinguishes anywhere, whose breaks also reduce the minimum
       content width. Inherited, as both properties are. */
    unsigned char wbreak;
    /* letter-spacing in pixels, after every letter; inherited. */
    short lspace;
    /* column-count and column-width (pixels): 0 for auto. */
    short col_n, col_w;
    unsigned char ellipsis;
    short order, basis, shrink;
    unsigned char basis_pct;  /* the basis was a percentage of the row (lay_flex) */
    int ratio_w, ratio_h;
    int ratio_up_w, ratio_up_h;   /* the parent's, for aspect-ratio: inherit */

    /* Whether width was a percentage, which a box being measured for how
       wide its contents want to be cannot resolve: it is auto there, as the
       rules have it (layout.h, lay_drawing). */
    unsigned char width_pct;
    /* And height: a positioned box's is of its containing box's height,
       which is known only once that box is laid out (layout.h, lay_block's
       second look at what is placed against it). */
    unsigned char height_pct;
    /* And a top or a bottom in a percentage, of the same height, auto until
       it is known. */
    unsigned char off_pct;

    /* The custom properties in force, as the head of a chain the layout
       keeps (layout.h, lay_var_*); inherited, as custom properties are.
       -1 for none. */
    int vars;
    short gspan;
} cstyle;

/* --- the text of a sheet -------------------------------------------------
 *
 * Every string a sheet needs lives in one arena, so a rule is a handful of
 * ints and nothing has to be freed. */

typedef struct {
    short tag;                /* a T_* tag, or -1 for any */
    int   tname;              /* an element this has no T_ for, by name
                                 (lower case, into the text), or -1 */
    int   id;                 /* into the text, or -1 */
    int   cls[CSS_MAXCLS];
    short ncls;
    short combinator;         /* how it joins the part to its left */
    short pseudo;
    short nth_a, nth_b;       /* An+B for :nth-*, or first and count for :has */
    int   neg;                /* a compound it must not match (:not), or -1 */
    short nneg;               /* and how many in a row there, :not(a, b, c) */
} csel;

enum { CB_FIRST = 0, CB_DESC, CB_CHILD, CB_NEXT, CB_LATER, CB_BRANCH = 8 };
#define CSS_RELATIVE_PARTS 32
enum { PS_NONE = 0, PS_HOVER, PS_LINK, PS_VISITED, PS_FIRST_CHILD, PS_ROOT,
       PS_LAST_CHILD, PS_ONLY_CHILD, PS_FIRST_OF_TYPE, PS_LAST_OF_TYPE, PS_ONLY_OF_TYPE,
       PS_EMPTY, PS_CHECKED, PS_DISABLED, PS_ENABLED, PS_NEVER,
       PS_SCOPE, PS_FOCUS, PS_FOCUS_WITHIN, PS_OPEN, PS_POPOVER, PS_REQUIRED, PS_OPTIONAL, PS_HAS,
       PS_NTH_CHILD, PS_NTH_OF_TYPE, PS_NTH_LAST_CHILD, PS_TARGET };

typedef struct {
    short prop;
    int   value;              /* into the text */
} cdecl;

typedef struct {
    int sel_at, sel_n;        /* the compound parts, leftmost first */
    int decl_at, decl_n;
    int spec;                 /* ids, then classes, then element names */
    int order;
    /* The window widths the rule is for, from the media queries round it:
       at least mq_lo and at most mq_hi pixels, -1 for no bound. */
    short mq_lo, mq_hi;
    short mq_shortest, mq_tallest, container;
    unsigned char mq_orientation, passes;
    short layer;              /* its @layer's rank (css_layer), or CSS_UNLAYERED */
    short pe;                 /* 0 for the element, or the ::before (1) or ::after (2) it styles */
} crule;

/* Width queries are evaluated at layout time, after a grid or flex
   container has assigned the ancestor its actual content width. */
#define CSS_ANIMATIONS 256
typedef struct { int name, at, count; } css_animation;
#define CSS_CONTAINERS 1024
typedef struct { int name; short lo, hi, parent; } css_container;

typedef struct {
    css_container containers[CSS_CONTAINERS];
    int ncontainers;
    css_animation animations[CSS_ANIMATIONS];
    int nanimations;
    crule rules[CSS_RULES];
    int   nrules;
    int   ua_rules;           /* how many of them are the browser's own */
    int   plain_at, plain_end;  /* which of those dress a page with no rules of its own */
    csel  sels[CSS_SELS];
    int   nsels;
    cdecl decls[CSS_DECLS];
    int   ndecls;
    csel  negs[CSS_NEGS];     /* compounds inside :not(...) and :has(...) */
    int   nnegs;
    char  text[CSS_TEXT];
    int   used;
    int   overflowed;
    int   query;              /* a script's selector is being read: the reserve may be used */
    char  layers[CSS_LAYERS][48];  /* @layer names, in the order they were first named */
    int   nlayers;
} csheet;

/* Where an element's own style attribute landed.
 *
 * Parsed once when the page is read rather than every time it is laid out,
 * because laying out happens again on every resize and parsing the same
 * twenty declarations on every one of them is the kind of work that makes
 * dragging a window edge feel broken. Indexed by DOM node. */
typedef struct {
    int at, n;
} cinline;

static inline int css_put(csheet *s, const char *p, int len) {
    int at = s->used;
    if (s->used + len + 1 >= CSS_TEXT - (s->query ? 0 : CSS_QUERY_TEXT)) { s->overflowed = 1; return -1; }
    for (int i = 0; i < len; i++) s->text[s->used++] = p[i];
    s->text[s->used++] = 0;
    return at;
}

static inline int css_put_lower(csheet *s, const char *p, int len) {
    int at = s->used;
    if (s->used + len + 1 >= CSS_TEXT - (s->query ? 0 : CSS_QUERY_TEXT)) { s->overflowed = 1; return -1; }
    for (int i = 0; i < len; i++) s->text[s->used++] = w_lower(p[i]);
    s->text[s->used++] = 0;
    return at;
}

/* --- colours -------------------------------------------------------------
 *
 * Hex in three or six digits, the rgb and rgba functions, and all 148 of
 * CSS's named colours: with sixty of them, Craigslist's lavender watermark
 * was drawn in the text colour across its search box, and brown was a digit
 * out. Transparency is composited against white rather than kept, because
 * there is no compositing in the layout below and a half transparent
 * background drawn opaque is closer to right than one drawn solid. */

typedef struct { const char *name; u32 rgb; } cnamed;

static const cnamed CSS_NAMES[] = {
    { "aliceblue", 0xF0F8FF },            { "antiquewhite", 0xFAEBD7 },         { "aqua", 0x00FFFF },
    { "aquamarine", 0x7FFFD4 },           { "azure", 0xF0FFFF },                { "beige", 0xF5F5DC },
    { "bisque", 0xFFE4C4 },               { "black", 0x000000 },                { "blanchedalmond", 0xFFEBCD },
    { "blue", 0x0000FF },                 { "blueviolet", 0x8A2BE2 },           { "brown", 0xA52A2A },
    { "burlywood", 0xDEB887 },            { "cadetblue", 0x5F9EA0 },            { "chartreuse", 0x7FFF00 },
    { "chocolate", 0xD2691E },            { "coral", 0xFF7F50 },                { "cornflowerblue", 0x6495ED },
    { "cornsilk", 0xFFF8DC },             { "crimson", 0xDC143C },              { "cyan", 0x00FFFF },
    { "darkblue", 0x00008B },             { "darkcyan", 0x008B8B },             { "darkgoldenrod", 0xB8860B },
    { "darkgray", 0xA9A9A9 },             { "darkgreen", 0x006400 },            { "darkgrey", 0xA9A9A9 },
    { "darkkhaki", 0xBDB76B },            { "darkmagenta", 0x8B008B },          { "darkolivegreen", 0x556B2F },
    { "darkorange", 0xFF8C00 },           { "darkorchid", 0x9932CC },           { "darkred", 0x8B0000 },
    { "darksalmon", 0xE9967A },           { "darkseagreen", 0x8FBC8F },         { "darkslateblue", 0x483D8B },
    { "darkslategray", 0x2F4F4F },        { "darkslategrey", 0x2F4F4F },        { "darkturquoise", 0x00CED1 },
    { "darkviolet", 0x9400D3 },           { "deeppink", 0xFF1493 },             { "deepskyblue", 0x00BFFF },
    { "dimgray", 0x696969 },              { "dimgrey", 0x696969 },              { "dodgerblue", 0x1E90FF },
    { "firebrick", 0xB22222 },            { "floralwhite", 0xFFFAF0 },          { "forestgreen", 0x228B22 },
    { "fuchsia", 0xFF00FF },              { "gainsboro", 0xDCDCDC },            { "ghostwhite", 0xF8F8FF },
    { "gold", 0xFFD700 },                 { "goldenrod", 0xDAA520 },            { "gray", 0x808080 },
    { "green", 0x008000 },                { "greenyellow", 0xADFF2F },          { "grey", 0x808080 },
    { "honeydew", 0xF0FFF0 },             { "hotpink", 0xFF69B4 },              { "indianred", 0xCD5C5C },
    { "indigo", 0x4B0082 },               { "ivory", 0xFFFFF0 },                { "khaki", 0xF0E68C },
    { "lavender", 0xE6E6FA },             { "lavenderblush", 0xFFF0F5 },        { "lawngreen", 0x7CFC00 },
    { "lemonchiffon", 0xFFFACD },         { "lightblue", 0xADD8E6 },            { "lightcoral", 0xF08080 },
    { "lightcyan", 0xE0FFFF },            { "lightgoldenrodyellow", 0xFAFAD2 }, { "lightgray", 0xD3D3D3 },
    { "lightgreen", 0x90EE90 },           { "lightgrey", 0xD3D3D3 },            { "lightpink", 0xFFB6C1 },
    { "lightsalmon", 0xFFA07A },          { "lightseagreen", 0x20B2AA },        { "lightskyblue", 0x87CEFA },
    { "lightslategray", 0x778899 },       { "lightslategrey", 0x778899 },       { "lightsteelblue", 0xB0C4DE },
    { "lightyellow", 0xFFFFE0 },          { "lime", 0x00FF00 },                 { "limegreen", 0x32CD32 },
    { "linen", 0xFAF0E6 },                { "magenta", 0xFF00FF },              { "maroon", 0x800000 },
    { "mediumaquamarine", 0x66CDAA },     { "mediumblue", 0x0000CD },           { "mediumorchid", 0xBA55D3 },
    { "mediumpurple", 0x9370DB },         { "mediumseagreen", 0x3CB371 },       { "mediumslateblue", 0x7B68EE },
    { "mediumspringgreen", 0x00FA9A },    { "mediumturquoise", 0x48D1CC },      { "mediumvioletred", 0xC71585 },
    { "midnightblue", 0x191970 },         { "mintcream", 0xF5FFFA },            { "mistyrose", 0xFFE4E1 },
    { "moccasin", 0xFFE4B5 },             { "navajowhite", 0xFFDEAD },          { "navy", 0x000080 },
    { "oldlace", 0xFDF5E6 },              { "olive", 0x808000 },                { "olivedrab", 0x6B8E23 },
    { "orange", 0xFFA500 },               { "orangered", 0xFF4500 },            { "orchid", 0xDA70D6 },
    { "palegoldenrod", 0xEEE8AA },        { "palegreen", 0x98FB98 },            { "paleturquoise", 0xAFEEEE },
    { "palevioletred", 0xDB7093 },        { "papayawhip", 0xFFEFD5 },           { "peachpuff", 0xFFDAB9 },
    { "peru", 0xCD853F },                 { "pink", 0xFFC0CB },                 { "plum", 0xDDA0DD },
    { "powderblue", 0xB0E0E6 },           { "purple", 0x800080 },               { "rebeccapurple", 0x663399 },
    { "red", 0xFF0000 },                  { "rosybrown", 0xBC8F8F },            { "royalblue", 0x4169E1 },
    { "saddlebrown", 0x8B4513 },          { "salmon", 0xFA8072 },               { "sandybrown", 0xF4A460 },
    { "seagreen", 0x2E8B57 },             { "seashell", 0xFFF5EE },             { "sienna", 0xA0522D },
    { "silver", 0xC0C0C0 },               { "skyblue", 0x87CEEB },              { "slateblue", 0x6A5ACD },
    { "slategray", 0x708090 },            { "slategrey", 0x708090 },            { "snow", 0xFFFAFA },
    { "springgreen", 0x00FF7F },          { "steelblue", 0x4682B4 },            { "tan", 0xD2B48C },
    { "teal", 0x008080 },                 { "thistle", 0xD8BFD8 },              { "tomato", 0xFF6347 },
    { "turquoise", 0x40E0D0 },            { "violet", 0xEE82EE },               { "wheat", 0xF5DEB3 },
    { "white", 0xFFFFFF },                { "whitesmoke", 0xF5F5F5 },           { "yellow", 0xFFFF00 },
    { "yellowgreen", 0x9ACD32 },
    { "transparent", 0xFFFFFF },
    { 0, 0 }
};

static inline int css_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Returns 1 and writes the colour, or 0 when the text is not one. */
/* How opaque the last colour read was, 0 to 255: a background that is
   (nearly) transparent is no background, and text in a transparent colour
   is text nobody is meant to see, where both used to be drawn white. */
static int css_last_alpha = 255;
static u32 css_last_raw;         /* the last colour read, before it was laid over white */

/* CSS angles are not lengths. Keep fractional turns and radians until
   the last conversion, and bound very large values before integer math. */
static inline int css_component(const char **p, float *value) {
    const char *s = *p;
    int negative = *s == '-', digits = 0;
    if (negative || *s == '+') s++;
    float x = 0;
    while (*s >= '0' && *s <= '9') {
        if (x < 10000000) x = x*10 + (*s-'0');
        digits = 1;
        s++;
    }
    if (*s == '.') {
        s++;
        float unit = 0.1f;
        while (*s >= '0' && *s <= '9') {
            x += unit * (*s-'0');
            unit *= 0.1f;
            digits = 1;
            s++;
        }
    }
    if (!digits) return 0;
    *value = negative ? -x : x;
    *p = s;
    return 1;
}

static inline float css_degrees(float x, const char *unit) {
    if (w_starts_fold(unit, "turn")) x *= 360;
    else if (w_starts_fold(unit, "rad")) x *= 57.2957795f;
    else if (w_starts_fold(unit, "grad")) x *= 0.9f;
    if (!(x >= -1e9f && x <= 1e9f)) return 0;
    int whole = (int)x;
    x = (float)(whole % 360) + (x - (float)whole);
    return x < 0 ? x+360 : x;
}

/* hsl(h, s%, l%) as RGB, in whole numbers: h in degrees, s and l in
   hundredths of one. */
static inline u32 css_hsl(int h, int s, int l) {
    h %= 360;
    if (h < 0) h += 360;
    int c = (100 - (2 * l - 100 < 0 ? 100 - 2 * l : 2 * l - 100)) * s / 100;   /* chroma, % */
    int hp = h * 100 / 60;                                                   /* h' in hundredths */
    int m2 = hp % 200 - 100;
    int x = c * (100 - (m2 < 0 ? -m2 : m2)) / 100;
    int r = 0, g = 0, b = 0;
    if (hp < 100) { r = c; g = x; }
    else if (hp < 200) { r = x; g = c; }
    else if (hp < 300) { g = c; b = x; }
    else if (hp < 400) { g = x; b = c; }
    else if (hp < 500) { r = x; b = c; }
    else { r = c; b = x; }
    int m = l - c / 2;
    r = (r + m) * 255 / 100; g = (g + m) * 255 / 100; b = (b + m) * 255 / 100;
    if (r < 0) r = 0;
    if (g < 0) g = 0;
    if (b < 0) b = 0;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (u32)((r << 16) | (g << 8) | b);
}

/* --- oklab and oklch --------------------------------------------------------
 *
 * How Tailwind 4 writes its whole palette -- --color-red-500: oklch(63.7%
 * .237 25.331) -- so a page built with it had no colours: every background
 * and every word that took one from the palette was left as it was. Read
 * with Bjorn Ottosson's matrices: oklab to the cone responses, cubed to
 * linear light, to linear sRGB, then the sRGB curve. There is no maths
 * library here, so the roots and the sine are worked out below. */

/* y with y^n == x, for x >= 0: Newton's method from above the root, where it
   only comes down. */
static inline float css_root(float x, int n) {
    if (x <= 0) return 0;
    float y = x > 1 ? x : 1;
    for (int i = 0; i < 80; i++) {
        float p = 1;
        for (int k = 0; k < n - 1; k++) p *= y;
        float ny = y - (p * y - x) / (n * p);
        if (!(ny < y)) break;
        y = ny;
    }
    return y;
}

/* Linear light, 0 to 1, as an sRGB byte. */
static inline int css_srgb_byte(float x) {
    if (x <= 0) return 0;
    if (x >= 1) return 255;
    float x5 = x * x * x * x * x;
    float v = x <= 0.0031308f ? 12.92f * x : 1.055f * css_root(x5, 12) - 0.055f;  /* x^(5/12) */
    int b = (int)(v * 255 + 0.5f);
    return b < 0 ? 0 : b > 255 ? 255 : b;
}

/* The sine and cosine of an angle in degrees, by a series after the angle is
   brought within a quarter turn. */
static inline void css_sincos(float deg, float *sn, float *cs) {
    /* Repeated subtraction stops making progress at large magnitudes. */
    if (!(deg >= -1e9f && deg <= 1e9f)) deg = 0;
    if (deg < 0 || deg >= 360) {
        int whole = (int)deg;
        deg = (float)(whole % 360) + (deg - (float)whole);
        if (deg < 0) deg += 360;
    }
    int quarter = (int)(deg / 90);
    float t = (deg - quarter * 90) * 3.14159265f / 180;
    float t2 = t * t;
    float sv = t * (1 - t2 / 6 * (1 - t2 / 20 * (1 - t2 / 42 * (1 - t2 / 72))));
    float cv = 1 - t2 / 2 * (1 - t2 / 12 * (1 - t2 / 30 * (1 - t2 / 56)));
    if (quarter == 0) { *sn = sv; *cs = cv; }
    else if (quarter == 1) { *sn = cv; *cs = -sv; }
    else if (quarter == 2) { *sn = -sv; *cs = -cv; }
    else { *sn = -cv; *cs = sv; }
}

/* Inverse of the cube-root LMS transform shared by OKLab and colour mixes. */
static inline u32 css_from_lms(float l_, float m_, float s_) {
    float l = l_ * l_ * l_, m = m_ * m_ * m_, q = s_ * s_ * s_;
    float r = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * q;
    float g = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * q;
    float b = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * q;
    return (u32)((css_srgb_byte(r) << 16) | (css_srgb_byte(g) << 8) | css_srgb_byte(b));
}

/* oklab(L a b / alpha) or oklch(L C h / alpha) as RGB: L a number or a
   percentage of 1, a and b of 0.4, C of 0.4 too, h in degrees; "none" is
   nought. 0 when it cannot be read. */
static inline int css_oklab(const char *s, int polar, u32 *out, int *alpha) {
    while (*s && *s != '(') s++;
    if (!*s) return 0;
    s++;
    float v[4] = { 0, 0, 0, 1 };
    int n = 0, slash = 0;
    while (*s && *s != ')' && n < 4) {
        while (*s == ' ' || *s == ',') s++;
        if (*s == '/') { slash = 1; s++; continue; }
        if (*s == ')') break;
        if (w_starts_fold(s, "none")) { s += 4; v[n++] = 0; continue; }
        float x;
        if (!css_component(&s, &x)) return 0;
        int k = slash ? 3 : n;
        if (polar && k == 2) x = css_degrees(x, s);
        if (*s == '%') {
            s++;
            x = k == 0 || k == 3 ? x / 100 : x * 0.004f;   /* L and alpha of 1; the rest of 0.4 */
        }
        while (*s && *s != ' ' && *s != ',' && *s != '/' && *s != ')') s++;   /* deg */
        v[k] = x;
        if (!slash) n++;
        if (slash) break;
    }
    if (n < 3) return 0;
    float L = v[0], A = v[1], B = v[2];
    if (polar) {
        float sn, cs;
        css_sincos(v[2], &sn, &cs);
        A = v[1] * cs;
        B = v[1] * sn;
    }
    float l_ = L + 0.3963377774f * A + 0.2158037573f * B;
    float m_ = L - 0.1055613458f * A - 0.0638541728f * B;
    float s_ = L - 0.0894841775f * A - 1.2914855480f * B;
    *out = css_from_lms(l_, m_, s_);
    int a = (int)(v[3] * 255 + 0.5f);
    *alpha = a < 0 ? 0 : a > 255 ? 255 : a;
    return 1;
}

/* A light value on the sRGB curve as linear light: ((x + 0.055) / 1.055)^2.4,
   the power as the fifth root of the twelfth. */
static inline float css_srgb_linear(float x) {
    if (x <= 0.04045f) return x / 12.92f;
    float y = (x + 0.055f) / 1.055f, y2 = y * y, y4 = y2 * y2;
    return css_root(y4 * y4 * y4, 5);
}

/* color(srgb r g b / alpha), color(srgb-linear ...) or color(display-p3 ...)
   as RGB, each part a number or a percentage of 1: substack.com gives its
   buttons' greys in display-p3, and a colour it cannot read left them none.
   Display P3 has the sRGB curve; its linear light goes into sRGB's by the
   specification's matrix. 0 for any other space. */
static inline int css_colorfn(const char *s, u32 *out, int *alpha) {
    while (*s && *s != '(') s++;
    if (!*s) return 0;
    s++;
    while (*s == ' ') s++;
    int space = w_starts_fold(s, "srgb-linear") ? 1 : w_starts_fold(s, "srgb ") ? 0
              : w_starts_fold(s, "display-p3") ? 2 : -1;
    if (space < 0) return 0;
    while (*s && *s != ' ') s++;
    float v[4] = { 0, 0, 0, 1 };
    int n = 0, slash = 0;
    while (*s && *s != ')' && n < 3) {
        while (*s == ' ') s++;
        if (*s == '/') { slash = 1; s++; continue; }
        if (*s == ')') break;
        float x = 0, scale = 1;
        int neg = 0, any = 0;
        if (w_starts_fold(s, "none")) { s += 4; any = 1; }
        if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
        while (*s >= '0' && *s <= '9') { x = x * 10 + (*s - '0'); s++; any = 1; }
        if (*s == '.') {
            s++;
            while (*s >= '0' && *s <= '9') { scale /= 10; x += (*s - '0') * scale; s++; any = 1; }
        }
        if (!any) return 0;
        if (*s == '%') { s++; x /= 100; }
        if (neg) x = -x;
        if (slash) { v[3] = x; break; }
        v[n++] = x;
    }
    if (n < 3) return 0;
    while (*s == ' ') s++;
    if (*s == '/') {
        s++;
        while (*s == ' ') s++;
        float x = 0, scale = 1;
        while (*s >= '0' && *s <= '9') { x = x * 10 + (*s - '0'); s++; }
        if (*s == '.') { s++; while (*s >= '0' && *s <= '9') { scale /= 10; x += (*s - '0') * scale; s++; } }
        if (*s == '%') x /= 100;
        v[3] = x;
    }
    float lin[3];
    for (int k = 0; k < 3; k++) lin[k] = space == 1 ? v[k] : css_srgb_linear(v[k]);
    if (space == 2) {
        float r = 1.2249401f * lin[0] - 0.2249404f * lin[1];
        float g = -0.0420569f * lin[0] + 1.0420571f * lin[1];
        float b = -0.0196376f * lin[0] - 0.0786361f * lin[1] + 1.0982735f * lin[2];
        lin[0] = r; lin[1] = g; lin[2] = b;
    }
    *out = (u32)((css_srgb_byte(lin[0]) << 16) | (css_srgb_byte(lin[1]) << 8) | css_srgb_byte(lin[2]));
    int a = (int)(v[3] * 255 + 0.5f);
    *alpha = a < 0 ? 0 : a > 255 ? 255 : a;
    return 1;
}

static inline u32 css_over(u32 rgb, int alpha, u32 bg) {
    if (alpha == 255) return rgb;
    u32 over = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        u32 front = (rgb >> shift) & 255, back = (bg >> shift) & 255;
        over |= ((front * alpha + back * (255 - alpha)) / 255) << shift;
    }
    return over;
}

static inline u32 css_ink(const cstyle *st) {
    return css_over(st->color, st->ink_alpha, st->background);
}

/* Keep straight RGB and opacity for surfaces that can composite, and
   supply an opaque colour over white to the other drawing paths. */
static inline int css_rgba_result(u32 rgb, int alpha, u32 *out) {
    css_last_raw = rgb;
    css_last_alpha = alpha;
    *out = css_over(rgb, alpha, 0xffffff);
    return 1;
}

static inline int css_plain_color(const char *s, u32 *out) {
    while (*s == ' ') s++;
    css_last_alpha = 255;
    if (w_starts_fold(s, "oklab(") || w_starts_fold(s, "oklch(") || w_starts_fold(s, "color(")) {
        u32 rgb;
        int a;
        if (!((s[0] | 32) == 'c' ? css_colorfn(s, &rgb, &a) : css_oklab(s, (s[4] | 32) == 'h', &rgb, &a))) return 0;
        return css_rgba_result(rgb, a, out);
    }
    if (w_starts_fold(s, "hsl(") || w_starts_fold(s, "hsla(") || w_starts_fold(s, "hwb(")) {
        int hwb = w_starts_fold(s, "hwb(");
        while (*s != '(') s++;
        s++;
        float c[4] = {0, 0, 0, 1};
        int n = 0;
        while (*s && *s != ')' && n < 4) {
            while (*s == ' ' || *s == ',' || *s == '/') s++;
            float x;
            if (!css_component(&s, &x)) break;
            if (n == 0) x = css_degrees(x, s);
            else {
                if (n < 3 || *s == '%') x /= 100;
                x = x < 0 ? 0 : x > 1 ? 1 : x;
            }
            while (*s && *s != ' ' && *s != ',' && *s != '/' && *s != ')') s++;
            c[n++] = x;
        }
        if (n < 3) return 0;
        int hue = (int)(c[0]+0.5f);
        u32 rgb;
        if (hwb) {
            float white = c[1], total = white + c[2];
            if (total >= 1) white /= total;
            float sat = total >= 1 ? 0 : 1-total;
            u32 pure = css_hsl(hue, 100, 50);
            rgb = 0;
            for (int bit = 0; bit <= 16; bit += 8)
                rgb |= (u32)(white*255 + sat*((pure >> bit)&255) + 0.5f) << bit;
        } else rgb = css_hsl(hue, (int)(c[1]*100+0.5f), (int)(c[2]*100+0.5f));
        return css_rgba_result(rgb, (int)(c[3]*255+0.5f), out);
    }
    if (w_same_fold(s, "transparent")) { *out = 0xFFFFFF; css_last_alpha = 0; css_last_raw = 0; return 1; }
    if (*s == '#') {
        s++;
        int d[8], n = 0;
        while (n < 8) {
            int v = css_hex(s[n]);
            if (v < 0) break;
            d[n++] = v;
        }
        int r, g, b;
        if (n >= 6) {
            r = d[0] * 16 + d[1]; g = d[2] * 16 + d[3]; b = d[4] * 16 + d[5];
            if (n == 8) css_last_alpha = d[6] * 16 + d[7];
        } else if (n >= 3) {
            /* Four digits are the short form with an alpha: normalize.css's
               a { background-color: #0000 } is transparent, and read as #000
               it drew every link on GitHub on a black box. */
            r = d[0] * 17; g = d[1] * 17; b = d[2] * 17;
            if (n == 4) css_last_alpha = d[3] * 17;
        } else {
            return 0;
        }
        return css_rgba_result((u32)((r << 16) | (g << 8) | b), css_last_alpha, out);
    }
    if (w_starts_fold(s, "rgb")) {
        while (*s && *s != '(') s++;
        if (*s) s++;
        int c[4] = { 0, 0, 0, 255 }, n = 0;
        while (*s && *s != ')' && n < 4) {
            while (*s == ' ' || *s == ',') s++;
            int v = 0, any = 0, frac = 0, fdiv = 1;
            while (*s >= '0' && *s <= '9') {
                if (v < 256) v = v * 10 + (*s - '0');
                s++;
                any = 1;
            }
            /* `.5` with no nought in front is how most sheets write a half:
               read as no number, the alpha was lost and a faint shadow
               colour was drawn solid black. */
            if (*s == '.') {
                s++;
                while (*s >= '0' && *s <= '9') {
                    if (fdiv < 1000) { frac = frac * 10 + (*s - '0'); fdiv *= 10; }
                    s++;
                    any = 1;
                }
            }
            if (*s == '%') { v = v * 255 / 100; s++; }
            else if (n == 3) v = v * 255 + frac * 255 / fdiv;   /* 0..1 alpha */
            if (!any) break;
            c[n++] = v;
            while (*s == ' ' || *s == '/' ) s++;
        }
        if (n < 3) return 0;
        int a = c[3] < 0 ? 0 : (c[3] > 255 ? 255 : c[3]);
        css_last_alpha = a;
        for (int k = 0; k < 3; k++) c[k] = c[k] < 0 ? 0 : c[k] > 255 ? 255 : c[k];
        return css_rgba_result((u32)((c[0] << 16) | (c[1] << 8) | c[2]), a, out);
    }
    for (int i = 0; CSS_NAMES[i].name; i++)
        if (w_same_fold(s, CSS_NAMES[i].name)) { *out = css_last_raw = CSS_NAMES[i].rgb; return 1; }
    return 0;
}

/* --- lengths ------------------------------------------------------------- */

static inline clen css_len(const char *s) {
    clen L; L.v = 0; L.unit = U_PX;
    while (*s == ' ') s++;
    if (w_starts_fold(s, "auto")) { L.unit = U_AUTO; return L; }
    int sign = 1;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    int v = 0, any = 0;
    while (*s >= '0' && *s <= '9') {
        if (v < 1000000) v = v * 10 + (*s - '0');
        s++;
        any = 1;
    }
    int frac = 0;
    if (*s == '.') {
        s++;
        int scale = 10;
        while (*s >= '0' && *s <= '9') {
            if (scale <= 100) {
                frac += (*s - '0') * (100 / scale);
                scale *= 10;
            }
            s++;
        }
        any = 1;
    }
    if (!any) { L.unit = U_AUTO; return L; }
    /* Hundredths, so half an em survives. Ten thousand of any unit is far
       past anything a page means and keeps the multiplications below in
       range. */
    if (v > 10000) v = 10000;
    L.v = sign * (v * 100 + frac);
    /* Not a length at all: a share of a grid, a time, an angle, a
       resolution. Read as pixels, dev.to's width: var(--w) with --w: 2fr
       made its sidebar 2 pixels wide, where a browser takes the width as
       auto. */
    static const char *const NOT_LEN[] = { "fr", "s", "ms", "deg", "grad", "rad", "turn",
                                           "dpi", "dpcm", "dppx", "hz", "khz", 0 };
    int ul = 0;
    while ((s[ul] >= 'a' && s[ul] <= 'z') || (s[ul] >= 'A' && s[ul] <= 'Z')) ul++;
    for (int k = 0; ul && NOT_LEN[k]; k++)
        if (w_len(NOT_LEN[k]) == ul && w_starts_fold(s, NOT_LEN[k])) { L.v = 0; L.unit = U_AUTO; return L; }
    if (w_starts_fold(s, "em")) L.unit = U_EM;
    else if (w_starts_fold(s, "rem")) L.unit = U_REM;
    else if (w_starts_fold(s, "vw")) L.unit = U_VW;
    else if (w_starts_fold(s, "vh")) L.unit = U_VH;
    else if (*s == '%') L.unit = U_PCT;
    else if (w_starts_fold(s, "pt")) { L.v = L.v * 4 / 3; L.unit = U_PX; }
    /* The rest were read as pixels: an article kept to max-width: 65ch was
       65 pixels wide, and a hero of min-height: 100dvh 100 pixels tall. A
       character's width and an x's height are taken as Chromium's sans
       serif has them, about 0.55em and 0.5em. The small, large and dynamic
       viewports are the one window here. Container units fall back to that
       window when no matching size container is available. */
    else if (ul == 2 && w_starts_fold(s, "ch")) { L.v = L.v * 11 / 20; L.unit = U_EM; }
    else if (ul == 2 && w_starts_fold(s, "ex")) { L.v /= 2; L.unit = U_EM; }
    else if (ul == 3 && (w_starts_fold(s, "dvh") || w_starts_fold(s, "svh") || w_starts_fold(s, "lvh")
                         || w_starts_fold(s, "cqh") || w_starts_fold(s, "cqb"))) L.unit = U_VH;
    else if (ul == 3 && css_container_w >= 0 && (w_starts_fold(s, "cqw") || w_starts_fold(s, "cqi"))) {
        long long px = (long long)L.v * css_container_w / 100;
        L.v = px > 1000000 ? 1000000 : px < -1000000 ? -1000000 : (int)px;
        L.unit = U_PX;
    }
    else if (ul == 3 && (w_starts_fold(s, "dvw") || w_starts_fold(s, "svw") || w_starts_fold(s, "lvw")
                         || w_starts_fold(s, "cqw") || w_starts_fold(s, "cqi"))) L.unit = U_VW;
    else if (ul == 4 && (w_starts_fold(s, "vmin") || w_starts_fold(s, "vmax"))) {
        int wide = css_view_w > css_view_h;
        L.unit = (w_lower(s[2]) == 'i') == wide ? U_VH : U_VW;
    }
    else if (ul == 2 && w_starts_fold(s, "in")) { L.v *= 96; L.unit = U_PX; }
    else if (ul == 2 && w_starts_fold(s, "pc")) { L.v *= 16; L.unit = U_PX; }
    else if (ul == 2 && w_starts_fold(s, "cm")) { L.v = L.v * 378 / 10; L.unit = U_PX; }
    else if (ul == 2 && w_starts_fold(s, "mm")) { L.v = L.v * 378 / 100; L.unit = U_PX; }
    else L.unit = U_PX;
    return L;
}

/* px, given what the relative units are relative to. */
static inline int css_px(clen L, int font_px, int root_px, int pct_of) {
    switch (L.unit) {
        case U_EM:  return L.v * font_px / 100;
        case U_REM: return L.v * root_px / 100;
        case U_PCT: return pct_of >= 0 ? L.v * pct_of / 10000 : 0;
        case U_VW:  return css_view_w > 0 ? L.v * css_view_w / 10000 : -1;
        case U_VH:  return css_view_h > 0 ? L.v * css_view_h / 10000 : -1;
        case U_AUTO: return -1;
        default:    return L.v / 100;
    }
}

/* --- property names ------------------------------------------------------ */

/* The shorthands of a start and an end side: inset-, padding- and
   margin-inline and -block. */
static inline int css_two_sided(const char *lower) {
    return w_same(lower, "inset-inline") || w_same(lower, "inset-block")
        || w_same(lower, "padding-inline") || w_same(lower, "padding-block")
        || w_same(lower, "margin-inline") || w_same(lower, "margin-block");
}

/* Which two properties such a shorthand sets, left to right and top to
   bottom. */
static inline void css_two_sides(const char *lower, int *first, int *second) {
    int inl = lower[w_len(lower) - 1] == 'e';           /* -inline, not -block */
    if (lower[0] == 'i') { *first = inl ? P_LEFT : P_TOP; *second = inl ? P_RIGHT : P_BOTTOM; }
    else if (lower[0] == 'p') { *first = inl ? P_PADDING_L : P_PADDING_T; *second = inl ? P_PADDING_R : P_PADDING_B; }
    else { *first = inl ? P_MARGIN_L : P_MARGIN_T; *second = inl ? P_MARGIN_R : P_MARGIN_B; }
}

typedef struct { const char *name; short prop; } cprop;

static const cprop CSS_PROPS[] = {
    { "color", P_COLOR }, { "color-scheme", P_COLOR_SCHEME },
    { "background-color", P_BACKGROUND },
    { "background", P_BACKGROUND },
    { "container", P_CONTAINER }, { "container-name", P_CONTAINER_NAME },
    { "container-type", P_CONTAINER_TYPE },
    { "display", P_DISPLAY },
    { "content", P_CONTENT },
    { "flex-direction", P_FLEX_DIR },
    { "justify-content", P_JUSTIFY },
    { "align-items", P_ALIGN_ITEMS },
    { "flex-wrap", P_FLEX_WRAP },
    { "gap", P_GAP },
    { "grid-gap", P_GAP },
    { "column-gap", P_COL_GAP },
    { "grid-column-gap", P_COL_GAP },
    { "row-gap", P_ROW_GAP },
    { "grid-row-gap", P_ROW_GAP },
    { "flex-grow", P_FLEX_GROW },
    { "flex-basis", P_FLEX_BASIS },
    { "flex-shrink", P_FLEX_SHRINK },
    { "order", P_ORDER },
    { "align-self", P_ALIGN_SELF },
    { "justify-items", P_JUSTIFY_ITEMS },
    { "justify-self", P_JUSTIFY_SELF },
    { "place-items", P_PLACE_ITEMS },
    { "place-self", P_PLACE_SELF },
    { "fill", P_FILL },
    { "stroke", P_STROKE },
    { "z-index", P_Z_INDEX }, { "isolation", P_ISOLATION },
    { "-webkit-line-clamp", P_LINE_CLAMP },  { "line-clamp", P_LINE_CLAMP },
    { "overflow-wrap", P_OVERFLOW_WRAP },    { "word-wrap", P_OVERFLOW_WRAP },
    { "word-break", P_WORD_BREAK },          { "letter-spacing", P_LETTER_SPACING },
    { "column-count", P_COLUMN_COUNT },      { "column-width", P_COLUMN_WIDTH },
    { "columns", P_COLUMNS },
    { "text-overflow", P_TEXT_OVERFLOW },
    { "text-transform", P_TEXT_TRANSFORM },
    { "aspect-ratio", P_ASPECT },
    { "flex", P_FLEX },
    { "font-size", P_FONT_SIZE },
    { "font-weight", P_FONT_WEIGHT },
    { "font-style", P_FONT_STYLE },
    { "font-family", P_FONT_FAMILY },
    { "text-align", P_TEXT_ALIGN },
    { "text-decoration", P_TEXT_DECORATION },
    { "text-decoration-line", P_TEXT_DECORATION },
    { "margin-top", P_MARGIN_T },     { "margin-right", P_MARGIN_R },
    { "margin-bottom", P_MARGIN_B },  { "margin-left", P_MARGIN_L },
    { "padding-top", P_PADDING_T },   { "padding-right", P_PADDING_R },
    { "padding-bottom", P_PADDING_B },{ "padding-left", P_PADDING_L },
    /* The sides by the way text runs, which for a page written left to
       right are left and right, top and bottom. */
    { "padding-inline-start", P_PADDING_L }, { "padding-inline-end", P_PADDING_R },
    { "padding-block-start", P_PADDING_T },  { "padding-block-end", P_PADDING_B },
    { "margin-inline-start", P_MARGIN_L },   { "margin-inline-end", P_MARGIN_R },
    { "margin-block-start", P_MARGIN_T },    { "margin-block-end", P_MARGIN_B },
    { "border-top", P_BORDER_T }, { "border-block-start", P_BORDER_T },
    { "border-right", P_BORDER_R }, { "border-inline-end", P_BORDER_R },
    { "border-bottom", P_BORDER_B }, { "border-block-end", P_BORDER_B },
    { "border-left", P_BORDER_L }, { "border-inline-start", P_BORDER_L },
    { "border-top-width", P_BORDER_T },
    { "border-right-width", P_BORDER_R },
    { "border-bottom-width", P_BORDER_B },
    { "border-left-width", P_BORDER_L },
    { "border-color", P_BORDER_COLOR },
    { "width", P_WIDTH },
    { "min-width", P_MIN_WIDTH },
    { "min-height", P_MIN_HEIGHT },
    { "max-height", P_MAX_HEIGHT },
    { "box-sizing", P_BOX_SIZING },
    { "position", P_POSITION },
    { "float", P_FLOAT },
    { "clear", P_CLEAR },
    { "transform", P_TRANSFORM },
    { "grid-template-columns", P_GRID_COLS },
    { "grid-column", P_GRID_COLUMN },
    { "grid-template-areas", P_GRID_AREAS },
    { "grid-area", P_GRID_AREA },
    { "grid-auto-flow", P_GRID_FLOW },
    { "grid-auto-columns", P_GRID_AUTO_COLS },
    { "grid-column-start", P_GRID_COL_START },
    { "grid-column-end", P_GRID_COL_END },
    { "grid-row", P_GRID_ROW },
    { "grid-row-start", P_GRID_ROW_START },
    { "grid-row-end", P_GRID_ROW_END },
    { "grid-template-rows", P_GRID_ROWS },
    { "grid-auto-rows", P_GRID_AUTO_ROWS },
    { "mask", P_MASK_LAYER },
    { "mask-image", P_MASK },
    { "-webkit-mask", P_MASK_LAYER },
    { "-webkit-mask-image", P_MASK },
    { "background-image", P_BG_IMAGE },
    { "background-clip", P_BG_CLIP }, { "-webkit-background-clip", P_BG_CLIP },
    { "filter", P_FILTER },
    { "backdrop-filter", P_BACKDROP },
    { "-webkit-backdrop-filter", P_BACKDROP },
    { "object-fit", P_OBJECT_FIT }, { "object-position", P_OBJECT_POS },
    { "text-shadow", P_TEXT_SHADOW },
    { "box-shadow", P_BOX_SHADOW }, { "-webkit-box-shadow", P_BOX_SHADOW },
    { "background-size", P_BG_SIZE },
    { "background-position", P_BG_POS },
    { "background-repeat", P_BG_REPEAT },
    { "mask-size", P_BG_SIZE },
    { "-webkit-mask-size", P_BG_SIZE },
    { "mask-position", P_BG_POS },
    { "-webkit-mask-position", P_BG_POS },
    { "mask-repeat", P_BG_REPEAT },
    { "-webkit-mask-repeat", P_BG_REPEAT },
    { "top", P_TOP },
    { "right", P_RIGHT },
    { "bottom", P_BOTTOM },
    { "left", P_LEFT },
    /* The logical spellings, for writing left to right and top to bottom,
       which is all this lays out: Apple places its hero pictures with
       inset-inline-start. */
    { "inset-inline-start", P_LEFT },
    { "inset-inline-end", P_RIGHT },
    { "inset-block-start", P_TOP },
    { "inset-block-end", P_BOTTOM },
    { "max-width", P_MAX_WIDTH },
    { "height", P_HEIGHT },
    /* The sizes by writing direction, which is always across then down
       here: w3.org's full-width hero is inline-size: 100vw between margins
       of -50vw, and with the margins read and not the size it was as wide as
       both margins and pushed its picture off the page. */
    { "inline-size", P_WIDTH },              { "block-size", P_HEIGHT },
    { "min-inline-size", P_MIN_WIDTH },      { "max-inline-size", P_MAX_WIDTH },
    { "min-block-size", P_MIN_HEIGHT },      { "max-block-size", P_MAX_HEIGHT },
    { "line-height", P_LINE_HEIGHT },
    { "white-space", P_WHITE_SPACE },
    { "text-wrap", P_TEXT_WRAP }, { "text-wrap-style", P_WRAP_STYLE }, { "text-wrap-mode", P_WRAP_MODE },
    { "list-style-type", P_LIST_STYLE },
    { "border-radius", P_RADIUS },
    { "text-indent", P_TEXT_INDENT },
    { "visibility", P_VISIBILITY },
    { "content-visibility", P_CONTENT_VIS },
    { "opacity", P_OPACITY },
    { "animation", P_ANIMATION }, { "-webkit-animation", P_ANIMATION },
    { "animation-name", P_ANIM_NAME }, { "animation-fill-mode", P_ANIM_FILL },
    { "animation-iteration-count", P_ANIM_COUNT }, { "animation-play-state", P_ANIM_STATE },
    { "animation-direction", P_ANIM_DIRECTION },
    { "vertical-align", P_VALIGN },
    { "border-spacing", P_SPACING },
    { "border-collapse", P_COLLAPSE }, { "table-layout", P_TABLE_LAYOUT },
    { "overflow", P_OVERFLOW },
    { "overflow-x", P_OVERFLOW },
    { "clip", P_CLIP },
    { "clip-path", P_CLIP },
    { 0, 0 }
};

static inline int css_prop_of(const char *name) {
    for (int i = 0; CSS_PROPS[i].name; i++)
        if (w_same(name, CSS_PROPS[i].name)) return CSS_PROPS[i].prop;
    return P_NONE;
}

/* --- reading a sheet ----------------------------------------------------- */

static inline int css_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static inline int css_ident(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

static inline void css_init(csheet *s) {
    s->nrules = s->nsels = s->ndecls = s->used = 0;
    s->nnegs = 0;
    s->ncontainers = s->nanimations = 0;
    s->ua_rules = 0;
    s->plain_at = s->plain_end = 0;
    s->overflowed = 0;
    s->query = 0;
    s->nlayers = 0;
}

/* Skips comments and whitespace together, because between two selectors
   they mean the same thing and a comment in the middle of a selector list
   is otherwise read as a descendant combinator. */
static inline int css_skip(const char *p, int len, int i) {
    for (;;) {
        while (i < len && css_space(p[i])) i++;
        if (i + 1 < len && p[i] == '/' && p[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(p[i] == '*' && p[i + 1] == '/')) i++;
            i = i + 2 < len ? i + 2 : len;
            continue;
        }
        return i;
    }
}

/* One selector, up to a comma or the brace. Returns how many compound parts
   it had, or 0 when it is something this does not understand, in which case
   the rule is dropped rather than applied to the wrong elements. */
/* Whether a run of `n` characters is this name, whatever the case. Used on
   selector text, which is not terminated: it is a slice of the sheet. */
static inline int css_named(const char *p, int n, const char *name) {
    int i = 0;
    for (; i < n; i++) {
        if (!name[i]) return 0;
        if (w_lower(p[i]) != w_lower(name[i])) return 0;
    }
    return name[i] == 0;
}

/* An attribute selector's test, written after its name in the text as one
   character and the value: '?' is only that the attribute is there. */
static inline int css_attr_op(const char *p, int len, int i, char *op) {
    *op = '?';
    if (i < len && p[i] == '=') { *op = '='; return i + 1; }
    if (i + 1 < len && p[i + 1] == '=' && (p[i] == '~' || p[i] == '|' || p[i] == '^'
                                           || p[i] == '$' || p[i] == '*')) {
        *op = p[i];
        return i + 2;
    }
    return i;
}

/* An+B from the inside of :nth-child(...): odd, even, 3, 2n+1, -n+3, n. */
static inline int css_nth(const char *p, int len, int i, short *a, short *b) {
    while (i < len && css_space(p[i])) i++;
    if (css_named(p + i, (i + 3 <= len ? 3 : len - i), "odd")) { *a = 2; *b = 1; return 1; }
    if (css_named(p + i, (i + 4 <= len ? 4 : len - i), "even")) { *a = 2; *b = 0; return 1; }
    int sign = 1, num = 0, have = 0;
    if (i < len && (p[i] == '-' || p[i] == '+')) { if (p[i] == '-') sign = -1; i++; }
    while (i < len && p[i] >= '0' && p[i] <= '9') { num = num * 10 + (p[i++] - '0'); have = 1; }
    if (i < len && (p[i] == 'n' || p[i] == 'N')) {
        *a = (short)(sign * (have ? num : 1));
        i++;
        while (i < len && css_space(p[i])) i++;
        int bs = 1, bn = 0;
        if (i < len && (p[i] == '+' || p[i] == '-')) {
            if (p[i] == '-') bs = -1;
            i++;
            while (i < len && css_space(p[i])) i++;
            while (i < len && p[i] >= '0' && p[i] <= '9') bn = bn * 10 + (p[i++] - '0');
        }
        *b = (short)(bs * bn);
    } else {
        if (!have) return 0;
        *a = 0;
        *b = (short)(sign * num);
    }
    while (i < len && css_space(p[i])) i++;
    return i < len && p[i] == ')';
}

/* A class or id name in a selector, its escapes undone, into buf: a
   backslash takes the character after it as it is, or up to six hex digits
   (and a space after them) as the character they number. Tailwind writes
   every class that holds a colon, a bracket or a slash so -- .md\:flex,
   .w-\[37\%\], .w-1\/2 -- and read up to the backslash, .lg\:hidden was
   the class lg, so the pictures and menus a page shows only at other widths
   were shown at every width. Its length; *at moved past it. */
static inline int css_name_read(const char *p, int len, int *at, char *buf, int cap) {
    int i = *at, n = 0;
    while (i < len) {
        unsigned char c = (unsigned char)p[i];
        if (css_ident((char)c) || c >= 0x80) {
            if (n < cap - 1) buf[n++] = (char)c;
            i++;
            continue;
        }
        if (c != '\\' || i + 1 >= len || p[i + 1] == '\n') break;
        i++;
        unsigned v = 0;
        int hx = 0;
        while (hx < 6 && i < len && ((p[i] >= '0' && p[i] <= '9') || ((p[i] | 32) >= 'a' && (p[i] | 32) <= 'f'))) {
            v = v * 16 + (unsigned)(p[i] <= '9' ? p[i] - '0' : (p[i] | 32) - 'a' + 10);
            i++;
            hx++;
        }
        if (!hx) {
            if (n < cap - 1) buf[n++] = p[i];
            i++;
            continue;
        }
        if (i < len && css_space(p[i])) i++;
        if (v == 0 || v > 0x10FFFF) v = 0xFFFD;
        if (n + 4 >= cap) continue;
        if (v < 0x80) buf[n++] = (char)v;
        else if (v < 0x800) { buf[n++] = (char)(0xC0 | (v >> 6)); buf[n++] = (char)(0x80 | (v & 63)); }
        else if (v < 0x10000) {
            buf[n++] = (char)(0xE0 | (v >> 12)); buf[n++] = (char)(0x80 | ((v >> 6) & 63));
            buf[n++] = (char)(0x80 | (v & 63));
        } else {
            buf[n++] = (char)(0xF0 | (v >> 18)); buf[n++] = (char)(0x80 | ((v >> 12) & 63));
            buf[n++] = (char)(0x80 | ((v >> 6) & 63)); buf[n++] = (char)(0x80 | (v & 63));
        }
    }
    buf[n] = 0;
    *at = i;
    return n;
}

/* The pseudo-element the selector being read ends in: 0, or 1 for ::before
   and 2 for ::after (crule.pe). A recognised but unpainted pseudo-element
   stays in the CSSOM, without becoming a rule for the host element. */
#define CSS_PE_UNPAINTED 3
static int css_parsed_pe;

/* One compound -- a tag, classes, an id, attributes and pseudo-classes run
   together -- into `c`. Returns whether it had anything in it, or -1 when it
   uses something that cannot be matched here and the selector must go. */
static inline int css_parse_compound(csheet *s, const char *p, int len, int *at,
                                     csel *c, int *spec, int inner) {
    int i = *at, any = 0;
    /* A suffix after a leading :is() continues its last compound. */
    if (inner < 0) inner = 0;
    else {
        c->tag = -1; c->tname = -1; c->id = -1; c->ncls = 0; c->pseudo = PS_NONE;
        c->neg = -1; c->nneg = 0; c->nth_a = c->nth_b = 0;
    }
    for (;;) {
        if (i >= len) break;
        char ch = p[i];
        if (ch == '*') { i++; any = 1; continue; }
        if (ch == '#' || ch == '.') {
            i++;
            char name[256];
            int nl = css_name_read(p, len, &i, name, (int)sizeof(name));
            if (!nl) break;
            int t = css_put(s, name, nl);
            if (ch == '#') { c->id = t; *spec += 1 << 20; }
            else if (c->ncls < CSS_MAXCLS) {
                c->cls[c->ncls++] = t;
                *spec += 1 << 10;
            }
            any = 1;
            continue;
        }
        if (ch == ':') {
            i++;
            int elem = 0;
            if (i < len && p[i] == ':') { i++; elem = 1; }
            int st = i;
            while (i < len && css_ident(p[i])) i++;
            int l = i - st;
            const char *nm = p + st;

            /* The four that are written with one colon as often as two. */
            if (!elem && (css_named(nm, l, "before") || css_named(nm, l, "after")
                          || css_named(nm, l, "first-line") || css_named(nm, l, "first-letter")))
                elem = 1;

            /* A component can build a whole sheet with insertRule before
               adopting it. A valid ::selection must not abort that sequence.
               Never drop just the pseudo-element: that would apply the style
               to its host, or even to every element for a bare ::selection. */
            if (elem) {
                int which = css_named(nm, l, "before") ? 1 : css_named(nm, l, "after") ? 2 : 0;
                if (!which && (css_named(nm, l, "selection") || css_named(nm, l, "-moz-selection") ||
                               css_named(nm, l, "placeholder") || css_named(nm, l, "-webkit-input-placeholder") ||
                               css_named(nm, l, "first-line") || css_named(nm, l, "first-letter") ||
                               css_named(nm, l, "marker") || css_named(nm, l, "backdrop") ||
                               css_named(nm, l, "file-selector-button") || css_named(nm, l, "spelling-error") ||
                               css_named(nm, l, "grammar-error"))) {
                    if (i < len && !css_space(p[i]) && p[i] != ',' && p[i] != '{' && p[i] != '/') return -1;
                    which = CSS_PE_UNPAINTED;
                }
                if (!which || inner || css_parsed_pe) return -1;
                css_parsed_pe = which;
                *spec += 1;
                any = 1;
                continue;
            }

            if (i < len && p[i] == '(') {
                int open = i + 1, d = 0;
                while (i < len) {
                    if (p[i] == '(') d++;
                    else if (p[i] == ')') { d--; i++; if (!d) break; continue; }
                    i++;
                }
                int close = i - 1;                    /* at the ')' */
                if (css_named(nm, l, "nth-child") || css_named(nm, l, "nth-of-type")
                    || css_named(nm, l, "nth-last-child")) {
                    if (c->pseudo != PS_NONE) return -1;
                    if (!css_nth(p, close + 1, open, &c->nth_a, &c->nth_b)) return -1;
                    c->pseudo = css_named(nm, l, "nth-child") ? PS_NTH_CHILD
                              : css_named(nm, l, "nth-of-type") ? PS_NTH_OF_TYPE : PS_NTH_LAST_CHILD;
                } else if (css_named(nm, l, "has") && !inner) {
                    /* Mark the first step of each relative path so that
                       each alternative starts again from the subject. */
                    if (c->pseudo != PS_NONE || close < open || p[close] != ')') return -1;
                    int first = s->nnegs, best = 0, q = open, steps = 0, score = 0;
                    for (;;) {
                        if (steps >= CSS_RELATIVE_PARTS) return -1;
                        if (s->nnegs >= CSS_NEGS - (s->query ? 0 : CSS_QUERY_NEGS)) return -1;
                        while (q < close && css_space(p[q])) q++;
                        int join = p[q] == '>' ? CB_CHILD : p[q] == '+' ? CB_NEXT :
                                   p[q] == '~' ? CB_LATER : CB_DESC;
                        if (join != CB_DESC) q++;
                        while (q < close && css_space(p[q])) q++;
                        csel *part = &s->negs[s->nnegs];
                        int sp = 0, pe = css_parsed_pe;
                        int got = css_parse_compound(s, p, close, &q, part, &sp, 1);
                        if (got <= 0 || css_parsed_pe != pe) return -1;
                        part->combinator = (short)(join | (steps ? 0 : CB_BRANCH));
                        steps++;
                        s->nnegs++;
                        score += sp;
                        if (score > best) best = score;
                        int end = q;
                        while (q < close && css_space(p[q])) q++;
                        if (q == close) break;
                        if (p[q] == ',') { q++; steps = 0; score = 0; }
                        else if (q == end && p[q] != '>' && p[q] != '+' && p[q] != '~') return -1;
                    }
                    c->pseudo = PS_HAS;
                    c->nth_a = (short)first;
                    c->nth_b = (short)(s->nnegs - first);
                    *spec += best;
                } else if (css_named(nm, l, "not") && !inner
                           && (c->neg < 0 || c->neg + c->nneg == s->nnegs)) {
                    /* Simple compounds inside, one or a list of them:
                       :not(.open), :not([hidden], :focus-within) -- matching
                       none of them. A list was dropped whole, and MDN's menus,
                       closed by :host(:not([loaded],:focus-within)), were
                       drawn open. Anything more than compounds is not guessed
                       at. They sit side by side in negs. A second :not on the
                       compound adds to the first's list, which means the same:
                       NPR places its cards' parts with
                       >:not(.c-promo-card__media):not(.c-promo-card__attention-label),
                       and the rule was dropped, so each part took one column. */
                    int first = c->neg >= 0 ? c->neg : s->nnegs, count = c->nneg, q = open, best = 0;
                    for (;;) {
                        if (s->nnegs >= CSS_NEGS - (s->query ? 0 : CSS_QUERY_NEGS)) return -1;
                        csel *ng = &s->negs[s->nnegs];
                        int sp2 = 0;
                        while (q < close && css_space(p[q])) q++;
                        int got = css_parse_compound(s, p, close, &q, ng, &sp2, 1);
                        while (q < close && css_space(p[q])) q++;
                        if (got <= 0) return -1;
                        s->nnegs++;
                        count++;
                        if (sp2 > best) best = sp2;
                        if (q < close && p[q] == ',') { q++; continue; }
                        break;
                    }
                    if (q != close) return -1;
                    c->neg = first;
                    c->nneg = (short)count;
                    *spec += best;
                } else if ((css_named(nm, l, "is") || css_named(nm, l, "where")) && !inner) {
                    /* :is(X) and :where(X) with one compound are that compound. */
                    int q = open, sp2 = 0;
                    csel tmp;
                    while (q < close && css_space(p[q])) q++;
                    int got = css_parse_compound(s, p, close, &q, &tmp, &sp2, 1);
                    while (q < close && css_space(p[q])) q++;
                    if (got <= 0 || q != close) return -1;
                    if (tmp.tag >= 0) { if (c->tag >= 0 && c->tag != tmp.tag) return -1; c->tag = tmp.tag; }
                    if (tmp.tname >= 0) c->tname = tmp.tname;
                    if (tmp.id >= 0) c->id = tmp.id;
                    for (int k = 0; k < tmp.ncls && c->ncls < CSS_MAXCLS; k++) c->cls[c->ncls++] = tmp.cls[k];
                    if (tmp.pseudo != PS_NONE) {
                        if (c->pseudo != PS_NONE) return -1;
                        c->pseudo = tmp.pseudo; c->nth_a = tmp.nth_a; c->nth_b = tmp.nth_b;
                    }
                    if (css_named(nm, l, "is")) *spec += sp2;
                } else {
                    return -1;
                }
                any = 1;
                continue;
            }

            int ps = -1;
            if (css_named(nm, l, "hover")) ps = PS_HOVER;
            else if (css_named(nm, l, "link") || css_named(nm, l, "any-link")) ps = PS_LINK;
            else if (css_named(nm, l, "visited")) ps = PS_VISITED;
            else if (css_named(nm, l, "root")) ps = PS_ROOT;
            else if (css_named(nm, l, "first-child")) ps = PS_FIRST_CHILD;
            else if (css_named(nm, l, "last-child")) ps = PS_LAST_CHILD;
            else if (css_named(nm, l, "only-child")) ps = PS_ONLY_CHILD;
            else if (css_named(nm, l, "first-of-type")) ps = PS_FIRST_OF_TYPE;
            else if (css_named(nm, l, "last-of-type")) ps = PS_LAST_OF_TYPE;
            else if (css_named(nm, l, "only-of-type")) ps = PS_ONLY_OF_TYPE;
            else if (css_named(nm, l, "empty")) ps = PS_EMPTY;
            else if (css_named(nm, l, "checked")) ps = PS_CHECKED;
            else if (css_named(nm, l, "disabled")) ps = PS_DISABLED;
            else if (css_named(nm, l, "enabled")) ps = PS_ENABLED;
            else if (css_named(nm, l, "scope")) ps = PS_SCOPE;
            else if (css_named(nm, l, "target")) ps = PS_TARGET;
            else if (css_named(nm, l, "focus")) ps = PS_FOCUS;
            else if (css_named(nm, l, "focus-within")) ps = PS_FOCUS_WITHIN;
            else if (css_named(nm, l, "open")) ps = PS_OPEN;
            else if (css_named(nm, l, "popover-open")) ps = PS_POPOVER;
            else if (css_named(nm, l, "required")) ps = PS_REQUIRED;
            else if (css_named(nm, l, "optional")) ps = PS_OPTIONAL;
            else if (css_named(nm, l, "defined")) ps = PS_NONE;
            /* Everything else is a state nothing is in when a page is first
               drawn -- pressed, invalid,
               full screen -- or one this cannot know. They were read
               past as if they were not there, so `:focus` outlines and
               `:checked ~ .menu {display:block}` applied all the time. */
            else ps = PS_NEVER;
            if (ps != PS_NONE) {
                if (c->pseudo != PS_NONE && c->pseudo != ps) {
                    /* Two states on one compound: the second is only kept
                       when it can never be true, which decides the matter. */
                    if (ps == PS_NEVER) c->pseudo = PS_NEVER;
                    else if (c->pseudo != PS_NEVER) return -1;
                } else {
                    c->pseudo = (short)ps;
                }
            }
            *spec += 1 << 10;
            any = 1;
            continue;
        }
        if (ch == '[') {
            /* [name], [name=value], [name~=value] and the rest, with the value
               quoted or not and an i after it for case not mattering. The
               name and the test go into the text one after the other. */
            i++;
            while (i < len && css_space(p[i])) i++;
            int st = i;
            while (i < len && (css_ident(p[i]) || p[i] == ':')) i++;
            int nl = i - st;
            while (i < len && css_space(p[i])) i++;
            char op;
            i = css_attr_op(p, len, i, &op);
            char val[256];
            int vl = 0, fold = 0;
            if (op != '?') {
                while (i < len && css_space(p[i])) i++;
                if (i < len && (p[i] == '"' || p[i] == '\'')) {
                    char q = p[i++];
                    while (i < len && p[i] != q) {
                        if (p[i] == '\\' && i + 1 < len) i++;
                        if (vl < 255) val[vl++] = p[i];
                        i++;
                    }
                    if (i < len) i++;
                } else {
                    while (i < len && p[i] != ']' && !css_space(p[i])) {
                        if (vl < 255) val[vl++] = p[i];
                        i++;
                    }
                }
                while (i < len && css_space(p[i])) i++;
                if (i < len && (p[i] == 'i' || p[i] == 'I')) { fold = 1; i++; }
                else if (i < len && (p[i] == 's' || p[i] == 'S')) i++;
                while (i < len && css_space(p[i])) i++;
            }
            if (i >= len || p[i] != ']' || nl == 0) return -1;
            i++;
            int t = css_put_lower(s, p + st, nl);
            char tv[258];
            tv[0] = op;
            tv[1] = fold ? 'i' : 's';
            for (int k = 0; k < vl; k++) tv[2 + k] = val[k];
            if (t < 0 || css_put(s, tv, 2 + vl) < 0) return -1;
            if (c->ncls < CSS_MAXCLS) {
                /* Held as a class with a marker, so matching has one loop
                   rather than two lists. */
                c->cls[c->ncls++] = -t - 2;
                *spec += 1 << 10;
            }
            any = 1;
            continue;
        }
        if (css_ident(ch)) {
            int st = i;
            while (i < len && css_ident(p[i])) i++;
            int tg = html_tag_of(p + st, i - st);
            c->tag = (short)(tg == T_OTHER ? -1 : tg);
            /* An element this has no number for -- tbody, sup, a page's own
               custom elements -- is matched by its name. These rules used to
               be dropped whole, so `tbody tr` and every rule for a custom
               element never applied. */
            if (tg == T_OTHER) c->tname = css_put_lower(s, p + st, i - st);
            *spec += 1;
            any = 1;
            continue;
        }
        break;
    }
    *at = i;
    return any;
}

/* --- :is() and :where() with a list ----------------------------------------
 *
 * A compound holds one :is(X) or :where(X) of a single compound as that
 * compound (css_parse_compound). One holding a list was refused, and the rule
 * with it: Forbes lays its home page out with
 * `:is(.channel--left,.channel--right) :is(.card--large,.channel__columns)`,
 * and its stories' column was not drawn. So a selector with one is written
 * out as one selector for each choice before it is read -- `:is(.a,.b) .c` is
 * `:is(.a) .c, :is(.b) .c` -- each choice kept in its own :is() or :where(),
 * so its weight is what the standard gives it (none for :where). A choice that
 * is more than a compound retains its wrapper at the start of a selector.
 * Elsewhere it must stand alone between combinators. At most
 * CSS_EXPAND_MAX selectors come out of one. */
#define CSS_EXPAND_MAX 32

static inline int css_list_end(const char *p, int n, int i, char stop) {
    int depth = 0;
    while (i < n) {
        char c = p[i];
        if (c == '\\' && i + 1 < n) { i += 2; continue; }
        if (c == '"' || c == '\'') {
            i++;
            while (i < n && p[i] != c) { if (p[i] == '\\' && i + 1 < n) i++; i++; }
            if (i < n) i++;
            continue;
        }
        if (c == '(' || c == '[') depth++;
        else if (c == ')' || c == ']') { if (!depth) return i; depth--; }
        else if (!depth && c == stop) return i;
        i++;
    }
    return n;
}

/* The first :is( or :where( whose list has more than one choice: where its
   colon and its two brackets are, and whether it is :where. */
static inline int css_is_list_at(const char *p, int n, int *colon, int *open, int *close, int *where) {
    for (int i = 0; i + 4 < n; i++) {
        if (p[i] == '"' || p[i] == '\'') { char q = p[i++]; while (i < n && p[i] != q) i++; continue; }
        if (p[i] != ':') continue;
        int w = 0, l = 0;
        if (i + 4 <= n && (p[i + 1] | 32) == 'i' && (p[i + 2] | 32) == 's' && p[i + 3] == '(') l = 3;
        else if (i + 7 <= n && w_starts_fold(p + i + 1, "where(")) { l = 6; w = 1; }
        else if (i + 9 <= n && w_starts_fold(p + i + 1, "matches(")) l = 8;
        if (!l) continue;
        int o = i + l, c = css_list_end(p, n, o + 1, 0);
        if (c >= n) return 0;
        if (css_list_end(p, c, o + 1, ',') < c) {
            *colon = i; *open = o; *close = c; *where = w;
            return 1;
        }
        i = o;
    }
    return 0;
}

static inline int css_expand_one(const char *p, int n, char *out, int cap, int w, int *count) {
    int colon, open, close, where;
    if (*count >= CSS_EXPAND_MAX) return w;
    while (n > 0 && css_space(p[0])) { p++; n--; }
    while (n > 0 && css_space(p[n - 1])) n--;
    if (n <= 0) return w;
    if (!css_is_list_at(p, n, &colon, &open, &close, &where)) {
        if (w + n + 2 >= cap) return w;
        if (w) out[w++] = ',';
        for (int k = 0; k < n; k++) out[w++] = p[k];
        (*count)++;
        return w;
    }
    int alone = (colon == 0 || css_space(p[colon - 1]) || p[colon - 1] == '>' || p[colon - 1] == '+'
                 || p[colon - 1] == '~')
             && (close + 1 >= n || css_space(p[close + 1]) || p[close + 1] == '>' || p[close + 1] == '+'
                 || p[close + 1] == '~');
    int a = open + 1;
    while (a <= close) {
        int b = css_list_end(p, close, a, ',');
        int s0 = a, s1 = b;
        while (s0 < s1 && css_space(p[s0])) s0++;
        while (s1 > s0 && css_space(p[s1 - 1])) s1--;
        int complex = css_list_end(p, s1, s0, ' ') < s1 || css_list_end(p, s1, s0, '>') < s1
                   || css_list_end(p, s1, s0, '+') < s1 || css_list_end(p, s1, s0, '~') < s1;
        int wrap = !complex || colon==0;
        if (s1 > s0 && (wrap || alone)) {
            char tmp[1024];
            int t = 0;
            for (int k = 0; k < colon && t < (int)sizeof(tmp) - 1; k++) tmp[t++] = p[k];
            if (wrap) {
                const char *nm = where ? ":where(" : ":is(";
                for (const char *q = nm; *q && t < (int)sizeof(tmp) - 1; q++) tmp[t++] = *q;
            }
            for (int k = s0; k < s1 && t < (int)sizeof(tmp) - 1; k++) tmp[t++] = p[k];
            if (wrap && t < (int)sizeof(tmp) - 1) tmp[t++] = ')';
            for (int k = close + 1; k < n && t < (int)sizeof(tmp) - 1; k++) tmp[t++] = p[k];
            if (t < (int)sizeof(tmp) - 1) w = css_expand_one(tmp, t, out, cap, w, count);
        }
        a = b + 1;
    }
    return w;
}

/* A selector list with any such :is() or :where() in it, written out into
   out: its length, or 0 when it has none and is read as it is. */
static inline int css_expand_list(const char *p, int n, char *out, int cap) {
    int c, o, e, wh;
    if (!css_is_list_at(p, n, &c, &o, &e, &wh)) return 0;
    int w = 0, count = 0, a = 0;
    while (a < n) {
        int b = css_list_end(p, n, a, ',');
        w = css_expand_one(p + a, b - a, out, cap, w, &count);
        a = b + 1;
    }
    out[w] = 0;
    return w;
}

static inline int css_parse_selector(csheet *s, const char *p, int len,
                                     int *at, int *spec_out) {
    int i = *at, n = 0, spec = 0;
    int combinator = CB_FIRST;
    css_parsed_pe = 0;
    /* A leading complex :is() shares its subject with the outer selector.
       Read the path in place, then attach qualifiers to its last compound.
       Do not splice an ancestor path into a preceding combinator. */
    i = css_skip(p,len,i);
    int end[8], zero[8], depth=0, limit=len;
    while (depth<8) {
        int where=i+7<=limit && w_starts_fold(p+i,":where(");
        if (!where && !(i+4<=limit && w_starts_fold(p+i,":is("))) break;
        int start=i+(where ? 7 : 4), close=css_list_end(p,limit,start,0);
        if (close>=limit || p[close]!=')' || css_list_end(p,close,start,',')<close) break;
        int a=css_skip(p,close,start);
        if (a>=close || p[a]=='>' || p[a]=='+' || p[a]=='~') break;
        end[depth]=limit;
        zero[depth++]=where;
        limit=close;
        i=a;
    }

    for (;;) {
        i = css_skip(p, len, i);
        if (i >= len || p[i] == ',' || p[i] == '{') break;

        if (p[i] == '>') { combinator = CB_CHILD; i++; continue; }
        /* The element straight after (+) and any after (~): how a page
           hides a menu until the box before it is ticked, and styles the
           paragraph after a heading. They used to drop the rule. */
        if (p[i] == '+') { combinator = CB_NEXT; i++; continue; }
        if (p[i] == '~') { combinator = CB_LATER; i++; continue; }

        if (s->nsels >= CSS_SELS - (s->query ? 0 : CSS_QUERY_SELS)) { s->overflowed = 1; return 0; }
        csel *c = &s->sels[s->nsels];
        int pe_before = css_parsed_pe;
        int got = css_parse_compound(s, p, limit, &i, c, &spec, 0);
        while (depth) {
            if (got<=0 || css_parsed_pe) { got=-1; break; }
            if (css_skip(p,limit,i)!=limit) break;
            i=limit+1;
            limit=end[--depth];
            if (zero[depth]) spec=0;
            if (i<limit && (p[i]==':' || p[i]=='.' || p[i]=='#' || p[i]=='['))
                got=css_parse_compound(s,p,limit,&i,c,&spec,-1);
        }
        /* Nothing comes after a pseudo-element. */
        if (got > 0 && pe_before) got = -1;
        if (got < 0) {
            while (i < len && p[i] != ',' && p[i] != '{') i++;
            *at = i;
            return 0;
        }
        c->combinator = (short)(n == 0 ? CB_FIRST : combinator);
        combinator = CB_DESC;
        if (!got) break;
        s->nsels++;
        n++;
    }

    *at = i;
    *spec_out = spec;
    return depth ? 0 : n;
}

/* The declarations between the braces. */
static inline void css_parse_block(csheet *s, const char *p, int len, int *at,
                                   int *decl_at, int *decl_n);

/* Expands the shorthands that matter, because a page that writes
   `margin: 0 auto` and nothing else is a page whose whole layout is in a
   shorthand. */
/* Set on a declaration whose value uses var(), so the layout knows to put
   the variables in before applying it without looking at every value. */
#define CSS_HAS_VAR 0x4000
/* Written !important: applied after every declaration that is not
   (layout.h, lay_style). The property is what is left (CSS_PROP). */
#define CSS_IMPORTANT 0x2000
#define CSS_PROP(p) ((p) & ~(CSS_HAS_VAR | CSS_IMPORTANT))

/* Each selector in a list shares one block. Index it once as the sheet
   is read. A deferred shorthand can participate in both passes (font
   size first, then the other properties using that size). */
enum { CSS_PASS_FONT=1, CSS_PASS_BOX=2, CSS_PASS_VARS=16 };
static inline unsigned char css_rule_passes(const cdecl *decls, int n) {
    unsigned mask=0;
    for (int i=0;i<n;i++) {
        int raw=decls[i].prop, p=CSS_PROP(raw);
        if (p==P_CUSTOM) { mask|=CSS_PASS_VARS; continue; }
        unsigned bits=p==P_DEFER ? CSS_PASS_FONT|CSS_PASS_BOX :
                      p==P_FONT_SIZE || p==P_COLOR_SCHEME ? CSS_PASS_FONT : CSS_PASS_BOX;
        mask |= raw & CSS_IMPORTANT ? bits<<2 : bits;
    }
    return (unsigned char)mask;
}
static int css_important;               /* the declaration being added said !important */

/* Write named declarations straight into the sheet. A fixed scratch
   buffer silently clipped embedded images in custom properties. */
static inline void css_add_named(csheet *s, int prop, const char *name, int nlen,
                                 const char *v, int vlen) {
    if (s->ndecls >= CSS_DECLS) { s->overflowed = 1; return; }
    int t = s->used;
    if (name) {
        if (css_put(s, name, nlen) < 0) return;
        s->text[s->used-1] = ':';
    }
    if (css_put(s, v, vlen) < 0) { s->used = t; return; }
    for (int i = 0; i + 3 < vlen; i++)
        if (v[i] == 'v' && v[i + 1] == 'a' && v[i + 2] == 'r' && v[i + 3] == '(') { prop |= CSS_HAS_VAR; break; }
    if (css_important) prop |= CSS_IMPORTANT;
    s->decls[s->ndecls].prop = (short)prop;
    s->decls[s->ndecls].value = t;
    s->ndecls++;
}

static inline void css_add(csheet *s, int prop, const char *v, int vlen) {
    css_add_named(s, prop, 0, 0, v, vlen);
}

/* Splits a value into up to four space separated pieces. */
/* The pixels a font-size keyword stands for (medium is the 16 a page starts
   with), or 0 for a word that is not one. */
static inline int css_size_keyword(const char *v, int n) {
    static const struct { const char *w; int px; } K[] = {
        { "xx-small", 9 }, { "x-small", 10 }, { "small", 13 }, { "medium", 16 },
        { "large", 18 }, { "x-large", 24 }, { "xx-large", 32 }, { "xxx-large", 48 }, { 0, 0 } };
    for (int i = 0; K[i].w; i++) {
        int k = 0;
        while (K[i].w[k] && k < n && w_lower(v[k]) == K[i].w[k]) k++;
        if (!K[i].w[k] && (k == n || v[k] == '/' || css_space(v[k]) || v[k] == 0)) return K[i].px;
    }
    return 0;
}

/* Keep fallback colours for unsupported gradient layers. */
static int css_bg_undrawn(const char *v, int vlen) {
    for (int i = 0; i + 10 <= vlen; i++)
        if ((v[i] == 'r' || v[i] == 'c' || v[i] == 'R' || v[i] == 'C')
            && (w_starts_fold(v + i, "conic-gradient(")
                || w_starts_fold(v + i, "repeating-"))) return 1;
    return 0;
}

static inline int css_parts(const char *v, int vlen, int *st, int *ln, int max) {
    int n = 0, i = 0;
    while (i < vlen && n < max) {
        while (i < vlen && css_space(v[i])) i++;
        if (i >= vlen) break;
        int a = i, depth = 0;
        while (i < vlen && (depth || !css_space(v[i]))) {
            if (v[i] == '(') depth++;
            else if (v[i] == ')') depth--;
            i++;
        }
        st[n] = a; ln[n] = i - a; n++;
    }
    return n;
}

enum css_mix_space { MIX_NONE, MIX_SRGB, MIX_LINEAR, MIX_OKLAB };

static int css_mix_space_of(const char *p, int n) {
    int st[3], ln[3];
    if (css_parts(p, n, st, ln, 3) != 2 || !css_named(p + st[0], ln[0], "in")) return MIX_NONE;
    if (css_named(p + st[1], ln[1], "srgb")) return MIX_SRGB;
    if (css_named(p + st[1], ln[1], "srgb-linear")) return MIX_LINEAR;
    if (css_named(p + st[1], ln[1], "oklab")) return MIX_OKLAB;
    return MIX_NONE;
}

/* The last transform to OKLab is a linear combination of these three
   cube roots, so interpolation commutes with it. */
static void css_mix_channels(u32 rgb, int space, float v[3]) {
    for (int i = 0; i < 3; i++) {
        float x = (float)((rgb >> (16 - 8 * i)) & 255);
        v[i] = space == MIX_SRGB ? x : css_srgb_linear(x / 255);
    }
    if (space == MIX_OKLAB) {
        float r = v[0], g = v[1], b = v[2];
        v[0] = css_root(.41222147f*r + .53633254f*g + .05144599f*b, 3);
        v[1] = css_root(.21190350f*r + .68069955f*g + .10739696f*b, 3);
        v[2] = css_root(.08830246f*r + .28171884f*g + .62997870f*b, 3);
    }
}

static int css_mix_weight(const char *p, int n, float *weight) {
    if (n < 2 || p[n-1] != '%') return 0;
    int i = 0, digits = 0;
    float v = 0, scale = 1;
    if (p[i] == '+') i++;
    while (i < n-1 && p[i] >= '0' && p[i] <= '9') {
        v = v*10 + (p[i++] - '0');
        if (v > 100) return 0;
        digits++;
    }
    if (i < n-1 && p[i] == '.') {
        i++;
        if (i == n-1) return 0;
        while (i < n-1 && p[i] >= '0' && p[i] <= '9') {
            scale *= .1f;
            v += scale * (p[i++] - '0');
            digits++;
        }
    }
    if (!digits || i != n-1 || v > 100) return 0;
    *weight = v;
    return 1;
}

/* Split only top-level commas, including when one input is itself a mix.
   Bound both token size and recursion before copying either operand. */
static int css_color_at(const char *s, u32 *out, u32 current, int depth, int dark) {
    while (css_space(*s)) s++;
    if (w_starts_fold(s, "light-dark(")) {
        /* Both colours must be valid. Keep the chosen raw RGB and alpha:
           parsing the other arm also updates the parser's colour result. */
        if (depth >= 6) return 0;
        int start = 11, level = 0, arm = 0, opacity = 0;
        u32 rgb = 0;
        for (int i = start; i < 512 && s[i]; i++) {
            if (s[i] == '(') level++;
            else if (level && s[i] == ')') level--;
            else if (!level && (s[i] == ',' || s[i] == ')')) {
                if ((s[i] == ')') != arm) return 0;
                int end = i;
                while (start < end && css_space(s[start])) start++;
                while (end > start && css_space(s[end-1])) end--;
                if (end == start) return 0;
                char token[512];
                memcpy(token, s + start, end - start);
                token[end - start] = 0;
                u32 ignored;
                if (!css_color_at(token, &ignored, current, depth + 1, dark)) return 0;
                if (arm == dark) { rgb = css_last_raw; opacity = css_last_alpha; }
                if (arm) {
                    const char *tail = s + i + 1;
                    while (css_space(*tail)) tail++;
                    return !*tail && css_rgba_result(rgb, opacity, out);
                }
                arm = 1;
                start = i + 1;
            }
        }
        return 0;
    }
    if (!w_starts_fold(s, "color-mix(")) {
        if (w_same_fold(s, "currentcolor")) return css_rgba_result(current, 255, out);
        return css_plain_color(s, out);
    }
    if (depth >= 6) return 0;
    int cuts[3], n = 0, level = 0;
    for (int i = 10; i < 512 && s[i]; i++) {
        if (s[i] == '(') level++;
        else if (s[i] == ')' && level) level--;
        else if (!level && (s[i] == ',' || s[i] == ')')) {
            if (n == 2 && s[i] == ',') return 0;
            cuts[n++] = i;
            if (s[i] == ')') break;
        }
    }
    if (n != 3) return 0;
    const char *end = s + cuts[2] + 1;
    while (css_space(*end)) end++;
    if (*end) return 0;
    int space = css_mix_space_of(s + 10, cuts[0] - 10);
    if (!space) return 0;
    float weight[2] = {-1, -1};
    int alpha[2];
    u32 rgb[2];
    for (int k = 0; k < 2; k++) {
        const char *p = s + cuts[k] + 1;
        int st[3], ln[3], color = 0;
        int count = css_parts(p, cuts[k+1] - cuts[k] - 1, st, ln, 3);
        if (count != 1 && count != 2) return 0;
        if (count == 2) {
            if (css_mix_weight(p + st[0], ln[0], &weight[k])) color = 1;
            else if (!css_mix_weight(p + st[1], ln[1], &weight[k])) return 0;
        }
        char token[512];
        memcpy(token, p + st[color], ln[color]);
        token[ln[color]] = 0;
        u32 ignored;
        if (!css_color_at(token, &ignored, current, depth + 1, dark)) return 0;
        alpha[k] = css_last_alpha;
        rgb[k] = css_last_raw;
    }
    if (weight[0] < 0) weight[0] = weight[1] < 0 ? 50 : 100 - weight[1];
    if (weight[1] < 0) weight[1] = 100 - weight[0];
    float total = weight[0] + weight[1];
    if (total <= 0) return 0;
    float a = weight[0] * alpha[0], b = weight[1] * alpha[1];
    if (a + b <= 0) return css_rgba_result(0, 0, out);
    int opacity = (int)((a + b) / (total < 100 ? 100 : total) + .5f);
    if (!a || !b || rgb[0] == rgb[1]) return css_rgba_result(a ? rgb[0] : rgb[1], opacity, out);
    float left[3], right[3];
    css_mix_channels(rgb[0], space, left);
    css_mix_channels(rgb[1], space, right);
    u32 mixed = 0;
    for (int i = 0; i < 3; i++) {
        left[i] = (left[i] * a + right[i] * b) / (a + b);
        if (space != MIX_OKLAB)
            mixed = (mixed << 8) | (space == MIX_SRGB ? (int)(left[i] + .5f) : css_srgb_byte(left[i]));
    }
    if (space == MIX_OKLAB) mixed = css_from_lms(left[0], left[1], left[2]);
    return css_rgba_result(mixed, opacity, out);
}

static inline int css_color(const char *s, u32 *out) {
    return css_color_at(s, out, 0, 0, 0);
}

/* The font shorthand: style and weight, then the size, a line height after
   a slash, and the families, each handed to put as a property and its text.
   A bare number is a weight, never a size, which must have a unit or be a
   keyword: Forbes's `font: 400 0.75rem/1.5 Graphik` was read as a size of
   400 and its dates were drawn forty pixels high. What the shorthand does
   not name goes back to normal, as CSS has it. One reader for the sheet and
   for a shorthand with var() in it, read once the values are known
   (layout.h, lay_apply_short), which had a guess of its own. */
typedef void (*css_put_fn)(void *ctx, int prop, const char *v, int n);

static inline void css_font_split(const char *v, int vlen, css_put_fn put, void *ctx) {
    int st[12], ln[12];
    int np = css_parts(v, vlen, st, ln, 12);
    int bold = 0, italic = 0, sized = 0;
    for (int i = 0; i < np && !sized; i++) {
        const char *q = v + st[i];
        int n = ln[i], digits = 0, other = 0;
        for (int k = 0; k < n; k++) {
            if ((q[k] >= '0' && q[k] <= '9') || q[k] == '.') digits++;
            else other++;
        }
        if (w_starts_fold(q, "bold")) { bold = 1; continue; }
        if (w_starts_fold(q, "italic") || w_starts_fold(q, "oblique")) { italic = 1; continue; }
        if (digits && !other && !(n == 1 && q[0] == '0')) { if (q[0] >= '6' && q[0] <= '9' && n == 3) bold = 1; continue; }
        clen L = css_len(q);
        int keyword = css_size_keyword(q, n) > 0;
        /* Nought is a size: `font: 0/0 a` is how a page hides the words in
           something it draws another way. */
        if (!keyword && (L.unit == U_AUTO || L.v < 0)) continue;
        int slash = 0;
        while (slash < n && q[slash] != '/') slash++;
        put(ctx, P_FONT_SIZE, q, slash);
        int at = st[i] + n;
        if (slash < n - 1) put(ctx, P_LINE_HEIGHT, q + slash + 1, n - slash - 1);
        else if (i + 1 < np && v[st[i + 1]] == '/') {
            /* "14px / 1.5" or "14px /1.5": the slash a part of its own or the next one's start. */
            int j = i + 1;
            if (ln[j] == 1 && j + 1 < np) { put(ctx, P_LINE_HEIGHT, v + st[j + 1], ln[j + 1]); at = st[j + 1] + ln[j + 1]; }
            else if (ln[j] > 1) { put(ctx, P_LINE_HEIGHT, v + st[j] + 1, ln[j] - 1); at = st[j] + ln[j]; }
        }
        while (at < vlen && css_space(v[at])) at++;
        if (at < vlen) put(ctx, P_FONT_FAMILY, v + at, vlen - at);
        sized = 1;
    }
    if (!sized) return;              /* a system font (caption, menu ...) or nothing usable */
    put(ctx, P_FONT_WEIGHT, bold ? "bold" : "normal", bold ? 4 : 6);
    put(ctx, P_FONT_STYLE, italic ? "italic" : "normal", 6);
}

static void css_font_to_sheet(void *ctx, int prop, const char *v, int n) { css_add((csheet *)ctx, prop, v, n); }

/* flex-flow: a direction and a wrap, in either order, either left out. It
   was not read at all, so `flex-flow: column` left a row: SoundCloud's
   front hero is a column holding its carousel, and as a row it shrank the
   carousel into the window. */
static inline void css_flex_flow_split(const char *v, int vlen, css_put_fn put, void *ctx) {
    int st[3], ln[3];
    int np = css_parts(v, vlen, st, ln, 3);
    for (int i = 0; i < np; i++) {
        const char *q = v + st[i];
        if (w_starts_fold(q, "row") || w_starts_fold(q, "column")) put(ctx, P_FLEX_DIR, q, ln[i]);
        else if (w_starts_fold(q, "wrap") || w_starts_fold(q, "nowrap")) put(ctx, P_FLEX_WRAP, q, ln[i]);
    }
}

static inline void css_shorthand4(csheet *s, const char *v, int vlen,
                                  int pt, int pr, int pb, int pl) {
    int st[4], ln[4];
    int n = css_parts(v, vlen, st, ln, 4);
    if (n == 0) return;
    int top = 0, right = 0, bottom = 0, left = 0;
    if (n == 1) { top = right = bottom = left = 0; }
    else if (n == 2) { top = bottom = 0; right = left = 1; }
    else if (n == 3) { top = 0; right = left = 1; bottom = 2; }
    else { top = 0; right = 1; bottom = 2; left = 3; }
    css_add(s, pt, v + st[top], ln[top]);
    css_add(s, pr, v + st[right], ln[right]);
    css_add(s, pb, v + st[bottom], ln[bottom]);
    css_add(s, pl, v + st[left], ln[left]);
}

static inline void css_declare_body(csheet *s, const char *name, int nlen,
                                    const char *v, int vlen);
static inline void css_declare(csheet *s, const char *name, int nlen,
                               const char *v, int vlen) {
    /* Trim, so a value with a trailing !important or space compares -- and
       the space after the colon, which is how nearly every sheet written
       by hand puts it (`display: none`). Kept, every keyword read by its
       first letters missed: display, position, float, text-align and the
       rest were ignored on any sheet that was not minified, and a page's
       closed menus, fixed bars and floats were laid out as plain blocks. */
    while (vlen > 0 && css_space(v[0])) { v++; vlen--; }
    while (vlen > 0 && css_space(v[vlen - 1])) vlen--;
    int important = 0;
    if (vlen > 10) {
        int k = vlen - 10;
        if (v[k] == '!' || (k > 0 && v[k - 1] == '!')) {
            int b = vlen;
            while (b > 0 && v[b - 1] != '!') b--;
            if (b > 0 && w_starts_fold(v + b, "important")) {
                vlen = b - 1;
                while (vlen > 0 && css_space(v[vlen - 1])) vlen--;
                important = 1;
            }
        }
    }
    if (vlen <= 0) return;
    /* Every part the declaration becomes carries it (css_add). */
    css_important = important;
    css_declare_body(s, name, nlen, v, vlen);
    css_important = 0;
}

static inline void css_declare_body(csheet *s, const char *name, int nlen,
                                    const char *v, int vlen) {

    char lower[40];
    int n = nlen < 39 ? nlen : 39;
    for (int i = 0; i < n; i++) lower[i] = w_lower(name[i]);
    lower[n] = 0;

    /* A custom property, kept whole as "--name:value" for the layout to
       gather (custom properties are case-sensitive, so the name as written). */
    if (nlen > 2 && name[0] == '-' && name[1] == '-') {
        css_add_named(s, P_CUSTOM, name, nlen, v, vlen);
        return;
    }
    /* A shorthand whose parts are in a variable cannot be split until the
       variable is known, which is when the page is laid out. */
    int has_var = 0;
    for (int i = 0; i + 3 < vlen; i++)
        if (v[i] == 'v' && v[i + 1] == 'a' && v[i + 2] == 'r' && v[i + 3] == '(') { has_var = 1; break; }
    if (has_var && (w_same(lower, "margin") || w_same(lower, "padding") || w_same(lower, "border")
                    || w_same(lower, "border-width") || w_same(lower, "border-top")
                    || w_same(lower, "border-right") || w_same(lower, "border-bottom")
                    || w_same(lower, "border-left") || w_same(lower, "background")
                    || w_same(lower, "font") || w_same(lower, "inset") || w_same(lower, "flex")
                    || w_same(lower, "flex-flow") || css_two_sided(lower)
                    || w_same(lower, "border-radius") || w_same(lower, "list-style"))) {
        css_add_named(s, P_DEFER, lower, n, v, vlen);
        return;
    }

    if (w_same(lower, "margin")) {
        css_shorthand4(s, v, vlen, P_MARGIN_T, P_MARGIN_R, P_MARGIN_B, P_MARGIN_L);
        return;
    }
    if (w_same(lower, "padding")) {
        css_shorthand4(s, v, vlen, P_PADDING_T, P_PADDING_R, P_PADDING_B, P_PADDING_L);
        return;
    }
    if (w_same(lower, "inset")) {
        /* top, right, bottom and left in one, as position: absolute; inset:
           0 is written for an overlay. */
        css_shorthand4(s, v, vlen, P_TOP, P_RIGHT, P_BOTTOM, P_LEFT);
        return;
    }
    if (css_two_sided(lower)) {
        /* Its two sides, start then end, or one value for both. Tailwind 4
           writes every px-, py-, mx- and my- so, and none was read. */
        int st[2], ln[2];
        int np = css_parts(v, vlen, st, ln, 2);
        if (np <= 0) return;
        int first, second;
        css_two_sides(lower, &first, &second);
        css_add(s, first, v + st[0], ln[0]);
        css_add(s, second, v + st[np - 1], ln[np - 1]);
        return;
    }
    if (w_same(lower, "border-width")) {
        css_shorthand4(s, v, vlen, P_BORDER_T, P_BORDER_R, P_BORDER_B, P_BORDER_L);
        return;
    }
    /* Keep relative widths until the element's font size is available. */
    if (w_same(lower, "border") || w_same(lower, "border-block") || w_same(lower, "border-inline")) {
        if (!w_same(lower, "border-inline")) {
            css_add(s, P_BORDER_T, v, vlen);
            css_add(s, P_BORDER_B, v, vlen);
        }
        if (!w_same(lower, "border-block")) {
            css_add(s, P_BORDER_R, v, vlen);
            css_add(s, P_BORDER_L, v, vlen);
        }
        return;
    }
    if (w_same(lower, "font")) {
        css_font_split(v, vlen, css_font_to_sheet, s);
        return;
    }
    if (w_same(lower, "flex-flow")) {
        css_flex_flow_split(v, vlen, css_font_to_sheet, s);
        return;
    }
    if (w_same(lower, "list-style")) {
        css_add(s, P_LIST_STYLE, v, vlen);
        return;
    }

    int prop = css_prop_of(lower);
    if (prop == P_NONE) return;

    /* `background` is a whole pile of things of which only a colour is
       drawn here. A gradient or an image is not one, and taking the first
       word of it as a colour paints panels black. */
    if (prop == P_BACKGROUND && !w_same(lower, "background-color")) {
        /* The picture, its size, place and repeat are reset by the
           shorthand whether it names them or not, as CSS has it. */
        css_add(s, P_BG_LAYER, v, vlen);
        u32 c;
        int st[12], ln[12];
        int np = css_parts(v, vlen, st, ln, 12);
        int found = -1;
        for (int i = 0; i < np; i++) {
            char token[512];
            if (ln[i] >= (int)sizeof(token)) continue;
            memcpy(token, v + st[i], ln[i]);
            token[ln[i]] = 0;
            if (css_color(token, &c)) { found = i; break; }
            if (w_starts_fold(token, "color-mix(") || w_starts_fold(token, "light-dark(")) return;
        }
        if (found < 0) {
            /* No colour named is transparent, as the shorthand resets it:
               button{background:none} left the browser's grey on every reset
               button. Except over a gradient this browser does not draw, for
               which a colour before it is the only stand-in there is. */
            if (!css_bg_undrawn(v, vlen)) css_add(s, P_BACKGROUND, "transparent", 11);
            return;
        }
        css_add(s, P_BACKGROUND, v + st[found], ln[found]);
        return;
    }

    css_add(s, prop, v, vlen);
}

/* Past a quoted string that starts at p[i], to just after the quote that
   closes it, a backslash taking the next character with it; one left open
   ends at its line, as CSS has it. What is inside is not CSS: Tumblr's
   `content:":("` opened a bracket that never closed, and the declaration
   ran on through half the sheet, its rules with it. */
static inline int css_past_string(const char *p, int len, int i) {
    char q = p[i++];
    while (i < len && p[i] != q && p[i] != '\n') {
        if (p[i] == '\\' && i + 1 < len) i++;
        i++;
    }
    return i < len && p[i] == q ? i + 1 : i;
}

/* Both style attributes and rule bodies admit quoted punctuation. */
static inline void css_parse_declarations(csheet *s, const char *p, int len, int *at,
                                          int *decl_at, int *decl_n) {
    int i = *at;
    *decl_at = s->ndecls;
    for (;;) {
        i = css_skip(p, len, i);
        if (i >= len || p[i] == '}') { if (i < len) i++; break; }
        int nstart = i;
        while (i < len && p[i] != ':' && p[i] != ';' && p[i] != '}') i++;
        int nlen = i - nstart;
        while (nlen > 0 && css_space(p[nstart + nlen - 1])) nlen--;
        if (i >= len || p[i] != ':') {
            while (i < len && p[i] != ';' && p[i] != '}') i++;
            if (i < len && p[i] == ';') i++;
            continue;
        }
        i++;
        int vstart = i, depth = 0;
        while (i < len) {
            if (p[i] == '"' || p[i] == '\'') { i = css_past_string(p, len, i); continue; }
            if (p[i] == '(') depth++;
            else if (p[i] == ')') { if (depth) depth--; }
            else if (!depth && (p[i] == ';' || p[i] == '}')) break;
            i++;
        }
        css_declare(s, p + nstart, nlen, p + vstart, i - vstart);
        if (i < len && p[i] == ';') i++;
    }
    *decl_n = s->ndecls - *decl_at;
    *at = i;
}

static inline void css_parse_block(csheet *s, const char *p, int len, int *at,
                                   int *decl_at, int *decl_n) {
    while (*at < len && p[*at] != '{') (*at)++;
    if (*at < len) (*at)++;
    css_parse_declarations(s, p, len, at, decl_at, decl_n);
}

static inline void css_parse_inline(csheet *s, const ddoc *d, int i, cinline *out) {
    out->at = out->n = 0;
    if (d->nodes[i].kind != DN_ELEMENT) return;
    const char *st = dom_attr(d, i, "style");
    if (!st || !*st) return;
    int start = 0;
    css_parse_declarations(s, st, w_len(st), &start, &out->at, &out->n);
}

/* --- media queries -------------------------------------------------------
 *
 * Every query for a screen used to be opened whatever it asked, so a page's
 * rules for a phone, a tablet and a wide desktop all applied at once and the
 * last one written won -- usually the desktop's, at widths this window does
 * not have, with the phone's rules for hiding things mixed in. Now the widths
 * are kept with each rule and compared with the window's when the page is
 * laid out (css_collect_chain), so a page gets the layout written for its
 * size, and a resize changes which that is.
 *
 * What a query can ask besides width is answered once, here, as this machine
 * would: a screen, not print; light, not dark; a mouse that hovers; one pixel
 * to a pixel; wider than tall. Anything not known applies. */
#define CSS_MQ_BIG 30000

static inline clen css_len_at(const char *v, int font_px, int root_px, int pct_of);

/* A query's length in pixels, -1 for none. calc() and its kin are worked out
   with an em of 16: Wikipedia writes (max-width: calc(640px - 1px)), which
   read as no bound at all, so its rules for a phone hid the tabs and links
   of every wider window. */
static inline int css_mq_px(const char *v, int n) {
    char tmp[128];
    int k = 0;
    while (n > 0 && css_space(*v)) { v++; n--; }
    for (; k < n && k < 127; k++) tmp[k] = v[k];
    tmp[k] = 0;
    clen L = css_len_at(tmp, 16, 16, -1);
    if (L.unit == U_EM || L.unit == U_REM) return L.v * 16 / 100;
    if (L.unit == U_AUTO) return -1;
    return L.v / 100;
}

static inline int css_mq_word(const char *p, int n, const char *w) {
    for (int k = 0; w[k]; k++) if (k >= n || w_lower(p[k]) != w[k]) return 0;
    return 1;
}

/* One comma-separated part: whether it can apply at all, and its bounds. */
typedef struct { short min_h,max_h; unsigned char orientation; short container; } css_view_filter;
static inline int css_mq_part(const char *p, int n, int *lo, int *hi, css_view_filter *view) {
    *lo = -1; *hi = -1;
    int never = 0, negate = 0, first = 1, foreign = 0;
    int i = 0;
    while (i < n) {
        while (i < n && css_space(p[i])) i++;
        if (i >= n) break;
        if (p[i] == '(') {
            int depth = 1, st = ++i;
            while (i < n && depth) { if (p[i] == '(') depth++; else if (p[i] == ')') depth--; i++; }
            int en = depth ? i : i - 1;                  /* the closing bracket */
            const char *f = p + st;
            int fl = en - st;
            int colon = -1, cmp = -1;
            for (int k = 0; k < fl; k++) {
                if (f[k] == ':' && colon < 0) colon = k;
                if ((f[k] == '<' || f[k] == '>') && cmp < 0) cmp = k;
            }
            while (fl>0 && css_space(*f)) { f++; fl--; if (colon>=0) colon--; if (cmp>=0) cmp--; }
            if (colon >= 0) {
                const char *v = f + colon + 1;
                int vl = fl - colon - 1;
                int px = css_mq_px(v, vl);
                while (vl > 0 && css_space(*v)) { v++; vl--; }
                /* A feature of Internet Explorer's or Firefox's own is one this
                   browser does not know, which makes the query false, "not" or
                   no "not", as in Chromium: firefox.com's sheet for old
                   browsers is linked for (-ms-high-contrast: none), and its menu
                   for them was drawn as a white bar over the page. */
                int fs = 0;
                while (fs < colon && css_space(f[fs])) fs++;
                if ((colon - fs > 4 && f[fs] == '-' && w_lower(f[fs + 1]) == 'm' && w_lower(f[fs + 2]) == 's'
                     && f[fs + 3] == '-')
                    || (colon - fs > 5 && f[fs] == '-' && w_lower(f[fs + 1]) == 'm' && w_lower(f[fs + 2]) == 'o'
                        && w_lower(f[fs + 3]) == 'z' && f[fs + 4] == '-'))
                    foreign = 1;
                else if (css_mq_word(f, colon, "min-width") || css_mq_word(f, colon, "min-device-width")) {
                    if (px > *lo) *lo = px;
                } else if (css_mq_word(f, colon, "max-width") || css_mq_word(f, colon, "max-device-width")) {
                    if (px >= 0 && (*hi < 0 || px < *hi)) *hi = px;
                } else if (css_mq_word(f, colon, "min-height")) {
                    if (view && px>=0) {
                        if (px>view->min_h) view->min_h=px>32767 ? 32767 : px;
                    } else if (css_view_h>0 && px>=0 && css_view_h<px) never=1;
                } else if (css_mq_word(f, colon, "max-height")) {
                    if (view && px>=0) {
                        if (px<view->max_h) view->max_h=px;
                    } else if (css_view_h>0 && px>=0 && css_view_h>px) never=1;
                } else if (css_mq_word(f, colon, "prefers-color-scheme")) {
                    if (css_mq_word(v, vl, "dark")) never = 1;
                } else if (css_mq_word(f, colon, "hover") || css_mq_word(f, colon, "any-hover")) {
                    if (css_mq_word(v, vl, "none")) never = 1;
                } else if (css_mq_word(f, colon, "pointer") || css_mq_word(f, colon, "any-pointer")) {
                    if (css_mq_word(v, vl, "coarse") || css_mq_word(v, vl, "none")) never = 1;
                } else if (css_mq_word(f, colon, "orientation")) {
                    int portrait=css_mq_word(v,vl,"portrait");
                    if (view) view->orientation |= portrait ? 1 : 2;
                    else if (css_view_w>0 && css_view_h>0 && portrait!=(css_view_w<=css_view_h)) never=1;
                } else if (css_mq_word(f, colon, "min-resolution")
                           || css_mq_word(f, colon, "-webkit-min-device-pixel-ratio")
                           || css_mq_word(f, colon, "min--moz-device-pixel-ratio")) {
                    /* 2dppx, 192dpi, 1.5: anything past one pixel a pixel. */
                    int whole = 0, k = 0;
                    while (k < vl && v[k] >= '0' && v[k] <= '9') whole = whole * 10 + (v[k++] - '0');
                    int frac = k + 1 < vl && v[k] == '.' && v[k + 1] > '0';
                    int dpi = 0;
                    for (int q = 0; q + 3 <= vl; q++) if (css_mq_word(v + q, 3, "dpi")) dpi = 1;
                    if (dpi) { if (whole > 96) never = 1; }
                    else if (whole > 1 || (whole == 1 && frac)) never = 1;
                } else if (css_mq_word(f, colon, "display-mode")) {
                    if (!css_mq_word(v, vl, "browser")) never = 1;
                } else if (css_mq_word(f, colon, "forced-colors") || css_mq_word(f, colon, "prefers-contrast")) {
                    if (css_mq_word(v, vl, "active") || css_mq_word(v, vl, "more")) never = 1;
                } else if (css_mq_word(f, colon, "dynamic-range") || css_mq_word(f, colon, "video-dynamic-range")) {
                    /* The screen is an ordinary one: substack.com swaps its
                       greys for display-p3 ones on a high dynamic range
                       screen. */
                    if (css_mq_word(v, vl, "high")) never = 1;
                } else if (css_mq_word(f, colon, "color-gamut") || css_mq_word(f, colon, "video-color-gamut")) {
                    if (css_mq_word(v, vl, "p3") || css_mq_word(v, vl, "rec2020")) never = 1;
                }
            } else if (cmp >= 0) {
                /* width >= 600px, width < 40em, 600px <= width */
                int wat = -1;
                for (int k = 0; k + 5 <= fl; k++)
                    if (css_mq_word(f + k, 5, "width") && (k == 0 || (!css_ident(f[k - 1]) && f[k - 1] != '-'))) {
                        wat = k;
                        break;
                    }
                if (wat >= 0) {
                    int gt = f[cmp] == '>', eq = cmp + 1 < fl && f[cmp + 1] == '=';
                    int left = wat < cmp;
                    const char *v = left ? f + cmp + 1 + eq : f;
                    int vl = left ? fl - (cmp + 1 + eq) : cmp;
                    int px = css_mq_px(v, vl);
                    if (px >= 0) {
                        /* A chained range has a second bound after width. */
                        if (!left) {
                            int j=wat+5;
                            while (j<fl && css_space(f[j])) j++;
                            if (j<fl && (f[j]=='<' || f[j]=='>')) {
                                int lower=f[j++]=='>', equal=j<fl && f[j]=='=';
                                j+=equal;
                                int second=css_mq_px(f+j,fl-j);
                                if (second>=0) {
                                    int b=second+(equal ? 0 : lower ? 1 : -1);
                                    if (lower && b>*lo) *lo=b;
                                    if (!lower && (*hi<0 || b<*hi)) *hi=b;
                                }
                            }
                        }
                        /* width > v is a floor; v > width is a ceiling. */
                        int floor = left ? gt : !gt;
                        if (floor) { int b = px + (eq ? 0 : 1); if (b > *lo) *lo = b; }
                        else { int b = px - (eq ? 0 : 1); if (*hi < 0 || b < *hi) *hi = b; }
                    }
                }
            }
            first = 0;
            continue;
        }
        int st = i;
        while (i < n && !css_space(p[i]) && p[i] != '(') i++;
        const char *w = p + st;
        int wl = i - st;
        if (first && wl == 3 && css_mq_word(w, 3, "not")) negate = 1;
        else if (wl == 3 && css_mq_word(w, 3, "and")) { }
        else if (wl == 4 && css_mq_word(w, 4, "only")) { }
        else if ((wl == 6 && css_mq_word(w, 6, "screen")) || (wl == 3 && css_mq_word(w, 3, "all"))) { }
        else if (wl > 0 && css_ident(w[0])) never = 1;    /* print, speech, tv... */
        first = 0;
    }
    if (foreign) return 0;
    if (negate) {
        if (never) { *lo = *hi = -1; return 1; }
        if (*lo >= 0 && *hi < 0) { *hi = *lo - 1; *lo = -1; return 1; }
        if (*hi >= 0 && *lo < 0) { *lo = *hi + 1; *hi = -1; return 1; }
        return 0;
    }
    return !never;
}

/* A whole query: 0 when it can never apply, else the widths it covers. A
   list of several is taken as the span of them all, which is exact for the
   lists pages write (a phone query and a narrow-window query together). */
static inline int css_mq(const char *p, int n, int *lo, int *hi) {
    int any = 0, unbounded = 0, ulo = CSS_MQ_BIG, uhi = -1;
    int i = 0;
    while (i <= n) {
        int st = i, depth = 0;
        while (i < n && (p[i] != ',' || depth)) {
            if (p[i] == '(') depth++;
            else if (p[i] == ')') depth--;
            i++;
        }
        int plo, phi;
        if (css_mq_part(p + st, i - st, &plo, &phi, 0)) {
            any = 1;
            if (plo < 0 && phi < 0) unbounded = 1;
            if ((plo < 0 ? 0 : plo) < ulo) ulo = plo < 0 ? 0 : plo;
            if ((phi < 0 ? CSS_MQ_BIG : phi) > uhi) uhi = phi < 0 ? CSS_MQ_BIG : phi;
        }
        i++;
    }
    if (!any) return 0;
    if (unbounded) { *lo = *hi = -1; return 1; }
    *lo = ulo > 0 ? ulo : -1;
    *hi = uhi < CSS_MQ_BIG ? uhi : -1;
    return 1;
}

/* Probe a selector with the same parser used by rules and queries.
   The temporary entries must not consume space in the page's sheet. */
static inline int css_selector_supported(csheet *s, const char *p, int n) {
    if (!s || !n) return 0;
    int sels = s->nsels, used = s->used, negs = s->nnegs, over = s->overflowed;
    int query = s->query, pe = css_parsed_pe, at = 0, spec = 0;
    s->query = 1;
    s->overflowed = 0;
    int ok = css_parse_selector(s, p, n, &at, &spec) > 0 && at == n && !s->overflowed;
    if (css_parsed_pe == CSS_PE_UNPAINTED) ok = 0;
    for (int i = sels; i < s->nsels; i++) if (s->sels[i].pseudo == PS_NEVER) ok = 0;
    for (int i = negs; i < s->nnegs; i++) if (s->negs[i].pseudo == PS_NEVER) ok = 0;
    s->nsels = sels;
    s->used = used;
    s->nnegs = negs;
    s->overflowed = over;
    s->query = query;
    css_parsed_pe = pe;
    return ok;
}

/* Grid tracks and auto-placement are implemented. Subgrid and container
   queries still need the page's fallback layout. */
static inline int css_supports(csheet *s, const char *p, int n) {
    int i = 0;
    while (i < n && css_space(p[i])) i++;
    int negate = i + 3 < n && css_named(p + i, 3, "not") && (css_space(p[i + 3]) || p[i + 3] == '(');
    int no = 0;
    for (int k = 0; k < n; k++) {
        if (k+7<=n && css_named(p+k,7,"subgrid")) no=1;
        int fn = k + 10 <= n && css_named(p + k, 9, "color-mix") && p[k+9] == '(' ? 10 :
                 k + 11 <= n && css_named(p + k, 10, "light-dark") && p[k+10] == '(' ? 11 : 0;
        if (fn) {
            int end = k + fn, nesting = 1;
            while (end < n && end - k < 511 && nesting) {
                if (p[end] == '(') nesting++;
                if (p[end] == ')') nesting--;
                end++;
            }
            if (nesting) { no = 1; break; }
            char token[512];
            memcpy(token, p + k, end - k);
            token[end - k] = 0;
            u32 ignored;
            if (!css_color(token, &ignored)) no = 1;
            k = end - 1;
        }
        if (k + 12 <= n && css_named(p + k, 8, "gradient") && p[k + 8] == '(' && css_named(p + k + 9, 2, "in")
            && p[k + 11] == ' ') no = 1;
        if (k + 9 <= n && css_named(p + k, 9, "container") && (k == 0 || !css_ident(p[k-1]))) {
            int j = k + 9;
            if (j + 5 <= n && css_named(p + j, 5, "-type")) {
                j = css_skip(p, n, j+5);
                if (j < n && p[j] == ':') j = css_skip(p, n, j+1);
                if (j+11 > n || !css_named(p+j,11,"inline-size")) no = 1;
            }
        }
        if (k + 9 <= n && css_named(p + k, 8, "selector") && p[k + 8] == '(') {
            int start = k + 9, end = start, depth = 1;
            char quote = 0;
            for (; end < n; end++) {
                char ch = p[end];
                if (ch == '\\') { end++; continue; }
                if (quote) { if (ch == quote) quote = 0; continue; }
                if (ch == '\'' || ch == '"') quote = ch;
                else if (ch == '(') depth++;
                else if (ch == ')' && !--depth) break;
            }
            if (end >= n || !css_selector_supported(s, p + start, end - start)) no = 1;
            k = end;
        }
    }
    return negate ? no : !no;
}

/* A single width test, or a conjunction of them. Never apply a
   height, style or unknown query to all widths by accident. */
static inline int css_container_query(csheet *s, const char *p, int n, css_view_filter *view) {
    if (s->ncontainers >= CSS_CONTAINERS) return 0;
    int i = css_skip(p, n, 0), start = i, lo = 0, hi = 32767;
    while (i < n && css_ident(p[i])) i++;
    int name_len = i - start;
    i = css_skip(p, n, i);
    for (;;) {
        if (i >= n || p[i++] != '(') return 0;
        int begin = i;
        while (i < n && p[i] != ')') i++;
        if (i == n || i - begin > 126) return 0;
        char part[128];
        int len = 0;
        for (int j = begin; j < i;) {
            if (j + 11 <= i && css_named(p + j, 11, "inline-size")) {
                for (int z = 0; z < 5; z++) part[len++] = "width"[z];
                j += 11;
            } else part[len++] = w_lower(p[j++]);
        }
        part[len] = 0;
        int a = css_skip(part, len, 0), b = len;
        while (b > a && css_space(part[b-1])) b--;
        int min = 0, max = 0;
        if (a + 9 <= b && css_named(part+a,9,"min-width")) { min=1; a+=9; }
        else if (a + 9 <= b && css_named(part+a,9,"max-width")) { max=1; a+=9; }
        else if (a + 5 <= b && css_named(part+a,5,"width")) a+=5;
        else return 0;
        a = css_skip(part, b, a);
        if (a >= b) return 0;
        int op = part[a++], strict = 0;
        if (op == ':') {
            if (!min && !max) min = max = 1;
        } else if (!min && !max && (op == '>' || op == '<' || op == '=')) {
            min = op != '<'; max = op != '>';
            if (op != '=') {
                if (a < b && part[a] == '=') a++;
                else strict = 1;
            }
        } else return 0;
        a = css_skip(part, b, a);
        int unit = a, digits = 0, dots = 0;
        while (unit < b) {
            if (part[unit] >= '0' && part[unit] <= '9') digits++;
            else if (part[unit] == '.' && !dots) dots++;
            else break;
            unit++;
        }
        if (!digits || !(css_named(part+unit,b-unit,"px") || css_named(part+unit,b-unit,"em") ||
            css_named(part+unit,b-unit,"rem") || (unit == b && b == a+1 && part[a] == '0'))) return 0;
        int px = css_mq_px(part+a, b-a);
        if (px < 0) return 0;
        if (min && px + strict > lo) lo = px + strict;
        if (max && px - strict < hi) hi = px - strict;
        if (hi < lo) return 0;
        i = css_skip(p, n, i + 1);
        if (i == n) break;
        if (i + 3 > n || !css_named(p + i, 3, "and")) return 0;
        i = css_skip(p, n, i + 3);
    }
    int name = name_len ? css_put(s, p+start, name_len) : -1;
    if (name_len && name < 0) return 0;
    css_container *q = &s->containers[s->ncontainers++];
    q->name = name;
    q->lo = (short)lo;
    q->hi = (short)hi;
    q->parent = view->container;
    view->container = (short)s->ncontainers;
    return 1;
}

/* Skips an at-rule. Media queries are opened rather than skipped when they
   can apply to this screen, and the widths they are for are handed back
   (css_mq); @supports is opened when it would say yes (css_supports). */
static inline int cf_close(const char *p, int len, int i);

/* The static renderer can present the settled state of a finite
   animation. Save only the last frame, using the sheet's normal value
   storage so units and variables resolve in the target element. */
static inline void css_keyframes(csheet *s, const char *p, int len, int start, int open) {
    if (open >= len || s->nanimations >= CSS_ANIMATIONS) return;
    int name = css_skip(p, open, start), end = name;
    while (end < open && css_ident(p[end])) end++;
    if (name == end || css_skip(p, open, end) != open) return;
    int stop = cf_close(p, len, open);
    if (stop >= len) return;
    css_animation *a = &s->animations[s->nanimations];
    a->name = css_put(s, p+name, end-name);
    if (a->name < 0) return;
    a->at = s->ndecls;
    for (int i = open+1; i < stop; ) {
        i = css_skip(p, stop, i);
        int brace = css_list_end(p, stop, i, '{');
        if (brace >= stop || p[brace] != '{') break;
        int close = cf_close(p, stop, brace);
        if (close >= stop) break;
        while (i < brace) {
            int comma = css_list_end(p, brace, i, ','), b = comma;
            while (b > i && css_space(p[b-1])) b--;
            if (css_named(p+i, b-i, "to") || css_named(p+i, b-i, "100%")) {
                int at = brace+1, first, count;
                css_parse_declarations(s, p, close, &at, &first, &count);
                break;
            }
            i = css_skip(p, brace, comma+1);
        }
        i = close+1;
    }
    a->count = s->ndecls - a->at;
    s->nanimations++;
}

static inline int css_at_rule(csheet *s, const char *p, int len, int i, int *open_body,
                              int *lo, int *hi,css_view_filter *view) {
    int start = i;
    i++;
    int nstart = i;
    while (i < len && css_ident(p[i])) i++;
    int nlen = i - nstart;
    int media = (nlen == 5 && w_lower(p[nstart]) == 'm');
    int supports = (nlen == 8 && w_lower(p[nstart]) == 's');

    int qstart = i;
    while (i < len && p[i] != '{' && p[i] != ';') i++;
    if (i < len && p[i] == ';') { *open_body = 0; return i + 1; }

    *lo = *hi = -1;
    if (css_named(p + nstart, nlen, "container") && css_container_query(s, p + qstart, i - qstart, view)) {
        *open_body = 1;
        return i + 1;
    }
    if (supports && css_supports(s, p + qstart, i - qstart)) { *open_body = 1; return i + 1; }
    if (media) {
        /* Retain simple height and orientation conditions with the rule,
           so a resize can switch layouts without fetching CSS again. */
        int simple=1;
        for (int j=qstart;j<i;j++)
            if (p[j]==',' || (j+3<=i && css_mq_word(p+j,3,"not"))) simple=0;
        if (simple ? css_mq_part(p+qstart,i-qstart,lo,hi,view)
                   : css_mq(p+qstart,i-qstart,lo,hi)) {
            *open_body=1;
            return i+1;
        }
    }

    if (css_named(p+nstart,nlen,"keyframes") || css_named(p+nstart,nlen,"-webkit-keyframes"))
        css_keyframes(s, p, len, qstart, i);
    /* Skip the block without treating keyframe selectors as page rules. */
    int depth = 0;
    i = start;
    while (i < len) {
        if (p[i] == '"' || p[i] == '\'') { i = css_past_string(p, len, i); continue; }
        if (p[i] == '{') depth++;
        else if (p[i] == '}') { depth--; i++; if (depth <= 0) break; continue; }
        i++;
    }
    *open_body = 0;
    return i;
}

static inline void css_parse_in(csheet *s, const char *p, int len, int lo, int hi);

/* --- layers ------------------------------------------------------------------
 *
 * @layer puts rules in named layers: a rule in a layer is weaker than every
 * rule in none, whatever the specificities, and between layers the one named
 * first is the weakest. Primer's components on GitHub and everything Tailwind
 * 4 writes are in layers, and a layer's block was skipped whole as an at-rule
 * this did not draw, so those pages had none of their own styles. A layer's
 * rank is where its name was first seen, in @layer a, b; or at its block; one
 * inside another is named after both ("a.b"). A layer with no name is one of
 * its own. Not kept: that a layer's own rules beat its sublayers', and the
 * reversal of all this for !important (read since 0.146: applied after all
 * that is not, in the same order, layout.h lay_style). */
static inline int css_layer(csheet *s, int parent, const char *name, int n) {
    char full[48];
    int w = 0;
    if (parent != CSS_UNLAYERED && parent >= 0 && parent < s->nlayers) {
        for (const char *q = s->layers[parent]; *q && w < 46; q++) full[w++] = *q;
        if (w < 46) full[w++] = '.';
    }
    /* No name: nothing can name it again, so it is never looked up. */
    if (n <= 0 && w < 47) full[w++] = 1;
    for (int i = 0; i < n && w < 47; i++) full[w++] = name[i];
    full[w] = 0;
    if (n > 0)
        for (int k = 0; k < s->nlayers; k++)
            if (w_same(s->layers[k], full)) return k;
    if (s->nlayers >= CSS_LAYERS) return CSS_LAYERS - 1;
    for (int i = 0; i <= w; i++) s->layers[s->nlayers][i] = full[i];
    return s->nlayers++;
}

/* --- a sheet for one shadow tree ---------------------------------------------
 *
 * A style element inside a shadow tree written into the page applies to
 * that tree alone, and the page's sheets do not reach into it. The page is
 * rearranged so that the tree is part of it (dom.h, dom_shadows), and the
 * tree's sheets are written again so that they reach only the tree: every
 * compound of every selector asks for [data-zs="n"], the mark its elements
 * carry; :host is the element the tree belongs to, [data-zh="n"], and
 * ::slotted(x) is x among the children put into its slots, [data-zl="n"].
 * At-rules that hold rules have theirs written again too; the rest (fonts,
 * keyframes) are kept as they are. The page's own sheets are not kept out
 * of the tree, which a browser with shadow trees would do. Into `out`; its
 * length. */
static inline int css_scope_put(char *out, int cap, int w, const char *s, int n) {
    for (int i = 0; i < n && w < cap - 1; i++) out[w++] = s[i];
    return w;
}

static inline int css_scope_mark(char *out, int cap, int w, const char *attr, const char *id) {
    w = css_scope_put(out, cap, w, "[", 1);
    w = css_scope_put(out, cap, w, attr, w_len(attr));
    w = css_scope_put(out, cap, w, "=\"", 2);
    w = css_scope_put(out, cap, w, id, w_len(id));
    return css_scope_put(out, cap, w, "\"]", 2);
}

/* One compound: `a.b:hover`, `:host(.x)`, `::slotted(p)`. */
static inline int css_scope_compound(const char *p, int n, char *out, int cap, int w, const char *id) {
    if (n >= 5 && w_starts_fold(p, ":host")) {
        int i = 5;
        if (i + 8 <= n && w_starts_fold(p + i, "-context")) i += 8;
        w = css_scope_mark(out, cap, w, "data-zh", id);
        if (i < n && p[i] == '(') {
            int depth = 0, start = i + 1, end = i;
            for (; end < n; end++) {
                if (p[end] == '(') depth++;
                else if (p[end] == ')' && --depth == 0) break;
            }
            if (!w_starts_fold(p + 5, "-context")) w = css_scope_put(out, cap, w, p + start, end - start);
            i = end < n ? end + 1 : n;
        }
        return css_scope_put(out, cap, w, p + i, n - i);
    }
    for (int i = 0; i + 10 <= n; i++) {
        if (!w_starts_fold(p + i, "::slotted(")) continue;
        int depth = 0, start = i + 10, end = i + 9;
        for (; end < n; end++) {
            if (p[end] == '(') depth++;
            else if (p[end] == ')' && --depth == 0) break;
        }
        /* What comes before is the slot, an element of the tree, and what
           is put into a slot is its child in the page as rearranged (dom.h):
           slot[name=a]::slotted(*) is a child of that slot. Dropped, every
           rule for one slot was for all of them: Rotten Tomatoes' header
           made its logo and menu as narrow as its mobile button. */
        if (i > 0) {
            w = css_scope_compound(p, i, out, cap, w, id);
            w = css_scope_put(out, cap, w, " > ", 3);
        }
        w = css_scope_put(out, cap, w, p + start, end - start);
        return css_scope_mark(out, cap, w, "data-zl", id);
    }
    /* After the element's name, if it has one, and before anything else:
       where an attribute test can always stand. */
    int at = 0;
    while (at < n && p[at] != '.' && p[at] != '#' && p[at] != '[' && p[at] != ':') at++;
    w = css_scope_put(out, cap, w, p, at);
    w = css_scope_mark(out, cap, w, "data-zs", id);
    return css_scope_put(out, cap, w, p + at, n - at);
}

static inline int css_scope_selectors(const char *p, int n, char *out, int cap, int w, const char *id) {
    int i = 0;
    while (i < n) {
        char c = p[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '>' || c == '+' || c == '~' || c == ',') {
            w = css_scope_put(out, cap, w, &p[i], 1);
            i++;
            continue;
        }
        int start = i, depth = 0;
        while (i < n) {
            char e = p[i];
            if (e == '\\' && i + 1 < n) { i += 2; continue; }
            if (e == '(' || e == '[') depth++;
            else if (e == ')' || e == ']') depth--;
            else if (!depth && (e == ' ' || e == '\t' || e == '\n' || e == '\r' || e == '>'
                                || e == '+' || e == '~' || e == ',')) break;
            i++;
        }
        w = css_scope_compound(p + start, i - start, out, cap, w, id);
    }
    return w;
}

static inline int css_scope(const char *p, int n, char *out, int cap, const char *id) {
    int w = 0, i = 0;
    while (i < n && w < cap - 1) {
        if (p[i] == '/' && i + 1 < n && p[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(p[i] == '*' && p[i + 1] == '/')) i++;
            i += 2;
            continue;
        }
        if (p[i] == '}' || p[i] == ' ' || p[i] == '\n' || p[i] == '\t' || p[i] == '\r') {
            w = css_scope_put(out, cap, w, &p[i], 1);
            i++;
            continue;
        }
        /* The prelude, up to its block or its semicolon. */
        int start = i, depth = 0;
        while (i < n && !(depth == 0 && (p[i] == '{' || p[i] == ';'))) {
            if (p[i] == '(') depth++;
            else if (p[i] == ')') depth--;
            i++;
        }
        if (p[start] == '@') {
            int holds_rules = w_starts_fold(p + start, "@media") || w_starts_fold(p + start, "@supports")
                           || w_starts_fold(p + start, "@layer") || w_starts_fold(p + start, "@container");
            if (holds_rules || i >= n || p[i] == ';') {
                w = css_scope_put(out, cap, w, p + start, i - start + (i < n ? 1 : 0));
                if (i < n) i++;
                continue;
            }
            /* A block kept as it is. */
            int b = i, d2 = 0;
            while (b < n) {
                if (p[b] == '{') d2++;
                else if (p[b] == '}' && --d2 == 0) { b++; break; }
                b++;
            }
            w = css_scope_put(out, cap, w, p + start, b - start);
            i = b;
            continue;
        }
        w = css_scope_selectors(p + start, i - start, out, cap, w, id);
        /* And the block, as it is. */
        int b = i, d2 = 0;
        while (b < n) {
            if (p[b] == '{') d2++;
            else if (p[b] == '}' && --d2 == 0) { b++; break; }
            b++;
        }
        w = css_scope_put(out, cap, w, p + i, b - i);
        i = b;
    }
    out[w] = 0;
    return w;
}

/* --- nesting -----------------------------------------------------------------
 *
 * CSS nesting puts rules inside a rule's block: `.card{color:red;&:hover{
 * color:blue}.title{font-weight:bold}}` holds .card:hover and .card .title.
 * The reader below takes a block for declarations alone, so a nested block's
 * `}` ended the rule and the rule's own `}` then ended whatever held it:
 * firefox.com writes its sheet in @layer blocks, and from the first nested
 * rule in its defaults layer on every rule was in no layer, so its links'
 * colour beat its buttons'. A sheet that nests is written out flat first
 * (css_flat), each nested selector joined to its parent's: & stands for each
 * of the parent's selectors in turn, and a selector without one is inside
 * the parent (or beside it, by its leading + or ~). Declarations after a
 * nested rule are a rule of their own after it, as in Chromium; @media,
 * @supports, @layer and @container inside a rule hold declarations for the
 * rule itself. A sheet that does not nest is read as written. Not done: &
 * takes each parent selector's own weight rather than the most of them
 * (:is()'s), except past 16 parents, where they are joined as :is(). */
#define CSS_FLAT_MAX (5 * 1024 * 1024)
#define CSS_FLAT_DEPTH 12
#define CSS_FLAT_SEL 4096
static char css_flat_buf[CSS_FLAT_MAX];
static char css_flat_sel[CSS_FLAT_DEPTH][CSS_FLAT_SEL];

typedef struct { char *o; int n, cap, over, nested; } cflat;

static inline void cf_put(cflat *w, const char *s, int n) {
    if (n <= 0) return;
    if (w->n + n >= w->cap) { w->over = 1; return; }
    volatile char *d = w->o + w->n;
    for (int i = 0; i < n; i++) d[i] = s[i];
    w->n += n;
}

static inline int cf_past_comment(const char *p, int len, int i) {
    i += 2;
    while (i + 1 < len && !(p[i] == '*' && p[i + 1] == '/')) i++;
    return i + 2 < len ? i + 2 : len;
}

/* Where the text from i stops outside strings, comments and brackets: at a
   {, ; or } (or a comma, when `comma`), else len. */
static inline int cf_stop(const char *p, int len, int i, int comma) {
    int d = 0;
    while (i < len) {
        char c = p[i];
        if (c == '"' || c == '\'') { i = css_past_string(p, len, i); continue; }
        if (c == '/' && i + 1 < len && p[i + 1] == '*') { i = cf_past_comment(p, len, i); continue; }
        if (c == '(' || c == '[') d++;
        else if ((c == ')' || c == ']') && d > 0) d--;
        else if (d == 0 && (c == '{' || c == ';' || c == '}' || (comma && c == ','))) return i;
        i++;
    }
    return len;
}

/* The } that closes the block whose { is at i, or len. */
static inline int cf_close(const char *p, int len, int i) {
    int d = 0;
    while (i < len) {
        char c = p[i];
        if (c == '"' || c == '\'') { i = css_past_string(p, len, i); continue; }
        if (c == '/' && i + 1 < len && p[i + 1] == '*') { i = cf_past_comment(p, len, i); continue; }
        if (c == '{') d++;
        else if (c == '}' && --d == 0) return i;
        i++;
    }
    return len;
}

/* At-rules whose block holds rules (or, inside a rule, declarations). */
static inline int cf_group(const char *p, int n) {
    static const char *const G[] = { "@media", "@supports", "@layer", "@container", "@scope",
                                     "@starting-style", "@document", "@-moz-document", 0 };
    for (int k = 0; G[k]; k++) {
        int l = w_len(G[k]);
        if (n >= l && w_starts_fold(p, G[k]) && (n == l || !css_ident(p[l]))) return 1;
    }
    return 0;
}

/* One nested selector sel[s0..s1) joined to one parent selector par[p0..p1),
   or to the whole parent list as :is() when `wrap`. */
static inline void cf_join_one(cflat *w, const char *par, int p0, int p1, int wrap,
                               const char *sel, int s0, int s1, int amp) {
    if (!amp) {
        if (wrap) cf_put(w, ":is(", 4);
        cf_put(w, par + p0, p1 - p0);
        if (wrap) cf_put(w, ")", 1);
        cf_put(w, " ", 1);
        cf_put(w, sel + s0, s1 - s0);
        return;
    }
    for (int k = s0; k < s1; ) {
        if (sel[k] == '"' || sel[k] == '\'') {
            int e = css_past_string(sel, s1, k);
            cf_put(w, sel + k, e - k);
            k = e;
        } else if (sel[k] == '&') {
            if (wrap) cf_put(w, ":is(", 4);
            cf_put(w, par + p0, p1 - p0);
            if (wrap) cf_put(w, ")", 1);
            k++;
        } else cf_put(w, sel + k++, 1);
    }
}

/* A nested selector list joined to its parent list. */
static inline void cf_join(cflat *w, const char *par, int pn, const char *sel, int sn) {
    int parents = 0;
    for (int i = 0; i < pn; i = cf_stop(par, pn, i, 1) + 1) parents++;
    int first = 1;
    for (int a = 0; a < sn; ) {
        int ae = cf_stop(sel, sn, a, 1);
        int s0 = css_skip(sel, ae, a), s1 = ae;
        while (s1 > s0 && css_space(sel[s1 - 1])) s1--;
        a = ae + 1;
        if (s1 <= s0) continue;
        int amp = 0;
        for (int k = s0; k < s1; k++) {
            if (sel[k] == '"' || sel[k] == '\'') { k = css_past_string(sel, s1, k) - 1; continue; }
            if (sel[k] == '&') amp = 1;
        }
        if (parents >= 16) {
            if (!first) cf_put(w, ",", 1);
            first = 0;
            cf_join_one(w, par, 0, pn, 1, sel, s0, s1, amp);
            continue;
        }
        for (int b = 0; b < pn; ) {
            int be = cf_stop(par, pn, b, 1);
            int p0 = css_skip(par, be, b), p1 = be;
            while (p1 > p0 && css_space(par[p1 - 1])) p1--;
            b = be + 1;
            if (p1 <= p0) continue;
            if (!first) cf_put(w, ",", 1);
            first = 0;
            cf_join_one(w, par, p0, p1, 0, sel, s0, s1, amp);
        }
    }
}

/* A run of declarations as a rule of the selectors sel, if it has any. */
static inline void cf_run(cflat *w, const char *sel, int sn, const char *p, int a, int b) {
    int k = css_skip(p, b, a);
    if (k >= b) return;
    cf_put(w, sel, sn);
    cf_put(w, "{", 1);
    cf_put(w, p + a, b - a);
    cf_put(w, "}", 1);
}

/* A rule's block p[0..len) for the selectors sel (flat already): runs of its
   declarations as rules of sel, and the rules it holds, in the order written. */
static void cf_block(cflat *w, const char *sel, int sn, const char *p, int len, int depth) {
    int i = 0, rs = 0;
    while (i < len) {
        i = css_skip(p, len, i);
        if (i >= len) break;
        int st = i, e = cf_stop(p, len, i, 0);
        if (e >= len || p[e] != '{') { i = e + 1; continue; }
        int c = cf_close(p, len, e);
        if (p[st] == '-' && st + 1 < len && p[st + 1] == '-') { i = c + 1; continue; }   /* --x:{...} */
        cf_run(w, sel, sn, p, rs, st);
        w->nested = 1;
        if (depth < CSS_FLAT_DEPTH) {
            if (p[st] == '@') {
                if (cf_group(p + st, e - st)) {
                    cf_put(w, p + st, e + 1 - st);
                    cf_block(w, sel, sn, p + e + 1, c - e - 1, depth + 1);
                    cf_put(w, "}", 1);
                }
            } else {
                cflat one = { css_flat_sel[depth], 0, CSS_FLAT_SEL, 0, 0 };
                cf_join(&one, sel, sn, p + st, e - st);
                if (!one.over && one.n > 0) cf_block(w, one.o, one.n, p + e + 1, c - e - 1, depth + 1);
            }
        }
        i = rs = c < len ? c + 1 : len;
    }
    cf_run(w, sel, sn, p, rs, len);
}

/* A list of rules: at-rules as written, groups opened, style rules by cf_block. */
static void cf_rules(cflat *w, const char *p, int len, int depth) {
    int i = 0;
    while (i < len && !w->over) {
        i = css_skip(p, len, i);
        if (i >= len) break;
        if (p[i] == '}') { i++; continue; }
        int st = i, e = cf_stop(p, len, i, 0);
        if (e >= len || p[e] != '{') {
            int stop = e < len && p[e] == ';' ? e + 1 : e;
            cf_put(w, p + st, stop - st);
            i = stop;
            continue;
        }
        int c = cf_close(p, len, e), end = c < len ? c + 1 : len;
        if (p[st] == '@') {
            if (cf_group(p + st, e - st) && depth < CSS_FLAT_DEPTH) {
                cf_put(w, p + st, e + 1 - st);
                cf_rules(w, p + e + 1, c - e - 1, depth + 1);
                cf_put(w, "}", 1);
            } else cf_put(w, p + st, end - st);           /* font faces, keyframes: as written */
        } else {
            int sn = e - st;
            while (sn > 0 && css_space(p[st + sn - 1])) sn--;
            cf_block(w, p + st, sn, p + e + 1, c - e - 1, 0);
        }
        i = end;
    }
}

/* The sheet written out flat when it nests rules (its length in *n), else
   itself. */
static inline const char *css_flat(const char *p, int len, int *n) {
    cflat w = { css_flat_buf, 0, CSS_FLAT_MAX, 0, 0 };
    *n = len;
    if (p >= css_flat_buf && p < css_flat_buf + CSS_FLAT_MAX) return p;
    cf_rules(&w, p, len, 0);
    if (!w.nested || w.over) return p;
    css_flat_buf[w.n] = 0;
    *n = w.n;
    return css_flat_buf;
}

static inline void css_parse_flat(csheet *s, const char *p, int len, int lo, int hi);

/* A style element's sheet: as written, or made to reach one shadow tree
   alone when the element is inside one (`scope`, its data-zs). */
#define CSS_SCOPED_MAX (96 * 1024)
static char css_scoped_buf[CSS_SCOPED_MAX];

static inline void css_parse_style(csheet *s, const char *p, int len, int lo, int hi, const char *scope) {
    if (!scope || !*scope) { css_parse_in(s, p, len, lo, hi); return; }
    int fn;
    const char *f = css_flat(p, len, &fn);
    int n = css_scope(f, fn, css_scoped_buf, CSS_SCOPED_MAX, scope);
    css_parse_flat(s, css_scoped_buf, n, lo, hi);
}

/* A sheet, all of it for the window widths lo to hi (-1 for no bound):
   what the media attribute of the link or style element that carried it
   said, since a sheet can be meant for print or for a phone as a whole. */
static inline void css_parse_in(csheet *s, const char *p, int len, int lo, int hi) {
    int n;
    const char *f = css_flat(p, len, &n);
    css_parse_flat(s, f, n, lo, hi);
}

static inline void css_parse_flat(csheet *s, const char *p, int len, int lo, int hi) {
    int i = 0;
    int nested = 0;
    /* The widths each open query allows, the outer ones included, and the
       layer each is in. */
    short mlo[17], mhi[17], mlayer[17];
    css_view_filter views[17]={{0,32767,0,0}};
    mlo[0] = (short)lo;
    mhi[0] = (short)hi;
    mlayer[0] = CSS_UNLAYERED;

    while (i < len) {
        i = css_skip(p, len, i);
        if (i >= len) break;

        if (p[i] == '}') { if (nested > 0) nested--; i++; continue; }
        if (p[i] == '@' && i + 6 <= len && w_starts_fold(p + i, "@layer")
            && (i + 6 == len || !css_ident(p[i + 6]))) {
            int up = nested < 16 ? nested : 16, j = i + 6, rank = -1;
            for (;;) {
                j = css_skip(p, len, j);
                int ns = j;
                while (j < len && (css_ident(p[j]) || p[j] == '.')) j++;
                if (j > ns) rank = css_layer(s, mlayer[up], p + ns, j - ns);
                j = css_skip(p, len, j);
                if (j < len && p[j] == ',') { j++; continue; }
                break;
            }
            if (j < len && p[j] == '{') {
                if (rank < 0) rank = css_layer(s, mlayer[up], 0, 0);
                nested++;
                int at = nested < 16 ? nested : 16;
                mlo[at] = mlo[up];
                mhi[at] = mhi[up];
                views[at]=views[up];
                mlayer[at] = (short)rank;
                i = j + 1;
            } else {
                while (j < len && p[j] != ';' && p[j] != '}') j++;
                i = j < len && p[j] == ';' ? j + 1 : j;
            }
            continue;
        }
        if (p[i] == '@') {
            int open_body = 0, lo = -1, hi = -1;
            css_view_filter view=views[nested<16 ? nested : 16];
            i = css_at_rule(s, p, len, i, &open_body, &lo, &hi,&view);
            if (open_body) {
                int up = nested < 16 ? nested : 16;
                nested++;
                int at = nested < 16 ? nested : 16;
                short plo = mlo[up], phi = mhi[up];
                if (lo > plo) plo = (short)lo;
                if (hi >= 0 && (phi < 0 || hi < phi)) phi = (short)hi;
                mlo[at] = plo;
                mhi[at] = phi;
                views[at]=view;
                mlayer[at] = mlayer[up];
            }
            continue;
        }

        /* A selector list, then one block shared by all of them; read from
           a copy with its :is() and :where() lists written out, when it has
           any (css_expand_list), and the rule read on from its block. */
        /* Up to 1024 selectors share a block: at 32, wikiHow's list of what
           it hides lost its 33rd (its header's menus) and every one after,
           and the usual reset, ninety elements long, never reached its lists,
           tables and sections. */
#define CSS_LIST_MAX 1024
        int first_rule = s->nrules;
        static int sel_starts[CSS_LIST_MAX], sel_counts[CSS_LIST_MAX], specs[CSS_LIST_MAX], pes[CSS_LIST_MAX];
        int nsel_lists = 0;
        static char expanded[8192];
        const char *sp = p;
        int slen = len, si = i;
        int brace = css_list_end(p, len, i, '{');
        int xn = brace < len ? css_expand_list(p + i, brace - i, expanded, (int)sizeof(expanded)) : 0;
        if (xn > 0) { sp = expanded; slen = xn; si = 0; }
        for (;;) {
            int spec = 0;
            int start = s->nsels;
            int n = css_parse_selector(s, sp, slen, &si, &spec);
            if (n > 0 && css_parsed_pe != CSS_PE_UNPAINTED && nsel_lists < CSS_LIST_MAX) {
                sel_starts[nsel_lists] = start;
                sel_counts[nsel_lists] = n;
                specs[nsel_lists] = spec;
                pes[nsel_lists] = css_parsed_pe;
                nsel_lists++;
            } else {
                s->nsels = start;         /* one this cannot match, or past the limit */
            }
            si = css_skip(sp, slen, si);
            if (si < slen && sp[si] == ',') { si++; continue; }
            break;
        }
        i = xn > 0 ? brace : si;

        if (i >= len || p[i] != '{') {
            while (i < len && p[i] != '{' && p[i] != '}') i++;
            if (i < len && p[i] == '{') { int d0 = 0, d1 = 0; css_parse_block(s, p, len, &i, &d0, &d1); }
            continue;
        }

        int decl_at = 0, decl_n = 0;
        css_parse_block(s, p, len, &i, &decl_at, &decl_n);
        if (decl_n <= 0) continue;
        unsigned char passes=css_rule_passes(s->decls+decl_at,decl_n);

        for (int k = 0; k < nsel_lists; k++) {
            if (s->nrules >= CSS_RULES) { s->overflowed = 1; return; }
            crule *r = &s->rules[s->nrules];
            r->sel_at = sel_starts[k];
            r->sel_n = sel_counts[k];
            r->decl_at = decl_at;
            r->decl_n = decl_n;
            r->passes = passes;
            r->spec = specs[k];
            r->order = s->nrules;
            css_view_filter view=views[nested<16 ? nested : 16];
            r->container=view.container;
            r->mq_shortest=view.min_h;
            r->mq_tallest=view.max_h;
            r->mq_orientation=view.orientation;
            r->mq_lo = mlo[nested < 16 ? nested : 16];
            r->mq_hi = mhi[nested < 16 ? nested : 16];
            r->layer = mlayer[nested < 16 ? nested : 16];
            r->pe = (short)pes[k];
            s->nrules++;
        }
        (void)first_rule;
    }
}

static inline void css_parse(csheet *s, const char *p, int len) {
    css_parse_in(s, p, len, -1, -1);
}

/* The next @import at the head of a sheet, from *at: its address into href
   and the window widths its media query allows; 0 when the imports are
   over (they can only come first, after @charset and comments), -1 for one
   whose media can never apply, which the caller skips. */
static inline int css_next_import(const char *css, int len, int *at, char *href, int cap,
                                  int *lo, int *hi) {
    int i = *at;
    for (;;) {
        while (i < len && css_space(css[i])) i++;
        if (i + 1 < len && css[i] == '/' && css[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(css[i] == '*' && css[i + 1] == '/')) i++;
            i += 2;
            continue;
        }
        if (i + 8 < len && w_starts_fold(css + i, "@charset")) {
            while (i < len && css[i] != ';') i++;
            i++;
            continue;
        }
        break;
    }
    if (!(i + 7 < len && w_starts_fold(css + i, "@import"))) { *at = i; return 0; }
    i += 7;
    while (i < len && css_space(css[i])) i++;
    int wrapped = 0;
    if (i + 4 < len && w_starts_fold(css + i, "url(")) { i += 4; wrapped = 1; }
    while (i < len && css_space(css[i])) i++;
    char q = (i < len && (css[i] == '"' || css[i] == '\'')) ? css[i++] : 0;
    int n = 0;
    while (i < len && n < cap - 1 && css[i] != ';'
           && (q ? css[i] != q : (css[i] != ')' && !css_space(css[i]))))
        href[n++] = css[i++];
    href[n] = 0;
    if (q && i < len && css[i] == q) i++;
    while (i < len && css_space(css[i])) i++;
    if (wrapped && i < len && css[i] == ')') i++;
    int st = i;
    while (i < len && css[i] != ';') i++;
    *lo = *hi = -1;
    int keep = 1;
    int m = st;
    while (m < i && css_space(css[m])) m++;
    if (m < i) keep = css_mq(css + m, i - m, lo, hi);
    *at = i < len ? i + 1 : i;
    if (!n) return css_next_import(css, len, at, href, cap, lo, hi);
    return keep ? 1 : -1;
}

/* --- matching ------------------------------------------------------------
 *
 * One compound part against one element, then the parts right to left up the
 * tree. Right to left because the rightmost part fails for almost every
 * element and the walk then stops immediately, where left to right would
 * search the subtree of every ancestor that matched. */

typedef struct {
    int hover;                /* the element the pointer is over, or -1 */
    int focus;                /* focused element plus one, zero for none */
    int scope;                /* query root plus one, zero for the document */
} cmatch;

/* How many element siblings come before this one (or after it), of its
   own type only when asked. */
static inline int css_sibling_count(const ddoc *d, int el, int same_type, int after) {
    int n = 0;
    const dnode *me = &d->nodes[el];
    for (int k = after ? me->next : me->prev; k >= 0; k = after ? d->nodes[k].next : d->nodes[k].prev) {
        const dnode *o = &d->nodes[k];
        if (o->kind != DN_ELEMENT) continue;
        if (same_type) {
            if (o->tag != me->tag) continue;
            if (me->tag == T_OTHER && (o->text < 0 || me->text < 0
                || !w_same(d->arena + o->text, d->arena + me->text))) continue;
        }
        n++;
    }
    return n;
}

/* An attribute's value against a selector's test (css_parse_compound). */
static inline int css_attr_test(const char *have, const char *tv) {
    char op = tv[0];
    int fold = tv[1] == 'i';
    const char *want = tv + 2;
    if (op == '?') return 1;
    int hl = w_len(have), wl = w_len(want);
#define CSS_EQ(a, b) (fold ? w_lower(a) == w_lower(b) : (a) == (b))
    if (op == '=' || op == '|') {
        int k = 0;
        while (k < wl && k < hl && CSS_EQ(have[k], want[k])) k++;
        if (k != wl) return 0;
        return hl == wl || (op == '|' && have[wl] == '-');
    }
    if (!wl) return 0;
    if (op == '^' || op == '$') {
        if (hl < wl) return 0;
        const char *h = op == '^' ? have : have + hl - wl;
        for (int k = 0; k < wl; k++) if (!CSS_EQ(h[k], want[k])) return 0;
        return 1;
    }
    for (int st = 0; st + wl <= hl; st++) {
        if (op == '~' && st > 0 && !css_space(have[st - 1])) continue;
        int k = 0;
        while (k < wl && CSS_EQ(have[st + k], want[k])) k++;
        if (k == wl && (op != '~' || st + wl == hl || css_space(have[st + wl]))) return 1;
    }
    return 0;
#undef CSS_EQ
}

static inline int css_part_matches(const csheet *s, const ddoc *d, int el,
                                   const csel *c, const cmatch *m);

/* Walk a relative selector forward. Each step remembers where to resume if
   its next step fails. A path stays inside its own subtree unless the next
   combinator explicitly asks for a sibling. */
static int css_has_path(const csheet *s, const ddoc *d, int el, const csel *parts,
                        int count, const cmatch *m) {
    int roots[CSS_RELATIVE_PARTS], next[CSS_RELATIVE_PARTS];
    int remaining = DOM_NODES;
    for (int first = 0; first < count;) {
        int end = first + 1;
        while (end < count && !(parts[end].combinator & CB_BRANCH)) end++;
        if (end - first > CSS_RELATIVE_PARTS) return 0;
        int level = 0;
        roots[0] = el;
        next[0] = -2;
        while (level >= 0) {
            const csel *part = parts + first + level;
            int join = part->combinator & ~CB_BRANCH, root = roots[level];
            int at = next[level];
            if (at == -2) {
                if (join == CB_NEXT || join == CB_LATER) at = d->nodes[root].next;
                else at = dom_other_is(d, root, "template") ? -1 : d->nodes[root].first;
            }
            if (at < 0) { level--; continue; }
            if (--remaining < 0) return 0;
            int element = d->nodes[at].kind == DN_ELEMENT;
            if (join == CB_DESC) {
                if (d->nodes[at].first >= 0 && !dom_other_is(d, at, "template"))
                    next[level] = d->nodes[at].first;
                else {
                    int p = at;
                    while (p >= 0 && p != root && d->nodes[p].next < 0) p = d->nodes[p].parent;
                    next[level] = p < 0 || p == root ? -1 : d->nodes[p].next;
                }
            } else next[level] = join == CB_NEXT && element ? -1 : d->nodes[at].next;
            if (!element || !css_part_matches(s, d, at, part, m)) continue;
            if (first + level + 1 == end) return 1;
            roots[++level] = at;
            next[level] = -2;
        }
        first = end;
    }
    return 0;
}

static inline int css_part_matches(const csheet *s, const ddoc *d, int el,
                                   const csel *c, const cmatch *m) {
    const dnode *n = &d->nodes[el];
    if (n->kind != DN_ELEMENT) return 0;
    if (c->tag >= 0 && n->tag != c->tag) return 0;
    if (c->tname >= 0) {
        if (n->tag != T_OTHER || n->text < 0) return 0;
        const char *have = d->arena + n->text, *want = s->text + c->tname;
        int k = 0;
        for (; have[k] && want[k]; k++) if (w_lower(have[k]) != want[k]) return 0;
        if (have[k] || want[k]) return 0;
    }
    if (c->id >= 0) {
        const char *v = dom_attr(d, el, "id");
        if (!v || !w_same(v, s->text + c->id)) return 0;
    }
    for (int i = 0; i < c->ncls; i++) {
        int t = c->cls[i];
        if (t < 0) {
            const char *name = s->text + (-t - 2);
            const char *have = dom_attr(d, el, name);
            if (!have) return 0;
            if (!css_attr_test(have, name + w_len(name) + 1)) return 0;
        } else {
            const char *want = s->text + t;
            if (!dom_has_class(d, el, want, w_len(want))) return 0;
        }
    }
    switch (c->pseudo) {
        case PS_HOVER: {
            /* The element under the pointer and each one it is inside, as
               CSS has it: a card's :hover is for a pointer anywhere on it. */
            int h = m ? m->hover : -1;
            while (h >= 0 && h != el) h = d->nodes[h].parent;
            if (h != el) return 0;
            break;
        }
        case PS_LINK:
            if (n->tag != T_A || !dom_attr(d, el, "href")) return 0;
            break;
        /* Keep browsing history private in both matching and script queries.
           Falling through from :link used to style every link as visited. */
        case PS_VISITED: return 0;
        case PS_SCOPE: if (el != (m && m->scope ? m->scope - 1 : d->root)) return 0; break;
        case PS_TARGET: if (d->target!=el+1) return 0; break;
        case PS_FOCUS: if (!m || m->focus != el + 1) return 0; break;
        case PS_FOCUS_WITHIN: {
            int f = m ? m->focus - 1 : -1;
            if (f < 0 || f >= d->count) return 0;
            while (f >= 0 && f != el) f = d->nodes[f].parent;
            if (f != el) return 0;
            break;
        }
        case PS_POPOVER: if (!dom_pop_open(d, el)) return 0; break;
        case PS_OPEN:
            if (!dom_attr(d, el, "open") || (!w_same_fold(dom_tag_name(d, el), "details")
                && !w_same_fold(dom_tag_name(d, el), "dialog"))) return 0;
            break;
        case PS_HAS:
            if (!css_has_path(s, d, el, s->negs + c->nth_a, c->nth_b, m)) return 0;
            break;
        case PS_REQUIRED: case PS_OPTIONAL:
            if (n->tag != T_INPUT && n->tag != T_TEXTAREA && n->tag != T_SELECT) return 0;
            if (n->tag == T_INPUT) {
                const char *t = dom_attr(d, el, "type");
                if (t && (w_same_fold(t, "button") || w_same_fold(t, "hidden") ||
                    w_same_fold(t, "image") || w_same_fold(t, "submit") || w_same_fold(t, "reset") ||
                    w_same_fold(t, "range") || w_same_fold(t, "color"))) return 0;
            }
            if (!!dom_attr(d, el, "required") != (c->pseudo == PS_REQUIRED)) return 0;
            break;
        case PS_FIRST_CHILD: {
            int p = n->parent;
            if (p < 0) return 0;
            int f = d->nodes[p].first;
            while (f >= 0 && d->nodes[f].kind != DN_ELEMENT) f = d->nodes[f].next;
            if (f != el) return 0;
            break;
        }
        case PS_ROOT: if (el != d->root) return 0; break;
        case PS_LAST_CHILD: if (css_sibling_count(d, el, 0, 1) != 0) return 0; break;
        case PS_ONLY_CHILD:
            if (css_sibling_count(d, el, 0, 0) || css_sibling_count(d, el, 0, 1)) return 0;
            break;
        case PS_FIRST_OF_TYPE: if (css_sibling_count(d, el, 1, 0) != 0) return 0; break;
        case PS_LAST_OF_TYPE: if (css_sibling_count(d, el, 1, 1) != 0) return 0; break;
        case PS_ONLY_OF_TYPE:
            if (css_sibling_count(d, el, 1, 0) || css_sibling_count(d, el, 1, 1)) return 0;
            break;
        case PS_EMPTY:
            for (int k = n->first; k >= 0; k = d->nodes[k].next) {
                if (d->nodes[k].kind == DN_COMMENT) continue;
                if (d->nodes[k].kind == DN_ELEMENT) return 0;
                if (d->nodes[k].text >= 0 && d->arena[d->nodes[k].text]) return 0;
            }
            break;
        case PS_CHECKED:
            if (n->tag==T_OPTION ? !dom_selected(d,el) : n->tag!=T_INPUT || !dom_checked(d,el)) return 0;
            break;
        case PS_DISABLED:
            if (n->tag==T_OPTION ? !dom_option_locked(d,el) : !dom_attr(d,el,"disabled")) return 0;
            break;
        case PS_ENABLED:
            if (n->tag==T_OPTION ? dom_option_locked(d,el) : dom_attr(d,el,"disabled")!=0) return 0;
            if (n->tag != T_INPUT && n->tag != T_BUTTON && n->tag != T_SELECT
                && n->tag != T_TEXTAREA && n->tag != T_OPTION) return 0;
            break;
        case PS_NEVER: return 0;
        case PS_NTH_CHILD: case PS_NTH_OF_TYPE: case PS_NTH_LAST_CHILD: {
            int pos = 1 + css_sibling_count(d, el, c->pseudo == PS_NTH_OF_TYPE,
                                            c->pseudo == PS_NTH_LAST_CHILD);
            int a = c->nth_a, b = c->nth_b;
            if (a == 0) { if (pos != b) return 0; }
            else { int k = pos - b; if (k % a != 0 || k / a < 0) return 0; }
            break;
        }
        default: break;
    }
    if (c->neg >= 0)
        for (int k = 0; k < (c->nneg > 0 ? c->nneg : 1); k++)
            if (css_part_matches(s, d, el, &s->negs[c->neg + k], m)) return 0;
    return 1;
}

/* Which of an element and those it is inside some :hover rule reaches with
   the pointer on it: what changes on the page when the pointer moves there.
   The browser lays the page out again only when this changes, not whenever
   the element under the pointer does -- which, once words belong to their
   element, is every paragraph the pointer crosses. Into out; how many. */
static inline int css_hover_reach(const csheet *s, const ddoc *d, int el, int *out, int cap) {
    int n = 0;
    for (int e = el; e >= 0 && e < d->count && n < cap; e = d->nodes[e].parent) {
        if (d->nodes[e].kind != DN_ELEMENT) continue;
        cmatch m;
        m.hover = e;
        m.focus = m.scope = 0;
        for (int k = 0; k < s->nsels; k++) {
            if (s->sels[k].pseudo != PS_HOVER) continue;
            if (css_part_matches(s, d, e, &s->sels[k], &m)) { out[n++] = e; break; }
        }
    }
    return n;
}

static inline int css_matches(const csheet *s, const ddoc *d, int el,
                              const crule *r, const cmatch *m) {
    int k = r->sel_n - 1;
    const csel *c = &s->sels[r->sel_at + k];
    if (!css_part_matches(s, d, el, c, m)) return 0;

    /* A nearer matching ancestor or sibling can fail the rest of the
       selector. Keep alternatives only for non-deterministic steps.
       Fixed storage and a visit budget bound repeated descendant chains. */
    int retry_at[DOM_DEPTH], retry_k[DOM_DEPTH], retries = 0;
    int at = el, remaining = DOM_NODES;
    while (k > 0) {
        int join = s->sels[r->sel_at + k].combinator;
        int sibling = join == CB_NEXT || join == CB_LATER;
        const csel *want = &s->sels[r->sel_at + k - 1];
        int candidate = at;
        for (;;) {
            candidate = sibling ? d->nodes[candidate].prev : d->nodes[candidate].parent;
            if (candidate < 0) break;
            if (--remaining < 0) return 0;
            if (sibling && d->nodes[candidate].kind != DN_ELEMENT) continue;
            if (css_part_matches(s, d, candidate, want, m)) break;
            if (join == CB_CHILD || join == CB_NEXT) { candidate = -1; break; }
        }
        if (candidate < 0) {
            if (!retries) return 0;
            k = retry_k[--retries];
            at = retry_at[retries];
            continue;
        }
        if (k > 1 && (join == CB_DESC || join == CB_LATER) && retries < DOM_DEPTH) {
            retry_k[retries] = k;
            retry_at[retries++] = candidate;
        }
        at = candidate;
        k--;
    }
    return 1;
}

/* --- applying ------------------------------------------------------------ */

/* A keyword that puts a property back where it starts, which for a grid's
   track lists and areas is none. bbc.com writes grid-template-rows: unset
   under a media query, and kept as a list it was one row 0 pixels high:
   every story card was 0 high and the next row of cards lay over it. */
static int css_reset_word(const char *v) {
    while (*v == ' ') v++;
    return w_starts_fold(v, "unset") || w_starts_fold(v, "initial") || w_starts_fold(v, "revert");
}

/* Where an item goes along one side of its cell or line, from one word of
   align-items, align-self, justify-items, justify-self or place-*: -1 for
   auto (the container's), stretch for normal and anything not known. */
static int css_place_word(const char *v) {
    if (w_starts_fold(v, "safe ")) v += 5;
    else if (w_starts_fold(v, "unsafe ")) v += 7;
    if (w_starts_fold(v, "auto")) return -1;
    if (w_starts_fold(v, "center")) return AI_CENTER;
    if (w_starts_fold(v, "flex-end") || w_starts_fold(v, "end") || w_starts_fold(v, "self-end")
        || w_starts_fold(v, "right")) return AI_END;
    if (w_starts_fold(v, "flex-start") || w_starts_fold(v, "start") || w_starts_fold(v, "self-start")
        || w_starts_fold(v, "left")) return AI_START;
    if (w_starts_fold(v, "baseline") || w_starts_fold(v, "first baseline")) return AI_BASELINE;
    return AI_STRETCH;
}

static inline void css_default_style(cstyle *st, int root_px) {
    /* Every field, since a style starts in whatever memory its caller had:
       box-sizing was never set here, so a box that said nothing about it was
       border-box whenever the last style in that place had been, and its
       padding counted or not by chance. */
    st->border_box = st->parent_border_box = 0;
    st->color = 0x1A1A1A;
    st->background = 0xFFFFFF;
    st->border_color = 0xD0D0D0;
    st->font_px = st->font_up = (short)root_px;
    st->bold = st->italic = st->mono = st->icon_font = 0;
    st->underline = st->strike = 0;
    st->display = st->display_up = D_INLINE;
    st->anim_name = 0;
    st->anim_len = st->anim_fill = st->anim_paused = st->anim_reverse = 0;
    st->anim_once = 1;
    st->opacity_pct = 100;
    st->op_hidden = 0;
    st->wbreak = 0;
    st->lspace = 0;
    st->text_shadow[0] = st->text_shadow[1] = (cshadow){0};
    st->col_n = st->col_w = 0;
    st->flex_dir = FD_ROW;
    st->justify = JC_START;
    st->align_items = AI_STRETCH;
    st->flex_wrap = 0;
    st->gap = st->row_gap = 0;
    st->grow = 0;
    st->align = A_LEFT;
    st->white = WS_NORMAL;
    st->balance = 0;
    st->list = LS_DISC;
    st->visible = 1;
    st->has_bg = 0;
    st->bg_a = 255;
    st->bg_raw = 0xFFFFFF;
    st->mt = st->mr = st->mb = st->ml = 0;
    st->pt = st->pr = st->pb = st->pl = 0;
    st->bt = st->br = st->bb = st->bl = 0;
    st->width = st->max_width = st->height = -1;
    st->min_width = st->min_height = st->max_height = -1;
    st->cb_h = -1;
    st->position = POS_STATIC;
    st->top = st->right_off = st->bottom = st->left = CSS_AUTO_OFF;
    st->line_h = 145;
    st->radius = 0;
    st->indent = 0;
    st->spacing = -1;
    st->collapse = 0;
    st->table_fixed = 0;
    st->valign = VA_BASELINE;
    st->clip = st->gone = 0;
    st->floated = st->clear = st->flow_root = st->cv_hidden = 0;
    st->masked = 0;
    st->obj_fit = st->image_blur = st->backdrop = 0;
    st->obj_pos = (cposition){50, 50, 1, 1};
    st->shadow = (cshadow){0};
    st->bg_img = 0;
    st->bg_grad = st->text_gradient = st->mask_grad = 0;
    st->bg_clip_text = 0;
    st->bg_mask = st->bg_fit = st->bg_rep = st->bg_swp = st->bg_shp = 0;
    st->bg_dx = st->bg_dy = 0;
    st->bg_sw = st->bg_sh = -1;
    st->bg_px = st->bg_py = 0;
    st->bg_ppx = st->bg_ppy = 1;
    st->ink_alpha = st->ink_alpha_up = 255;
    st->dark = st->dark_up = 0;
    st->color_up = st->color;
    st->background_up = st->background;
    st->tx_px = st->ty_px = st->tx_pct = st->ty_pct = 0;
    st->container_names = 0;
    st->container_width = 0;
    st->grid_cols = st->grid_areas = st->garea = st->grid_auto = 0;
    st->grid_rows = st->grid_auto_rows = 0;
    st->gflow_col = 0;
    st->gcol = st->gcol_s = st->gcol_e = 0;
    st->grid_row = st->grid_row_s = st->grid_row_e = st->gplace = 0;
    st->ttrans = 0;
    st->align_self = -1;
    st->justify_items = AI_STRETCH;
    st->justify_self = -1;
    st->fill = st->stroke = 0;
    st->fill_said = st->stroke_said = 0;
    st->z_set = st->isolate = 0;
    st->zidx = 0;
    st->line_clamp = 0;
    st->ellipsis = 0;
    st->order = 0;
    st->basis = -1;
    st->basis_pct = 0;
    st->shrink = 1;
    st->ratio_w = st->ratio_h = 0;
    st->ratio_up_w = st->ratio_up_h = 0;
    st->width_pct = 0;
    st->height_pct = 0;
    st->off_pct = 0;
    st->vars = -1;
    st->gspan = 0;
}

/* What passes from a parent to a child, which is a short list and not the
   whole style: a child does not inherit its parent's margins, and a browser
   that lets it produces a page of ever growing indents. */
static inline void css_inherit(cstyle *child, const cstyle *parent) {
    css_default_style(child, parent->font_px);
    child->color = parent->color;
    child->text_gradient = parent->text_gradient;
    child->font_px = child->font_up = parent->font_px;
    child->display_up = parent->display;
    child->parent_border_box = parent->border_box;
    child->ratio_up_w = parent->ratio_w;
    child->ratio_up_h = parent->ratio_h;
    child->bold = parent->bold;
    child->italic = parent->italic;
    child->mono = parent->mono;
    child->icon_font = parent->icon_font;
    child->align = parent->align;
    child->white = parent->white;
    child->balance = parent->balance;
    child->wbreak = parent->wbreak;
    child->lspace = parent->lspace;
    child->text_shadow[0] = parent->text_shadow[0];
    child->text_shadow[1] = parent->text_shadow[1];
    /* text-indent is inherited: the Sydney Morning Herald hides its name
       behind its masthead with -9999px on the link, and the words are in an
       h1 inside it, which drew them over the picture. */
    child->indent = parent->indent;
    child->list = parent->list;
    child->line_h = parent->line_h;
    child->visible = parent->visible;
    child->underline = parent->underline;
    child->background = parent->background;
    child->has_bg = 0;
    child->spacing = parent->spacing;
    child->collapse = parent->collapse;
    child->vars = parent->vars;
    child->ink_alpha = child->ink_alpha_up = parent->ink_alpha;
    child->dark = child->dark_up = parent->dark;
    child->color_up = parent->color;
    child->background_up = parent->background;
    child->ttrans = parent->ttrans;
    child->fill = parent->fill;
    child->fill_said = parent->fill_said;
    child->stroke = parent->stroke;
    child->stroke_said = parent->stroke_said;
}

/* One length of a translation: pixels and a percentage of the box, from a
   length, a percentage, or calc() of a sum of them. */
static inline const char *css_tlen(const char *v, int font_px, int root_px, int *px, int *pct) {
    *px = *pct = 0;
    while (*v == ' ') v++;
    int calc = w_starts_fold(v, "calc(");
    if (calc) v += 5;
    int sign = 1;
    for (;;) {
        while (*v == ' ') v++;
        if (*v == '-' && (v[1] < '0' || v[1] > '9') && v[1] != '.') { sign = -sign; v++; continue; }
        char tmp[32];
        int k = 0;
        while (*v && *v != ',' && *v != ')' && *v != ' ' && k < 31) tmp[k++] = *v++;
        tmp[k] = 0;
        clen L = css_len(tmp);
        if (L.unit == U_PCT) *pct += sign * L.v / 100;
        else if (L.unit != U_AUTO) *px += sign * css_px(L, font_px, root_px, 0);
        while (*v == ' ') v++;
        if (!calc) break;
        if (*v == '+') { sign = 1; v++; continue; }
        if (*v == '-') { sign = -1; v++; continue; }
        if (*v == ')') v++;
        break;
    }
    return v;
}

/* --- background pictures ------------------------------------------------------
 *
 * One URL and its position, size and repeat. The layout also reads a
 * stack of gradients from the same value. */

static inline clen css_len_at(const char *v, int font_px, int root_px, int pct_of);

/* Where a supported gradient starts in a value, any layer, or null. */
static inline const char *css_grad_in(const char *v) {
    int depth = 0;
    for (const char *q = v; *q; q++) {
        if (*q == '(') depth++;
        else if (*q == ')') depth--;
        else if (!depth && (q == v || q[-1] == ' ' || q[-1] == ',')
                 && (w_starts_fold(q, "linear-gradient(") || w_starts_fold(q, "radial-gradient(")
                     || w_starts_fold(q, "-webkit-linear-gradient(")))
            return q;
    }
    return 0;
}

/* Where url( starts in a value, any layer, or null (none, gradients alone). */
static inline const char *css_url_in(const char *v) {
    for (const char *q = v; *q; q++) {
        if (*q == '(') {                      /* a gradient's insides are not a url */
            if (q - v >= 3 && w_starts_fold(q - 3, "url")) return q - 3;
            int d = 1;
            q++;
            while (*q && d) { if (*q == '(') d++; else if (*q == ')') d--; if (d) q++; }
            if (!*q) return 0;
        }
    }
    return 0;
}

static inline int css_bg_repeat_of(const char *t) {
    if (w_starts_fold(t, "no-repeat")) return 1;
    if (w_starts_fold(t, "repeat-x")) return 2;
    if (w_starts_fold(t, "repeat-y")) return 3;
    return 0;
}

static inline int css_bg_is_repeat(const char *t) {
    return w_starts_fold(t, "no-repeat") || w_starts_fold(t, "repeat") || w_starts_fold(t, "space")
        || w_starts_fold(t, "round");
}

/* One position: a keyword or a length. Sets *v and *pct; 1 for x, 2 for y,
   3 for either (centre, a length), 0 for none of these. */
static inline int css_bg_one_pos(const char *t, int font_px, int root_px, short *v, unsigned char *pct) {
    if (w_starts_fold(t, "left")) { *v = 0; *pct = 1; return 1; }
    if (w_starts_fold(t, "right")) { *v = 100; *pct = 1; return 1; }
    if (w_starts_fold(t, "top")) { *v = 0; *pct = 1; return 2; }
    if (w_starts_fold(t, "bottom")) { *v = 100; *pct = 1; return 2; }
    if (w_starts_fold(t, "center")) { *v = 50; *pct = 1; return 3; }
    clen L = css_len_at(t, font_px, root_px, -1);
    if (L.unit == U_AUTO) return 0;
    if (L.unit == U_PCT) { *v = (short)(L.v / 100); *pct = 1; return 3; }
    int px = css_px(L, font_px, root_px, 0);
    *v = (short)(px < -4000 ? -4000 : px > 4000 ? 4000 : px);
    *pct = 0;
    return 3;
}

static inline cposition css_position(char tok[][48], int n, const cstyle *st, int root_px) {
    short x = 50, y = 50;
    unsigned char xp = 1, yp = 1;
    if (!n) return (cposition){0, 0, 1, 1};
    /* Three or four tokens pair offsets with the preceding edge. */
    if (n >= 3) {
        int axes = 0;
        for (int j = 0; j < n; j++) {
            short edge;
            unsigned char percent;
            int axis = css_bg_one_pos(tok[j], st->font_px, root_px, &edge, &percent);
            if (axis != 1 && axis != 2) continue;
            short off = 0;
            unsigned char rel = 1;
            if (j + 1 < n && !w_starts_fold(tok[j+1], "center") &&
                css_bg_one_pos(tok[j+1], st->font_px, root_px, &off, &rel) == 3) j++;
            else { off = 0; rel = 1; }
            if (edge) {
                if (rel) off = (short)(100 - off);
                else rel = 2; /* pixel inset from the far edge */
            }
            if (axis == 1) { x = off; xp = rel; }
            else { y = off; yp = rel; }
            axes |= axis;
        }
        if (axes) return (cposition){x, y, xp, yp};
    }
    short a = 0, b = 0;
    unsigned char ap = 1, bp = 1;
    int ka = css_bg_one_pos(tok[0], st->font_px, root_px, &a, &ap);
    int kb = n > 1 ? css_bg_one_pos(tok[1], st->font_px, root_px, &b, &bp) : 0;
    if (n == 1) {
        if (ka == 2) { y = a; yp = ap; }
        else if (ka) { x = a; xp = ap; }
    } else if (ka == 2 || kb == 1) {           /* written y first: top left */
        y = a; yp = ap;
        if (kb) { x = b; xp = bp; }
    } else {
        if (ka) { x = a; xp = ap; }
        if (kb) { y = b; yp = bp; }
    }
    return (cposition){x, y, xp, yp};
}

static inline void css_bg_pos(char tok[][48], int n, cstyle *st, int root_px) {
    cposition pos = css_position(tok, n, st, root_px);
    st->bg_px = pos.x; st->bg_ppx = pos.xp;
    st->bg_py = pos.y; st->bg_ppy = pos.yp;
}

static inline void css_bg_size(char tok[][48], int n, cstyle *st, int root_px) {
    st->bg_fit = 0;
    st->bg_dx = st->bg_dy = 0;
    st->bg_sw = st->bg_sh = -1;
    st->bg_swp = st->bg_shp = 0;
    if (n == 0) return;
    if (w_starts_fold(tok[0], "cover")) { st->bg_fit = 1; return; }
    if (w_starts_fold(tok[0], "contain")) { st->bg_fit = 2; return; }
    for (int k = 0; k < n && k < 2; k++) {
        clen L = css_len_at(tok[k], st->font_px, root_px, -1);
        short val = -1;
        unsigned char pct = 0;
        /* Keep affine percentage calculations until the painted box
           has a size. For example, calc(100% - 1rem) on a logo. */
        if (w_starts_fold(tok[k], "calc(") && L.unit == U_PX) {
            clen at100 = css_len_at(tok[k], st->font_px, root_px, 100);
            int offset = L.v / 100, slope = (at100.v - L.v) / 100;
            if (offset >= -4000 && offset <= 4000 && slope > 0 && slope <= 4000) {
                if (k == 0) st->bg_dx = (short)offset; else st->bg_dy = (short)offset;
                L.unit = U_PCT;
                L.v = slope * 100;
            }
        }
        if (L.unit == U_PCT) { val = (short)(L.v / 100); pct = 1; }
        else if (L.unit != U_AUTO) {
            int px = css_px(L, st->font_px, root_px, 0);
            val = (short)(px < 0 ? -1 : px > 4000 ? 4000 : px);
        }
        if (k == 0) { st->bg_sw = val; st->bg_swp = pct; }
        else { st->bg_sh = val; st->bg_shp = pct; }
    }
}

/* The pieces of a value up to its first layer's end, with a '/' a piece of
   its own however it was written ("center/cover"). */
static inline int css_bg_tokens(const char *v, char tok[][48], int max) {
    int n = 0, i = 0, depth = 0;
    while (v[i] && n < max) {
        while (v[i] == ' ' || v[i] == '\t' || v[i] == '\n' || v[i] == '\r') i++;
        if (!v[i] || (v[i] == ',' && !depth)) break;
        int k = 0;
        if (v[i] == '/') { tok[n][0] = '/'; tok[n][1] = 0; n++; i++; continue; }
        while (v[i] && (depth || (v[i] != ' ' && v[i] != '\t' && v[i] != '\n' && v[i] != '\r'
                                  && v[i] != ',' && v[i] != '/'))) {
            if (v[i] == '(') depth++;
            else if (v[i] == ')') depth--;
            if (k < 47) tok[n][k++] = v[i];
            i++;
        }
        tok[n][k] = 0;
        n++;
    }
    return n;
}

/* A single gradient supplies alpha independently of the background
   image. Never mistake one layer of a composite mask for the whole. */
static inline void css_mask_image(cstyle *st,const char *v,const char *url) {
    st->masked=url || !w_starts_fold(v,"none");
    st->mask_grad=0;
    if (url) { st->bg_img=url; st->bg_mask=1; return; }
    if (st->bg_mask) { st->bg_img=0; st->bg_mask=0; }
    if (!st->masked) return;
    const char *g=css_grad_in(v);
    if (!g) return;
    int depth=0;
    for (const char *p=v;*p;p++) {
        if (*p=='(') depth++;
        else if (*p==')') depth--;
        else if (!depth && (*p==',' || w_starts_fold(p,"luminance"))) return;
    }
    if (!depth) st->mask_grad=g;
}

/* A whole layer: background (the picture part of it) or mask. Its size,
   place and repeat are read from the layer the picture is in, which under a
   gradient laid over it is not the first. */
static inline void css_bg_layer(const char *v, cstyle *st, int mask, int root_px) {
    char tok[12][48];
    const char *from = v, *u0 = css_url_in(v);
    if (u0) {
        int depth = 0;
        for (const char *q = v; q < u0; q++) {
            if (*q == '(') depth++;
            else if (*q == ')') depth--;
            else if (*q == ',' && !depth) from = q + 1;
        }
    }
    int n = css_bg_tokens(from, tok, 12);
    char pos[4][48], size[2][48];
    int np = 0, ns = 0, in_size = 0, rep = 0;
    for (int i = 0; i < n; i++) {
        const char *t = tok[i];
        u32 c;
        if (t[0] == '/' && !t[1]) { in_size = 1; continue; }
        if (w_starts_fold(t, "url(") || w_starts_fold(t, "none") || w_starts_fold(t, "linear-gradient")
            || w_starts_fold(t, "radial-gradient") || w_starts_fold(t, "repeating-")
            || w_starts_fold(t, "conic-gradient") || w_starts_fold(t, "image-set")
            || w_starts_fold(t, "-webkit-")) continue;
        if (css_bg_is_repeat(t)) { rep = css_bg_repeat_of(t); continue; }
        if (w_starts_fold(t, "fixed") || w_starts_fold(t, "scroll") || w_starts_fold(t, "local")
            || w_starts_fold(t, "border-box") || w_starts_fold(t, "padding-box")
            || w_starts_fold(t, "content-box") || w_starts_fold(t, "text")
            || w_starts_fold(t, "no-clip") || w_starts_fold(t, "alpha")
            || w_starts_fold(t, "luminance") || w_starts_fold(t, "add")
            || w_starts_fold(t, "subtract") || w_starts_fold(t, "intersect")
            || w_starts_fold(t, "exclude") || w_starts_fold(t, "match-source")) continue;
        if (css_color(t, &c)) continue;
        if (in_size) { if (ns < 2) w_copy(size[ns++], 48, t, 48); }
        else if (np < 4) w_copy(pos[np++], 48, t, 48);
    }
    const char *u = css_url_in(v);
    if (mask) {
        css_mask_image(st,v,u);
    } else {
        if (!st->bg_mask) st->bg_img = u;
        st->bg_grad = css_grad_in(v);
        /* A background shorthand supplies the icon color. Its defaults
           must not overwrite the active mask's size or position. */
        if (st->bg_mask) return;
    }
    st->bg_rep = (unsigned char)rep;
    css_bg_pos(pos, np, st, root_px);
    css_bg_size(size, ns, st, root_px);
}

/* translate, translateX, translateY and translate3d, anywhere in the list. */
static inline void css_translate(const char *v, cstyle *st, int root_px) {
    for (const char *q = v; *q; q++) {
        if (!w_starts_fold(q, "translate")) continue;
        const char *a = q + 9;
        int which = 0;                                 /* both, x only, y only */
        if (w_lower(*a) == 'x') { which = 1; a++; }
        else if (w_lower(*a) == 'y') { which = 2; a++; }
        else if (w_starts_fold(a, "3d")) a += 2;
        if (*a != '(') continue;
        a++;
        int px, pct;
        a = css_tlen(a, st->font_px, root_px, &px, &pct);
        if (which == 2) { st->ty_px = (short)px; st->ty_pct = (short)pct; }
        else { st->tx_px = (short)px; st->tx_pct = (short)pct; }
        if (which == 0) {
            while (*a == ' ') a++;
            if (*a == ',') {
                a = css_tlen(a + 1, st->font_px, root_px, &px, &pct);
                st->ty_px = (short)px;
                st->ty_pct = (short)pct;
            }
        }
        q = a;
        if (!*q) break;
    }
}

/* --- calc() and its kin ---------------------------------------------------
 *
 * A length worked out when the page is laid out: calc() of sums and
 * products of lengths and numbers, and min(), max() and clamp(), which is
 * how a modern page says "as wide as the window but no wider than 1200px"
 * and "this big, growing with the window between these two". Each read as
 * nothing at all before, so the box took its default. */
typedef struct { const char *p; int font_px, root_px, pct_of, bad, depth; } ccalc;

static inline int css_calc_sum(ccalc *c, int *is_num);

static inline int css_calc_checked(ccalc *c, long long v) {
    if (v > 2147483647 || v < -2147483647) { c->bad = 1; return 0; }
    return (int)v;
}

static inline void css_calc_space(ccalc *c) { while (*c->p == ' ') c->p++; }

/* One operand; its value in pixels (hundredths of one), or a plain number
   (hundredths) when *is_num. */
static inline int css_calc_atom(ccalc *c, int *is_num) {
    css_calc_space(c);
    *is_num = 0;
    int fn = w_starts_fold(c->p, "calc(") ? 5 : w_starts_fold(c->p, "min(") ? 4
           : w_starts_fold(c->p, "max(") ? 4 : w_starts_fold(c->p, "clamp(") ? 6 : 0;
    if (fn || *c->p == '(') {
        int kind = fn == 5 || !fn ? 0 : w_lower(c->p[1]) == 'i' ? 1 : w_lower(c->p[1]) == 'a' ? 2 : 3;
        c->p += fn ? fn : 1;
        if (c->depth >= 48) { c->bad = 1; return 0; }
        c->depth++;
        int n = 0, vals[3] = { 0, 0, 0 }, best = 0;
        for (;;) {
            int in;
            int v = css_calc_sum(c, &in);
            if (n < 3) vals[n] = v;
            if (n && in != *is_num) c->bad = 1;
            if (!n || (kind == 1 ? v < best : v > best)) best = v;
            *is_num = in;
            n++;
            if (c->bad) break;
            css_calc_space(c);
            if (*c->p == ',') { c->p++; continue; }
            break;
        }
        if (*c->p == ')') c->p++; else c->bad = 1;
        c->depth--;
        if ((!kind && n != 1) || (kind == 3 && n != 3)) c->bad = 1;
        if (kind == 0) return vals[0];
        if (kind == 3) {                           /* clamp(lo, want, hi) */
            int v = vals[1];
            if (v > vals[2]) v = vals[2];
            if (v < vals[0]) v = vals[0];
            return v;
        }
        return best;
    }
    char tok[32];
    int k = 0;
    if (*c->p == '-' || *c->p == '+') tok[k++] = *c->p++;
    while (*c->p && k < 31 && ((*c->p >= '0' && *c->p <= '9') || *c->p == '.'
                               || (*c->p >= 'a' && *c->p <= 'z') || (*c->p >= 'A' && *c->p <= 'Z')
                               || *c->p == '%'))
        tok[k++] = *c->p++;
    tok[k] = 0;
    if (!k) { c->bad = 1; return 0; }
    clen L = css_len(tok);
    int unitless = 1;
    for (int i = 0; tok[i]; i++) if ((tok[i] >= 'a' && tok[i] <= 'z') || (tok[i] >= 'A' && tok[i] <= 'Z') || tok[i] == '%') unitless = 0;
    if (L.unit == U_AUTO) { c->bad = 1; return 0; }
    if (unitless) { *is_num = 1; return L.v; }
    if (L.unit == U_PCT) return c->pct_of >= 0 ? css_calc_checked(c, (long long)L.v * c->pct_of / 100) : 0;
    if (L.unit == U_EM || L.unit == U_REM)
        return css_calc_checked(c, (long long)L.v * (L.unit == U_EM ? c->font_px : c->root_px));
    if (L.unit == U_PX) return L.v;
    return css_px(L, c->font_px, c->root_px, c->pct_of) * 100;
}

static inline int css_calc_product(ccalc *c, int *is_num) {
    int v = css_calc_atom(c, is_num);
    for (;;) {
        css_calc_space(c);
        char op = *c->p;
        if (op != '*' && op != '/') return v;
        c->p++;
        int n2;
        int w = css_calc_atom(c, &n2);
        if (op == '*') {
            if (n2) v = css_calc_checked(c, (long long)v * w / 100);
            else if (*is_num) { v = css_calc_checked(c, (long long)w * v / 100); *is_num = 0; }
            else c->bad = 1;
        } else {
            if (n2 && w) v = css_calc_checked(c, (long long)v * 100 / w);
            else c->bad = 1;
        }
    }
}

static inline int css_calc_sum(ccalc *c, int *is_num) {
    int v = css_calc_product(c, is_num);
    for (;;) {
        css_calc_space(c);
        char op = *c->p;
        if (op != '+' && op != '-') return v;
        c->p++;
        int n2;
        int w = css_calc_product(c, &n2);
        if (*is_num != n2) c->bad = 1;
        v = css_calc_checked(c, (long long)v + (op == '+' ? w : -(long long)w));
    }
}

/* A length, with calc(), min(), max() and clamp() worked out: as a clen in
   pixels, or whatever css_len made of anything else. */
static inline clen css_len_at(const char *v, int font_px, int root_px, int pct_of) {
    while (*v == ' ') v++;
    if (w_starts_fold(v, "calc(") || w_starts_fold(v, "min(") || w_starts_fold(v, "max(")
        || w_starts_fold(v, "clamp(")) {
        ccalc c = { v, font_px, root_px, pct_of, 0, 0 };
        int is_num;
        int px = css_calc_atom(&c, &is_num);
        clen L;
        if (c.bad) { L.v = 0; L.unit = U_AUTO; return L; }
        L.v = px;
        L.unit = U_PX;
        return L;
    }
    return css_len(v);
}

/* One animation, with its name before or after its timing function.
   Skip lists and repeating or reversing effects rather than guessing
   which iteration or animation controls a property. */
static inline void css_animation_value(cstyle *st, const char *v) {
    st->anim_fill = st->anim_paused = st->anim_reverse = st->anim_len = 0;
    st->anim_once = 1;
    int pos[16], size[16], len = w_len(v);
    if (css_list_end(v,len,0,',') != len) return;
    int n = css_parts(v,len,pos,size,16);
    if (n >= 16) return;
    for (int i = 0; i < n; i++) {
        const char *p = v+pos[i];
        int k = size[i];
        if (css_named(p,k,"forwards") || css_named(p,k,"both")) st->anim_fill = 1;
        else if (css_named(p,k,"paused")) st->anim_paused = 1;
        else if (css_named(p,k,"infinite")) st->anim_once = 0;
        else if (css_named(p,k,"reverse") || css_named(p,k,"alternate") ||
                 css_named(p,k,"alternate-reverse")) st->anim_reverse = 1;
        else if (css_named(p,k,"none") || css_named(p,k,"normal") || css_named(p,k,"backwards") ||
                 css_named(p,k,"running") || css_named(p,k,"linear") || css_named(p,k,"ease") ||
                 css_named(p,k,"ease-in") || css_named(p,k,"ease-out") || css_named(p,k,"ease-in-out") ||
                 css_named(p,k,"step-start") || css_named(p,k,"step-end")) continue;
        else if ((*p >= '0' && *p <= '9') || *p == '.' || *p == '+' ||
                 (*p == '-' && k > 1 && (p[1] == '.' || (p[1] >= '0' && p[1] <= '9')))) {
            if (p[k-1] != 's' && !css_named(p,k,"1")) st->anim_once = 0;
        } else {
            int j = 0;
            while (j < k && css_ident(p[j])) j++;
            if (j == k && k <= 255) { st->anim_name = p; st->anim_len = (unsigned short)k; }
        }
    }
}

static inline void css_apply_v(int prop, const char *v, cstyle *st, int root_px, int pct_of);

static inline void css_apply(const csheet *s, const cdecl *dcl, cstyle *st,
                             int root_px, int pct_of) {
    css_apply_v(CSS_PROP(dcl->prop), s->text + dcl->value, st, root_px, pct_of);
}

static inline void css_apply_v(int prop, const char *v, cstyle *st, int root_px, int pct_of) {
    switch (prop) {
        case P_COLOR_SCHEME: {
            if (w_same_fold(v,"inherit") || w_same_fold(v,"unset")) { st->dark = st->dark_up; break; }
            if (w_same_fold(v,"normal") || w_same_fold(v,"initial")) { st->dark = 0; break; }
            int start[4], len[4], n = css_parts(v,w_len(v),start,len,4);
            int light = 0, dark = 0, only = 0;
            for (int i = 0; i < n; i++) {
                if (css_named(v + start[i],len[i],"light")) light++;
                else if (css_named(v + start[i],len[i],"dark")) dark++;
                else if (css_named(v + start[i],len[i],"only")) only++;
                else return;
            }
            /* The browser advertises a light preference. A dark-only
               subtree uses its own palette regardless of declaration order. */
            if (only <= 1 && (light || dark)) st->dark = dark && !light;
            break;
        }
        case P_COLOR:
            if (w_same_fold(v, "currentcolor")) break;
            /* bbc.com's links say unset, and kept the browser's blue: its logo,
               painted currentcolor, was blue boxes. */
            if (w_same_fold(v, "inherit") || w_same_fold(v, "unset")) {
                st->color = st->color_up;
                st->ink_alpha = st->ink_alpha_up;
                break;
            }
            if (w_same_fold(v, "initial")) { st->color = 0x1A1A1A; st->ink_alpha = 255; break; }
            if (css_color_at(v, &st->color, st->color_up, 0, st->dark)) {
                st->ink_alpha = (unsigned char)css_last_alpha;
                st->color = css_last_raw;
            }
            break;
        case P_BACKGROUND: {
            u32 c;
            st->bg_a = 255;
            /* Spotify's buttons say initial, which is transparent, and wore the
               browser's grey circle. */
            if (w_same_fold(v, "initial") || w_same_fold(v, "unset") || w_same_fold(v, "none")) {
                st->background = st->background_up;
                st->has_bg = 0;
                break;
            }
            if (w_same_fold(v, "currentcolor")) css_rgba_result(st->color, st->ink_alpha, &c);
            else if (!css_color_at(v, &c, st->color, 0, st->dark)) break;
            /* (Nearly) transparent is no background at all, and what shows is
               what is behind: the grey it took away was the backdrop its
               drawings were made on, and Spotify's grey cross was drawn on a
               white square. */
            if (css_last_alpha < 13) { st->background = st->background_up; st->has_bg = 0; break; }
            /* Partly see-through, it is laid over what is behind it rather
               than over white: Hugging Face's glow, 45% white on its dark
               hero, was a white box under its white words. */
            if (css_last_alpha < 255) {
                c = css_over(css_last_raw, css_last_alpha, st->background_up);
                st->bg_a = (unsigned char)css_last_alpha;
                st->bg_raw = css_last_raw;
            }
            st->background = c;
            st->has_bg = 1;
            break;
        }
        case P_BORDER_COLOR: css_color_at(v, &st->border_color, st->color, 0, st->dark); break;
        case P_BG_CLIP:
            st->bg_clip_text = w_same_fold(v, "text");
            break;
        case P_CONTAINER_NAME: case P_CONTAINER:
            st->container_names = css_reset_word(v) || w_same_fold(v, "none") ? 0 : v;
            if (prop == P_CONTAINER_NAME) break;
            while (*v && *v != '/') v++;
            if (*v) v++;
            while (*v == ' ') v++;
            /* fall through */
        case P_CONTAINER_TYPE:
            st->container_width = w_same_fold(v, "inline-size") || w_same_fold(v, "size");
            break;
        case P_DISPLAY:
            /* Not inherited, but it can be asked for: Apple's menu is a list
               of display: contents inside display: inherit inside display:
               inherit, its items laid out in the bar's row; read as blocks,
               they stood in a column as wide as the widest. Its first value,
               for initial and unset, is inline. */
            if (w_starts_fold(v, "inherit")) { st->display = st->display_up; break; }
            if (w_starts_fold(v, "initial") || w_starts_fold(v, "unset")) { st->display = D_INLINE; break; }
            /* The two-word form: the outside, then the inside. inline flex
               is inline-flex, block grid is grid; read by its first word,
               "inline flex" was inline and its row was laid out as words. */
            {
                const char *sp = v;
                while (*sp && *sp != ' ') sp++;
                const char *in = sp;
                while (*in == ' ') in++;
                int outer_inline = (int)(sp - v) == 6 && w_starts_fold(v, "inline");
                int outer_block = (int)(sp - v) == 5 && w_starts_fold(v, "block");
                if (*in && (outer_inline || outer_block)) {
                    st->flow_root = (unsigned char)w_starts_fold(in, "flow-root");
                    if (w_starts_fold(in, "flex")) st->display = outer_inline ? D_INLINE_FLEX : D_FLEX;
                    else if (w_starts_fold(in, "grid")) st->display = outer_inline ? D_INLINE_BLOCK : D_GRID;
                    else if (w_starts_fold(in, "table")) st->display = outer_inline ? D_INLINE_BLOCK : D_TABLE;
                    else if (w_starts_fold(in, "flow-root")) st->display = outer_inline ? D_INLINE_BLOCK : D_BLOCK;
                    else if (w_starts_fold(in, "list-item") || w_starts_fold(in, "flow list-item"))
                        st->display = outer_inline ? D_INLINE : D_LIST_ITEM;
                    else st->display = outer_inline ? D_INLINE : D_BLOCK;   /* flow */
                    break;
                }
            }
            st->flow_root = (unsigned char)w_starts_fold(v, "flow-root");
            if (w_starts_fold(v, "none")) st->display = D_NONE;
            else if (w_starts_fold(v, "inline-block")) st->display = D_INLINE_BLOCK;
            else if (w_starts_fold(v, "inline-flex")) st->display = D_INLINE_FLEX;
            /* What an inline-table holds goes in a cell it makes, which is an
               inline-block to everything here (a table element is laid out as
               a table whatever its display): CNN's ribbon of headlines, each an
               inline-table holding the headline and a "|" after it, ran its
               headlines together when this was a block table. */
            else if (w_starts_fold(v, "inline-table")) st->display = D_INLINE_BLOCK;
            else if (w_starts_fold(v, "inline-grid")) st->display = D_INLINE_BLOCK;
            else if (w_starts_fold(v, "inline")) st->display = D_INLINE;
            else if (w_starts_fold(v, "list-item")) st->display = D_LIST_ITEM;
            else if (w_starts_fold(v, "table-cell")) st->display = D_TABLE_CELL;
            else if (w_starts_fold(v, "table-row-group")
                     || w_starts_fold(v, "table-header-group")
                     || w_starts_fold(v, "table-footer-group")) st->display = D_TABLE_GROUP;
            else if (w_starts_fold(v, "table-row")) st->display = D_TABLE_ROW;
            else if (w_starts_fold(v, "table-column")) st->display = D_NONE;
            else if (w_starts_fold(v, "table-caption")) st->display = D_BLOCK;
            else if (w_starts_fold(v, "table")) st->display = D_TABLE;
            else if (w_starts_fold(v, "flex")) st->display = D_FLEX;
            else if (w_starts_fold(v, "grid")) st->display = D_GRID;
            else if (w_starts_fold(v, "contents")) st->display = D_CONTENTS;
            else st->display = D_BLOCK;
            break;

        case P_FLEX_DIR:
            if (w_starts_fold(v, "row-reverse")) st->flex_dir = FD_ROW_REVERSE;
            else if (w_starts_fold(v, "column-reverse")) st->flex_dir = FD_COLUMN_REVERSE;
            else if (w_starts_fold(v, "column")) st->flex_dir = FD_COLUMN;
            else st->flex_dir = FD_ROW;
            break;

        case P_JUSTIFY:
            if (w_starts_fold(v, "space-between")) st->justify = JC_BETWEEN;
            else if (w_starts_fold(v, "space-around")) st->justify = JC_AROUND;
            else if (w_starts_fold(v, "space-evenly")) st->justify = JC_EVENLY;
            else if (w_starts_fold(v, "center")) st->justify = JC_CENTER;
            else if (w_starts_fold(v, "flex-end") || w_starts_fold(v, "end")
                     || w_starts_fold(v, "right")) st->justify = JC_END;
            else st->justify = JC_START;
            break;

        case P_ALIGN_ITEMS:
            if (w_starts_fold(v, "center")) st->align_items = AI_CENTER;
            else if (w_starts_fold(v, "flex-end") || w_starts_fold(v, "end"))
                st->align_items = AI_END;
            else if (w_starts_fold(v, "flex-start") || w_starts_fold(v, "start"))
                st->align_items = AI_START;
            else if (w_starts_fold(v, "baseline")) st->align_items = AI_BASELINE;
            else st->align_items = AI_STRETCH;
            break;

        case P_FLEX_WRAP:
            st->flex_wrap = w_starts_fold(v, "wrap") ? 1 : 0;
            break;

        /* The space between columns and the space between rows are two
           things: gap is the rows' then the columns', or one for both. They
           were one, so a grid's row-gap: 24px widened its column gaps too,
           and bbc.com's twenty-four columns ran out past the grid's edge
           over the next column of stories. */
        case P_GAP: case P_ROW_GAP: case P_COL_GAP: {
            int st2[2], ln2[2];
            int np = css_parts(v, w_len(v), st2, ln2, 2);
            if (np <= 0) break;
            char one[64];
            int g[2];
            for (int k = 0; k < np; k++) {
                int n = ln2[k] < 63 ? ln2[k] : 63;
                for (int q = 0; q < n; q++) one[q] = v[st2[k] + q];
                one[n] = 0;
                clen L = css_len_at(one, st->font_px, root_px, pct_of);
                g[k] = css_px(L, st->font_px, root_px, pct_of);
                if (g[k] < 0) g[k] = 0;
            }
            if (prop == P_ROW_GAP) st->row_gap = (short)g[0];
            else if (prop == P_COL_GAP) st->gap = (short)g[0];
            else { st->row_gap = (short)g[0]; st->gap = (short)g[np - 1]; }
            break;
        }

        case P_FLEX: {
            /* grow, shrink and basis in one. flex: 1 is 1 1 0 -- every item
               starting from nothing and growing alike, which is how a page
               asks for columns of one width -- and read as flex-grow alone,
               each started from its own width and they came out as wide as
               what was in them. auto is 1 1 auto, none 0 0 auto, a length
               alone 1 1 that length. */
            const char *p = v;
            while (*p == ' ') p++;
            if (w_starts_fold(p, "none")) { st->grow = 0; st->shrink = 0; st->basis = -1; break; }
            if (w_starts_fold(p, "auto")) { st->grow = 1; st->shrink = 1; st->basis = -1; break; }
            if (w_starts_fold(p, "initial")) { st->grow = 0; st->shrink = 1; st->basis = -1; break; }
            int ps[3], pl[3];
            int np = css_parts(v, w_len(v), ps, pl, 3);
            int nums = 0, grow = 1, shrink = 1, basis = -2;
            for (int k = 0; k < np; k++) {
                const char *t = v + ps[k];
                int unitless = 1;
                for (int q = 0; q < pl[k]; q++)
                    if (!((t[q] >= '0' && t[q] <= '9') || t[q] == '.')) unitless = 0;
                if (unitless && nums < 2) {
                    int n = 0;
                    for (int q = 0; q < pl[k] && t[q] >= '0' && t[q] <= '9'; q++) n = n * 10 + (t[q] - '0');
                    if (nums == 0) grow = n; else shrink = n;
                    nums++;
                } else if (w_starts_fold(t, "auto") || w_starts_fold(t, "content")) {
                    basis = -1;
                } else {
                    char tmp[48];
                    int m = pl[k] < 47 ? pl[k] : 47;
                    for (int q = 0; q < m; q++) tmp[q] = t[q];
                    tmp[m] = 0;
                    clen L = css_len_at(tmp, st->font_px, root_px, pct_of);
                    int px = css_px(L, st->font_px, root_px, pct_of);
                    basis = px >= 0 ? px : -1;
                    st->basis_pct = (unsigned char)(L.unit == U_PCT);
                }
            }
            if (!nums && basis == -2) break;
            st->grow = (short)grow;
            st->shrink = (short)shrink;
            st->basis = (short)(basis == -2 ? 0 : basis);
            break;
        }
        case P_FLEX_BASIS: {
            const char *p = v;
            while (*p == ' ') p++;
            if (w_starts_fold(p, "auto") || w_starts_fold(p, "content")) { st->basis = -1; break; }
            clen L = css_len_at(p, st->font_px, root_px, pct_of);
            int px = css_px(L, st->font_px, root_px, pct_of);
            st->basis = (short)(px >= 0 ? px : -1);
            st->basis_pct = (unsigned char)(L.unit == U_PCT);
            break;
        }
        case P_FLEX_SHRINK: {
            int n = 0;
            for (const char *p = v; *p >= '0' && *p <= '9'; p++) n = n * 10 + (*p - '0');
            st->shrink = (short)n;
            break;
        }
        case P_ORDER: {
            const char *p = v;
            int neg = *p == '-', n = 0;
            if (neg) p++;
            while (*p >= '0' && *p <= '9') n = n * 10 + (*p++ - '0');
            st->order = (short)(neg ? -n : n);
            break;
        }
        /* Across a grid's cells, and both ways at once: place-items is the
           items' align then justify, one word for both. Without them every
           grid item was stretched across its cell. */
        case P_JUSTIFY_ITEMS: case P_JUSTIFY_SELF: case P_PLACE_ITEMS: case P_PLACE_SELF: {
            int st2[2], ln2[2];
            int np = css_parts(v, w_len(v), st2, ln2, 2);
            if (np <= 0) break;
            char one[2][32];
            for (int k = 0; k < np; k++) {
                int n = ln2[k] < 31 ? ln2[k] : 31;
                for (int q = 0; q < n; q++) one[k][q] = v[st2[k] + q];
                one[k][n] = 0;
            }
            int a = css_place_word(one[0]), j = css_place_word(one[np - 1]);
            if (prop == P_JUSTIFY_ITEMS) st->justify_items = (unsigned char)(a < 0 ? AI_STRETCH : a);
            else if (prop == P_JUSTIFY_SELF) st->justify_self = (signed char)a;
            else if (prop == P_PLACE_ITEMS) {
                st->align_items = (unsigned char)(a < 0 ? AI_STRETCH : a);
                st->justify_items = (unsigned char)(j < 0 ? AI_STRETCH : j);
            } else {
                st->align_self = (signed char)a;
                st->justify_self = (signed char)j;
            }
            break;
        }

        /* A gradient or a pattern (url()) is left to the drawing's own
           paint, which svg.h draws flat. */
        case P_FILL: case P_STROKE: {
            u32 c = 0;
            unsigned char said = 0;
            if (w_starts_fold(v, "none")) said = 2;
            else if (w_starts_fold(v, "currentcolor")) said = 3;
            else if (!w_starts_fold(v, "url(") && css_color_at(v, &c, st->color, 0, st->dark)) said = 1;
            if (!said) break;
            if (prop == P_FILL) { st->fill = c; st->fill_said = said; }
            else { st->stroke = c; st->stroke_said = said; }
            break;
        }

        case P_TEXT_OVERFLOW: st->ellipsis = (unsigned char)w_starts_fold(v, "ellipsis"); break;
        case P_OVERFLOW_WRAP:
            st->wbreak &= (unsigned char)~5;
            if (w_starts_fold(v, "anywhere")) st->wbreak |= 5;
            else if (w_starts_fold(v, "break-word")) st->wbreak |= 1;
            break;
        case P_LETTER_SPACING: {
            /* Capitals set apart and headings drawn tighter: a word's width
               is its letters' and this after each. */
            if (w_starts_fold(v, "normal")) { st->lspace = 0; break; }
            clen L = css_len_at(v, st->font_px, root_px, st->font_px);
            if (L.unit == U_AUTO) break;
            int px10 = L.unit == U_EM ? L.v * st->font_px / 10 : L.unit == U_REM ? L.v * root_px / 10 : L.v / 10;
            int px = px10 >= 0 ? (px10 + 5) / 10 : -((-px10 + 5) / 10);    /* to the nearest pixel */
            st->lspace = (short)(px < -20 ? -20 : (px > 40 ? 40 : px));
            break;
        }
        case P_COLUMN_COUNT: case P_COLUMN_WIDTH: case P_COLUMNS: {
            /* A number is a count and a length a width, in either order. */
            int ps[2], pl[2];
            int np = css_parts(v, w_len(v), ps, pl, 2);
            if (prop != P_COLUMNS) { ps[0] = 0; pl[0] = w_len(v); np = 1; }
            if (prop == P_COLUMN_COUNT || prop == P_COLUMNS) st->col_n = 0;
            if (prop == P_COLUMN_WIDTH || prop == P_COLUMNS) st->col_w = 0;
            for (int k = 0; k < np; k++) {
                char one[48];
                int m = pl[k] < 47 ? pl[k] : 47;
                for (int c = 0; c < m; c++) one[c] = v[ps[k] + c];
                one[m] = 0;
                if (w_starts_fold(one, "auto")) continue;
                int digits = 1;
                for (int c = 0; c < m; c++) if (!(one[c] >= '0' && one[c] <= '9')) digits = 0;
                if (digits && prop != P_COLUMN_WIDTH) {
                    int n = 0;
                    for (int c = 0; c < m && n < 100; c++) n = n * 10 + (one[c] - '0');
                    st->col_n = (short)(n > 16 ? 16 : n);
                } else if (prop != P_COLUMN_COUNT) {
                    clen L = css_len_at(one, st->font_px, root_px, pct_of);
                    int px = css_px(L, st->font_px, root_px, pct_of);
                    if (px > 0) st->col_w = (short)(px > 4000 ? 4000 : px);
                }
            }
            break;
        }
        case P_WORD_BREAK:
            if (w_starts_fold(v, "break-all") || w_starts_fold(v, "break-word")) st->wbreak |= 2;
            else st->wbreak &= (unsigned char)~2;
            break;

        case P_LINE_CLAMP: {
            const char *q = v;
            while (*q == ' ') q++;
            int k = 0;
            while (*q >= '0' && *q <= '9' && k < 1000) k = k * 10 + (*q++ - '0');
            st->line_clamp = (short)k;           /* none, or anything else, is 0 */
            break;
        }

        case P_ISOLATION: st->isolate = w_same_fold(v, "isolate"); break;
        case P_Z_INDEX: {
            const char *q = v;
            while (*q == ' ') q++;
            if (w_starts_fold(q, "calc(") || w_starts_fold(q, "min(") ||
                w_starts_fold(q, "max(") || w_starts_fold(q, "clamp(")) {
                ccalc c = { q, st->font_px, root_px, 0, 0, 0 };
                int number, z = css_calc_atom(&c, &number);
                css_calc_space(&c);
                if (!c.bad && !*c.p && number) {
                    /* Integer math functions round ties toward positive infinity. */
                    st->zidx = (int)(((long long)z + (z < 0 ? -49 : 50)) / 100);
                    st->z_set = 1;
                }
                break;
            }
            int neg = *q == '-';
            if (*q == '-' || *q == '+') q++;
            if (*q < '0' || *q > '9') { st->z_set = 0; st->zidx = 0; break; }   /* auto, or anything else */
            long z = 0;
            while (*q >= '0' && *q <= '9') { if (z < 1000000000) z = z * 10 + (*q - '0'); q++; }
            st->zidx = (int)(neg ? -z : z);
            st->z_set = 1;
            break;
        }

        case P_ALIGN_SELF:
            if (w_starts_fold(v, "center")) st->align_self = AI_CENTER;
            else if (w_starts_fold(v, "flex-end") || w_starts_fold(v, "end")) st->align_self = AI_END;
            else if (w_starts_fold(v, "flex-start") || w_starts_fold(v, "start")) st->align_self = AI_START;
            else if (w_starts_fold(v, "stretch")) st->align_self = AI_STRETCH;
            else if (w_starts_fold(v, "baseline")) st->align_self = AI_BASELINE;
            else st->align_self = -1;
            break;
        case P_TEXT_TRANSFORM:
            st->ttrans = (unsigned char)(w_starts_fold(v, "uppercase") ? 1 : w_starts_fold(v, "lowercase") ? 2
                       : w_starts_fold(v, "capitalize") ? 3 : 0);
            break;
        case P_ASPECT: {
            /* width / height, or one number over 1; auto alone is none.
               inherit is the parent's: Engadget's lead link keeps its
               holder's 16 / 9 so. */
            const char *p = v;
            st->ratio_w = st->ratio_h = 0;
            if (w_starts_fold(v, "inherit")) {
                st->ratio_w = st->ratio_up_w;
                st->ratio_h = st->ratio_up_h;
                break;
            }
            while (*p && !(*p >= '0' && *p <= '9')) p++;
            if (!*p) break;
            int a = 0, b = 100, fa = 0, fd = 0;
            while (*p >= '0' && *p <= '9') a = a * 10 + (*p++ - '0');
            if (*p == '.') { p++; while (*p >= '0' && *p <= '9') { if (fd < 2) { fa = fa * 10 + (*p - '0'); fd++; } p++; } }
            while (fd < 2) { fa *= 10; fd++; }
            a = a * 100 + fa;
            while (*p == ' ') p++;
            if (*p == '/') {
                p++;
                while (*p == ' ') p++;
                int bb = 0, fb = 0, fe = 0;
                while (*p >= '0' && *p <= '9') bb = bb * 10 + (*p++ - '0');
                if (*p == '.') { p++; while (*p >= '0' && *p <= '9') { if (fe < 2) { fb = fb * 10 + (*p - '0'); fe++; } p++; } }
                while (fe < 2) { fb *= 10; fe++; }
                b = bb * 100 + fb;
            }
            if (a > 0 && b > 0) { st->ratio_w = a; st->ratio_h = b; }
            break;
        }
        case P_FLEX_GROW: {
            /* flex-grow alone. */
            const char *p = v;
            while (*p == ' ') p++;
            if (w_starts_fold(p, "none")) { st->grow = 0; break; }
            if (w_starts_fold(p, "auto")) { st->grow = 1; break; }
            int n = 0, any = 0;
            while (*p >= '0' && *p <= '9') { n = n * 10 + (*p++ - '0'); any = 1; }
            st->grow = (short)(any ? n : 0);
            break;
        }
        case P_FONT_SIZE: {
            /* Relative to the parent's size, not to what an earlier rule made
               this one's: Python.org's h1 is 1.75em, and its slides' headings
               1.3125em, which came to 1.3125 of 1.75em, and the browser's own
               2em for an h1 doubled any em size a page gave one. */
            int up = st->font_up;
            if (w_starts_fold(v, "smaller")) { st->font_px = (short)(up * 5 / 6); break; }
            if (w_starts_fold(v, "larger")) { st->font_px = (short)(up * 6 / 5); break; }
            if (w_starts_fold(v, "inherit") || w_starts_fold(v, "unset")) { st->font_px = (short)up; break; }
            if (w_starts_fold(v, "initial")) { st->font_px = 16; break; }
            int kw = css_size_keyword(v, w_len(v));
            if (kw) { st->font_px = (short)kw; break; }
            clen L = css_len_at(v, up, root_px, up);
            int px = css_px(L, up, root_px, up);
            if (px > 0) st->font_px = (short)(px > 96 ? 96 : (px < 7 ? 7 : px));
            /* Nought is how a page hides the words in something it draws
               another way, and the gaps between inline-blocks. */
            else if (px == 0 && L.unit != U_AUTO) st->font_px = 0;
            break;
        }
        case P_FONT_WEIGHT: {
            if (w_starts_fold(v, "bold")) st->bold = 1;
            else if (w_starts_fold(v, "normal")) st->bold = 0;
            else if (v[0] >= '1' && v[0] <= '9') st->bold = (v[0] >= '6');
            break;
        }
        case P_FONT_STYLE:
            st->italic = (unsigned char)(w_starts_fold(v, "italic")
                                      || w_starts_fold(v, "oblique"));
            break;
        case P_FONT_FAMILY: {
            const char *family = v;
            while (css_space(*family) || *family == 39 || *family == 34) family++;
            st->icon_font = w_starts_fold(family, "material icons") || w_starts_fold(family, "material symbols");
            st->mono = 0;
            for (const char *q = v; *q; q++)
                if (w_lower(q[0]) == 'm' && w_lower(q[1]) == 'o'
                    && w_lower(q[2]) == 'n' && w_lower(q[3]) == 'o') { st->mono = 1; break; }
            break;
        }
        case P_TEXT_ALIGN:
            if (w_starts_fold(v, "center")) st->align = A_CENTER;
            else if (w_starts_fold(v, "right")) st->align = A_RIGHT;
            else if (w_starts_fold(v, "justify")) st->align = A_JUSTIFY;
            else st->align = A_LEFT;
            break;
        case P_TEXT_DECORATION:
            st->underline = (unsigned char)(w_starts_fold(v, "underline") != 0);
            st->strike = (unsigned char)(w_starts_fold(v, "line-through") != 0);
            if (w_starts_fold(v, "none")) { st->underline = 0; st->strike = 0; }
            break;
        case P_TEXT_WRAP: case P_WRAP_STYLE: case P_WRAP_MODE: {
            int balance = w_same_fold(v,"balance") || w_same_fold(v,"wrap balance") || w_same_fold(v,"balance wrap");
            int nowrap = w_same_fold(v,"nowrap");
            if (!balance && !nowrap && !w_same_fold(v,"wrap") && !w_same_fold(v,"auto") && !w_same_fold(v,"initial")) break;
            if (prop != P_WRAP_MODE) st->balance = balance;
            if (prop != P_WRAP_STYLE) {
                if (nowrap) st->white = st->white == WS_PRE_WRAP ? WS_PRE : WS_NOWRAP;
                else if (st->white == WS_NOWRAP) st->white = WS_NORMAL;
                else if (st->white == WS_PRE) st->white = WS_PRE_WRAP;
            }
            break;
        }
        case P_WHITE_SPACE:
            /* A value this does not know is dropped, as a browser drops it,
               leaving what was there: python.org follows pre-wrap with
               -moz-pre-wrap !important, and that read as normal ran the lines
               of its code together. pre-wrap and pre-line keep their line
               breaks and wrap as well; they were pre, which did not wrap. */
            if (w_same_fold(v, "pre")) st->white = WS_PRE;
            else if (w_same_fold(v, "pre-wrap") || w_same_fold(v, "break-spaces")) st->white = WS_PRE_WRAP;
            else if (w_same_fold(v, "pre-line")) st->white = WS_PRE_LINE;
            else if (w_same_fold(v, "nowrap")) st->white = WS_NOWRAP;
            else if (w_same_fold(v, "normal") || w_same_fold(v, "initial")) st->white = WS_NORMAL;
            break;
        case P_LIST_STYLE:
            if (w_starts_fold(v, "none")) st->list = LS_NONE;
            else if (w_starts_fold(v, "decimal")) st->list = LS_DECIMAL;
            else if (w_starts_fold(v, "circle")) st->list = LS_CIRCLE;
            else if (w_starts_fold(v, "square")) st->list = LS_SQUARE;
            else st->list = LS_DISC;
            break;
        case P_BOX_SIZING:
            st->border_box = w_same_fold(v, "inherit") ? st->parent_border_box
                                                      : w_starts_fold(v, "border-box");
            break;

        case P_FLOAT:
            if (w_starts_fold(v, "left") || w_starts_fold(v, "inline-start")) st->floated = 1;
            else if (w_starts_fold(v, "right") || w_starts_fold(v, "inline-end")) st->floated = 2;
            else st->floated = 0;
            break;
        case P_CLEAR:
            if (w_starts_fold(v, "both")) st->clear = 3;
            else if (w_starts_fold(v, "left") || w_starts_fold(v, "inline-start")) st->clear = 1;
            else if (w_starts_fold(v, "right") || w_starts_fold(v, "inline-end")) st->clear = 2;
            else st->clear = 0;
            break;
        case P_MASK: css_mask_image(st,v,css_url_in(v)); break;
        case P_MASK_LAYER: css_bg_layer(v, st, 1, root_px); break;
        case P_BG_LAYER: css_bg_layer(v, st, 0, root_px); break;
        case P_BG_IMAGE: {
            /* A mask's picture is the one a masked box draws. */
            const char *u = css_url_in(v);
            if (!st->bg_mask) st->bg_img = u;
            st->bg_grad = css_grad_in(v);
            break;
        }
        case P_BG_SIZE: {
            char tok[4][48];
            int n = css_bg_tokens(v, tok, 4);
            css_bg_size(tok, n, st, root_px);
            break;
        }
        case P_BG_POS: {
            char tok[4][48];
            int n = css_bg_tokens(v, tok, 4);
            css_bg_pos(tok, n, st, root_px);
            break;
        }
        case P_BG_REPEAT: st->bg_rep = (unsigned char)css_bg_repeat_of(v); break;
        case P_OBJECT_POS: {
            char tok[4][48];
            int n = css_bg_tokens(v, tok, 4);
            st->obj_pos = css_position(tok, n, st, root_px);
            break;
        }
        case P_TEXT_SHADOW:
        case P_BOX_SHADOW: {
            /* Two text layers (a crisp outline and a glow are common),
               or one outer box shadow. Text has no spread, so use that
               byte to defer currentColor until the cascade has finished. */
            int text = prop == P_TEXT_SHADOW;
            if (text && (w_same_fold(v, "inherit") || w_same_fold(v, "unset"))) break;
            cshadow parsed[2] = {{0}, {0}};
            for (int layer = 0; layer < (text ? 2 : 1); layer++) {
                char tok[6][48];
                int n = css_bg_tokens(v, tok, 6), count = 0, px[4] = {0}, color = 0;
                u32 rgba = 0xff000000u | st->color;
                if (n == 1 && (w_same_fold(tok[0], "none") || css_reset_word(tok[0]))) break;
                for (int i = 0; i < n; i++) {
                    u32 rgb;
                    if (w_same_fold(tok[i], "currentcolor")) {
                        if (color) return;
                        color = 1;
                        continue;
                    }
                    if (css_color_at(tok[i], &rgb, st->color, 0, st->dark)) {
                        if (color) return;
                        color = 2;
                        rgba = ((u32)css_last_alpha << 24) | (css_last_alpha < 255 ? css_last_raw : rgb);
                        continue;
                    }
                    clen len = css_len_at(tok[i], st->font_px, root_px, 0);
                    if (len.unit == U_AUTO || len.unit == U_PCT || count >= (text ? 3 : 4) ||
                        w_same_fold(tok[i], "inset")) return;
                    int size = css_px(len, st->font_px, root_px, 0);
                    int limit = text && count < 2 ? 127 : 96;
                    px[count++] = size < -limit ? -limit : size > limit ? limit : size;
                }
                if (count < 2 || px[2] < 0) return;
                parsed[layer] = (cshadow){rgba, px[0], px[1], text ? color != 2 : px[3], px[2]};
                if (!text || layer) break;
                int depth = 0;
                while (*v) {
                    if (*v == ',' && !depth) break;
                    if (*v == '(') depth++;
                    if (*v == ')' && depth) depth--;
                    v++;
                }
                if (!*v) break;
                v++;
            }
            if (text) {
                st->text_shadow[0] = parsed[0];
                st->text_shadow[1] = parsed[1];
            } else st->shadow = parsed[0];
            break;
        }
        case P_FILTER:
        case P_BACKDROP: {
            unsigned char *blur=prop==P_FILTER ? &st->image_blur : &st->backdrop;
            if (w_same_fold(v, "none")) *blur = 0;
            else if (w_starts_fold(v, "blur(")) {
                int px, pct;
                const char *end = css_tlen(v+5, st->font_px, root_px, &px, &pct);
                if (!pct && *end == ')' && !end[1] && px >= 0) *blur = px > 64 ? 64 : px;
            }
            break;
        }
        case P_OBJECT_FIT:
            st->obj_fit = w_starts_fold(v, "contain") ? 1 : w_starts_fold(v, "cover") ? 2
                        : w_starts_fold(v, "none") ? 3 : w_starts_fold(v, "scale-down") ? 4 : 0;
            break;
        case P_GRID_AREAS:
            st->grid_areas = w_starts_fold(v, "none") || css_reset_word(v) ? 0 : v;
            break;
        case P_GRID_AREA: {
            /* A name, or lines: row start / column start / row end /
               column end (lay_grid_parts). */
            int lines = (v[0] >= '0' && v[0] <= '9') || v[0] == '-';
            for (const char *q = v; *q; q++) if (*q == '/') lines = 1;
            st->gplace = lines ? v : 0;
            st->garea = lines || w_starts_fold(v, "auto") ? 0 : v;
            break;
        }
        case P_GRID_ROW:
            /* A later shorthand resets both earlier longhands, including
               a mobile row-start overridden by grid-row:auto on desktop. */
            st->grid_row_s = st->grid_row_e = 0;
            st->grid_row = v;
            break;
        case P_GRID_ROW_START:
            st->grid_row_s = v;
            break;
        case P_GRID_ROW_END:
            st->grid_row_e = v;
            break;
        case P_GRID_COLS:
            st->grid_cols = w_starts_fold(v, "none") || css_reset_word(v) ? 0 : v;
            break;
        case P_GRID_FLOW:
            st->gflow_col = (unsigned char)w_starts_fold(v, "column");
            break;
        case P_GRID_AUTO_COLS:
            st->grid_auto = w_starts_fold(v, "auto") || css_reset_word(v) ? 0 : v;
            break;
        case P_GRID_ROWS:
            st->grid_rows = w_starts_fold(v, "none") || css_reset_word(v) ? 0 : v;
            break;
        case P_GRID_AUTO_ROWS:
            st->grid_auto_rows = w_starts_fold(v, "auto") || css_reset_word(v) ? 0 : v;
            break;
        case P_GRID_COL_START:
            st->gcol_s = v;
            break;
        case P_GRID_COL_END:
            st->gcol_e = v;
            break;
        case P_GRID_COLUMN: {
            /* span N, or 1 / -1 for the whole row; a line number alone is
               one column, placed where the next free one is. The text is
               kept too, for a placement by line (lay_grid_place). */
            st->gcol_s = st->gcol_e = 0;
            st->gcol = v;
            st->gspan = 0;
            const char *q = v;
            while (*q == ' ') q++;
            if (w_starts_fold(q, "span")) {
                q += 4;
                while (*q == ' ') q++;
                int k = 0;
                while (*q >= '0' && *q <= '9') k = k * 10 + (*q++ - '0');
                st->gspan = (short)(k > 1 ? (k > 64 ? 64 : k) : 0);
                break;
            }
            for (const char *r = q; *r; r++) {
                if (*r != '/') continue;
                r++;
                while (*r == ' ') r++;
                if (r[0] == '-' && r[1] == '1') st->gspan = -1;
                else if (w_starts_fold(r, "span")) {
                    r += 4;
                    while (*r == ' ') r++;
                    int k = 0;
                    while (*r >= '0' && *r <= '9') k = k * 10 + (*r++ - '0');
                    st->gspan = (short)(k > 1 ? (k > 64 ? 64 : k) : 0);
                } else {
                    int a = 0, b = 0;
                    while (*q >= '0' && *q <= '9') a = a * 10 + (*q++ - '0');
                    while (*r >= '0' && *r <= '9') b = b * 10 + (*r++ - '0');
                    if (a > 0 && b > a + 1) st->gspan = (short)(b - a > 64 ? 64 : b - a);
                }
                break;
            }
            break;
        }
        case P_TRANSFORM:
            st->tx_px = st->ty_px = st->tx_pct = st->ty_pct = 0;
            css_translate(v, st, root_px);
            break;
        case P_POSITION:
            if (w_starts_fold(v, "absolute")) st->position = POS_ABSOLUTE;
            else if (w_starts_fold(v, "fixed")) st->position = POS_FIXED;
            else if (w_starts_fold(v, "relative")) st->position = POS_RELATIVE;
            else if (w_starts_fold(v, "sticky") || w_starts_fold(v, "-webkit-sticky")) st->position = POS_STICKY;
            else st->position = POS_STATIC;
            break;

        case P_VISIBILITY:
            st->visible = (unsigned char)(!w_starts_fold(v, "hidden"));
            break;
        case P_CONTENT_VIS:
            st->cv_hidden = (unsigned char)w_starts_fold(v, "hidden");
            break;
        case P_VALIGN:
            if (w_starts_fold(v, "top") || w_starts_fold(v, "text-top")) st->valign = VA_TOP;
            else if (w_starts_fold(v, "middle")) st->valign = VA_MIDDLE;
            else if (w_starts_fold(v, "bottom") || w_starts_fold(v, "text-bottom"))
                st->valign = VA_BOTTOM;
            else st->valign = VA_BASELINE;
            break;
        case P_TABLE_LAYOUT: st->table_fixed = w_same_fold(v, "fixed"); break;
        case P_SPACING: {
            clen L = css_len(v);
            int px = css_px(L, st->font_px, root_px, pct_of);
            st->spacing = (short)(px < 0 ? 0 : (px > 64 ? 64 : px));
            break;
        }
        case P_COLLAPSE:
            /* Collapsed borders share the line between two cells, which is
               no room between them (and one border, lay_table_rows);
               separate is the default's two pixels. */
            st->collapse = (unsigned char)w_starts_fold(v, "collapse");
            if (st->collapse) st->spacing = 0;
            break;
        case P_OVERFLOW:
            /* 1 hides what overflows; 2 would scroll it, which nothing
               inside a page does here (layout.h wraps a scrolling row). */
            st->clip = (unsigned char)(w_starts_fold(v, "hidden") || w_starts_fold(v, "clip") ? 1
                     : w_starts_fold(v, "auto") || w_starts_fold(v, "scroll") ? 2 : 0);
            break;
        case P_CLIP: {
            /* clip: rect(0 0 0 0), rect(1px, 1px, 1px, 1px) and clip-path:
               inset(50%) are the three spellings of the visually hidden
               pattern; anything else is a shape this does not draw anyway. */
            const char *q = v;
            while (*q == ' ') q++;
            if (w_starts_fold(q, "inset(50%") || w_starts_fold(q, "inset(100%")) st->gone = 1;
            if (w_starts_fold(q, "rect(")) {
                int big = 0;
                for (const char *r = q + 5; *r && *r != ')'; r++) {
                    if (*r < '0' || *r > '9') continue;
                    int num = 0;
                    while (*r >= '0' && *r <= '9') { if (num < 1000) num = num * 10 + (*r - '0'); r++; }
                    if (num > 1) big = 1;
                    r--;
                }
                if (!big) st->gone = 1;
            }
            break;
        }
        case P_ANIMATION: css_animation_value(st,v); break;
        case P_ANIM_NAME:
            st->anim_name = v;
            st->anim_len = w_len(v) <= 255 ? (unsigned short)w_len(v) : 0;
            break;
        case P_ANIM_FILL: st->anim_fill = w_same_fold(v,"both") || w_same_fold(v,"forwards"); break;
        case P_ANIM_COUNT: st->anim_once = w_same(v,"1"); break;
        case P_ANIM_STATE: st->anim_paused = w_same_fold(v,"paused"); break;
        case P_ANIM_DIRECTION: st->anim_reverse = !w_same_fold(v,"normal"); break;
        case P_OPACITY:
            /* Nothing composites, so anything close to invisible is treated
               as hidden and everything else as drawn. Noted apart from
               visibility and settled when every rule has been applied
               (layout.h, lay_style), so that a later rule's opacity: 1 undoes
               an earlier one's 0: Wikipedia's portal hides its languages
               with .js-enabled and shows them with .jsl10n-visible, and they
               stayed hidden. */
            /* Read as a number, a fifth or less: National Geographic's tint
               over its stories is opacity: .1, which the first digit missed,
               and it was drawn solid black over them. */
            {
                const char *q = v;
                while (*q == ' ') q++;
                int whole = 0, frac = 0, scale = 1, any = 0;
                while (*q >= '0' && *q <= '9') { whole = whole * 10 + (*q++ - '0'); any = 1; if (whole > 1000) whole = 1000; }
                if (*q == '.') {
                    q++;
                    while (*q >= '0' && *q <= '9') { if (scale < 1000) { frac = frac * 10 + (*q - '0'); scale *= 10; } q++; any = 1; }
                }
                int hundredths = whole * 100 + frac * 100 / scale;     /* the value, times a hundred */
                if (*q == '%') hundredths /= 100;
                if (any) {
                    st->opacity_pct = hundredths>100 ? 100 : hundredths;
                    st->op_hidden = (unsigned char)(hundredths < 20);
                }
            }
            break;
        case P_LINE_HEIGHT: {
            /* calc() and its kin too, a number being so many of the font size
               as a plain number is: Tailwind 4 writes calc(2.5 / 2.25) for a
               36px heading's 40px, and read as a length the lines of Hugging
               Face's heading stood twice as far apart as Chromium has them. */
            const char *t = v;
            while (*t == ' ') t++;
            if (w_starts_fold(t, "calc(") || w_starts_fold(t, "min(") || w_starts_fold(t, "max(")
                || w_starts_fold(t, "clamp(")) {
                ccalc c = { t, st->font_px, root_px, st->font_px, 0, 0 };
                int is_num;
                int r = css_calc_atom(&c, &is_num);
                css_calc_space(&c);
                if (c.bad || *c.p || r < 0) break;
                if (is_num) st->line_h = (short)(r < 300 ? r : 300);
                else if (st->font_px > 0) {
                    int lh = r / st->font_px;
                    st->line_h = (short)(lh > 300 ? 300 : lh);
                }
                if (st->line_h < 90) st->line_h = 90;
                break;
            }
            clen L = css_len(v);
            if (L.unit == U_PCT) st->line_h = (short)(L.v / 100);
            else if (L.unit == U_PX && L.v > 400)
                st->line_h = (short)(st->font_px > 0 ? L.v * 100 / (st->font_px * 100) : 145);
            /* A length in rem or the window's units is a length, not so many
               of the font size: Tailwind 4 gives a 36px heading 2.5rem, which
               read as 2.5 times the font set Hugging Face's two lines 85
               pixels apart. An em is so many of the font size either way. */
            else if ((L.unit == U_REM || L.unit == U_VW || L.unit == U_VH) && st->font_px > 0) {
                int px = css_px(L, st->font_px, root_px, -1);
                if (px > 0) st->line_h = (short)(px * 100 / st->font_px);
            }
            else if (L.unit != U_AUTO) st->line_h = (short)(L.v);   /* a number, or ems */
            if (st->line_h < 90) st->line_h = 90;
            if (st->line_h > 300) st->line_h = 300;
            break;
        }
        default: {
            clen L = css_len_at(v, st->font_px, root_px, pct_of);
            int px = css_px(L, st->font_px, root_px, pct_of);
            short *slot = 0;
            switch (prop) {
                case P_MARGIN_T: slot = &st->mt; break;
                case P_MARGIN_R: slot = &st->mr; break;
                case P_MARGIN_B: slot = &st->mb; break;
                case P_MARGIN_L: slot = &st->ml; break;
                case P_PADDING_T: slot = &st->pt; break;
                case P_PADDING_R: slot = &st->pr; break;
                case P_PADDING_B: slot = &st->pb; break;
                case P_PADDING_L: slot = &st->pl; break;
                case P_BORDER_T: slot = &st->bt; break;
                case P_BORDER_R: slot = &st->br; break;
                case P_BORDER_B: slot = &st->bb; break;
                case P_BORDER_L: slot = &st->bl; break;
                case P_WIDTH: slot = &st->width; break;
                case P_MAX_WIDTH: slot = &st->max_width; break;
                case P_MIN_WIDTH: slot = &st->min_width; break;
                case P_MIN_HEIGHT: slot = &st->min_height; break;
                case P_MAX_HEIGHT: slot = &st->max_height; break;
                case P_TOP: slot = &st->top; break;
                case P_RIGHT: slot = &st->right_off; break;
                case P_BOTTOM: slot = &st->bottom; break;
                case P_LEFT: slot = &st->left; break;
                case P_HEIGHT: slot = &st->height; break;
                case P_RADIUS: slot = &st->radius; break;
                case P_TEXT_INDENT: slot = &st->indent; break;
                default: break;
            }
            if (!slot) break;
            if (prop == P_WIDTH) st->width_pct = (unsigned char)(L.unit == U_PCT);
            if (prop == P_HEIGHT) st->height_pct = (unsigned char)(L.unit == U_PCT);

            /* A percentage height is a percentage of the containing
               block's height, and in one pass down the tree that height is
               not known -- the box being measured is part of what decides
               it. CSS says such a height is auto, and auto is also the only
               answer available here.

               Resolved against the width instead, which is what this did,
               `.mw-logo{height:100%}` came out as tall as the column was
               wide. The logo is at the top of the page, so everything after
               it -- the whole article -- was laid out below the bottom of
               the window, and what was on screen was a blank page with one
               link at the top of it.

               Except where the parent was given a height of its own, which
               is then known before anything inside it is laid out: a logo
               at 100% of a 26 pixel heading is 26 pixels, and as auto it was
               drawn as wide as the page and as tall as its proportions made
               that. */
            if (L.unit == U_PCT) {
                if (prop == P_HEIGHT || prop == P_MIN_HEIGHT || prop == P_MAX_HEIGHT) {
                    *slot = css_parent_h > 0 ? (short)(L.v / 100 * css_parent_h / 100) : -1;
                    break;
                }
                /* Of the containing box's height too: known when the parent
                   was given one, or once the box is laid out, when what took
                   it is laid out again (layout.h, lay_block's second look).
                   As auto, Debian's download button, top: 82% of its
                   picture, sat at the picture's top over the words above. */
                if (prop == P_TOP || prop == P_BOTTOM) {
                    *slot = css_parent_h > 0 ? (short)(L.v / 100 * css_parent_h / 100) : CSS_AUTO_OFF;
                    st->off_pct = 1;
                    break;
                }
            }

            if (prop >= P_BORDER_T && prop <= P_BORDER_L) {
                /* Width, style and colour can appear in any order. */
                int start[4], size[4], hidden = 0;
                int count = css_parts(v, w_len(v), start, size, 4);
                px = 1;
                for (int q = 0; q < count; q++) {
                    const char *part = v + start[q];
                    u32 color;
                    if (w_starts_fold(part, "none") || w_starts_fold(part, "hidden")) hidden = 1;
                    else if (w_starts_fold(part, "medium")) px = 2;
                    else if (w_starts_fold(part, "thick")) px = 4;
                    else if (css_color_at(part, &color, st->color, 0, st->dark)) st->border_color = color;
                    else {
                        clen width = css_len(part);
                        if (width.unit != U_AUTO)
                            px = css_px(width, st->font_px, root_px, pct_of);
                    }
                }
                if (hidden) px = 0;
            }
            /* The four offsets are not lengths like the others.
             *
               `auto` is not zero for them -- an absolute box with neither a
               top nor a bottom stays where the flow would have put it --
               and a negative one is ordinary rather than a mistake, because
               half the centring on the web is `left: 50%` with a negative
               margin to match. So they keep their sign and their auto,
               where every other length here clamps both away. */
            /* And margins the same way: a negative margin is how a row
               reaches into its container's padding and how a sidebar is
               pulled back over the column it floated after, and clamping it
               to nothing put both somewhere else. Auto is kept apart from
               every number, which is what centring needs. */
            if ((prop >= P_TOP && prop <= P_LEFT) || prop == P_TEXT_INDENT
                || (prop >= P_MARGIN_T && prop <= P_MARGIN_L)) {
                if (L.unit == U_AUTO) { *slot = CSS_AUTO_OFF; break; }
                if (px < -4000) px = -4000;
                if (px > 4000) px = 4000;
                *slot = (short)px;
                break;
            }

            if (px < -1) px = -1;
            if (px > 4000) px = 4000;
            *slot = (short)px;
            break;
        }
    }
}

/* --- finding the rules that could match ----------------------------------
 *
 * Walking every rule for every element is the obvious way and it is far too
 * slow: a real page is ten thousand nodes and a real sheet is a few thousand
 * rules, which is tens of millions of compound comparisons for one layout,
 * and the layout runs again on every resize.
 *
 * So the rules are filed under the one thing their rightmost part insists
 * on: an id, or a class, or an element name. An element then only looks at
 * the rules filed under its own id, its own classes and its own name, plus
 * the few that insist on nothing. That is the whole of the trick and it
 * turns the tens of millions into tens. */

/* Classes and ids hash into this many chains. At 512 a page with
   thousands of classes, CNN's or any built on utility classes, filed the
   rules of dozens of unrelated classes in each chain, and an element walked
   all of them for each of its own classes: half of CNN's time went in
   matching rules that could never apply. */
#define CSS_BUCKETS 8192
/* How many rules have been tried against an element, for a test to read. */
static int css_tries;

/* What an element's ancestors are, as five hundred and twelve bits: two for
 * each tag, id and class above it. (A hundred and twenty eight filled up on a
 * page whose elements sit under dozens of classes: CNN's cards, each under
 * sixty, had nearly every bit set, and the 1500 rules ending in .card__label
 * were each walked for every card.)
 *
 * The index finds the rules whose last part could be this element, and for
 * most pages that is enough. It is not enough for a sheet whose rules share
 * a last part and differ in what they want above it -- forty rules of the
 * form ".section-n .item .link" all filed under "link" -- because every link
 * then walked up its ancestors forty times to find out which section it was
 * in. Each rule carries the bits of everything its other parts insist on, and
 * a rule wanting a bit the element's ancestors do not have cannot match and is
 * not walked. Bits can collide, so a rule that passes is still walked; one
 * that fails is certain to have failed. */
#define CSS_BLOOM_W 8
typedef struct { unsigned long long w[CSS_BLOOM_W]; } cbloom;

/* Whether `need` wants a bit `have` lacks. */
static inline int css_bloom_lacks(const cbloom *need, const cbloom *have) {
    unsigned long long miss = 0;
    for (int k = 0; k < CSS_BLOOM_W; k++) miss |= need->w[k] & ~have->w[k];
    return miss != 0;
}

static inline unsigned css_fnv(const char *p, int n) {
    unsigned h = 2166136261u;
    for (int i = 0; i < n; i++) { h ^= (unsigned char)p[i]; h *= 16777619u; }
    return h;
}

static inline void css_bloom_add(cbloom *b, unsigned h) {
    unsigned a = h & (CSS_BLOOM_W * 64 - 1), c = (h >> 9) & (CSS_BLOOM_W * 64 - 1);
    b->w[a >> 6] |= 1ull << (a & 63);
    b->w[c >> 6] |= 1ull << (c & 63);
}

/* The keys, kept apart so a class named like a tag number is not the tag. */
static inline unsigned css_key_tag(int tag)               { return (unsigned)(tag + 1) * 2654435761u; }
static inline unsigned css_key_id(const char *p, int n)   { return css_fnv(p, n) ^ 0x5BD1E995u; }
static inline unsigned css_key_cls(const char *p, int n)  { return css_fnv(p, n); }

typedef struct {
    int by_tag[T_COUNT];
    int by_key[CSS_BUCKETS];
    int universal;
    /* The rules for ::before and ::after, chained apart, so an element's own
       matching never walks them (lay_generated asks for them). */
    int pe_by_tag[T_COUNT];
    int pe_by_key[CSS_BUCKETS];
    int pe_universal;
    int npe;
    int next[CSS_RULES];
    cbloom need[CSS_RULES];   /* what a rule's other parts want above it */
} cindex;

static inline unsigned css_hash(const char *s) {
    unsigned h = 2166136261u;
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h & (CSS_BUCKETS - 1);
}

static inline void css_index(const csheet *s, cindex *x) {
    for (int i = 0; i < T_COUNT; i++) x->by_tag[i] = x->pe_by_tag[i] = -1;
    for (int i = 0; i < CSS_BUCKETS; i++) x->by_key[i] = x->pe_by_key[i] = -1;
    x->universal = x->pe_universal = -1;
    x->npe = 0;

    /* Backwards, so each chain comes out in source order and the cascade
       below sees the rules in the order they were written. */
    for (int r = s->nrules - 1; r >= 0; r--) {
        const crule *rule = &s->rules[r];
        const csel *c = &s->sels[rule->sel_at + rule->sel_n - 1];
        int *keys = rule->pe ? x->pe_by_key : x->by_key, *tags = rule->pe ? x->pe_by_tag : x->by_tag;
        int *head;
        if (c->id >= 0) head = &keys[css_hash(s->text + c->id)];
        else if (c->ncls > 0 && c->cls[0] >= 0)
            head = &keys[css_hash(s->text + c->cls[0])];
        else if (c->tag >= 0) head = &tags[c->tag];
        else head = rule->pe ? &x->pe_universal : &x->universal;
        if (rule->pe) x->npe++;
        x->next[r] = *head;
        *head = r;

        /* Every part but the last has to be matched by an ancestor, by a
           child or a descendant join alike. */
        cbloom *b = &x->need[r];
        for (int k = 0; k < CSS_BLOOM_W; k++) b->w[k] = 0;
        for (int k = 0; k < rule->sel_n - 1; k++) {
            const csel *p = &s->sels[rule->sel_at + k];
            /* Only a part that is an ancestor of the element: one with a
               child or descendant join somewhere to its right. A sibling is
               not one, and requiring it among the ancestors refused every
               element the rule was for. */
            int anc = 0;
            for (int j = k + 1; j < rule->sel_n; j++) {
                int cb = s->sels[rule->sel_at + j].combinator;
                if (cb == CB_DESC || cb == CB_CHILD) anc = 1;
            }
            if (!anc) continue;
            if (p->tag >= 0) css_bloom_add(b, css_key_tag(p->tag));
            if (p->id >= 0) {
                const char *v = s->text + p->id;
                css_bloom_add(b, css_key_id(v, w_len(v)));
            }
            for (int i = 0; i < p->ncls; i++) {
                if (p->cls[i] < 0) continue;          /* an attribute, not a class */
                const char *v = s->text + p->cls[i];
                css_bloom_add(b, css_key_cls(v, w_len(v)));
            }
        }
    }
}

/* --- the cascade --------------------------------------------------------- */

#define CSS_HITS 192

typedef struct {
    int rule;
    int spec;
    int order;
    int layer;
} chit;

/* Whether a applies after b, so wins: a later layer (or none), then more
   specific, then written later. */
static inline int css_hit_after(const chit *a, const chit *b) {
    if (a->layer != b->layer) return a->layer > b->layer;
    if (a->spec != b->spec) return a->spec > b->spec;
    return a->order > b->order;
}

static inline void css_collect_chain(const csheet *s, const cindex *x,
                                     const ddoc *d, int el, int head,
                                     const cmatch *m, const cbloom *anc,
                                     chit *hits, int *n, int pe) {
    for (int r = head; r >= 0; r = x->next[r]) {
        if (*n >= CSS_HITS) return;
        if (s->rules[r].pe != pe) continue;
        if (anc && css_bloom_lacks(&x->need[r], anc))
            continue;                          /* wants an ancestor there is not */
        const crule *rule = &s->rules[r];
        if (css_view_h>0) {
            if (css_view_h<rule->mq_shortest || css_view_h>rule->mq_tallest) continue;
            if (rule->mq_orientation & (css_view_w+css_mq_extra>css_view_h ? 1 : 2)) continue;
        }
        if (rule->mq_lo >= 0 && css_view_w > 0 && css_view_w + css_mq_extra < rule->mq_lo) continue;
        if (rule->mq_hi >= 0 && css_view_w > 0 && css_view_w + css_mq_extra > rule->mq_hi) continue;
        css_tries++;
        if (!css_matches(s, d, el, rule, m)) continue;
        hits[*n].rule = r;
        hits[*n].spec = rule->spec;
        hits[*n].order = rule->order;
        hits[*n].layer = rule->layer;
        (*n)++;
    }
}

/* A box the layout made for an element's ::before (1) or ::after (2), or 0
   (layout.h, lay_generated: an element of no tag named so, its host's first
   or last child). */
static inline int css_pseudo_node(const ddoc *d, int el) {
    const dnode *x = &d->nodes[el];
    if (x->kind != DN_ELEMENT || x->tag != T_OTHER || x->text < 0) return 0;
    const char *nm = d->arena + x->text;
    if (nm[0] != ':' || nm[1] != ':') return 0;
    return w_same(nm, "::before") ? 1 : w_same(nm, "::after") ? 2 : 0;
}

/* Every rule for an element's ::before or ::after (pe 1 or 2), or for the
   element itself (0), in the order they should be applied. */
static inline int css_collect_pe(const csheet *s, const cindex *x, const ddoc *d,
                                 int el, int pe, const cmatch *m, const cbloom *anc,
                                 chit *hits) {
    int n = 0;
    const int *keys = pe ? x->pe_by_key : x->by_key, *tags = pe ? x->pe_by_tag : x->by_tag;
    if (pe && !x->npe) return 0;
    css_collect_chain(s, x, d, el, pe ? x->pe_universal : x->universal, m, anc, hits, &n, pe);
    int tag = d->nodes[el].tag;
    if (tag > 0 && tag < T_COUNT)
        css_collect_chain(s, x, d, el, tags[tag], m, anc, hits, &n, pe);

    const char *id = dom_attr(d, el, "id");
    if (id && *id)
        css_collect_chain(s, x, d, el, keys[css_hash(id)], m, anc, hits, &n, pe);

    const char *cl = dom_attr(d, el, "class");
    if (cl) {
        /* Hash the complete token, exactly as css_index hashed the
           decoded selector. Utility classes can include a whole grid. */
        int i = 0;
        while (cl[i]) {
            while (cl[i] == ' ' || cl[i] == '\t' || cl[i] == '\n'
                   || cl[i] == '\r') i++;
            if (!cl[i]) break;
            int start = i;
            while (cl[i] && cl[i] != ' ' && cl[i] != '\t' && cl[i] != '\n'
                   && cl[i] != '\r') i++;
            unsigned key = css_key_cls(cl + start, i - start) & (CSS_BUCKETS - 1);
            css_collect_chain(s, x, d, el, keys[key], m, anc, hits, &n, pe);
        }
    }

    /* Insertion sort: n is small, and it is stable, which matters because
       two rules of equal specificity have to stay in source order. */
    for (int i = 1; i < n; i++) {
        chit h = hits[i];
        int j = i - 1;
        while (j >= 0 && css_hit_after(&hits[j], &h)) {
            hits[j + 1] = hits[j];
            j--;
        }
        hits[j + 1] = h;
    }
    return n;
}

/* Every rule that applies to this element, in the order they should be
   applied: weaker specificity first, and among equals the one written
   later wins, which is what "later in the sheet" means. A box made for a
   ::before or ::after takes its host's rules for that pseudo-element, and
   none of the rules for elements (a * does not reach it, as in a browser). */
static inline int css_collect(const csheet *s, const cindex *x, const ddoc *d,
                              int el, const cmatch *m, const cbloom *anc,
                              chit *hits) {
    int pe = css_pseudo_node(d, el);
    if (pe) {
        int host = d->nodes[el].parent;
        if (host < 0) return 0;
        return css_collect_pe(s, x, d, host, pe, m, anc, hits);
    }
    return css_collect_pe(s, x, d, el, 0, m, anc, hits);
}

/* What the browser dresses a page in that has no rules of its own: a quote
   set off by a rule at its side and code on a grey card. A page with a
   sheet is drawn as it says, without them, as a browser draws it: the
   card's background stayed under Python.org's slides, whose sheet takes a
   pre's margins and padding away and gives it no background, and the code
   was drawn on a light card over the dark slide. Parsed after the browser's
   own sheet and before the page's (browser.c build, plain_at and
   plain_end), and passed over by lay_style when the page has rules. */
static const char CSS_UA_PLAIN[] =
    "blockquote{margin:0.9em 0;padding-left:1em;border-left:3px #d6d6d6;color:#555}"
    "pre{padding:10px 12px;background:#f6f7f9;border-radius:6px;color:#222}";

/* --- what the browser itself says about each element ----------------------
 *
 * Written as a style sheet rather than as a switch, because it is one, and
 * because a page's own rules then beat it by the ordinary cascade rather
 * than by a special case. A user agent sheet loses every tie by being
 * parsed first, which is exactly right: a page that says its headings are
 * small means it. */
static const char CSS_UA[] =
    "html,body{display:block;margin:0;padding:0}"
    "body{padding:0 2px}"
    "div,section,article,main,aside,nav,header,footer,figure,figcaption,"
    "hgroup,form,dl,dt,fieldset,address{display:block}"
    "p{display:block;margin:0.85em 0}"
    /* Obsolete since 1999 and on the front page of Google. It is a
       block that centres what is in it, and the centring is inherited
       by everything inside, which is the whole of what it does. */
    "center{display:block;text-align:center}"
    "h1{display:block;font-size:2em;font-weight:bold;margin:0.55em 0 0.4em}"
    "h2{display:block;font-size:1.5em;font-weight:bold;margin:0.7em 0 0.35em}"
    "h3{display:block;font-size:1.22em;font-weight:bold;margin:0.8em 0 0.3em}"
    "h4{display:block;font-size:1.05em;font-weight:bold;margin:0.9em 0 0.3em}"
    "h5,h6{display:block;font-weight:bold;margin:1em 0 0.3em}"
    "h6{font-size:0.9em}"
    "ul,ol{display:block;margin:0.7em 0;padding-left:1.8em}"
    "li{display:list-item;margin:0.25em 0}"
    "ol{list-style-type:decimal}"
    "dd{display:block;margin-left:1.8em}"
    "blockquote{display:block;margin:0.9em 40px}"
    "pre{display:block;white-space:pre;font-family:monospace;margin:0.9em 0}"
    "code,kbd,samp,tt{font-family:monospace;font-size:0.93em}"
    "b,strong{font-weight:bold}"
    "i,em{font-style:italic}"
    "small{font-size:0.86em}"
    "a{color:#0b5ed7;text-decoration:underline}"
    "hr{display:block;margin:1.1em 0;border-top:1px #dcdcdc}"
    "table{display:table}"
    "tr{display:table-row}"
    "thead,tbody,tfoot{display:table-row-group}"
    "col,colgroup{display:none}"
    "td,th{display:table-cell;padding:1px}"
    "th{font-weight:bold;text-align:center}"
    "caption{display:block;text-align:center}"
    /* hidden="until-found" keeps the box and hides what is in it, which
       the page's own display rules do not undo: the US government's sites
       set it on their banner's explanation, and their sheet's display:
       block drew it a word to a line across the top of every page. */
    "[popover]:not(:popover-open){display:none!important}"
    "[popover]:popover-open{position:fixed;top:12%;left:12%;max-width:76%;background:white;color:black;border:1px solid #aaa;padding:8px}"
    "[hidden]:not([hidden=until-found i]){display:none}"
    "[hidden=until-found i]{content-visibility:hidden}"
    "sup,sub{font-size:0.8em}"
    "u,ins{text-decoration:underline}"
    "s,del,strike{text-decoration:line-through}"
    "cite,dfn,var,address{font-style:italic}"
    "mark{background:#fff2a8}"
    "details,summary,dialog[open]{display:block}"
    "dialog:not([open]){display:none}"
    "head,script,style,title,meta,link,noscript,template{display:none}"
    "slot{display:contents}"
    "button{display:inline-block;padding:5px 12px;background:#f2f3f5;"
        "border:1px #c9ccd1;border-radius:6px}"
    /* A field's frame is as wide as Chromium's, four pixels a side, and a
       button-like input or a select is measured to its border as there: weather.gov's 93 pixel field and 35 pixel button
       fill its 140 pixel form, and with a wider frame its button went to
       the next line. */
    "input,textarea,select{display:inline-block;padding:4px 3px;"
        "background:#ffffff;border:1px #c9ccd1;border-radius:6px}"
    "select,input[type=submit],input[type=button],input[type=reset],input[type=image]{box-sizing:border-box}"
    "img{display:inline-block}"
    /* A video's picture keeps its shape inside its box, as the standard's
       rendering has it; nothing draws a player's controls, so a sound has
       no box at all. */
    "video{object-fit:contain}"
    "audio{display:none}"
    /* Old markup that is still on the front of some very large sites.
       center is a block that centres what is in it, and it is how the
       plain version of more than one homepage is laid out to this day. */
    "center{display:block;text-align:center}";
