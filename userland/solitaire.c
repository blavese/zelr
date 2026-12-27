/* Draw-one Klondike. Piles are stored bottom first, with a hidden prefix.
   A move snapshots the whole deal, including the order of the stock. */
#include "zelr.h"
#include "ui.h"
#include "table.h"

#include "klondike.h"

static int finish_blocked;
static void show_hint(void) {
    clear_pick();
    int best=0;
    for(int i=0;i<=WASTE;i++) {
        if(i>=HOME && i!=WASTE) continue;
        pile *a=&game.p[i];
        for(int j=a->hidden;j<a->n;j++) for(int k=0;k<WASTE;k++) {
            if(!legal(i,j,k)) continue;
            if(!game.p[k].n && k<HOME && !j && i!=WASTE) continue;
            int value=k>=HOME ? 4 : i==WASTE ? 3 : 1;
            if(j && j==a->hidden) value+=5;
            if(value>best) { best=value; src=i; row=j; hint=k; }
        }
    }
    if(!best && (game.p[STOCK].n || game.p[WASTE].n)) hint=STOCK;
}

static int px[13],py[13],cw,ch,step[13];
static void arrange(int w,int h) {
    int gap=(w-20)/7;
    cw=gap-10;
    if(cw>84) cw=84;
    if(cw>(h-144)/5) cw=(h-144)/5;
    ch=cw*7/5;
    for(int i=0;i<=STOCK;i++) {
        int col=i<HOME ? i : i==STOCK ? 0 : i==WASTE ? 1 : i-HOME+3;
        px[i]=(w-7*gap)/2+gap*col+(gap-cw)/2;
        py[i]=i<HOME ? 86+ch : 68;
        int n=game.p[i].n;
        step[i]=i<HOME && n>1 ? (h-py[i]-ch-46)/(n-1) : 0;
        if(step[i]>29) step[i]=29;
    }
}
static int hit(int x,int y,int *at) {
    for(int i=0;i<=STOCK;i++) {
        int n=game.p[i].n;
        if(x<px[i] || x>=px[i]+cw || y<py[i] ||
           y>=py[i]+ch+(n ? n-1 : 0)*step[i]) continue;
        *at=step[i] ? (y-py[i])/step[i] : n-1;
        if(*at>=n) *at=n-1;
        return i;
    }
    return -1;
}
static void select_card(int i,int j) {
    if(i<0) { clear_pick(); return; }
    if(i==STOCK) { draw_one(); return; }
    if(src==i && row==j) {
        if(j==game.p[i].n-1) auto_home(i);
        clear_pick();
    } else if(!move_run(src,row,i)) {
        clear_pick();
        if(j>=game.p[i].hidden) { src=i; row=j; }
    }
}
static void paint(surface *s,int w,int h) {
    for(int i=0;i<=STOCK;i++) {
        pile *p=&game.p[i];
        int x=px[i],y=py[i];
        ui_round_outline(s,x,y,cw,ch,7,0x103F3F,0x418579);
        if(i>=HOME && i<WASTE) pip(s,x+cw/2,y+ch/2,24,i-HOME,MINT);
        if(i==STOCK) face_centred(s,x,y,cw,ch,"Reset",MINT,UI_FACE_SMALL);
        for(int j=i>=HOME && p->n ? p->n-1 : 0;j<p->n;j++) {
            int dy=y+step[i]*j,c=p->card[j];
            if(i==STOCK || j<p->hidden) card_back(s,x,dy,cw,ch,0x31548C);
            else if(j+1<p->n) {
                int d=step[i];
                u32 ink=CARD_RED(c) ? 0xBF2947 : INK;
                ui_round_outline(s,x,dy,cw,ch,6,IVORY,0xB0BDB6);
                face_draw(s,x+5,dy+(d-16)/2,RANK_NAME[RANK(c)],ink,UI_FACE_SMALL);
                pip(s,x+cw-13,dy+d/2,12,SUIT(c),ink);
            } else card_face(s,x,dy,cw,ch,c);
        }
        if(i==src || i==hint || legal(src,row,i)) {
            int first=i==src ? row : p->n ? p->n-1 : 0;
            int height=ch+(p->n ? p->n-1-first : 0)*step[i];
            card_ring(s,x,y+first*step[i],cw,height,i==src ? BRASS : 0x5DFFBA);
        }
    }
    rect(s,0,h-36,w,36,INK);
    face_centred(s,0,h-36,w,36,score()==52 ? "All four suits complete!   N   New deal" :
        finish_blocked ? "Turn over all hidden cards and empty the stock before finishing" :
        hint==STOCK ? "Draw from the stock or recycle the waste" :
        src>=0 ? "Choose a green pile   /   Tap the top card again to send it home" :
        "Build down in alternating colours   /   Aces go up   /   Space draws   /   U undoes",
        score()==52 ? BRASS : IVORY,UI_FACE_SMALL);
}
int main(void) {
    int win=win_create("Solitaire",800,620);
    if(win<0) exit(1);
    win_allow_resize(win);
    ui_input in={0};
    rng_start(&randomizer);
    new_deal();
    while(table_input(win,&in,&randomizer)) {
        int w=win_width(win),h=win_height(win);
        surface s={win_surface(win),w,h};
        if(!s.px) break;
        ui_theme t=ui_load_theme(); table_theme(&t);
        rect(&s,0,0,w,h,0x10594F);
        if(w<600 || h<440) {
            face_centred(&s,0,0,w,h,"Enlarge the window to play",IVORY,UI_FACE_BODY);
        } else {
            table_header(&s,w,"Solitaire");
            int x=w-427;
            int back=ui_button(&s,&in,&t,x,12,65,"Undo");
            int help=ui_button(&s,&in,&t,x+71,12,62,"Hint");
            int finish=ui_button(&s,&in,&t,x+139,12,76,"Finish");
            int again=ui_button(&s,&in,&t,x+221,12,85,"Replay");
            int fresh=ui_button_primary(&s,&in,&t,x+312,12,101,"New deal");
            for(int k=0;k<in.nkeys;k++) {
                u32 c=in.keys[k];
                if(c==' ') draw_one();
                if(c=='u') back=1;
                if(c=='h') help=1;
                if(c=='n') fresh=1;
            }
            if(in.pressed || in.released || in.nkeys) finish_blocked=0;
            if(fresh) new_deal();
            else if(again) restart();
            else if(back) undo();
            else if(help) show_hint();
            else if(finish) finish_blocked=!finish_game();
            arrange(w,h);
            int j=-1,i=hit(in.mx,in.my,&j);
            if(in.pressed) {
                pressed=i;
                if(i>=0 && i<STOCK && j>=game.p[i].hidden) {
                    /* Keep the previous pick until release for click-to-move. */
                    if(src<0) { src=i; row=j; hint=-1; }
                    else pressed=-1;
                }
            }
            if(in.released && in.my>=56) {
                if(pressed!=i || i==STOCK || i<0) select_card(i,j);
                else if(i!=src || row!=j) select_card(i,j);
                pressed=-1;
                arrange(w,h);
            }
            paint(&s,w,h);
            x=px[2];
            face_centred(&s,x,72,cw,22,"Moves",MINT,UI_FACE_SMALL);
            table_num(&s,x,94,cw,24,game.moves,IVORY,UI_FACE_BOLD);
            if(ch>=96) table_num(&s,x,120,cw,24,score(),BRASS,UI_FACE_BOLD);
            if(ch>=96) face_centred(&s,x,144,cw,20,"Home",MINT,UI_FACE_SMALL);
        }
        win_commit(win);
        ui_wait(win);
    }
    win_close(win);
    exit(0);
}
