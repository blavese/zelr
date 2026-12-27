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
       BUSY=3<<24, DONE=1<<26, RF_MASK=0xfffff, SPAN=0x20000 };
typedef struct {
    u32 rf[2][256];
    unsigned commands,stall,rf_writes,drop_write;
    bool timeout;
} model;
typedef struct { volatile u32 *io; model *test; } chip;

static u32 get(chip *c,unsigned offset) { return c->io[offset/4]; }
static void set(chip *c,unsigned offset,u32 v) {
    c->io[offset/4]=v;
    model *m=c->test;
    if (!m) return;
    if (offset==0x1000 && !m->timeout) c->io[offset/4]=v&~8u;
    if (offset==POWER) c->io[POWER/4]=(v|0x20000)&~0x100u;
    if (offset==XTAL && ++m->commands!=m->stall) c->io[XTAL/4]=v&0xffffff;
    if (offset==READ) c->io[STATUS/4]=DONE|m->rf[(v>>8)&1][v&255];
    if (offset==WRITE) {
        if (++m->rf_writes==m->drop_write) return;
        unsigned path=(v>>28)&1,reg=(v>>20)&255;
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

/* Volatile factory trims only. These are not channel power limits.
   Take a snapshot of both paths before changing either one. */
static bool trim_write(chip *c,unsigned i,u32 v) {
    unsigned path=i/2,reg=(i&1) ? 0x60:0x43;
    u32 check;
    return send(c,path,reg,v) && fetch(c,path,reg,&check) && check==v;
}
static const char *rf_trim(chip *c,const u32 *sim) {
    if ((get(c,POWER)&0x30300)!=0x30000 || (get(c,0)&0x3c100)!=0x30100 ||
        (get(c,PLATFORM)&3)!=1 || (get(c,0x1e0)&255) || (get(c,0x1000)&0x2808) ||
        (get(c,0x101c)&0x7f0f03) || (get(c,0xc000)&0x70000000))
        return "requires idle released baseband before firmware";
    u32 old[4],fields[4],next[4];
    if (c->test) memcpy(fields,sim,sizeof fields);
    else if (!wifi_factory_rf(c->io,fields)) return "missing factory trims or OTP read failed";
    for (unsigned i=0;i<4;i++) {
        unsigned path=i/2;
        u32 mode,mask=(i&1) ? 0xff000:0xf0000;
        if (!fetch(c,path,0,&mode) || (mode>>16)!=3 ||
            !fetch(c,path,(i&1) ? 0x60:0x43,&old[i]) || (fields[i]&~mask))
            return "both RF paths must be in receive mode";
        next[i]=(old[i]&~mask)|fields[i];
        if (next[i]==RF_MASK) return "invalid factory trim";
    }
    for (unsigned i=0;i<4;i++) {
        if (old[i]==next[i] || trim_write(c,i,next[i])) continue;
        bool restored=true;
        for (unsigned k=i+1;k;k--)
            if (old[k-1]!=next[k-1] && !trim_write(c,k-1,old[k-1])) restored=false;
        return restored ? "RF trim failed, original settings restored":
                          "RF trim restore failed, power cycle required";
    }
    return 0;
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
    const unsigned regs[]={0x14738,0x14aa4,0x149c0,0x149c4,0x112ac,0x132ac};
    enum { NREG=sizeof regs/sizeof *regs };
    const u32 mask[]={1<<17,1<<17,0xc000007f,0x3f00,0xfff000,0xfff000};
    u32 band=ch<=13 ? 1<<17:0;
    u32 value[]={band,band,compensation(ch),0,0x333000,0x333000},old[NREG];
    for (unsigned i=0;i<NREG;i++) {
        old[i]=get(c,regs[i]);
        if (old[i]==~0u) return "channel registers unavailable";
    }
    unsigned count=0;
    while (count<NREG) {
        unsigned i=count;
        if (!change(c,regs[i],mask[i],value[i])) break;
        count++;
        if ((get(c,regs[i])&mask[i])!=value[i]) goto undo;
    }
    if (count==NREG && current_channel(c)==ch) {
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

/* Receive-only intra-band retune. Both serial and direct views of
   each path must already be configured for 20 MHz in the 2.4 GHz band.
   Do not force synthesizer reset or adjust power if lock fails. */
enum { CHANNEL=0x18, LDO_SELECT=0xb1, FILTER=0xb7, LOCK=0xc5, LATCH=0xcf };
static unsigned mirror(unsigned path) { return 0x1e060+path*4096; }

static bool latch(chip *c,unsigned path) {
    u32 value;
    return fetch(c,path,LATCH,&value) && send(c,path,LATCH,value&~1u) &&
           send(c,path,LATCH,value|1);
}
static bool synth(chip *c,u32 setting) {
    u32 saved,filter,lock;
    if (!fetch(c,0,LDO_SELECT,&saved)) return false;
    bool ok=send(c,0,LDO_SELECT,(saved&~0x1c0u)|64) && send(c,0,CHANNEL,setting);
    spin_deadline_t d;
    spin_deadline_start_us(&d,1000);
    while (ok) {
        if (!fetch(c,0,FILTER,&filter)) { ok=false; break; }
        if (!(filter&256)) break;
        if (spin_deadline_passed(&d)) ok=false;
    }
    if (!send(c,0,LDO_SELECT,saved) || !ok) return false;
    spin_deadline_start_us(&d,1000);
    do {
        if (!fetch(c,0,LOCK,&lock)) return false;
        if (lock&0x8000) return true;
    } while (!spin_deadline_passed(&d));
    return false;
}
static bool program_channel(chip *c,const u32 words[4]) {
    if (!synth(c,words[0]) || !latch(c,0) ||
        !send(c,1,CHANNEL,words[1]) || !latch(c,1)) return false;
    for (unsigned p=0;p<2;p++) {
        unsigned off=mirror(p);
        if (!change(c,off,RF_MASK,words[2+p])) return false;
        spin_deadline_t d;
        spin_deadline_start_us(&d,1);
        while (!spin_deadline_passed(&d)) {}
        if ((get(c,off)&RF_MASK)!=words[2+p] || !latch(c,p)) return false;
    }
    return true;
}
static const char *tune(chip *c,unsigned target,unsigned *matched) {
    if (!target || target>11) return "expected channel 1 through 11";
    if ((get(c,POWER)&0x30300)!=0x30000 || (get(c,0)&0x3c100)!=0x30100 ||
        (get(c,PLATFORM)&3)!=1 || (get(c,0x1e0)&255) ||
        (get(c,0x101c)&0x7f0f03) || (get(c,0x1000)&0x2808))
        return "requires idle MAC and released baseband before firmware";
    unsigned original=current_channel(c);
    if (!original || original>13) return "requires existing 2.4 GHz 20 MHz channel";
    u32 before[4],after[4],mode,lock;
    for (unsigned p=0;p<2;p++) {
        if (!fetch(c,p,0,&mode) || (mode>>16)!=3 ||
            !fetch(c,p,CHANNEL,&before[p])) return "both paths must be receiving";
        before[p+2]=get(c,mirror(p))&RF_MASK;
    }
    if (!fetch(c,0,LOCK,&lock) || !(lock&0x8000)) return "synthesizer unlocked";
    for (unsigned i=0;i<4;i++) {
        if ((before[i]&0x3ffff)!=(0x1c00|original)) return "channel views disagree";
        after[i]=(before[i]&~255u)|target;
    }
    if (original==target) return match_channel(c,matched);
    if (program_channel(c,after) && current_channel(c)==target &&
        !match_channel(c,matched) && *matched==target) return 0;
    if (!program_channel(c,before) || current_channel(c)!=original ||
        match_channel(c,matched)) return "RF restore failed, power cycle required";
    return "retune failed, original channel restored";
}

bool wifi_tune_test(void) {
    void *mem=kcalloc(SPAN);
    if (!mem) return false;
    model m={0};
    chip c={mem,&m};
    set(&c,POWER,0x10000);
    set(&c,PLATFORM,1);
    set(&c,0,0x30100);
    for (unsigned p=0;p<2;p++) {
        m.rf[p][0]=0x30001;
        m.rf[p][CHANNEL]=0x1c01;
        set(&c,mirror(p),0x1c01);
    }
    unsigned ch=0;
    bool ok=tune(&c,6,&ch) && !ch;
    m.rf[0][LOCK]=0x8000;
    m.rf[0][LDO_SELECT]=0x145;
    set(&c,0x149c0,0xc0000000);
    set(&c,0x149c4,0x3f03);
    set(&c,0x112ac,0x80000008);
    ok=ok && tune(&c,12,&ch) && !tune(&c,6,&ch) && ch==6 &&
       m.rf[0][LDO_SELECT]==0x145 && m.rf[1][CHANNEL]==0x1c06 &&
       get(&c,mirror(0))==0x1c06 && get(&c,mirror(1))==0x1c06 &&
       get(&c,0x149c0)==108 && get(&c,0x149c4)==3 &&
       get(&c,0x112ac)==0x80333008 && get(&c,0x132ac)==0x333000;
    m.rf[1][0]=0x20000;
    ok=ok && tune(&c,11,&ch) && current_channel(&c)==6;
    kfree(mem);
    return ok;
}

/* Split 32 internal descriptor slots between four access categories,
   management, high priority and commands. Only run on isolated cold DMA. */
static bool descriptor_ram(chip *c) {
    if ((get(c,0x1010)&0xf0f03)!=0xf0f03 || (get(c,0x101c)&0x7f0f03) ||
        (get(c,0x1000)&0x2808)) return false;
    /* Command channel 12 follows channel 9 in this register bank. */
    static const unsigned regs[]={0x1200,0x1204,0x1208,0x120c,0x1220,0x1224,0x1228};
    unsigned start=0;
    for (unsigned i=0;i<7;i++) {
        unsigned reg=regs[i],slots=i<4 ? 5:4;
        u32 allocation=start|(slots<<8)|((i<4 ? 2u:1u)<<16);
        if (!change(c,reg,0xffffff,allocation) ||
            (get(c,reg)&0xffffff)!=allocation) return false;
        start+=slots;
    }
    return change(c,0x1000,0,8) && wait_bits(c,0x1000,8,0,2000);
}

/* Prepare the download partition, not the larger station allocation.
   The 192 KiB FIFO begins with 1024 64-byte WDE pages. The PLE starts
   at 8 * 8 KiB and has 64 linked 128-byte pages for command traffic.
   Bus mastering stays off and every queue stays stopped here. */
static const char *prepare_download(chip *c) {
    enum { CFG=0x1000, STOP=0x1010, ALL=0xf0f03, DMA=0x101c,
           FUNC=0x8400, CLOCK=0x8404, ENGINES=(1<<26)|(1<<23),
           HOST=(3<<29)|(1<<22)|(1<<18), FLOW=0x8a00 };
    if ((get(c,POWER)&0x30300)!=0x30000 || (get(c,PLATFORM)&3)!=1 ||
        (get(c,0x1e0)&255) || (get(c,8)&0x4000) || (get(c,DMA)&0x7f0f03) ||
        (get(c,CFG)&0x2808) || get(c,0x10f0) || get(c,0x10f4) ||
        get(c,FUNC) || get(c,CLOCK) || (get(c,FLOW)&9))
        return "requires cold, idle MAC without firmware";
    static const u8 queues[]={0,1,2,3,4,5,10,11,12};
    for (unsigned i=0;i<sizeof queues;i++) {
        unsigned n=queues[i];
        if (get(c,0x1050+4*n) || get(c,0x1100+8*n) || get(c,0x1104+8*n))
            return "PCIe ring already owned";
    }
    if (!change(c,STOP,0,ALL) || (get(c,STOP)&ALL)!=ALL ||
        (get(c,DMA)&0x7f0f03)) return "PCIe isolation failed";
    set(c,FUNC,HOST);
    set(c,CLOCK,(1<<18)|ENGINES);
    if ((get(c,FUNC)&HOST)!=HOST || (get(c,CLOCK)&ENGINES)!=ENGINES)
        return "packet clocks unavailable";
    if (!change(c,0x8c08,0x1fff3f03,0) ||
        !change(c,0x9008,0x1fff3f03,(64<<16)|(8<<8)|1))
        return "FIFO partition unavailable";
    set(c,0x8c40,0);
    set(c,0x8c44,48); /* reserve the station WCPU minimum */
    set(c,0x8c4c,0);
    set(c,0x8c50,0);
    for (unsigned i=0;i<=10;i++) {
        unsigned pages=i==2 ? 16 : i==3 ? 48:0;
        set(c,0x9040+4*i,pages*0x10001u);
    }
    set(c,FUNC,HOST|ENGINES);
    if (!wait_bits(c,0x8d00,3,3,2000) || !wait_bits(c,0x9100,3,3,2000)) {
        set(c,FUNC,HOST);
        return "packet memory timeout, power cycle before retry";
    }
    set(c,0x8a04,40<<16);
    if (!change(c,FLOW,0xc09,8) || (get(c,FLOW)&0xc09)!=8 ||
        get(c,0x8a04)!=(40<<16)) return "command page allocation failed";
    if (!descriptor_ram(c)) return "PCIe descriptor RAM failed, power cycle required";
    if (!change(c,CFG,0,0x820) || !change(c,STOP,1<<20,0) ||
        (get(c,CFG)&0x2828)!=0x820 || (get(c,STOP)&0x1f0f03)!=ALL ||
        (get(c,DMA)&0x7f0f03)) return "PCIe TX engine unavailable";
    return 0;
}

/* Move from the temporary command-only partition to single-channel
   PCIe station queues. Keep the RF transmitter and PCI bus master off.
   Offsets are BAR2-relative. Page counts are chip-specific, not bytes. */
static const char *station_memory(chip *c) {
    enum { FUNC=0x8400, CLOCK=0x8404, FLOW=0x8a00, DLE=(1<<26)|(1<<23),
           STOP=0x1010, BUSY_DMA=0x101c, CURSOR=0x1080 };
    static const struct {u16 minimum,maximum;} packet[]={
        {147,147}, {0,0}, {16,16}, {20,20}, {17,157}, {13,13},
        {89,229}, {0,0}, {32,172}, {14,14}, {8,24}
    };
    static const unsigned desc[]={446,48,0,0,16};
    u32 cursor=get(c,CURSOR);
    if ((get(c,0x1e0)&255)==255 || (get(c,0x1e0)&0xe1)!=0xe0 ||
        (get(c,PLATFORM)&3)!=3 || (get(c,POWER)&0x30300)!=0x30000 ||
        (get(c,STOP)&0x1f0f03)!=0xf0f03 || (get(c,BUSY_DMA)&0x7f0f03) ||
        (get(c,0x1000)&0x2808)!=0x800 || (get(c,FLOW)&9)!=8 ||
        !(cursor&0xfff) || (cursor&0xfff)>=256 ||
        (cursor&0xfff)!=((cursor>>16)&0xfff) ||
        (get(c,0x9008)&0x1fff3f03)!=0x400801 ||
        (get(c,0x8c08)&0x1fff3f03) || get(c,0x1100) || get(c,0x1108))
        return "requires completed firmware transfer and unused RX rings";
    /* Shut off host page requests before replacing the allocation.
       The station has 510 linked descriptor pages and 496 packet pages.
       The packet region begins on 8 KiB boundary number four. */
    if (!change(c,FLOW,9,0) || (get(c,FLOW)&9)) return "page requests busy";
    const u32 functions=0xfffd0000u&~DLE;
    const u32 clocks=0x0b1f0000u;
    set(c,FUNC,functions);
    set(c,CLOCK,clocks|DLE);
    if ((get(c,FUNC)&DLE) || (get(c,CLOCK)&DLE)!=DLE ||
        !change(c,0x8c08,0x1fff3f03,510u<<16) ||
        !change(c,0x9008,0x1fff3f03,(496u<<16)|(4<<8)|1))
        return "station memory unavailable, power cycle required";
    for (unsigned i=0;i<5;i++)
        if (i!=2) set(c,0x8c40+4*i,desc[i]*0x10001u);
    for (unsigned i=0;i<11;i++)
        set(c,0x9040+4*i,packet[i].minimum|((u32)packet[i].maximum<<16));
    set(c,FUNC,functions|DLE);
    if (!wait_bits(c,0x8d00,3,3,2000) || !wait_bits(c,0x9100,3,3,2000) ||
        (get(c,0x8c08)&0x1fff3f03)!=(510u<<16) ||
        (get(c,0x9008)&0x1fff3f03)!=0x1f00401 ||
        (get(c,BUSY_DMA)&0x7f0f03)) return "station FIFO failed, power cycle required";
    /* Host channels 0-3 carry traffic, 8 and 9 carry management and
       priority frames. The other channels have no page entitlement. */
    for (unsigned i=0;i<12;i++) {
        u32 pages=i<2 ? (341<<16)|5 : i<4 || i==8 || i==9 ? (342<<16)|4 : 0;
        set(c,0x8a10+4*i,pages);
    }
    set(c,0x8a90,446);
    set(c,0x8a94,446);
    set(c,0x8aa0,0);
    set(c,0x8aa4,0);
    set(c,0x8a04,(40<<16)|2);
    if (!change(c,FLOW,0xfff,0x19) || (get(c,FLOW)&0xfff)!=0x19 ||
        get(c,0x8a94)!=446 || get(c,0x8a04)!=0x280002 ||
        (get(c,STOP)&0x1f0f03)!=0xf0f03) return "flow control failed, power cycle required";
    return 0;
}

bool wifi_station_test(void) {
    void *mem=kcalloc(SPAN);
    if (!mem) return false;
    model m={0};
    chip c={mem,&m};
    set(&c,POWER,0x10000);
    set(&c,PLATFORM,1);
    set(&c,0x8d00,3);
    set(&c,0x9100,3);
    bool ok=!prepare_download(&c) && station_memory(&c);
    set(&c,0x1e0,0xe0);
    set(&c,PLATFORM,3);
    set(&c,0x1080,0x10002);
    ok=ok && station_memory(&c) && get(&c,0x8a00)==8;
    set(&c,0x1080,0x20002);
    set(&c,0x101c,1);
    ok=ok && station_memory(&c) && get(&c,0x9008)==0x400801;
    set(&c,0x101c,0);
    ok=ok && !station_memory(&c) && get(&c,0x8c40)==0x1be01be &&
        get(&c,0x9058)==0xe50059 && get(&c,0x8a30)==0x1560004 &&
        get(&c,0x8a20)==0 && get(&c,0x8a00)==0x19 && station_memory(&c);
    kfree(mem);
    return ok;
}

bool wifi_buffer_test(void) {
    u32 *mem=kcalloc(SPAN);
    if (!mem) return false;
    model m={0};
    chip c={mem,&m};
    set(&c,POWER,0x10000);
    set(&c,PLATFORM,1);
    set(&c,0x1150,4096);
    bool ok=prepare_download(&c) && !get(&c,0x1010);
    set(&c,0x1150,0);
    set(&c,0x8d00,3);
    ok=ok && prepare_download(&c) && !(get(&c,0x1000)&0x800) &&
        !get(&c,0x8a00);
    set(&c,0x8400,0);
    set(&c,0x8404,0);
    set(&c,0x9100,3);
    ok=ok && !prepare_download(&c) && get(&c,0x9008)==0x400801 &&
        get(&c,0x9048)==0x100010 && get(&c,0x904c)==0x300030 &&
        get(&c,0x8a00)==8 && get(&c,0x1010)==0xf0f03 &&
        get(&c,0x1000)==0x820 && prepare_download(&c) &&
        get(&c,0x1200)==0x20500 && get(&c,0x120c)==0x2050f &&
        get(&c,0x1220)==0x10414 && get(&c,0x1224)==0x10418 &&
        get(&c,0x1228)==0x1041c && !get(&c,0x1230) && !descriptor_ram(&c);
    set(&c,0x1000,0);
    m.timeout=true;
    ok=ok && !descriptor_ram(&c) && get(&c,0x1000)==8;
    kfree(mem);
    return ok;
}

/* With decoding disabled, size the low BAR before reaching into the
   extended PHY window. Preserve both address and command on exit. */
static u64 station_bar;
bool wifi_station_ready(u64 addr) { return addr && addr==station_bar; }
bool wifi_loaded(const pci_dev_t *d,u64 bar);
static void run_radio(enum wifi_action action,unsigned channel) {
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
    if (action==WIFI_STATION && !wifi_loaded(&d,addr)) {
        kprintf("Requires trusted firmware on this RTL8852BE\n");
        return;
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
                    if (action==WIFI_STATION) error=station_memory(&c);
                    if (action==WIFI_TUNE) error=tune(&c,channel,&matched);
                    if (action==WIFI_PREPARE) error=prepare_download(&c);
                    if (action==WIFI_START) error=cold(&c);
                    if (action==WIFI_BASEBAND) error=baseband(&c);
                    if (action==WIFI_MATCH) error=match_channel(&c,&matched);
                    if (action==WIFI_RF_TRIM) error=rf_trim(&c,0);
                    if (action==WIFI_CALIBRATE) error=calibrate(&c,paths);
                }
            }
        }
    }
    /* Keep BAR decoding on only for an explicit successful handoff.
       The loader still requires a separate trusted file selection. */
    if (!error && action==WIFI_PREPARE) cmd|=2;
    pci_write16(b,s,f,4,cmd);
    if (pci_read16(b,s,f,4)!=cmd) error="PCI restore failed";
    if (!error && action==WIFI_STATION) station_bar=addr;
    if (error) kprintf("RTL8852BE  %s\n",error);
    else if (action==WIFI_STATION) kprintf("Station packet buffers configured, radio offline\n");
    else if (action==WIFI_PREPARE) kprintf("Firmware packet memory ready, bus mastering off\n");
    else if (action==WIFI_TUNE) kprintf("RF locked to channel %u, receive only, offline\n",matched);
    else if (action==WIFI_MATCH) kprintf("Baseband matched RF channel %u (20 MHz), offline\n",matched);
    else if (action==WIFI_BASEBAND) kprintf("Baseband resets released, PHY tables still required\n");
    else if (action==WIFI_RF_TRIM) kprintf("Both factory thermal and PA trims verified. TX disabled.\n");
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
    const u32 fields[]={0xb0000,0x32000,0x50000,0x76000};
    ok=ok && rf_trim(&c,fields);
    m.rf[0][0]=m.rf[1][0]=0x30001;
    m.rf[0][0x60]=0xabc; m.rf[1][0x43]=0x1234;
    m.drop_write=m.rf_writes+4;
    ok=ok && rf_trim(&c,fields) && !m.rf[0][0x43] && m.rf[0][0x60]==0xabc &&
        m.rf[1][0x43]==0x1234 && !m.rf[1][0x60] && !rf_trim(&c,fields) &&
        m.rf[0][0x43]==0xb0000 && m.rf[0][0x60]==0x32abc &&
        m.rf[1][0x43]==0x51234 && m.rf[1][0x60]==0x76000;
    m.rf[0][0]=m.rf[1][0]=0x10001;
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

void wifi_radio(enum wifi_action action) { run_radio(action,0); }
void wifi_tune(unsigned channel) { run_radio(WIFI_TUNE,channel); }
