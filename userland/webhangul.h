#pragma once
/* Modern Hangul, assembled from strokes in each syllable's allocated
   rectangles. Coordinates in the drawings run from 0 to 8, top to bottom.
   Spaces lift the pen. The ordering follows the Unicode Hangul algorithm. */
static void wh_path(wt_tile *t, const char *s, int x, int y, int w, int h, int pen) {
    int u=0,v=0,draw=0;
    while (*s && s[1]) {
        if (*s==' ') { draw=0; s++; continue; }
        int a=x+((*s++-'0')*w+4)/8;
        int b=y-((*s++-'0')*h+4)/8;
        if (draw) wt_stroke(t,u,v,a,b,pen);
        u=a; v=b; draw=1;
    }
}

/* Leading consonant in the order U+1100..U+1112. */
static void wh_initial(wt_tile *t, int n, int x, int y, int w, int h, int p) {
    static const char *const forms[]={
        "008088","003038 508088","000888","80000888","30000838 80505888",
        "008084040888","0080880800","00088880 0484","00083830 0434 50588880 5484",
        "40431408 4388","20231608 2338 60635448 6388",
        "206082866828060220",
        "0080 414308 4388","0030 212308 2338 5080 616358 6388",
        "304050 0282 4288 4208","008088 0484","80000888 0474","0080 0888 2028 6068",
        "3050 0282 245474766828161424"
    };
    wh_path(t,forms[n],x,y,w,h,p);
}

static void wh_final(wt_tile *t,int n,int x,int y,int w,int h,int p) {
    static const u8 first[]={0,0,1,0,2,2,2,3,5,5,5,5,5,5,5,5,6,7,7,9,10,11,12,14,15,16,17,18};
    static const u8 second[]={0,0,0,9,0,12,18,0,0,0,6,7,9,16,17,18,0,0,9,0,0,0,0,0,0,0,0,0};
    if (n==9 || second[n]) {
        wh_initial(t,first[n],x,y,w*4/10,h,p);
        wh_initial(t,second[n],x+w*6/10,y,w*4/10,h,p);
    } else wh_initial(t,first[n],x,y,w,h,p);
}

static void wh_vertical(wt_tile *t,int n,int x,int y,int w,int h,int p) {
    static const char *const vowel[]={
        "2028 2484","1018 1454 8088","2028 2282 2686","1018 1252 1656 8088",
        "6068 0464","4048 0444 8088","6068 0262 0666","4048 0242 0646 8088","4048"
    };
    wh_path(t,vowel[n],x,y,w,h,p);
}

static void wh_horizontal(wt_tile *t,int n,int x,int y,int w,int h,int p) {
    static const char *const vowel[]={
        "0888 4048","0888 2028 6068","0080 4048","0080 2028 6068","0484"
    };
    wh_path(t,vowel[n],x,y,w,h,p);
}

static void wh_draw(wt_tile *t,unsigned cp,int bold) {
    int p=bold?8:6;
    if (cp>=0x3131 && cp<=0x314e) {
        static const u8 cons[]={1,2,3,4,5,6,7,0,8,9,10,11,12,13,14,15,16,17,0,18,19,20,21,22,0,23,24,25,26,27};
        int n=cons[cp-0x3131];
        if (n) wh_final(t,n,16,69,68,59,p);
        else wh_initial(t,cp==0x3138?4:cp==0x3143?8:13,16,69,68,59,p);
        return;
    }
    int isolated=cp<0xac00;
    int index=isolated?0:(int)cp-0xac00, lead=index/588, tail=index%28;
    int v=isolated?(int)cp-0x314f:index/28%21;
    int h=tail?50:79;
    if (v<8 || v==20) {
        if (!isolated) wh_initial(t,lead,10,77,39,h-12,p);
        wh_vertical(t,v==20?8:v,isolated?26:55,83,isolated?49:36,h,p);
    } else {
        int wide=v==8 || v==12 || v==13 || v==17 || v==18;
        int lower=v<=11?0:v==12?1:v<=16?2:v==17?3:4;
        int left=isolated?19:wide?20:12, width=isolated?51:wide?60:37;
        int hh=tail?15:23;
        if (!isolated) wh_initial(t,lead,left,82,width,h-hh-12,p);
        wh_horizontal(t,lower,wide?9:6,isolated?50:82-h+hh,wide?82:49,isolated?27:hh,p);
        if (!wide) {
            int right=v==9?0:v==10?1:v==14?4:v==15?5:8;
            wh_vertical(t,right,56,83,35,h,p);
        }
    }
    if (tail) wh_final(t,tail,19,21,62,24,bold?7:5);
}
