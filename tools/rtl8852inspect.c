/* Local, offline metadata check. No loading, executing or exporting code.
   zig cc -O2 tools/rtl8852inspect.c -o build/rtl8852inspect.exe */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/rtl8852stage.h"

/* Diagnostic strings are evidence of included modules only.
   Do not infer a loadable role or feed these hints to the driver. */
static void modules(const u8 *p,u32 size) {
    static const char *tag[]={"ScanOfld_RAM.c","BTCoex_RAM.c","Wlan_TWT_RAM.c",
                              "STA_Diag_RAM.c","WoWLAN_RAM.c"};
    static const char *label[]={"scan","coexistence","target-wake-time",
                                "station-diagnostics","wake-on-wireless"};
    printf("  module hints:");
    for (unsigned i=0;i<sizeof tag/sizeof *tag;i++) {
        unsigned n=(unsigned)strlen(tag[i]);
        for (unsigned at=0;at+n<=size;at++) {
            if (p[at]==tag[i][0] && !memcmp(p+at,tag[i],n)) {
                printf(" %s",label[i]);
                break;
            }
        }
    }
    puts("");
}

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
            modules(p+p[14],set.size[j]-p[14]-1024);
        }
    }
    free(buf);
    fclose(f);
    if (!ok) puts("No complete supported RTL8852B image set.");
    return !ok;
}
