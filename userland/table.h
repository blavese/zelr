/* Shared palette and labels for the play-chip tables. */
#pragma once
#include "cards.h"
#define BRASS 0xF5CE83
#define IVORY 0xF6F4E9
#define MINT  0xA0DCCB
#define INK   0x0A1922
static inline void table_theme(ui_theme *t) {
    t->accent=BRASS; t->accent_fg=INK;
    t->fg=IVORY; t->panel=t->raised=0x203B43;
    t->stroke=0x41616A; t->well=0x10252E;
    t->soft=0x35545C; t->dim=MINT;
}
static inline void table_num(surface *s,int x,int y,int w,int h,int v,u32 col,int font) {
    char b[16]; int p=15; b[p]=0;
    do { b[--p]='0'+v%10; v/=10; } while(v);
    face_centred(s,x,y,w,h,b+p,col,font);
}
static inline void table_header(surface *s,int w,const char *title) {
    rect(s,0,0,w,56,INK);
    rect(s,0,55,w,1,0x896F46);
    pip(s,28,27,20,S_DIAMOND,BRASS);
    face_draw(s,48,16,title,IVORY,UI_FACE_HEAD);
}
static inline int table_input(int win,ui_input *in,rng *r) {
    ui_begin(in);
    win_event e;
    while(win_poll(win,&e)) {
        if(e.type==WIN_EV_CLOSE) return 0;
        if(e.type==WIN_EV_KEY || e.type==WIN_EV_MOUSE)
            rng_stir(r,(u64)ticks()*31+(u64)e.x*7+e.y);
        ui_feed(in,&e);
    }
    return 1;
}
