/* A2DP 1.4.1 Annex B. 44.1 or 48 kHz stereo, four bands, 16 blocks.
   Each frame holds 64 stereo samples and uses 8 + 2 * bitpool bytes. */
#include "sbc.h"
#include "string.h"

/* Q22 prototype[n] * cos((band + 0.5) * (n - 2) * pi / 4). */
static const i32 taps[4][40]={
    {0,2079,6257,10593,11380,6247,0,4912,
     -32368,-79200,-121114,-124752,-76746,-9843,0,-124629,
     402145,755584,1034469,1092093,872887,452360,0,-312973,
     402145,300882,120887,-23763,-76746,-51674,0,32806,
     -32368,-11858,7826,15082,11380,4388,0,-861},
    {0,861,6257,4388,-11380,-15082,0,-11858,
     32368,-32806,-121114,-51674,76746,23763,0,300882,
     -402145,312973,1034469,452360,-872887,-1092093,0,755584,
     -402145,124629,120887,-9843,76746,124752,0,-79200,
     32368,-4912,7826,6247,-11380,-10593,0,2079},
    {0,-861,6257,-4388,-11380,15082,0,11858,
     32368,32806,-121114,51674,76746,-23763,0,-300882,
     -402145,-312973,1034469,-452360,-872887,1092093,0,-755584,
     -402145,-124629,120887,9843,76746,-124752,0,79200,
     32368,4912,7826,-6247,-11380,10593,0,-2079},
    {0,-2079,6257,-10593,11380,-6247,0,-4912,
     -32368,79200,-121114,124752,-76746,9843,0,124629,
     402145,-755584,1034469,-1092093,872887,-452360,0,312973,
     402145,-300882,120887,23763,-76746,51674,0,-32806,
     -32368,11858,7826,-15082,11380,-4388,0,861}
};

/* Assign every complete quantizer layer, then share the remaining bits
   in alternating channel order. One-bit quantizers are not allowed. */
static void distribute(const int *scale,int *bits,int pool,bool loudness) {
    static const int offset[]={-2,0,0,1};
    int need[8];
    for (int i=0;i<8;i++) {
        int v=scale[i]-offset[i%4];
        need[i]=!loudness ? scale[i] : !scale[i] ? -5 : v>0 ? v/2 : v;
    }
    int used=0, threshold=16;
    while (threshold>-16) {
        int total=0;
        for (int i=0;i<8;i++) {
            int d=need[i]-threshold+1;
            total+=d<2 ? 0 : d>16 ? 16 : d;
        }
        if (total>pool) break;
        threshold--;
        used=total;
    }
    for (int i=0;i<8;i++) {
        int d=need[i]-threshold;
        bits[i]=d<2 ? 0 : d>16 ? 16 : d;
    }
    for (int j=0;j<16 && used<pool;j++) {
        int i=((j&1)<<2)+((j>>1)&3);
        if (bits[i]==16) continue;
        if (j>=8 || bits[i]) { bits[i]++; used++; }
        else if (need[i]==threshold+1 && used+2<=pool) { bits[i]=2; used+=2; }
    }
}

void sbc_frame(sbc_state *s,const i16 *stereo,u8 *out) {
    int sample[16][8],scale[8]={0},bits[8];
    for (int b=0;b<16;b++) for (int ch=0;ch<2;ch++) {
        i16 *h=s->delay[ch];
        for (int j=39;j>=4;j--) h[j]=h[j-4];
        for (int j=0;j<4;j++) h[j]=stereo[b*8+6-2*j+ch];
        for (int m=0;m<4;m++) {
            i64 sum=0;
            for (int j=0;j<40;j++) sum+=(i64)h[j]*taps[m][j];
            int v=(int)(sum>>22),i=4*ch+m;
            if (v>65535) v=65535;
            if (v< -65535) v=-65535;
            sample[b][i]=v;
            while ((v<0 ? -v:v)>=(2<<scale[i])) scale[i]++;
        }
    }
    distribute(scale,bits,sbc_pool(s),s->loudness);
    memset(out,0,sbc_bytes(s));
    out[0]=0x9c; out[1]=(s->rate44 ? 0xb8:0xf8) | (s->loudness ? 0:2); out[2]=sbc_pool(s);
    for (int i=0;i<8;i++) out[4+i/2]|=scale[i]<<(i%2 ? 0:4);
    u8 crc=15;
    for (int i=1;i<8;i++) if (i!=3) {
        crc^=out[i];
        for (int j=0;j<8;j++) crc=(crc<<1)^((crc&128)?0x1d:0);
    }
    out[3]=crc;
    unsigned cursor=64;
    for (int b=0;b<16;b++) for (int i=0;i<8;i++) {
        int range=2<<scale[i];
        u32 q=((i64)(range+sample[b][i])*((1<<bits[i])-1))>>(scale[i]+2);
        for (int k=bits[i]-1;k>=0;k--,cursor++)
            out[cursor/8]|=((q>>k)&1)<<(7-cursor%8);
    }
}

bool sbc_test(void) {
    sbc_state state={0};
    u8 frame[73]={0};
    i16 pcm[128]={0};
    sbc_frame(&state,pcm,frame);
    if (frame[3]!=0x4e || frame[72]) return false;
    for (int i=8;i<72;i++) if (frame[i]!=0x77) return false;
    for (int i=0;i<64;i++) pcm[i*2]=(i&4) ? -16000:16000;
    sbc_frame(&state,pcm,frame);
    if (!frame[4] || frame[6] || frame[7] || frame[72]) return false;
    for (int k=0;k<512;k++) {
        int scales[8],bits[8],sum=0;
        for (int i=0;i<8;i++) scales[i]=(k*(i+7)>>(i%4))&15;
        for (int mode=0;mode<2;mode++) for (int pool=2;pool<=32;pool++) {
            sum=0;
            distribute(scales,bits,pool,mode);
            for (int i=0;i<8;i++) sum+=bits[i];
            if (sum!=pool) return false;
        }
    }
    return true;
}
