#pragma once
#include "zelr.h"
#include "alloc.h"
#include "dom.h"
#include "png.h"
#include "css.h"

/* SVG, which is not a picture format at all.
 *
 * A PNG and a JPEG are pixels, compressed two different ways, and decoding
 * one is undoing that. An SVG is a drawing: shapes, in coordinates, at
 * whatever size you care to draw them. So there is nothing to decode. There
 * is a renderer, which is a different and larger thing, and this is the
 * smaller half of one.
 *
 * It matters because it is what a logo is now. The reason the browser showed
 * the word "Google" and no Google is that the logo is an SVG, and no amount
 * of PNG decoding was ever going to show it.
 *
 * What is here:
 *
 *   paths, with every command the format has except arcs written as arcs —
 *     move, line, horizontal, vertical, cubic, quadratic, their smooth
 *     forms, close, and each of those in relative coordinates
 *   rect, circle, ellipse, line, polyline, polygon, which are paths with a
 *     shorter spelling
 *   transforms: translate, scale, rotate, matrix, nested
 *   viewBox, so a drawing meant for one size lands at another
 *   fill and stroke, including simple embedded class rules, with both
 *     winding rules and local linear gradients on fills
 *
 * Filters, clipping, masks and text remain unsupported. A radial gradient
 * or pattern uses a grey fallback. Shapes inside a clip path or mask do
 * not contribute to the drawing.
 *
 * Curves are flattened to lines before anything is drawn. Filling is a
 * scanline: for every row, where does the outline cross it, and what is
 * inside. The edges are sampled four times a pixel each way, which is what
 * makes a diagonal a diagonal rather than a staircase.
 */

#define SVG_OK            0
#define SVG_NOT_SVG      -1
#define SVG_TOO_BIG      -2
#define SVG_NOTHING_IN_IT -3

#define SVG_MAX_PTS   16384      /* flattened points in one path */
#define SVG_MAX_SUB     256      /* subpaths in one path */
#define SVG_MAX_SIDE   2048
#define SVG_SUB           4      /* samples per pixel, each way */

typedef struct { float x, y; } svpt;

/* a c e
   b d f, the usual six of an affine transform. */
typedef struct { float a, b, c, d, e, f; } svmat;

typedef struct {
    svpt pts[SVG_MAX_PTS];
    int  n;
    int  start[SVG_MAX_SUB];     /* where each subpath begins */
    int  nsub;
} svpath;

/* --- transforms ----------------------------------------------------------- */

static inline svmat sv_identity(void) {
    svmat m = { 1, 0, 0, 1, 0, 0 };
    return m;
}

static inline svmat sv_mul(svmat x, svmat y) {
    svmat r;
    r.a = x.a * y.a + x.c * y.b;
    r.b = x.b * y.a + x.d * y.b;
    r.c = x.a * y.c + x.c * y.d;
    r.d = x.b * y.c + x.d * y.d;
    r.e = x.a * y.e + x.c * y.f + x.e;
    r.f = x.b * y.e + x.d * y.f + x.f;
    return r;
}

static inline svpt sv_apply(svmat m, float x, float y) {
    svpt p;
    p.x = m.a * x + m.c * y + m.e;
    p.y = m.b * x + m.d * y + m.f;
    return p;
}

/* --- reading numbers ------------------------------------------------------
 *
 * Path data is numbers with almost anything between them: commas, spaces, or
 * nothing at all when the sign makes the break. "10-20" is two numbers. */
/* The little trigonometry an arc needs, in floats, with nothing to ask for
   it: the square root is the instruction, sine and cosine the series after
   reducing into a half turn, and the arctangent a polynomial good to a
   ten-thousandth of a radian, which is far finer than a pixel. */
#define SV_PI 3.14159265358979f

static inline float sv_sqrt(float x) {
    if (!(x > 0)) return 0;
    float r;
    __asm__("sqrtss %1, %0" : "=x"(r) : "x"(x));
    return r;
}

static inline float sv_sin(float r) {
    while (r > SV_PI) r -= 2 * SV_PI;
    while (r < -SV_PI) r += 2 * SV_PI;
    float s = r, term = r;
    for (int k = 1; k < 10; k++) {
        term *= -r * r / (float)((2 * k) * (2 * k + 1));
        s += term;
    }
    return s;
}

static inline float sv_cos(float r) { return sv_sin(r + SV_PI / 2); }

static inline float sv_atan2(float y, float x) {
    float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax == 0 && ay == 0) return 0;
    float a = ax > ay ? ay / ax : ax / ay, s2 = a * a;
    float r = ((-0.0464964749f * s2 + 0.15931422f) * s2 - 0.327622764f) * s2 * a + a;
    if (ay > ax) r = SV_PI / 2 - r;
    if (x < 0) r = SV_PI - r;
    return y < 0 ? -r : r;
}

static inline int sv_space(char c) {
    return c == ' ' || c == ',' || c == '\t' || c == '\n' || c == '\r';
}

static inline float sv_number(const char **at) {
    const char *p = *at;
    while (*p && sv_space(*p)) p++;

    int neg = 0;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') p++;

    float v = 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + (float)(*p++ - '0');

    if (*p == '.') {
        p++;
        float scale = 0.1f;
        while (*p >= '0' && *p <= '9') {
            v += (float)(*p++ - '0') * scale;
            scale *= 0.1f;
        }
    }

    if (*p == 'e' || *p == 'E') {
        const char *save = p;
        p++;
        int eneg = 0;
        if (*p == '-') { eneg = 1; p++; }
        else if (*p == '+') p++;
        if (*p >= '0' && *p <= '9') {
            int ex = 0;
            while (*p >= '0' && *p <= '9') ex = ex * 10 + (*p++ - '0');
            if (ex > 30) ex = 30;
            for (int i = 0; i < ex; i++) v = eneg ? v * 0.1f : v * 10.0f;
        } else {
            p = save;
        }
    }

    *at = p;
    return neg ? -v : v;
}

static inline int sv_more(const char *p) {
    while (*p && sv_space(*p)) p++;
    return (*p >= '0' && *p <= '9') || *p == '-' || *p == '+' || *p == '.';
}

/* --- building a path ------------------------------------------------------ */

static inline void sv_begin(svpath *p) {
    if (p->nsub < SVG_MAX_SUB) p->start[p->nsub++] = p->n;
}

static inline void sv_add(svpath *p, svmat m, float x, float y) {
    if (p->n >= SVG_MAX_PTS) return;
    p->pts[p->n++] = sv_apply(m, x, y);
}

/* A cubic, as enough straight lines that the difference does not show. The
   number of them is fixed rather than worked out from how bent the curve is:
   sixteen is more than a letterform needs at the sizes a page draws one. */
static inline void sv_cubic(svpath *p, svmat m, float x0, float y0,
                            float x1, float y1, float x2, float y2,
                            float x3, float y3) {
    const int steps = 16;
    for (int i = 1; i <= steps; i++) {
        float t = (float)i / steps;
        float u = 1 - t;
        float x = u * u * u * x0 + 3 * u * u * t * x1
                + 3 * u * t * t * x2 + t * t * t * x3;
        float y = u * u * u * y0 + 3 * u * u * t * y1
                + 3 * u * t * t * y2 + t * t * t * y3;
        sv_add(p, m, x, y);
    }
}

/* An arc from (x1, y1) to (x2, y2) on an ellipse of radii rx, ry turned by
   rot degrees, the large or small way round, one way or the other. */
static inline void sv_arc(svpath *p, svmat m, float x1, float y1, float rx, float ry, float rot,
                          int large, int sweep, float x2, float y2) {
    if (rx < 0) rx = -rx;
    if (ry < 0) ry = -ry;
    if (rx == 0 || ry == 0 || (x1 == x2 && y1 == y2)) { sv_add(p, m, x2, y2); return; }
    float phi = rot * SV_PI / 180, cp = sv_cos(phi), sp = sv_sin(phi);
    float dx = (x1 - x2) / 2, dy = (y1 - y2) / 2;
    float x1p = cp * dx + sp * dy, y1p = -sp * dx + cp * dy;
    float lam = x1p * x1p / (rx * rx) + y1p * y1p / (ry * ry);
    if (lam > 1) { float k = sv_sqrt(lam); rx *= k; ry *= k; }
    float num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
    float den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
    float co = den > 0 ? sv_sqrt(num > 0 ? num / den : 0) : 0;
    if (large == sweep) co = -co;
    float cxp = co * rx * y1p / ry, cyp = -co * ry * x1p / rx;
    float cx = cp * cxp - sp * cyp + (x1 + x2) / 2, cy = sp * cxp + cp * cyp + (y1 + y2) / 2;
    float ux = (x1p - cxp) / rx, uy = (y1p - cyp) / ry, vx = (-x1p - cxp) / rx, vy = (-y1p - cyp) / ry;
    float t1 = sv_atan2(uy, ux);
    float dt = sv_atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    if (!sweep && dt > 0) dt -= 2 * SV_PI;
    if (sweep && dt < 0) dt += 2 * SV_PI;
    int n = (int)((dt < 0 ? -dt : dt) / (SV_PI / 2) + 0.999f);
    if (n < 1) n = 1;
    float step = dt / n, k = 4.0f / 3.0f * sv_sin(step / 4) / sv_cos(step / 4);
    float ex = x1, ey = y1;
    for (int i = 0; i < n; i++) {
        float a = t1 + step * i, b = a + step;
        float ca = sv_cos(a), sa = sv_sin(a), cb = sv_cos(b), sb = sv_sin(b);
        float bx = cx + rx * cp * cb - ry * sp * sb, by = cy + rx * sp * cb + ry * cp * sb;
        float dax = -rx * cp * sa - ry * sp * ca, day = -rx * sp * sa + ry * cp * ca;
        float dbx = -rx * cp * sb - ry * sp * cb, dby = -rx * sp * sb + ry * cp * cb;
        if (i == n - 1) { bx = x2; by = y2; }
        sv_cubic(p, m, ex, ey, ex + k * dax, ey + k * day, bx - k * dbx, by - k * dby, bx, by);
        ex = bx; ey = by;
    }
}

/* --- path data ------------------------------------------------------------ */

/* An arc's flag: one digit, which needs nothing after it before the next
   number. Icon tools write "a.5.5 0 01.016.707", the flags 0 and 1 run into
   the x that follows; read as numbers, 01.016 was one flag and every number
   after it moved along one, so Bandcamp's outlined sparkles were drawn as
   wedges joining their strokes. */
static inline int sv_flag(const char **at) {
    const char *p = *at;
    while (*p && sv_space(*p)) p++;
    int f = 0;
    if (*p == '0' || *p == '1') f = *p++ - '0';
    *at = p;
    return f;
}

static inline void sv_path_data(svpath *path, svmat m, const char *d) {
    float x = 0, y = 0;            /* where the pen is */
    float sx = 0, sy = 0;          /* where this subpath started */
    float cx = 0, cy = 0;          /* the last control point, for smooth forms */
    char last = 0;
    int have_control = 0;

    const char *p = d;
    while (*p) {
        while (*p && sv_space(*p)) p++;
        if (!*p) break;

        char cmd = *p;
        if ((cmd >= '0' && cmd <= '9') || cmd == '-' || cmd == '+' || cmd == '.') {
            /* A repeated command: another set of numbers means do it again,
               except that a repeated moveto is a lineto, which is a rule
               that exists to catch people out. */
            cmd = last == 'M' ? 'L' : last == 'm' ? 'l' : last;
            if (!cmd) break;
        } else {
            p++;
        }
        last = cmd;

        int rel = cmd >= 'a' && cmd <= 'z';
        char c = (char)(rel ? cmd - 32 : cmd);

        if (c == 'M') {
            float nx = sv_number(&p), ny = sv_number(&p);
            x = rel ? x + nx : nx;
            y = rel ? y + ny : ny;
            sx = x; sy = y;
            sv_begin(path);
            sv_add(path, m, x, y);
            have_control = 0;
        } else if (c == 'L') {
            float nx = sv_number(&p), ny = sv_number(&p);
            x = rel ? x + nx : nx;
            y = rel ? y + ny : ny;
            sv_add(path, m, x, y);
            have_control = 0;
        } else if (c == 'H') {
            float nx = sv_number(&p);
            x = rel ? x + nx : nx;
            sv_add(path, m, x, y);
            have_control = 0;
        } else if (c == 'V') {
            float ny = sv_number(&p);
            y = rel ? y + ny : ny;
            sv_add(path, m, x, y);
            have_control = 0;
        } else if (c == 'C' || c == 'S') {
            float x1, y1;
            if (c == 'C') {
                x1 = sv_number(&p); y1 = sv_number(&p);
                if (rel) { x1 += x; y1 += y; }
            } else {
                /* Smooth: the first control point is the last one mirrored,
                   which is what makes a run of curves continuous. */
                x1 = have_control ? 2 * x - cx : x;
                y1 = have_control ? 2 * y - cy : y;
            }
            float x2 = sv_number(&p), y2 = sv_number(&p);
            float x3 = sv_number(&p), y3 = sv_number(&p);
            if (rel) { x2 += x; y2 += y; x3 += x; y3 += y; }

            sv_cubic(path, m, x, y, x1, y1, x2, y2, x3, y3);
            cx = x2; cy = y2;
            have_control = 1;
            x = x3; y = y3;
        } else if (c == 'Q' || c == 'T') {
            float qx, qy;
            if (c == 'Q') {
                qx = sv_number(&p); qy = sv_number(&p);
                if (rel) { qx += x; qy += y; }
            } else {
                qx = have_control ? 2 * x - cx : x;
                qy = have_control ? 2 * y - cy : y;
            }
            float x2 = sv_number(&p), y2 = sv_number(&p);
            if (rel) { x2 += x; y2 += y; }

            /* A quadratic is a cubic whose control points are two thirds of
               the way to the single one. */
            sv_cubic(path, m, x, y,
                     x + 2.0f / 3.0f * (qx - x), y + 2.0f / 3.0f * (qy - y),
                     x2 + 2.0f / 3.0f * (qx - x2), y2 + 2.0f / 3.0f * (qy - y2),
                     x2, y2);
            cx = qx; cy = qy;
            have_control = 1;
            x = x2; y = y2;
        } else if (c == 'A') {
            /* An elliptical arc. It was drawn as its chord, which flattened
               every rounded corner and circle an icon makes this way. The
               standard's own steps (its appendix on arcs): the centre found
               from the ends, the radii grown if they cannot reach, and the
               turn drawn as a cubic for each quarter of it. */
            float rx = sv_number(&p), ry = sv_number(&p), rot = sv_number(&p);
            int large = sv_flag(&p), sweep = sv_flag(&p);
            float nx = sv_number(&p), ny = sv_number(&p);
            float x2 = rel ? x + nx : nx, y2 = rel ? y + ny : ny;
            sv_arc(path, m, x, y, rx, ry, rot, large != 0, sweep != 0, x2, y2);
            x = x2; y = y2;
            have_control = 0;
        } else if (c == 'Z') {
            sv_add(path, m, sx, sy);
            x = sx; y = sy;
            have_control = 0;
        } else {
            break;                          /* something this does not know */
        }
    }
}

/* --- filling ---------------------------------------------------------------
 *
 * A scanline fill with the edges sampled several times per pixel row, and
 * the crossings within a row turned into fractional coverage across it. That
 * is what makes an outline smooth: a pixel the edge passes through halfway
 * is half the colour, rather than in or out.
 */
typedef struct {
    u8 *rgb, *coverage;
    int w, h;
    float vw, vh;
} svcanvas;

static inline void sv_span(float *cov, int w, float x0, float x1) {
    if (x1 < x0) { float t = x0; x0 = x1; x1 = t; }
    if (x1 <= 0 || x0 >= (float)w) return;
    if (x0 < 0) x0 = 0;
    if (x1 > (float)w) x1 = (float)w;

    int a = (int)x0, b = (int)x1;
    if (a == b) {
        cov[a] += x1 - x0;
        return;
    }
    cov[a] += (float)(a + 1) - x0;
    for (int i = a + 1; i < b; i++) cov[i] += 1.0f;
    if (b < w) cov[b] += x1 - (float)b;
}

/* The fill takes the points and where the subpaths begin, rather than a
 * whole svpath.
 *
 * Because an svpath is a hundred and thirty kilobytes and a program's stack
 * is sixty four, so a function that wanted one of its own to draw a four
 * sided shape ran off the end of the stack into nothing. It is the same
 * mistake the kernel made with its own stacks and found by painting them;
 * ring 3 has no such paint, so the rule here is simply that nothing puts one
 * of these on the stack.
 *
 * The coverage is worked out here and handed a row at a time to a painter:
 * this file's paints an opaque colour, and a page's canvas (jscanvas.h)
 * paints colours, gradients and pictures with their transparency through
 * the same rows. cov[x] runs from 0 to 1, and only x0 to x1 (past the end)
 * can be other than 0.
 */
typedef void (*sv_row_fn)(void *ctx, int y, const float *cov, int x0, int x1);

static inline void sv_cover(int w, int h, const svpt *pts, int n, const int *start, int nsub,
                            int evenodd, sv_row_fn paint, void *ctx) {
    if (n < 2 || nsub < 1 || w <= 0 || h <= 0) return;

    float miny = pts[0].y, maxy = pts[0].y, minx = pts[0].x, maxx = pts[0].x;
    for (int i = 1; i < n; i++) {
        if (pts[i].y < miny) miny = pts[i].y;
        if (pts[i].y > maxy) maxy = pts[i].y;
        if (pts[i].x < minx) minx = pts[i].x;
        if (pts[i].x > maxx) maxx = pts[i].x;
    }
    if (!(miny < (float)h) || !(maxy > 0) || !(minx < (float)w) || !(maxx > 0)) return;
    int y0 = miny < 0 ? 0 : (int)miny, y1 = maxy >= (float)h ? h : (int)maxy + 1;
    int x0 = minx < 0 ? 0 : (int)minx, x1 = maxx >= (float)w ? w : (int)maxx + 1;
    if (y0 >= y1 || x0 >= x1) return;

    float *cov = (float *)malloc((u32)(w * (int)sizeof(float)));
    if (!cov) return;
    for (int i = 0; i < w; i++) cov[i] = 0;

    /* Crossings of one sub-scanline: where, and which way the edge was
       going, which is what the nonzero rule needs. */
    float xs[256];
    int dirs[256];

    for (int y = y0; y < y1; y++) {
        for (int i = x0; i < x1; i++) cov[i] = 0;

        for (int sub = 0; sub < SVG_SUB; sub++) {
            float sy = (float)y + ((float)sub + 0.5f) / SVG_SUB;
            int crossings = 0;

            for (int s = 0; s < nsub && crossings < 250; s++) {
                int from = start[s];
                int to = (s + 1 < nsub) ? start[s + 1] : n;
                if (to - from < 2) continue;

                for (int i = from; i < to && crossings < 250; i++) {
                    /* The last point joins back to the first: a fill always
                       closes, whether the path said so or not. */
                    svpt p0 = pts[i];
                    svpt p1 = pts[i + 1 < to ? i + 1 : from];

                    if ((p0.y <= sy && p1.y > sy) || (p1.y <= sy && p0.y > sy)) {
                        float t = (sy - p0.y) / (p1.y - p0.y);
                        xs[crossings] = p0.x + t * (p1.x - p0.x);
                        dirs[crossings] = p1.y > p0.y ? 1 : -1;
                        crossings++;
                    }
                }
            }
            if (crossings < 2) continue;

            /* Sorted, because the spans between them are what is inside. */
            for (int i = 1; i < crossings; i++) {
                float kx = xs[i];
                int kd = dirs[i];
                int j = i - 1;
                while (j >= 0 && xs[j] > kx) {
                    xs[j + 1] = xs[j];
                    dirs[j + 1] = dirs[j];
                    j--;
                }
                xs[j + 1] = kx;
                dirs[j + 1] = kd;
            }

            if (evenodd) {
                for (int i = 0; i + 1 < crossings; i += 2)
                    sv_span(cov, w, xs[i], xs[i + 1]);
            } else {
                int wind = 0;
                for (int i = 0; i + 1 < crossings; i++) {
                    wind += dirs[i];
                    if (wind != 0) sv_span(cov, w, xs[i], xs[i + 1]);
                }
            }
        }

        for (int x = x0; x < x1; x++) cov[x] *= 1.0f / SVG_SUB;
        paint(ctx, y, cov, x0, x1);
    }

    free(cov);
}

typedef struct { svcanvas *cv; int r, g, b; float alpha; } sv_flat;

static inline void sv_blend(svcanvas *cv, int at, float a, float r, float g, float b) {
    if (!(a > 0.002f)) return;
    if (a > 1) a = 1;
    if (cv->coverage) {
        u8 *opacity = cv->coverage + at;
        *opacity = (u8)(*opacity + (255 - *opacity) * a);
    }
    u8 *px = cv->rgb + at * 3;
    px[0] = (u8)(px[0] + (r - px[0]) * a);
    px[1] = (u8)(px[1] + (g - px[1]) * a);
    px[2] = (u8)(px[2] + (b - px[2]) * a);
}

static inline void sv_flat_row(void *ctx, int y, const float *cov, int x0, int x1) {
    const sv_flat *f = (const sv_flat *)ctx;
    for (int x = x0; x < x1; x++)
        sv_blend(f->cv, y*f->cv->w+x, cov[x]*f->alpha, f->r, f->g, f->b);
}

static inline void sv_fill_pts(svcanvas *cv, const svpt *pts, int n,
                               const int *start, int nsub, u32 colour,
                               int evenodd, float alpha) {
    sv_flat f;
    f.cv = cv;
    f.r = (int)((colour >> 16) & 0xFF);
    f.g = (int)((colour >> 8) & 0xFF);
    f.b = (int)(colour & 0xFF);
    f.alpha = alpha;
    sv_cover(cv->w, cv->h, pts, n, start, nsub, evenodd, sv_flat_row, &f);
}

static inline void sv_fill(svcanvas *cv, const svpath *path, u32 colour,
                           int evenodd, float alpha) {
    sv_fill_pts(cv, path->pts, path->n, path->start, path->nsub,
                colour, evenodd, alpha);
}

/* A stroke, as a filled quadrilateral per segment plus a square at each
   joint. Not what a real stroker does — that offsets the outline and solves
   the joins properly — and indistinguishable from it at the widths a logo
   uses. */
static inline void sv_stroke(svcanvas *cv, const svpath *path, u32 colour,
                             float width, float alpha) {
    if (width < 0.6f) width = 0.6f;
    float half = width / 2;

    for (int s = 0; s < path->nsub; s++) {
        int from = path->start[s];
        int to = (s + 1 < path->nsub) ? path->start[s + 1] : path->n;

        for (int i = from; i + 1 < to; i++) {
            svpt p0 = path->pts[i], p1 = path->pts[i + 1];
            float dx = p1.x - p0.x, dy = p1.y - p0.y;

            float len2 = dx * dx + dy * dy;
            if (len2 < 0.0001f) continue;

            /* One over the length, by Newton's method: there is no square
               root to call here. Three rounds from a halfway guess is more
               than a coordinate needs. */
            float guess = len2 > 1 ? len2 * 0.5f : 1.0f;
            for (int k = 0; k < 12; k++) guess = 0.5f * (guess + len2 / guess);
            float nx = -dy / guess * half, ny = dx / guess * half;

            /* Four points and one subpath, on the stack, which is
               thirty six bytes rather than the hundred and thirty
               kilobytes a whole path would be. */
            svpt quad[4];
            int one[1] = { 0 };
            quad[0].x = p0.x + nx; quad[0].y = p0.y + ny;
            quad[1].x = p1.x + nx; quad[1].y = p1.y + ny;
            quad[2].x = p1.x - nx; quad[2].y = p1.y - ny;
            quad[3].x = p0.x - nx; quad[3].y = p0.y - ny;
            sv_fill_pts(cv, quad, 4, one, 1, colour, 0, alpha);
        }
    }
}

/* --- the drawing, as a document ------------------------------------------
 *
 * An SVG is markup, so the same parser that reads a page reads this: the
 * shapes are elements and everything about them is an attribute. What is
 * below walks that, keeping a transform as it descends, and draws whatever
 * it recognises.
 */

/* Drawings exported from editors often keep their palette in a style
   element under defs. Collect simple class rules once per drawing. Keep
   this separate from the page sheet, including when drawing an image in
   a canvas. Unsupported selectors must never become global rules. */
typedef struct { const char *name, *body; int len; } sv_class_rule;
static sv_class_rule sv_rules[128];
static int sv_nrules;
static int sv_ramps[128], sv_nramps;

static inline void sv_styles(const ddoc *d, int root) {
    static char sheet[16384];
    int used = 0;
    sv_nrules = sv_nramps = 0;
    for (int el = root; el >= 0; el = dom_next(d, el, root)) {
        if (d->nodes[el].kind != DN_ELEMENT) continue;
        if (sv_nramps < 128 && dom_other_is(d, el, "lineargradient"))
            sv_ramps[sv_nramps++] = el;
        if (d->nodes[el].tag != T_STYLE || used >= (int)sizeof(sheet)-1 || sv_nrules >= 128)
            continue;
        char *p = sheet + used;
        int n = dom_text_content(d, el, p, sizeof(sheet)-used);
        used += n+1;
        for (int i = 0; i < n && sv_nrules < 128; ) {
            i = css_skip(p, n, i);
            int open = css_list_end(p, n, i, '{');
            if (open == n || p[open] != '{') break;
            int close = css_list_end(p, n, open+1, '}');
            if (close == n || p[close] != '}' || css_list_end(p, close, open+1, '{') != close) break;
            p[close] = 0;
            while (i < open && sv_nrules < 128) {
                int end = css_list_end(p, open, i, ',');
                int start = css_skip(p, end, i);
                if (start < end && p[start] == '.') {
                    int k = ++start;
                    while (k < end && css_ident(p[k])) k++;
                    if (k > start && css_skip(p, end, k) == end)
                        sv_rules[sv_nrules++] = (sv_class_rule){p+start, p+open+1, k-start};
                }
                i = end+1;
            }
            i = close+1;
        }
    }
}

static inline const char *sv_decl(const char *st, const char *name) {
    if (!st) return 0;
    const char *v = 0;
    int n = w_len(st);
    for (int i = 0; i < n; ) {
        i = css_skip(st, n, i);
        int end = css_list_end(st, n, i, ';'), k = i;
        while (k < end && css_ident(st[k])) k++;
        if (css_named(st+i, k-i, name)) {
            k = css_skip(st, end, k);
            if (k < end && st[k] == ':' && (k = css_skip(st, end, k+1)) < end)
                v = st+k;
        }
        i = end+1;
    }
    return v;
}

static inline const char *sv_said(const ddoc *d, int el, const char *name) {
    const char *v = sv_decl(dom_attr(d, el, "style"), name);
    if (v) return v;
    if (sv_nrules && dom_attr(d, el, "class")) {
        for (int i = sv_nrules-1; i >= 0; i--) {
            const sv_class_rule *r = &sv_rules[i];
            if (dom_has_class(d, el, r->name, r->len) && (v = sv_decl(r->body, name)))
                return v;
        }
    }
    v = dom_attr(d, el, name);
    return v && *v ? v : 0;
}

/* The way fill and stroke and their kin are inherited: from the nearest of
   this element and its ancestors, up to and including the drawing's own
   <svg>, that says anything. A group that set a fill used to colour none of
   its shapes, which came out black -- the default -- and a logo drawn as one
   <g fill="..."> round its paths came out as a black silhouette. */
/* What a <use> is drawing: the element it names (sv_use_top) and itself
   (sv_use_at). What is drawn there inherits from the <use>, not from where
   it was written. -1 when nothing is being used. */
static int sv_use_top = -1, sv_use_at = -1;

static inline int sv_up(const ddoc *d, int a) {
    if (a == sv_use_top && sv_use_at >= 0) return sv_use_at;
    return d->nodes[a].parent;
}

/* The root's fill and stroke as the page's style sheet gives them, for a
   drawing written into the page (svg_root_paint, set by whoever draws it):
   a sheet's rule beats what the element's attributes say, so The Verge's
   wordmark, fill="white" with fill: var(--ink) dark in its sheet, is
   drawn dark. An empty string when the sheet said nothing. */
static char sv_root_fill[24], sv_root_stroke[24];

static inline void svg_root_paint(const char *fill, const char *stroke) {
    int i = 0;
    for (; fill && fill[i] && i < 23; i++) sv_root_fill[i] = fill[i];
    sv_root_fill[i] = 0;
    for (i = 0; stroke && stroke[i] && i < 23; i++) sv_root_stroke[i] = stroke[i];
    sv_root_stroke[i] = 0;
}

static inline const char *sv_inherit(const ddoc *d, int el, int root, const char *name) {
    for (int a = el; a >= 0; a = sv_up(d, a)) {
        if (a == root && name[0] == 'f' && !name[4] && sv_root_fill[0]) return sv_root_fill;
        if (a == root && name[0] == 's' && name[1] == 't' && !name[6] && sv_root_stroke[0]) return sv_root_stroke;
        const char *v = sv_said(d, a, name);
        if (v) return v;
        if (a == root) break;
    }
    return 0;
}

static inline float sv_inherit_num(const ddoc *d, int el, int root, const char *name,
                                   float dflt) {
    const char *v = sv_inherit(d, el, root, name);
    if (!v) return dflt;
    const char *at = v;
    return sv_number(&at);
}

/* Whether a paint that was said is one to draw, and its colour: "none" is a
   real answer, and a different one from saying nothing. */
/* What currentColor is while a drawing is drawn: the colour of the words
   around a drawing written into a page (svg_render_tree), black for one
   that arrived as a file of its own. An icon that says fill="currentColor"
   is drawn in its link's colour, which is the point of saying it. */
static u32 sv_ink;

static inline int sv_paint_value(const char *v, u32 *out) {
    while (*v == ' ') v++;
    if (w_starts_fold(v, "none")) return 0;
    if (w_starts_fold(v, "currentcolor")) { *out = sv_ink; return 1; }
    /* The style sheet's colour for "transparent" is white, which is right
       for a page's background and wrong here: it drew a white shape over
       whatever was under it. */
    if (w_starts_fold(v, "transparent")) return 0;

    /* Fallback for unsupported paint servers. */
    if (w_starts_fold(v, "url(")) { *out = 0x9A9A9A; return 1; }

    /* Named colours in a list of declarations must end before the
       semicolon or the whitespace preceding it. */
    char token[256];
    int n = 0;
    while (n < 255 && v[n] && v[n] != ';') n++;
    if (v[n] && v[n] != ';') return 0;
    while (n && css_space(v[n-1])) n--;
    memcpy(token, v, n);
    token[n] = 0;
    return css_color(token, out);
}

/* Elements whose contents are there to be referred to, not drawn where they
   stand: a clip path, a mask, a pattern tile, a marker, a symbol waiting for
   a <use>, and <defs>, which holds all of them. Their shapes used to be
   painted like any other, black, over the drawing. */
static inline int sv_unpainted(const ddoc *d, int el) {
    const char *t = dom_tag_name(d, el);
    return w_same_fold(t, "defs") || w_same_fold(t, "clippath") || w_same_fold(t, "mask")
        || w_same_fold(t, "symbol") || w_same_fold(t, "pattern") || w_same_fold(t, "marker");
}

static inline float sv_units(const char *v, float scale, float fallback) {
    if (!v) return fallback;
    float n = sv_number(&v);
    if (!(n >= -1e8f && n <= 1e8f)) return fallback;
    return *v == '%' ? .01f*n*scale : n;
}

/* Fit a viewBox to an image, a nested viewport or a referenced symbol.
   Slice leaves negative offsets. The canvas clips the excess. */
static inline svmat sv_fit(const ddoc *d, int el, float x, float y, float bw, float bh, float w, float h) {
    const char *p = dom_attr_fold(d, el, "preserveAspectRatio");
    if (!p) p = "";
    while (sv_space(*p)) p++;
    if (w_starts_fold(p, "defer") && sv_space(p[5])) {
        p += 5;
        while (sv_space(*p)) p++;
    }
    float sx = w/bw, sy = h/bh, ax = .5f, ay = .5f;
    if (!w_starts_fold(p, "none")) {
        if (w_starts_fold(p, "xmin")) ax = 0;
        else if (w_starts_fold(p, "xmax")) ax = 1;
        if (w_starts_fold(p, "xmin") || w_starts_fold(p, "xmid") || w_starts_fold(p, "xmax")) {
            if (w_starts_fold(p+4, "ymin")) ay = 0;
            else if (w_starts_fold(p+4, "ymax")) ay = 1;
        }
        while (*p && !sv_space(*p)) p++;
        while (sv_space(*p)) p++;
        int slice = w_starts_fold(p, "slice");
        sx = sy = (slice ? sx > sy : sx < sy) ? sx : sy;
    }
    return (svmat){sx, 0, 0, sy, (w-bw*sx)*ax-x*sx, (h-bh*sy)*ay-y*sy};
}

/* An <svg> inside the drawing is a viewport of its own: placed at its x and
   y, its viewBox fitted into its width and height as the outer one's is.
   Wikipedia's sprite is a sheet of icons, each a nested svg at its own y
   with its own viewBox; drawn in the sheet's coordinates, the first, a
   logo whose viewBox is 612 wide, covered the whole sheet. */
static inline svmat sv_viewport(const ddoc *d, int el, svmat parent, float *pw, float *ph) {
    svmat at = sv_identity();
    at.e = sv_units(dom_attr(d, el, "x"), *pw, 0);
    at.f = sv_units(dom_attr(d, el, "y"), *ph, 0);
    svmat m = sv_mul(parent, at);
    float w = sv_units(dom_attr(d, el, "width"), *pw, *pw);
    float h = sv_units(dom_attr(d, el, "height"), *ph, *ph);
    if (!(w > 0 && h > 0)) return m;
    *pw = w; *ph = h;
    const char *vb = dom_attr_fold(d, el, "viewBox");
    if (!vb || !*vb) return m;
    float bx = sv_number(&vb), by = sv_number(&vb), bw = sv_number(&vb), bh = sv_number(&vb);
    if (!(bw > 0 && bh > 0)) return m;
    *pw = bw; *ph = bh;
    return sv_mul(m, sv_fit(d, el, bx, by, bw, bh, w, h));
}

static inline svmat sv_transform_list(const char *v, svmat parent) {
    if (!v || !*v) return parent;

    svmat m = parent;
    const char *p = v;
    while (*p) {
        while (*p && (sv_space(*p) || *p == ')')) p++;
        if (!*p) break;

        const char *name = p;
        while (*p && *p != '(') p++;
        if (!*p) break;
        p++;

        float a[6] = {0};
        int n = 0;
        while (n < 6 && sv_more(p)) a[n++] = sv_number(&p);

        svmat t = sv_identity();
        if (!n) break;
        if (w_starts_fold(name, "translate")) {
            t.e = a[0];
            t.f = n > 1 ? a[1] : 0;
        } else if (w_starts_fold(name, "scale")) {
            t.a = a[0];
            t.d = n > 1 ? a[1] : a[0];
        } else if (w_starts_fold(name, "matrix") && n >= 6) {
            t.a = a[0]; t.b = a[1]; t.c = a[2];
            t.d = a[3]; t.e = a[4]; t.f = a[5];
        } else if (w_starts_fold(name, "rotate") && n >= 1) {
            /* Degrees, and there is no sine here to ask for either, so the
               series again. Reduced into a turn first, because the series
               is only quick near zero. */
            float deg = a[0];
            if (!(deg >= -360000 && deg <= 360000)) break;
            while (deg > 180) deg -= 360;
            while (deg < -180) deg += 360;
            float r = deg * 3.14159265358979f / 180.0f;

            float sn = r, term = r;
            for (int k = 1; k < 10; k++) {
                term *= -r * r / (float)((2 * k) * (2 * k + 1));
                sn += term;
            }
            float cs = 1, ct = 1;
            for (int k = 1; k < 10; k++) {
                ct *= -r * r / (float)((2 * k - 1) * (2 * k));
                cs += ct;
            }
            t.a = cs; t.b = sn; t.c = -sn; t.d = cs;

            /* rotate(angle cx cy) turns about a point rather than the
               origin, which is how a drawing program writes one. */
            if (n >= 3) {
                svmat to = sv_identity(); to.e = a[1]; to.f = a[2];
                svmat back = sv_identity(); back.e = -a[1]; back.f = -a[2];
                t = sv_mul(to, sv_mul(t, back));
            }
        }
        m = sv_mul(m, t);

        while (*p && *p != ')') p++;
        if (*p) p++;
    }
    return m;
}

static inline svmat sv_transform(const ddoc *d, int el, svmat parent, float *pw, float *ph) {
    if (w_same_fold(dom_tag_name(d, el), "svg")) parent = sv_viewport(d, el, parent, pw, ph);
    return sv_transform_list(dom_attr(d, el, "transform"), parent);
}

/* One shape, whichever kind it is, as a path. */
static inline int sv_shape(const ddoc *d, int el, svmat m, svpath *path, float vw, float vh) {
    const char *name = dom_tag_name(d, el);
    path->n = 0;
    path->nsub = 0;

    if (w_same_fold(name, "path")) {
        const char *dd = dom_attr(d, el, "d");
        if (!dd || !*dd) return 0;
        sv_path_data(path, m, dd);
        return path->n > 1;
    }

    if (w_same_fold(name, "rect")) {
        float x = sv_units(dom_attr(d, el, "x"), vw, 0), y = sv_units(dom_attr(d, el, "y"), vh, 0);
        float w = sv_units(dom_attr(d, el, "width"), vw, 0);
        float h = sv_units(dom_attr(d, el, "height"), vh, 0);
        if (w <= 0 || h <= 0) return 0;
        /* Rounded corners: rx and ry, each the other when one is left out,
           no more than half the side. They were drawn square. */
        const char *rxs = dom_attr(d, el, "rx"), *rys = dom_attr(d, el, "ry");
        float rx = rxs ? sv_units(dom_attr(d, el, "rx"), vw, 0) : -1, ry = rys ? sv_units(dom_attr(d, el, "ry"), vh, 0) : -1;
        if (rx < 0) rx = ry;
        if (ry < 0) ry = rx;
        if (rx > w / 2) rx = w / 2;
        if (ry > h / 2) ry = h / 2;
        if (rx > 0 && ry > 0) {
            const float kk = 0.5522848f;
            sv_begin(path);
            sv_add(path, m, x + rx, y);
            sv_add(path, m, x + w - rx, y);
            sv_cubic(path, m, x + w - rx, y, x + w - rx + rx * kk, y, x + w, y + ry - ry * kk, x + w, y + ry);
            sv_add(path, m, x + w, y + h - ry);
            sv_cubic(path, m, x + w, y + h - ry, x + w, y + h - ry + ry * kk, x + w - rx + rx * kk, y + h, x + w - rx, y + h);
            sv_add(path, m, x + rx, y + h);
            sv_cubic(path, m, x + rx, y + h, x + rx - rx * kk, y + h, x, y + h - ry + ry * kk, x, y + h - ry);
            sv_add(path, m, x, y + ry);
            sv_cubic(path, m, x, y + ry, x, y + ry - ry * kk, x + rx - rx * kk, y, x + rx, y);
            return 1;
        }
        sv_begin(path);
        sv_add(path, m, x, y);
        sv_add(path, m, x + w, y);
        sv_add(path, m, x + w, y + h);
        sv_add(path, m, x, y + h);
        /* Back to the corner it started from. A fill closes a shape by
           itself, but a stroke draws only the edges it is given, and a
           stroked rectangle came out with no left side. */
        sv_add(path, m, x, y);
        return 1;
    }

    if (w_same_fold(name, "circle") || w_same_fold(name, "ellipse")) {
        float cx = sv_units(dom_attr(d, el, "cx"), vw, 0), cy = sv_units(dom_attr(d, el, "cy"), vh, 0);
        float rx, ry;
        if (w_same_fold(name, "circle")) {
            rx = ry = sv_units(dom_attr(d, el, "r"), sv_sqrt((vw*vw + vh*vh)*.5f), 0);
        } else {
            rx = sv_units(dom_attr(d, el, "rx"), vw, 0);
            ry = sv_units(dom_attr(d, el, "ry"), vh, 0);
        }
        if (rx <= 0 || ry <= 0) return 0;

        /* Four cubics, which is how everything draws a circle: the magic
           number is what makes the curve touch the quarter points. */
        const float k = 0.5522847f;
        sv_begin(path);
        sv_add(path, m, cx + rx, cy);
        sv_cubic(path, m, cx + rx, cy, cx + rx, cy + ry * k,
                 cx + rx * k, cy + ry, cx, cy + ry);
        sv_cubic(path, m, cx, cy + ry, cx - rx * k, cy + ry,
                 cx - rx, cy + ry * k, cx - rx, cy);
        sv_cubic(path, m, cx - rx, cy, cx - rx, cy - ry * k,
                 cx - rx * k, cy - ry, cx, cy - ry);
        sv_cubic(path, m, cx, cy - ry, cx + rx * k, cy - ry,
                 cx + rx, cy - ry * k, cx + rx, cy);
        return 1;
    }

    if (w_same_fold(name, "line")) {
        sv_begin(path);
        sv_add(path, m, sv_units(dom_attr(d, el, "x1"), vw, 0), sv_units(dom_attr(d, el, "y1"), vh, 0));
        sv_add(path, m, sv_units(dom_attr(d, el, "x2"), vw, 0), sv_units(dom_attr(d, el, "y2"), vh, 0));
        return 1;
    }

    if (w_same_fold(name, "polygon") || w_same_fold(name, "polyline")) {
        const char *pts = dom_attr(d, el, "points");
        if (!pts || !*pts) return 0;
        sv_begin(path);
        int first = path->n;
        while (sv_more(pts)) {
            float x = sv_number(&pts);
            float y = sv_number(&pts);
            sv_add(path, m, x, y);
        }
        /* A polygon is closed and a polyline is not, which for a stroke is
           the whole of the difference between them. */
        if (w_same_fold(name, "polygon") && path->n > first + 1 && path->n < SVG_MAX_PTS)
            path->pts[path->n++] = path->pts[first];
        return path->n > 1;
    }

    return 0;
}

/* Linear gradients use the same coverage and compositing as solid ink.
   Transform the pixel back to gradient coordinates before projection.
   Projecting the endpoints in screen space distorts a diagonal on a
   non-square box. Only follow local references in this drawing. */
typedef struct { float at, r, g, b, a; } sv_stop;
typedef struct {
    svcanvas *cv;
    float dx, dy, start;
    sv_stop stop[32];
    int count;
} sv_ramp;

static inline void sv_ramp_row(void *ctx, int y, const float *cov, int x0, int x1) {
    const sv_ramp *g = ctx;
    float start = g->start + y*g->dy;
    for (int x = x0; x < x1; x++) {
        if (cov[x] <= 0) continue;
        float pos = start + x*g->dx;
        int k = 0;
        while (k < g->count && g->stop[k].at <= pos) k++;
        const sv_stop *a = &g->stop[k ? k-1 : 0], *b = k < g->count ? &g->stop[k] : a;
        float t = a == b ? 0 : (pos - a->at)/(b->at - a->at);
        sv_blend(g->cv, y*g->cv->w+x, cov[x]*(a->a+t*(b->a-a->a)),
                 a->r+t*(b->r-a->r), a->g+t*(b->g-a->g), a->b+t*(b->b-a->b));
    }
}

static inline int sv_ramp_id(const ddoc *d, const char *id, int n) {
    if (n <= 0 || n > 255) return -1;
    for (int i = 0; i < sv_nramps; i++) {
        const char *v = dom_attr(d, sv_ramps[i], "id");
        if (!v) continue;
        int j = 0;
        while (j < n && v[j] && id[j] == v[j]) j++;
        if (j == n && !v[j]) return sv_ramps[i];
    }
    return -1;
}

static inline int sv_inverse(svmat m, svmat *out) {
    float det = m.a*m.d-m.b*m.c;
    if (!(det > 1e-12f || det < -1e-12f)) return 0;
    *out = (svmat){m.d/det, -m.b/det, -m.c/det, m.a/det,
                   (m.c*m.f-m.d*m.e)/det, (m.b*m.e-m.a*m.f)/det};
    return 1;
}

static inline int sv_linear(const ddoc *d, const char *v, const svpath *path,
                            svcanvas *cv, svmat m, int evenodd, float alpha) {
    if (!sv_nramps || !v || !w_starts_fold(v, "url(")) return 0;
    v += 4;
    while (css_space(*v)) v++;
    char quote = *v == '"' || *v == '\'' ? *v++ : 0;
    if (*v++ != '#') return 0;
    int n = 0;
    while (v[n] && (quote ? v[n] != quote : v[n] != ')' && !css_space(v[n]))) n++;
    int el = sv_ramp_id(d, v, n);
    if (quote && v[n++] != quote) return 0;
    while (css_space(v[n])) n++;
    if (v[n] != ')') return 0;
    const char *keys[] = {"x1","y1","x2","y2","gradientUnits","gradientTransform","spreadMethod"};
    const char *attr[7] = {0};
    sv_ramp g;
    g.cv = cv; g.count = 0;
    for (int level = 0; el >= 0 && level < 8; level++) {
        for (int k = 0; k < 7; k++)
            if (!attr[k]) attr[k] = dom_attr_fold(d, el, keys[k]);
        if (!g.count) for (int st = d->nodes[el].first; st >= 0; st = d->nodes[st].next) {
            if (d->nodes[st].kind != DN_ELEMENT || !dom_other_is(d, st, "stop")) continue;
            if (g.count == 32) return 0;
            float off = sv_units(dom_attr(d, st, "offset"), 1, 0);
            float lo = g.count ? g.stop[g.count-1].at : 0;
            off = off < lo ? lo : off > 1 ? 1 : off;
            u32 rgb = 0;
            float a = sv_units(sv_said(d, st, "stop-opacity"), 1, 1);
            const char *paint = sv_said(d, st, "stop-color");
            if (paint && !sv_paint_value(paint, &rgb)) a = 0;
            a = a < 0 ? 0 : a > 1 ? 1 : a;
            g.stop[g.count++] = (sv_stop){off, rgb>>16, (rgb>>8)&255, rgb&255, a*alpha};
        }
        const char *href = dom_attr(d, el, "href");
        if (!href) href = dom_attr(d, el, "xlink:href");
        if (!href || href[0] != '#') break;
        el = sv_ramp_id(d, href+1, w_len(href+1));
    }
    if (!g.count || (attr[6] && !w_same_fold(attr[6], "pad"))) return 0;
    svmat inv;
    int user = attr[4] && w_same_fold(attr[4], "userSpaceOnUse");
    if (!user) {
        if (!path->n || !sv_inverse(m, &inv)) return 0;
        svpt a = sv_apply(inv, path->pts[0].x, path->pts[0].y), b = a;
        for (int i = 1; i < path->n; i++) {
            svpt p = sv_apply(inv, path->pts[i].x, path->pts[i].y);
            if (p.x < a.x) a.x = p.x;
            if (p.y < a.y) a.y = p.y;
            if (p.x > b.x) b.x = p.x;
            if (p.y > b.y) b.y = p.y;
        }
        m = sv_mul(m, (svmat){b.x-a.x,0,0,b.y-a.y,a.x,a.y});
    }
    if (!sv_inverse(sv_transform_list(attr[5], m), &inv)) return 0;
    float w = user ? cv->vw : 1, h = user ? cv->vh : 1;
    float x = sv_units(attr[0], w, 0), y = sv_units(attr[1], h, 0);
    float dx = sv_units(attr[2], w, w)-x, dy = sv_units(attr[3], h, 0)-y;
    float len = dx*dx+dy*dy;
    svpt origin = sv_apply(inv, .5f, .5f);
    g.dx = len ? (inv.a*dx+inv.b*dy)/len : 0;
    g.dy = len ? (inv.c*dx+inv.d*dy)/len : 0;
    g.start = len ? ((origin.x-x)*dx+(origin.y-y)*dy)/len : 1;
    sv_cover(cv->w, cv->h, path->pts, path->n, path->start, path->nsub, evenodd, sv_ramp_row, &g);
    return 1;
}

/* One shape filled and stroked as it and what it sits in say: how many
   times it painted. */
static inline int sv_paint(const ddoc *doc, int el, int root, const svpath *path, svcanvas *cv, svmat m) {
    int drawn = 0;
    u32 fill = 0x000000;
    int has_fill;
    const char *fv = sv_inherit(doc, el, root, "fill");
    if (fv) {
        has_fill = sv_paint_value(fv, &fill);
    } else {
        /* Unsaid all the way up means black, which is what the format
           says and is why a path with no fill anywhere still draws. */
        has_fill = !w_same_fold(dom_tag_name(doc, el), "polyline")
                && !w_same_fold(dom_tag_name(doc, el), "line");
    }

    /* Opacity is not inherited but a group's applies to everything in
       it, which for shapes that do not overlap is the same as
       multiplying down the chain. */
    float opacity = 1.0f;
    for (int a = el; a >= 0; a = sv_up(doc, a)) {
        const char *ov = sv_said(doc, a, "opacity");
        if (ov) { const char *at = ov; opacity *= sv_number(&at); }
        if (a == root) break;
    }
    float fo = sv_inherit_num(doc, el, root, "fill-opacity", 1.0f) * opacity;
    if (fo < 0) fo = 0;
    if (fo > 1) fo = 1;

    if (has_fill && fo > 0.004f) {
        const char *rule = sv_inherit(doc, el, root, "fill-rule");
        int evenodd = rule && w_starts_fold(rule, "evenodd");
        if (!sv_linear(doc, fv, path, cv, m, evenodd, fo))
            sv_fill(cv, path, fill, evenodd, fo);
        drawn++;
    }

    u32 stroke = 0;
    const char *sv = sv_inherit(doc, el, root, "stroke");
    if (sv && sv_paint_value(sv, &stroke)) {
        /* Scaled as the shape is, by everything it sits in and not by the
           drawing's own scale alone: an icon drawn small through a
           scale(0.5) had strokes twice as thick as it should. */
        float det = m.a * m.d - m.b * m.c;
        float sw = sv_inherit_num(doc, el, root, "stroke-width", 1.0f) * sv_sqrt(det < 0 ? -det : det);
        float so = sv_inherit_num(doc, el, root, "stroke-opacity", 1.0f) * opacity;
        if (so > 0.004f) {
            sv_stroke(cv, path, stroke, sw, so > 1 ? 1 : so);
            drawn++;
        }
    }
    return drawn;
}

/* <use href="#name">: the element named drawn here, at x and y, and a
   <symbol>'s drawing fitted from its viewBox into the use's width and height
   (all of the drawing's own, when it gives none). How icon sprites are
   written: a page full of <svg><use href="#icon"/></svg> drew nothing. One
   level: a use inside what is used is not followed. */
static inline int sv_use(const ddoc *doc, int use, int root, svmat m, svpath *path, svcanvas *cv,
                         float vw, float vh) {
    if (sv_use_at >= 0) return 0;
    const char *href = dom_attr(doc, use, "href");
    if (!href) href = dom_attr(doc, use, "xlink:href");
    if (!href || href[0] != '#' || !href[1]) return 0;
    int target = dom_by_id(doc, href + 1);
    if (target < 0 || target == use || doc->nodes[target].kind != DN_ELEMENT) return 0;
    for (int a = use; a >= 0; a = doc->nodes[a].parent) if (a == target) return 0;

    svmat at = sv_identity();
    at.e = sv_units(dom_attr(doc, use, "x"), vw, 0);
    at.f = sv_units(dom_attr(doc, use, "y"), vh, 0);
    m = sv_mul(m, at);
    int symbol = w_same_fold(dom_tag_name(doc, target), "symbol");
    if (symbol) {
        const char *vb = dom_attr_fold(doc, target, "viewBox");
        if (vb && *vb) {
            float bx = sv_number(&vb), by = sv_number(&vb), bw = sv_number(&vb), bh = sv_number(&vb);
            float uw = sv_units(dom_attr(doc, use, "width"), vw, vw), uh = sv_units(dom_attr(doc, use, "height"), vh, vh);
            if (bw > 0 && bh > 0 && uw > 0 && uh > 0) {
                m = sv_mul(m, sv_fit(doc, target, bx, by, bw, bh, uw, uh));
                vw = bw; vh = bh;
            }
        }
    }

    sv_use_top = target;
    sv_use_at = use;
    int drawn = 0;
    for (int el = target; el >= 0; el = dom_next(doc, el, target)) {
        if (doc->nodes[el].kind != DN_ELEMENT) continue;
        int chain[32], n = 0, hidden = 0;
        for (int a = el; n < 32; a = doc->nodes[a].parent) {
            chain[n++] = a;
            if (a == target) break;
        }
        for (int i = 0; i < n && !hidden; i++)
            hidden = !(symbol && chain[i] == target) && sv_unpainted(doc, chain[i]);
        if (hidden) continue;
        svmat em = m;
        float pw = vw, ph = vh;
        for (int i = n - 1; i >= 0; i--)
            if (!(symbol && chain[i] == target)) em = sv_transform(doc, chain[i], em, &pw, &ph);
        if (w_same_fold(dom_tag_name(doc, el), "use")) continue;
        if (!sv_shape(doc, el, em, path, pw, ph)) continue;
        drawn += sv_paint(doc, el, root, path, cv, em);
    }
    sv_use_top = sv_use_at = -1;
    return drawn;
}

/* --- the whole drawing ----------------------------------------------------
 *
 * `want_w` and `want_h` are what the page asked for, or zero to take the
 * drawing's own size. The viewBox is what makes that possible: it says what
 * range of coordinates the shapes use, and everything else is a scale.
 */
/* The drawing whose <svg> element is `root` in `doc`, which may be a page's
 * own tree: an SVG written into the page is drawn from the elements already
 * read, with nothing parsed twice. `ink` is what currentColor means. */
/* With alpha, paint premultiplied colour over zero and accumulate
   coverage in the very same scan. The caller owns both planes. */
static inline int svg_render_tree_alpha(const ddoc *doc, int root, int want_w, int want_h,
                                        picture *out, u32 bg, u32 ink, u8 **alpha) {
    if (alpha) { *alpha = 0; bg = 0; }
    out->w = out->h = 0;
    out->rgb = 0;
    sv_ink = ink;
    sv_styles(doc, root);

    /* What the drawing thinks its own coordinates are. */
    float vx = 0, vy = 0, vw = 0, vh = 0;
    const char *vb = dom_attr_fold(doc, root, "viewBox");
    if (vb && *vb) {
        vx = sv_number(&vb); vy = sv_number(&vb);
        vw = sv_number(&vb); vh = sv_number(&vb);
    }
    float own_w = sv_units(dom_attr(doc, root, "width"), want_w > 0 ? want_w : vw, 0);
    float own_h = sv_units(dom_attr(doc, root, "height"), want_h > 0 ? want_h : vh, 0);
    /* With no intrinsic dimensions or viewBox, a unit is a viewport
       pixel. A wide decorative background must not shrink to a square. */
    if (!(vw > 0 && vh > 0)) {
        vw = own_w > 0 ? own_w : want_w > 0 ? want_w : 100;
        vh = own_h > 0 ? own_h : want_h > 0 ? want_h : 100;
    }

    int w = want_w > 0 ? want_w : (own_w > 0 ? (int)own_w : (int)vw);
    int h = want_h > 0 ? want_h : (own_h > 0 ? (int)own_h : (int)vh);
    if (w <= 0) w = (int)vw;
    if (h <= 0) h = (int)vh;
    if (w > SVG_MAX_SIDE) w = SVG_MAX_SIDE;
    if (h > SVG_MAX_SIDE) h = SVG_MAX_SIDE;
    if (w < 1 || h < 1) return SVG_TOO_BIG;

    u8 *rgb = (u8 *)malloc((u32)(w * h * 3));
    if (!rgb) return SVG_TOO_BIG;
    for (int i = 0; i < w * h; i++) {
        rgb[i * 3] = (u8)((bg >> 16) & 0xFF);
        rgb[i * 3 + 1] = (u8)((bg >> 8) & 0xFF);
        rgb[i * 3 + 2] = (u8)(bg & 0xFF);
    }

    svcanvas cv;
    cv.rgb = rgb; cv.w = w; cv.h = h; cv.vw = vw; cv.vh = vh;
    cv.coverage = alpha ? (u8 *)calloc((u32)(w*h)) : 0;
    if (alpha && !cv.coverage) { free(rgb); return SVG_TOO_BIG; }

    svmat base = sv_fit(doc, root, vx, vy, vw, vh, (float)w, (float)h);

    svpath *path = (svpath *)malloc((u32)sizeof(svpath));
    if (!path) { free(cv.coverage); free(rgb); return SVG_TOO_BIG; }

    /* Depth first, in document order, which is also paint order: what comes
       later in the file is drawn on top, and that is the whole of what an
       SVG says about stacking. */
    int drawn = 0;

    for (int el = root; el >= 0; el = dom_next(doc, el, root)) {
        if (doc->nodes[el].kind != DN_ELEMENT) continue;

        /* The transform of an element is its parent's with its own after
           it, so the chain is walked from this element up rather than
           carried down — the walk is not a recursion and has no stack of
           its own to hang it on. */
        svmat m = base;
        int chain[32];
        int n = 0;
        for (int a = el; a > root && n < 32; a = doc->nodes[a].parent)
            chain[n++] = a;
        int hidden = 0;
        for (int i = 0; i < n && !hidden; i++) hidden = sv_unpainted(doc, chain[i]);
        if (hidden) continue;
        float pw = vw, ph = vh;
        for (int i = n - 1; i >= 0; i--) m = sv_transform(doc, chain[i], m, &pw, &ph);

        if (w_same_fold(dom_tag_name(doc, el), "use")) {
            drawn += sv_use(doc, el, root, m, path, &cv, pw, ph);
            continue;
        }
        if (!sv_shape(doc, el, m, path, pw, ph)) continue;
        drawn += sv_paint(doc, el, root, path, &cv, m);
    }

    free(path);

    if (!drawn) { free(cv.coverage); free(rgb); return SVG_NOTHING_IN_IT; }
    if (alpha) *alpha = cv.coverage;

    out->w = w;
    out->h = h;
    out->rgb = rgb;
    return SVG_OK;
}


static inline int svg_render_tree(const ddoc *doc, int root, int want_w, int want_h,
                                  picture *out, u32 bg, u32 ink) {
    return svg_render_tree_alpha(doc,root,want_w,want_h,out,bg,ink,0);
}

/* A drawing that arrived as a file of its own: its markup read, then drawn. */
static inline int svg_render_alpha(const char *xml, int len, int want_w, int want_h,
                                   picture *out, u32 bg, u8 **alpha) {
    if (alpha) *alpha = 0;
    out->w = out->h = 0;
    out->rgb = 0;

    /* Mapped, so that it costs what the drawing fills of it: a document is
       eleven megabytes of tables, and taken from the heap every page of it
       was memory at once, for every drawing. The heap when no mapping is
       left. */
    ddoc *doc = (ddoc *)map(sizeof(ddoc), PROT_READ | PROT_WRITE);
    int mapped = doc != 0;
    if (!doc) doc = (ddoc *)malloc((u32)sizeof(ddoc));
    if (!doc) return SVG_TOO_BIG;
    dom_use_arena(doc, 0, 0);          /* malloc left the pointer as it found it */
    dom_parse(doc, xml, len);

    int root = -1;
    for (int i = 0; i < doc->count; i++)
        if (doc->nodes[i].kind == DN_ELEMENT
            && w_same_fold(dom_tag_name(doc, i), "svg")) { root = i; break; }
    int rc = root < 0 ? SVG_NOT_SVG : svg_render_tree_alpha(doc, root, want_w, want_h, out, bg, 0, alpha);
    if (mapped) unmap(doc, sizeof(ddoc));
    else free(doc);
    return rc;
}

static inline int svg_render(const char *xml, int len, int want_w, int want_h,
                             picture *out, u32 bg) {
    return svg_render_alpha(xml,len,want_w,want_h,out,bg,0);
}

static inline const char *svg_why(int rc) {
    switch (rc) {
    case SVG_NOT_SVG:       return "not a drawing";
    case SVG_TOO_BIG:       return "too big to hold";
    case SVG_NOTHING_IN_IT: return "nothing in it this knows how to draw";
    default:                return "it does not draw";
    }
}
