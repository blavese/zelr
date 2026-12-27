/* Host-only test input generator. Different tones for left and right. */
#include <stdio.h>
#include <stdlib.h>
#include "sbc.h"

int main(int argc,char **argv) {
    if (argc!=4 || !sbc_test()) return 1;
    sbc_state s={.pool=atoi(argv[1]),.loudness=atoi(argv[2])&1,.rate44=atoi(argv[2])&2};
    FILE *f=fopen(argv[3],"wb");
    if (!f) return 2;
    for (int j=0;j<160;j++) {
        i16 pcm[128];
        for (int k=0;k<64;k++) {
            int t=j*64+k;
            pcm[2*k]=((t%96)-48)*320;
            pcm[2*k+1]=((t%64)-32)*240;
        }
        u8 frame[72];
        sbc_frame(&s,pcm,frame);
        if (fwrite(frame,1,sbc_bytes(&s),f)!=sbc_bytes(&s)) {
            fclose(f);
            return 3;
        }
    }
    return fclose(f);
}
