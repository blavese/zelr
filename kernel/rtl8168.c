/* RTL8111/8168 PCIe (10ec:8168), common MAC, normal priority ring.
   Realtek RTL8111B/RTL8168B Registers Datasheet, sections 4, 6 and 7.
   Polling only. Leave PHY calibration and power policy to firmware. */
#include "rtl8168.h"
#include "pci.h"
#include "paging.h"
#include "heap.h"
#include "string.h"
#include "net.h"
#include "timer.h"

enum { N = 64, WAIT = 16, BUFSZ = 2048, MAX_FRAME = 1518 };
enum { OWN = 1u<<31, END = 1u<<30, FIRST = 1u<<29, LAST = 1u<<28, BAD = 1u<<21 };
typedef struct { volatile u32 flags, extra; volatile u64 addr; } desc;
_Static_assert(sizeof(desc) == 16, "Realtek descriptor size");
typedef struct {
    desc rx[N], tx[N];
    u8 in[N][BUFSZ], out[N][BUFSZ];
    u32 head, tail, received, sent, dropped;
    struct { u16 length; u8 data[MAX_FRAME]; } pending[WAIT];
    u32 first, count, deferred, lost;
} rings;
static rings *queues;
static volatile u8 *bar;
static u8 mac[6];
static const char *state = "not detected";

static inline void barrier(void) { __asm__ volatile("mfence" ::: "memory"); }
static inline volatile u16 *reg16(int n) { return (volatile u16 *)(bar+n); }
static inline volatile u32 *reg32(int n) { return (volatile u32 *)(bar+n); }

static void arm(rings *r, unsigned i) {
    r->rx[i].addr = (u64)r->in[i];
    r->rx[i].extra = 0;
    barrier();
    r->rx[i].flags = OWN | (i == N-1 ? END : 0) | BUFSZ;
}

static void prepare(rings *r) {
    memset(r, 0, sizeof(*r));
    for (unsigned i = 0; i < N; i++) {
        arm(r,i);
        r->tx[i].addr = (u64)r->out[i];
    }
}

static bool enqueue(rings *r, const void *data, u16 n) {
    if (!data || n < 14 || n > MAX_FRAME) return false;
    unsigned i = r->tail;
    if (r->tx[i].flags & OWN) return false;
    barrier();
    memcpy(r->out[i],data,n);
    if (n < 60) { memset(r->out[i]+n,0,60-n); n = 60; }
    r->tx[i].extra = 0;
    r->tx[i].addr = (u64)r->out[i];
    barrier();
    r->tx[i].flags = OWN | FIRST | LAST | (i == N-1 ? END : 0) | n;
    r->tail = (i+1)%N;
    r->sent++;
    return true;
}

static u16 length(u32 status) {
    if ((status & (OWN|FIRST|LAST|BAD)) != (FIRST|LAST)) return 0;
    unsigned bytes = status & 0x3fff;
    return bytes >= 18 && bytes <= MAX_FRAME+4 ? bytes-4 : 0;
}

/* The network stack reuses its transmit buffer as soon as send returns.
   Retain a bounded private copy when every hardware descriptor is busy. */
static void pump(rings *r,bool link) {
    if (!link) {
        r->lost+=r->count;
        r->count=0;
        return;
    }
    while (r->count) {
        unsigned i=r->first;
        if (!enqueue(r,r->pending[i].data,r->pending[i].length)) break;
        r->first=(i+1)%WAIT;
        r->count--;
    }
}

static bool submit(rings *r,const void *data,u16 n) {
    if (!data || n<14 || n>MAX_FRAME) return false;
    pump(r,true);
    if (!r->count && enqueue(r,data,n)) return true;
    if (r->count==WAIT) { r->lost++; return false; }
    unsigned i=(r->first+r->count)%WAIT;
    r->pending[i].length=n;
    memcpy(r->pending[i].data,data,n);
    r->count++;
    r->deferred++;
    return true;
}

static void kick(u32 before) {
    if (queues->sent==before) return;
    barrier();
    bar[0x38]=0x40;
}

bool gbe_send(const void *data, u16 n) {
    if (!gbe_link()) return false;
    u32 before=queues->sent;
    bool accepted=submit(queues,data,n);
    kick(before);
    return accepted;
}

void gbe_poll(void) {
    static bool draining;
    if (!queues || draining) return;
    draining = true;
    rings *r = queues;
    if (r->count) {
        u32 before=r->sent;
        pump(r,gbe_link());
        kick(before);
    }
    for (unsigned k = 0; k < N; k++) {
        unsigned i = r->head;
        u32 status = r->rx[i].flags;
        if (status & OWN) break;
        barrier();
        u16 bytes = length(status);
        if (bytes) {
            r->received++;
            net_receive(r->in[i],bytes);
        } else r->dropped++;
        arm(r,i);
        r->head = (i+1)%N;
    }
    *reg16(0x3e) = 0xffff;
    draining = false;
}

static u64 memory_bar(const pci_dev_t *d) {
    for (unsigned i = 0; i < 6; i++) {
        u32 v = pci_read32(d->bus,d->slot,d->func,0x10+i*4);
        if (!v || (v&1)) continue;
        u64 base = v & ~15u;
        if ((v&6) == 4) {
            if (++i >= 6) return 0;
            base |= (u64)pci_read32(d->bus,d->slot,d->func,0x10+i*4)<<32;
        } else if (v&6) continue;
        if (base >= 0x100000 && base<USER_SPACE_BASE && !(base & 255)) return base;
    }
    return 0;
}

static void set_ring(int offset, desc *ring) {
    *reg32(offset+4) = (u64)ring >> 32;
    *reg32(offset) = (u32)(u64)ring;
}

bool gbe_init(void) {
    pci_dev_t d;
    if (queues) return true;
    if (!pci_find(0x10ec,0x8168,&d)) return false;
    state = "register mapping unavailable";
    u64 addr = memory_bar(&d);
    if (!addr || !(bar = paging_map_device(addr,256))) return false;
    state = "no DMA memory";
    void *mem = kmalloc(sizeof(rings)+255);
    if (!mem) return false;
    rings *r = (rings *)(((u64)mem+255)&~255ull);
    prepare(r);
    u16 cmd = pci_read16(d.bus,d.slot,d.func,4);
    /* Keep bus mastering off until all DMA pointers have been replaced. */
    pci_write16(d.bus,d.slot,d.func,4,(cmd|2)&~4u);
    if ((pci_read16(d.bus,d.slot,d.func,4)&6)!=2) {
        state="could not isolate DMA";
        pci_write16(d.bus,d.slot,d.func,4,cmd);
        kfree(mem);
        return false;
    }
    *reg16(0x3c) = 0;
    bar[0x37] = 0x10;
    spin_deadline_t limit;
    spin_deadline_start(&limit,150);
    state = "reset timed out";
    while (bar[0x37]&0x10) if (spin_deadline_passed(&limit)) goto fail;
    u8 any = 0;
    for (int i = 0; i < 6; i++) any |= (mac[i] = bar[i]);
    state = "invalid hardware address";
    if (!any || (mac[0]&1)) goto fail;
    *reg16(0x3c) = 0;
    *reg16(0x3e) = 0xffff;
    bar[0x50] = 0xc0;
    *reg16(0xe0) = (*reg16(0xe0)&~0x60u) | 0x08;
    set_ring(0x20,r->tx);
    set_ring(0xe4,r->rx);
    *reg16(0xda) = MAX_FRAME+4;
    bar[0xec] = 0x3f;
    *reg32(0x40) = (3u<<24) | (7u<<8);
    *reg32(0x44) = (*reg32(0x44)&0xff7e1880u) | (7u<<13) | (7u<<8) | 0x0a;
    bar[0x50] = 0;
    barrier();
    bar[0x37] = 0x0c;
    state = "MAC did not start";
    if ((bar[0x37]&0x0c) != 0x0c || *reg32(0x20) != (u32)(u64)r->tx ||
        *reg32(0xe4) != (u32)(u64)r->rx || *reg32(0x24) != (u64)r->tx>>32 ||
        *reg32(0xe8) != (u64)r->rx>>32) goto fail;
    pci_write16(d.bus,d.slot,d.func,4,cmd|6);
    state="bus mastering unavailable";
    if ((pci_read16(d.bus,d.slot,d.func,4)&6)!=6) goto fail;
    queues = r;
    state = "MAC ready";
    return true;
fail:
    bar[0x37] = 0;
    pci_write16(d.bus,d.slot,d.func,4,cmd&~4u);
    kfree(mem);
    return false;
}

bool gbe_up(void) { return queues != 0; }
static unsigned speed(u8 status) {
    if (status==255 || !(status&2)) return 0;
    return status&16 ? 1000 : status&8 ? 100 : status&4 ? 10 : 0;
}
unsigned gbe_speed(void) { return queues ? speed(bar[0x6c]) : 0; }
bool gbe_link(void) { return gbe_speed()!=0; }
const char *gbe_status(void) { return state; }
const u8 *gbe_mac(void) { return mac; }
u32 gbe_rx_count(void) { return queues ? queues->received : 0; }
u32 gbe_tx_count(void) { return queues ? queues->sent : 0; }
u32 gbe_drops(void) { return queues ? queues->dropped+queues->lost : 0; }
u32 gbe_pending(void) { return queues ? queues->count : 0; }
u32 gbe_deferred(void) { return queues ? queues->deferred : 0; }

/* A detached queue. Never touch PCI configuration or the live NIC. */
bool gbe_ring_test(void) {
    rings *r = kmalloc(sizeof(*r));
    if (!r) return false;
    prepare(r);
    u8 pkt[64];
    memset(pkt,0x33,sizeof pkt);
    bool ok = speed(0x13)==1000 && speed(0x0a)==100 && speed(6)==10 &&
              !speed(0xff) && !speed(0x10) && !enqueue(r,pkt,13) && !enqueue(r,pkt,MAX_FRAME+1);
    memset(r->out[0],0xaa,60);
    for (unsigned i=0; i<N; i++)
        ok = ok && enqueue(r,pkt,42) && r->out[i][41]==0x33 && !r->out[i][59] &&
             r->tx[i].flags == (OWN|FIRST|LAST|(i==N-1?END:0)|60) &&
             r->rx[i].flags == (OWN|(i==N-1?END:0)|BUFSZ);
    ok = ok && !enqueue(r,pkt,64) && !r->tail;
    for (unsigned j=0;j<WAIT;j++) {
        pkt[0]=j+1;
        ok=ok && submit(r,pkt,64);
    }
    ok=ok && !submit(r,pkt,64) && r->lost==1 && r->count==WAIT;
    r->tx[0].flags=r->tx[1].flags=0;
    pump(r,true);
    ok=ok && r->out[0][0]==1 && r->out[1][0]==2 && r->count==WAIT-2 && r->tail==2;
    pump(r,false);
    ok=ok && r->lost==WAIT-1 && !r->count;
    u32 good = FIRST|LAST|64;
    ok = ok && length(good)==60 && !length(good|BAD) && !length(good|OWN) &&
         !length(FIRST|64) && !length(LAST|64) && !length(FIRST|LAST|17) &&
         !length(FIRST|LAST|2048);
    kfree(r);
    return ok;
}
