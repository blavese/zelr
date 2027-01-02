/* Completion of a bounded browser compression stream. The web API owns
   its input until close, then receives a fresh byte array. No state or
   pointers into a JS buffer are kept between calls. */
#pragma once
#include "deflate.h"
#include "zip.h"

enum { JZ_RAW, JZ_ZLIB, JZ_GZIP, JZ_INPUT=2*1024*1024, JZ_OUTPUT=4*1024*1024 };

static u32 jz_adler(const u8 *p, int len) {
    u32 a=1,b=0;
    while (len>0) {
        int n=len<4096 ? len : 4096;
        len-=n;
        while (n--) { a+=*p++; b+=a; }
        a%=65521; b%=65521;
    }
    return (b<<16)|a;
}

static void jz_put32(u8 *p, u32 v) {
    for (int i=0;i<4;i++) p[i]=(u8)(v>>(8*i));
}

/* deflate_raw deliberately declines incompressible data. The stream
   still needs a valid final block, even when no bytes were written. */
static int jz_encode(int format, const u8 *p, int n, u8 *out) {
    int at=0;
    if (format==JZ_GZIP) {
        static const u8 header[10]={31,139,8,0,0,0,0,0,0,255};
        memcpy(out,header,10);
        at=10;
    } else if (format==JZ_ZLIB) {
        out[at++]=0x78; out[at++]=0x01;
    }
    int compressed=n>=8 ? deflate_raw(p,(u32)n,out+at,(u32)n) : -1;
    if (compressed>=0) at+=compressed;
    else {
        int pos=0;
        do {
            int size=n-pos>65535 ? 65535 : n-pos;
            out[at++]=pos+size==n;
            out[at++]=(u8)size; out[at++]=(u8)(size>>8);
            out[at++]=(u8)~size; out[at++]=(u8)~(size>>8);
            if (size) memcpy(out+at,p+pos,(u32)size);
            at+=size; pos+=size;
        } while (pos<n);
    }
    if (format==JZ_GZIP) {
        jz_put32(out+at,zip_crc32(p,(u32)n)); at+=4;
        jz_put32(out+at,(u32)n); at+=4;
    } else if (format==JZ_ZLIB) {
        u32 sum=jz_adler(p,n);
        for (int j=3;j>=0;j--) out[at++]=(u8)(sum>>(8*j));
    }
    return at;
}

static int jz_decode(int format, const u8 *p, int n, u8 *out, int cap) {
    int start=0,end=n;
    if (format==JZ_GZIP) {
        if (n<18 || p[0]!=31 || p[1]!=139 || p[2]!=8 || (p[3]&224)) return INF_BAD;
        start=10; end-=8;
        if (p[3]&4) {
            if (start+2>end) return INF_BAD;
            start+=2+(int)zip_u16(p+start);
        }
        for (int flag=8;flag<=16;flag*=2) if (p[3]&flag) {
            while (start<end && p[start]) start++;
            if (start>=end) return INF_BAD;
            start++;
        }
        if (p[3]&2) {
            if (start+2>end || (zip_crc32(p,start)&65535)!=zip_u16(p+start)) return INF_BAD;
            start+=2;
        }
    } else if (format==JZ_ZLIB) {
        if (n<6 || (p[0]&15)!=8 || p[0]>120 || (p[1]&32) || (256*p[0]+p[1])%31) return INF_BAD;
        start=2; end-=4;
    }
    if (start>=end) return INF_BAD;
    int got=0,used=0;
    int result=inf_run_count(p+start,end-start,out,cap,&got,&used);
    if (result!=INF_OK) return result;
    if (used!=end-start) return INF_BAD;
    if (format==JZ_GZIP && ((u32)got!=zip_u32(p+end+4) || zip_crc32(out,got)!=zip_u32(p+end)))
        return INF_BAD;
    if (format==JZ_ZLIB) {
        u32 sum=jz_adler(out,got);
        for (int j=0;j<4;j++) if (p[end+j]!=(u8)(sum>>(24-8*j))) return INF_BAD;
    }
    return got;
}

static jval jz_transform(jctx *J,jval self,jval *a,int n) {
    (void)self;
    const u8 *p;
    u32 len;
    if (n!=3 || a[0].t!=JS_NUM || a[1].t!=JS_BOOL || !tx_bytes_of(a[2],&p,&len)) return js_undef();
    int format=js_d_to_i32(a[0].num), decode=js_to_bool(a[1]);
    if (format<JZ_RAW || format>JZ_GZIP || len>JZ_INPUT+(decode?256u:0u)) return js_undef();
    /* At most 33 stored blocks with five header bytes each, plus a
       ten-byte gzip header and eight-byte trailer. */
    int cap=decode?65536:(int)len+256;
    for (;;) {
        u8 *out=malloc((u32)cap);
        if (!out) return js_undef();
        int got=decode?jz_decode(format,p,(int)len,out,cap):jz_encode(format,p,(int)len,out);
        if (got>=0) {
            jobj *bytes=ta_alloc(J,TA_U8,(u32)got);
            if (bytes && got) memcpy(ta_bytes(((jtyped *)bytes->internal)->buf),out,(u32)got);
            free(out);
            return bytes?js_from_obj(bytes):js_undef();
        }
        free(out);
        if (got!=INF_FULL || cap>=JZ_OUTPUT) return js_undef();
        cap*=2;
    }
}
