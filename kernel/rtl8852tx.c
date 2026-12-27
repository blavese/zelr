/* AX PCIe station TX. Construct the host-owned descriptors separately
   from the radio enable path. No device doorbells in the loopback test. */
#include "wifi.h"
#include "string.h"
#include "heap.h"

enum { TX_SLOTS=8, MAX_FRAME=2352 };
typedef struct { u16 size,flags; u32 addr; } buffer;
typedef struct {
    u32 body[6],info[5];
    u16 sequence[4];
    buffer payload;
} work;
_Static_assert(sizeof(work)==60,"AX single-buffer TX work descriptor");
typedef struct {
    buffer ring[TX_SLOTS];
    work wd[TX_SLOTS];
    u8 bytes[TX_SLOTS][MAX_FRAME];
    unsigned write,read,channel;
    u32 outstanding,finished,acked,failed;
    u16 token[TX_SLOTS],serial;
} txqueue;

/* The station supplies complete non-QoS frames with sequence numbers,
   including any software encryption. Never enable a second encryption. */
static bool submit(txqueue *q,u32 dma,const u8 *mac,u32 n) {
    if (!mac || n<24 || n>MAX_FRAME || (mac[0]&7) || (mac[1]&3)==3 ||
        ((mac[0]&8) && (mac[0]&128)) || (mac[22]&15) ||
        !dma || dma>0xffffffffu-sizeof(*q)) return false;
    bool data=mac[0]&8;
    if (q->channel!=(data ? 0u:8u)) return false;
    unsigned i=q->write,next=(i+1)%TX_SLOTS;
    if (next==q->read) return false;
    work *w=q->wd+i;
    memset(w,0,sizeof *w);
    memcpy(q->bytes[i],mac,n);
    w->body[0]=(1u<<22)|(q->channel<<16)|(12<<11);
    w->body[2]=n|((data ? 0u:0x12u)<<17);
    w->body[3]=(mac[22]>>4)|(mac[23]<<4);
    w->info[0]=1u<<30; /* fixed 1 Mbps, 2.4 GHz only */
    w->info[4]=1u<<31;
    /* Sequence is echoed by the release report. Use 12 generation
       bits in addition to the slot so a duplicate cannot free a reused page. */
    q->token[i]=((q->serial++&0xfff)<<3)|i;
    w->sequence[0]=0x8000|q->token[i];
    q->outstanding|=1u<<i;
    w->payload=(buffer){n,0x8001,dma+(u32)((u8 *)q->bytes[i]-(u8 *)q)};
    q->ring[i]=(buffer){sizeof *w,0x4000,dma+(u32)((u8 *)w-(u8 *)q)};
    __sync_synchronize();
    q->write=next;
    return true;
}

/* AX PCIe release reports can arrive out of order. A fetched TXBD
   alone does not mean its payload is reusable. Retire only contiguous
   completed pages. MAC ID zero is the sole station in this transport. */
static bool complete(txqueue *q,u32 report) {
    unsigned token=(report>>16)&0x7fff,slot=token&(TX_SLOTS-1);
    unsigned status=(report>>13)&7,queue=(report>>8)&31;
    u32 bit=1u<<slot;
    if ((report&0x800000ffu) || queue!=(q->channel==8 ? 0x12u:0u) ||
        status>3 || q->token[slot]!=token || !(q->outstanding&bit) ||
        (q->finished&bit)) return false;
    if (status) q->failed++;
    else q->acked++;
    q->finished|=bit;
    while (q->finished&(1u<<q->read)) {
        unsigned i=q->read;
        q->finished&=~(1u<<i);
        q->outstanding&=~(1u<<i);
        memset(q->bytes[i],0,MAX_FRAME);
        q->read=(i+1)%TX_SLOTS;
    }
    return true;
}

/* RPQ pages carry one or more release words. Validate the envelope
   before retiring anything. A stale word cannot release a new generation. */
static unsigned releases(txqueue *data,txqueue *management,const u8 *page,u32 size) {
    if (!page || size<24) return 0;
    u32 bd,info;
    memcpy(&bd,page,4);
    memcpy(&info,page+4,4);
    unsigned end=bd&0x3fff;
    unsigned offset=4+(info>>31 ? 32:16)+2*((info>>14)&3)+8*((info>>28)&7);
    if ((bd&0xc000)!=0xc000 || end>size || offset>=end ||
        ((info>>24)&15)!=7 || (end-offset)%4 || (info&0x3fff)!=end-offset) return 0;
    unsigned retired=0;
    for (;offset<end;offset+=4) {
        u32 word;
        memcpy(&word,page+offset,4);
        txqueue *q=((word>>8)&31)==0x12 ? management:data;
        if (q && complete(q,word)) retired++;
    }
    return retired;
}

/* Software device side: resolve both DMA offsets independently, validate
   ownership and deliver only the described payload to the simulated AP. */
static bool deliver(txqueue *q,u32 dma,void (*sink)(const u8 *,u32)) {
    unsigned i=q->read;
    if (i==q->write) return false;
    buffer bd=q->ring[i];
    if (bd.size!=sizeof(work) || bd.flags!=0x4000 ||
        bd.addr-dma!=(u32)((u8 *)&q->wd[i]-(u8 *)q)) return false;
    work *w=&q->wd[i];
    buffer b=w->payload;
    if (w->sequence[0]!=(0x8000|q->token[i]) || b.size<24 || b.size>MAX_FRAME ||
        b.flags!=0x8001 || (w->body[2]&0x3fff)!=b.size ||
        b.addr-dma!=(u32)(q->bytes[i]-(u8 *)q)) return false;
    if (sink) sink(q->bytes[i],b.size);
    u32 report[6]={0xc018,0x07000004,0,0,0,
        ((u32)q->token[i]<<16)|((w->body[2]>>17&31)<<8)};
    return releases(q->channel ? 0:q,q->channel ? q:0,(const u8 *)report,sizeof report)==1;
}

void wifi_tx_loopback(const u8 *mac,u32 size,void (*sink)(const u8 *,u32)) {
    if (!mac || !size) return;
    static txqueue management={.channel=8},data;
    txqueue *q=(mac[0]&8) ? &data:&management;
    u32 dma=q==&data ? 0x100000:0x200000;
    if (submit(q,dma,mac,size)) deliver(q,dma,sink);
}

bool wifi_tx_test(void) {
    txqueue *q=kcalloc(sizeof *q);
    if (!q) return false;
    u8 frame[26]={0x40,[22]=0x30,[23]=0x12};
    u32 base=0x100000;
    bool ok=!submit(q,base,frame,sizeof frame);
    q->channel=8;
    ok=ok && !submit(q,base,frame,23) && !submit(q,0xfffffff0,frame,26);
    for (int i=0;i<TX_SLOTS-1;i++) ok=ok && submit(q,base,frame,26);
    ok=ok && !submit(q,base,frame,26) && q->wd[0].body[3]==0x123 &&
        q->wd[0].body[2]==0x24001a;
    q->wd[0].payload.addr++;
    ok=ok && !deliver(q,base,0);
    q->wd[0].payload.addr--;
    for (int i=0;i<TX_SLOTS-1;i++) ok=ok && deliver(q,base,0);
    ok=ok && submit(q,base,frame,26) && deliver(q,base,0) && !q->read && !q->write;
    ok=ok && submit(q,base,frame,26) && submit(q,base,frame,26);
    u32 first=((u32)q->token[0]<<16)|0x1200;
    u32 second=((u32)q->token[1]<<16)|0x3200;
    ok=ok && !complete(q,0x1200) && !complete(q,first|1) &&
        !complete(q,first^0x1200) && !complete(q,first|0x80000000u) &&
        complete(q,second) && !complete(q,second) && !q->read &&
        complete(q,first) && q->read==2 && !q->outstanding && q->failed==1 &&
        q->acked==TX_SLOTS+1;
    ok=ok && submit(q,base,frame,26) && submit(q,base,frame,26);
    u32 batch[]={0xc02c,0x87000008,0,0,0,0,0,0,0,
                 ((u32)q->token[3]<<16)|0x1200,((u32)q->token[2]<<16)|0x1200};
    const u8 *page=(const u8 *)batch;
    ok=ok && !releases(0,q,page,43);
    batch[1]^=1u<<24;
    ok=ok && !releases(0,q,page,44) && q->outstanding==12;
    batch[1]^=1u<<24;
    ok=ok && releases(0,q,page,44)==2 && !q->outstanding && !releases(0,q,page,44);
    kfree(q);
    return ok;
}
