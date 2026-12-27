/* Drawing helpers that sit on top of the framebuffer: text, and blitting
   between an off-screen surface and the screen. */
#include "gfx.h"
#include "fb.h"
#include "font.h"
#include "string.h"

void gfx_char(int x, int y, char c, u32 fg) {
    if (c < FONT_FIRST || c > FONT_LAST) return;
    const u8 *g = font8x16[(u8)c - FONT_FIRST];
    for (int row = 0; row < FONT_H; row++) {
        u8 bits = g[row];
        for (int col = 0; col < FONT_W; col++)
            if (bits & (0x80 >> col)) fb_put((u32)(x + col), (u32)(y + row), fg);
    }
}

void gfx_text(int x, int y, const char *s, u32 fg) {
    for (int i = 0; s[i]; i++) gfx_char(x + i * FONT_W, y, s[i], fg);
}

void gfx_text_bg(int x, int y, const char *s, u32 fg, u32 bg) {
    int w = (int)strlen(s) * FONT_W;
    fb_rect((u32)x, (u32)y, (u32)w, FONT_H, bg);
    gfx_text(x, y, s, fg);
}

int gfx_text_width(const char *s) { return (int)strlen(s) * FONT_W; }

/* --- off-screen surfaces ------------------------------------------------ */

void surf_clear(u32 *px, int w, int h, u32 rgb) {
    for (int i = 0; i < w * h; i++) px[i] = rgb;
}

void surf_rect(u32 *px, int w, int h, int x, int y, int rw, int rh, u32 rgb) {
    if (x < 0) { rw += x; x = 0; }
    if (y < 0) { rh += y; y = 0; }
    if (x + rw > w) rw = w - x;
    if (y + rh > h) rh = h - y;
    if (rw <= 0 || rh <= 0) return;
    for (int j = 0; j < rh; j++) {
        u32 *row = px + (y + j) * w + x;
        for (int i = 0; i < rw; i++) row[i] = rgb;
    }
}

void surf_frame(u32 *px, int w, int h, int x, int y, int rw, int rh, u32 rgb) {
    surf_rect(px, w, h, x, y, rw, 1, rgb);
    surf_rect(px, w, h, x, y + rh - 1, rw, 1, rgb);
    surf_rect(px, w, h, x, y, 1, rh, rgb);
    surf_rect(px, w, h, x + rw - 1, y, 1, rh, rgb);
}

/* A filled circle, which is what a paint brush actually needs. */
void surf_disc(u32 *px, int w, int h, int cx, int cy, int r, u32 rgb) {
    if (r < 1) r = 1;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy > r * r) continue;
            int x = cx + dx, y = cy + dy;
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            px[y * w + x] = rgb;
        }
    }
}

/* Bresenham, so a fast drag does not leave gaps between sampled positions. */
void surf_line(u32 *px, int w, int h, int x0, int y0, int x1, int y1, int r, u32 rgb) {
    int dx = x1 - x0, dy = y1 - y0;
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;
    int sx = dx < 0 ? -1 : 1;
    int sy = dy < 0 ? -1 : 1;
    int err = adx - ady;

    for (;;) {
        surf_disc(px, w, h, x0, y0, r, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -ady) { err -= ady; x0 += sx; }
        if (e2 < adx)  { err += adx; y0 += sy; }
    }
}

void surf_char(u32 *px, int w, int h, int x, int y, char c, u32 fg) {
    if (c < FONT_FIRST || c > FONT_LAST) return;
    const u8 *g = font8x16[(u8)c - FONT_FIRST];
    for (int row = 0; row < FONT_H; row++) {
        u8 bits = g[row];
        for (int col = 0; col < FONT_W; col++) {
            if (!(bits & (0x80 >> col))) continue;
            int px_x = x + col, px_y = y + row;
            if (px_x < 0 || px_y < 0 || px_x >= w || px_y >= h) continue;
            px[px_y * w + px_x] = fg;
        }
    }
}

void surf_text(u32 *px, int w, int h, int x, int y, const char *s, u32 fg) {
    for (int i = 0; s[i]; i++) surf_char(px, w, h, x + i * FONT_W, y, s[i], fg);
}

void surf_blit(const u32 *px, int w, int h, int dx, int dy) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            fb_put((u32)(dx + i), (u32)(dy + j), px[j * w + i]);
}

/* --- chrome --------------------------------------------------------------

   Rounded corners and shadows, drawn straight to the screen. A real
   rasteriser would antialias the curve; at these radii a stack of
   shortening rows is indistinguishable and costs one comparison per row. */

u32 gfx_mix(u32 under, u32 over, int alpha) {
    int ur = (int)((under >> 16) & 0xFF), ug = (int)((under >> 8) & 0xFF), ub = (int)(under & 0xFF);
    int orr = (int)((over >> 16) & 0xFF), og = (int)((over >> 8) & 0xFF), ob = (int)(over & 0xFF);
    int r = ur + (orr - ur) * alpha / 255;
    int g = ug + (og - ug) * alpha / 255;
    int b = ub + (ob - ub) * alpha / 255;
    return RGB(r, g, b);
}

/* How far in from the edge row `i` of a corner of radius `r` starts. */
static int corner_inset(int r, int i) {
    int dy = r - i;
    int dx = r;
    while (dx > 0 && dx * dx + dy * dy > r * r) dx--;
    return r - dx;
}

void fb_round_rect(int x, int y, int w, int h, int r, u32 rgb) {
    if (w <= 0 || h <= 0 || fb_clip_misses(x, y, w, h)) return;
    if (r <= 0) { fb_rect((u32)x, (u32)y, (u32)w, (u32)h, rgb); return; }
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;

    fb_rect((u32)x, (u32)(y + r), (u32)w, (u32)(h - r * 2), rgb);
    for (int i = 0; i < r; i++) {
        int inset = corner_inset(r, i);
        fb_rect((u32)(x + inset), (u32)(y + i), (u32)(w - inset * 2), 1, rgb);
        fb_rect((u32)(x + inset), (u32)(y + h - 1 - i), (u32)(w - inset * 2), 1, rgb);
    }
}

void fb_round_frame(int x, int y, int w, int h, int r, u32 rgb) {
    if (w <= 0 || h <= 0 || fb_clip_misses(x, y, w, h)) return;
    if (r <= 0) { fb_frame((u32)x, (u32)y, (u32)w, (u32)h, rgb); return; }
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;

    fb_rect((u32)x, (u32)(y + r), 1, (u32)(h - r * 2), rgb);
    fb_rect((u32)(x + w - 1), (u32)(y + r), 1, (u32)(h - r * 2), rgb);
    for (int i = 0; i < r; i++) {
        int inset = corner_inset(r, i);
        fb_put((u32)(x + inset), (u32)(y + i), rgb);
        fb_put((u32)(x + w - 1 - inset), (u32)(y + i), rgb);
        fb_put((u32)(x + inset), (u32)(y + h - 1 - i), rgb);
        fb_put((u32)(x + w - 1 - inset), (u32)(y + h - 1 - i), rgb);
    }
    fb_rect((u32)(x + r), (u32)y, (u32)(w - r * 2), 1, rgb);
    fb_rect((u32)(x + r), (u32)(y + h - 1), (u32)(w - r * 2), 1, rgb);
}

/* A soft edge under a window, drawn by darkening what is already there in
   rings that fade outward. Reading the framebuffer back is what makes this
   work over any wallpaper without knowing what it is. */
/* One horizontal run of the shadow, darkened in place. */
static void shadow_span(int px0, int px1, int py, int alpha, int cx0, int cx1) {
    u32 *row = fb_row(py);
    if (!row) return;
    if (px0 < cx0) px0 = cx0;
    if (px1 > cx1) px1 = cx1;
    for (int px = px0; px < px1; px++) row[px] = gfx_mix(row[px], 0, alpha);
}

/*
 * Rings of decreasing darkness around a rounded rectangle.
 *
 * Only the ring is drawn, because the window covers the middle. Saying that
 * by testing every pixel in the rectangle and skipping the ones in the
 * middle costs the area of the window on every ring of every shadow of every
 * frame: about two million iterations for one ordinary window, essentially
 * all of them rejected. The spans are known without looking, so they are
 * walked directly instead. What is drawn is identical.
 */
void fb_shadow(int x, int y, int w, int h, int r, int spread) {
    if (fb_clip_misses(x - spread, y - spread + 2, w + spread * 2, h + spread * 2)) return;
    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);

    for (int s = spread; s >= 1; s--) {
        int alpha = 70 / (s + 1);
        int rx = x - s, ry = y - s + 2, rw = w + s * 2, rh = h + s * 2;
        int rr = r + s;

        /* Only the rows inside the clip: a window's shadow is two edges
           the height of the window, and a frame redrawing a strip across
           it needs the few rows of them in the strip. */
        int j0 = cy0 - ry > 0 ? cy0 - ry : 0;
        int j1 = cy1 - ry < rh ? cy1 - ry : rh;
        for (int j = j0; j < j1; j++) {
            int py = ry + j;

            int inset = 0;
            if (j < rr) inset = corner_inset(rr, j);
            else if (j >= rh - rr) inset = corner_inset(rr, rh - 1 - j);

            int left = rx + inset;
            int right = rx + rw - inset;
            if (right <= left) continue;

            /* The top and bottom two rows are solid across. */
            if (j < 2 || j >= rh - 2) {
                shadow_span(left, right, py, alpha, cx0, cx1);
                continue;
            }

            /* Everything between is two vertical edges, two pixels wide,
               unless the row is so narrow that they meet. */
            if (right - left <= 4) {
                shadow_span(left, right, py, alpha, cx0, cx1);
            } else {
                shadow_span(left, left + 2, py, alpha, cx0, cx1);
                shadow_span(right - 2, right, py, alpha, cx0, cx1);
            }
        }
    }
}

void fb_vgradient(int x, int y, int w, int h, u32 top, u32 bottom) {
    if (h <= 0 || fb_clip_misses(x, y, w, h)) return;
    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);
    int j0 = cy0 - y > 0 ? cy0 - y : 0;
    int j1 = cy1 - y < h ? cy1 - y : h;
    for (int j = j0; j < j1; j++) {
        u32 c = gfx_mix(top, bottom, j * 255 / (h > 1 ? h - 1 : 1));
        fb_rect((u32)x, (u32)(y + j), (u32)w, 1, c);
    }
}

void fb_hgradient(int x, int y, int w, int h, u32 left, u32 right) {
    if (w <= 0 || fb_clip_misses(x, y, w, h)) return;
    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);
    int i0 = cx0 - x > 0 ? cx0 - x : 0;
    int i1 = cx1 - x < w ? cx1 - x : w;
    for (int i = i0; i < i1; i++) {
        u32 c = gfx_mix(left, right, i * 255 / (w > 1 ? w - 1 : 1));
        fb_rect((u32)(x + i), (u32)y, 1, (u32)h, c);
    }
}

/* The corners belong to the run that starts there, so the top row is drawn
   whole and the left column starts one below it. Drawn the other way the
   two meet twice and the corner pixel takes whichever colour went last,
   which at a bevel's scale is a visible notch. */
static void edge(int x, int y, int w, int h, u32 tl, u32 br) {
    if (w <= 0 || h <= 0) return;
    fb_rect((u32)x, (u32)y, (u32)w, 1, tl);                    /* top */
    fb_rect((u32)x, (u32)(y + 1), 1, (u32)(h - 1), tl);        /* left */
    fb_rect((u32)x, (u32)(y + h - 1), (u32)w, 1, br);          /* bottom */
    fb_rect((u32)(x + w - 1), (u32)y, 1, (u32)(h - 1), br);    /* right */
}

void fb_bevel(int x, int y, int w, int h,
              u32 tl_outer, u32 tl_inner, u32 br_inner, u32 br_outer) {
    edge(x, y, w, h, tl_outer, br_outer);
    edge(x + 1, y + 1, w - 2, h - 2, tl_inner, br_inner);
}

void fb_bevel_thin(int x, int y, int w, int h, u32 tl, u32 br) {
    edge(x, y, w, h, tl, br);
}

/* --- the anti-aliased face ----------------------------------------------- */

#include "face.h"

static const face_t *face_for(int which) {
    if (which < 0 || which >= FACE_SIZES) which = 0;
    return &face_faces[which];
}

int face_height(int which) { return face_for(which)->size; }

int face_width(const char *s, int which) {
    const face_t *f = face_for(which);
    int w = 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < FACE_FIRST || c > FACE_LAST) c = ' ';
        w += f->glyphs[c - FACE_FIRST].advance;
    }
    return w;
}

/* `y` is the top of the line, not the baseline: every caller here thinks in
   boxes, and making them each subtract an ascent would be one more thing to
   get wrong per call site. */
void face_text(int x, int y, const char *s, u32 fg, int which) {
    const face_t *f = face_for(which);
    int baseline = y + (f->size * 4) / 5;
    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);

    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < FACE_FIRST || c > FACE_LAST) c = ' ';
        const face_glyph *g = &f->glyphs[c - FACE_FIRST];
        const unsigned char *px = f->pixels + g->at;

        /* A glyph wholly outside the clip is only its advance. */
        int top = baseline - g->top, left = x + g->left;
        if (top >= cy1 || top + g->h <= cy0 || left >= cx1 || left + g->w <= cx0) {
            x += g->advance;
            continue;
        }

        for (int gy = 0; gy < g->h; gy++) {
            int sy = top + gy;
            u32 *row = fb_row(sy);
            if (!row) continue;
            for (int gx = 0; gx < g->w; gx++) {
                unsigned char a = px[gy * g->w + gx];
                if (!a) continue;
                int sx = left + gx;
                if (sx < cx0 || sx >= cx1) continue;
                row[sx] = a == 255 ? fg : gfx_mix(row[sx], fg, a);
            }
        }
        x += g->advance;
    }
}

void face_surf_text(u32 *dst, int w, int h, int x, int y,
                    const char *s, u32 fg, int which) {
    const face_t *f = face_for(which);
    int baseline = y + (f->size * 4) / 5;

    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < FACE_FIRST || c > FACE_LAST) c = ' ';
        const face_glyph *g = &f->glyphs[c - FACE_FIRST];
        const unsigned char *px = f->pixels + g->at;

        for (int gy = 0; gy < g->h; gy++) {
            int sy = baseline - g->top + gy;
            if (sy < 0 || sy >= h) continue;
            for (int gx = 0; gx < g->w; gx++) {
                unsigned char a = px[gy * g->w + gx];
                if (!a) continue;
                int sx = x + g->left + gx;
                if (sx < 0 || sx >= w) continue;
                u32 *slot = &dst[(u32)sy * w + sx];
                *slot = (a == 255) ? fg : gfx_mix(*slot, fg, a);
            }
        }
        x += g->advance;
    }
}

/* --- the modern surfaces -------------------------------------------------
 *
 * Everything above builds chrome out of bevels: a surface with a lit edge
 * and a shaded one, which is how a desktop said "this is a raised thing"
 * before it could afford to say it any other way. It still works and it is
 * still here.
 *
 * What follows is the other way of saying it. A surface is a pane of
 * material: it has a soft edge rather than a bevelled one, it lets what is
 * behind it show through, and the light on it is a sheen across the top
 * rather than a line down one side. None of it is more correct than a
 * bevel. It is a different century.
 */

/* How much of one pixel falls inside a corner circle, as 0 to 255.
 *
 * Sixteen samples rather than one yes-or-no, because the entire difference
 * between a corner that reads as a curve and one that reads as a staircase
 * is in the pixels the edge passes through, and there are only ever a
 * handful of them per corner. Everything is in eighths of a pixel so that
 * it stays in integers, which is all this kernel has. */
static int corner_cover(int px, int py, int cx8, int cy8, int r8) {
    int inside = 0;
    for (int sy = 0; sy < 4; sy++) {
        for (int sx = 0; sx < 4; sx++) {
            int dx = (px * 8 + sx * 2 + 1) - cx8;
            int dy = (py * 8 + sy * 2 + 1) - cy8;
            if (dx * dx + dy * dy <= r8 * r8) inside++;
        }
    }
    return inside * 255 / 16;
}

/* One row of a rounded rectangle, as the span it covers and the coverage of
   the pixel at each end. Rows away from the corners are simply full. */
/* x0 to x1 of row y, solid or mixed over what is there, through the row
   rather than a pixel call at a time: this is most of the pixels every
   rounded rectangle on the desktop draws. */
static void span(int x0, int x1, int y, u32 rgb, int alpha) {
    u32 *row = fb_row(y);
    if (!row) return;
    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);
    if (x0 < cx0) x0 = cx0;
    if (x1 > cx1) x1 = cx1;
    if (alpha >= 255) for (int px = x0; px < x1; px++) row[px] = rgb;
    else              for (int px = x0; px < x1; px++) row[px] = gfx_mix(row[px], rgb, alpha);
}

static void round_row(int x, int y, int w, int r, int row_from_edge,
                      u32 rgb, int alpha) {
    u32 *row = fb_row(y);
    if (!row) return;

    if (row_from_edge >= r) {
        span(x, x + w, y, rgb, alpha);
        return;
    }

    /* Inside a corner row: the two ends are curved and the middle is full.
       A corner pixel outside the clip is not measured, which is sixteen
       samples saved for each. */
    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);
    int cy8 = (r - row_from_edge) * 8;            /* distance up to the centre */
    for (int i = 0; i < r; i++) {
        int left = x + i, right = x + w - 1 - i;
        bool lin = left >= cx0 && left < cx1;
        bool rin = right != left && right >= cx0 && right < cx1;
        if (!lin && !rin) continue;
        int cov = corner_cover(i, 0, r * 8, cy8, r * 8);
        if (!cov) continue;
        int a = alpha >= 255 ? cov : cov * alpha / 255;
        if (lin) row[left] = gfx_mix(row[left], rgb, a);
        if (rin) row[right] = gfx_mix(row[right], rgb, a);
    }
    span(x + r, x + w - r, y, rgb, alpha);
}

void fb_round_rect_aa(int x, int y, int w, int h, int r, u32 rgb, int alpha) {
    if (w <= 0 || h <= 0 || alpha <= 0 || fb_clip_misses(x, y, w, h)) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r < 0) r = 0;

    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);
    int j0 = cy0 - y > 0 ? cy0 - y : 0;
    int j1 = cy1 - y < h ? cy1 - y : h;
    for (int j = j0; j < j1; j++) {
        int from_edge = j < h - 1 - j ? j : h - 1 - j;
        round_row(x, y + j, w, r, from_edge, rgb, alpha);
    }
}

/* How much of pixel px of a row falls inside a rounded rectangle x..x+w of
   radius r, the row being from_edge rows in from its top or bottom: 255 for
   all of it, as round_row reckons it. `corner` says the answer came from a
   curve rather than a straight run, which round_row treats differently. */
static int row_cover(int px, int x, int w, int r, int from_edge, bool *corner) {
    *corner = false;
    if (px < x || px >= x + w) return 0;
    if (from_edge >= r) return 255;
    int il = px - x, ir = x + w - 1 - px;
    int i = il < ir ? il : ir;
    if (i >= r) return 255;
    *corner = true;
    return corner_cover(i, 0, r * 8, (r - from_edge) * 8, r * 8);
}

/* Downsample the live backdrop in 8px tiles and interpolate between
   their centres. Keep three tile rows so writes never feed the blur.
   The compositor owns this scratch space, independent of window count. */
void fb_glass(int x, int y, int w, int h, int r, u32 tint, int opacity, int band) {
    static u32 tiles[3][512];
    int l, top, right, bottom;
    fb_clip_get(&l, &top, &right, &bottom);
    if (l < x) l = x;
    if (top < y) top = y;
    if (right > x + w) right = x + w;
    if (band <= 0 || band > h) band = h;
    if (bottom > y + band) bottom = y + band;
    if (right <= l || bottom <= top) return;
    if (2*r > w) r = w/2;
    if (2*r > h) r = h/2;
    int cols = (right-l+7)/8, rows = (bottom-top+7)/8;
    int sampled = -1;
    for (int py = top; py < bottom; py++) {
        int dy = py-top > 4 ? py-top-4 : 0;
        int a = dy/8, b = a+1 < rows ? a+1 : a;
        while (sampled < b && cols <= 512) {
            int tile = ++sampled;
            for (int i = 0; i < cols; i++) {
                u32 rb = 0, g = 0, count = 0;
                for (int j = top+8*tile; j < bottom && j < top+8*tile+8; j+=2) {
                    u32 *src = fb_row(j);
                    for (int k = l+8*i; k < right && k < l+8*i+8; k+=2) {
                        rb += src[k] & 0xff00ff;
                        g += (src[k] >> 8) & 255;
                        count++;
                    }
                }
                tiles[tile%3][i] = RGB((rb>>16)/count, g/count, (rb&65535)/count);
            }
        }
        u32 *dst = fb_row(py);
        int edge = py-y < y+h-1-py ? py-y : y+h-1-py;
        int gloss = py-y < 16 ? (16-(py-y))*2 : 0;
        u32 left = 0, next = 0;
        int prev = -1;
        for (int px = l; px < right; px++) {
            bool corner;
            int mask = row_cover(px,x,w,r,edge,&corner);
            if (!mask) continue;
            int dx = px-l > 4 ? px-l-4 : 0;
            int i = dx/8;
            u32 base = dst[px];
            if (cols <= 512) {
                if (prev != i) {
                    int j = i+1 < cols ? i+1 : i;
                    left = prev >= 0 && i == prev+1 ? next : gfx_mix(tiles[a%3][i], tiles[b%3][i], (dy%8)*32);
                    next = gfx_mix(tiles[a%3][j], tiles[b%3][j], (dy%8)*32);
                    prev = i;
                }
                base = gfx_mix(left, next, (dx%8)*32);
            }
            int inner = edge ? row_cover(px,x+1,w-2,r ? r-1 : 0,edge-1,&corner) : 0;
            u32 c = gfx_mix(base, tint, opacity);
            if (gloss || inner != 255) c = gfx_mix(c, 0xffffff, gloss + (255-inner)/(py-y < h/2 ? 2 : 4));
            dst[px] = mask == 255 ? c : gfx_mix(dst[px], c, mask);
        }
    }
}

/* What a window frame's hairline is: `edge` mixed at `alpha` over a rounded
   rectangle, then `fill` put back over the one inside it a pixel smaller.
 *
 * Drawn that way, as two whole rounded rectangles, it touched every pixel of
 * the window twice -- a mix and then an overwrite -- to change a ring one
 * pixel wide and the corners. The pixels fully inside the inner rectangle
 * end as `fill` whichever way it is done, and the caller has just filled
 * them, so only the others are visited here, and each gets exactly the two
 * steps it got before, in the same order and with the same arithmetic: the
 * self test compares the two, pixel for pixel. */
void fb_round_ring_aa(int x, int y, int w, int h, int r, u32 edge, int alpha, u32 fill) {
    if (w <= 2 || h <= 2) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r < 0) r = 0;
    int iw = w - 2, ih = h - 2, ir = r > 0 ? r - 1 : 0;
    if (ir * 2 > iw) ir = iw / 2;
    if (ir * 2 > ih) ir = ih / 2;
    if (fb_clip_misses(x, y, w, h)) return;
    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);
    int px0 = x > cx0 ? x : cx0, px1 = x + w < cx1 ? x + w : cx1;
    int j0 = cy0 - y > 0 ? cy0 - y : 0;
    int j1 = cy1 - y < h ? cy1 - y : h;

    for (int j = j0; j < j1; j++) {
        int py = y + j;
        u32 *row = fb_row(py);
        if (!row) continue;
        int fo = j < h - 1 - j ? j : h - 1 - j;

        /* Where the inner rectangle is solid on this row, which is skipped. */
        int ji = j - 1, s0 = x, s1 = x;
        int fi = -1;
        if (ji >= 0 && ji < ih) {
            fi = ji < ih - 1 - ji ? ji : ih - 1 - ji;
            if (fi >= ir) { s0 = x + 1;      s1 = x + 1 + iw; }
            else          { s0 = x + 1 + ir; s1 = x + 1 + iw - ir; }
        }

        /* Only the columns inside the clip; the walk may start past s0, so
           the solid middle is skipped by range rather than on arrival. */
        for (int px = px0; px < px1; px++) {
            if (px >= s0 && px < s1) { px = s1 - 1; continue; }
            u32 c = row[px];

            bool curve;
            int cov = row_cover(px, x, w, r, fo, &curve);
            if (curve) {
                if (cov) c = gfx_mix(c, edge, alpha >= 255 ? cov : cov * alpha / 255);
            } else if (cov) {
                c = alpha >= 255 ? edge : gfx_mix(c, edge, alpha);
            }

            if (fi >= 0) {
                int icov = row_cover(px, x + 1, iw, ir, fi, &curve);
                if (curve) {
                    if (icov) c = gfx_mix(c, fill, icov);
                } else if (icov) {
                    c = fill;
                }
            }
            row[px] = c;
        }
    }
}

/* A soft round light. The falloff is the square of one minus the square of
   the distance, which is bright in the middle, and fades to nothing at the
   edge rather than stopping at a visible rim. */
/* The opposite of a glow: less light the further out, strongest in the
 * corners and nothing at all in the middle.
 *
 * The falloff is squared distance from the centre, measured against the
 * half diagonal, which is the one measure that reaches exactly one at all
 * four corners whatever shape the screen is. A vignette worked out against
 * the width alone is a vignette that is far too strong on a wide screen and
 * missing on a tall one. */
void fb_vignette(int strength) {
    if (strength <= 0) return;
    int w = (int)fb_width(), h = (int)fb_height();
    int cx = w / 2, cy = h / 2;
    if (w <= 0 || h <= 0) return;
    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);

    for (int py = cy0; py < cy1; py++) {
        int dy = ((py - cy) * 1000) / (h / 2 ? h / 2 : 1);
        int dy2 = (dy * dy) / 1000;
        for (int px = cx0; px < cx1; px++) {
            int dx = ((px - cx) * 1000) / (w / 2 ? w / 2 : 1);
            /* Halved, so the two together reach a thousand at a corner
               rather than two thousand. */
            int d2 = (dy2 + (dx * dx) / 1000) / 2;
            if (d2 <= 120) continue;              /* the middle is untouched */

            int a = (strength * (d2 - 120)) / 880;
            if (a <= 0) continue;
            if (a > 255) a = 255;
            fb_put((u32)px, (u32)py,
                   gfx_mix(fb_get((u32)px, (u32)py), RGB(0, 0, 0), a));
        }
    }
}

void fb_glow(int cx, int cy, int rx, int ry, u32 rgb, int strength) {
    if (rx <= 0 || ry <= 0 || strength <= 0) return;
    int x0 = cx - rx, x1 = cx + rx, y0 = cy - ry, y1 = cy + ry;
    int kx0, ky0, kx1, ky1;
    fb_clip_get(&kx0, &ky0, &kx1, &ky1);
    if (x0 < kx0) x0 = kx0;
    if (y0 < ky0) y0 = ky0;
    if (x1 > kx1) x1 = kx1;
    if (y1 > ky1) y1 = ky1;

    for (int py = y0; py < y1; py++) {
        int dy = py - cy;
        /* In thousandths, so the whole thing stays in integers without
           losing the shape of the curve near the middle. */
        int ny = (dy * 1000) / ry;
        int ny2 = (ny * ny) / 1000;
        if (ny2 >= 1000) continue;
        for (int px = x0; px < x1; px++) {
            int dx = px - cx;
            int nx = (dx * 1000) / rx;
            int d2 = ny2 + (nx * nx) / 1000;
            if (d2 >= 1000) continue;
            int fall = 1000 - d2;
            int a = (strength * fall / 1000) * fall / 1000;
            if (a <= 0) continue;
            fb_put((u32)px, (u32)py,
                   gfx_mix(fb_get((u32)px, (u32)py), rgb, a));
        }
    }
}

/* The gloss across the top of a pane.
 *
 * A band down the upper part, strongest at the very top and gone by the
 * middle, which is what a curved surface under a light above it does. It is
 * the one flourish of that whole era of interfaces that still reads as
 * light rather than as decoration, so it is worth having and worth keeping
 * quiet: the strength here is a tenth of what those interfaces used. */
void fb_sheen(int x, int y, int w, int h, int r, int strength) {
    if (w <= 0 || h <= 0 || fb_clip_misses(x, y, w, h / 2)) return;
    int band = h / 2;
    if (band < 1) return;
    for (int j = 0; j < band; j++) {
        int fall = ((band - j) * 255) / band;
        int a = strength * fall / 255 * fall / 255;
        if (a <= 0) continue;
        int from_edge = j;
        round_row(x, y + j, w, r, from_edge, RGB(0xFF, 0xFF, 0xFF), a);
    }
}
