#pragma once
/* Grid characters use a complete cell. Draw neighbouring edges at the
   same integer coordinates so fractional font sizes do not open seams. */
static int wt_cell(unsigned cp) {
    return (cp>=0x2500 && cp<=0x259f) || (cp>=0x2800 && cp<=0x28ff);
}

/* Right, down, left, up in two bits each, starting at the low end.
   0 absent, 1 single, 2 heavy, 3 double. The three diagonals are
   separate. Dashed and rounded forms reuse the corresponding arms. */
static const u8 wt_arms[128] = {
    0x11, 0x22, 0x44, 0x88, 0x11, 0x22, 0x44, 0x88,
    0x11, 0x22, 0x44, 0x88, 0x05, 0x06, 0x09, 0x0a,
    0x14, 0x24, 0x18, 0x28, 0x41, 0x42, 0x81, 0x82,
    0x50, 0x60, 0x90, 0xa0, 0x45, 0x46, 0x85, 0x49,
    0x89, 0x86, 0x4a, 0x8a, 0x54, 0x64, 0x94, 0x58,
    0x98, 0xa4, 0x68, 0xa8, 0x15, 0x25, 0x16, 0x26,
    0x19, 0x29, 0x1a, 0x2a, 0x51, 0x61, 0x52, 0x62,
    0x91, 0xa1, 0x92, 0xa2, 0x55, 0x65, 0x56, 0x66,
    0x95, 0x59, 0x99, 0xa5, 0x96, 0x69, 0x5a, 0xa6,
    0x6a, 0xa9, 0x9a, 0xaa, 0x11, 0x22, 0x44, 0x88,
    0x33, 0xcc, 0x07, 0x0d, 0x0f, 0x34, 0x1c, 0x3c,
    0x43, 0xc1, 0xc3, 0x70, 0xd0, 0xf0, 0x47, 0xcd,
    0xcf, 0x74, 0xdc, 0xfc, 0x37, 0x1d, 0x3f, 0x73,
    0xd1, 0xf3, 0x77, 0xdd, 0xff, 0x05, 0x14, 0x50,
    0x41, 0x00, 0x00, 0x00, 0x10, 0x40, 0x01, 0x04,
    0x20, 0x80, 0x02, 0x08, 0x12, 0x48, 0x21, 0x84,
};

static int wt_band(int delta, int kind, int pen) {
    if (!kind) return 0;
    if (kind==2) return delta>=-pen && delta<pen;
    if (kind==3) delta=(delta<0?-delta:delta)-pen;
    return delta>=-(pen/2) && delta<(pen+1)/2;
}

static int wt_block(unsigned cp, int x, int y, int w, int h) {
    if (cp==0x2580) return y<h/2;
    if (cp<=0x2588) return y>=h-(h*(int)(cp-0x2580)+4)/8;
    if (cp<=0x258f) return x<(w*(int)(0x2590-cp)+4)/8;
    if (cp==0x2590) return x>=w/2;
    if (cp<=0x2593) return ((x&1)*2+((x^y)&1))<(int)(cp-0x2590);
    if (cp==0x2594) return y<(h+4)/8;
    if (cp==0x2595) return x>=w-(w+4)/8;
    static const u8 quadrants[]={4,8,1,13,9,7,11,2,6,14};
    return quadrants[cp-0x2596]&(1<<((x>=w/2)+2*(y>=h/2)));
}

static void wt_draw_cell(wt_tile *t, unsigned cp) {
    int w=t->g.advance, h=t->base+t->size/4;
    if (w>64) w=64;
    if (h>64) h=64;
    if (w<1 || h<1) return;
    t->g.w=w; t->g.h=h; t->g.left=0;
    int pen=(w+6)/12;
    if (pen<1) pen=1;
    int arms=cp<0x2580?wt_arms[cp-0x2500]:0;
    int dash=cp>=0x2504 && cp<=0x250b?(cp<0x2508?3:4):cp>=0x254c && cp<=0x254f?2:0;
    for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
        int on=0, dx=x-w/2, dy=y-h/2;
        if (cp>=0x2800) {
            /* Dots 1-3 and 4-6 form two columns. 7 and 8 come last. */
            int col=x*2/w, row=y*4/h, dot=row==3?6+col:3*col+row;
            int a=x-((1+2*col)*w/4), b=y-((1+2*row)*h/8);
            int radius=(w+4)/8;
            on=(cp&(1<<dot)) && a*a+b*b<=radius*radius;
        } else if (cp>=0x2580) on=wt_block(cp,x,y,w,h);
        else if (cp>=0x2571 && cp<=0x2573) {
            int a=x*(h-1)-y*(w-1), b=(w-1-x)*(h-1)-y*(w-1);
            int r=pen*(h+w)/2;
            on=(cp!=0x2571 && a>=-r && a<=r) || (cp!=0x2572 && b>=-r && b<=r);
        } else if (cp>=0x256d && cp<=0x2570) {
            int r=w/3, u=arms&3?dx:-dx, v=arms&12?dy:-dy;
            if (u>=r || v>=r) on=wt_band(u>=r?v:u,1,pen);
            else {
                int d=(u-r)*(u-r)+(v-r)*(v-r)-r*r;
                on=d>=-r*pen && d<=r*pen;
            }
        } else {
            int horizontal=wt_band(dy,(arms>>(dx<0?4:0))&3,pen);
            int vertical=wt_band(dx,(arms>>(dy<0?6:2))&3,pen);
            /* Extend the ends into a join. */
            if (!dash && dx>=-pen && dx<=pen && dy>=-pen && dy<=pen) {
                if (!dx) horizontal|=wt_band(dy,(arms>>4)&3,pen);
                if (!dy) vertical|=wt_band(dx,(arms>>6)&3,pen);
                if ((arms&51) && (arms&204)) {
                    if (!dx || !dy) on=1;
                    if ((arms&51)==51 && (arms&204)==204) on=0;
                }
            }
            if (dash) {
                if ((x*dash)%w>=w*3/4) horizontal=0;
                if ((y*dash)%h>=h*3/4) vertical=0;
            }
            on|=horizontal || vertical;
        }
        if (on) t->mask[y*w+x]=255;
    }
}
