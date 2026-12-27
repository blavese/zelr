#pragma once
#include "rtl8852fw.h"

/* Host staging for the observed 601 layout. No DMA descriptors, chip
   commands or authorisation to execute. Addresses are metadata only. */
typedef struct {
    u32 offset, address, size;
} rtl_section;
typedef struct {
    rtl_section section[4];
    unsigned count;
    u32 payload, header, trailer;
} rtl_layout;

static inline bool rtl_layout_for(const u8 *p,u32 size,unsigned cut,rtl_layout *out) {
    if (!size || rtl8852_raw_size(p,size)!=size || p[0]!=cut) return false;
    unsigned n=p[25];
    if ((n==4 && p[26]!=0x70) ||
        (n==3 && p[26]!=0x50 && p[26]!=0x70 && p[26]!=0x80)) return false;
    /* Restrict destinations and lengths to the observed memory windows,
       even when an untrusted file matches the outer package table. */
    const u32 base[]={0xb8718000,0xb8970000,0xb8e12400,cut==2 ? 0xb8e11928 : 0xb8e11920};
    const u32 limit[]={0x13000,0x40000,0x3500,0x800};
    const u8 kind[]={0x61,0x42,0x41,9};
    rtl_layout plan={.count=n,.header=p[14],.trailer=1024};
    for (unsigned i=0;i<n;i++) {
        const u8 *d=p+32+i*16;
        unsigned k=4-n+i;
        u32 len=rtl_word(d+4)&0xffffff;
        if (rtl_word(d)!=base[k] || d[7]!=kind[k] || len>limit[k] || (len&7)) return false;
        plan.section[i]=(rtl_section){plan.header+plan.payload,base[k],len};
        plan.payload+=len;
    }
    if (plan.header+plan.payload+plan.trailer!=size) return false;
    *out=plan;
    return true;
}

/* AX channel 12 takes a command descriptor followed by the static
   header, then separate data descriptors. Each packet fits in 2 KiB.
   This transport boundary is synchronous: a consumer must finish using
   the scratch packet before it returns. It confers no DMA ownership. */
enum { RTL_PART=2020, RTL_DESC=24, RTL_HEADER=4 };
typedef bool (*rtl_sink)(void *,unsigned,const u8 *,u32);

static inline bool rtl_stage(const u8 *p,u32 size,unsigned cut,u8 *packet,
                             rtl_sink sink,void *ctx) {
    rtl_layout plan;
    if (!packet || !sink || !rtl_layout_for(p,size,cut,&plan)) return false;
    unsigned fixed=32+16*plan.count;
    if (!(p[30]&1) || fixed+64!=plan.header) return false;
    memset(packet,0,RTL_DESC+8);
    packet[2]=12;
    packet[8]=8+fixed;
    u8 *cmd=packet+RTL_DESC;
    cmd[0]=1|(3<<2);
    cmd[4]=8+fixed;
    memcpy(cmd+8,p,fixed);
    cmd[8+28]=RTL_PART&255;
    cmd[8+29]=RTL_PART>>8;
    if (!sink(ctx,RTL_HEADER,packet,RTL_DESC+8+fixed)) return false;

    packet[2]=12|0x10;
    for (unsigned i=0;i<plan.count;i++) {
        const rtl_section *s=&plan.section[i];
        for (u32 j=0;j<s->size;) {
            u32 bytes=s->size-j;
            if (bytes>RTL_PART) bytes=RTL_PART;
            packet[8]=bytes;
            packet[9]=bytes>>8;
            memcpy(packet+RTL_DESC,p+s->offset+j,bytes);
            if (!sink(ctx,i,packet,RTL_DESC+bytes)) return false;
            j+=bytes;
        }
    }
    return true;
}
