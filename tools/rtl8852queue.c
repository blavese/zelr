/* Optional host replay. The PCI entry point aborts and all register
   storage is private RAM. No device is opened. Build with
   zig cc -O2 -Iinclude tools/rtl8852queue.c -o build/rtl8852queue.exe */
#include <stdio.h>
#include <stdlib.h>
#include "../kernel/rtl8852pci.c"
void spin_delay_ms(u32 ms) {(void)ms; abort();}
void spin_deadline_start(spin_deadline_t *t,u32 n) {t->left=n;}
bool spin_deadline_passed(spin_deadline_t *t) {return !--t->left;}
void kprintf(const char *fmt,...) {(void)fmt; abort();}
bool pci_find(u16 a,u16 b,pci_dev_t *c) {abort();}
void *kcalloc(size_t n) {return calloc(1,n);}
void kfree(void *p) {free(p);}
static storage mem;
int main(int argc,char **argv) {
    if(argc!=2) { puts("Usage: rtl8852queue path/to/rtwlane601.sys"); return 1; }
    if(!wifi_queue_test()) return 1;
    FILE *f=fopen(argv[1],"rb");
    if(!f) return 2;
    u8 *b=malloc(16777216);
    if(!b) { fclose(f); return 2; }
    u32 n=fread(b,1,16777216,f);
    if(ferror(f) || !feof(f)) { fclose(f); free(b); return 2; }
    fclose(f);
    rtl_set_t set;
    if(!rtl8852_package(b,n,&set)) return 3;
    for(int j=0;j<8;j++){
        u32 regs[0x1230/4]={0};
        command_queue q={.mem=&mem,.regs=(volatile u8*)regs,.simulate=true};
        write_reg(&q,STOP,OTHERS|CH12);
        write_reg(&q,INIT,1<<11);
        if(!configure(&q)) return 4;
        q.regs[FW]=7;
        u8 scratch[2048],*image=b+set.at[j];
        if(!rtl_stage(image,set.size[j],image[0],scratch,send_frame,&q)) return 5;
        unsigned pos=image[14];
        if(q.producer<2 || mem.ring[0].bytes!=64+16*image[25] ||
           rtl_word(mem.frame[0]+24)!=13 ||
           (rtl_word(mem.frame[0]+60)&65535)!=2020) return 8;
        for(int i=1;i<q.producer;i++){
            descriptor d=mem.ring[i];
            if(d.bytes<25 || d.bytes>2044 || d.flags!=0x4000 ||
               d.address!=(u32)(u64)mem.frame[i] ||
               pos+d.bytes-24>set.size[j] ||
               memcmp(mem.frame[i]+24,image+pos,d.bytes-24)) return 6;
            pos+=d.bytes-24;
        }
        if(pos+1024!=set.size[j]) return 7;
        printf("PASS %d: %u descriptors %u payload bytes\n",j,q.producer,pos-image[14]);
    }
    free(b);
    return 0;
}
