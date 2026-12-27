#pragma once
/* Extra characters for Zelr page text. ASCII still goes straight to the
   packed face. Accents use its original letters at the requested weight
   and size, with a small overlay drawn on demand, never a page-sized atlas. */
#include "html.h"

static inline int wt_next(const char *s, int n, unsigned *cp) {
    unsigned c = (u8)s[0];
    if (c < 128) { *cp = c; return 1; }
    int k = c < 194 ? 0 : c < 224 ? 2 : c < 240 ? 3 : c < 245 ? 4 : 0;
    *cp = 0xfffd;
    if (!k || k > n) return 1;
    unsigned v = c & (127u >> k);
    for (int j = 1; j < k; j++) {
        if (((u8)s[j] & 192) != 128) return 1;
        v = (v << 6) | (s[j] & 63);
    }
    if ((k == 3 && v < 2048) || (k == 4 && v < 65536) ||
        v > 0x10ffff || (v >= 0xd800 && v < 0xe000)) return 1;
    *cp = v;
    return k;
}

static inline int wt_prev(const char *s, int n) {
    if (n <= 0) return 0;
    do n--; while (n && ((u8)s[n] & 192) == 128);
    return n;
}

typedef struct { unsigned short cp; char base, mark; } wt_letter;
/* mark is the low byte of U+0300..U+0328, with '/' for a stroke. */
static const wt_letter wt_letters[] = {
    {0xc0,'A',0}, {0xc1,'A',1}, {0xc2,'A',2}, {0xc3,'A',3}, {0xc4,'A',8},
    {0xc5,'A',10}, {0xc7,'C',39}, {0xc8,'E',0}, {0xc9,'E',1}, {0xca,'E',2},
    {0xcb,'E',8}, {0xcc,'I',0}, {0xcd,'I',1}, {0xce,'I',2}, {0xcf,'I',8},
    {0xd1,'N',3}, {0xd2,'O',0}, {0xd3,'O',1}, {0xd4,'O',2}, {0xd5,'O',3},
    {0xd6,'O',8}, {0xd8,'O',47}, {0xd9,'U',0}, {0xda,'U',1}, {0xdb,'U',2},
    {0xdc,'U',8}, {0xdd,'Y',1}, {0xe0,'a',0}, {0xe1,'a',1}, {0xe2,'a',2},
    {0xe3,'a',3}, {0xe4,'a',8}, {0xe5,'a',10}, {0xe7,'c',39}, {0xe8,'e',0},
    {0xe9,'e',1}, {0xea,'e',2}, {0xeb,'e',8}, {0xec,'i',0}, {0xed,'i',1},
    {0xee,'i',2}, {0xef,'i',8}, {0xf1,'n',3}, {0xf2,'o',0}, {0xf3,'o',1},
    {0xf4,'o',2}, {0xf5,'o',3}, {0xf6,'o',8}, {0xf8,'o',47}, {0xf9,'u',0},
    {0xfa,'u',1}, {0xfb,'u',2}, {0xfc,'u',8}, {0xfd,'y',1}, {0xff,'y',8},
    {0x100,'A',4}, {0x101,'a',4}, {0x102,'A',6}, {0x103,'a',6}, {0x104,'A',40},
    {0x105,'a',40}, {0x106,'C',1}, {0x107,'c',1}, {0x108,'C',2}, {0x109,'c',2},
    {0x10a,'C',7}, {0x10b,'c',7}, {0x10c,'C',12}, {0x10d,'c',12}, {0x10e,'D',12},
    {0x10f,'d',12}, {0x112,'E',4}, {0x113,'e',4}, {0x114,'E',6}, {0x115,'e',6},
    {0x116,'E',7}, {0x117,'e',7}, {0x118,'E',40}, {0x119,'e',40}, {0x11a,'E',12},
    {0x11b,'e',12}, {0x11c,'G',2}, {0x11d,'g',2}, {0x11e,'G',6}, {0x11f,'g',6},
    {0x120,'G',7}, {0x121,'g',7}, {0x122,'G',39}, {0x123,'g',39}, {0x124,'H',2},
    {0x125,'h',2}, {0x128,'I',3}, {0x129,'i',3}, {0x12a,'I',4}, {0x12b,'i',4},
    {0x12c,'I',6}, {0x12d,'i',6}, {0x12e,'I',40}, {0x12f,'i',40}, {0x130,'I',7},
    {0x134,'J',2}, {0x135,'j',2}, {0x136,'K',39}, {0x137,'k',39}, {0x139,'L',1},
    {0x13a,'l',1}, {0x13b,'L',39}, {0x13c,'l',39}, {0x13d,'L',12}, {0x13e,'l',12},
    {0x141,'L',47}, {0x142,'l',47}, {0x143,'N',1}, {0x144,'n',1}, {0x145,'N',39},
    {0x146,'n',39}, {0x147,'N',12}, {0x148,'n',12}, {0x14c,'O',4}, {0x14d,'o',4},
    {0x14e,'O',6}, {0x14f,'o',6}, {0x150,'O',11}, {0x151,'o',11}, {0x154,'R',1},
    {0x155,'r',1}, {0x156,'R',39}, {0x157,'r',39}, {0x158,'R',12}, {0x159,'r',12},
    {0x15a,'S',1}, {0x15b,'s',1}, {0x15c,'S',2}, {0x15d,'s',2}, {0x15e,'S',39},
    {0x15f,'s',39}, {0x160,'S',12}, {0x161,'s',12}, {0x162,'T',39}, {0x163,'t',39},
    {0x164,'T',12}, {0x165,'t',12}, {0x168,'U',3}, {0x169,'u',3}, {0x16a,'U',4},
    {0x16b,'u',4}, {0x16c,'U',6}, {0x16d,'u',6}, {0x16e,'U',10}, {0x16f,'u',10},
    {0x170,'U',11}, {0x171,'u',11}, {0x172,'U',40}, {0x173,'u',40}, {0x174,'W',2},
    {0x175,'w',2}, {0x176,'Y',2}, {0x177,'y',2}, {0x178,'Y',8}, {0x179,'Z',1},
    {0x17a,'z',1}, {0x17b,'Z',7}, {0x17c,'z',7}, {0x17d,'Z',12}, {0x17e,'z',12},
};
#define WT_LETTERS ((int)(sizeof(wt_letters)/sizeof(*wt_letters)))

static inline const wt_letter *wt_accent(unsigned cp) {
    int lo = 0, hi = WT_LETTERS;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (cp < wt_letters[mid].cp) hi = mid;
        else if (cp > wt_letters[mid].cp) lo = mid+1;
        else return wt_letters + mid;
    }
    return 0;
}

/* Common decorative alphabets such as script and Fraktur use the
   corresponding letter in the local face. Leave the source DOM intact. */
static inline unsigned wt_plain(unsigned cp) {
    if (cp >= 0x1d400 && cp < 0x1d6a4) {
        int pos = (cp - 0x1d400) % 52;
        return pos < 26 ? 'A' + pos : 'a' + pos - 26;
    }
    if (cp >= 0x1d7ce && cp <= 0x1d7ff) return '0' + (cp - 0x1d7ce) % 10;
    if (cp >= 0x24b6 && cp <= 0x24e9) return cp < 0x24d0 ? 'A'+cp-0x24b6 : 'a'+cp-0x24d0;
    if (cp >= 0xff01 && cp <= 0xff5e) return cp - 0xfee0;
    if (cp >= 0x2100 && cp <= 0x214f) {
        switch (cp) {
            case 0x2102: case 0x212d: return 'C';
            case 0x210b: case 0x210c: case 0x210d: return 'H';
            case 0x210e: return 'h';
            case 0x2110: case 0x2111: return 'I';
            case 0x2112: return 'L'; case 0x2113: return 'l';
            case 0x2115: return 'N'; case 0x2119: return 'P'; case 0x211a: return 'Q';
            case 0x211b: case 0x211c: case 0x211d: return 'R';
            case 0x2124: case 0x2128: return 'Z'; case 0x212c: return 'B';
            case 0x212f: return 'e'; case 0x2130: return 'E'; case 0x2131: return 'F';
            case 0x2133: return 'M'; case 0x2134: return 'o';
        }
    }
    return cp;
}

/* Monotonic Greek. Use the packed letter where the outline is shared
   with Latin. Other letters use the same strokes as the symbols below. */
static inline unsigned wt_greek_base(unsigned cp, int *mark) {
    *mark = -1;
    if (cp >= 0x386 && cp <= 0x38f) {
        static const unsigned short upper[] = {0x391,0,0x395,0x397,0x399,0,0x39f,0,0x3a5,0x3a9};
        if (!upper[cp-0x386]) return cp;
        *mark = 1;
        return upper[cp-0x386];
    }
    if (cp >= 0x3ac && cp <= 0x3af) {
        static const unsigned short lower[] = {0x3b1,0x3b5,0x3b7,0x3b9};
        *mark = 1;
        return lower[cp-0x3ac];
    }
    if (cp >= 0x3cc && cp <= 0x3ce) {
        static const unsigned short lower[] = {0x3bf,0x3c5,0x3c9};
        *mark = 1;
        return lower[cp-0x3cc];
    }
    if (cp == 0x3aa || cp == 0x3ab || cp == 0x3ca || cp == 0x3cb || cp == 0x390 || cp == 0x3b0) {
        *mark = 8;
        if (cp == 0x3aa || cp == 0x3ab) return cp == 0x3aa ? 0x399 : 0x3a5;
        return cp == 0x3ca || cp == 0x390 ? 0x3b9 : 0x3c5;
    }
    return cp;
}

static inline int wt_greek_latin(unsigned cp) {
    if (cp >= 0x391 && cp <= 0x3a9) {
        int base = "AB..EZH.IK.MN.O.P..TY.X.."[cp-0x391];
        return base == '.' ? 0 : base;
    }
    if (cp == 0x3bf) return 'o';
    if (cp == 0x3c1) return 'p';
    if (cp == 0x3c7) return 'x';
    return 0;
}

static inline int wt_greek_width(unsigned cp) {
    int mark;
    cp = wt_greek_base(cp,&mark);
    if (cp < 0x391 || cp == 0x3a2 || cp > 0x3c9 || (cp > 0x3a9 && cp < 0x3b1)) return 0;
    if (cp == 0x3b9) return 29;
    if (cp == 0x3c9 || cp == 0x3a9 || cp == 0x3a8 || cp == 0x3c8) return 74;
    if (cp == 0x3b5 || cp == 0x3c2 || cp == 0x3c4 || cp == 0x3b6 || cp == 0x3be) return 48;
    return cp < 0x3b1 ? 66 : 58;
}

/* Pair the two Cyrillic case ranges before mapping shared outlines.
   A short letter keeps its own baseline and ascenders. */
static inline unsigned wt_cyr_base(unsigned cp, int *low, int *mark) {
    *low = (cp >= 0x430 && cp <= 0x45f) || cp == 0x491;
    if (*low) cp -= cp == 0x491 ? 1 : cp < 0x450 ? 32 : 80;
    *mark = -1;
    switch (cp) {
        case 0x400: *mark = 0; return 0x415;
        case 0x401: *mark = 8; return 0x415;
        case 0x403: *mark = 1; return 0x413;
        case 0x407: *mark = 8; return 0x406;
        case 0x40c: *mark = 1; return 0x41a;
        case 0x40d: *mark = 0; return 0x418;
        case 0x40e: *mark = 6; return 0x423;
        case 0x419: *mark = 6; return 0x418;
        default: return cp;
    }
}

static inline int wt_cyr_latin(unsigned cp, int low) {
    switch (cp) {
        case 0x405: return low ? 's' : 'S';
        case 0x406: return low ? 'i' : 'I';
        case 0x408: return low ? 'j' : 'J';
        case 0x410: return low ? 'a' : 'A';
        case 0x412: return low ? 0 : 'B';
        case 0x415: return low ? 'e' : 'E';
        case 0x41a: return low ? 0 : 'K';
        case 0x41c: return low ? 0 : 'M';
        case 0x41d: return low ? 0 : 'H';
        case 0x41e: return low ? 'o' : 'O';
        case 0x420: return low ? 'p' : 'P';
        case 0x421: return low ? 'c' : 'C';
        case 0x422: return low ? 0 : 'T';
        case 0x423: return low ? 'y' : 0;
        case 0x425: return low ? 'x' : 'X';
        default: return 0;
    }
}

static inline int wt_cyrillic(unsigned cp) {
    return (cp >= 0x400 && cp <= 0x45f) || cp == 0x490 || cp == 0x491;
}

static inline int wt_cyr_width(unsigned cp) {
    int low, mark;
    cp = wt_cyr_base(cp,&low,&mark);
    int w = 66;
    if (cp == 0x413 || cp == 0x490 || cp == 0x417 || cp == 0x422) w = 56;
    if (cp == 0x41c || cp == 0x416 || cp == 0x424 || cp == 0x428 ||
        cp == 0x429 || cp == 0x42e || cp == 0x409 || cp == 0x40a) w = 86;
    if (cp == 0x42b || cp == 0x42a || cp == 0x414 || cp == 0x426) w = 74;
    return low ? (w*86+50)/100 : w;
}

/* Advance in hundredths of an em. */
static inline int wt_units(unsigned cp) {
    if (cp >= 0x386 && cp <= 0x3ce) return wt_greek_width(cp);
    if (wt_cyrillic(cp)) return wt_cyr_width(cp);
    switch (cp) {
        case 0x2018: case 0x2019: case 0x201a: case 0xb7: return 26;
        case 0x201c: case 0x201d: case 0x201e: case 0xb0: return 42;
        case 0x2013: case 0x2022: case 0x25cf: case 0x25aa: return 50;
        case 0x2014: return 100;
        case 0x2026: return 84;
        case 0x2190: case 0x2192: case 0x2605: case 0x2606:
        case 0x2661: case 0x2665: case 0x2764: return 82;
        case 0x2191: case 0x2193: case 0x2212: case 0x2713:
        case 0xd7: case 0xf7: case 0xb1: case 0x20ac: case 0xa3:
        case 0x2264: case 0x2265: case 0x2260: return 64;
        default: return 0;
    }
}

/* Simple one-to-one case pairs used by text-transform. Only change
   rendered text. Attribute values, the DOM and script strings stay intact. */
static inline unsigned wt_case(unsigned cp, int upper) {
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 0xc0 && cp <= 0xde && cp != 0xd7) ||
        (cp >= 0x391 && cp <= 0x3ab && cp != 0x3a2) || (cp >= 0x410 && cp <= 0x42f))
        return upper ? cp : cp+32;
    if ((cp >= 'a' && cp <= 'z') || (cp >= 0xe0 && cp <= 0xfe && cp != 0xf7) ||
        (cp >= 0x3b1 && cp <= 0x3cb) || (cp >= 0x430 && cp <= 0x44f))
        return upper ? (cp == 0x3c2 ? 0x3a3 : cp-32) : cp;
    if (cp >= 0x400 && cp <= 0x40f) return upper ? cp : cp+80;
    if (cp >= 0x450 && cp <= 0x45f) return upper ? cp-80 : cp;
    if ((cp >= 0x100 && cp <= 0x12f) || (cp >= 0x132 && cp <= 0x137) ||
        (cp >= 0x14a && cp <= 0x177) || cp == 0x490 || cp == 0x491)
        return (cp & ~1u) + !upper;
    if ((cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17e))
        return ((cp-1) & ~1u) + 1 + !upper;
    if (cp == 0xff || cp == 0x178) return upper ? 0x178 : 0xff;
    if (cp >= 0x386 && cp <= 0x3ce) {
        static const unsigned short pairs[][2] = {
            {0x386,0x3ac},{0x388,0x3ad},{0x389,0x3ae},{0x38a,0x3af},
            {0x38c,0x3cc},{0x38e,0x3cd},{0x38f,0x3ce}
        };
        for (int i=0;i<7;i++) if (cp == pairs[i][upper]) return pairs[i][!upper];
    }
    return cp;
}

static inline int wt_prepare(const char *s, int n, char *out, int cap) {
    int w = 0;
    for (int i = 0; i < n && w <= cap-8;) {
        unsigned cp;
        i += wt_next(s+i, n-i, &cp);
        cp = wt_plain(cp);
        /* Compose one ordinary base and mark without treating a following
           sequence of decorative combining marks as extra columns. */
        if ((cp < 128 || wt_cyrillic(cp)) && i < n && ((u8)s[i] == 0xcc || (u8)s[i] == 0xcd)) {
            unsigned mark;
            int k = wt_next(s+i,n-i,&mark);
            if (cp >= 0x400) {
                unsigned next = 0;
                if (mark == 0x308 && (cp == 0x415 || cp == 0x435)) next = cp == 0x415 ? 0x401 : 0x451;
                if (mark == 0x308 && (cp == 0x406 || cp == 0x456)) next = cp+1;
                if (mark == 0x306 && (cp == 0x418 || cp == 0x438)) next = cp+1;
                if (mark == 0x306 && (cp == 0x423 || cp == 0x443)) next = cp == 0x423 ? 0x40e : 0x45e;
                if (next) { cp = next; i += k; }
            } else if (mark >= 0x300 && mark <= 0x328)
                for (int j = 0; j < WT_LETTERS; j++)
                    if ((unsigned)wt_letters[j].base == cp && (unsigned)wt_letters[j].mark == mark-0x300) {
                        cp = wt_letters[j].cp;
                        i += k;
                        break;
                    }
        }
        if (cp < 128) out[w++] = (char)cp;
        else if (cp == 0xa0 || wt_units(cp) || wt_accent(cp)) w += html_utf8(cp, out+w);
        else if (cp == 0xdf || cp == 0x1e9e || cp == 0x152 || cp == 0x153 || cp == 0xc6 || cp == 0xe6) {
            const char *pair = cp==0xdf ? "ss" : cp==0x1e9e ? "SS" : cp==0x152 ? "OE" :
                               cp==0x153 ? "oe" : cp==0xc6 ? "AE" : "ae";
            out[w++] = pair[0]; out[w++] = pair[1];
        } else if (cp == 0xad || cp == 0x61c || (cp >= 0x202a && cp <= 0x202e) ||
                   (cp >= 0x2066 && cp <= 0x2069)) continue;
        else w += html_fold_cp(cp, out+w);
    }
    return w;
}

static inline int wt_advance(const face_t *f, unsigned cp) {
    if (cp == 0xa0) cp = ' ';
    if (cp >= 0x386 && cp <= 0x3ce) {
        int mark, latin = wt_greek_latin(wt_greek_base(cp,&mark));
        if (latin) cp = (unsigned)latin;
    }
    if (wt_cyrillic(cp)) {
        int low, mark;
        unsigned base = wt_cyr_base(cp,&low,&mark);
        int latin = wt_cyr_latin(base,low);
        if (latin) cp = (unsigned)latin;
    }
    if (cp > FACE_LAST) {
        const wt_letter *letter = wt_accent(cp);
        if (letter) cp = letter->base;
        else {
            int units = wt_units(cp);
            if (units && !f->mono) return (units*f->size+50)/100;
            cp = '?';
        }
    }
    if (cp < FACE_FIRST) cp = ' ';
    return f->glyphs[cp-FACE_FIRST].advance;
}

/* An em is 100 units, y increases above the baseline. Blend a round
   stroke in 1/16 pixel units at the final resolution. */
typedef struct { face_glyph g; int size, base; u8 mask[64*64]; } wt_tile;
static void wt_stroke(wt_tile *t, int x0, int y0, int x1, int y1, int width) {
    int w = t->g.w, h = t->g.h, scale = t->size * 16;
    x0 = x0*scale/100 - 16*t->g.left;
    x1 = x1*scale/100 - 16*t->g.left;
    y0 = t->base*16 - y0*scale/100;
    y1 = t->base*16 - y1*scale/100;
    int dx = x1-x0, dy = y1-y0, len = dx*dx+dy*dy;
    int r = (width*scale+100)/200;
    if (r < 7) r = 7;
    int inner = r > 8 ? (r-8)*(r-8) : 0, outer = (r+8)*(r+8);
    for (int j = 0; j < h; j++) {
        int y = j*16+8-y0;
        if ((y < -r-8 && y-dy < -r-8) || (y > r+8 && y-dy > r+8)) continue;
        for (int i = 0; i < w; i++) {
            int x = i*16+8-x0, u = x, v = y;
            int dot = x*dx + y*dy;
            if (dot > 0 && len) {
                if (dot > len) dot = len;
                u -= dx*dot/len;
                v -= dy*dot/len;
            }
            int d = u*u+v*v;
            if (d >= outer) continue;
            int a = d <= inner ? 255 : (outer-d)*255/(outer-inner);
            if (a > t->mask[j*w+i]) t->mask[j*w+i] = (u8)a;
        }
    }
}

static void wt_mark(wt_tile *t, int x, int y, int mark, int p) {
    switch (mark) {
        case 0: wt_stroke(t,x-6,y+11,x+3,y+1,p); break;
        case 1: wt_stroke(t,x+6,y+11,x-3,y+1,p); break;
        case 2: case 12: case 6: {
            int end = mark == 2 ? y : y+9, mid = mark == 2 ? y+9 : y;
            wt_stroke(t,x-10,end,x,mid,p);
            wt_stroke(t,x,mid,x+10,end,p);
            break;
        }
        case 3:
            wt_stroke(t,x-12,y+2,x-5,y+8,p);
            wt_stroke(t,x-5,y+8,x+5,y+2,p);
            wt_stroke(t,x+5,y+2,x+12,y+8,p);
            break;
        case 4: wt_stroke(t,x-11,y+4,x+11,y+4,p); break;
        case 7: wt_stroke(t,x,y+4,x,y+4,p+3); break;
        case 8:
            wt_stroke(t,x-9,y+4,x-9,y+4,p+3);
            wt_stroke(t,x+9,y+4,x+9,y+4,p+3);
            break;
        case 10:
            wt_stroke(t,x-6,y+4,x,y+11,5);
            wt_stroke(t,x,y+11,x+6,y+4,5);
            wt_stroke(t,x+6,y+4,x,y-2,5);
            wt_stroke(t,x,y-2,x-6,y+4,5);
            break;
        case 11:
            wt_stroke(t,x+1,y+11,x-8,y,p-1);
            wt_stroke(t,x+12,y+11,x+3,y,p-1);
            break;
        case 39: case 40: {
            int dir = mark == 39 ? -1 : 1;
            wt_stroke(t,x,0,x-dir*5,-9,p);
            wt_stroke(t,x-dir*5,-9,x+dir*4,-16,p);
            break;
        }
        case '/': wt_stroke(t,x-23,4,x+23,y-12,p); break;
    }
}

/* A path is a sequence of (x,y) pairs, separated by a negative x
   when lifting the pen. Keep even the smallest drawing in em units. */
/* Upright Cyrillic small letters largely share their capitals' skeleton.
   Preserve the height of the ascender in be and the stem in ef. */
static void wt_path(wt_tile *t, int pen, int low, const signed char *v) {
    int x = -1, y = 0;
    while (*v != -2) {
        int a = *v++;
        if (a == -1) { x = -1; continue; }
        int b = *v++;
        if (low) {
            a = (a*86+50)/100;
            if (b > 4) b = 4+((b-4)*74+50)/100;
        }
        if (x >= 0) wt_stroke(t,x,y,a,b,pen);
        x = a; y = b;
    }
}

static void wt_cyr_draw(wt_tile *t, unsigned base, int low, int pen) {
#define CY(...) wt_path(t,pen,low,(const signed char[]){__VA_ARGS__,-2})
    switch (base) {
        case 0x402: case 0x40b:
            CY(5,66,46,66,-1,19,66,19,4,-1,19,35,31,43,45,44,54,39,58,30,58,4);
            if (base == 0x402) CY(58,4,53,-10,41,-15);
            break;
        case 0x404:
            CY(56,60,45,66,27,66,14,58,8,43,8,26,14,12,27,4,45,4,56,10,-1,9,35,42,35);
            break;
        case 0x409:
            CY(5,4,11,7,16,18,20,66,42,66,42,4,64,4,74,9,78,19,75,30,65,36,42,36);
            break;
        case 0x40a:
            CY(10,66,10,4,-1,10,36,65,36,75,30,78,19,74,9,64,4,42,4,42,66);
            break;
        case 0x40f: CY(10,66,10,4,56,4,56,66,-1,33,4,33,-13); break;
        case 0x411:
            if (low) CY(55,93,48,88,23,83,14,77,9,66,8,38,12,17,21,6,35,3,48,7,56,19,57,36,51,50,39,57,24,56,13,48,8,34);
            else CY(54,66,10,66,10,4,42,4,53,10,57,21,53,32,42,38,10,38);
            break;
        case 0x412:
            CY(10,4,10,66,40,66,50,62,54,53,51,43,41,36,10,36,-1,41,36,53,31,57,20,53,10,42,4,10,4);
            break;
        case 0x413: case 0x490:
            CY(10,4,10,66,48,66);
            if (base == 0x490) CY(48,66,48,79);
            break;
        case 0x414:
            CY(7,-10,7,4,67,4,67,-10,-1,12,4,19,18,23,66,55,66,55,4);
            break;
        case 0x416:
            CY(8,66,33,35,6,4,-1,33,35,53,35,-1,43,66,43,4,-1,78,66,53,35,80,4);
            break;
        case 0x417:
            CY(8,60,18,66,35,66,44,61,48,52,44,42,33,36,22,36,-1,33,36,44,32,49,22,46,12,35,5,18,4,7,11);
            break;
        case 0x418: CY(10,66,10,4,56,66,56,4); break;
        case 0x41a: CY(10,66,10,4,-1,55,66,26,35,10,35,-1,26,35,57,4); break;
        case 0x41b: CY(5,4,12,6,17,15,22,66,55,66,55,4); break;
        case 0x41c: CY(10,4,10,66,43,7,76,66,76,4); break;
        case 0x41d: CY(10,66,10,4,-1,10,35,56,35,-1,56,66,56,4); break;
        case 0x41f: CY(10,4,10,66,56,66,56,4); break;
        case 0x422: CY(6,66,50,66,-1,28,66,28,4); break;
        case 0x423: CY(7,66,35,21,-1,58,66,30,12,22,5,12,4); break;
        case 0x424:
            CY(43,low ? 96 : 70,43,low ? -18 : 0,-1,43,57,25,57,14,52,8,42,8,28,14,18,25,13,61,13,72,18,78,28,78,42,72,52,61,57,43,57);
            break;
        case 0x426: CY(10,66,10,4,66,4,66,-10,-1,56,4,56,66); break;
        case 0x427: CY(9,66,9,41,13,31,24,26,40,27,55,34,-1,55,66,55,4); break;
        case 0x428: case 0x429:
            CY(9,66,9,4,73,4,73,66,-1,41,66,41,4);
            if (base == 0x429) CY(73,4,81,4,81,-11);
            break;
        case 0x42a: CY(5,66,23,66,23,4,51,4,61,9,66,21,61,32,51,38,23,38); break;
        case 0x42b: CY(10,66,10,4,33,4,44,9,48,20,44,32,33,38,10,38,-1,64,66,64,4); break;
        case 0x42c: CY(10,66,10,4,41,4,52,9,57,21,52,33,41,38,10,38); break;
        case 0x42d:
            CY(10,60,21,66,39,66,52,58,58,43,58,26,52,12,39,4,21,4,10,10,-1,57,35,24,35);
            break;
        case 0x42e:
            CY(9,66,9,4,-1,9,35,29,35,-1,29,43,34,58,45,66,62,66,73,58,78,43,78,27,73,12,62,4,45,4,34,12,29,27,29,43);
            break;
        case 0x42f:
            CY(55,4,55,66,26,66,15,61,10,49,14,37,25,31,55,31,-1,28,31,9,4);
            break;
    }
#undef CY
}

static void wt_greek_draw(wt_tile *t, unsigned cp, int pen) {
#define WT_PATH(...) wt_path(t,pen,0,(const signed char[]){__VA_ARGS__,-2})
    switch (cp) {
        case 0x393: WT_PATH(12,4,12,66,55,66); break; /* Gamma */
        case 0x394: WT_PATH(6,4,33,67,60,4,6,4); break;
        case 0x398: WT_PATH(23,4,12,13,7,28,7,43,12,57,23,66,43,66,54,57,59,43,59,28,54,13,43,4,23,4,-1,21,35,45,35); break;
        case 0x39b: WT_PATH(6,4,33,67,60,4); break;
        case 0x39e: WT_PATH(9,66,57,66,-1,15,35,51,35,-1,9,4,57,4); break;
        case 0x3a0: WT_PATH(11,4,11,66,55,66,55,4); break;
        case 0x3a3: WT_PATH(56,66,10,66,35,35,10,4,56,4); break;
        case 0x3a6: WT_PATH(33,68,33,2,-1,21,12,9,21,6,35,9,49,21,58,45,58,57,49,60,35,57,21,45,12,21,12); break;
        case 0x3a8: WT_PATH(37,68,37,2,-1,8,66,9,42,15,30,25,24,49,24,59,30,65,42,66,66); break;
        case 0x3a9: WT_PATH(6,4,25,4,14,15,8,32,10,49,20,62,30,66,44,66,54,62,64,49,66,32,60,15,49,4,68,4); break;
        case 0x3b1: WT_PATH(49,46,42,17,34,6,25,4,14,8,8,19,8,31,14,42,25,46,34,43,42,33,47,10,52,4); break;
        case 0x3b2: WT_PATH(10,-17,10,54,16,65,27,70,40,67,47,57,46,47,39,39,26,36,39,34,48,26,49,15,42,6,29,3,17,7,10,16); break;
        case 0x3b3: WT_PATH(5,46,14,41,24,22,30,4,30,-17,-1,30,4,51,46); break;
        case 0x3b4: WT_PATH(43,64,33,69,19,69,13,62,19,54,43,38,49,27,48,15,40,6,27,3,15,7,8,17,8,29,14,39,26,45,33,45); break;
        case 0x3b5: WT_PATH(39,41,29,46,17,46,9,40,9,32,17,25,32,25,-1,17,25,7,17,9,9,19,4,31,4,41,10); break;
        case 0x3b6: WT_PATH(10,68,38,68,20,49,9,29,9,16,14,8,34,1,39,-7,34,-17); break;
        case 0x3b7: WT_PATH(6,46,11,42,11,4,-1,11,31,18,42,30,46,41,43,47,34,47,-17); break;
        case 0x3b8: WT_PATH(20,4,12,13,9,27,9,46,13,61,22,69,36,69,45,61,49,46,49,27,46,13,38,4,20,4,-1,10,36,48,36); break;
        case 0x3b9: WT_PATH(10,46,10,13,14,5,22,4); break;
        case 0x3ba: WT_PATH(11,46,11,4,-1,12,17,47,46,-1,27,29,49,4); break;
        case 0x3bb: WT_PATH(9,68,18,67,25,57,50,4,-1,29,45,8,4); break;
        case 0x3bc: WT_PATH(10,46,10,-17,-1,10,17,16,7,26,4,38,7,46,18,-1,46,46,46,10,50,4); break;
        case 0x3bd: WT_PATH(7,46,27,4,45,27,49,46); break;
        case 0x3be: WT_PATH(10,68,38,68,18,59,11,50,14,40,30,36,38,36,-1,30,36,16,32,8,22,10,11,21,5,36,0,39,-8,35,-17); break;
        case 0x3c0: WT_PATH(6,45,52,45,-1,17,44,15,13,11,4,-1,41,44,41,13,46,4,51,4); break;
        case 0x3c2: WT_PATH(40,42,32,46,20,45,10,37,7,25,10,14,18,8,36,2,40,-7,35,-17); break;
        case 0x3c3: WT_PATH(52,45,24,45,13,40,7,29,8,17,15,7,26,4,38,7,46,18,46,29,40,40,30,45); break;
        case 0x3c4: WT_PATH(6,45,42,45,-1,23,44,23,14,27,6,37,4); break;
        case 0x3c5: WT_PATH(8,46,9,17,15,7,26,4,37,6,46,16,49,32,47,46); break;
        case 0x3c6: WT_PATH(15,44,8,34,7,22,12,10,24,4,37,5,47,12,51,26,47,39,39,46,32,43,29,35,29,-17); break;
        case 0x3c8: WT_PATH(37,53,37,-17,-1,8,46,10,19,17,9,28,4,46,4,57,9,64,19,66,46); break;
        case 0x3c9: WT_PATH(15,46,8,32,8,15,13,6,22,4,31,7,37,17,37,33,-1,37,17,43,7,52,4,61,6,66,15,66,32,59,46); break;
    }
#undef WT_PATH
}

static void wt_symbol(wt_tile *t, unsigned cp, int p) {
    int cx = wt_units(cp)/2;
    switch (cp) {
        case 0x2018: case 0x2019: case 0x201a:
        case 0x201c: case 0x201d: case 0x201e: {
            int y = cp == 0x201a || cp == 0x201e ? 5 : 65;
            int dir = cp == 0x2018 || cp == 0x201c ? -1 : 1;
            for (int x = 13; x < 2*cx; x += 16) {
                wt_stroke(t,x,y,x,y,p+4);
                wt_stroke(t,x,y,x-dir*5,y-dir*11,p-2);
            }
            break;
        }
        case 0x2013: case 0x2014: case 0x2212: case 0xb1:
            wt_stroke(t,7,29,2*cx-7,29,p);
            if (cp == 0xb1) { wt_stroke(t,cx,12,cx,51,p); wt_stroke(t,7,0,57,0,p-2); }
            break;
        case 0x2026:
            for (int x = 14; x < 84; x += 28) wt_stroke(t,x,5,x,5,p+4);
            break;
        case 0xb7: case 0x2022: case 0x25cf: case 0x25aa:
            wt_stroke(t,cx,28,cx,28,cp == 0xb7 ? p+3 : cp == 0x25cf ? 39 : 24);
            break;
        case 0xb0: wt_mark(t,21,59,10,p); break;
        case 0xd7: wt_stroke(t,13,9,51,47,p); wt_stroke(t,13,47,51,9,p); break;
        case 0xf7:
            wt_stroke(t,8,28,56,28,p);
            wt_stroke(t,32,9,32,9,p+2); wt_stroke(t,32,47,32,47,p+2);
            break;
        case 0x2190: case 0x2192: {
            int tip = cp == 0x2190 ? 8 : 74, wing = tip == 8 ? 31 : 51;
            wt_stroke(t,8,31,74,31,p);
            wt_stroke(t,tip,31,wing,54,p); wt_stroke(t,tip,31,wing,8,p);
            break;
        }
        case 0x2191: case 0x2193: {
            int tip = cp == 0x2191 ? 66 : 4, wing = tip == 4 ? 27 : 43;
            wt_stroke(t,32,4,32,66,p);
            wt_stroke(t,32,tip,10,wing,p); wt_stroke(t,32,tip,54,wing,p);
            break;
        }
        case 0x2264: case 0x2265: case 0x2260:
            wt_stroke(t,10,3,54,3,p);
            if (cp == 0x2260) {
                wt_stroke(t,10,37,54,37,p); wt_stroke(t,19,-5,45,50,p);
            } else {
                int x = cp == 0x2264 ? 10 : 54;
                wt_stroke(t,x,37,64-x,56,p); wt_stroke(t,x,37,64-x,18,p);
            }
            break;
        case 0x2713: wt_stroke(t,6,27,25,6,p); wt_stroke(t,25,6,57,57,p); break;
        case 0x2605: case 0x2606: {
            const int x[] = {41,51,77,56,63,41,19,26,5,31,41};
            const int y[] = {70,46,44,26,2,16,2,26,44,46,70};
            for (int i = 0; i < 10; i++) {
                wt_stroke(t,x[i],y[i],x[i+1],y[i+1],5);
                if (cp == 0x2605) wt_stroke(t,41,34,x[i],y[i],i%2 ? 18 : 6);
            }
            break;
        }
        case 0x2661: case 0x2665: case 0x2764:
            for (int d = -1; d <= 1; d += 2) {
                wt_stroke(t,41,4,41+d*30,36,p);
                wt_stroke(t,41+d*30,36,41+d*31,51,p);
                wt_stroke(t,41+d*31,51,41+d*22,60,p);
                wt_stroke(t,41+d*22,60,41+d*10,60,p);
                wt_stroke(t,41+d*10,60,41,48,p);
                if (cp != 0x2661) {
                    wt_stroke(t,41,22,41+d*18,46,34);
                    wt_stroke(t,41,26,41+d*10,47,29);
                }
            }
            break;
        case 0xa3:
            wt_stroke(t,10,4,55,4,p); wt_stroke(t,9,4,23,17,p);
            wt_stroke(t,23,17,18,53,p); wt_stroke(t,18,53,28,65,p);
            wt_stroke(t,28,65,46,65,p); wt_stroke(t,46,65,53,58,p);
            wt_stroke(t,8,33,43,33,p);
            break;
        case 0x20ac:
            wt_stroke(t,6,28,45,28,p-2); wt_stroke(t,6,42,48,42,p-2);
            wt_stroke(t,17,22,17,48,p); wt_stroke(t,17,22,28,7,p);
            wt_stroke(t,17,48,28,63,p); wt_stroke(t,28,63,46,66,p);
            wt_stroke(t,28,7,46,4,p); wt_stroke(t,46,4,55,9,p);
            wt_stroke(t,46,66,55,61,p);
            break;
    }
}

/* Only drawing consults this cache. Measuring a line never rasterises it. */
static const face_glyph *wt_glyph(const face_t *f, unsigned cp, const u8 **pixels) {
    if (cp == 0xa0) cp = ' ';
    const wt_letter *letter = cp > FACE_LAST ? wt_accent(cp) : 0;
    if (!letter && (cp <= FACE_LAST || !wt_units(cp))) {
        if (cp < FACE_FIRST) cp = ' ';
        if (cp > FACE_LAST) cp = '?';
        const face_glyph *g = &f->glyphs[cp-FACE_FIRST];
        *pixels = f->pixels+g->at;
        return g;
    }
    static struct { const face_t *font; unsigned cp; wt_tile tile; } cache[32];
    unsigned slot = (cp*31 + f->size + f->bold*7) % 32;
    wt_tile *t = &cache[slot].tile;
    *pixels = t->mask;
    if (cache[slot].font == f && cache[slot].cp == cp) return &t->g;
    cache[slot].font = f;
    cache[slot].cp = cp;
    t->size = f->size;
    t->base = (f->size*94+99)/100;
    int advance = wt_advance(f,cp);
    int width = f->size+6, height = t->base+f->size/4+2;
    if (width > 64) width = 64;
    if (height > 64) height = 64;
    int x = (width-advance)/2;
    t->g = (face_glyph){width,height,-x,t->base,advance,0};
    memset(t->mask,0,width*height);
    int mark = -1;
    unsigned greek = wt_greek_base(cp,&mark);
    int latin = letter ? letter->base : wt_greek_latin(greek);
    int low = 0;
    unsigned cyr = 0;
    if (wt_cyrillic(cp)) {
        cyr = wt_cyr_base(cp,&low,&mark);
        latin = wt_cyr_latin(cyr,low);
    }
    if (latin) {
        const face_glyph *base = &f->glyphs[latin-FACE_FIRST];
        int top = t->base-base->top;
        for (int j = 0; j < base->h; j++) {
            int y = top+j;
            if (y < 0 || y >= height) continue;
            if ((letter || mark >= 0) && (latin == 'i' || latin == 'j') && t->base-y > (f->size*55+99)/100) continue;
            for (int i = 0; i < base->w; i++) {
                int u = x+base->left+i;
                if (u >= 0 && u < width) t->mask[y*width+u] = f->pixels[base->at+j*base->w+i];
            }
        }
    } else if (cyr) wt_cyr_draw(t,cyr,low,f->bold ? 11 : 8);
    else if (cp >= 0x386 && cp <= 0x3ce) wt_greek_draw(t,greek,f->bold ? 11 : 8);
    else wt_symbol(t,cp,f->bold ? 10 : 8);
    if (letter || mark >= 0) {
        int high = (latin >= 'A' && latin <= 'Z') || latin == 'l' || latin == 'h' ||
                   latin == 'd' || latin == 't' || greek == 0x3a9 || (cyr && !low);
        wt_mark(t,advance*50/f->size,high ? 78 : 58,letter ? letter->mark : mark,f->bold ? 9 : 7);
    }
    return &t->g;
}
