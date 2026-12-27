#pragma once
#include "cards.h"

enum { HOME=7, WASTE=11, STOCK=12, HISTORY=128 };
typedef struct { u8 card[52]; int n,hidden; } pile;
typedef struct { pile p[13]; int moves; } deal;
static deal game,initial,history[HISTORY];
static int head,depth,src=-1,row,hint=-1,pressed=-1;
static rng randomizer;
static int rank1(int c) { return (RANK(c)+1)%13+1; }
static int top(pile *p) { return p->card[p->n-1]; }
static void clear_pick(void) { src=hint=pressed=-1; }
static void restart(void) {
    memcpy(&game,&initial,sizeof game);
    head=depth=0;
    clear_pick();
}
static void new_deal(void) {
    int deck[52],n=52;
    deck_fill(deck,1);
    shuffle(&randomizer,deck,52);
    memset(&initial,0,sizeof initial);
    for(int i=0;i<7;i++) {
        pile *p=&initial.p[i];
        p->hidden=i;
        for(int j=0;j<=i;j++) p->card[p->n++]=deck[--n];
    }
    pile *s=&initial.p[STOCK];
    while(n) s->card[s->n++]=deck[--n];
    restart();
}
static void save_move(void) {
    memcpy(history+head,&game,sizeof game);
    head=(head+1)%HISTORY;
    if(depth<HISTORY) depth++;
    game.moves++;
    clear_pick();
}
static void undo(void) {
    clear_pick();
    if(!depth) return;
    head=(head+HISTORY-1)%HISTORY;
    depth--;
    memcpy(&game,history+head,sizeof game);
}
static void draw_one(void) {
    pile *s=&game.p[STOCK],*w=&game.p[WASTE];
    if(!s->n && !w->n) return;
    save_move();
    if(s->n) w->card[w->n++]=s->card[--s->n];
    else while(w->n) s->card[s->n++]=w->card[--w->n];
}
/* Exposed tableau runs are descending by construction. */
static int legal(int from,int at,int to) {
    if(from<0 || from>=STOCK || to<0 || to>=WASTE || from==to) return 0;
    pile *a=&game.p[from],*b=&game.p[to];
    if(at<a->hidden || at>=a->n || (from>=HOME && at!=a->n-1)) return 0;
    int c=a->card[at];
    if(to>=HOME)
        return at==a->n-1 && SUIT(c)==to-HOME && rank1(c)==b->n+1;
    if(!b->n) return rank1(c)==13;
    return CARD_RED(c)!=CARD_RED(top(b)) && rank1(c)+1==rank1(top(b));
}
static int move_run(int from,int at,int to) {
    if(!legal(from,at,to)) return 0;
    pile *a=&game.p[from],*b=&game.p[to];
    save_move();
    for(int j=at;j<a->n;j++) b->card[b->n++]=a->card[j];
    a->n=at;
    if(at && at==a->hidden) a->hidden--;
    return 1;
}
static int score(void) {
    int n=0;
    for(int i=HOME;i<WASTE;i++) n+=game.p[i].n;
    return n;
}
static int auto_home(int from) {
    pile *a=&game.p[from];
    return a->n && move_run(from,a->n-1,HOME+SUIT(top(a)));
}
static int finish_game(void) {
    for(int i=0;i<HOME;i++) if(game.p[i].hidden) return 0;
    if(game.p[STOCK].n || game.p[WASTE].n>1) return 0;
    int old;
    do {
        old=score();
        for(int i=0;i<HOME;i++) auto_home(i);
        auto_home(WASTE);
    } while(score()>old);
    return score()==52;
}
