/* RTL8852BE, explicit diagnostics only. Never start a transmitter or DMA.
   AX register offsets are relative to BAR2, PHY registers start at 64 KiB. */
#include "wifi.h"
#include "pci.h"
#include "paging.h"
#include "timer.h"
#include "printf.h"
#include "heap.h"
#include "string.h"

enum { POWER=4, PAD=0x18, LDO=0x20, PLATFORM=0x88, GATE=0xcc,
       XTAL=0x270, WRITE=0x10370, READ=0x10378, STATUS=0x1174c,
       BUSY=3<<24, DONE=1<<26, RF_MASK=0xfffff, SPAN=0x15000 };
typedef struct {
    u32 rf[2][32];
    unsigned commands,stall;
    bool timeout;
} model;
typedef struct { volatile u32 *io; model *test; } chip;

static u32 get(chip *c,unsigned offset) { return c->io[offset/4]; }
static void set(chip *c,unsigned offset,u32 v) {
    c->io[offset/4]=v;
    model *m=c->test;
    if (!m) return;
    if (offset==POWER) c->io[POWER/4]=(v|0x20000)&~0x100u;
    if (offset==XTAL && ++m->commands!=m->stall) c->io[XTAL/4]=v&0xffffff;
    if (offset==READ) c->io[STATUS/4]=DONE|m->rf[(v>>8)&1][v&31];
    if (offset==WRITE) {
        unsigned path=(v>>28)&1,reg=(v>>20)&31;
        m->rf[path][reg]=v&RF_MASK;
        if (reg==27 && (v&RF_MASK)==0x240 && !m->timeout) {
            m->rf[path][28]=8;
            m->rf[path][27]=(12+path)<<10;
        }
    }
}
static bool change(chip *c,unsigned offset,u32 mask,u32 value) {
    u32 old=get(c,offset);
    if (old==~0u) return false;
    set(c,offset,(old&~mask)|value);
    return true;
}
static bool wait_bits(chip *c,unsigned offset,u32 mask,u32 want,unsigned us) {
    spin_deadline_t limit;
    spin_deadline_start_us(&limit,us);
    do {
        u32 v=get(c,offset);
        if (v==~0u) return false;
        if ((v&mask)==want) return true;
    } while (!c->test && !spin_deadline_passed(&limit));
    return false;
}

static const char *cold(chip *c) {
    /* Do not pulse platform reset on a warm or transitioning chip. */
    if ((get(c,POWER)&0x10300) || (get(c,0x1e0)&255) ||
        (get(c,XTAL)>>31) || (get(c,GATE)&4)) return "not idle or already powered";
    if (!change(c,POWER,0x1800,0) || !change(c,POWER,0,0x40000) ||
        !change(c,0x90,0,2) || !change(c,POWER,0x8000,0) ||
        !change(c,POWER,0x400,0) || !wait_bits(c,POWER,0x20000,0x20000,20000))
        return "system power not ready";
    if (!change(c,LDO,0,1<<23) || !wait_bits(c,LDO,1<<23,1<<23,20000))
        return "analog supply not ready";
    if (!change(c,0x400,0x33,0x31) || !change(c,POWER,0,0x10000) ||
        !change(c,POWER,0,0x100) || !wait_bits(c,POWER,0x100,0,20000))
        return "MAC start timed out";
    volatile u8 *enable=(volatile u8 *)c->io+PLATFORM;
    for (unsigned i=0;i<5;i++) {
        u8 value=*enable;
        if (value==255) return "platform inaccessible";
        *enable=(value&~1)|(!(i&1));
    }
    if (!change(c,0x70,1<<12,0) || !change(c,PAD,0,64)) return "pad power failed";
    static const struct {u8 address,mask,data;} sequence[]={
        {0x90,64,64},{0x90,32,32},{0x90,4,4},{0x90,8,8},
        {0x90,16,0},{0x90,1,1},{0x90,2,2},{0x90,128,0},
        {0xa1,2,0},{0x24,112,0},{0x26,15,0}
    };
    for (unsigned i=0;i<sizeof sequence/sizeof sequence[0];i++) {
        if (i==1 && !change(c,PAD,0,32)) return "RF pad inaccessible";
        set(c,XTAL,0x80000000u|(sequence[i].mask<<16)|
            (sequence[i].data<<8)|sequence[i].address);
        if (!wait_bits(c,XTAL,0x80000000u,0,50000)) return "crystal interface timeout";
    }
    if (!change(c,GATE,0,4)) return "isolation gate inaccessible";
    bool ok=change(c,0,0,256) && change(c,0,0x8000,0);
    if (ok) { spin_delay_ms(1); ok=change(c,0,0x4000,0); }
    if (!change(c,GATE,4,0) || !ok || (get(c,GATE)&4) ||
        (get(c,0)&0xc100)!=256) return "isolation failed";
    return 0;
}

/* Release both baseband resets on an idle MAC. This prepares register
   access only. No channel, gain or transmit power tables are inferred. */
static const char *baseband(chip *c) {
    enum { SUPPLY=0x200, RF=0x2f0, CYCLE=0x8040, AFE=1<<17 };
    volatile u8 *bytes=(volatile u8 *)c->io;
    if ((get(c,POWER)&0x30300)!=0x30000 || (get(c,0)&0x3c100)!=0x100 ||
        (get(c,PLATFORM)&3)!=1 || (get(c,0x1e0)&255) ||
        (get(c,0x101c)&0x7f0f03) || (get(c,XTAL)>>31))
        return "requires idle MAC with both baseband resets asserted";
    u32 supply=get(c,SUPPLY),rf=get(c,RF);
    if (supply==~0u || rf==~0u) return "baseband controls unavailable";
    u8 reset=bytes[2];
    bytes[2]=reset|3;
    bool ok=(bytes[2]&3)==3 && change(c,SUPPLY,3<<17,AFE) &&
        change(c,RF,0,AFE) && change(c,RF,AFE,0) && change(c,RF,0,AFE);
    for (unsigned path=0;ok && path<2;path++) {
        set(c,XTAL,0x80ffc780u+path);
        ok=wait_bits(c,XTAL,0x80000000u,0,50000);
    }
    if (ok) {
        bytes[CYCLE]=14;
        if (bytes[CYCLE]==14 && wait_bits(c,STATUS,BUSY,0,1000)) return 0;
    }
    /* A crystal command can still be in flight. Do not issue another. */
    if (get(c,POWER)!=~0u) {
        change(c,RF,AFE,rf&AFE);
        bytes[2]=reset;
        change(c,SUPPLY,3<<17,supply&(3<<17));
    }
    return "baseband startup failed, power cycle required";
}

static bool fetch(chip *c,unsigned path,unsigned reg,u32 *value) {
    if (!wait_bits(c,STATUS,BUSY,0,30) ||
        !change(c,READ,0x7ff,(path<<8)|reg)) return false;
    spin_deadline_t d;
    spin_deadline_start_us(&d,2);
    while (!spin_deadline_passed(&d)) {}
    if (!wait_bits(c,STATUS,BUSY|DONE,DONE,30)) return false;
    *value=get(c,STATUS)&RF_MASK;
    return *value!=RF_MASK;
}
static bool send(chip *c,unsigned path,unsigned reg,u32 value) {
    if (!wait_bits(c,STATUS,BUSY,0,30)) return false;
    set(c,WRITE,(path<<28)|(reg<<20)|value);
    return wait_bits(c,STATUS,BUSY,0,30);
}

typedef struct { u32 mode,reset,control,result; } saved_rf;
static bool measure(chip *c,unsigned path,saved_rf *r) {
    if (!send(c,path,5,r->reset&~1u) ||
        !send(c,path,0,(r->mode&0xffff)|0x30000) ||
        !send(c,path,27,0x240)) return false;
    spin_deadline_t d;
    spin_deadline_start_us(&d,30);
    do {
        u32 status,trim;
        if (!fetch(c,path,28,&status)) return false;
        if (status&8) {
            if (!fetch(c,path,27,&trim)) return false;
            r->result=(trim>>10)&31;
            return send(c,path,27,r->result) && fetch(c,path,27,&trim) &&
                   (trim&31)==r->result;
        }
    } while (!spin_deadline_passed(&d));
    return false;
}
static const char *calibrate(chip *c,saved_rf *r) {
    if ((get(c,POWER)&0x30300)!=0x30000 || (get(c,0)&0x3c100)!=0x30100 ||
        (get(c,0x1e0)&255) || (get(c,0x101c)&0x7f0f03))
        return "requires idle powered MAC and released baseband";
    for (unsigned p=0;p<2;p++) {
        if (!fetch(c,p,0,&r[p].mode) || !r[p].mode ||
            (r[p].mode>>16)>3 || (r[p].mode>>16)==2 ||
            !fetch(c,p,5,&r[p].reset) || !fetch(c,p,27,&r[p].control) ||
            r[p].control==0x240) return "RF unavailable or busy";
    }
    for (unsigned p=0;p<2;p++) {
        bool ok=measure(c,p,r+p);
        bool mode=send(c,p,0,r[p].mode);
        bool reset=send(c,p,5,r[p].reset);
        if (!ok || !mode || !reset) {
            bool restored=mode && reset;
            for (unsigned j=0;j<=p;j++)
                if (!send(c,j,27,r[j].control)) restored=false;
            if (!restored) return "RF restore incomplete, power cycle required";
            return p ? "path B calibration failed" : "path A calibration failed";
        }
    }
    return 0;
}

/* Match the baseband to a stable 20 MHz channel already selected on
   both synthesizers. Do not guess a regulatory plan or retune an LO. */
static unsigned compensation(unsigned ch) {
    if (ch>=1 && ch<=13)
        return ch==1 ? 109 : ch<=6 ? 108 : ch<=10 ? 107 : 106;
    if (ch>=36 && ch<=64 && !(ch%4))
        return ch==36 ? 51 : ch<=56 ? 50:49;
    if (ch>=100 && ch<=144 && !(ch%4))
        return ch==100 ? 48 : ch<=124 ? 47:46;
    if (ch>=149 && ch<=177 && ch%4==1) return ch==149 ? 46:45;
    return 0;
}
static unsigned current_channel(chip *c) {
    u32 a,b;
    if (!fetch(c,0,24,&a) || !fetch(c,1,24,&b) || ((a^b)&0x31fff)) return 0;
    unsigned ch=a&255;
    if ((a&0x31f00)!=(ch<=13 ? 0x1c00u:0x11d00u)) return 0;
    return compensation(ch) ? ch:0;
}
static const char *match_channel(chip *c,unsigned *matched) {
    if ((get(c,POWER)&0x30300)!=0x30000 || (get(c,0)&0x3c100)!=0x30100 ||
        (get(c,0x1e0)&255) || (get(c,0x101c)&0x7f0f03))
        return "requires idle released baseband";
    unsigned ch=current_channel(c);
    if (!ch) return "RF paths disagree or unsupported band or width";
    const unsigned regs[]={0x14738,0x14aa4,0x149c0};
    const u32 mask[]={1<<17,1<<17,127};
    u32 band=ch<=13 ? 1<<17:0;
    u32 value[]={band,band,compensation(ch)},old[3];
    for (unsigned i=0;i<3;i++) {
        old[i]=get(c,regs[i]);
        if (old[i]==~0u) return "channel registers unavailable";
    }
    unsigned count=0;
    while (count<3) {
        unsigned i=count;
        if (!change(c,regs[i],mask[i],value[i])) break;
        count++;
        if ((get(c,regs[i])&mask[i])!=value[i]) goto undo;
    }
    if (count==3 && current_channel(c)==ch) {
        *matched=ch;
        return 0;
    }
undo:
    while (count) {
        unsigned i=--count;
        change(c,regs[i],mask[i],old[i]&mask[i]);
    }
    return "channel unstable, power cycle required";
}

/* With decoding disabled, size the low BAR before reaching into the
   extended PHY window. Preserve both address and command on exit. */
void wifi_radio(enum wifi_action action) {
    pci_dev_t d;
    if (!pci_find(0x10ec,0xb852,&d)) { kprintf("No RTL8852BE\n"); return; }
    u8 b=d.bus,s=d.slot,f=d.func;
    u16 pm=pci_find_cap(&d,1),cmd=pci_read16(b,s,f,4);
    if (pm>0xf8 || (pm && (pci_read16(b,s,f,pm+4)&3)) || (cmd&4)) {
        kprintf("Requires idle D0 function, try wifi wake\n"); return;
    }
    u32 low=pci_read32(b,s,f,0x18);
    u64 addr=low&~15u;
    if ((low&7)==4) addr|=(u64)pci_read32(b,s,f,0x1c)<<32;
    else if (low&7) addr=0;
    if (addr<0x100000 || addr>USER_SPACE_BASE-SPAN || (addr&4095) ||
        pci_read32(b,s,f,0)!=0xb85210ec || pci_read16(b,s,f,4)!=cmd) {
        kprintf("Invalid PCI mapping\n"); return;
    }
    const char *error="BAR2 unavailable";
    saved_rf paths[2]={0};
    unsigned matched=0;
    u32 size=action==WIFI_START ? 4096 : SPAN;
    pci_write16(b,s,f,4,cmd&~2);
    if (pci_read16(b,s,f,4)==(cmd&~2)) {
        pci_write32(b,s,f,0x18,~0u);
        u32 span=0u-(pci_read32(b,s,f,0x18)&~15u);
        pci_write32(b,s,f,0x18,low);
        if (pci_read32(b,s,f,0x18)!=low) {
            kprintf("BAR2 restore failed, decoding left off\n"); return;
        }
        if (span>=size && !(span&(span-1)) && !(addr&(span-1))) {
            chip c={.io=paging_map_device(addr,size)};
            pci_write16(b,s,f,4,cmd|2);
            if (c.io && pci_read16(b,s,f,4)==(cmd|2)) {
                unsigned cut=(get(&c,0xf0)>>12)&15;
                error="unsupported chip revision";
                if (cut==2 || cut==3) {
                    if (action==WIFI_START) error=cold(&c);
                    if (action==WIFI_BASEBAND) error=baseband(&c);
                    if (action==WIFI_MATCH) error=match_channel(&c,&matched);
                    if (action==WIFI_CALIBRATE) error=calibrate(&c,paths);
                }
            }
        }
    }
    pci_write16(b,s,f,4,cmd);
    if (pci_read16(b,s,f,4)!=cmd) error="PCI restore failed";
    if (error) kprintf("RTL8852BE  %s\n",error);
    else if (action==WIFI_MATCH) kprintf("Baseband matched RF channel %u (20 MHz), offline\n",matched);
    else if (action==WIFI_BASEBAND) kprintf("Baseband resets released, PHY tables still required\n");
    else if (action==WIFI_CALIBRATE) kprintf("Receive RC codes A %u B %u, offline\n",paths[0].result,paths[1].result);
    else kprintf("MAC power sequence complete, firmware and baseband still required\n");
}

bool wifi_radio_test(void) {
    void *mem=kmalloc(SPAN);
    if (!mem) return false;
    model m={0};
    chip c={mem,&m};
    saved_rf r[2]={0};
    memset(mem,0,SPAN);
    set(&c,0,0xc000);
    bool ok=!cold(&c) && m.commands==11 && get(&c,PAD)==96 &&
            !get(&c,GATE) && cold(&c) && calibrate(&c,r);
    ok=ok && !baseband(&c) && get(&c,0)==0x30100 && baseband(&c) &&
        m.commands==13 && get(&c,0x8040)==14 && get(&c,0x2f0)==(1<<17);
    for (int i=0;i<2;i++) {
        m.rf[i][0]=0x10001;
        m.rf[i][5]=7;
    }
    ok=ok && !calibrate(&c,r) && m.rf[0][27]==12 && m.rf[1][27]==13 &&
        m.rf[0][5]==7 && m.rf[1][0]==0x10001;
    unsigned matched=0;
    m.rf[0][24]=0x1c06;
    m.rf[1][24]=0x1c01;
    ok=ok && match_channel(&c,&matched) && !get(&c,0x149c0);
    m.rf[1][24]=0x1c06;
    ok=ok && !match_channel(&c,&matched) && matched==6 &&
        get(&c,0x149c0)==108 && get(&c,0x14738)==(1<<17);
    m.rf[0][24]=m.rf[1][24]=0x11d24;
    ok=ok && !match_channel(&c,&matched) && matched==36 &&
        get(&c,0x149c0)==51 && !get(&c,0x14aa4);
    m.timeout=true;
    m.rf[1][28]=0;
    m.rf[0][27]=6;
    ok=ok && calibrate(&c,r) && m.rf[0][27]==6 && m.rf[1][27]==13 &&
       m.rf[1][5]==7 && m.rf[1][0]==0x10001;
    memset(mem,0,SPAN);
    m.stall=m.commands+2;
    ok=ok && cold(&c) && m.commands==m.stall && !get(&c,GATE);
    memset(mem,0,SPAN);
    set(&c,POWER,0x10000);
    set(&c,PLATFORM,1);
    set(&c,0,0x100);
    m.stall=m.commands+2;
    ok=ok && baseband(&c) && m.commands==m.stall && get(&c,0)==0x100 &&
       !get(&c,0x200) && !get(&c,0x2f0);
    kfree(mem);
    return ok;
}
