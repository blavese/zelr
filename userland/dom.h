/* A page as a tree.
 *
 * The reader in html.h turns a page into a flat run of open, text and close,
 * which is all a layout needs if the layout is a single pass down the page.
 * It is not enough for anything else. A style sheet asks questions about
 * ancestors and siblings; a script asks for an element by name and then
 * changes it; both need every attribute rather than the three the flat
 * reader kept, and both need the contents of the script and style elements
 * that the flat reader threw away on sight.
 *
 * So this builds a tree, and it is the tree everything else now works
 * against.
 *
 * Building one means answering the question the flat reader avoided: what to
 * do when tags do not nest, which on the real web is most of the time. The
 * answer here is the one every browser converged on, which is less a guess
 * than a small set of rules about which elements end which others. A <p>
 * ends when a block starts. An <li> ends when the next <li> begins. A close
 * tag for something that is not open is dropped rather than allowed to close
 * whatever happens to be open instead, because that is how one stray
 * </div> in a footer swallows the rest of a document.
 *
 * Nothing is allocated. Every limit here is a decision about the biggest
 * page this can show, and a page past one of them says so rather than
 * quietly appearing short.
 */
#pragma once
#include "zelr.h"
#include "web.h"
#include "html.h"

/* Measured against real pages rather than picked. An encyclopaedia article
   is six hundred and seventy kilobytes of html, fifty-six hundred elements
   and fourteen thousand attributes; a news site is worse. Every string in
   the page goes in the arena -- text, attribute names, attribute values --
   so the arena has to be larger than the document, not the same size.
   Forty thousand nodes cut a long article off part way (Wikipedia's United
   States parses to thirty-nine thousand, past what the parser keeps in
   hand); the tables sized by it cost a page only as far as it is used, now
   that a program's zero data is given out as it is touched (elf.c). Eighty
   thousand filled on Rotten Tomatoes' front page once all two thousand of
   its components had their shadow trees: Chromium holds sixty thousand
   live, and here a node taken away is never given out again. */
#define DOM_NODES   160000
#define DOM_ATTRS   320000
#define DOM_ARENA   (3 * 1024 * 1024)
#define DOM_DEPTH   64

/* Comments are nodes, as the standard has them: React's streamed pages find
   the place a late part goes by the comment in front of it, and nothing was
   there. The layout draws nothing for one; only the first DOM_COMMENT_MAX
   bytes of each are kept, and none once the document is nearly full. */
enum { DN_ELEMENT = 1, DN_TEXT, DN_COMMENT };
#define DOM_COMMENT_MAX 4096

/* An attribute's name and value, both offsets into the arena. Names are
   folded to lower case on the way in, because HTML does not care and every
   comparison after this point would otherwise have to. */
typedef struct {
    int name, value;
} dattr;

typedef struct {
    unsigned char kind;
    unsigned char check_state;    /* live checkedness, independent of the HTML default */
    short tag;
    int   text;                  /* DN_TEXT, DN_COMMENT: the string, into the arena.
                                    DN_ELEMENT with an unknown tag: its name.
                                    T_TEXTAREA: immutable live value, -1 until edited */
    int   attr_at, attr_n;
    int   parent, first, last, next, prev;
} dnode;

typedef struct {
    /* Open popovers belong to the document, not to the attributes a
       script can read, clone or serialise. Entries are in opening order. */
    int popover[32], pop_source[32], npop;
    dnode nodes[DOM_NODES];
    int   count;
    dattr attrs[DOM_ATTRS];
    int   nattrs;
    /* The strings, in memory the document's owner may give it (dom_use_arena):
       the browser gives its page a large one that costs only what is used, and
       a document given none has DOM_ARENA of its own. Netflix's page is 3.2 MB,
       nearly all of it one script, and the 3 MB every document had cut that
       script off in the middle of a string. */
    char *arena;
    int   arena_cap;
    int   used;
    char  own_arena[DOM_ARENA];

    int   root;                  /* the html element this always has */
    int   body;                  /* where content goes, for scripts to find */
    int   head;
    int   title;                 /* into the arena, or -1 */
    int   overflowed;

    /* Whether the page said <!DOCTYPE html>. One without is laid out the
       way pages were before there was a standard to follow ("quirks"), and
       some very large sites still depend on it: a table there does not
       take the centring of a <center> it sits in (layout.h, lay_hints). */
    int   standards;
    int   target;                /* fragment target plus one, or zero */
} ddoc;

/* --- the arena ----------------------------------------------------------- */

static inline void dom_put(ddoc *d, char c) {
    if (d->used < d->arena_cap - 1) d->arena[d->used++] = c;
    else d->overflowed = 1;
}

static inline void dom_use_arena(ddoc *d, char *arena, int cap) {
    d->arena = arena ? arena : d->own_arena;
    d->arena_cap = arena ? cap : DOM_ARENA;
}

static inline int dom_str(ddoc *d, const char *s, int len) {
    int at = d->used;
    for (int i = 0; i < len; i++) dom_put(d, s[i]);
    dom_put(d, 0);
    return at;
}

static inline const char *dom_get(const ddoc *d, int at) {
    return at >= 0 ? d->arena + at : "";
}

/* --- nodes --------------------------------------------------------------- */

static inline int dom_new(ddoc *d, int kind, int tag) {
    if (d->count >= DOM_NODES) { d->overflowed = 1; return -1; }
    int i = d->count++;
    dnode *n = &d->nodes[i];
    n->kind = (unsigned char)kind;
    n->check_state = 0;
    n->tag = (short)tag;
    n->text = -1;
    n->attr_at = d->nattrs;
    n->attr_n = 0;
    n->parent = n->first = n->last = n->next = n->prev = -1;
    return i;
}

/* Taking a node out of wherever it is. The parser never needs this: it
   builds a tree once and only ever adds to the end of it. A script needs it
   for every one of appendChild, removeChild and insertBefore, because all
   three can be handed a node that is already somewhere.

   Nothing is freed. The node keeps its index, its text and its attributes,
   because a script that takes an element out and puts it back is ordinary,
   and because the arena all of it lives in is thrown away whole when the
   page is left. What it costs is that a script churning the tree runs the
   node count down rather than reusing it, and there are twelve thousand. */
static inline void dom_unlink(ddoc *d, int node) {
    if (node < 0 || node >= d->count) return;
    dnode *n = &d->nodes[node];
    if (n->parent >= 0) {
        dnode *p = &d->nodes[n->parent];
        if (p->first == node) p->first = n->next;
        if (p->last == node) p->last = n->prev;
    }
    if (n->prev >= 0) d->nodes[n->prev].next = n->next;
    if (n->next >= 0) d->nodes[n->next].prev = n->prev;
    n->parent = n->prev = n->next = -1;
}

/* Whether b is a or anything under it. Putting an element inside its own
   descendant makes a ring, and a ring is not a tree that terminates: the
   layout walks children until there are none and would not come back. A
   script can ask for it by accident in two lines, so it is refused here
   rather than discovered as a machine that has stopped. */
static inline int dom_contains(const ddoc *d, int a, int b) {
    while (b >= 0) {
        if (b == a) return 1;
        b = d->nodes[b].parent;
    }
    return 0;
}

static inline void dom_append(ddoc *d, int parent, int child) {
    if (parent < 0 || child < 0 || parent == child) return;
    if (dom_contains(d, child, parent)) return;
    /* A node being moved rather than added. The parser only ever passes
       fresh ones, for which this is nothing. */
    if (d->nodes[child].parent >= 0) dom_unlink(d, child);
    dnode *p = &d->nodes[parent], *c = &d->nodes[child];
    c->parent = parent;
    c->prev = p->last;
    c->next = -1;
    if (p->last >= 0) d->nodes[p->last].next = child;
    else p->first = child;
    p->last = child;
}

/* Before a sibling rather than at the end. A reference that is not actually
   a child of this parent means the end, which is what the DOM says. */
static inline void dom_insert_before(ddoc *d, int parent, int child, int ref) {
    if (parent < 0 || child < 0 || parent == child) return;
    /* Moving a node before itself preserves both sibling links. Unlinking
       it first would leave a reference to the detached node itself. */
    if (child == ref) return;
    if (ref < 0 || ref >= d->count || d->nodes[ref].parent != parent) {
        dom_append(d, parent, child);
        return;
    }
    if (dom_contains(d, child, parent)) return;
    if (d->nodes[child].parent >= 0) dom_unlink(d, child);
    dnode *c = &d->nodes[child], *r = &d->nodes[ref];
    c->parent = parent;
    c->prev = r->prev;
    c->next = ref;
    if (r->prev >= 0) d->nodes[r->prev].next = child;
    else d->nodes[parent].first = child;
    r->prev = child;
}

/* An element made by a script rather than read out of a page. An unknown
   name is kept as text, the same way the parser keeps one, so tagName
   answers with what was asked for rather than with nothing. */
static inline int dom_create_element(ddoc *d, const char *name, int len) {
    int tag = html_tag_of(name, len);
    int el = dom_new(d, DN_ELEMENT, tag);
    if (el < 0) return -1;
    if (tag == T_OTHER) d->nodes[el].text = dom_str(d, name, len);
    return el;
}

/* --- attributes ----------------------------------------------------------
 *
 * Kept as one run per element, which is why they are added while the element
 * is the newest node and never afterwards. Everything that reads them walks
 * the run, and a run is short: the longest in an ordinary page is a handful.
 */

static inline void dom_attr_add(ddoc *d, int el, int name, int value) {
    if (el < 0 || d->nattrs >= DOM_ATTRS) { d->overflowed = 1; return; }
    d->attrs[d->nattrs].name = name;
    d->attrs[d->nattrs].value = value;
    d->nattrs++;
    d->nodes[el].attr_n++;
}

static inline const char *dom_attr(const ddoc *d, int el, const char *name) {
    if (el < 0 || d->nodes[el].kind != DN_ELEMENT) return 0;
    const dnode *n = &d->nodes[el];
    for (int i = 0; i < n->attr_n; i++) {
        const dattr *a = &d->attrs[n->attr_at + i];
        if (w_same(d->arena + a->name, name)) return d->arena + a->value;
    }
    return 0;
}

/* A hash of an element's own text, its text children in order: what a
   style element's sheet is read from, so the browser and the page's scripts
   can each tell when it has changed (browser.c, sheets_follow; jscssom.h). */
static inline unsigned dom_text_hash(const ddoc *d, int el) {
    unsigned h = 2166136261u;
    if (el < 0 || el >= d->count) return h;
    for (int c = d->nodes[el].first; c >= 0; c = d->nodes[c].next) {
        if (d->nodes[c].kind != DN_TEXT || d->nodes[c].text < 0) continue;
        for (const char *p = d->arena + d->nodes[c].text; *p; p++) { h ^= (unsigned char)*p; h *= 16777619u; }
    }
    return h;
}

/* The same, without caring about the case of the name.
 *
 * Attribute names are folded to lower case on the way in, a few lines
 * below, because HTML does not care about their case. SVG does: viewBox is
 * spelled with a capital B in every drawing ever written, and asking for it
 * by that spelling found nothing at all. What that produced was not an
 * error but a drawing at the wrong scale -- with no viewBox the renderer
 * falls back to a hundred by a hundred, so a wide drawing came out at the
 * ratio of the height it was asked for to a square it never had.
 *
 * Rather than have each caller remember which side of the fold it is on. */
static inline const char *dom_attr_fold(const ddoc *d, int el,
                                        const char *name) {
    if (el < 0 || d->nodes[el].kind != DN_ELEMENT) return 0;
    const dnode *n = &d->nodes[el];
    for (int i = 0; i < n->attr_n; i++) {
        const dattr *a = &d->attrs[n->attr_at + i];
        if (w_same_fold(d->arena + a->name, name)) return d->arena + a->value;
    }
    return 0;
}

/* Sets one, adding it when it was not there.
 *
 * The runs are laid out end to end, so there is nowhere to put a new
 * attribute in the middle of one. An element that already has the attribute
 * gets its value rewritten, in place when the new one fits and into fresh
 * arena when it does not.
 *
 * An element that does not have it at all needs its run to grow, and only
 * the newest element has room after it. So the run is moved: copied to the
 * end, where there is room, with the old one left behind. That is the same
 * trade the arena makes — a document only grows and is thrown away whole
 * when the page changes.
 *
 * This used to be refused instead, on the grounds that a script adding an
 * attribute to an element built earlier was rare. It is not rare. It is
 * `el.className = "..."` on an element that had no class, which is close to
 * the most common thing a script does to a page, and refusing it meant the
 * style never applied and nothing said why. */
static inline int dom_attr_set(ddoc *d, int el, const char *name,
                               const char *value) {
    if (el < 0 || d->nodes[el].kind != DN_ELEMENT) return 0;
    dnode *n = &d->nodes[el];
    for (int i = 0; i < n->attr_n; i++) {
        dattr *a = &d->attrs[n->attr_at + i];
        if (!w_same(d->arena + a->name, name)) continue;
        int have = w_len(d->arena + a->value);
        int want = w_len(value);
        if (want <= have) {
            char *dst = d->arena + a->value;
            for (int k = 0; k <= want; k++) dst[k] = value[k];
            return 1;
        }
        a->value = dom_str(d, value, want);
        return 1;
    }
    /* Not the newest, so the run cannot grow where it lies. Move it. */
    if (n->attr_at + n->attr_n != d->nattrs) {
        if (d->nattrs + n->attr_n + 1 > DOM_ATTRS) { d->overflowed = 1; return 0; }
        int at = d->nattrs;
        for (int i = 0; i < n->attr_n; i++)
            d->attrs[at + i] = d->attrs[n->attr_at + i];
        d->nattrs += n->attr_n;
        n->attr_at = at;
    }
    int nm = dom_str(d, name, w_len(name));
    int vl = dom_str(d, value, w_len(value));
    dom_attr_add(d, el, nm, vl);
    return 1;
}

/* Remove an attribute from this element's run, leaving adjacent elements
   and the old value in the string arena untouched. */
static inline void dom_attr_erase(ddoc *d,dnode *node,int index) {
    if (index<0 || index>=node->attr_n) return;
    for (int k=index;k+1<node->attr_n;k++)
        d->attrs[node->attr_at+k]=d->attrs[node->attr_at+k+1];
    node->attr_n--;
}

/* --- walking -------------------------------------------------------------
 *
 * Document order, which is the order a person reads in and the order in
 * which a later rule in a style sheet beats an earlier one. Everything that
 * traverses the tree uses this rather than recursion: nothing bounds the
 * depth of a real page, and a recursive walk on a fixed stack is how a
 * browser meets a page built out of nested divs and stops. */
static inline int dom_next(const ddoc *d, int i, int top) {
    if (i < 0) return -1;
    if (d->nodes[i].first >= 0) return d->nodes[i].first;
    while (i >= 0 && i != top) {
        if (d->nodes[i].next >= 0) return d->nodes[i].next;
        i = d->nodes[i].parent;
    }
    return -1;
}

/* Text with the white space at its ends taken off and each run inside made
   one space: a title as a browser shows it and as document.title gives it.
   dictionary.com's title starts with a line break, which broke the console
   line the title is printed in. */
static inline int dom_collapse(const char *s, char *out, int cap) {
    int w = 0, gap = 0;
    if (cap <= 0) return 0;
    for (; *s; s++) {
        char c = *s;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f') { gap = w > 0; continue; }
        if (gap && w < cap - 1) out[w++] = ' ';
        gap = 0;
        if (w < cap - 1) out[w++] = c;
    }
    out[w] = 0;
    return w;
}

/* The text of an element and everything under it, run together. */
static inline int dom_text_content(const ddoc *d, int el, char *out, int cap) {
    int w = 0;
    if (cap <= 0) return 0;
    if (el >= 0) {
        for (int i = el; i >= 0; i = dom_next(d, i, el)) {
            if (d->nodes[i].kind != DN_TEXT) continue;
            const char *s = d->arena + d->nodes[i].text;
            while (*s && w < cap - 1) out[w++] = *s++;
        }
    }
    out[w] = 0;
    return w;
}

/* Textarea API values use one LF per line break, including when
   assigned by a script. In-place normalization only shrinks the string. */
static inline void dom_area_lines(char *out, const char *src) {
    while (*src) {
        char ch=*src++;
        if (ch=='\r') {
            ch='\n';
            if (*src=='\n') src++;
        }
        *out++=ch;
    }
    *out=0;
}

/* Parsed textareas have one raw text child. Keep that direct path
   so an unedited value is never shortened to the editor's capacity. */
static inline const char *dom_area_text(const ddoc *d,int el) {
    int i=d->nodes[el].first;
    if (i<0) return "";
    if (d->nodes[i].kind==DN_TEXT && d->nodes[i].next<0) {
        const char *v=d->arena+d->nodes[i].text;
        int j=0;
        while (v[j] && v[j]!='\r') j++;
        if (!v[j]) return v;
    }
    static char joined[16384];
    dom_text_content(d,el,joined,sizeof(joined));
    dom_area_lines(joined,joined);
    return joined;
}

/* Textarea content is its default. A live edit must not become
   visible as an attribute, change outerHTML or mutate a cloned value. */
static inline const char *dom_area_value(const ddoc *d,int el) {
    int at=d->nodes[el].text;
    return at>=0 ? d->arena+at : dom_area_text(d,el);
}

static inline int dom_area_set(ddoc *d,int el,const char *v) {
    int len=w_len(v);
    if (len>=d->arena_cap-d->used-1) return 0;
    int at=dom_str(d,v,len);
    dom_area_lines(d->arena+at,d->arena+at);
    d->nodes[el].text=at;
    return 1;
}

/* Replaces everything inside an element with one piece of text.
 *
 * What a script does when it writes to textContent. The children that were
 * there are dropped rather than freed: this document is thrown away whole
 * when the page changes, and an arena that only grows is the trade the rest
 * of this file already makes.
 */
static inline void dom_set_text(ddoc *d, int el, const char *s, int len) {
    if (el < 0 || el >= d->count) return;
    if (d->nodes[el].kind != DN_ELEMENT) {
        d->nodes[el].text = dom_str(d, s, len);
        return;
    }
    int t = -1;
    if (len > 0) {
        t = dom_new(d, DN_TEXT, 0);
        if (t < 0) return;
        d->nodes[t].text = dom_str(d, s, len);
    }
    /* A script can still hold a child it replaced. Leaving its parent
       link intact would let a later move unlink the new text instead. */
    while (d->nodes[el].first >= 0) dom_unlink(d, d->nodes[el].first);
    if (t >= 0) dom_append(d, el, t);
}

/* --- class lists ---------------------------------------------------------
 *
 * Space separated, any amount of space, and the whole word has to match:
 * "nav" must not match class="navbar", which is the difference between a
 * style sheet applying to a menu and applying to half the page. */
static inline int dom_has_class(const ddoc *d, int el, const char *want,
                                int want_len) {
    const char *cl = dom_attr(d, el, "class");
    if (!cl || want_len <= 0) return 0;
    int i = 0;
    while (cl[i]) {
        while (cl[i] == ' ' || cl[i] == '\t' || cl[i] == '\n'
               || cl[i] == '\r') i++;
        if (!cl[i]) break;
        int start = i;
        while (cl[i] && cl[i] != ' ' && cl[i] != '\t' && cl[i] != '\n'
               && cl[i] != '\r') i++;
        if (i - start == want_len) {
            int k = 0;
            while (k < want_len && cl[start + k] == want[k]) k++;
            if (k == want_len) return 1;
        }
    }
    return 0;
}

/* --- which elements end which --------------------------------------------
 *
 * The part of parsing HTML that is not tokenising. These are not stylistic
 * preferences: a page that opens a p, then a div, and closes neither is not
 * unusual, it is ordinary, and a parser that nests the div inside the
 * paragraph gets a different tree from every other browser and lays the page
 * out differently for the rest of the document. */
static inline int dom_is_block(int t);

/* Whitespace that is in the page but not drawn, and which is drawn depends
 * entirely on what is beside it.
 *
 * Between two inline things it is a word separator: <a>Gmail</a>
 * <a>Images</a> is two words, and throwing it away spells GmailImages. This
 * file once threw all of it away and that is what every page looked like --
 * every link on google.com run together into one.
 *
 * It is nothing in two places, and only two. At the start of a block there
 * is nothing for it to separate. After a block element the line has
 * already ended, so a space would sit at the start of the next line, where
 * the line breaker drops it anyway. Comments, and whitespace that is itself
 * nothing, are not there as far as this is concerned: what decides is the
 * last thing before it that is. Measured rather than passed over, a cell
 * holding only a space (kernel.org's <td> </td>) was a space wide in every
 * row.
 *
 * The parser used to leave these out of the document; it keeps them now for
 * the page's scripts, and layout passes over them instead. */
static inline int dp_all_space(const char *s);

static inline int dom_passed_space(const ddoc *d, int n) {
    if (d->nodes[n].kind != DN_TEXT) return 0;
    if (d->nodes[n].text >= 0 && !dp_all_space(d->arena + d->nodes[n].text)) return 0;
    int last = d->nodes[n].prev;
    while (last >= 0 && (d->nodes[last].kind == DN_COMMENT
                         || (d->nodes[last].kind == DN_TEXT
                             && (d->nodes[last].text < 0 || dp_all_space(d->arena + d->nodes[last].text)))))
        last = d->nodes[last].prev;
    if (last >= 0) return d->nodes[last].kind == DN_ELEMENT && dom_is_block(d->nodes[last].tag);
    /* At the start of an inline element, in the middle of a line, it is a
       word space: python.org's code is <span>def</span><span> </span>
       <span>fib</span>, and this read "deffib". */
    int p = d->nodes[n].parent;
    return p < 0 || d->nodes[p].kind != DN_ELEMENT || dom_is_block(d->nodes[p].tag);
}

static inline int dom_is_block(int t) {
    switch (t) {
        case T_P: case T_DIV: case T_UL: case T_OL: case T_LI: case T_DL:
        case T_DT: case T_DD: case T_H1: case T_H2: case T_H3: case T_H4:
        case T_H5: case T_H6: case T_HR: case T_BLOCKQUOTE: case T_TABLE:
        case T_TR: case T_TD: case T_TH: case T_FORM: case T_NAV:
        case T_HEADER: case T_FOOTER: case T_SECTION: case T_ARTICLE:
        case T_MAIN: case T_ASIDE: case T_FIGURE: case T_FIGCAPTION:
        case T_PRE: case T_CAPTION: case T_HGROUP: case T_BODY:
        case T_CENTER:
            return 1;
        default: return 0;
    }
}

/* True when opening one implicitly closes the other. */
static inline int dom_closes(int open, int now) {
    if (open == T_P)  return dom_is_block(now);
    if (open == T_LI) return now == T_LI;
    if (open == T_DT || open == T_DD) return now == T_DT || now == T_DD;
    if (open == T_TD || open == T_TH)
        return now == T_TD || now == T_TH || now == T_TR;
    if (open == T_TR) return now == T_TR;
    if (open == T_OPTION) return now == T_OPTION;
    return 0;
}

/* Elements whose contents are not markup. Reading them as markup is how a
   script containing a less-than sign becomes a document with a tag in it
   that nobody wrote.
   <noscript> too, as in any browser that runs scripts (HTML, "scripting
   flag"): what is in it is for one that does not. Read as elements, it was
   obeyed: DuckDuckGo's home page keeps <style>body { display: none }</style>
   there, beside a refresh to its page without scripts, and was blank; and
   Google's search page keeps a refresh there to a page asking for scripts
   to be turned on, which the browser once followed and later had to step
   round. */
static inline int dom_raw(int t) {
    return t == T_SCRIPT || t == T_STYLE || t == T_TEXTAREA || t == T_TITLE
        || t == T_NOSCRIPT;
}

/* The elements with no end tag that have no tag number of their own (the
   ones that do are html.h html_void's). Read as containers, each took in
   everything after it up to its parent's end: a <base> took the rest of the
   head -- PeerTube's stylesheet links among it, which a script's outerHTML
   then left out -- and a <source> took the <img> after it in a <picture>. */
static inline int dom_void_name(const char *name) {
    static const char *const V[] = { "area", "base", "col", "embed", "param", "source", "track", "wbr", "keygen", 0 };
    for (int i = 0; V[i]; i++) {
        const char *a = V[i], *b = name;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && !*b) return 1;
    }
    return 0;
}

/* Whether there is anything to read in here: a text node with a character
   in it that is not a space, somewhere under the body, not counting the
   elements whose contents are not text at all. Asked when a layout produced
   no words, to tell a page that is empty from a page that was hidden. */
static inline int dom_has_words(const ddoc *d) {
    int start = d->body >= 0 ? d->body : d->root;
    if (start < 0) return 0;

    int at = start;
    int depth = 0;
    for (;;) {
        const dnode *n = &d->nodes[at];
        int descend = 1;
        if (n->kind == DN_ELEMENT && dom_raw(n->tag)) descend = 0;
        if (n->kind == DN_TEXT && n->text >= 0) {
            for (const char *p = d->arena + n->text; *p; p++)
                if (*p > 32) return 1;
        }
        if (descend && n->first >= 0) { at = n->first; depth++; continue; }
        for (;;) {
            if (depth == 0) return 0;
            if (d->nodes[at].next >= 0) { at = d->nodes[at].next; break; }
            at = d->nodes[at].parent;
            depth--;
            if (at < 0) return 0;
        }
    }
}

/* --- the parse ----------------------------------------------------------- */

typedef struct {
    ddoc *d;
    int stack[DOM_DEPTH];
    int depth;
    int base;                    /* what the outermost elements go into */
} dparse;

static inline int dp_top(dparse *z) {
    return z->depth > 0 ? z->stack[z->depth - 1] : z->base;
}

static inline int dp_tag_top(dparse *z) {
    int t = dp_top(z);
    return t >= 0 ? z->d->nodes[t].tag : T_OTHER;
}

static inline void dp_push(dparse *z, int el) {
    if (z->depth < DOM_DEPTH) z->stack[z->depth++] = el;
    else z->d->overflowed = 1;
}

/* Closes back to a matching open element, and does nothing at all when there
   is none. Closing whatever happens to be open instead is how one stray end
   tag ends the document. */
static inline void dp_pop_to(dparse *z, int tag) {
    for (int k = z->depth - 1; k >= 0; k--)
        if (z->d->nodes[z->stack[k]].tag == tag) { z->depth = k; return; }
}

/* The same for an element the tag table does not know, found by its name.
   Such an end tag used to close nothing, so everything after a custom
   element, or after an SVG <g> or <defs>, went inside it: the second of two
   groups side by side took on the first one's transform and its paint. */
static inline void dp_pop_to_name(dparse *z, const char *name, int len) {
    for (int k = z->depth - 1; k >= 0; k--) {
        const dnode *n = &z->d->nodes[z->stack[k]];
        if (n->tag != T_OTHER || n->text < 0) continue;
        const char *have = z->d->arena + n->text;
        int i = 0;
        while (i < len && have[i] && have[i] == w_lower(name[i])) i++;
        if (i == len && !have[i]) { z->depth = k; return; }
    }
}

/* Preserve UTF-8 and expand character references in text and attributes.
   Raw script and style elements keep their literal ampersands. */
static inline int dp_text(dparse *z, const char *p, int len, int decode) {
    ddoc *d = z->d;
    int at = d->used;
    for (int i = 0; i < len; ) {
        if (!decode) { dom_put(d, p[i]); i++; continue; }
        char out[8];
        int used = 1;
        int n = html_read_char(p + i, len - i, &used, out, 1);
        for (int k = 0; k < n; k++) dom_put(d, out[k]);
        i += used;
    }
    dom_put(d, 0);
    return at;
}

static inline int dp_all_space(const char *s) {
    for (; *s; s++)
        if (*s != ' ' && *s != '\t' && *s != '\n' && *s != '\r') return 0;
    return 1;
}

/* Markup read into a document that already exists, under `parent`: what a
   whole page is (dom_parse, below, with the root as the parent) and what a
   script writing innerHTML is. One reader for both, so a fragment a script
   writes is read by the same rules as the page it lands in. */
static inline void dom_parse_into(ddoc *d, const char *p, int len, int parent) {
    dparse z;
    z.d = d; z.depth = 0; z.base = parent;

    int i = 0;
    while (i < len) {
        if (p[i] != '<') {
            int start = i;
            while (i < len && p[i] != '<') i++;
            int at = dp_text(&z, p + start, i - start, 1);

            /* Whitespace on its own is kept as it was written, as every
               browser keeps it: scripts count it and walk it. Svelte makes
               its templates from markup with a space as the place for each
               piece of text, and finding no node there it stopped (crates.io
               drew nothing). Which of it is drawn is layout's question
               (dom_passed_space). */
            if (dp_top(&z) < 0) { d->used = at; continue; }
            int t = dom_new(d, DN_TEXT, T_OTHER);
            if (t < 0) return;
            d->nodes[t].text = at;
            dom_append(d, dp_top(&z), t);
            continue;
        }

        /* --- comments and doctypes --------------------------------------- */
        if (i + 3 < len && p[i + 1] == '!' && p[i + 2] == '-'
            && p[i + 3] == '-') {
            i += 4;
            int start = i;
            while (i + 2 < len && !(p[i] == '-' && p[i + 1] == '-'
                                    && p[i + 2] == '>')) i++;
            int end = i + 2 < len ? i : len;
            i = i + 3 < len ? i + 3 : len;

            int parent = dp_top(&z);
            if (parent >= 0 && d->count < DOM_NODES - 1024) {
                int keep = end - start;
                if (keep > DOM_COMMENT_MAX) keep = DOM_COMMENT_MAX;
                int c = dom_new(d, DN_COMMENT, T_OTHER);
                if (c < 0) return;
                d->nodes[c].text = dom_str(d, p + start, keep);
                dom_append(d, parent, c);
            }
            continue;
        }
        if (i + 1 < len && (p[i + 1] == '!' || p[i + 1] == '?')) {
            int doctype = i + 9 < len && p[i + 1] == '!' && w_lower(p[i + 2]) == 'd'
                && w_lower(p[i + 3]) == 'o' && w_lower(p[i + 4]) == 'c'
                && w_lower(p[i + 5]) == 't' && w_lower(p[i + 6]) == 'y'
                && w_lower(p[i + 7]) == 'p' && w_lower(p[i + 8]) == 'e';
            if (doctype) d->standards = 1;
            int start = i + (p[i + 1] == '?' ? 1 : 2);
            while (i < len && p[i] != '>') i++;
            int end = i < len ? i : len;
            i++;
            /* Anything else written so is a comment whose words run to the
               next >, a ? included (HTML's bogus comment). It was left out:
               Lit marks where a template's values go with <?lit$...$> and
               finds those places again as comments with exactly those words,
               so with none there a template lost its words and archive.org's
               page came out as an empty link round an empty header. */
            int parent = dp_top(&z);
            if (!doctype && parent >= 0 && d->count < DOM_NODES - 1024) {
                int keep = end - start;
                if (keep > DOM_COMMENT_MAX) keep = DOM_COMMENT_MAX;
                int c = dom_new(d, DN_COMMENT, T_OTHER);
                if (c < 0) return;
                d->nodes[c].text = dom_str(d, p + start, keep);
                dom_append(d, parent, c);
            }
            continue;
        }

        /* --- a close tag -------------------------------------------------- */
        if (i + 1 < len && p[i + 1] == '/') {
            int at = i + 2, start = at;
            /* The name ends at any white space, as an open tag's does: Lit
               writes </a + a line break + >, and the name read as "a" and a
               line break closed nothing, so archive.org's whole page went
               inside its skip link, which is a pixel square and clipped. */
            while (at < len && p[at] != '>' && p[at] != ' ' && p[at] != '\t' && p[at] != '\n'
                   && p[at] != '\r' && p[at] != '\f' && p[at] != '/') at++;
            int end = at;
            int tag = html_tag_of(p + start, end - start);
            while (at < len && p[at] != '>') at++;
            i = at + 1;
            if (tag != T_OTHER) dp_pop_to(&z, tag);
            else if (end > start) dp_pop_to_name(&z, p + start, end - start);
            continue;
        }

        /* --- an open tag -------------------------------------------------- */
        {
            int at = i + 1, start = at;
            while (at < len && p[at] != '>' && p[at] != ' ' && p[at] != '\t'
                   && p[at] != '\n' && p[at] != '\r' && p[at] != '/') at++;
            int tag = html_tag_of(p + start, at - start);

            /* An unknown element still has a name, because a style sheet can
               select on one and a script can ask for it. */
            int name_at = -1;
            if (tag == T_OTHER && at > start) {
                name_at = d->used;
                for (int k = start; k < at; k++) dom_put(d, w_lower(p[k]));
                dom_put(d, 0);
            }

            /* Opening another optgroup closes both an omitted option
               end tag and the preceding group, including disabled ones. */
            if (tag==T_OTHER && name_at>=0 && w_same(d->arena+name_at,"optgroup")) {
                if (z.depth>0 && dp_tag_top(&z)==T_OPTION) z.depth--;
                if (z.depth>0 && dp_tag_top(&z)==T_OTHER) {
                    int off=d->nodes[dp_top(&z)].text;
                    if (off>=0 && w_same(d->arena+off,"optgroup")) z.depth--;
                }
            }
            while (z.depth > 0 && dom_closes(dp_tag_top(&z), tag)) z.depth--;

            /* The page's own <html> is the root the document began with, its
               attributes the root's, as a browser's parser has it. Made an
               element of its own inside the root, its class and lang were on
               an element the layout never styles: Apple's html.ac-ls-visible
               sets the height its menu bar is placed below, and the bar sat
               over the banner. Only while the root's attributes can still
               grow where they are kept, which is before any other element
               has any. */
            int merge = tag == T_HTML && parent == d->root && parent >= 0
                        && d->nodes[parent].attr_at + d->nodes[parent].attr_n == d->nattrs;
            int el = merge ? parent : dom_new(d, DN_ELEMENT, tag);
            if (el < 0) return;
            if (!merge) d->nodes[el].text = name_at;

            /* Every attribute, not a chosen few: a style sheet selects on any
               of them and a script can read all of them. */
            int bare_end = -1;
            while (at < len && p[at] != '>') {
                while (at < len && (p[at] == ' ' || p[at] == '\t'
                                    || p[at] == '\n' || p[at] == '\r')) at++;
                if (at >= len || p[at] == '>') break;
                if (p[at] == '/') { at++; continue; }

                int nstart = at;
                while (at < len && p[at] != '=' && p[at] != '>' && p[at] != ' '
                       && p[at] != '\t' && p[at] != '\n' && p[at] != '\r') at++;
                int nlen = at - nstart;
                if (nlen <= 0) { at++; continue; }

                int nm = d->used;
                for (int k = 0; k < nlen; k++) dom_put(d, w_lower(p[nstart + k]));
                dom_put(d, 0);

                int val;
                int j = at;
                while (j < len && (p[j] == ' ' || p[j] == '\t')) j++;
                if (j >= len || p[j] != '=') {
                    /* Present with no value, which is how checked and
                       disabled and hidden are written. */
                    val = d->used;
                    dom_put(d, 0);
                    at = j;
                } else {
                    j++;
                    while (j < len && (p[j] == ' ' || p[j] == '\t')) j++;
                    char quote = 0;
                    if (j < len && (p[j] == '"' || p[j] == '\'')) quote = p[j++];
                    int vstart = j;
                    while (j < len) {
                        char c = p[j];
                        if (quote ? (c == quote)
                                  : (c == ' ' || c == '>' || c == '\t'
                                     || c == '\n' || c == '\r')) break;
                        j++;
                    }
                    val = dp_text(&z, p + vstart, j - vstart, 1);
                    if (quote && j < len) j++;
                    else bare_end = j;
                    at = j;
                }
                dom_attr_add(d, el, nm, val);
            }

            /* A value written without quotes keeps its last slash: <a href=/>
               is a link to /, not an empty one before its words. */
            int self_closed = at > i && p[at - 1] == '/' && bare_end != at;
            i = at + 1;
            if (merge) continue;

            dom_append(d, dp_top(&z), el);
            if (tag == T_BODY && d->body < 0) d->body = el;
            if (tag == T_HEAD && d->head < 0) d->head = el;

            if (dom_raw(tag)) {
                const char *name = HTML_TAGS[tag];
                int end = html_raw_end(p, len, i, name);
                int decode = (tag == T_TITLE || tag == T_TEXTAREA);
                if (end > i) {
                    int txt = dp_text(&z, p + i, end - i, decode);
                    /* The opening tag consumes one leading line break. */
                    if (tag==T_TEXTAREA && txt<d->used && d->arena[d->used-1]==0) {
                        dom_area_lines(d->arena+txt,d->arena+txt);
                        if (d->arena[txt]=='\n') txt++;
                    }
                    int t = dom_new(d, DN_TEXT, T_OTHER);
                    if (t < 0) return;
                    d->nodes[t].text = txt;
                    dom_append(d, el, t);
                    if (tag == T_TITLE && d->title < 0) d->title = txt;
                }
                i = end;
                while (i < len && p[i] != '>') i++;
                i++;
            } else if (!html_void(tag) && !self_closed
                       && !(tag == T_OTHER && name_at >= 0 && dom_void_name(d->arena + name_at))) {
                dp_push(&z, el);
            }
        }
    }
}

static inline void dom_parse(ddoc *d, const char *p, int len) {
    if (!d->arena) dom_use_arena(d, 0, 0);
    d->count = 0; d->nattrs = 0; d->used = 0; d->npop = 0;
    d->title = -1; d->overflowed = 0;
    d->root = d->body = d->head = -1;
    d->target = 0;
    d->standards = 0;
    d->root = dom_new(d, DN_ELEMENT, T_HTML);

    /* A NUL in the page is U+FFFD by the time a script or an attribute sees
       it (HTML, the tokenizer's script and attribute states), and here,
       where text is kept as C strings, it ended a script where it stood:
       X writes NULs into its routes' names, and its first script was cut
       off in the middle of a string. Parsed from a copy with each made
       U+FFFD, only when there is one. */
    int nuls = 0;
    for (int i = 0; i < len; i++) if (!p[i]) nuls++;
    char *fixed = nuls ? (char *)malloc((u64)len + 2 * (u64)nuls + 1) : 0;
    if (fixed) {
        int w = 0;
        for (int i = 0; i < len; i++) {
            if (p[i]) { fixed[w++] = p[i]; continue; }
            fixed[w++] = (char)0xEF; fixed[w++] = (char)0xBF; fixed[w++] = (char)0xBD;
        }
        fixed[w] = 0;
        dom_parse_into(d, fixed, w, d->root);
        free(fixed);
    } else {
        dom_parse_into(d, p, len, d->root);
    }

    /* A page with no body element still has content, and everything that
       looks for one has to find something. */
    if (d->body < 0) d->body = d->root;
}

/* --- finding things ------------------------------------------------------ */

/* The low-level parser also reads fragments and SVG trees. Only full HTML
   documents get implied sections. Otherwise a valid page without a body
   tag loses every rule targeting body, including colors and margins. */
static inline void dom_html_parts(ddoc *d) {
    int root=d->root;
    if (root<0 || d->count>DOM_NODES-2 || (d->body!=root && d->head>=0)) return;
    if (d->head<0) {
        d->head=dom_create_element(d,"head",4);
        dom_insert_before(d,root,d->head,d->nodes[root].first);
    }
    int implicit=d->body==root;
    if (implicit) {
        d->body=dom_create_element(d,"body",4);
        dom_append(d,root,d->body);
    }
    int header=1;
    for (int i=d->nodes[root].first,next;i>=0;i=next) {
        dnode *el=&d->nodes[i];
        next=el->next;
        if (i==d->head || el->kind==DN_COMMENT) continue;
        if (i==d->body) break;
        int tag=el->tag;
        if (header && el->kind==DN_TEXT && el->text>=0) {
            const char *v=d->arena+el->text;
            while (*v && (u8)*v<=32) v++;
            if (!*v) continue;
        }
        if (header && el->kind==DN_ELEMENT &&
            (tag==T_TITLE || tag==T_META || tag==T_LINK || tag==T_SCRIPT ||
             tag==T_STYLE || tag==T_NOSCRIPT)) {
            if (!dom_contains(d,i,d->head)) dom_append(d,d->head,i);
            continue;
        }
        header=0;
        if (implicit) dom_append(d,d->body,i);
    }
}

static inline int dom_by_id(const ddoc *d, const char *id) {
    for (int i = 0; i < d->count; i++) {
        if (d->nodes[i].kind != DN_ELEMENT) continue;
        const char *v = dom_attr(d, i, "id");
        if (v && w_same(v, id)) return i;
    }
    return -1;
}

/* A fragment names the first connected element with that id, or the
   first legacy anchor of that name. '+' is literal outside a query.
   Return -2 for the top of the document and -1 for a missing target. */
static inline int dom_fragment(const ddoc *d,const char *hash) {
    if (!hash || *hash!='#') return -1;
    hash++;
    if (!*hash) return -2;
    char id[URL_TEXT];
    int n=w_len(hash);
    if (n>=URL_TEXT) return -1;
    int used=w_unescape(hash,n,id,sizeof(id),0);
    if (used!=w_len(id)) return -1;
    int anchor=-1;
    for (int i=d->root;i>=0;i=dom_next(d,i,d->root)) {
        if (d->nodes[i].kind!=DN_ELEMENT) continue;
        const char *v=dom_attr(d,i,"id");
        if (v && w_same(v,id)) return i;
        if (anchor<0 && d->nodes[i].tag==T_A) {
            v=dom_attr(d,i,"name");
            if (v && w_same(v,id)) anchor=i;
        }
    }
    return anchor<0 && w_same_fold(id,"top") ? -2 : anchor;
}

/* Labels often hold only a menu icon. The associated checkbox can
   be CSS-hidden, so finding it must not depend on a painted field. */
static inline int dom_labelable(const ddoc *d, int i) {
    if (i<0 || d->nodes[i].kind!=DN_ELEMENT) return 0;
    int tag=d->nodes[i].tag;
    if (tag==T_INPUT) {
        const char *type=dom_attr(d,i,"type");
        return !type || !w_same_fold(type,"hidden");
    }
    return tag==T_BUTTON || tag==T_SELECT || tag==T_TEXTAREA;
}

static inline int dom_label_control(const ddoc *d, int label) {
    const char *id=dom_attr(d,label,"for");
    if (id) {
        if (!*id) return -1;
        for (int i=d->root; i>=0; i=dom_next(d,i,d->root)) {
            const char *v=d->nodes[i].kind==DN_ELEMENT?dom_attr(d,i,"id"):0;
            if (v && w_same(v,id)) return dom_labelable(d,i)?i:-1;
        }
    } else {
        for (int i=d->nodes[label].first; i>=0; i=dom_next(d,i,label))
            if (dom_labelable(d,i)) return i;
    }
    return -1;
}

static inline int dom_label_target(const ddoc *d, int node) {
    for (int i=node; i>=0; i=d->nodes[i].parent) {
        if (d->nodes[i].kind!=DN_ELEMENT) continue;
        int tag=d->nodes[i].tag;
        if (tag==T_LABEL) {
            int ctl=dom_label_control(d,i);
            return ctl>=0 && !dom_attr(d,ctl,"disabled")?ctl:-1;
        }
        if (tag==T_A || dom_labelable(d,i)) break;
    }
    return -1;
}

static inline int dom_pop_slot(const ddoc *d, int el) {
    for (int i=d->npop-1; i>=0; i--) if (d->popover[i]==el) return i;
    return -1;
}

static inline int dom_pop_open(const ddoc *d, int el) {
    return d->npop && dom_pop_slot(d,el)>=0 && dom_attr(d,el,"popover");
}

static inline int dom_pop_set(ddoc *d, int el, int show) {
    int slot=dom_pop_slot(d,el);
    if (!show && slot>=0) {
        for (int i=slot+1; i<d->npop; i++) {
            d->popover[i-1]=d->popover[i];
            d->pop_source[i-1]=d->pop_source[i];
        }
        d->npop--;
        return 1;
    }
    if (show && slot<0 && d->npop<32 && dom_attr(d,el,"popover")) {
        d->pop_source[d->npop]=-1;
        d->popover[d->npop++]=el;
        return 1;
    }
    return 0;
}

static inline int dom_pop_auto(const ddoc *d, int el) {
    const char *v=dom_attr(d,el,"popover");
    return v && (!*v || w_same_fold(v,"auto") || w_same_fold(v,"hint"));
}

static inline int dom_pop_target(const ddoc *d, int node, int *action) {
    for (int i=node; i>=0; i=d->nodes[i].parent) {
        int tag=d->nodes[i].tag;
        if (tag!=T_BUTTON && tag!=T_INPUT) continue;
        const char *id=dom_attr(d,i,"popovertarget"), *v=dom_attr(d,i,"popovertargetaction");
        if (!id || !*id || dom_attr(d,i,"disabled")) return -1;
        int el=dom_by_id(d,id);
        if (el<0 || !dom_attr(d,el,"popover")) return -1;
        *action=v && w_same_fold(v,"show")?1:v && w_same_fold(v,"hide")?0:!dom_pop_open(d,el);
        return el;
    }
    return -1;
}

/* The nth element with this tag, in document order, or -1 when there is no
   such thing, which is also how a caller counts them. */
static inline int dom_by_tag(const ddoc *d, int tag, int nth) {
    for (int i = 0; i < d->count; i++)
        if (d->nodes[i].kind == DN_ELEMENT && d->nodes[i].tag == tag)
            if (nth-- == 0) return i;
    return -1;
}

/* The name of an element, known tag or not. */
static inline const char *dom_tag_name(const ddoc *d, int el) {
    if (el < 0 || d->nodes[el].kind != DN_ELEMENT) return "";
    if (d->nodes[el].tag != T_OTHER) return HTML_TAGS[d->nodes[el].tag];
    return d->nodes[el].text >= 0 ? d->arena + d->nodes[el].text : "";
}

static inline int dom_other_is(const ddoc *d, int el, const char *name) {
    return el >= 0 && d->nodes[el].tag == T_OTHER && w_same_fold(dom_tag_name(d, el), name);
}

/* A checked attribute (even checked="0") is the default. A click or
   property assignment overrides it without creating markup, consuming
   arena space or sending spurious attribute mutations. */
enum { DOM_DEFAULT, DOM_UNCHECKED, DOM_CHECKED };
static inline int dom_checked(const ddoc *d,int i) {
    if (i<0 || i>=d->count) return 0;
    unsigned state=d->nodes[i].check_state;
    return state ? state==DOM_CHECKED : dom_attr(d,i,"checked")!=0;
}

/* The same byte stores selectedness for options. Reading a menu
   must not create attributes or make its first option permanently
   selected. An explicit empty selection suppresses the default. */
static inline int dom_option_owner(const ddoc *d,int i) {
    for (int k=d->nodes[i].parent;k>=0;k=d->nodes[k].parent) {
        if (d->nodes[k].tag==T_SELECT) return k;
        if (dom_other_is(d,k,"template")) break;
    }
    return -1;
}

static inline int dom_next_option(const ddoc *d,int el,int after) {
    for (int i=dom_next(d,after,el);i>=0;i=dom_next(d,i,el))
        if (d->nodes[i].tag==T_OPTION && dom_option_owner(d,i)==el) return i;
    return -1;
}

static inline int dom_option_locked(const ddoc *d,int i) {
    int group=d->nodes[i].parent;
    return dom_attr(d,i,"disabled") ||
           (dom_other_is(d,group,"optgroup") && dom_attr(d,group,"disabled"));
}

static inline int dom_option_marked(const ddoc *d,int i) {
    int state=d->nodes[i].check_state;
    return state ? state==DOM_CHECKED : dom_attr(d,i,"selected")!=0;
}

static inline int dom_selected_option(const ddoc *d,int el) {
    int multiple=dom_attr(d,el,"multiple")!=0,first=-1,last=-1;
    for (int i=el;(i=dom_next_option(d,el,i))>=0;) {
        if (dom_option_marked(d,i)) {
            if (multiple) return i;
            last=i;
        }
        if (first<0 && !dom_option_locked(d,i)) first=i;
    }
    if (last>=0 || multiple || d->nodes[el].check_state==DOM_UNCHECKED) return last;
    const char *size=dom_attr(d,el,"size");
    int rows=0;
    if (size) {
        while (*size==' ' || *size=='\t') size++;
        while (*size>='0' && *size<='9' && rows<2) rows=rows*10+(*size++-'0');
    }
    return rows>1 ? -1 : first;
}

static inline int dom_selected(const ddoc *d,int i) {
    int el=dom_option_owner(d,i);
    if (el<0 || dom_attr(d,el,"multiple")) return dom_option_marked(d,i);
    return dom_selected_option(d,el)==i;
}

static inline int dom_option_index(const ddoc *d,int el,int option) {
    if (option<0) return -1;
    int index=0;
    for (int i=el;(i=dom_next_option(d,el,i))>=0;index++) if (i==option) return index;
    return -1;
}

static inline int dom_option_at(const ddoc *d,int el,int index) {
    if (index<0) return -1;
    for (int i=el;(i=dom_next_option(d,el,i))>=0;) if (!index--) return i;
    return -1;
}

static inline void dom_select_one(ddoc *d,int el,int option) {
    d->nodes[el].check_state=option<0 ? DOM_UNCHECKED : DOM_DEFAULT;
    for (int i=el;(i=dom_next_option(d,el,i))>=0;)
        d->nodes[i].check_state=i==option ? DOM_CHECKED : DOM_UNCHECKED;
}

static inline void dom_set_selected(ddoc *d,int i,int on) {
    int el=dom_option_owner(d,i);
    if (el>=0 && on && !dom_attr(d,el,"multiple")) dom_select_one(d,el,i);
    else d->nodes[i].check_state=on ? DOM_CHECKED : DOM_UNCHECKED;
}

static inline int dom_form_owner(const ddoc *d,int i) {
    if (i<0 || i>=d->count) return -1;
    const char *id=dom_attr(d,i,"form");
    if (id) {
        int owner=*id ? dom_by_id(d,id) : -1;
        return owner>=0 && d->nodes[owner].tag==T_FORM ? owner : -1;
    }
    for (int p=i;p>=0;p=d->nodes[p].parent)
        if (d->nodes[p].tag==T_FORM) return p;
    return -1;
}

/* Radio groups are scoped to a tree and form, even in a detached
   fragment. Template contents are a separate tree. Keep the previous
   member for restoring the group when a click is canceled. */
typedef struct { int node, state, other, other_state; } dom_choice;
static inline dom_choice dom_set_checked(ddoc *d,int i,int on) {
    dom_choice old={i,d->nodes[i].check_state,-1,0};
    d->nodes[i].check_state=on ? DOM_CHECKED : DOM_UNCHECKED;
    if (!on || d->nodes[i].tag!=T_INPUT) return old;
    const char *type=dom_attr(d,i,"type"),*name=dom_attr(d,i,"name");
    if (!type || !w_same_fold(type,"radio") || !name || !*name) return old;
    int owner=dom_form_owner(d,i), root=i;
    while (d->nodes[root].parent>=0 && !dom_other_is(d,root,"template"))
        root=d->nodes[root].parent;
    for (int k=d->nodes[root].first;k>=0;) {
        if (k!=i && d->nodes[k].tag==T_INPUT && dom_checked(d,k)) {
            const char *t=dom_attr(d,k,"type"), *nm=dom_attr(d,k,"name");
            if (t && w_same_fold(t,"radio") && nm && w_same(nm,name) && dom_form_owner(d,k)==owner) {
                old.other=k;
                old.other_state=d->nodes[k].check_state;
                d->nodes[k].check_state=DOM_UNCHECKED;
            }
        }
        if (dom_other_is(d,k,"template")) {
            while (k!=root && d->nodes[k].next<0) k=d->nodes[k].parent;
            k=k==root ? -1 : d->nodes[k].next;
        } else k=dom_next(d,k,root);
    }
    return old;
}

static inline void dom_cancel_choice(ddoc *d,dom_choice old) {
    if (old.node>=0 && old.node<d->count) d->nodes[old.node].check_state=old.state;
    if (old.other>=0 && old.other<d->count) d->nodes[old.other].check_state=old.other_state;
}

static inline int dom_first_summary(const ddoc *d, int el) {
    for (int i = d->nodes[el].first; i >= 0; i = d->nodes[i].next)
        if (dom_other_is(d, i, "summary")) return i;
    return -1;
}

/* Nested links and controls have their own default action. */
static inline int dom_details_target(const ddoc *d, int node) {
    for (int i = node; i >= 0; i = d->nodes[i].parent) {
        int t = d->nodes[i].tag;
        if ((t == T_A && dom_attr(d, i, "href")) || t == T_BUTTON || t == T_INPUT ||
            t == T_TEXTAREA || t == T_SELECT) return -1;
        if (dom_other_is(d, i, "summary")) {
            int p = d->nodes[i].parent;
            return dom_other_is(d, p, "details") && dom_first_summary(d, p) == i ? p : -1;
        }
        if (dom_other_is(d, i, "details"))
            return node == i && dom_first_summary(d, i) < 0 ? i : -1;
    }
    return -1;
}

/* --- shadow trees written into the page ------------------------------------
 *
 * <template shadowrootmode="open"> as an element's child is, in a browser
 * with shadow trees, what that element is drawn from: the template's
 * contents, with the element's own children put into the tree's <slot>s by
 * name (slot="x" into <slot name="x">, the rest into the slot with no name).
 * Lit and the component libraries write their pages this way, and MDN's
 * menus are closed only by a rule inside such a tree.
 *
 * This browser has no shadow trees, so the page is rearranged into what
 * would be drawn: the template's contents become the element's children,
 * and a slot takes the children assigned to it in place of its own (which
 * stay only when nothing was assigned). The tree's elements are marked with
 * its number (data-zs), its element with data-zh and the children put into
 * its slots with data-zl, so that its style sheets can be made to apply to
 * it alone (css.h, css_scope). Innermost first, so a tree inside a tree is
 * in place before the tree around it moves. How many there were. */
#define DOM_SLOTTED 256

static inline void dom_mark(ddoc *d, int top, const char *name, const char *value) {
    for (int i = top; i >= 0; i = dom_next(d, i, top))
        if (d->nodes[i].kind == DN_ELEMENT) dom_attr_set(d, i, name, value);
}

static inline int dom_shadows(ddoc *d) {
    int count = 0;
    for (int t = d->count - 1; t >= 0; t--) {
        if (d->nodes[t].kind != DN_ELEMENT || d->nodes[t].tag != T_OTHER) continue;
        if (!w_same_fold(dom_tag_name(d, t), "template")) continue;
        if (!dom_attr_fold(d, t, "shadowrootmode") && !dom_attr_fold(d, t, "shadowroot")) continue;
        int host = d->nodes[t].parent;
        if (host < 0 || d->nodes[host].kind != DN_ELEMENT) continue;
        count++;
        char num[12];
        int k = 0, v = count;
        char rev[12];
        while (v > 0 && k < 11) { rev[k++] = (char)('0' + v % 10); v /= 10; }
        for (int i = 0; i < k; i++) num[i] = rev[k - 1 - i];
        num[k] = 0;

        int light[DOM_SLOTTED], nl = 0;
        for (int c = d->nodes[host].first; c >= 0; c = d->nodes[c].next)
            if (c != t && nl < DOM_SLOTTED) light[nl++] = c;
        for (int i = 0; i < nl; i++) dom_unlink(d, light[i]);
        dom_unlink(d, t);

        int moved[DOM_SLOTTED], nm = 0;
        for (int c = d->nodes[t].first; c >= 0; c = d->nodes[c].next)
            if (nm < DOM_SLOTTED) moved[nm++] = c;
        for (int i = 0; i < nm; i++) {
            dom_append(d, host, moved[i]);
            dom_mark(d, moved[i], "data-zs", num);
        }
        dom_attr_set(d, host, "data-zh", num);

        int slots[64], ns = 0;
        for (int i = d->nodes[host].first; i >= 0 && ns < 64; i = dom_next(d, i, host))
            if (d->nodes[i].kind == DN_ELEMENT && d->nodes[i].tag == T_OTHER
                && w_same_fold(dom_tag_name(d, i), "slot")) slots[ns++] = i;
        for (int si = 0; si < ns; si++) {
            int sl = slots[si];
            const char *name = dom_attr(d, sl, "name");
            int named = name && *name;
            int got = 0;
            for (int i = 0; i < nl; i++) {
                int c = light[i];
                if (c < 0) continue;
                const char *want = d->nodes[c].kind == DN_ELEMENT ? dom_attr(d, c, "slot") : 0;
                int fits = named ? (want && w_same(want, name)) : !(want && *want);
                if (!fits) continue;
                if (!got) {
                    while (d->nodes[sl].first >= 0) dom_unlink(d, d->nodes[sl].first);
                    got = 1;
                }
                dom_append(d, sl, c);
                if (d->nodes[c].kind == DN_ELEMENT) dom_attr_set(d, c, "data-zl", num);
                light[i] = -1;
            }
        }
    }
    return count;
}

/* --- shadow trees a script attached, where they are drawn -------------------------------
 *
 * A shadow root a script attaches is a fragment of its own beside the page
 * (jsdom.h, attachShadow), and the layout walks one tree. So what is laid out
 * is a copy of the page in which each shadow tree is where it is drawn, as
 * dom_shadows arranges the ones written into the page: its contents are its
 * host's children, and each of its slots holds the host's children assigned
 * to it (by their slot attribute, the rest to the first slot with no name) in
 * place of its own, which stay only when none were. A host's children
 * assigned to no slot are not drawn, as in a browser.
 *
 * Everything is read from the page as the scripts left it, which does not
 * move, so the order the trees are taken in does not matter, and a node is
 * the same number in both: what the layout says of one can be told to the
 * scripts. The copy has nodes and attributes of its own and shares the
 * page's strings. What it adds goes after the page's last, where the page's
 * next string will go, so the copy is good until the page next changes; it
 * is made again before every layout. Nothing already there is written over.
 *
 * The marks are dom_shadows's, with each tree's own scope name (`scopes`,
 * "" for a tree with no style sheets of its own, which needs none): data-zs
 * on each element of the tree, data-zh on its host and data-zl on each
 * element put in one of its slots, which is what the tree's sheets are
 * scoped to (css.h, css_scope). How many trees were put in place. */
#define DOM_SCOPE 12
#define DOM_FLAT_SLOTS 64

/* A mark on the copy. A value the element already has is the page's string,
   so it is pointed at a new one rather than written over. */
static inline void dom_flat_mark(ddoc *d, int el, const char *name, const char *value) {
    if (!value[0] || el < 0 || d->nodes[el].kind != DN_ELEMENT) return;
    dnode *n = &d->nodes[el];
    for (int i = 0; i < n->attr_n; i++) {
        dattr *a = &d->attrs[n->attr_at + i];
        if (w_same(d->arena + a->name, name)) { a->value = dom_str(d, value, w_len(value)); return; }
    }
    dom_attr_set(d, el, name, value);
}

static inline int dom_flat_tree_ok(const ddoc *d, int h, int r) {
    return h >= 0 && h < d->count && r >= 0 && r < d->count && h != r
           && d->nodes[h].kind == DN_ELEMENT && d->nodes[r].parent < 0;
}

static inline int dom_flat(ddoc *out, const ddoc *d, const int *hosts, const int *roots,
                           const char (*scopes)[DOM_SCOPE], int n) {
    for (int i = 0; i < d->count; i++) out->nodes[i] = d->nodes[i];
    out->count = d->count;
    for (int i = 0; i < d->nattrs; i++) out->attrs[i] = d->attrs[i];
    out->nattrs = d->nattrs;
    out->npop = d->npop;
    for (int i=0; i<d->npop; i++) {
        out->popover[i] = d->popover[i];
        out->pop_source[i] = d->pop_source[i];
    }
    out->arena = d->arena;
    out->arena_cap = d->arena_cap;
    out->used = d->used;
    out->root = d->root;
    out->body = d->body;
    out->head = d->head;
    out->title = d->title;
    out->overflowed = d->overflowed;
    out->target = d->target;
    out->standards = d->standards;

    /* The marks first, while the copy is still the page's shape. */
    for (int t = 0; t < n; t++) {
        int h = hosts[t], r = roots[t];
        if (!dom_flat_tree_ok(d, h, r) || !scopes[t][0]) continue;
        dom_flat_mark(out, h, "data-zh", scopes[t]);
        for (int i = d->nodes[r].first; i >= 0; i = dom_next(d, i, r))
            dom_flat_mark(out, i, "data-zs", scopes[t]);
    }

    int placed = 0;
    for (int t = 0; t < n; t++) {
        int h = hosts[t], r = roots[t];
        if (!dom_flat_tree_ok(d, h, r)) continue;
        placed++;
        int light[DOM_SLOTTED], nl = 0;
        for (int c = d->nodes[h].first; c >= 0; c = d->nodes[c].next) {
            if (nl < DOM_SLOTTED) light[nl++] = c;
            dom_unlink(out, c);
        }
        for (int c = d->nodes[r].first; c >= 0; c = d->nodes[c].next) dom_append(out, h, c);

        int slots[DOM_FLAT_SLOTS], ns = 0;
        for (int i = d->nodes[r].first; i >= 0 && ns < DOM_FLAT_SLOTS; i = dom_next(d, i, r))
            if (d->nodes[i].kind == DN_ELEMENT && d->nodes[i].tag == T_OTHER
                && w_same_fold(dom_tag_name(d, i), "slot")) slots[ns++] = i;
        for (int si = 0; si < ns; si++) {
            int sl = slots[si];
            const char *name = dom_attr(d, sl, "name");
            if (!name) name = "";
            /* Only the first slot of a name is given anything. */
            int first = 1;
            for (int k = 0; k < si && first; k++) {
                const char *other = dom_attr(d, slots[k], "name");
                if (w_same(other ? other : "", name)) first = 0;
            }
            if (!first) continue;
            int got = 0;
            for (int i = 0; i < nl; i++) {
                int c = light[i], kind = d->nodes[c].kind;
                if (kind != DN_ELEMENT && kind != DN_TEXT) continue;
                const char *want = kind == DN_ELEMENT ? dom_attr(d, c, "slot") : 0;
                if (!w_same(want ? want : "", name)) continue;
                if (!got) {
                    while (out->nodes[sl].first >= 0) dom_unlink(out, out->nodes[sl].first);
                    got = 1;
                }
                dom_append(out, sl, c);
                dom_flat_mark(out, c, "data-zl", scopes[t]);
            }
        }
    }
    return placed;
}
