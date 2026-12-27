#pragma once
#include "types.h"

/* Observed RTL8852B v0 raw format in the local 601 package. Structural
   validation only. Never use a successful parse as authorization to run. */
static inline u32 rtl_word(const u8 *p) {
    return p[0] | (u32)p[1]<<8 | (u32)p[2]<<16 | (u32)p[3]<<24;
}
static inline u32 rtl8852_raw_size(const u8 *p,u32 available) {
    if (available<32 || (rtl_word(p)>>8)!=0x885201 || (p[0]!=2 && p[0]!=3))
        return 0;
    unsigned n=p[25], base=32+16*n, header=base+64;
    if ((n!=3 && n!=4) || available<header ||
        rtl_word(p+12)!=(0x1020u | header<<16) || rtl_word(p+base)!=64)
        return 0;
    u32 total=header;
    for (unsigned j=0;j<n;j++) {
        const u8 *d=p+32+16*j;
        u32 desc=rtl_word(d+4), len=desc&0xffffff, extra=rtl_word(d+8);
        if (!len || (rtl_word(d)>>24)!=0xb8) return 0;
        if (j==n-1) {
            /* Two 512-byte trailers follow the final section. Include
               them intact, never treat alignment padding as payload. */
            if (desc!=0x09000800 || extra!=2) return 0;
            len+=1024;
        } else {
            unsigned kind=desc>>24;
            if (extra || (kind!=0x41 && kind!=0x42 && kind!=0x61)) return 0;
        }
        if (len>available-total) return 0;
        total+=len;
    }
    return total;
}

typedef struct { u32 at[8],size[8]; } rtl_set_t;
static unsigned rtl_half(const u8 *p) { return p[0]+256u*p[1]; }

/* The observed layout stores four lengths before the first cut, then
   two pairs in the gaps after the second and third images. Verify all
   eight before reporting a set. */
static int rtl_set(const u8 *b,u32 start,u32 end,rtl_set_t *set) {
    for (u32 i=start+16;i<end;i+=16) {
        if (end-i<32) break;
        if (rtl_word(b+i)!=0x88520102) continue;
        u32 at[8],size[8],table[3]={i-16},pos=i;
        unsigned j;
        for (j=0;j<8;j++) {
            if (pos>=end) break;
            at[j]=pos;
            size[j]=rtl8852_raw_size(b+pos,end-pos);
            if (!size[j] || b[pos]!=2+j/4 || rtl_word(b+pos+4)!=rtl_word(b+i+4)) break;
            pos+=size[j];
            if (j==1 || j==2) { table[j]=pos; pos+=8; }
            pos=(pos+15)&~15u;
        }
        if (j!=8) continue;
        for (j=0;j<8;j++) {
            u32 field=j<4 ? table[0]+4*j : table[1+(j-4)/2]+4*(j%2);
            if (rtl_word(b+field)!=size[j]) break;
        }
        if (j!=8) continue;
        for (j=0;j<8;j++) {
            set->at[j]=at[j]; set->size[j]=size[j];
        }
        return 1;
    }
    return 0;
}
static inline int rtl8852_package(const u8 *b,u32 n,rtl_set_t *set) {
    if (n>32u*1024*1024 || n<64 || b[0]!='M' || b[1]!='Z') return 0;
    u32 pe=rtl_word(b+60);
    if (pe>n-24 || rtl_word(b+pe)!=0x4550 || rtl_half(b+pe+4)!=0x8664) return 0;
    unsigned count=rtl_half(b+pe+6);
    u32 off=pe+24+rtl_half(b+pe+20);
    if (off>n || count>(n-off)/40) return 0;
    for (unsigned j=0;j<count;j++,off+=40) {
        if (memcmp(b+off,".data\0\0",8)) continue;
        u32 size=rtl_word(b+off+16),start=rtl_word(b+off+20);
        if (start>n || size>n-start) return 0;
        return rtl_set(b,start,start+size,set);
    }
    return 0;
}
