/* AX PCIe receive completions. Caller owns the buffer until wlan_rx
   returns. Require raw, software-decrypted 802.11 mode without FCS.
   Only complete validated frames may reach WLAN. */
#include "wifi.h"
#include "wlan.h"
#include "pci.h"
#include "heap.h"
#include "paging.h"
#include "printf.h"
#include "timer.h"
#include "sched.h"
#include "string.h"

static u32 little(const u8 *p) {
    return p[0] | (p[1]<<8) | (p[2]<<16) | ((u32)p[3]<<24);
}

static const u8 *unpack(const u8 *buf,u32 capacity,u32 *length) {
    if (!buf || capacity<20) return 0;
    u32 bd=little(buf),written=bd&0x3fff;
    if ((bd&0xc000)!=0xc000 || written<20 || written>capacity) return 0;
    u32 info=little(buf+4),flags=little(buf+16);
    if (((info>>24)&15) || (flags&((1<<2)|(3<<5)|(3<<9)))) return 0;
    unsigned bytes=info&0x3fff;
    unsigned start=4+((info>>31) ? 32:16)+2*((info>>14)&3)+8*((info>>28)&7);
    if (start>written || bytes<24 || bytes>2352 || bytes>written-start) return 0;
    const u8 *mac=buf+start;
    if ((mac[0]&3) || (mac[0]&4)) return 0; /* management or data, version 0 */
    *length=bytes;
    return mac;
}

bool wifi_ax_receive(const u8 *buf,u32 capacity,int dbm) {
    u32 n;
    const u8 *mac=unpack(buf,capacity,&n);
    if (!mac) return false;
    wlan_rx(mac,n,dbm);
    return true;
}

bool wifi_rx_test(void) {
    u8 packet[128]={74,0xc0,0,0,24,0xc0,0,0x90};
    packet[50]=0x80;
    u32 n=0;
    if (unpack(packet,74,&n)!=packet+50 || n!=24) return false;
    for (unsigned i=0;i<74;i++) if (unpack(packet,i,&n)) return false;
    for (int i=0;i<2;i++) {
        packet[1]=(1<<i)<<6;
        if (unpack(packet,sizeof packet,&n)) return false;
    }
    packet[1]=0xc0;
    packet[7]=0x91;
    if (unpack(packet,sizeof packet,&n)) return false;
    packet[7]=0x90;
    packet[17]=2;
    if (unpack(packet,sizeof packet,&n)) return false;
    packet[17]=0;
    packet[0]=49;
    return !unpack(packet,sizeof packet,&n);
}

/* RXQ only, one active session after the trusted firmware handoff.
   Keep all TX channels, write pointers and the report queue stopped.
   A diagnostic must never inject another device's frames into wlan_rx. */
enum { SLOTS=128, PAGE_BYTES=4096, CONFIG=0x1000/4, STOP=0x1010/4,
       CLEAR=0x1018/4, BUSY=0x101c/4, COUNT=0x1020/4, INDEX=0x1050/4,
       HIGH=0x10f4/4, BASE=0x1100/4, BLOCKED=0xf0f03,
       RX_ENABLE=1<<13, RX_PACKET_SEPARATE=1<<18, RX_TRUNC=16 };
typedef struct { u16 capacity,options; u32 address; } rxbd;
_Static_assert(sizeof(rxbd)==8,"AX RX descriptor");
typedef struct {
    rxbd ring[SLOTS];
    u8 pad[PAGE_BYTES-SLOTS*sizeof(rxbd)];
    u8 page[SLOTS][PAGE_BYTES];
    u8 joined[PAGE_BYTES]; /* host scratch, never published to RXQ */
} rxmem;
typedef struct {
    volatile u32 *reg;
    rxmem *mem;
    unsigned next,received,frames,beacons,partial,expected;
    wlan_bss *table;
    unsigned count;
} receiver;

static unsigned busy,session;
enum { OFFLINE, STARTING, LISTENING, STOPPING };
static wlan_bss nearby[WLAN_BSS_MAX];
static unsigned seen,frames,beacons;
static const char *result;

static void remember(receiver *r,const u8 *mac,u32 n) {
    wlan_bss b;
    if (!r->table || !wlan_decode_bss(mac,n,0,0,&b)) return;
    int ch=b.channel;
    if (!((ch>=1 && ch<=13) || (ch>=36 && ch<=64 && !(ch%4)) ||
          (ch>=100 && ch<=144 && !(ch%4)) || (ch>=149 && ch<=177 && ch%4==1))) return;
    unsigned i=0;
    while (i<r->count && memcmp(r->table[i].bssid,b.bssid,6)) i++;
    if (i==WLAN_BSS_MAX) return;
    r->table[i]=b;
    if (i==r->count) r->count++;
}

static void publish(receiver *r) {
    if (__sync_lock_test_and_set(&busy,1)) return;
    frames=r->frames;
    beacons=r->beacons;
    seen=r->count;
    memcpy(nearby,r->table,seen*sizeof *nearby);
    __sync_lock_release(&busy);
}

static bool idle(receiver *r) {
    volatile u32 *m=r->reg;
    return (m[STOP]&(BLOCKED|(1<<20)))==BLOCKED && !(m[BUSY]&0x7f0f03) &&
        !(m[CONFIG]&(RX_ENABLE|8)) && !m[HIGH] && !m[INDEX] &&
        !m[BASE] && !m[BASE+1] && (m[0x1e0/4]&0xe1)==0xe0;
}
static bool prepare(receiver *r) {
    if (!idle(r)) return false;
    for (unsigned i=0;i<SLOTS;i++)
        r->mem->ring[i]=(rxbd){PAGE_BYTES,0,(u32)(u64)r->mem->page[i]};
    __sync_synchronize();
    volatile u32 *m=r->reg;
    m[CONFIG]=(m[CONFIG]&~RX_PACKET_SEPARATE)|RX_TRUNC;
    *(volatile u16 *)&m[COUNT]=SLOTS;
    m[BASE+1]=0;
    m[BASE]=(u32)(u64)r->mem;
    return m[BASE]==(u32)(u64)r->mem && !m[BASE+1] &&
        (m[COUNT]&65535)==SLOTS && !m[INDEX] &&
        (m[CONFIG]&(RX_PACKET_SEPARATE|RX_TRUNC|RX_ENABLE))==RX_TRUNC;
}
/* Only the first segment contains the AX descriptor. A continuation
   has a four-byte completion header followed directly by frame data.
   Keep the partial copy private while the device recycles its pages. */
static const u8 *segment(receiver *r,const u8 *page,u32 *size) {
    unsigned bd=little(page),n=bd&0x3fff;
    bool first=bd&0x8000,last=bd&0x4000;
    unsigned used=r->partial;
    r->partial=0;
    if (n<=4 || n>PAGE_BYTES) return 0;
    if (first && last) return unpack(page,n,size);
    u8 *buf=r->mem->joined;
    if (first) {
        if (n<20) return 0;
        u32 info=little(page+4),bytes=info&0x3fff;
        unsigned offset=4+((info>>31) ? 32:16)+2*((info>>14)&3)+8*((info>>28)&7);
        if (((info>>24)&15) || bytes<24 || bytes>2352 || offset>n ||
            n>=offset+bytes || offset+bytes>PAGE_BYTES) return 0;
        memcpy(buf,page,n);
        r->expected=offset+bytes;
        r->partial=n;
        return 0;
    }
    if (!used || used>=r->expected || n-4>r->expected-used) return 0;
    memcpy(buf+used,page+4,n-4);
    used+=n-4;
    if (!last) {
        if (used<r->expected) r->partial=used;
        return 0;
    }
    if (used!=r->expected) return 0;
    buf[0]=used;
    buf[1]=0xc0|(used>>8);
    return unpack(buf,used,size);
}

static bool consume(receiver *r) {
    u32 cursors=r->reg[INDEX];
    unsigned head=(cursors>>16)&0xfff;
    if (head>=SLOTS || (cursors&0xfff)!=r->next) return false;
    __sync_synchronize();
    while (r->next!=head) {
        u8 *page=r->mem->page[r->next];
        u32 n;
        const u8 *mac=segment(r,page,&n);
        if (mac) {
            r->frames++;
            if (mac[0]==0x80 && n>=36) {
                r->beacons++;
                remember(r,mac,n);
            }
        }
        r->received++;
        memset(page,0,PAGE_BYTES);
        r->next=(r->next+1)%SLOTS;
    }
    __sync_synchronize();
    *(volatile u16 *)&r->reg[INDEX]=r->next;
    return true;
}

/* The CMAC beacon route is a separate, reversible step. Keep data and
   control subtypes out of host memory. Never enable TX or auto replies. */
enum { CMAC=0xc000/4, CK=0xc004/4, PLCP=0xce04/4, OPT=0xce20/4,
       CTRL=0xce24/4, MGMT=0xce28/4, DATA=0xce2c/4, MAC_CLOCKS=0x40000039,
       MAC_LISTEN=MAC_CLOCKS|(1<<28) };
typedef struct { u32 mac,clock,filter,ctrl,mgmt,data; u16 plcp; bool saved; } route;

static bool enable_beacons(volatile u32 *m,route *old) {
    if ((m[CMAC]&0x7000003f) || m[CK]==~0u ||
        (m[0]&0x3c100)!=0x30100 || (m[0x8a00/4]&0xfff)!=0x19 ||
        (m[0x9008/4]&0x1fff3f03)!=0x1f00401) return false;
    old->mac=m[CMAC];
    old->clock=m[CK];
    m[CK]=old->clock|MAC_CLOCKS;
    m[CMAC]=old->mac|MAC_CLOCKS;
    if (m[CMAC]!=(old->mac|MAC_CLOCKS) || m[CK]!=(old->clock|MAC_CLOCKS) ||
        m[OPT]==~0u) {
        m[CMAC]=old->mac;
        m[CK]=old->clock;
        return false;
    }
    old->plcp=*(volatile u16 *)&m[PLCP];
    old->filter=m[OPT]; old->ctrl=m[CTRL]; old->mgmt=m[MGMT]; old->data=m[DATA];
    old->saved=true;
    m[CTRL]=0;
    m[DATA]=0;
    m[MGMT]=1<<16; /* subtype 8, destination host */
    m[OPT]=(3u<<24)|(12<<16)|4;
    *(volatile u16 *)&m[PLCP]=127;
    if (m[CTRL] || m[DATA] || m[MGMT]!=(1<<16) || m[OPT]!=0x030c0004) return false;
    m[CMAC]=old->mac|MAC_LISTEN;
    return m[CMAC]==(old->mac|MAC_LISTEN);
}
static bool restore_route(volatile u32 *m,route *old) {
    if (!old->saved) return true;
    m[CMAC]=old->mac|MAC_CLOCKS;
    m[CTRL]=old->ctrl; m[DATA]=old->data; m[MGMT]=old->mgmt;
    m[OPT]=old->filter;
    *(volatile u16 *)&m[PLCP]=old->plcp;
    m[CMAC]=old->mac;
    m[CK]=old->clock;
    return m[CMAC]==old->mac && m[CK]==old->clock;
}
bool wifi_route_test(void) {
    u32 *m=kcalloc(65536);
    if (!m) return false;
    route r={0};
    m[0]=0x30100;
    m[0x8a00/4]=0x19;
    m[0x9008/4]=0x1f00401;
    m[CMAC]=1<<29;
    bool ok=!enable_beacons(m,&r) && !r.saved;
    m[CMAC]=0;
    m[CTRL]=3; m[DATA]=5; m[MGMT]=7; m[OPT]=9; m[PLCP]=0xabcd0002;
    ok=ok && enable_beacons(m,&r) && !m[DATA] && !m[CTRL] &&
        m[MGMT]==0x10000 && !(m[CMAC]&(1<<29)) && m[PLCP]==0xabcd007f &&
        restore_route(m,&r) && m[PLCP]==0xabcd0002 && m[DATA]==5 &&
        m[CTRL]==3 && m[MGMT]==7 && m[OPT]==9 && !m[CK] && !m[CMAC];
    kfree(m);
    return ok;
}

/* Never hand previously published DMA pages to another subsystem.
   A clean stop can detach and later reuse this same allocation. A
   timeout, ownership loss or unexpected cursor quarantines it. */
static rxmem *reserved;
static unsigned pinned;
static bool detach_rx(receiver *r,u16 old_count,bool model) {
    volatile u32 *m=r->reg;
    if ((m[CONFIG]&(RX_ENABLE|8)) || (m[BUSY]&0x7f0f03) ||
        (m[STOP]&(BLOCKED|(1<<20)))!=BLOCKED || m[BASE+1] || m[HIGH] ||
        m[BASE]!=(u32)(u64)r->mem || (m[COUNT]&65535)!=SLOTS ||
        (m[INDEX]&0xfff)!=r->next || ((m[INDEX]>>16)&0xfff)>=SLOTS) return false;
    /* Only clear RXQ. Bit 1 belongs to the independent report queue. */
    m[CLEAR]=1;
    if (model) m[INDEX]=0;
    spin_deadline_t limit;
    spin_deadline_start(&limit,50);
    while (m[INDEX]) if (spin_deadline_passed(&limit)) return false;
    m[BASE]=0;
    *(volatile u16 *)&m[COUNT]=old_count;
    if (!idle(r) || (m[COUNT]&65535)!=old_count) return false;
    memset(r->mem,0,sizeof *r->mem);
    r->next=0;
    return true;
}
bool wifi_loaded(const pci_dev_t *d,u64 bar);
static const char *listen_rx(receiver *r,bool survey) {
    pci_dev_t d;
    if (!pci_find(0x10ec,0xb852,&d)) return "no RTL8852BE";
    u8 b=d.bus,s=d.slot,f=d.func;
    u16 pm=pci_find_cap(&d,1),cmd=pci_read16(b,s,f,4);
    if ((cmd&6)!=2 || pm>0xf8 || (pm && (pci_read16(b,s,f,pm+4)&3)))
        return "requires idle PCI D0 with memory decoding";
    u32 low=pci_read32(b,s,f,0x18);
    u64 addr=low&~15u;
    if ((low&7)==4) addr|=(u64)pci_read32(b,s,f,0x1c)<<32;
    else if (low&7) return "invalid BAR2";
    if (!wifi_loaded(&d,addr)) return "requires successful trusted firmware load";
    if (survey && !wifi_station_ready(addr)) return "run wifi station first";
    r->reg=paging_map_device(addr,survey ? 65536:8192);
    if (!r->reg) return "RX mapping failed";
    if (__sync_lock_test_and_set(&pinned,1)) return "RXQ busy or quarantined";
    if (!idle(r)) {
        __sync_lock_release(&pinned);
        return "RXQ unavailable or DMA not isolated";
    }
    void *pool=reserved ? 0:kmalloc(sizeof(rxmem)+4095);
    u64 base=reserved ? (u64)reserved:((u64)pool+4095)&~4095ull;
    bool safe=base && base<=0x100000000ull-sizeof(rxmem);
    for (u64 p=base;safe && p<base+sizeof(rxmem);p+=4096)
        safe=virt_to_phys(p)==p;
    if (!safe || pci_read16(b,s,f,4)!=cmd || !idle(r)) {
        if (pool) kfree(pool);
        __sync_lock_release(&pinned);
        return "RX mapping or ownership failed";
    }
    reserved=r->mem=(rxmem *)base;
    memset(r->mem,0,sizeof(rxmem));
    volatile u32 *m=r->reg;
    u32 config=m[CONFIG],stop=m[STOP];
    u16 old_count=m[COUNT];
    /* Never free memory once a DMA address has been published. */
    if (!prepare(r) || m[STOP]!=stop || pci_read16(b,s,f,4)!=cmd)
        return "RXQ preparation failed";
    route saved={0};
    if (survey && !enable_beacons(m,&saved)) {
        bool restored=restore_route(m,&saved);
        m[CONFIG]=config;
        if (!restored || m[CONFIG]!=config || pci_read16(b,s,f,4)!=cmd ||
            !detach_rx(r,old_count,false)) return "restore failed, power cycle required";
        __sync_lock_release(&pinned);
        return "beacon route unavailable";
    }
    u32 active=(config&~RX_PACKET_SEPARATE)|RX_TRUNC|RX_ENABLE;
    m[CONFIG]=active;
    bool ok=m[CONFIG]==active && m[STOP]==stop;
    if (ok) {
        pci_write16(b,s,f,4,cmd|4);
        ok=pci_read16(b,s,f,4)==(cmd|4);
    }
    if (ok) {
        if (r->table) __sync_bool_compare_and_swap(&session,STARTING,LISTENING);
        m[STOP]=stop&~1u;
        spin_deadline_t end;
        u64 until=timer_ticks()+30ull*timer_hz();
        if (!survey) spin_deadline_start(&end,250);
        do {
            if (r->table && __atomic_load_n(&session,__ATOMIC_ACQUIRE)==STOPPING) break;
            if (pci_read32(b,s,f,0)!=0xb85210ec || pci_read32(b,s,f,0x18)!=low ||
                ((low&7)==4 && pci_read32(b,s,f,0x1c)!=(addr>>32)) ||
                pci_read16(b,s,f,4)!=(cmd|4))
                return "PCI ownership changed, power cycle required";
            unsigned before=r->received;
            ok=m[STOP]==(stop&~1u) && m[CONFIG]==active &&
                (m[0x1e0/4]&0xe1)==0xe0 && consume(r);
            if (!ok) break;
            if (survey) {
                if (m[CMAC]!=(saved.mac|MAC_LISTEN)) { ok=false; break; }
                if (r->table && before!=r->received) publish(r);
                task_sleep(10);
            }
        } while (survey ? (r->table || timer_ticks()<until) :
                 r->received<512 && !spin_deadline_passed(&end));
    }
    m[STOP]=stop;
    spin_deadline_t end;
    spin_deadline_start(&end,100);
    while (m[BUSY]&0x7f0f03)
        if (spin_deadline_passed(&end)) { ok=false; break; }
    pci_write16(b,s,f,4,cmd);
    if (pci_read16(b,s,f,4)!=cmd || m[STOP]!=stop || (m[BUSY]&0x7f0f03))
        return "RX shutdown unconfirmed, power cycle required";
    if (!restore_route(m,&saved)) ok=false;
    m[CONFIG]=config;
    if (!ok || m[CONFIG]!=config || !detach_rx(r,old_count,false))
        return "RX session failed, power cycle required";
    __sync_lock_release(&pinned);
    return 0;
}
void wifi_rx_probe(bool survey) {
    receiver r={0};
    const char *why=listen_rx(&r,survey);
    if (why) kprintf("RTL8852BE  %s\n",why);
    else kprintf("RXQ %u completions, %u frames, %u beacons. Offline.\n",
                 r.received,r.frames,r.beacons);
}

static void listen_task(void) {
    wlan_bss entries[WLAN_BSS_MAX]={0};
    receiver r={.table=entries};
    const char *why=listen_rx(&r,true);
    while (__sync_lock_test_and_set(&busy,1)) task_sleep(1);
    result=why ? why:"stopped";
    frames=r.frames;
    beacons=r.beacons;
    memset(nearby,0,sizeof nearby);
    memset(entries,0,sizeof entries);
    seen=0;
    __atomic_store_n(&session,OFFLINE,__ATOMIC_RELEASE);
    __sync_lock_release(&busy);
    task_exit();
}

void wifi_listen(const char *action) {
    if (__sync_lock_test_and_set(&busy,1)) { kprintf("Receiver busy, retry\n"); return; }
    unsigned state=__atomic_load_n(&session,__ATOMIC_ACQUIRE);
    if (!strcmp(action,"start") && state==OFFLINE) {
        seen=frames=beacons=0;
        __atomic_store_n(&session,STARTING,__ATOMIC_RELEASE);
        if (!task_create("wifi-rx",listen_task)) {
            __atomic_store_n(&session,OFFLINE,__ATOMIC_RELEASE);
            result="cannot start receiver";
        }
    } else if (!strcmp(action,"stop") && state!=OFFLINE) {
        __atomic_store_n(&session,STOPPING,__ATOMIC_RELEASE);
    } else if (strcmp(action,"status") && strcmp(action,"list") &&
               strcmp(action,"start") && strcmp(action,"stop")) {
        __sync_lock_release(&busy);
        kprintf("Usage: wifi listen start|status|list|stop\n");
        return;
    }
    state=__atomic_load_n(&session,__ATOMIC_ACQUIRE);
    const char *msg=state==STARTING ? "starting":state==LISTENING ? "listening":
        state==STOPPING ? "stopping":result ? result:"idle";
    unsigned n=!strcmp(action,"list") ? seen:0,f=frames,b=beacons;
    wlan_bss copy[WLAN_BSS_MAX];
    memcpy(copy,nearby,n*sizeof *copy);
    __sync_lock_release(&busy);
    kprintf("RTL8852BE  %s, %u frames, %u beacons. Offline.\n",msg,f,b);
    for (unsigned i=0;i<n;i++)
        kprintf("  ch %u  %s  %s\n",copy[i].channel,
            copy[i].secure==1 ? "WPA2":copy[i].secure ? "protected":"open",copy[i].ssid);
}

bool wifi_ring_test(void) {
    u32 regs[0x1110/4]={0};
    receiver r={.reg=regs,.mem=kcalloc(sizeof(rxmem))};
    if (!r.mem) return false;
    regs[STOP]=BLOCKED;
    bool ok=!prepare(&r);
    regs[0x1e0/4]=0xe0;
    regs[BUSY]=1;
    ok=ok && !prepare(&r);
    regs[BUSY]=0;
    regs[COUNT]=0x87650000;
    ok=ok && prepare(&r) && regs[COUNT]==0x87650080 &&
       r.mem->ring[127].address==(u32)(u64)r.mem->page[127];
    r.next=127;
    regs[INDEX]=(1<<16)|127;
    u8 *page=r.mem->page[127];
    page[0]=56; page[1]=0xc0; page[4]=36; page[20]=0x80;
    ok=ok && consume(&r) && !page[20] && r.received==2 && r.frames==1 &&
        r.beacons==1 && regs[INDEX]==0x10001 && consume(&r) && r.received==2;
    wlan_bss entry;
    r.table=&entry;
    for (unsigned i=0;i<SLOTS*3 && ok;i++) {
        page=r.mem->page[r.next];
        page[0]=62; page[1]=0xc0; page[4]=42; page[20]=0x80;
        page[57]=1; page[58]='A'; page[59]=3; page[60]=1; page[61]=6;
        regs[INDEX]=(((r.next+1)%SLOTS)<<16)|r.next;
        ok=consume(&r) && !page[20] && r.count==1 && entry.channel==6 &&
           !strcmp(entry.ssid,"A");
    }
    ok=ok && r.next==1 && r.beacons==1+3*SLOTS;
    /* Three completions, two polls, crossing slot 127 into slot 0. */
    r.next=127;
    page=r.mem->page[127];
    page[0]=41; page[1]=0x80; page[4]=42; page[20]=0x80;
    regs[INDEX]=127;
    ok=ok && consume(&r) && r.partial==41 && !page[20];
    page=r.mem->page[0]; page[0]=19;
    page=r.mem->page[1]; page[0]=10; page[1]=0x40;
    page[5]=1; page[6]='B'; page[7]=3; page[8]=1; page[9]=6;
    regs[INDEX]=2<<16;
    ok=ok && consume(&r) && !r.partial && r.beacons==2+3*SLOTS &&
        r.count==1 && !strcmp(entry.ssid,"B");
    u32 n;
    page[0]=10; page[1]=0x40;
    ok=ok && !segment(&r,page,&n);
    page[0]=41; page[1]=0x80; page[4]=42;
    ok=ok && !segment(&r,page,&n) && r.partial;
    page[0]=26; page[1]=0x40;
    ok=ok && !segment(&r,page,&n) && !r.partial;
    r.next=1;
    regs[INDEX]=(SLOTS<<16)|1;
    ok=ok && !consume(&r);
    regs[INDEX]=2;
    ok=ok && !consume(&r);
    ok=ok && !detach_rx(&r,0,true);
    regs[INDEX]=0x20001;
    regs[BUSY]=1;
    ok=ok && !detach_rx(&r,0,true) && !regs[CLEAR];
    regs[BUSY]=0;
    ok=ok && detach_rx(&r,12,true) && regs[CLEAR]==1 && !regs[BASE] &&
        regs[COUNT]==0x8765000c && !r.next && prepare(&r) && consume(&r);
    kfree(r.mem);
    return ok;
}
