#pragma once
/* Extra characters for Zelr page text. ASCII still goes straight to the
   packed face. Accents use its original letters at the requested weight
   and size, with a small overlay drawn on demand, never a page-sized atlas. */
#include "html.h"
#include "webemoji.h"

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

/* DOM selection offsets count UTF-16 code units. Cursor and anchor in the
   editor are UTF-8 byte boundaries. A split surrogate rounds down. */
static inline int wt_offset(const char *s,int limit,int to_bytes) {
    int n=w_len(s),pos=0,units=0;
    while (pos<n) {
        unsigned cp;
        int step=wt_next(s+pos,n-pos,&cp),size=cp>65535 ? 2 : 1;
        if (step<=0 || (to_bytes ? units+size : pos+step)>limit) break;
        units+=size;
        pos+=step;
    }
    return to_bytes ? pos : units;
}

typedef struct { unsigned short cp; char base, mark; } wt_letter;
/* mark is the low byte of U+0300..U+0328, with '/' and 53 for strokes. */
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
    {0x10f,'d',12}, {0x110,'D',53}, {0x111,'d',53}, {0x112,'E',4}, {0x113,'e',4}, {0x114,'E',6}, {0x115,'e',6},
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
    {0x1a0,'O',27}, {0x1a1,'o',27}, {0x1af,'U',27}, {0x1b0,'u',27},
    {0x1e02,'B',7}, {0x1e03,'b',7}, {0x1e04,'B',35}, {0x1e05,'b',35},
    {0x1e0a,'D',7}, {0x1e0b,'d',7}, {0x1e0c,'D',35}, {0x1e0d,'d',35},
    {0x1e10,'D',39}, {0x1e11,'d',39}, {0x1e1e,'F',7}, {0x1e1f,'f',7},
    {0x1e20,'G',4}, {0x1e21,'g',4}, {0x1e22,'H',7}, {0x1e23,'h',7},
    {0x1e24,'H',35}, {0x1e25,'h',35}, {0x1e26,'H',8}, {0x1e27,'h',8},
    {0x1e28,'H',39}, {0x1e29,'h',39}, {0x1e30,'K',1}, {0x1e31,'k',1},
    {0x1e32,'K',35}, {0x1e33,'k',35}, {0x1e36,'L',35}, {0x1e37,'l',35},
    {0x1e3e,'M',1}, {0x1e3f,'m',1}, {0x1e40,'M',7}, {0x1e41,'m',7},
    {0x1e42,'M',35}, {0x1e43,'m',35}, {0x1e44,'N',7}, {0x1e45,'n',7},
    {0x1e46,'N',35}, {0x1e47,'n',35}, {0x1e54,'P',1}, {0x1e55,'p',1},
    {0x1e56,'P',7}, {0x1e57,'p',7}, {0x1e58,'R',7}, {0x1e59,'r',7},
    {0x1e5a,'R',35}, {0x1e5b,'r',35}, {0x1e60,'S',7}, {0x1e61,'s',7},
    {0x1e62,'S',35}, {0x1e63,'s',35}, {0x1e6a,'T',7}, {0x1e6b,'t',7},
    {0x1e6c,'T',35}, {0x1e6d,'t',35}, {0x1e7c,'V',3}, {0x1e7d,'v',3},
    {0x1e7e,'V',35}, {0x1e7f,'v',35}, {0x1e80,'W',0}, {0x1e81,'w',0},
    {0x1e82,'W',1}, {0x1e83,'w',1}, {0x1e84,'W',8}, {0x1e85,'w',8},
    {0x1e86,'W',7}, {0x1e87,'w',7}, {0x1e88,'W',35}, {0x1e89,'w',35},
    {0x1e8a,'X',7}, {0x1e8b,'x',7}, {0x1e8c,'X',8}, {0x1e8d,'x',8},
    {0x1e8e,'Y',7}, {0x1e8f,'y',7}, {0x1e90,'Z',2}, {0x1e91,'z',2},
    {0x1e92,'Z',35}, {0x1e93,'z',35}, {0x1ea0,'A',35}, {0x1ea1,'a',35},
    {0x1ea2,'A',9}, {0x1ea3,'a',9}, {0x1ea4,'A',1}, {0x1ea5,'a',1},
    {0x1ea6,'A',0}, {0x1ea7,'a',0}, {0x1ea8,'A',9}, {0x1ea9,'a',9},
    {0x1eaa,'A',3}, {0x1eab,'a',3}, {0x1eac,'A',35}, {0x1ead,'a',35},
    {0x1eae,'A',1}, {0x1eaf,'a',1}, {0x1eb0,'A',0}, {0x1eb1,'a',0},
    {0x1eb2,'A',9}, {0x1eb3,'a',9}, {0x1eb4,'A',3}, {0x1eb5,'a',3},
    {0x1eb6,'A',35}, {0x1eb7,'a',35}, {0x1eb8,'E',35}, {0x1eb9,'e',35},
    {0x1eba,'E',9}, {0x1ebb,'e',9}, {0x1ebc,'E',3}, {0x1ebd,'e',3},
    {0x1ebe,'E',1}, {0x1ebf,'e',1}, {0x1ec0,'E',0}, {0x1ec1,'e',0},
    {0x1ec2,'E',9}, {0x1ec3,'e',9}, {0x1ec4,'E',3}, {0x1ec5,'e',3},
    {0x1ec6,'E',35}, {0x1ec7,'e',35}, {0x1ec8,'I',9}, {0x1ec9,'i',9},
    {0x1eca,'I',35}, {0x1ecb,'i',35}, {0x1ecc,'O',35}, {0x1ecd,'o',35},
    {0x1ece,'O',9}, {0x1ecf,'o',9}, {0x1ed0,'O',1}, {0x1ed1,'o',1},
    {0x1ed2,'O',0}, {0x1ed3,'o',0}, {0x1ed4,'O',9}, {0x1ed5,'o',9},
    {0x1ed6,'O',3}, {0x1ed7,'o',3}, {0x1ed8,'O',35}, {0x1ed9,'o',35},
    {0x1eda,'O',1}, {0x1edb,'o',1}, {0x1edc,'O',0}, {0x1edd,'o',0},
    {0x1ede,'O',9}, {0x1edf,'o',9}, {0x1ee0,'O',3}, {0x1ee1,'o',3},
    {0x1ee2,'O',35}, {0x1ee3,'o',35}, {0x1ee4,'U',35}, {0x1ee5,'u',35},
    {0x1ee6,'U',9}, {0x1ee7,'u',9}, {0x1ee8,'U',1}, {0x1ee9,'u',1},
    {0x1eea,'U',0}, {0x1eeb,'u',0}, {0x1eec,'U',9}, {0x1eed,'u',9},
    {0x1eee,'U',3}, {0x1eef,'u',3}, {0x1ef0,'U',35}, {0x1ef1,'u',35},
    {0x1ef2,'Y',0}, {0x1ef3,'y',0}, {0x1ef4,'Y',35}, {0x1ef5,'y',35},
    {0x1ef6,'Y',9}, {0x1ef7,'y',9}, {0x1ef8,'Y',3}, {0x1ef9,'y',3},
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
    if (cp>=0xff61 && cp<=0xff9f) {
        static const unsigned short kana[]={
            0x3002,0x300c,0x300d,0x3001,0x30fb,0x30f2,0x30a1,0x30a3,0x30a5,
            0x30a7,0x30a9,0x30e3,0x30e5,0x30e7,0x30c3,0x30fc,0x30a2,0x30a4,
            0x30a6,0x30a8,0x30aa,0x30ab,0x30ad,0x30af,0x30b1,0x30b3,0x30b5,
            0x30b7,0x30b9,0x30bb,0x30bd,0x30bf,0x30c1,0x30c4,0x30c6,0x30c8,
            0x30ca,0x30cb,0x30cc,0x30cd,0x30ce,0x30cf,0x30d2,0x30d5,0x30d8,
            0x30db,0x30de,0x30df,0x30e0,0x30e1,0x30e2,0x30e4,0x30e6,0x30e8,
            0x30e9,0x30ea,0x30eb,0x30ec,0x30ed,0x30ef,0x30f3,0x3099,0x309a,
        };
        return kana[cp-0xff61];
    }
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
static int wt_cell(unsigned cp);
static int wk_index(unsigned cp);
static int wth_mark(unsigned cp);
static int wth_width(unsigned cp);
static unsigned wk_voice(unsigned cp, unsigned mark);

static inline int wt_enclosed(unsigned cp) {
    return (cp>=0x2460 && cp<=0x24ff) || (cp>=0x2776 && cp<=0x2793);
}

static inline int wt_script_char(unsigned cp) {
    if (cp==0xb9 || cp==0xb2 || cp==0xb3) return cp==0xb9 ? '1' : cp==0xb2 ? '2' : '3';
    if (cp==0x2070 || cp==0x2071) return cp==0x2070 ? '0' : 'i';
    if (cp>=0x2074 && cp<=0x207f) return "456789+-=()n"[cp-0x2074];
    if (cp>=0x2080 && cp<=0x208e) return "0123456789+-=()"[cp-0x2080];
    if (cp>=0x2090 && cp<=0x209c) return "aeoxehklmnpst"[cp-0x2090];
    return 0;
}

static inline int wt_fraction(unsigned cp) {
    return (cp>=0xbc && cp<=0xbe) || (cp>=0x2150 && cp<=0x215f) || cp==0x2189;
}

static inline int wt_units(unsigned cp) {
    if (cp==0x2044) return 40;
    if (wt_fraction(cp)) return cp==0x2152 ? 103 : cp==0x215f ? 65 : 90;
    if (cp<0x2100 && wt_script_char(cp)) return 40;
    if (wt_enclosed(cp)) return 100;
    if (cp>=0x2500 && wt_cell(cp)) return 64;
    if ((cp>=0xe01 && cp<=0xe3a) || (cp>=0xe3f && cp<=0xe5b)) return wth_width(cp);
    if (cp>=0x3000 && wk_index(cp)!=-1) return 100;
    if ((cp>=0xac00 && cp<=0xd7a3) || (cp>=0x3131 && cp<=0x3163)) return 100;
    if (we_kind(cp)) return 100;
    if (cp >= 0x386 && cp <= 0x3ce) return wt_greek_width(cp);
    if (wt_cyrillic(cp)) return wt_cyr_width(cp);
    switch (cp) {
        case 0x2c8: case 0x2cc: case 0x2d0: case 0x2d1: return 26;
        case 0x26a: return 35;
        case 0x283: return 42;
        case 0x251: case 0x252: case 0x254: case 0x259: case 0x25b:
        case 0x25c: case 0x261: case 0x279: case 0x28a: case 0x28c: case 0x292: return 56;
        case 0x2039: case 0x203a: return 43;
        case 0x2303: case 0x2304: case 0x2315: case 0x25d0: case 0x22ee:
        case 0x2318: case 0x2325: case 0x21e7: case 0x23ce: case 0x232b: return 87;
        case 0x2018: case 0x2019: case 0x201a: case 0xb7: return 26;
        case 0x201c: case 0x201d: case 0x201e: case 0xb0: return 42;
        case 0x2013: case 0x2022: case 0x25cf: case 0x25aa: return 50;
        case 0x2014: return 100;
        case 0x2026: return 84;
        case 0x1f516: case 0x1f5d0: case 0x1f5b9: case 0x270e: case 0x21ba: case 0x21bb:
        case 0x2190: case 0x2192: case 0x2605: case 0x2606:
        case 0x2661: case 0x2665: case 0x221e: case 0x2630:
        case 0x2194: case 0x21d2: case 0x2197: return 82;
        case 0x221a: case 0x2248: case 0x2714: case 0x2715: case 0x2716:
        case 0x25b2: case 0x25bc: case 0x25b6: case 0x25c0:
        case 0x25be: case 0x25b4: case 0x25b8: case 0x25c2:
        case 0x25a0: case 0x25a1: case 0x2610: case 0x2611:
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
    if ((cp>=0x1e00 && cp<=0x1e95) || (cp>=0x1ea0 && cp<=0x1ef9) ||
        cp==0x1a0 || cp==0x1a1) return (cp & ~1u) + !upper;
    if (cp==0x1af || cp==0x1b0) return upper ? 0x1af : 0x1b0;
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

/* The shape of a Vietnamese vowel is independent of its tone. Keep
   the tone in the ordinary accent table so either mark can come first. */
static inline int wt_vowel_shape(unsigned cp) {
    if ((cp>=0x1ea4 && cp<=0x1ead) || (cp>=0x1ebe && cp<=0x1ec7) ||
        (cp>=0x1ed0 && cp<=0x1ed9)) return 2;
    if (cp>=0x1eae && cp<=0x1eb7) return 6;
    if ((cp>=0x1eda && cp<=0x1ee3) || (cp>=0x1ee8 && cp<=0x1ef1)) return 27;
    return -1;
}

static inline unsigned wt_compose(unsigned cp, unsigned mark) {
    if (wt_cyrillic(cp)) {
        if (mark==8 && (cp==0x415 || cp==0x435)) return cp==0x415 ? 0x401 : 0x451;
        if (mark==8 && (cp==0x406 || cp==0x456)) return cp+1;
        if (mark==6 && (cp==0x418 || cp==0x438)) return cp+1;
        if (mark==6 && (cp==0x423 || cp==0x443)) return cp==0x423 ? 0x40e : 0x45e;
        return 0;
    }
    const wt_letter *prev=cp<128 ? 0 : wt_accent(cp);
    if (cp>=128 && (!prev || wt_vowel_shape(cp)>=0)) return 0;
    for (int j=0;j<WT_LETTERS;j++) {
        const wt_letter *v=wt_letters+j;
        if ((unsigned)v->base != (prev ? (unsigned)prev->base : cp)) continue;
        int shape=wt_vowel_shape(v->cp);
        if (!prev && shape<0 && v->mark==(int)mark) return v->cp;
        if (prev && ((shape==prev->mark && v->mark==(int)mark) ||
                     (shape==(int)mark && v->mark==prev->mark))) return v->cp;
    }
    return 0;
}

static inline int wt_prepare(const char *s, int n, char *out, int cap) {
    int w = 0;
    for (int i = 0; i < n && w <= cap-8;) {
        unsigned cp;
        i += wt_next(s+i, n-i, &cp);
        cp = wt_plain(cp);
        if (cp>=0x3041 && cp<=0x30fa && i<n) {
            unsigned mark;
            int k=wt_next(s+i,n-i,&mark);
            unsigned combined=wk_voice(cp,wt_plain(mark));
            if (combined) { cp=combined; i+=k; }
        }
        /* Compose a modern L + V (+ T), or an LV followed by T. */
        if (cp>=0x1100 && cp<=0x1112 && i<n) {
            unsigned vowel;
            int k=wt_next(s+i,n-i,&vowel);
            if (vowel>=0x1161 && vowel<=0x1175) {
                cp=0xac00+((cp-0x1100)*21+vowel-0x1161)*28;
                i+=k;
            }
        }
        if (cp>=0xac00 && cp<=0xd7a3 && (cp-0xac00)%28==0 && i<n) {
            unsigned tail;
            int k=wt_next(s+i,n-i,&tail);
            if (tail>=0x11a8 && tail<=0x11c2) { cp+=tail-0x11a7; i+=k; }
        }
        for (int accents=0;accents<2 && i<n && (u8)s[i]==0xcc;accents++) {
            unsigned mark;
            int k=wt_next(s+i,n-i,&mark);
            if (mark<0x300 || mark>0x328) break;
            unsigned next=wt_compose(cp,mark-0x300);
            if (!next) break;
            cp=next;
            i+=k;
        }
        if (cp>=0x2160 && cp<=0x217f) {
            static const char *const roman[]={"I","II","III","IV","V","VI","VII","VIII",
                                              "IX","X","XI","XII","L","C","D","M"};
            for (const char *r=roman[cp&15];*r;r++) out[w++]=(char)(*r+(cp>=0x2170 ? 32 : 0));
        }
        else if (cp < 128) out[w++] = (char)cp;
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

static inline int wt_invisible(unsigned cp) {
    return (cp>=0xfe00 && cp<=0xfe0f) || (cp>=0x1f3fb && cp<=0x1f3ff) ||
           (cp>=0x200b && cp<=0x200f) || cp==0x20e3 || cp==0x2060 || cp==0xfeff;
}

static inline int wt_advance(const face_t *f, unsigned cp) {
    if (cp>=0xe31 && cp<=0xe4e && wth_mark(cp)) return 0;
    if (cp>=0x200b) {
        if (wt_invisible(cp)) return 0;
        if (wt_enclosed(cp) || wk_index(cp)!=-1 || we_kind(cp) || (cp>=0xac00 && cp<=0xd7a3) || (cp>=0x3131 && cp<=0x3163)) return f->size;
    }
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

#include "webhangul.h"
#include "webkana.h"
#include "webthai.h"
#include "webgrid.h"
#include "webenclosed.h"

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
        case 9: /* hook above */
            wt_stroke(t,x-5,y+10,x+4,y+11,p-1);
            wt_stroke(t,x+4,y+11,x+6,y+6,p-1);
            wt_stroke(t,x+6,y+6,x,y,p-1);
            break;
        case 27: /* horn */
            wt_stroke(t,x+x*2/3,y-9,x+x-1,y-3,p);
            wt_stroke(t,x+x-1,y-3,x+x-1,y+5,p);
            break;
        case 35: wt_stroke(t,x,-12,x,-12,p+4); break;
        case 53: wt_stroke(t,1,y/2,x+8,y/2,p); break;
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

/* Pronunciation keys. Stress marks sit above or below the vowel,
   length marks point inwards rather than using a punctuation colon. */
static void wt_phonetic(wt_tile *t, unsigned cp, int pen) {
#define PH(...) wt_path(t,pen,0,(const signed char[]){__VA_ARGS__,-2})
    switch (cp) {
        case 0x2c8: PH(13,74,13,53); break;
        case 0x2cc: PH(13,6,13,-14); break;
        case 0x2d0: case 0x2d1:
            PH(7,45,19,45,13,35,7,45);
            if (cp==0x2d0) PH(7,7,19,7,13,17,7,7);
            break;
        case 0x251: PH(47,48,47,4,-1,47,38,36,47,21,47,10,39,8,25,11,12,22,4,36,5,47,15); break;
        case 0x252: PH(9,48,9,4,-1,9,38,20,47,35,47,46,39,48,25,45,12,34,4,20,5,9,15); break;
        case 0x254: PH(10,42,21,48,34,47,44,40,48,27,45,13,35,5,21,4,10,10); break;
        case 0x259: PH(10,42,23,48,36,46,45,37,47,24,8,24,10,14,17,6,29,4,41,9,47,24); break;
        case 0x25b: PH(45,42,35,48,19,47,10,39,13,30,24,26,34,26,-1,24,26,12,22,8,13,16,5,33,4,46,10); break;
        case 0x25c: PH(11,42,21,48,37,47,46,39,43,30,32,26,22,26,-1,32,26,44,22,48,13,40,5,23,4,10,10); break;
        case 0x261: PH(47,48,47,0,42,-12,27,-17,12,-12,-1,47,38,36,47,21,47,10,39,8,25,11,12,22,4,36,5,47,15); break;
        case 0x26a: PH(7,46,28,46,-1,17,46,17,4,-1,7,4,28,4); break;
        case 0x279: PH(9,9,18,5,32,9,43,25,-1,43,4,43,47); break;
        case 0x283: PH(36,68,27,69,21,62,21,-9,15,-16,6,-15); break;
        case 0x28a: PH(17,47,9,47,8,23,12,11,21,4,34,4,44,11,48,23,47,47,39,47); break;
        case 0x28c: PH(7,4,27,47,29,47,49,4); break;
        case 0x292: PH(10,46,44,46,21,20,37,20,46,12,47,-2,39,-12,25,-16,10,-11); break;
    }
#undef PH
}

static void wt_symbol(wt_tile *t, unsigned cp, int p) {
    int cx = wt_units(cp)/2;
    switch (cp) {
        case 0x1f516:
            wt_stroke(t,18,64,64,64,6);
            for (int d=-1; d<=1; d+=2) {
                wt_stroke(t,41+d*23,64,41+d*23,4,6);
                wt_stroke(t,41+d*23,4,41,20,6);
            }
            break;
        case 0x1f5d0:
            wh_path(t,"2282882822",9,69,62,63,5);
            wt_stroke(t,11,21,11,68,5); wt_stroke(t,11,68,50,68,5);
            break;
        case 0x1f5b9:
            for (int i=0; i<4; i++) wt_stroke(t,10,60-16*i,i%2 ? 53 : 72,60-16*i,6);
            break;
        case 0x270e:
            wh_path(t,"080660822808 4264",10,66,61,61,6);
            break;
        case 0x21ba: case 0x21bb: {
            int d=cp==0x21bb ? 1 : -1;
            wh_path(t,"866828060220608283",41-d*31,66,d*62,62,7);
            wt_stroke(t,41+d*31,42,41+d*31,64,6);
            wt_stroke(t,41+d*31,42,41+d*10,42,6);
            break;
        }
        case 0x2303: case 0x2304:
            wh_path(t,cp==0x2303?"084088":"004880",16,50,54,28,p); break;
        case 0x2039: case 0x203a:
            wh_path(t,cp==0x2039?"800488":"008408",10,55,22,40,p); break;
        case 0x2315:
            wh_path(t,"205071735523030120 5588",9,70,69,68,p); break;
        case 0x25d0:
            wh_path(t,"206082866828060220 4048",10,71,66,66,p);
            for (int y=11;y<=64;y+=4) wt_stroke(t,y<17||y>58?22:15,y,40,y,p);
            break;
        case 0x22ee:
            for (int y=10;y<=60;y+=25) wt_stroke(t,cx,y,cx,y,p+5);
            break;
        case 0x2318: wh_path(t,"2262662622 222010011222 626070817262 262818071626 666878877666",10,70,68,65,p-1); break;
        case 0x2325: wh_path(t,"01216888 5181 0828",8,65,70,62,p); break;
        case 0x21e7: wh_path(t,"0440846468282404",10,72,66,72,p-1); break;
        case 0x23ce: wh_path(t,"808404 200428",7,57,69,46,p); break;
        case 0x232b: wh_path(t,"308088380430 4266 6246",6,61,75,51,p-1); break;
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
        case 0x2194: case 0x21d2:
            if (cp==0x2194) {
                wt_stroke(t,8,31,74,31,p);
                wt_stroke(t,8,31,27,50,p); wt_stroke(t,8,31,27,12,p);
            } else {
                wt_stroke(t,7,23,64,23,p-1); wt_stroke(t,7,39,64,39,p-1);
            }
            wt_stroke(t,74,31,54,51,p); wt_stroke(t,74,31,54,11,p);
            break;
        case 0x2197:
            wt_stroke(t,13,6,67,60,p);
            wt_stroke(t,67,60,67,28,p); wt_stroke(t,67,60,35,60,p);
            break;
        case 0x221e:
            for (int sign=-1; sign<=1; sign+=2) {
                wt_stroke(t,41,30,41+sign*15,46,p);
                wt_stroke(t,41+sign*15,46,41+sign*27,46,p);
                wt_stroke(t,41+sign*27,46,41+sign*34,36,p);
                wt_stroke(t,41+sign*34,36,41+sign*34,24,p);
                wt_stroke(t,41+sign*34,24,41+sign*27,14,p);
                wt_stroke(t,41+sign*27,14,41+sign*15,14,p);
                wt_stroke(t,41+sign*15,14,41,30,p);
            }
            break;
        case 0x221a:
            wt_stroke(t,5,25,13,29,p); wt_stroke(t,13,29,23,1,p);
            wt_stroke(t,23,1,43,69,p); wt_stroke(t,43,69,60,69,p);
            break;
        case 0x2248:
            for (int y=18;y<=38;y+=20) {
                wt_stroke(t,7,y-1,19,y+5,p); wt_stroke(t,19,y+5,45,y-5,p);
                wt_stroke(t,45,y-5,57,y+1,p);
            }
            break;
        case 0x2630:
            for (int y=8;y<=56;y+=24) wt_stroke(t,9,y,73,y,p);
            break;
        case 0x25a0: case 0x25a1: case 0x2610: case 0x2611:
            wt_stroke(t,6,4,58,4,p-2); wt_stroke(t,6,56,58,56,p-2);
            wt_stroke(t,6,4,6,56,p-2); wt_stroke(t,58,4,58,56,p-2);
            if (cp==0x25a0) for (int j=11;j<=51;j+=5) wt_stroke(t,11,j,53,j,10);
            if (cp==0x2611) {
                wt_stroke(t,16,30,28,17,p); wt_stroke(t,28,17,49,44,p);
            }
            break;
        case 0x25b2: case 0x25bc: case 0x25b6: case 0x25c0:
        case 0x25be: case 0x25b4: case 0x25b8: case 0x25c2: {
            int horiz=cp==0x25b6 || cp==0x25b8 || cp==0x25c0 || cp==0x25c2;
            int sign=cp>=0x25bc ? -1 : 1;
            int r=(cp==0x25b4 || cp==0x25b8 || cp==0x25be || cp==0x25c2) ? 15 : 24;
            for (int j=0;j<=2*r;j+=4) {
                int pos=sign*(r-j), half=j*3/5;
                if (horiz) wt_stroke(t,32+pos,30-half,32+pos,30+half,5);
                else wt_stroke(t,32-half,30+pos,32+half,30+pos,5);
            }
            break;
        }
        case 0x2715: case 0x2716:
            if (cp==0x2716) p+=5;
            wt_stroke(t,11,10,53,52,p); wt_stroke(t,11,52,53,10,p);
            break;
        case 0x2714: p+=5; /* fall through */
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
        case 0x2661: case 0x2665:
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
static const face_glyph *wt_glyph_colour(const face_t *f, unsigned cp, const u8 **pixels, const u32 **colours) {
    if (colours) *colours=0;
    if (cp>=0x200b) {
        if (wt_invisible(cp)) {
            static const face_glyph empty={0};
            *pixels=f->pixels;
            return &empty;
        }
        int kind=we_kind(cp);
        if (kind) return we_glyph(kind,f->size,pixels,colours);
    }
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
            if (((letter && letter->mark!=35 && letter->mark!=40) || mark >= 0) && (latin == 'i' || latin == 'j') && t->base-y > (f->size*55+99)/100) continue;
            for (int i = 0; i < base->w; i++) {
                int u = x+base->left+i;
                if (u >= 0 && u < width) t->mask[y*width+u] = f->pixels[base->at+j*base->w+i];
            }
        }
    } else if (cyr) wt_cyr_draw(t,cyr,low,f->bold ? 11 : 8);
    else if (cp >= 0x386 && cp <= 0x3ce) wt_greek_draw(t,greek,f->bold ? 11 : 8);
    else if ((cp>=0xac00 && cp<=0xd7a3) || (cp>=0x3131 && cp<=0x3163)) wh_draw(t,cp,f->bold);
    else if (cp>=0xe01 && cp<=0xe5b) wth_draw(t,cp,f->bold);
    else if (wk_index(cp)!=-1) wk_draw(t,cp,f->bold);
    else if (cp>=0x250 && cp<=0x2d1) wt_phonetic(t,cp,f->bold ? 10 : 7);
    else if (wt_enclosed(cp)) wt_draw_enclosed(t,f,cp);
    else if (wt_script_char(cp) || wt_fraction(cp) || cp==0x2044) wt_draw_math(t,f,cp);
    else if (wt_cell(cp)) wt_draw_cell(t,cp);
    else wt_symbol(t,cp,f->bold ? 10 : 8);
    if (letter || mark >= 0) {
        int high = (latin >= 'A' && latin <= 'Z') || latin == 'l' || latin == 'h' ||
                   latin == 'd' || latin == 't' || greek == 0x3a9 || (cyr && !low);
        int cx=advance*50/f->size, my=high ? 78 : 58, pen=f->bold ? 9 : 7;
        int shape=wt_vowel_shape(cp);
        if (shape>=0) {
            wt_mark(t,cx,my,shape,pen);
            if (shape!=27 && letter && letter->mark!=35) {
                cx+=high ? 16 : 9;
                my+=high ? 3 : 13;
            }
        }
        wt_mark(t,cx,my,letter ? letter->mark : mark,pen);
    }
    return &t->g;
}

static inline const face_glyph *wt_glyph(const face_t *f, unsigned cp, const u8 **pixels) {
    return wt_glyph_colour(f,cp,pixels,0);
}
