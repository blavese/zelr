#pragma once

static const int wheel[37]={0,32,15,19,4,21,2,25,17,34,6,27,13,36,11,30,8,23,10,
                            5,24,16,33,1,20,14,31,9,22,18,29,7,28,12,35,3,26};
enum { LOW=37, EVEN, RED, BLACK, ODD, HIGH, DOZEN, BETS=DOZEN+3, DURATION=190 };
static int red(int n) {
    return n && ((n<=10 || (n>=19 && n<=28)) ? n%2 : !(n%2));
}
static int payout(int b,int n) {
    if(b<=36) return b==n ? 36 : 0;
    if(!n) return 0;
    if(b>=DOZEN) return (n-1)/12==b-DOZEN ? 3 : 0;
    int win=b==RED ? red(n) : b==BLACK ? !red(n) : b==LOW ? n<=18 :
            b==HIGH ? n>=19 : b==EVEN ? !(n%2) : n%2;
    return win ? 2 : 0;
}
