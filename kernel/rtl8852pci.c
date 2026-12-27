/* RTL8852BE, AX FWCMD transport only. Boot idle ROM or use an existing H2C handoff.
   No writes on enumeration. Never reuse an address while DMA may be live. */
#include "wifi.h"
#include "printf.h"
#include "pci.h"
#include "paging.h"
#include "timer.h"
#include "heap.h"
#include "string.h"
#include "rtl8852stage.h"

enum {
    FW=0x1e0, INIT=0x1000, STOP=0x1010, BUSY=0x101c, COUNT=0x1038,
    IDX=0x1080, HIGH=0x10f0, BASE=0x1160, RAM=0x1228,
    CH12=1u<<18, STOP_IO=1u<<20, OTHERS=0xb0f03,
    DEPTH=256, SLOT=2048
};
typedef struct { u16 bytes, flags; u32 address; } descriptor;
_Static_assert(sizeof(descriptor)==8,"AX transmit BD");
typedef struct {
    descriptor ring[DEPTH];
    u8 frame[DEPTH][SLOT];
} storage;
typedef struct {
    storage *mem;
    u16 producer;
    volatile u8 *regs;
    bool simulate;
    const char *error;
} command_queue;

static u32 read_reg(command_queue *q,unsigned reg) {
    return *(volatile u32 *)(q->regs+reg);
}
static void write_reg(command_queue *q,unsigned reg,u32 value) {
    *(volatile u32 *)(q->regs+reg)=value;
}
static void write_half(command_queue *q,unsigned reg,u16 value) {
    *(volatile u16 *)(q->regs+reg)=value;
}
static bool isolated(command_queue *q) {
    u32 stop=read_reg(q,STOP), cfg=read_reg(q,INIT);
    return (stop&(OTHERS|CH12|STOP_IO))==(OTHERS|CH12) &&
        !(read_reg(q,BUSY)&0x7f0f03) && !read_reg(q,HIGH) &&
        (cfg&((1u<<11)|(1u<<13)|8))==(1u<<11) &&
        !read_reg(q,IDX) && !read_reg(q,BASE) && !read_reg(q,BASE+4);
}
static bool configure(command_queue *q) {
    if (!isolated(q)) return false;
    write_half(q,COUNT,DEPTH);
    write_reg(q,RAM,28|(4<<8)|(1<<16));
    write_reg(q,BASE+4,0);
    write_reg(q,BASE,(u32)(u64)q->mem);
    return read_reg(q,BASE)==(u32)(u64)q->mem &&
           (read_reg(q,COUNT)&0xffff)==DEPTH &&
           (read_reg(q,RAM)&0xffffff)==0x1041c;
}
static bool wait_path(command_queue *q,unsigned mask) {
    spin_deadline_t limit;
    spin_deadline_start(&limit,250);
    do {
        u8 f=q->regs[FW];
        if (f==255 || ((f>>5)>=2 && (f>>5)<=5)) return false;
        if (mask ? (f&mask)==mask && (f>>5)<2 : (f>>5)==7) return true;
    } while (!q->simulate && !spin_deadline_passed(&limit));
    return false;
}
/* No reset of a running processor. Only allow the download boot path
   after a caller has selected one trusted NIC image, with DMA disabled.
   Preserve reserved bits and the security policy outside the IDMEM field. */
static bool start_rom(command_queue *q) {
    enum { PLATFORM=0x88, CLOCK=8, MEMORY=0xc00, REASON=0x1e6 };
    if (!isolated(q)) return false;
    if (q->regs[FW]) return wait_path(q,3);
    u32 platform=read_reg(q,PLATFORM),clock=read_reg(q,CLOCK);
    u32 mem=read_reg(q,MEMORY),ctrl=read_reg(q,FW);
    u16 reason=*(volatile u16 *)(q->regs+REASON);
    if ((platform&3)!=1 || (clock&0x4000) || mem==~0u ||
        reason==0xffff || (ctrl&255) || (read_reg(q,4)&0x30300)!=0x30000)
        return false;
    static const u16 mailbox[]={0x1f4,0x1f8,0x160,0x164,0x168,0x16c};
    for (unsigned i=0;i<sizeof mailbox/sizeof mailbox[0];i++)
        write_reg(q,mailbox[i],0);
    write_reg(q,CLOCK,clock|0x4000);
    write_reg(q,FW,ctrl|1);
    write_reg(q,MEMORY,(mem&~0x30000u)|0x20000);
    write_half(q,REASON,reason&~7);
    if ((read_reg(q,MEMORY)&0x30000)!=0x20000 || q->regs[FW]!=1 ||
        !(read_reg(q,CLOCK)&0x4000) || !isolated(q)) return false;
    write_reg(q,PLATFORM,platform|2);
    if (q->simulate) q->regs[FW]|=2;
    return wait_path(q,3);
}

static bool send_frame(void *ctx,unsigned section,const u8 *packet,u32 n) {
    command_queue *q=ctx;
    unsigned i=q->producer;
    /* A complete supported image fits without wrapping. Leave one entry
       empty and keep even completed packets pinned for controller prefetch. */
    if (i>=DEPTH-1 || n<=RTL_DESC || n>SLOT || rtl_word(packet+8)!=n-RTL_DESC ||
        (section==RTL_HEADER)!=(i==0) || rtl_word(packet)!=(i ? 0x1c0000u:0xc0000u))
        return false;
    u32 ptr=read_reg(q,IDX);
    if ((ptr&0xfff)!=i || ((ptr>>16)&0xfff)!=i) return false;
    if (!wait_path(q,i ? 5:3)) { q->error="firmware path not ready"; return false; }
    u8 *buf=q->mem->frame[i];
    memcpy(buf,packet,n);
    q->mem->ring[i]=(descriptor){n,1u<<14,(u32)(u64)buf};
    __sync_synchronize();
    write_half(q,IDX,++q->producer);
    if (q->simulate) write_half(q,IDX+2,q->producer);
    spin_deadline_t deadline;
    spin_deadline_start(&deadline,100);
    do {
        u32 consumer=(read_reg(q,IDX)>>16)&0xfff;
        if (consumer==q->producer) return true;
        if (consumer!=i) break;
    } while (!spin_deadline_passed(&deadline));
    q->error="channel 12 completion failed";
    return false;
}

/* A stopped but owned queue is left alone too. Never enable other
   channels or try to recover a failed transfer by resetting the chip. */
static unsigned claimed;
static u64 loaded_bar;
static pci_dev_t loaded_card;
bool wifi_loaded(const pci_dev_t *d,u64 bar) {
    return bar && loaded_bar==bar && d->bus==loaded_card.bus &&
        d->slot==loaded_card.slot && d->func==loaded_card.func;
}
const char *wifi_submit(const u8 *image,u32 size,unsigned cut) {
    rtl_layout layout;
    if (!rtl_layout_for(image,size,cut,&layout) || !(image[30]&1))
        return "unsupported image";
    pci_dev_t card;
    if (!pci_find(0x10ec,0xb852,&card)) return "card unavailable";
    u8 b=card.bus,s=card.slot,f=card.func;
    u16 pm=pci_find_cap(&card,1);
    if (pm>0xf8 || (pm && (pci_read16(b,s,f,pm+4)&3))) return "PCI function asleep";
    u16 cmd=pci_read16(b,s,f,4);
    if ((cmd&6)!=2) return "requires idle PCI function with memory decoding";
    u32 bar=pci_read32(b,s,f,0x18);
    u64 addr=bar&~15u;
    if ((bar&7)==4) addr|=(u64)pci_read32(b,s,f,0x1c)<<32;
    else if (bar&7) return "invalid BAR2";
    if (addr<0x100000 || (addr&8191) || addr>USER_SPACE_BASE-8192) return "invalid BAR2";
    command_queue q={.regs=paging_map_device(addr,8192)};
    if (!q.regs || ((read_reg(&q,0xf0)>>12)&15)!=cut) return "chip revision changed";
    if (!isolated(&q)) return "PCIe queues not isolated or already owned";
    if (__sync_lock_test_and_set(&claimed,1)) return "transfer already attempted";
    void *pool=kmalloc(sizeof(storage)+4095);
    if (!pool) { __sync_lock_release(&claimed); return "no DMA memory"; }
    u64 start=((u64)pool+4095)&~4095ull;
    bool mapped=start<=0x100000000ull-sizeof(storage);
    for (u64 p=start;mapped && p<start+sizeof(storage);p+=4096)
        mapped=virt_to_phys(p)==p;
    if (!mapped || pci_read16(b,s,f,4)!=cmd || !isolated(&q)) {
        kfree(pool);
        __sync_lock_release(&claimed);
        return "DMA mapping or device state changed";
    }
    if (!start_rom(&q) || pci_read16(b,s,f,4)!=cmd || !isolated(&q)) {
        kfree(pool);
        return "ROM handoff failed, no DMA started. Power cycle before retry";
    }
    /* Once the address is visible keep this allocation until reboot,
       including on timeout or surprise removal. */
    q.mem=(storage *)start;
    memset(q.mem,0,sizeof(storage));
    if (!configure(&q)) return "queue configuration failed";
    u32 stop=read_reg(&q,STOP);
    if ((stop&(OTHERS|CH12|STOP_IO))!=(OTHERS|CH12)) return "DMA isolation lost";
    pci_write16(b,s,f,4,cmd|4);
    bool ok=false;
    if (pci_read16(b,s,f,4)==(cmd|4)) {
        write_reg(&q,STOP,stop&~CH12);
        u8 packet[SLOT];
        if (read_reg(&q,STOP)==(stop&~CH12))
            ok=rtl_stage(image,size,cut,packet,send_frame,&q) && wait_path(&q,0);
    }
    write_reg(&q,STOP,stop);
    spin_deadline_t limit;
    spin_deadline_start(&limit,100);
    while (read_reg(&q,BUSY)&CH12) {
        if (spin_deadline_passed(&limit)) { ok=false; break; }
    }
    pci_write16(b,s,f,4,cmd);
    if (pci_read16(b,s,f,4)!=cmd) return "PCI shutdown not confirmed";
    if (q.error) return q.error;
    if (ok) {
        loaded_card=card;
        __sync_synchronize();
        loaded_bar=addr;
    }
    return ok ? "firmware initialized, RF offline" : "firmware startup not confirmed";
}

/* The physical PHY capability region is separate from the logical map.
   Request only factory calibration bytes, never a programming operation. */
typedef struct { u8 thermal, bias_2g, bias_5g; } trim;
static bool decode_trim(u8 thermal,u8 bias,trim *out) {
    if (thermal==255 || bias==255) return false;
    out->thermal=((thermal&1)<<3)|((thermal>>1)&15);
    out->bias_2g=bias&15;
    out->bias_5g=bias>>4;
    return true;
}
static bool trim_byte(command_queue *q,u16 offset,u8 *v) {
    if (offset<0x5db || offset>0x5e9) return false;
    write_reg(q,0x30,(u32)offset<<16);
    spin_deadline_t deadline;
    spin_deadline_start(&deadline,50);
    do {
        u32 status=read_reg(q,0x30);
        if (status==0xffffffffu) return false;
        if (status&(1u<<29)) {
            if (((status>>16)&0x7ff)!=offset) return false;
            *v=status;
            return true;
        }
    } while (!spin_deadline_passed(&deadline));
    return false;
}
void wifi_trim(void) {
    pci_dev_t d;
    if (!pci_find(0x10ec,0xb852,&d)) { kprintf("No RTL8852BE on PCI\n"); return; }
    u8 b=d.bus,s=d.slot,f=d.func;
    u16 pm=pci_find_cap(&d,1),cmd=pci_read16(b,s,f,4);
    if (pm>0xf8 || (pm && (pci_read16(b,s,f,pm+4)&3)) || (cmd&6)!=2 || claimed) {
        kprintf("Requires an idle, awake card with PCI memory enabled\n"); return;
    }
    u32 bar=pci_read32(b,s,f,0x18);
    u64 addr=bar&~15u;
    if ((bar&7)==4) addr|=(u64)pci_read32(b,s,f,0x1c)<<32;
    else if (bar&7) return;
    if (addr<0x100000 || (addr&8191) || addr>USER_SPACE_BASE-8192) return;
    command_queue q={.regs=paging_map_device(addr,8192)};
    if (!q.regs) return;
    unsigned cut=(read_reg(&q,0xf0)>>12)&15;
    u16 iso=*(volatile u16 *)q.regs;
    u8 gate=q.regs[0xcc];
    if ((cut!=2 && cut!=3) || (iso&0xc100)!=0x100 || (gate&4) ||
        (read_reg(&q,0x38)&0x300) || !(read_reg(&q,4)&(1<<17))) {
        kprintf("Factory trim bank unavailable or busy\n"); return;
    }
    const u16 offsets[]={0x5e9,0x5df,0x5de,0x5dc,0x5db};
    u8 values[5]={0};
    q.regs[0xcc]=gate|4;
    write_half(&q,0,iso|0x4000);
    spin_delay_ms(1);
    write_half(&q,0,iso|0xc000);
    write_half(&q,0,(iso|0xc000)&~0x100);
    bool ok=(*(volatile u16 *)q.regs&0xc100)==0xc000;
    for (unsigned i=0;ok && i<5;i++) ok=trim_byte(&q,offsets[i],&values[i]);
    write_half(&q,0,iso|0xc000);
    write_half(&q,0,iso|0x4000);
    spin_delay_ms(1);
    write_half(&q,0,iso);
    q.regs[0xcc]=gate;
    if (!ok || *(volatile u16 *)q.regs!=iso || q.regs[0xcc]!=gate) {
        kprintf("Trim read or power restoration failed\n"); return;
    }
    kprintf("Factory power calibration marker %s\n",values[0]==0xaa ? "present":"absent");
    for (unsigned i=0;i<2;i++) {
        trim t;
        if (decode_trim(values[1+2*i],values[2+2*i],&t))
            kprintf("Path %u thermal %u PA bias 2G %u 5G %u\n",i,t.thermal,t.bias_2g,t.bias_5g);
        else kprintf("Path %u trim incomplete\n",i);
    }
}

bool wifi_queue_test(void) {
    trim t;
    if (decode_trim(255,0,&t) || decode_trim(0,255,&t) ||
        !decode_trim(7,0x32,&t) || t.thermal!=11 || t.bias_2g!=2 || t.bias_5g!=3) return false;
    u32 regs[0x1230/4]={0};
    storage *mem=kcalloc(sizeof(storage));
    if (!mem) return false;
    command_queue q={.mem=mem,.regs=(volatile u8 *)regs,.simulate=true};
    write_reg(&q,STOP,OTHERS|CH12);
    write_reg(&q,INIT,1<<11);
    write_reg(&q,BUSY,CH12);
    bool ok=!configure(&q);
    write_reg(&q,BUSY,0);
    write_reg(&q,4,0x30000);
    write_reg(&q,0x88,3);
    ok=ok && !start_rom(&q) && !read_reg(&q,8);
    write_reg(&q,0x88,1);
    write_reg(&q,0xc00,0x42010002);
    write_half(&q,0x1e6,0xa5af);
    ok=ok && start_rom(&q) && read_reg(&q,0xc00)==0x42020002 &&
        read_reg(&q,0x88)==3 && read_reg(&q,8)==0x4000 &&
        read_reg(&q,0x1e4)==0xa5a80000 && q.regs[FW]==3 &&
        start_rom(&q) && configure(&q);
    u8 header[32]={[2]=12,[8]=8},data[25]={[2]=28,[8]=1,[24]=99};
    q.regs[FW]=3;
    ok=ok && send_frame(&q,RTL_HEADER,header,sizeof header) &&
        !send_frame(&q,0,data,sizeof data) && q.producer==1;
    q.regs[FW]=7;
    ok=ok && send_frame(&q,0,data,sizeof data) && read_reg(&q,IDX)==0x20002 &&
       mem->ring[1].bytes==25 && mem->ring[1].flags==0x4000 && mem->frame[1][24]==99;
    write_half(&q,IDX+2,1);
    ok=ok && !send_frame(&q,0,data,sizeof data);
    q.regs[FW]=0x60;
    ok=ok && !wait_path(&q,0);
    q.regs[FW]=0xe0;
    ok=ok && wait_path(&q,0);
    kfree(mem);
    return ok;
}
