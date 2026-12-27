#pragma once
/* Small original colour pictographs for page text. The 64-unit drawings
   are sampled at the requested size. Keep only eight recently used tiles. */
enum {
    WE_GRIN=1, WE_JOY, WE_WINK, WE_SMILE, WE_LOVE, WE_COOL, WE_FLAT,
    WE_LAUGH, WE_SAD, WE_CRY, WE_SOB, WE_WOW, WE_ANGRY, WE_TONGUE,
    WE_HEART, WE_BLUE, WE_PURPLE, WE_GREEN, WE_YELLOW, WE_ORANGE, WE_BLACK,
    WE_WHITE, WE_PINK, WE_BROWN, WE_FIRE, WE_ROCKET, WE_SPARK, WE_STAR,
    WE_BOLT, WE_COFFEE, WE_SUN, WE_MOON, WE_GLOBE, WE_CHECK, WE_CROSS,
    WE_WARN, WE_LAMP, WE_LOCK, WE_SEARCH, WE_MAIL, WE_GIFT, WE_PARTY,
    WE_THUMB, WE_DOWN, WE_EYES, WE_CAMERA, WE_PC, WE_MUSIC, WE_BOOK,
    WE_RED_DOT, WE_BLUE_DOT, WE_GREEN_DOT, WE_ORANGE_DOT, WE_YELLOW_DOT,
    WE_PURPLE_DOT, WE_BROWN_DOT, WE_BLACK_DOT, WE_WHITE_DOT, WE_COUNT
};

static inline int we_kind(unsigned cp) {
    if (cp < 0x2300 || cp > 0x1faff) return 0;
    switch (cp) {
        case 0x1f600: case 0x1f603: case 0x1f604: case 0x1f601: return WE_GRIN;
        case 0x1f602: case 0x1f923: return WE_JOY;
        case 0x1f609: return WE_WINK;
        case 0x1f60a: case 0x1f642: case 0x263a: return WE_SMILE;
        case 0x1f60d: case 0x1f970: return WE_LOVE;
        case 0x1f60e: return WE_COOL;
        case 0x1f610: case 0x1f611: return WE_FLAT;
        case 0x1f606: return WE_LAUGH;
        case 0x1f641: case 0x1f614: case 0x1f61e: case 0x2639: return WE_SAD;
        case 0x1f622: return WE_CRY;
        case 0x1f62d: return WE_SOB;
        case 0x1f62e: case 0x1f632: case 0x1f62f: return WE_WOW;
        case 0x1f620: case 0x1f621: return WE_ANGRY;
        case 0x1f61b: case 0x1f61c: case 0x1f61d: return WE_TONGUE;
        case 0x2764: return WE_HEART;
        case 0x1f499: return WE_BLUE;
        case 0x1f49c: return WE_PURPLE;
        case 0x1f49a: return WE_GREEN;
        case 0x1f49b: return WE_YELLOW;
        case 0x1f9e1: return WE_ORANGE;
        case 0x1f5a4: return WE_BLACK;
        case 0x1f90d: return WE_WHITE;
        case 0x1fa77: case 0x1f497: case 0x1f496: case 0x1f493: return WE_PINK;
        case 0x1f90e: return WE_BROWN;
        case 0x1f525: return WE_FIRE;
        case 0x1f680: return WE_ROCKET;
        case 0x2728: case 0x1f4ab: return WE_SPARK;
        case 0x2b50: case 0x1f31f: return WE_STAR;
        case 0x26a1: return WE_BOLT;
        case 0x2615: return WE_COFFEE;
        case 0x2600: case 0x1f31e: return WE_SUN;
        case 0x1f319: return WE_MOON;
        case 0x1f30d: case 0x1f30e: case 0x1f30f: case 0x1f310: return WE_GLOBE;
        case 0x2705: return WE_CHECK;
        case 0x274c: case 0x274e: return WE_CROSS;
        case 0x26a0: return WE_WARN;
        case 0x1f4a1: return WE_LAMP;
        case 0x1f512: return WE_LOCK;
        case 0x1f50d: case 0x1f50e: return WE_SEARCH;
        case 0x2709: case 0x1f4e7: return WE_MAIL;
        case 0x1f381: return WE_GIFT;
        case 0x1f389: return WE_PARTY;
        case 0x1f44d: return WE_THUMB;
        case 0x1f44e: return WE_DOWN;
        case 0x1f440: return WE_EYES;
        case 0x1f4f7: case 0x1f4f8: return WE_CAMERA;
        case 0x1f4bb: return WE_PC;
        case 0x1f3b5: case 0x1f3b6: return WE_MUSIC;
        case 0x1f4d6: return WE_BOOK;
        case 0x1f534: return WE_RED_DOT;
        case 0x1f535: return WE_BLUE_DOT;
        case 0x1f7e2: return WE_GREEN_DOT;
        case 0x1f7e0: return WE_ORANGE_DOT;
        case 0x1f7e1: return WE_YELLOW_DOT;
        case 0x1f7e3: return WE_PURPLE_DOT;
        case 0x1f7e4: return WE_BROWN_DOT;
        case 0x26ab: return WE_BLACK_DOT;
        case 0x26aa: return WE_WHITE_DOT;
    }
    return 0;
}

static inline int we_abs(int x) { return x < 0 ? -x : x; }
static inline int we_sq(int x) { return x*x; }
static inline int we_disk(int x, int y, int r) { return x*x+y*y <= r*r; }

static u32 we_sample(int kind, int x, int y) {
    int a=x-32, b=y-32, dx=we_abs(a), dy=we_abs(b), d=a*a+b*b;
    const u32 ink=0x432234, gold=0xffb223, light=0xffdf49, red=0xf43a50;
    const u32 paper=0xffffff, blue=0x288cee, sky=0x50ceff, dark=0x364968;
    if (kind<=WE_TONGUE) {
        int eye=dx-11;
        if (kind==WE_JOY && we_disk(dx-25,b-5,6)) return sky;
        if (d>900) return 0;
        if (kind==WE_COOL && ((dy<12 && b<0 && dx>3 && dx<25) || (dy>7 && dy<12 && b<0))) return 0x23233e;
        if (kind==WE_LOVE) {
            if (we_disk(we_abs(eye)-4,b+10,5) || (b>=-10 && b+we_abs(eye)<1)) return red;
        } else if (kind==WE_LAUGH || kind==WE_JOY || (kind==WE_WINK && a>0)) {
            if (we_abs(eye)<=7 && we_abs(b+10-we_abs(eye)/2)<=2) return ink;
        } else if (eye*eye*2+we_sq(b+7)<26) return ink;
        if (kind==WE_ANGRY && dx>4 && dx<20 && we_abs(b+8+dx/2)<3) return ink;
        if ((kind==WE_SOB || (kind==WE_CRY && a>0)) && we_abs(eye)<4 && b>=0 && b<24) return sky;
        if (kind==WE_GRIN || kind==WE_JOY || kind==WE_LAUGH || kind==WE_TONGUE) {
            if (b>=5 && we_disk(dx,b-2,18)) return b<10 ? paper : b<15 ? ink : 0xf16973;
            if (kind==WE_TONGUE && b>=11 && we_disk(dx,b-14,9)) return 0xff6478;
        } else if (kind==WE_WOW || kind==WE_SOB) {
            if (we_disk(dx,b-12,8)) return ink;
        } else {
            int curve=kind==WE_FLAT ? 11 : kind>=WE_SAD && kind!=WE_TONGUE ? 7+dx*dx/26 : 14-dx*dx/26;
            if (dx<=14 && we_abs(b-curve)<=2) return ink;
        }
        if (kind==WE_ANGRY) return b<0 ? 0xf96242 : 0xff9242;
        return d>780 ? 0xf59918 : b>13 ? gold : light;
    }
    if (kind<=WE_BROWN) {
        static const u32 hue[]={0xfa304a,0x2787ff,0x974bed,0x3dc764,0xffc713,0xff7c1b,0x29283a,0xf2effc,0xff6aab,0x975032};
        if (we_disk(dx-13,y-22,16) || (y>=22 && dx*9+y*8<476)) {
            if (we_disk(x-15,y-15,4)) return 0xffd4cd;
            u32 c=hue[kind-WE_HEART];
            return y<40 ? c : ((c&0xfcfcfc)>>2)*3;
        }
        return 0;
    }
    if (kind>=WE_RED_DOT) {
        static const u32 hue[]={0xf43647,0x2688ff,0x33c35c,0xff8118,0xffca00,0x9656df,0x9f6946,0x272633,0xf2f2ff};
        return d<=810 ? hue[kind-WE_RED_DOT] : 0;
    }
    switch (kind) {
        case WE_ROCKET: {
            int u=x-y, v=we_abs(x+y-64);
            if (u < -18 && u > -50 && v<13 && v*2<u+50) return v<6 ? light : 0xff6b18;
            if (u>=-20 && u<52 && v<16 && v*2<52-u) {
                if (we_disk(x-38,y-26,7)) return we_disk(x-38,y-26,5)?sky:dark;
                return u>30 || u< -14 ? red : x+y<64 ? 0xe2efff : 0x9ab2d8;
            }
            return u>=-26 && u<4 && v<28 && v+u<6 ? red : 0;
        }
        case WE_FIRE: {
            int flame=we_disk(a,y-39,21) || (y>=2 && y<40 && we_abs(x-40+y/4)<(y+2)/2)
                      || (y>=14 && y<38 && x>=12 && x<y);
            if (!flame) return 0;
            return we_disk(a,y-48,11) || (y>29 && y<50 && dx*2<y-27) ? light : y>25 ? 0xff7c16 : 0xf34424;
        }
        case WE_SPARK:
            if ((we_abs(x-24)+3)*(we_abs(y-33)+2)<98 || (we_abs(x-50)+2)*(we_abs(y-12)+2)<28 ||
                (we_abs(x-49)+2)*(we_abs(y-50)+2)<32) return gold;
            break;
        case WE_STAR:
            if ((dx*3<y+1 && y<45) || (y>=22 && dx+y<=53) ||
                (y>=30 && y<=58 && dx*5<=y+37 && 2*dx>=3*(y-46))) return y<40?light:gold;
            break;
        case WE_BOLT:
            if (y>=3 && y<=61 && (y<32 ? x+y>=37 && x+y/3<=47 : x+y<=91 && x+y/3>=38)) return gold;
            break;
        case WE_COFFEE:
            if (y>=22 && y<55 && we_abs(x-27)<20-(y-22)/6) return y<30 ? 0x75402e : 0xb1c6e0;
            if (we_disk(x-46,y-35,12) && !we_disk(x-46,y-35,6)) return dark;
            if (y>55 && y<60 && dx<27) return dark;
            if (y>=3 && y<18 && x>=12 && x<42 && (x+y/4)%10<4) return 0x94a6bc;
            break;
        case WE_SUN: return d<350 ? light : d<920 && (dx<3 || dy<3 || we_abs(dx-dy)<4) ? gold : 0;
        case WE_MOON: return d<841 && !we_disk(a-11,b+10,24) ? gold : 0;
        case WE_GLOBE:
            if (d>841) break;
            if (we_disk(a+11,b+10,12) || we_disk(a+7,b+3,10) || we_disk(a+5,b-11,8) ||
                we_disk(a-22,b+7,11) || we_disk(a-14,b-13,8)) return 0x63d179;
            return blue;
        case WE_CHECK:
            if (dx>27 || dy>27 || we_sq(dx>20?dx-20:0)+we_sq(dy>20?dy-20:0)>49) break;
            if ((x<28 && x>=10 && we_abs(x-y+18)<6) || (x>=22 && x<55 && we_abs(x+y-68)<6)) return paper;
            return 0x19b45c;
        case WE_CROSS: return dx<24 && dy<24 && we_abs(dx-dy)<8 ? red : 0;
        case WE_WARN:
            if (y<5 || y>57 || dx*18>(y-4)*10) break;
            return (dx<3 && y>=22 && y<40) || we_disk(dx,y-48,4) ? ink : 0xffc62c;
        case WE_LAMP:
            if (we_disk(dx,y-23,20) || (dx<10 && y>=24 && y<=46)) return dx<3 && y>27 ? gold : light;
            if (dx<10 && y>=47 && y<60) return y%5 ? dark : 0x95a4bd;
            break;
        case WE_LOCK:
            if (dx<23 && y>=25 && y<=57) return we_disk(dx,y-38,5) || (dx<3 && y>=39 && y<49) ? ink : gold;
            if (y<=26 && ((y<18 && we_disk(dx,y-18,15) && !we_disk(dx,y-18,9)) || (y>=18 && dx>=9 && dx<15))) return dark;
            break;
        case WE_SEARCH:
            if (we_disk(x-25,y-25,21)) return we_disk(x-25,y-25,15) ? 0xb0edff : dark;
            if (x>=34 && x<61 && y>=35 && y<61 && we_abs(x-y)<7) return dark;
            break;
        case WE_MAIL:
            if (dx<29 && dy<21) return dx>25 || dy>17 || we_abs(3*dx+4*y-148)<11 ? blue : 0xe4f3ff;
            break;
        case WE_GIFT:
            if (y>=19 && y<=58 && dx<(y<30?28:24)) return dx<5 || y<26 ? red : light;
            if (y<=20 && we_disk(dx-10,y-13,10) && !we_disk(dx-10,y-13,5)) return red;
            break;
        case WE_PARTY:
            if (x>4 && y<60 && x+y>=37 && x+y<87 && x*3<y*2+35 && y*3>x*2+32 && y>x+4)
                return ((x-y+72)/10)%2 ? light : red;
            if (we_disk(x-23,y-10,5) || we_disk(x-54,y-34,4)) return red;
            if (we_abs(x+y-56)<3 && x>31 && x<54) return blue;
            if (we_disk(x-44,y-24,4) || we_disk(x-8,y-23,4)) return gold;
            break;
        case WE_THUMB: case WE_DOWN:
            if (kind==WE_DOWN) y=63-y;
            if (x>3 && x<16 && y>25 && y<57) return gold;
            if (y>=23 && y<56 && x>=18 && x<60-(y-23)/5) return x>=44 && (y-23)%8==7 ? gold : light;
            if (x>=22 && x<42 && y>=4 && y<=28 && x+y/2>35 && x+y/4<44) return light;
            break;
        case WE_EYES:
            if (we_sq(dx-15)*3+b*b<519) {
                int ex=x<32?12:42;
                if (we_disk(x-ex,b+4,3)) return paper;
                return we_sq(x-ex)*2+b*b<=137 ? ink : we_sq(dx-15)*3+b*b<409 ? paper : 0x9aacc4;
            }
            break;
        case WE_CAMERA:
            if (dx<28 && ((y>=16 && y<55) || (dx<13 && y>=10 && y<=16))) {
                if (we_disk(dx,y-35,16)) return we_disk(dx,y-35,11)?blue:paper;
                return x>=48 && y<25 ? gold : dark;
            }
            break;
        case WE_PC:
            if (dx<26 && b>=-24 && b<=16) return dx<22 && b>=-20 && b<12 ? sky : dark;
            if (y>=50 && y<57 && dx<=30) return 0x98aac4;
            break;
        case WE_MUSIC:
            if (we_disk(x-14,y-51,9) || we_disk(x-45,y-43,9) ||
                (x>=17 && x<=54 && y+x/4>=17 && (y+x/4<27 || (x<=23 && y<52) || (x>=48 && y<44)))) return 0x8065ef;
            break;
        case WE_BOOK:
            if (dx<29 && y>=13-dx/5 && y<57-dx/5)
                return y>51-dx/5 || dx>=25 || dx<2 ? blue : y%9<2 && dx<20 ? 0x96afcb : 0xe0efff;
            break;
    }
    return 0;
}

static const face_glyph *we_glyph(int kind,int size,const u8 **mask,const u32 **colours) {
    enum { SIDE=64 };
    typedef struct { int kind,size; face_glyph g; u8 a[SIDE*SIDE]; u32 rgb[SIDE*SIDE]; } tile;
    static tile cache[8];
    static unsigned next;
    tile *t=0;
    for (int i=0;i<8;i++) if (cache[i].kind==kind && cache[i].size==size) { t=cache+i; break; }
    if (!t) {
        t=&cache[next++%8];
        t->kind=kind; t->size=size;
        int n=size>SIDE?SIDE:size;
        t->g=(face_glyph){n,n,0,(size*4)/5,size,0};
        for (int j=0;j<n;j++) for (int i=0;i<n;i++) {
            unsigned r=0,g=0,b=0,hit=0;
            for (int y=1;y<6;y+=2) for (int x=1;x<6;x+=2) {
                u32 c=we_sample(kind,(6*i+x)*64/(6*n),(6*j+y)*64/(6*n));
                if (c) { r+=c>>16; g+=(c>>8)&255; b+=c&255; hit++; }
            }
            t->a[j*n+i]=(u8)((hit*255+4)/9);
            t->rgb[j*n+i]=hit ? ((r/hit)<<16)|((g/hit)<<8)|(b/hit) : 0;
        }
    }
    *mask=t->a;
    if (colours) *colours=t->rgb;
    return &t->g;
}
