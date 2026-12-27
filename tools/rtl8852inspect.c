/* Local, offline metadata check. No loading, executing or exporting code.
   zig cc -O2 tools/rtl8852inspect.c -o build/rtl8852inspect.exe */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/rtl8852stage.h"

int main(int argc,char **argv) {
    if (argc!=2) { puts("Usage: rtl8852inspect path/to/rtwlane601.sys"); return 2; }
    FILE *f=fopen(argv[1],"rb");
    if (!f) return 2;
    long len=fseek(f,0,SEEK_END) ? -1 : ftell(f);
    if (len<=0 || len>32*1024*1024) { fclose(f); return 2; }
    rewind(f);
    u8 *buf=malloc(len);
    rtl_set_t set;
    int ok=buf && fread(buf,1,len,f)==(size_t)len && rtl8852_package(buf,len,&set);
    for (unsigned j=0;ok && j<8;j++) {
        rtl_layout plan;
        ok=rtl_layout_for(buf+set.at[j],set.size[j],2+j/4,&plan);
    }
    if (ok) {
        for (unsigned j=0;j<8;j++) {
            const u8 *p=buf+set.at[j];
            printf("cut %u  version %u.%u.%u.%u  flags %02x  sections %u  offset 0x%x  bytes %u\n",
                   p[0],p[4],p[5],p[6],p[7],p[26],p[25],set.at[j],set.size[j]);
        }
    }
    free(buf);
    fclose(f);
    if (!ok) puts("No complete supported RTL8852B image set.");
    return !ok;
}
