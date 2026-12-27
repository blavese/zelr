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
    WE_THINK, WE_SWEAT, WE_BLUSH, WE_KISS, WE_STARS, WE_SLEEP, WE_PLEAD,
    WE_HALO, WE_MASK, WE_GRIMACE, WE_CAT, WE_DOG, WE_BEAR, WE_PANDA,
    WE_FLOWER, WE_LEAF, WE_TREE, WE_WATER, WE_RAINBOW, WE_CLOUD, WE_SNOW,
    WE_RAIN, WE_PIZZA, WE_BURGER, WE_FRUIT, WE_BALL, WE_TROPHY, WE_MEDAL,
    WE_PHONE, WE_GAME, WE_BELL, WE_PIN, WE_CAL, WE_CLOCK, WE_FOLDER,
    WE_GRAPH, WE_KEY, WE_HOUSE, WE_CAR, WE_BADGE, WE_PLAY, WE_PAUSE,
    WE_STOP, WE_FORWARD, WE_BACK, WE_INFO, WE_QUESTION, WE_SHOUT,
    WE_FROG, WE_RABBIT, WE_BEE, WE_FISH, WE_BUTTERFLY, WE_PAWS,
    WE_CHERRY, WE_BERRY, WE_DONUT, WE_CAKE, WE_CONE, WE_PEACH,
    WE_HEADSET, WE_MIC, WE_PLANE, WE_TENT, WE_GEM, WE_BALLOON,
    WE_PICTURE, WE_CHAT, WE_BAG, WE_BATTERY, WE_VIDEO, WE_WIFI,
    WE_RED_DOT, WE_BLUE_DOT, WE_GREEN_DOT, WE_ORANGE_DOT, WE_YELLOW_DOT,
    WE_PURPLE_DOT, WE_BROWN_DOT, WE_BLACK_DOT, WE_WHITE_DOT, WE_COUNT
};

static inline int we_kind(unsigned cp) {
    if (cp < 0x2139 || cp > 0x1faff) return 0;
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
        case 0x1f914: case 0x1f928: return WE_THINK;
        case 0x1f605: case 0x1f613: case 0x1f630: return WE_SWEAT;
        case 0x1f60c: case 0x1f917: case 0x1f633: return WE_BLUSH;
        case 0x1f618: case 0x1f617: case 0x1f619: case 0x1f61a: return WE_KISS;
        case 0x1f929: return WE_STARS;
        case 0x1f634: case 0x1f62a: return WE_SLEEP;
        case 0x1f97a: case 0x1f979: return WE_PLEAD;
        case 0x1f607: return WE_HALO;
        case 0x1f637: return WE_MASK;
        case 0x1f62c: return WE_GRIMACE;
        case 0x1f431: case 0x1f408: case 0x1f63a: case 0x1f638: return WE_CAT;
        case 0x1f436: case 0x1f415: return WE_DOG;
        case 0x1f43b: return WE_BEAR;
        case 0x1f43c: return WE_PANDA;
        case 0x1f338: case 0x1f33a: case 0x1f33c: return WE_FLOWER;
        case 0x1f331: case 0x1f33f: case 0x1f343: return WE_LEAF;
        case 0x1f332: case 0x1f384: return WE_TREE;
        case 0x1f4a7: return WE_WATER;
        case 0x1f308: return WE_RAINBOW;
        case 0x2601: case 0x1f32b: return WE_CLOUD;
        case 0x2744: return WE_SNOW;
        case 0x1f327: case 0x1f326: case 0x26c8: return WE_RAIN;
        case 0x1f355: return WE_PIZZA;
        case 0x1f354: return WE_BURGER;
        case 0x1f34e: case 0x1f34f: return WE_FRUIT;
        case 0x26bd: return WE_BALL;
        case 0x1f3c6: return WE_TROPHY;
        case 0x1f3c5: case 0x1f947: case 0x1f396: return WE_MEDAL;
        case 0x1f4f1: case 0x1f4f2: return WE_PHONE;
        case 0x1f3ae: return WE_GAME;
        case 0x1f514: return WE_BELL;
        case 0x1f4cd: case 0x1f4cc: return WE_PIN;
        case 0x1f4c5: case 0x1f4c6: case 0x1f5d3: return WE_CAL;
        case 0x23f0: case 0x23f1: case 0x1f550: return WE_CLOCK;
        case 0x1f4c1: case 0x1f4c2: return WE_FOLDER;
        case 0x1f4ca: case 0x1f4c8: return WE_GRAPH;
        case 0x1f511: case 0x1f5dd: return WE_KEY;
        case 0x1f3e0: case 0x1f3e1: return WE_HOUSE;
        case 0x1f697: case 0x1f699: return WE_CAR;
        case 0x1f6e1: return WE_BADGE;
        case 0x23ef: return WE_PLAY;
        case 0x23f8: return WE_PAUSE;
        case 0x23f9: return WE_STOP;
        case 0x23e9: case 0x23ed: return WE_FORWARD;
        case 0x23ea: case 0x23ee: return WE_BACK;
        case 0x2139: return WE_INFO;
        case 0x2753: case 0x2754: return WE_QUESTION;
        case 0x2757: case 0x2755: return WE_SHOUT;
        case 0x1f438: return WE_FROG;
        case 0x1f430: case 0x1f407: return WE_RABBIT;
        case 0x1f41d: return WE_BEE;
        case 0x1f41f: case 0x1f420: return WE_FISH;
        case 0x1f98b: return WE_BUTTERFLY;
        case 0x1f43e: return WE_PAWS;
        case 0x1f352: return WE_CHERRY;
        case 0x1f353: return WE_BERRY;
        case 0x1f369: return WE_DONUT;
        case 0x1f382: case 0x1f370: return WE_CAKE;
        case 0x1f366: case 0x1f368: return WE_CONE;
        case 0x1f351: return WE_PEACH;
        case 0x1f3a7: return WE_HEADSET;
        case 0x1f3a4: case 0x1f399: return WE_MIC;
        case 0x2708: case 0x1f6e9: case 0x1f6eb: case 0x1f6ec: return WE_PLANE;
        case 0x26fa: case 0x1f3d5: return WE_TENT;
        case 0x1f48e: return WE_GEM;
        case 0x1f388: return WE_BALLOON;
        case 0x1f5bc: return WE_PICTURE;
        case 0x1f4ac: case 0x1f5e8: case 0x1f5ef: return WE_CHAT;
        case 0x1f6cd: case 0x1f45c: return WE_BAG;
        case 0x1f50b: return WE_BATTERY;
        case 0x1f4f9: case 0x1f3a5: return WE_VIDEO;
        case 0x1f4f6: case 0x1f6dc: return WE_WIFI;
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
    if (kind>=WE_THINK && kind<=WE_GRIMACE) {
        int eye=we_abs(dx-11);
        if (kind==WE_HALO && we_abs(we_sq(a)+we_sq((y-9)*3)-445)<210) return sky;
        if (kind==WE_SWEAT && (we_disk(x-53,y-20,8) || (y>1 && y<21 && we_abs(x-53)*2<y))) return sky;
        if (kind==WE_THINK && (we_disk(x-23,y-51,11) || we_disk(x-33,y-47,6) ||
            (x>=13 && x<34 && y>=41 && y<=53) || we_disk(x-14,y-39,5))) return gold;
        if (kind==WE_KISS && (we_disk(we_abs(x-48)-5,y-39,6) || (y>=39 && we_abs(x-48)+y<51))) return red;
        if (d>900) return 0;
        if (kind==WE_MASK && b>=2 && b<21 && dx<20) return b%6==0?0x90bbdb:paper;
        if (kind==WE_GRIMACE && b>5 && b<19 && dx<19) return (dx%8==4 || b==12)?0xba9381:paper;
        if ((kind==WE_BLUSH || kind==WE_PLEAD) && we_disk(dx-18,b-4,6)) return 0xff8a69;
        if (kind==WE_PLEAD && we_disk(eye,b+6,9))
            return we_disk(dx-9,b+9,3) || we_disk(dx-14,b+3,2)?paper:ink;
        if (kind==WE_STARS && eye<10 && we_abs(b+7)<11 && (eye<=2 || we_abs(b+7)<=2 ||
            we_abs(eye-we_abs(b+7))<=1)) return red;
        if (kind==WE_THINK && eye<7 && we_abs(b+17+a/6)<2) return ink;
        if (kind==WE_SLEEP || kind==WE_BLUSH || (kind==WE_KISS && a>0)) {
            if (eye<=7 && we_abs(b+5+eye/2)<2) return ink;
        } else if (eye*eye*2+we_sq(b+7)<26) return ink;
        if (kind==WE_SLEEP || kind==WE_KISS) {
            if (we_disk(dx,b-10,5)) return ink;
        } else if (kind==WE_STARS || kind==WE_SWEAT) {
            if (b>=6 && we_disk(dx,b-3,17)) return b<10?paper:ink;
        } else if (kind==WE_THINK || kind==WE_PLEAD) {
            if (dx<=8 && we_abs(b-9-dx/3)<2) return ink;
        } else if (dx<=13 && we_abs(b-14+dx*dx/26)<2) return ink;
        return d>775?0xf69917:b>16?gold:light;
    }
    if (kind>=WE_CAT && kind<=WE_PANDA) {
        int cat=kind==WE_CAT, dog=kind==WE_DOG, panda=kind==WE_PANDA;
        u32 fur=cat?0xf6a03d:dog?0xe6b581:panda?0xe7ecf1:0xb37240;
        if (cat && y<25 && y>2 && dx<27 && dx+y>28) return dx+y<36?fur:0xf28469;
        if (dog && we_sq(dx-23)*3+we_sq(y-25)<285) return 0x844c36;
        if (we_sq(a)*3+we_sq(y-35)*4<2310) {
            if (we_disk(a,y-38,4)) return cat?0xf26370:ink;
            if (we_disk(dx-4,y-43,4) && y>43 && !we_disk(dx-4,y-42,3)) return ink;
            if (we_sq(dx-11)*2+we_sq(y-29)<=22) return panda?paper:ink;
            if (panda && we_disk(dx-12,y-29,8)) return ink;
            if (cat && dx>13 && (we_abs(y-39)<=1 || we_abs(y-39-dx/4)<=1)) return ink;
            if (we_disk(a,y-42,11)) return panda?paper:0xffe2b3;
            return fur;
        }
        if (!cat && we_disk(dx-18,y-16,11)) return panda?ink:fur;
        return 0;
    }
    if (kind>=WE_RED_DOT) {
        static const u32 hue[]={0xf43647,0x2688ff,0x33c35c,0xff8118,0xffca00,0x9656df,0x9f6946,0x272633,0xf2f2ff};
        return d<=810 ? hue[kind-WE_RED_DOT] : 0;
    }
    switch (kind) {
        case WE_FROG:
            if (we_disk(dx-16,y-20,11)) {
                if (we_disk(dx-14,y-18,2)) return paper;
                if (we_disk(dx-16,y-21,5)) return ink;
                return paper;
            }
            if (we_disk(dx-16,y-20,15)) return 0x56c355;
            if (a*a+2*we_sq(y-38)<870) {
                if (dx<15 && we_abs(y-46+dx*dx/34)<2) return ink;
                if (we_disk(dx-20,y-38,4)) return 0xff9a98;
                return y>48?0xb8ed72:0x74d94f;
            }
            break;
        case WE_RABBIT:
            if (a*a+2*we_sq(y-41)<700) {
                if (we_disk(dx-10,y-38,3)) return ink;
                if (y>=42 && y<48 && dx<48-y) return 0xf37682;
                if (y>35 && we_disk(dx-17,y-46,4)) return 0xffb4ca;
                return y>55?0xb4c2db:0xe5edfa;
            }
            if (4*we_sq(dx-13)+we_sq(y-21)<350)
                return 7*we_sq(dx-13)+we_sq(y-22)<182?0xff94b7:0xd1dbef;
            break;
        case WE_BEE:
            if (we_disk(dx-10,y-17,12)) return 0x92dff9;
            if (a*a+2*we_sq(y-39)<634) {
                if (we_disk(x-48,y-36,3)) return ink;
                return (x>16 && x<24) || (x>30 && x<38)?ink:light;
            }
            if (x<12 && x>=2 && we_abs(y-39)<x/2) return ink;
            break;
        case WE_FISH:
            if (a*a+2*b*b<538) {
                if (we_disk(x-45,y-28,5)) return we_disk(x-46,y-28,3)?ink:paper;
                if (we_sq(x-28)+b*b<80) return 0xffaa28;
                return x<22?0xf46e36:x<28?paper:0xff8932;
            }
            if ((x>2 && x<=15 && dy<18-x) || (dx<10 && dy<23-dx/2)) return 0xff632e;
            break;
        case WE_BUTTERFLY:
            if (dx<3 && y>16 && y<51) return dark;
            if (y>7 && y<=22 && we_abs(dx*2+y-23)<3) return ink;
            if (dx>=3 && (we_disk(dx-17,y-22,13) || we_disk(dx-13,y-43,11))) {
                if (we_disk(dx-17,y-21,9)) return sky;
                if (we_disk(dx-13,y-43,6)) return 0x887afa;
                if (we_disk(dx-15,y-19,12)) return blue;
                return 0x483497;
            }
            break;
        case WE_PAWS:
            if (we_disk(dx-9,y-45,12) || we_disk(a,y-38,12) ||
                we_disk(dx-8,y-14,7) || we_disk(dx-23,y-25,6)) return 0x8a533c;
            break;
        case WE_CHERRY:
            if (we_disk(dx-16,y-43,14)) return we_disk(dx-13,y-37,4)?0xff98a4:y<47?red:0xc32852;
            if (y>=8 && y<37 && we_abs(dx*2-y+8)<5) return 0x398548;
            if (we_sq(x-45)+4*we_sq(y-14)<150) return 0x67bf46;
            break;
        case WE_BERRY:
            if (y>4 && y<23 && (dx<4 || (dx<=16 && we_abs(2*y-37+dx)<7))) return 0x329b4a;
            if (we_disk(a,y-31,22) || (y>=34 && dx*5<(60-y)*4)) {
                if (y>20 && (y%10)<4 && (x+(y/10%2)*5)%10<3) return 0xffeb96;
                return x>42?0xd52346:0xff4f62;
            }
            break;
        case WE_PEACH:
            if (we_disk(dx-10,y-34,19) || we_disk(a,y-43,16)) {
                if (y>24 && dx<2 && y<45) return 0xf77859;
                return x<33?0xff9f6f:0xff845f;
            }
            if (we_sq(x-43)+4*we_sq(y-11)<136) return 0x55bd43;
            break;
        case WE_DONUT:
            if (d<75 || d>816) break;
            if (d<124 || d>690) return 0xc37534;
            if ((x+2*y)%17<4 && (2*x+y)%11<6) return y<35?light:paper;
            return y>45?0xdb437e:0xff75a8;
        case WE_CAKE:
            if (dx<=24 && y>=26 && y<=55) {
                if (y<32 || (y<39 && dx%12<6)) return 0xff8cbc;
                return y<43 || y>=48?0xffda98:0xd33d68;
            }
            if (dx<19 && dx%14<3) {
                if (y>=15 && y<=25) return blue;
                if (y>=6 && y<14) return 0xff922b;
            }
            if (dx<=29 && y>55 && y<60) return 0x749ebe;
            break;
        case WE_CONE:
            if (we_disk(a,y-20,16) || we_disk(dx-12,y-28,8))
                return y<23?0xff90bf:0xf25c8a;
            if (y>=28 && dx*2<=60-y) return (x+y)%9<2?0xbc7431:0xffbe6c;
            break;
        case WE_HEADSET:
            if (we_sq(dx-21)*3+we_sq(y-42)<185) return dx<21?dark:blue;
            if (b<=8 && d<790 && d>466) return y<13?dark:0x587aa7;
            break;
        case WE_MIC:
            if (dx<=10 && (we_disk(a,y-14,10)||we_disk(a,y-29,10)||(y>=14 && y<=29)))
                return y%7<2 && dx>4?dark:0x7487a9;
            if ((y>=26 && we_disk(a,y-27,19) && !we_disk(a,y-27,15)) ||
                (dx<3 && y>=44 && y<58) || (dx<=13 && y>=56 && y<=59)) return dark;
            break;
        case WE_PLANE:
            if (dx<5 && y>=4 && y<=56) return y<12?blue:0xbcd8f2;
            if (dx<=28 && y>=17+dx/2 && y<32+dx/4) return dx>23?blue:0x739ed0;
            if (dx<=13 && y>=44+dx/2 && y<58) return blue;
            break;
        case WE_TENT:
            if (y>=7 && y<=54 && dx*5<3*(y-6)) return dx*4<y-20?dark:x<32?gold:0xff7426;
            if (dx<=30 && y>54 && y<59) return 0x499235;
            break;
        case WE_GEM:
            if (y>=9 && y<=56 && dx<=28 && dx<y+9 && dx*6<(57-y)*5) {
                if (y<=23) return dx<y-8?paper:sky;
                return dx*3<57-y?sky:dx<17?blue:0x2058ca;
            }
            break;
        case WE_BALLOON:
            if (4*a*a+3*we_sq(y-24)<1490) return we_disk(a+8,y-16,5)?0xffafb6:x<38?red:0xcc1c46;
            if (dx<=4 && y>=44 && y<=51) return 0xb42a44;
            if (dx<2 && y>=51 && y<=61) return dark;
            break;
        case WE_PICTURE:
            if (dx<=28 && dy<=23) {
                if (dx>=24 || dy>=19) return dark;
                if (we_disk(a-11,b+10,6)) return light;
                if (b>we_abs(a+9)-7) return 0x2e975b;
                return b>we_abs(a-11)-1?0x78c251:sky;
            }
            break;
        case WE_CHAT:
            if (a*a+2*we_sq(y-29)<830 || (x>12 && x<32 && y>=37 && y<70-x)) {
                if (we_disk(a,y-29,3) || we_disk(dx-13,y-29,3)) return paper;
                return blue;
            }
            break;
        case WE_BAG:
            if (y>18 && y<58 && dx<=19+y/10) {
                if (we_disk(dx-10,y-26,3)) return gold;
                return dx>16?0xbf4379:0xf474a6;
            }
            if (we_disk(a,y-18,13) && !we_disk(a,y-18,8)) return dark;
            break;
        case WE_BATTERY:
            if (dx<=7 && y>2 && y<10) return dark;
            if (dx<=15 && y>=10 && y<60) {
                if (dx>11 || y>55 || y<14) return dark;
                return y>=25?0x2cb965:paper;
            }
            break;
        case WE_VIDEO:
            if (x>3 && x<=41 && dy<=17) return x<15 && y<26?red:dark;
            if (x>=45 && x<=60 && dy<x-38) return 0x729ac7;
            break;
        case WE_WIFI:
            if (b>0 && we_disk(a,y-49,6)) return blue;
            if (y>6 && y<45 && dx<54-y) {
                int r=a*a+we_sq(y-49);
                if ((r>=1180 && r<1710) || (r>=550 && r<875) || (r>=145 && r<321)) return blue;
            }
            break;
        case WE_FLOWER:
            if (d<75) return light;
            if (we_disk(a,y-16,12) || we_disk(dx-17,y-27,12) || we_disk(dx-11,y-45,12))
                return d<350?0xf55c8b:0xff9ec9;
            break;
        case WE_LEAF:
            if (dx<3 && y>=26 && y<59) return 0x268b45;
            if (y>=6 && y<36 && dx>0 && dx<=27 && we_abs(y+dx-(a<0?40:32))<11 && we_disk(dx-14,y-(a<0?26:18),17))
                return a<0?0x44b652:0x83ce39;
            break;
        case WE_TREE:
            if (dx<6 && y>=50 && y<62) return 0x9b6030;
            if (y>=4 && y<54 && dx*2<y)
                return y<27?0x36bd71:y<40?0x17a863:0x068149;
            break;
        case WE_WATER:
            if (we_disk(x-22,y-38,4)) return paper;
            if (we_disk(a,y-39,20) || (y>=2 && y<40 && dx*5<y*3)) return b>10?0x1682df:sky;
            break;
        case WE_RAINBOW: {
            static const u32 band[]={0x8946d1,blue,0x25c376,light,0xff9127,red};
            int rr=we_sq(a)+we_sq(y-49);
            if (y<=49 && rr>=100 && rr<1024) {
                for (int i=0;i<6;i++) if (rr<we_sq(14+i*4)) return band[i];
            }
            break;
        }
        case WE_CLOUD: case WE_RAIN:
            if (we_disk(x-29,y-24,16) || we_disk(x-15,y-32,12) || we_disk(x-47,y-31,13) ||
                (dx<=17 && y>=21 && y<45)) return y<37?0xc9dcf2:0x9bbcd8;
            if (kind==WE_RAIN && y>=47 && y<59 && dx<22 && (x+y/3)%13<5) return blue;
            break;
        case WE_SNOW:
            if (d<795 && (dx<3 || we_abs(dx-2*dy)<5 || (dy>12 && dy+dx<26 && we_abs(dx-dy+12)<3)
                || (dx>11 && dx<23 && (dy<2 || we_abs(dx-16)<2) && dy<16))) return 0x42bbf1;
            break;
        case WE_PIZZA:
            if (y>=6+dx/5 && y<=60 && dx*2+y<63) {
                if (y<15+dx/5) return 0xc96a23;
                if (we_disk(x-21,y-23,6)||we_disk(x-41,y-21,5)||we_disk(a,y-39,6)) return red;
                return gold;
            }
            break;
        case WE_BURGER:
            if (y<29 && we_sq(a)+we_sq((y-30)*5/4)<779) return (x*3+y*5)%37<3 ? light:gold;
            if (dx<=28 && y>=29 && y<55) return y<34?0x6fc532:y<38?light:y<48?0x91432c:gold;
            break;
        case WE_FRUIT:
            if (we_sq(dx-10)+we_sq(y-35)*2/3<326 && y<56+dx/4) return we_disk(x-16,y-25,4)?paper:red;
            if (y>=4 && y<18 && we_abs(x+y-48)<9 && x>=31 && x<50) return 0x3cb957;
            break;
        case WE_BALL:
            if (d<830) return d>742 || d<90 || we_disk(dx-21,b+8,7) || we_disk(dx-13,b-19,7) ||
                we_disk(a,b+23,7) ? dark:paper;
            break;
        case WE_TROPHY:
            if ((y>=7 && y<=39 && dx<18 && (y<20 || we_disk(a,b+11,18))) || (dx<5 && y>=36 && y<52))
                return dx<8?light:gold;
            if (y>=49 && y<58 && dx<16) return dark;
            if (we_abs(we_sq(dx-18)+we_sq(y-21)-110)<51) return gold;
            break;
        case WE_MEDAL:
            if (we_disk(a,y-41,19)) return (dx<3 && y>29 && y<52)|| (dx<8 && we_abs(y-51)<2)?0xb76c12:
                we_disk(a,y-41,15)?light:gold;
            if (y>3 && y<33 && we_abs(2*dx+y-39)<14) return a>0?red:blue;
            break;
        case WE_PHONE:
            if (dy<30 && dx<17) return y>=8 && y<=52 && dx<=13?(y<25?sky:blue):we_disk(a,y-57,3)?paper:dark;
            break;
        case WE_GAME:
            if (we_disk(dx-19,b-5,12) || (dx<27 && dy<13)) {
                if (a<0 && dx>=7 && dx<=21 && dy<8 && (dy<3 || we_abs(dx-14)<3)) return paper;
                if (a>0 && we_disk(a-18,b+3,4)) return red;
                if (a>0 && we_disk(a-10,b-3,4)) return sky;
                return dark;
            }
            break;
        case WE_BELL:
            if (we_disk(a,y-51,8)) return 0xc08016;
            if ((y>=21 && y<51 && dx<(y>42?24:18)) || we_disk(a,y-25,18) || we_disk(a,y-9,6))
                return y<43?light:gold;
            break;
        case WE_PIN:
            if (we_disk(a,y-23,19) || (y>=25 && y<=60 && dx*2+y<61))
                return we_disk(a,y-23,8)?paper:red;
            break;
        case WE_CAL:
            if (dx<=25 && dy<=25) {
                if (y<22) return red;
                if (dx>21 || y>53) return dark;
                return dx<17 && y>26 && y<50 && (x+2)%12<7 && (y-26)%12<7?blue:paper;
            }
            break;
        case WE_CLOCK:
            if (d<810) return d>583?blue:((dx<3 && y>=13 && y<=33)||(a>=0 && a<15 && we_abs(b-a/2)<3))?ink:paper;
            break;
        case WE_FOLDER:
            if (dx<28 && y<54 && (y>=18 || (y>=11 && x<=27))) return y<25?gold:light;
            break;
        case WE_GRAPH:
            if (dx<27 && y<58 && x%19<14 && y>(x<19?31:x<38?9:22))
                return x<19?red:x<38?blue:0x3dbb60;
            break;
        case WE_KEY:
            if (we_disk(x-42,y-21,16)) return we_disk(x-46,y-17,6)?0:gold;
            if (x>=5 && x<=40 && y<60 && (we_abs(x+y-63)<6 || (x%10<5 && x+y>62 && x+y<74 && x<26))) return gold;
            break;
        case WE_HOUSE:
            if (y>=6 && y<36 && dx<=y-6) return red;
            if (y>=35 && y<58 && dx<21) return dx<7 && y>=41?dark:0xf8c271;
            break;
        case WE_CAR:
            if (we_disk(dx-17,y-47,8)) return dark;
            if (dx<29 && y>=29 && y<47) return y<41 && dx>=22?light:red;
            if (y>=13 && y<30 && dx<=14+(y-13)/2) return y<17 || dx>=15 || dx<=2?red:sky;
            break;
        case WE_BADGE:
            if (y>5+dx/4 && y<60 && dx<24 && dx+y<62) return dx>=20 || dx+y>=57 || y<10+dx/4?dark:a<0?sky:blue;
            break;
        case WE_PLAY: case WE_STOP: case WE_PAUSE: case WE_FORWARD: case WE_BACK:
            if (dx>26 || dy>26) break;
            if (kind==WE_PLAY && a>=-10 && 2*dy+a<19) return paper;
            if (kind==WE_STOP && dx<14 && dy<14) return paper;
            if (kind==WE_PAUSE && we_abs(dx-10)<5 && dy<16) return paper;
            if ((kind==WE_FORWARD || kind==WE_BACK) && dx<18 && (kind==WE_BACK?63-x:x)%18+dy<16) return paper;
            return 0xff8919;
        case WE_INFO:
            if (d<830) return (dx<=4 && y>=27 && y<=48) || we_disk(a,y-17,5)?paper:blue;
            break;
        case WE_QUESTION:
            if ((y<=24 && we_abs(d+22*b+121-199)<125) || (y>=23 && y<40 && we_abs(a+y-36)<6)
                || we_disk(a,y-53,6)) return red;
            break;
        case WE_SHOUT:
            if ((y>=5 && y<=40 && dx<9-y/10) || we_disk(a,y-53,6)) return red;
            break;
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
