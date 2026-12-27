/* European single-zero wheel. Stakes and balance are local play chips. */
#include "zelr.h"
#include "ui.h"
#include "table.h"

#include "wheel.h"
static const int pos[37][2]={
    {0,-1000}, {169,-986}, {333,-943}, {488,-873}, {628,-778}, {751,-661},
    {852,-524}, {928,-373}, {978,-211}, {999,-42}, {992,127}, {956,293},
    {893,450}, {804,595}, {692,722}, {560,829}, {412,911}, {252,968},
    {85,996}, {-85,996}, {-252,968}, {-412,911}, {-560,829}, {-692,722},
    {-804,595}, {-893,450}, {-956,293}, {-992,127}, {-999,-42}, {-978,-211},
    {-928,-373}, {-852,-524}, {-751,-661}, {-628,-778}, {-488,-873}, {-333,-943},
    {-169,-986}
};
static const char *const labels[]={"1 - 18","Even","Red","Black","Odd","19 - 36","1 - 12","13 - 24","25 - 36"};
static const int chips[]={1,5,25,100};
static int placed[BETS],last[BETS],stake,previous,bank=1000,chip=5;
static int recent[10],count,net,rolling,slot,origin,distance;
static u32 start;
static rng gen;

static u32 colour(int n) { return !n ? 0x168167 : red(n) ? 0xB92E49 : INK; }
static void spin(void) {
    if(rolling || !stake) return;
    origin=slot;
    int target=rng_below(&gen,37);
    distance=111+(target+37-origin)%37;
    start=ticks();
    rolling=1;
}
static void land(int n) {
    int paid=0;
    for(int i=0;i<BETS;i++) {
        paid+=placed[i]*payout(i,n);
        last[i]=placed[i]; placed[i]=0;
    }
    net=paid-stake;
    bank=bank>2000000000-net ? 2000000000 : bank+net;
    previous=stake; stake=rolling=0;
    for(int i=9;i>0;i--) recent[i]=recent[i-1];
    recent[0]=n;
    if(count<10) count++;
}
static void cell(surface *s,ui_input *in,int x,int y,int w,int h,int b) {
    u32 col=b<37 ? colour(b) : b==RED ? colour(1) : b==BLACK ? INK : 0x164C49;
    int over=!rolling && ui_hit(in,x,y,w,h);
    if(over && in->released && bank-stake>=chip && stake+chip<=10000) {
        placed[b]+=chip; stake+=chip;
    }
    if(over && in->right_pressed) { stake-=placed[b]; placed[b]=0; }
    ui_round_outline(s,x,y,w,h,6,over ? mix(col,IVORY,32) : col,
                     placed[b] || over ? BRASS : 0x539183);
    int body=h-(placed[b] ? 18 : 0);
    if(b<37) table_num(s,x,y,w,body,b,IVORY,UI_FACE_BOLD);
    else face_centred(s,x,y,w,body,labels[b-37],IVORY,UI_FACE_BODY);
    if(placed[b]) {
        round_rect(s,x+2,y+h-19,w-4,17,6,BRASS);
        table_num(s,x,y+h-19,w,17,placed[b],INK,UI_FACE_SMALL);
    }
}
static void wheel_draw(surface *s,int x,int y,int r) {
    disc(s,x,y+4,r+6,INK);
    disc(s,x,y,r+5,BRASS);
    disc(s,x,y,r+3,0x52382E);
    disc(s,x,y,r-6,0xC49251);
    disc(s,x,y,r-8,INK);
    for(int i=0;i<37;i++) {
        int dx=x+pos[i][0]*(r-24)/1000,dy=y+pos[i][1]*(r-24)/1000;
        disc(s,dx,dy,r/15,colour(wheel[i]));
        table_num(s,dx-14,dy-10,28,20,wheel[i],IVORY,UI_FACE_SMALL);
    }
    disc(s,x,y,r-50,BRASS);
    disc(s,x,y,r-52,0x103438);
    disc(s,x+pos[slot][0]*(r-43)/1000,y+pos[slot][1]*(r-43)/1000,6,IVORY);
    if(rolling || count) {
        disc(s,x,y-14,35,colour(wheel[slot]));
        table_num(s,x-35,y-49,70,70,wheel[slot],IVORY,UI_FACE_HEAD);
        face_centred(s,x-90,y+27,180,24,rolling ? "Spinning" :
                     net>0 ? "Won" : net<0 ? "Lost" : "Even",IVORY,UI_FACE_BODY);
        if(!rolling) table_num(s,x-70,y+51,140,22,net<0 ? -net : net,BRASS,UI_FACE_BOLD);
    } else {
        pip(s,x,y-24,32,S_DIAMOND,BRASS);
        face_centred(s,x-90,y+6,180,28,"Single zero",IVORY,UI_FACE_BOLD);
        face_centred(s,x-90,y+34,180,24,"Place your chips",MINT,UI_FACE_SMALL);
    }
}
int main(void) {
    int win=win_create("Roulette",900,550);
    if(win<0) exit(1);
    win_allow_resize(win);
    ui_input in={0};
    rng_start(&gen);
    while(table_input(win,&in,&gen)) {
        int w=win_width(win),h=win_height(win);
        surface s={win_surface(win),w,h};
        if(!s.px) break;
        ui_theme t=ui_load_theme(); table_theme(&t);
        if(rolling) {
            u32 elapsed=(u32)ticks()-start;
            int left=elapsed>=DURATION ? 0 : DURATION-elapsed;
            slot=(origin+distance-distance*left*left/(DURATION*DURATION))%37;
            if(!left) land(wheel[slot]);
        }
        fill(&s,0x0C443F);
        if(w<800 || h<500) face_centred(&s,0,0,w,h,"Enlarge the window to play",IVORY,UI_FACE_BODY);
        else {
            table_header(&s,w,"Roulette");
            int x=358,d=(w-x-12)/7,y=(h-360)/2;
            face_draw(&s,x,18,"Last spins",MINT,UI_FACE_SMALL);
            for(int i=0;i<count;i++) {
                int cx=x+102+i*34;
                disc(&s,cx,27,15,colour(recent[i]));
                table_num(&s,cx-15,12,30,30,recent[i],IVORY,UI_FACE_SMALL);
            }
            wheel_draw(&s,177,h/2-12,154);
            for(int i=1;i<=36;i++) cell(&s,&in,x+d+(i-1)%6*d,y+(i-1)/6*44,d-4,41,i);
            cell(&s,&in,x,y,d-4,261,0);
            for(int i=0;i<3;i++) cell(&s,&in,x+d+i*d*2,y+264,d*2-4,41,DOZEN+i);
            for(int i=0;i<6;i++) cell(&s,&in,x+d+i*d,y+308,d-4,41,LOW+i);
            if(h>=540) face_centred(&s,0,57,355,25,"Right-click a bet to remove its chips",MINT,UI_FACE_SMALL);
            face_centred(&s,0,h-91,355,20,"Number 35 to 1    /    Dozen 2 to 1    /    Other 1 to 1",MINT,UI_FACE_SMALL);
            rect(&s,0,h-66,w,66,INK);
            for(int i=0;i<4;i++) {
                int cx=35+i*54;
                if(!rolling && in.released && ui_hit(&in,cx-23,h-56,46,46)) chip=chips[i];
                disc(&s,cx,h-33,22,chip==chips[i] ? BRASS : 0x39615F);
                disc(&s,cx,h-33,19,chip==chips[i] ? 0x764521 : INK);
                table_num(&s,cx-22,h-55,44,44,chips[i],IVORY,UI_FACE_BOLD);
            }
            int go=0;
            if(!rolling) {
                if(ui_button(&s,&in,&t,w-316,h-48,86,"Clear")) {
                    memset(placed,0,sizeof placed); stake=0;
                }
                if(ui_button(&s,&in,&t,w-222,h-48,86,"Rebet") && previous && previous<=bank) {
                    memcpy(placed,last,sizeof last); stake=previous;
                }
                go=ui_button_primary(&s,&in,&t,w-128,h-48,112,bank ? "Spin" : "Refill");
                for(int k=0;k<in.nkeys;k++) if(in.keys[k]==' ') go=1;
                if(go) { if(!bank) bank=1000; else spin(); }
            }
            face_draw(&s,242,h-52,"Balance",MINT,UI_FACE_SMALL);
            face_draw(&s,363,h-52,"On table",MINT,UI_FACE_SMALL);
            table_num(&s,220,h-32,100,24,bank-stake,IVORY,UI_FACE_BOLD);
            table_num(&s,341,h-32,100,24,stake,BRASS,UI_FACE_BOLD);
        }
        if(rolling) ui_due(ticks()+3);
        win_commit(win);
        ui_wait(win);
    }
    win_close(win);
    exit(0);
}
