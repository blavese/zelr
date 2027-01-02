#pragma once
/* Enclosed letters, list markers and dingbat numbers. Reuse the current
   face, including its weight. Coordinates are in eighths of a pixel. */
static void wt_small_ink(wt_tile *t, const face_t *f, int ch, int cx, int cy,
                         int width, int height, int inverse) {
    const face_glyph *g = &f->glyphs[ch-FACE_FIRST];
    if (!g->w || !g->h || width<=0 || height<=0) return;
    if (width*g->h > height*g->w) width = (height*g->w+g->h/2)/g->h;
    if (width<1) return;
    int left = cx-width/2, top = cy-height/2;
    int x0 = left>0 ? left/8 : 0, y0 = top>0 ? top/8 : 0;
    for (int y=y0; y<t->g.h && 8*y<top+height; y++) {
        for (int x=x0; x<t->g.w && 8*x<left+width; x++) {
            int sum=0;
            for (int j=1; j<8; j+=2) {
                int v=8*y+j-top;
                if (v<0 || v>=height) continue;
                int row=g->at+(v*g->h/height)*g->w;
                for (int i=1; i<8; i+=2) {
                    int u=8*x+i-left;
                    if (u>=0 && u<width) sum+=f->pixels[row+u*g->w/width];
                }
            }
            u8 *dst=t->mask+y*t->g.w+x;
            int a=(sum+8)/16;
            if (inverse) *dst=(u8)(*dst*(255-a)/255);
            else if (a>*dst) *dst=(u8)a;
        }
    }
}

static void wt_draw_enclosed(wt_tile *t, const face_t *f, unsigned cp) {
    enum { RING, PARENS, PERIOD, FILLED, DOUBLE_RING };
    int style=RING, n=0, letter=0;
    if (cp<=0x249b) {
        n=1+(cp-0x2460)%20;
        style=(cp-0x2460)/20;
    } else if (cp<=0x24b5) {
        letter='a'+cp-0x249c;
        style=PARENS;
    } else if (cp<=0x24cf) letter='A'+cp-0x24b6;
    else if (cp<=0x24e9) letter='a'+cp-0x24d0;
    else if (cp==0x24ea) n=0;
    else if (cp<=0x24f4) { style=FILLED; n=11+cp-0x24eb; }
    else if (cp<=0x24fe) { style=DOUBLE_RING; n=1+cp-0x24f5; }
    else if (cp==0x24ff) style=FILLED;
    else {
        n=1+(cp-0x2776)%10;
        style=(cp>=0x2780 && cp<0x278a) ? RING : FILLED;
    }

    int size=t->size, cx=t->g.w*4, cy=t->base*8-3*size;
    int digits=n>=10 ? 2 : 1;
    int w=4*size, h=4*size;
    if (style==PARENS) {
        for (int i=-1;i<=1;i+=2)
            wt_small_ink(t,f,i<0?'(':')',cx+i*3*size,cy,size*3/2,7*size,0);
        w=4*size; h=5*size;
    } else if (style==PERIOD) {
        wt_small_ink(t,f,'.',cx+3*size,cy+2*size,size,size,0);
        cx-=size; w=5*size; h=5*size;
    } else {
        int outer=15*size/4;
        int stroke=style==DOUBLE_RING ? size/3 : (f->bold ? 3*size/4 : size/2);
        if (stroke<5) stroke=5;
        int inner=outer-stroke, second=inner-stroke, hole=second-stroke;
        if (style==DOUBLE_RING) { w=3*size; h=3*size; }
        if (style==FILLED) { w=5*size; h=9*size/2; }
        for (int y=0;y<t->g.h;y++) for (int x=0;x<t->g.w;x++) {
            int hits=0;
            for (int j=1;j<8;j+=2) for (int i=1;i<8;i+=2) {
                int dx=x*8+i-cx, dy=y*8+j-cy;
                int r=dx*dx+dy*dy;
                hits+=r<=outer*outer && (style==FILLED || r>=inner*inner ||
                       (style==DOUBLE_RING && r<=second*second && r>=hole*hole));
            }
            t->mask[y*t->g.w+x]=(u8)((255*hits+8)/16);
        }
    }
    for (int i=0;i<digits;i++) {
        int ch=letter ? letter : '0'+((digits==2 && !i) ? n/10 : n%10);
        int x=cx+(2*i+1-digits)*w/(2*digits);
        wt_small_ink(t,f,ch,x,cy,w/digits-(digits==2 ? size/4 : 0),h,style==FILLED);
    }
}

/* Superscript and subscript characters keep the same advance as each
   other. Align the operators at the middle of their smaller digits. */
static void wt_draw_math(wt_tile *t, const face_t *f, unsigned cp) {
    int size=t->size, base=t->base*8, cx=t->g.w*4;
    int ch=wt_script_char(cp);
    if (ch) {
        int cy=base-(cp>=0x2080 ? size/2 : size*9/2);
        if (ch=='-') {
            int y=cp>=0x2080 ? 6 : 56;
            wt_stroke(t,5,y,35,y,6);
            return;
        }
        int height=ch=='=' ? size*3/2 :
                   ch=='+' ? 5*size/2 : 7*size/2;
        wt_small_ink(t,f,ch,cx,cy,3*size,height,0);
        if (cp==0x2094) {
            /* Schwa is a turned e. Reflect in both axes about its center. */
            int end=t->g.h, start=(cy+2)/4-end;
            if (start<0) { end+=start; start=0; }
            for (int a=start*t->g.w,b=end*t->g.w-1;a<b;a++,b--) {
                u8 tmp=t->mask[a]; t->mask[a]=t->mask[b]; t->mask[b]=tmp;
            }
        }
        return;
    }
    if (cp==0x2044) { wt_stroke(t,-1,-3,41,76,5);return; }
    static const u8 numer[]={1,1,1,1,2,1,2,3,4,1,5,1,3,5,7,1,1,1,3,0};
    static const u8 denom[]={7,9,10,3,3,5,5,5,5,6,6,8,8,8,8,0,4,2,4,3};
    int k=cp==0x2189 ? 19 : cp<0x2150 ? (int)cp-0xbc+16 : (int)cp-0x2150;
    int left=-8*t->g.left;
    wt_small_ink(t,f,'0'+numer[k],left+size*5/4,base-size*9/2,size*5/2,size*7/2,0);
    wt_stroke(t,22,-2,63,73,5);
    if (!denom[k]) return;
    if (denom[k]==10) wt_small_ink(t,f,'1',left+size*5,base-size*3/2,size*3/2,size*7/2,0);
    wt_small_ink(t,f,'0'+denom[k]%10,left+size*(denom[k]==10 ? 7 : 6),base-size*3/2,
                 denom[k]==10 ? size*2 : size*5/2,size*7/2,0);
}
