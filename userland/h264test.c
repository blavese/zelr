/* The H.264 decoder, against streams it did not make.
 *
 * The streams come from tools/genh264.py: clips made there, encoded by
 * Windows' own H.264 encoder in four ways (CAVLC and CABAC, with and without
 * B pictures, a size that is cropped), and the answer is a checksum of each
 * plane of each frame Windows' own decoder made of them. Decoding H.264 is
 * exact, so the frames must be the same to the last sample, in the same
 * order.
 *
 * And damaged streams: a stream comes over the network, so the decoder must
 * survive anything in one -- bytes changed, a stream cut short -- by
 * refusing what does not decode, never by reading or writing where it
 * should not. Reaching the end of this program is that check.
 */
#include "zelr.h"
#include "alloc.h"
#include "h264.h"
#include "h264data.h"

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

static unsigned fnv(const u8 *p, int w, int h, int stride) {
    unsigned v = 2166136261u;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) v = (v ^ p[y * stride + x]) * 16777619u;
    return v;
}

static h264_dec dec;

/* Decodes a stream NAL by NAL, taking frames as they are due; with sums,
   compares each frame with them. Returns frames shown; *wrong gets the
   first frame that differs, or -1. */
static int run(const u8 *data, int len, const unsigned *sums, int nsums, int *wrong, int *w, int *h) {
    h264_open(&dec);
    *wrong = -1;
    int shown = 0, at = 0, s, n;
    h264_picture p;
    while (h264_next_nal(data, len, &at, &s, &n)) {
        h264_nal(&dec, data + s, n);
        while (h264_frame(&dec, &p)) {
            if (sums && shown < nsums) {
                unsigned y = fnv(p.y, p.width, p.height, p.stride_y);
                unsigned u = fnv(p.cb, p.width / 2, p.height / 2, p.stride_c);
                unsigned v = fnv(p.cr, p.width / 2, p.height / 2, p.stride_c);
                if ((y != sums[3 * shown] || u != sums[3 * shown + 1] || v != sums[3 * shown + 2]) && *wrong < 0)
                    *wrong = shown;
            }
            *w = p.width;
            *h = p.height;
            shown++;
        }
    }
    h264_flush(&dec);
    while (h264_frame(&dec, &p)) {
        if (sums && shown < nsums) {
            unsigned y = fnv(p.y, p.width, p.height, p.stride_y);
            unsigned u = fnv(p.cb, p.width / 2, p.height / 2, p.stride_c);
            unsigned v = fnv(p.cr, p.width / 2, p.height / 2, p.stride_c);
            if ((y != sums[3 * shown] || u != sums[3 * shown + 1] || v != sums[3 * shown + 2]) && *wrong < 0)
                *wrong = shown;
        }
        shown++;
    }
    return shown;
}

/* Compare all subpixel positions on a border with the same samples
   inside an explicitly edge-extended reference. Include rectangular
   partitions and a sentinel in the unused part of every output row. */
static int check_prediction(int chroma) {
    u8 picture[32*32], padded[48*48], edge[256], inside[256];
    unsigned seed = 7129;
    for (int i = 0; i < 32*32; i++) {
        seed = seed * 1664525u + 1013904223u;
        picture[i] = seed >> 24;
    }
    for (int y = 0; y < 48; y++)
        for (int x = 0; x < 48; x++)
            padded[y*48+x] = picture[h264_clip3(0,31,y-8)*32+h264_clip3(0,31,x-8)];
    int steps = chroma ? 8 : 4;
    for (int w = chroma ? 2 : 4; w <= (chroma ? 8 : 16); w *= 2)
        for (int h = chroma ? 2 : 4; h <= (chroma ? 8 : 16); h *= 2)
            for (int pos = 0; pos < 4; pos++)
                for (int f = 0; f < steps*steps; f++) {
                    int x = (pos & 1) ? 32-w : -1;
                    int y = (pos & 2) ? 33-h : 0;
                    int fx = f % steps, fy = f / steps;
                    memset(edge, 0x59, sizeof(edge));
                    memset(inside, 0x59, sizeof(inside));
                    if (chroma) {
                        h264_mc_chroma(picture,32,32,x,y,fx,fy,w,h,edge);
                        h264_mc_chroma(padded,48,48,x+8,y+8,fx,fy,w,h,inside);
                    } else {
                        h264_mc_luma(picture,32,32,x,y,fx,fy,w,h,edge);
                        h264_mc_luma(padded,48,48,x+8,y+8,fx,fy,w,h,inside);
                    }
                    for (int i = 0; i < 256; i++) {
                        int stride = chroma ? 8 : 16;
                        if (edge[i] != inside[i]) return 0;
                        if ((i%stride >= w || i/stride >= h) && edge[i] != 0x59) return 0;
                    }
                }
    return 1;
}

int main(void) {
    ok("all quarter-pixel luma positions match the edge-extended picture", check_prediction(0));
    ok("all eighth-pixel chroma positions match the edge-extended picture", check_prediction(1));
    puts("h264\n");
    for (int k = 0; k < (int)(sizeof(H264_CASES) / sizeof(H264_CASES[0])); k++) {
        const h264_case *c = &H264_CASES[k];
        int wrong, w = 0, h = 0;
        int shown = run(c->data, c->len, c->sums, c->frames, &wrong, &w, &h);
        ok(c->name, 1);
        if (dec.errors) { puts("          "); puts(dec.why); putc('\n'); }
        okn("  every frame decodes and is shown", shown == c->frames && dec.errors == 0, shown);
        okn("  at the size the stream says it shows", w == c->width && h == c->height, w * 10000 + h);
        okn("  and each is Windows' decoding of it, in order (first differing frame)", wrong < 0, wrong);
        h264_close(&dec);
    }

    /* Simulate the last block missing from the first reference. The
       next dependent picture must stay out of both output and prediction.
       Restart the same clip at its first IDR and check the actual pixels. */
    {
        const h264_case *c = &H264_CASES[0];
        int at = 0, s, n, skipped = 0;
        h264_open(&dec);
        while (h264_next_nal(c->data, c->len, &at, &s, &n)) {
            if ((c->data[s] & 31) == 1 && dec.cur && dec.mbs) {
                dec.mb_slice[dec.mbs - 1] = -1;
                h264_nal(&dec, c->data + s, n);
                skipped = dec.need_idr && !dec.cur && !h264_waiting(&dec) && !dec.frames_decoded;
                break;
            }
            h264_nal(&dec, c->data + s, n);
        }
        ok("an incomplete reference and its dependent picture stay off screen", skipped);
        at = 0;
        while (h264_next_nal(c->data, c->len, &at, &s, &n)) {
            if ((c->data[s] & 31) == 1) break;
            h264_nal(&dec, c->data + s, n);
        }
        h264_flush(&dec);
        h264_picture p;
        ok("the next IDR restores clean playback", !dec.need_idr && h264_frame(&dec, &p) &&
           fnv(p.y, p.width, p.height, p.stride_y) == c->sums[0]);
        h264_close(&dec);
    }

    /* Damage. Every so many bytes after the parameter sets changed, at
       several spacings and starting points, in the streams that use each
       entropy coder; then each stream cut short at several places. */
    static u8 copy[80000];
    int runs = 0, refused = 0;
    for (int k = 0; k < (int)(sizeof(H264_CASES) / sizeof(H264_CASES[0])); k++) {
        const h264_case *c = &H264_CASES[k];
        if (c->len > (int)sizeof(copy)) continue;
        for (int step = 97; step < 2000; step = step * 2 + 1) {
            for (int i = 0; i < c->len; i++) copy[i] = c->data[i];
            for (int i = 64 + step / 3; i < c->len; i += step) copy[i] ^= (u8)(0x5A + i);
            int wrong, w, h;
            run(copy, c->len, 0, 0, &wrong, &w, &h);
            runs++;
            if (dec.errors) refused++;
            h264_close(&dec);
        }
        for (int cut = c->len / 7; cut < c->len; cut += c->len / 7) {
            int wrong, w, h;
            run(c->data, cut, 0, 0, &wrong, &w, &h);
            runs++;
            h264_close(&dec);
        }
    }
    okn("damaged and cut streams are decoded or refused, and nothing faults", runs > 20, runs);
    okn("and the damage is noticed, not decoded as if it were whole", refused > 0, refused);

    puts(failed ? "H264TEST_FAIL\n" : "H264TEST_PASS\n");
    return failed ? 1 : 0;
}
