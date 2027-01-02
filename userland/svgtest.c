/* The drawing renderer.
 *
 * Unlike the other two picture tests there is no file from elsewhere to
 * compare against: an SVG is markup, so the input is written here in full
 * and what is checked is where the ink landed. That is the right check
 * anyway — the question is not "did it parse" but "is the shape in the right
 * place, the right colour, and the right way up".
 *
 * Coordinates go down the page, which is the mistake worth catching: a
 * drawing rendered upside down still looks like a drawing.
 */
#include "zelr.h"
#include "alloc.h"
#include "svg.h"

static int failed;

static void ok(const char *what, int cond) {
    puts(cond ? "  PASS  " : "  FAIL  ");
    puts(what);
    putc('\n');
    if (!cond) failed++;
}

static void okn(const char *what, int cond, int n) {
    puts(cond ? "  PASS  " : "  FAIL  ");
    puts(what);
    puts("  ");
    putn(n);
    putc('\n');
    if (!cond) failed++;
}

static picture p;

static int draw(const char *xml, int w, int h) {
    int n = 0;
    while (xml[n]) n++;
    return svg_render(xml, n, w, h, &p, 0xFFFFFF);
}

static int at(int x, int y) {
    if (!p.rgb || x < 0 || y < 0 || x >= p.w || y >= p.h) return -1;
    const u8 *q = p.rgb + (y * p.w + x) * 3;
    return (q[0] << 16) | (q[1] << 8) | q[2];
}

static int isred(int c)   { return c >= 0 && ((c >> 16) & 0xFF) > 180
                                   && ((c >> 8) & 0xFF) < 70 && (c & 0xFF) < 70; }
static int iswhite(int c) { return c == 0xFFFFFF; }

int main(void) {
    puts("drawings\n");

    /* A drawing's document is mapped, costing what it fills, and not taken
       from the heap, where all eleven megabytes of its tables were memory
       at once for every drawing. First, before anything else has used the
       heap and left a block that size free in it. */
    {
        u64 before = (u64)sbrk(0);
        int rc = draw("<svg width='20' height='20'><rect width='20' height='20' fill='red'/></svg>", 20, 20);
        u64 after = (u64)sbrk(0);
        okn("a drawing is read without taking its document from the heap (kilobytes the heap grew)",
            rc == SVG_OK && after - before < 1024 * 1024, (int)((after - before) / 1024));
    }

    {
        int rc = draw("<svg width='100%' height='100%'><circle cx='90%' cy='50%' r='4%' fill='red'/></svg>", 200, 40);
        ok("percentage geometry covers a wide viewport without a viewBox",
           rc == SVG_OK && isred(at(180,20)) && isred(at(184,20)) && iswhite(at(190,20)) && iswhite(at(100,20)));
        picture_free(&p);
        rc = draw("<svg viewBox='0 0 10 10' preserveAspectRatio='none'>"
                  "<rect width='50%' height='100%' fill='red'/></svg>", 100, 20);
        ok("unconstrained SVG scales the two axes independently",
           rc == SVG_OK && isred(at(1,18)) && isred(at(48,1)) && iswhite(at(52,10)));
        picture_free(&p);
        rc = draw("<svg viewBox='0 0 10 10' preserveAspectRatio='xMinYMax slice'>"
                  "<rect y='8' width='10' height='1' fill='red'/></svg>", 100, 20);
        ok("slice aligns the cropped drawing to the requested edge",
           rc == SVG_OK && isred(at(89,5)) && iswhite(at(89,15)));
        picture_free(&p);
        rc = draw("<svg><svg x='50%' width='50%' height='100%' viewBox='0 0 10 10' preserveAspectRatio='xMaxYMid meet'>"
                  "<rect width='50%' height='100%' fill='red'/></svg></svg>", 120, 40);
        ok("nested SVG establishes its own percentage basis",
           rc == SVG_OK && isred(at(90,20)) && iswhite(at(70,20)) && iswhite(at(110,20)));
        picture_free(&p);
    }

    {
        const char *xml = "<svg width='40' height='20'>"
            "<rect width='20' height='20' fill='red' fill-opacity='0.5'/>"
            "<rect x='10' width='20' height='20' fill='blue' fill-opacity='0.5'/></svg>";
        u8 *alpha = 0;
        int rc = svg_render_alpha(xml,w_len(xml),0,0,&p,0xffffff,&alpha);
        ok("inline coverage leaves clear space and keeps half-painted edges",
           rc == SVG_OK && alpha && !alpha[35] && alpha[5] == 127 && p.rgb[15] == 127 && !p.rgb[16]);
        ok("overlapping fills compose their coverage and premultiplied colour",
           rc == SVG_OK && alpha && alpha[15] == 191 && p.rgb[45] == 63 && p.rgb[47] == 127);
        free(alpha);
        picture_free(&p);
        rc = svg_render_alpha("<svg/>",6,10,10,&p,0,&alpha);
        ok("an empty drawing gives back neither plane",rc == SVG_NOTHING_IN_IT && !p.rgb && !alpha);
    }

    {
        int rc = draw("<svg width='60' height='20'><defs><style>/* exported */"
                      ".a,.b {fill:blue;fill-rule:evenodd}.a{fill:red}.other .c{fill:red}"
                      "</style></defs><g class='x a'><rect width='15' height='20'/></g>"
                      "<rect x='15' width='15' height='20' class='b' fill='red'/>"
                      "<rect x='30' width='15' height='20' class='b' style='fill:blue; fill: red ;'/>"
                      "<rect x='45' width='15' height='20' class='c'/></svg>",60,20);
        ok("embedded class lists, source order and inherited paint",
           rc==SVG_OK && isred(at(5,10)) && at(20,10)==0xff);
        ok("inline paint wins and an unsupported selector stays inactive",
           rc==SVG_OK && isred(at(35,10)) && at(50,10)==0);
        picture_free(&p);
        rc = draw("<svg width='80' height='20'><rect width='80' height='20' fill='url(#tone)'/>"
                  "<defs><linearGradient id='tone'><stop stop-color='red'/>"
                  "<stop offset='100%' stop-color='blue'/></linearGradient></defs></svg>",80,20);
        ok("a gradient declared after the shape crosses its bounding box",
           rc==SVG_OK && isred(at(5,10)) && (at(75,10)&255)>225
           && (at(40,10)&255)>120 && (at(40,10)&255)<137);
        picture_free(&p);
        rc = draw("<svg width='40' height='20'><defs><style>.a{stop-color:red}</style>"
                  "<linearGradient id='paint' gradientUnits='userSpaceOnUse' x2='20' "
                  "gradientTransform='matrix(-1 0 0 1 40 0)'>"
                  "<stop offset='0' class='a'/><stop offset='.5' class='a'/>"
                  "<stop offset='.5' style='stop-color:blue;stop-opacity:0.5'/>"
                  "</linearGradient><linearGradient id='linked' xlink:href='#paint'/></defs>"
                  "<rect width='40' height='20' fill='url(&quot;#linked&quot;)'/></svg>",40,20);
        ok("linked stops inherit a transform and retain a hard edge and transparency",
           rc==SVG_OK && isred(at(30,8)) && at(29,8)==0x7f7fff && at(5,8)==0x7f7fff);
        picture_free(&p);
        rc = draw("<svg width='40' height='20'><linearGradient id='g' href='#g'/>"
                  "<rect class='b' width='20' height='20'/>"
                  "<rect x='20' width='20' height='20' fill='url(#g)'/></svg>",40,20);
        ok("no style leakage between drawings and cyclic gradient links terminate",
           rc==SVG_OK && at(5,8)==0 && at(30,8)==0x9a9a9a);
        picture_free(&p);
    }

    /* --- a rectangle, where it was put ------------------------------------- */
    {
        int rc = draw("<svg width='40' height='40'>"
                      "<rect x='10' y='5' width='20' height='10' fill='red'/>"
                      "</svg>", 40, 40);
        okn("a drawing renders", rc == SVG_OK, rc);

        if (rc == SVG_OK) {
            ok("and a rectangle is where it was put", isred(at(20, 10)));
            ok("and not above it", iswhite(at(20, 2)));
            ok("and not below it", iswhite(at(20, 30)));
            ok("and not beside it", iswhite(at(3, 10)));

            /* Down the page, not up it. A drawing upside down still looks
               like a drawing, which is why this is asked directly. */
            ok("and y counts downward, not upward", iswhite(at(20, 35)));
            picture_free(&p);
        }
    }

    /* --- a viewBox, which is the whole point of the format ------------------
     *
     * The shapes are written in one set of coordinates and drawn at
     * whatever size is asked for. Ten units becoming a hundred pixels is
     * what lets a logo be a logo at any size. */
    {
        int rc = draw("<svg viewBox='0 0 10 10' width='10' height='10'>"
                      "<rect x='0' y='0' width='5' height='10' fill='red'/>"
                      "</svg>", 100, 100);
        okn("a drawing scales to the size it is asked for", rc == SVG_OK, rc);

        if (rc == SVG_OK) {
            okn("and comes out at that size", p.w == 100 && p.h == 100, p.w);
            ok("the half that was filled is filled", isred(at(25, 50)));
            ok("and the half that was not is not", iswhite(at(75, 50)));
            picture_free(&p);
        }
    }

    /* --- a path ------------------------------------------------------------- */
    {
        int rc = draw("<svg width='40' height='40'>"
                      "<path d='M 5 5 L 35 5 L 35 35 Z' fill='red'/>"
                      "</svg>", 40, 40);
        okn("a path renders", rc == SVG_OK, rc);

        if (rc == SVG_OK) {
            /* The triangle has its right angle at the bottom right, so
               inside is below the diagonal and near the right. */
            ok("the inside of a triangle is filled", isred(at(30, 25)));
            ok("and the outside of it is not", iswhite(at(8, 30)));
            picture_free(&p);
        }
    }

    /* --- relative commands and a closed shape --------------------------------
     *
     * Lower case means relative, and a path written entirely in relatives is
     * what a drawing program emits. Getting it wrong puts everything after
     * the first command in the wrong place. */
    {
        int rc = draw("<svg width='40' height='40'>"
                      "<path d='m 10 10 h 20 v 20 h -20 z' fill='red'/>"
                      "</svg>", 40, 40);
        okn("a path in relative commands renders", rc == SVG_OK, rc);
        if (rc == SVG_OK) {
            ok("and the square it draws is where it should be",
               isred(at(20, 20)));
            ok("and its corner is outside it", iswhite(at(5, 5)));
            ok("and so is the other one", iswhite(at(35, 35)));
            picture_free(&p);
        }
    }

    /* --- a transform ---------------------------------------------------------- */
    {
        int rc = draw("<svg width='40' height='40'>"
                      "<g transform='translate(20 0)'>"
                      "<rect x='0' y='10' width='10' height='10' fill='red'/>"
                      "</g></svg>", 40, 40);
        okn("a transform moves what is inside it", rc == SVG_OK, rc);
        if (rc == SVG_OK) {
            ok("the shape is where the transform put it", isred(at(25, 15)));
            ok("and not where it was written", iswhite(at(5, 15)));
            picture_free(&p);
        }
    }

    /* --- a circle --------------------------------------------------------------
     *
     * Four cubics, so this asks the one thing that tells a circle from the
     * square that contains it: the corners are outside. */
    {
        int rc = draw("<svg width='40' height='40'>"
                      "<circle cx='20' cy='20' r='15' fill='red'/></svg>", 40, 40);
        okn("a circle renders", rc == SVG_OK, rc);
        if (rc == SVG_OK) {
            ok("its middle is filled", isred(at(20, 20)));
            ok("and the edge of it is too", isred(at(20, 7)));
            ok("but its corners are not, which is what makes it a circle",
               iswhite(at(7, 7)) && iswhite(at(33, 33)));
            picture_free(&p);
        }
    }

    /* --- what is not filled ------------------------------------------------- */
    {
        int rc = draw("<svg width='40' height='40'>"
                      "<rect x='5' y='5' width='30' height='30' fill='none'/>"
                      "</svg>", 40, 40);
        /* Nothing was drawn at all, which is a real answer rather than a
           failure, and is different from a drawing this cannot read. */
        okn("a shape filled with nothing draws nothing",
            rc == SVG_NOTHING_IN_IT, rc);
    }

    /* --- both winding rules --------------------------------------------------
     *
     * Two squares, one inside the other, drawn the same way round. Under the
     * nonzero rule the middle is filled; under even-odd it is a hole. Pages
     * rely on both and a renderer that only has one draws rings as discs. */
    {
        const char *two = "<svg width='60' height='60'>"
                          "<path d='M5 5 H55 V55 H5 Z M20 20 H40 V40 H20 Z' "
                          "fill='red' fill-rule='evenodd'/></svg>";
        int rc = draw(two, 60, 60);
        okn("a shape with a hole in it renders", rc == SVG_OK, rc);
        if (rc == SVG_OK) {
            ok("the ring around the hole is filled", isred(at(10, 30)));
            ok("and under even-odd the middle is a hole", iswhite(at(30, 30)));
            picture_free(&p);
        }
    }

    /* --- a stroke -------------------------------------------------------------- */
    {
        int rc = draw("<svg width='40' height='40'>"
                      "<line x1='5' y1='20' x2='35' y2='20' "
                      "stroke='red' stroke-width='4'/></svg>", 40, 40);
        okn("a stroked line renders", rc == SVG_OK, rc);
        if (rc == SVG_OK) {
            ok("there is ink along the line", isred(at(20, 20)));
            ok("and none well away from it", iswhite(at(20, 5)));
            picture_free(&p);
        }
    }

    /* --- paint said once, for everything in a group -------------------------
     *
     * Fill and stroke are inherited: said on a <g>, or on the <svg> itself,
     * they apply to every shape inside that says nothing of its own. They
     * were read off each shape alone, so a logo drawn as one filled group
     * came out as a black silhouette. */
    {
        int rc = draw("<svg width='40' height='40'><g fill='red'>"
                      "<rect x='10' y='10' width='20' height='20'/>"
                      "</g></svg>", 40, 40);
        okn("a group's fill renders", rc == SVG_OK, rc);
        if (rc == SVG_OK) {
            ok("and colours the shape inside it", isred(at(20, 20)));
            picture_free(&p);
        }

        rc = draw("<svg width='40' height='40' fill='none' stroke='red' stroke-width='4'>"
                  "<rect x='10' y='10' width='20' height='20'/></svg>", 40, 40);
        if (rc == SVG_OK) {
            ok("a stroke said on the drawing itself outlines the shapes in it",
               isred(at(10, 20)));
            ok("and its fill of none leaves them hollow", iswhite(at(20, 20)));
            picture_free(&p);
        } else {
            okn("a drawing with its paint on the root renders", 0, rc);
        }

        rc = draw("<svg width='40' height='40'><g style='fill:red'>"
                  "<g><circle cx='20' cy='20' r='10'/></g></g></svg>", 40, 40);
        if (rc == SVG_OK) {
            ok("a fill in a group's style reaches a shape two groups down",
               isred(at(20, 20)));
            picture_free(&p);
        } else {
            okn("a drawing with nested groups renders", 0, rc);
        }

        rc = draw("<svg width='40' height='40'><g fill='red'>"
                  "<rect x='10' y='10' width='20' height='20' fill='none' stroke='red'/>"
                  "</g></svg>", 40, 40);
        if (rc == SVG_OK) {
            ok("and a shape's own paint still wins over its group's",
               iswhite(at(20, 20)));
            picture_free(&p);
        } else {
            okn("a shape overriding its group renders", 0, rc);
        }
    }

    /* --- what is there to be referred to, and paint that is not there -------- */
    {
        int rc = draw("<svg width='40' height='40'><defs>"
                      "<rect x='0' y='0' width='40' height='40' fill='red'/></defs>"
                      "<clipPath id='c'><rect x='0' y='0' width='40' height='40'/></clipPath>"
                      "<circle cx='20' cy='20' r='6' fill='red'/></svg>", 40, 40);
        if (rc == SVG_OK) {
            ok("a shape inside <defs> or a clip path is not drawn where it stands",
               iswhite(at(3, 3)) && isred(at(20, 20)));
            picture_free(&p);
        } else {
            okn("a drawing with <defs> in it renders", 0, rc);
        }

        /* Two groups side by side: the second is not inside the first, so
           it takes neither its paint nor its move. The parser used to let
           an end tag it had no name for close nothing. */
        rc = draw("<svg width='40' height='40'>"
                  "<g fill='red' transform='translate(0 0)'><rect x='0' y='0' width='20' height='40'/></g>"
                  "<g transform='translate(20 0)'><rect x='0' y='0' width='20' height='40'/></g>"
                  "</svg>", 40, 40);
        if (rc == SVG_OK) {
            ok("a group's paint stops at its end tag", isred(at(10, 20)) && at(30, 20) == 0);
            picture_free(&p);
        } else {
            okn("two groups side by side render", 0, rc);
        }

        rc = draw("<svg width='40' height='40'>"
                  "<rect x='0' y='0' width='40' height='40' fill='red'/>"
                  "<rect x='10' y='10' width='20' height='20' fill='transparent'/></svg>", 40, 40);
        if (rc == SVG_OK) {
            ok("a transparent fill leaves what is under it showing", isred(at(20, 20)));
            picture_free(&p);
        } else {
            okn("a drawing with a transparent fill renders", 0, rc);
        }

        rc = draw("<svg width='40' height='40'><polygon points='10,10 30,10 30,30 10,30' "
                  "fill='none' stroke='red' stroke-width='4'/></svg>", 40, 40);
        if (rc == SVG_OK) {
            ok("a stroked polygon is closed, its last corner joined to its first",
               isred(at(10, 20)));
            picture_free(&p);
        } else {
            okn("a stroked polygon renders", 0, rc);
        }
    }

    /* --- and what it refuses ---------------------------------------------------- */
    {
        okn("something that is not a drawing says so",
            draw("<html><body>not a drawing</body></html>", 40, 40)
            == SVG_NOT_SVG, SVG_NOT_SVG);
        ok("and a refusal leaves nothing to free", p.rgb == 0);
    }

    /* --- nothing was left behind -------------------------------------------- */
    {
        u32 before = heap_live();
        for (int i = 0; i < 20; i++) {
            if (draw("<svg width='40' height='40'>"
                     "<circle cx='20' cy='20' r='15' fill='red'/></svg>",
                     40, 40) == SVG_OK)
                picture_free(&p);
        }
        okn("twenty drawings rendered and freed leave the heap where it was",
            heap_live() <= before, (int)(heap_live() - before));
    }

    /* --- a viewBox, spelled the way drawings spell it -------------------
     *
     * With a capital B, which is the whole of this check. Attribute names
     * are folded to lower case by the parser, because HTML does not care
     * about their case, and this asked for the folded name by its
     * unfolded spelling and never found it. Nothing reported anything:
     * with no viewBox the fallback is a hundred by a hundred, so a wide
     * drawing asked for at two hundred by one hundred and twenty came out
     * at a hundred and twenty by seventy two -- the ratio of the height
     * to a square it never had. It looked like a drawing that worked.
     */
    {
        static const char VB[] =
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 60\">"
            "<rect x=\"0\" y=\"0\" width=\"100\" height=\"60\" fill=\"#e11d48\"/></svg>";

        picture p;
        int rc = svg_render(VB, (int)sizeof(VB) - 1, 200, 120, &p,
                            0xFFFFFF);
        okn("a drawing with a viewBox renders", rc == SVG_OK, rc);

        if (rc == SVG_OK) {
            okn("at the size it was asked for", p.w == 200 && p.h == 120,
                p.w);

            /* The rectangle is the whole of the viewBox, so scaled into
               the surface it is the whole of the surface. Counting the
               corners is the same question as "was the viewBox read", and
               it is the question a wrong scale answers no to. */
            int inked = 0;
            for (int i = 0; i < p.w * p.h; i++)
                if (p.rgb[i * 3] == 0xE1 && p.rgb[i * 3 + 1] == 0x1D
                    && p.rgb[i * 3 + 2] == 0x48) inked++;
            okn("and the drawing fills it rather than a corner of it",
                inked > 200 * 120 * 9 / 10, inked);
            picture_free(&p);
        }
    }

    /* --- a drawing written into a page ------------------------------------
     *
     * Drawn from the page's own tree rather than from markup of its own, on
     * the backdrop behind it (the picture is opaque), with currentColor the
     * colour of the words around it: an icon in a link is the link's colour,
     * and on a dark header a white logo drawn on white was a white box. */
    {
        static const char PAGE[] =
            "<html><body><p>before <svg width=20 height=20 viewBox=\"0 0 20 20\">"
            "<rect x=0 y=0 width=10 height=20 fill=\"currentColor\"/></svg> after</p></body></html>";
        ddoc *d = (ddoc *)malloc((u32)sizeof(ddoc));
        int root = -1;
        if (d) {
            dom_use_arena(d, 0, 0);
            dom_parse(d, PAGE, (int)sizeof(PAGE) - 1);
            for (int i = 0; i < d->count; i++)
                if (d->nodes[i].kind == DN_ELEMENT && d->nodes[i].tag == T_SVG) { root = i; break; }
        }
        int rc = root >= 0 ? svg_render_tree(d, root, 20, 20, &p, 0x123456, 0xFF0000) : -99;
        okn("an svg in a page is drawn from the page's tree", rc == SVG_OK && p.w == 20 && p.h == 20, rc);
        okn("currentColor is the colour it was given", isred(at(5, 10)), at(5, 10));
        okn("and the rest is the backdrop behind it", at(15, 10) == 0x123456, at(15, 10));
        picture_free(&p);

        /* One that arrived as a file of its own has no words around it:
           currentColor is black, as it was. */
        rc = draw("<svg width=\"20\" height=\"20\"><rect width=\"20\" height=\"20\" fill=\"currentColor\"/></svg>",
                  20, 20);
        okn("in a file of its own currentColor is black", rc == SVG_OK && at(10, 10) == 0x000000, at(10, 10));
        picture_free(&p);
        free(d);
    }

    /* --- arcs, rounded corners and <use> ------------------------------------------
     *
     * An arc was its chord, a rounded rectangle square, and <use>, which is
     * how a sprite of icons is drawn from, drew nothing. */
    {
        int rc = draw("<svg width='40' height='40'><path d='M5 20 A15 15 0 0 1 35 20 Z' fill='red'/></svg>", 40, 40);
        ok("an arc bulges as its radius says, the way its sweep says",
           rc == SVG_OK && isred(at(20, 8)) && iswhite(at(20, 24)) && iswhite(at(6, 8)));
        rc = draw("<svg width='40' height='40'><path d='M5 20 a15 15 0 1 0 30 0' fill='red'/></svg>", 40, 40);
        ok("and the other way, relative", rc == SVG_OK && isred(at(20, 32)) && iswhite(at(20, 8)));
        rc = draw("<svg width='40' height='40'><path d='M5 20a15 15 0 1030 0' fill='red'/></svg>", 40, 40);
        ok("and with its flags run into the number after them", rc == SVG_OK && isred(at(20, 32)) && iswhite(at(20, 8)));
        rc = draw("<svg width='40' height='40'><rect width='40' height='40' rx='12' fill='red'/></svg>", 40, 40);
        ok("a rectangle's corners are rounded by rx", rc == SVG_OK && iswhite(at(1, 1)) && iswhite(at(38, 38))
           && isred(at(20, 1)) && isred(at(1, 20)) && isred(at(20, 20)));
        rc = draw("<svg width='40' height='40' viewBox='0 0 40 40'><defs><symbol id='s' viewBox='0 0 10 10'>"
                  "<rect width='10' height='5' fill='red'/></symbol><rect id='r' width='6' height='6'/></defs>"
                  "<use href='#s'/><use xlink:href='#r' x='30' y='30' fill='red'/></svg>", 40, 40);
        ok("use draws a symbol fitted to the drawing, and an element moved and painted as the use says",
           rc == SVG_OK && isred(at(20, 10)) && iswhite(at(20, 25)) && isred(at(33, 33)) && iswhite(at(27, 33)));
    }

    /* A stroke's width is scaled by the transforms around it: a 4 wide line
       drawn at half size is 2 wide. */
    {
        int rc = draw("<svg width='40' height='40'><g transform='scale(0.5)'>"
                      "<line x1='0' y1='40' x2='80' y2='40' stroke='red' stroke-width='4'/></g></svg>", 40, 40);
        int tall = 0;
        for (int y = 14; y < 26; y++) if (isred(at(20, y))) tall++;
        okn("a stroke is as wide as the transforms around it make it", rc == SVG_OK && tall >= 1 && tall <= 3, tall);
    }

    /* The page's style sheet gives a drawing's root its paint over the
       root's own attributes (svg_root_paint): The Verge's wordmark is
       fill="white" with a dark fill in its sheet, and was drawn white on
       white. What a shape inside says of itself still stands. */
    {
        svg_root_paint("#d01010", "none");
        int rc = draw("<svg width='40' height='20' fill='white' stroke='blue'><rect width='20' height='20'/>"
                      "<rect x='20' width='20' height='20' fill='#ffffff'/></svg>", 40, 20);
        ok("the sheet's fill for the root beats its attribute, a shape's own fill still its own",
           rc == SVG_OK && isred(at(10, 10)) && iswhite(at(30, 10)));
        svg_root_paint(0, 0);
        rc = draw("<svg width='20' height='20' fill='white'><rect width='20' height='20'/></svg>", 20, 20);
        ok("and with nothing from a sheet the root's attribute is the paint again",
           rc == SVG_OK && iswhite(at(10, 10)));
    }
    /* An svg inside the drawing is a viewport of its own, at its x and y,
       its viewBox fitted into its width and height: a sheet of icons is
       written so, and the first icon covered the whole sheet. */
    {
        int rc = draw("<svg width='40' height='80' viewBox='0 0 40 80'>"
                      "<svg y='40' width='40' height='40' viewBox='0 0 400 400'>"
                      "<rect width='200' height='400' fill='red'/></svg></svg>", 40, 80);
        ok("a nested svg draws its viewBox into its own place",
           rc == SVG_OK && isred(at(10, 60)) && iswhite(at(30, 60)) && iswhite(at(10, 20)));
    }

    puts(failed ? "SVGTEST_FAIL\n" : "SVGTEST_PASS\n");
    return failed;
}
