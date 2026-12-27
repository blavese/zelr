/* USB Bluetooth Classic HCI. Outgoing, non-bonding Numeric Comparison.
 * No keys leave the event handler. Profiles and LE use different protocols. */
#include "bt.h"
#include "xhci.h"
#include "heap.h"
#include "timer.h"
#include "string.h"
#include "printf.h"

enum phase { OFF, IDLE, RESET, MASK, SIMPLE, SCAN, READY, CONNECT, AUTH,
             CHECK, APPROVED, ENCRYPT, ONLINE, CLOSING, FAILED };
enum { PEERS=8, EVENTS=16 };
typedef struct {
    enum phase state;
    u8 peer[PEERS][6], count, selected;
    u16 handle;
    u32 number;
    bool comparable, authenticated;
    u64 deadline;
    const char *error;
    bool (*send)(u16, const u8 *, u8);
} client;
static client radio;
static u8 slot, endpoint, packet_size;
static u8 *dma;
static struct { u8 data[257]; } queue[EVENTS];
static volatile u32 head, tail;
static volatile bool overflow;
static unsigned partial;

static u16 word(const u8 *p) { return p[0] | ((u16)p[1]<<8); }
static void wipe(void *p, unsigned n) {
    volatile u8 *b=p;
    while (n--) *b++=0;
}

static bool send_usb(u16 op, const u8 *args, u8 n) {
    if (!slot || n>60) return false;
    u8 *buf=dma+128;
    buf[0]=op; buf[1]=op>>8; buf[2]=n;
    if (n) memcpy(buf+3,args,n);
    usb_setup_t setup={0x20,0,0,0,n+3};
    return xhci_control(slot,&setup,buf,n+3);
}

static void step(client *c, enum phase state, unsigned seconds) {
    c->state=state;
    c->deadline=seconds ? timer_ticks()+(u64)seconds*timer_hz() : 0;
}
static void fail(client *c, const char *why) {
    c->error=why;
    step(c,FAILED,0);
    if (c->handle!=0xffff) {
        u8 p[]={c->handle,c->handle>>8,0x13};
        c->send(0x0406,p,3);
        c->handle=0xffff;
    }
}
static void issue(client *c,u16 op,const u8 *p,u8 n) {
    if (!c->send(op,p,n)) fail(c,"USB command failed");
}
static bool same(client *c,const u8 *addr) {
    return c->selected<c->count && !memcmp(addr,c->peer[c->selected],6);
}
static void remember(client *c,const u8 *addr) {
    for (int i=0;i<c->count;i++) if (!memcmp(addr,c->peer[i],6)) return;
    if (c->count<PEERS) memcpy(c->peer[c->count++],addr,6);
}
static void event(client *c,const u8 *e,unsigned size) {
    if (size<2 || e[1]+2u!=size) return;
    unsigned n=e[1];
    const u8 *p=e+2;
    u8 args[13]={0};
    switch (e[0]) {
    case 0x0e: { /* Command complete */
        if (n<4) return;
        u16 op=word(p+1);
        if (p[3]) { fail(c,"Controller rejected command"); return; }
        if (c->state==RESET && op==0x0c03) {
            /* Core events and Secure Simple Pairing notifications. */
            const u8 mask[]={0xff,0xff,0xfb,0xff,0x07,0xf8,0xbf,0x3d};
            step(c,MASK,4); issue(c,0x0c01,mask,8);
        } else if (c->state==MASK && op==0x0c01) {
            step(c,SIMPLE,4); args[0]=1; issue(c,0x0c56,args,1);
        } else if (c->state==SIMPLE && op==0x0c56) {
            const u8 inquiry[]={0x33,0x8b,0x9e,6,PEERS};
            step(c,SCAN,12); issue(c,0x0401,inquiry,5);
        }
        break;
    }
    case 0x0f:
        if (n>=4 && p[0]) fail(c,"Controller refused operation");
        break;
    case 0x02: /* inquiry results */
    case 0x22:
    case 0x2f:
        if (c->state!=SCAN || !n || !p[0]) return;
        if (e[0]==0x2f) {
            if (n==255 && p[0]==1) remember(c,p+1);
        } else if (n==1+14u*p[0]) {
            for (int i=0;i<p[0];i++) remember(c,p+1+14*i);
        }
        break;
    case 1:
        if (c->state==SCAN && n==1) {
            if (p[0]) fail(c,"Inquiry failed"); else step(c,READY,0);
        }
        break;
    case 3: /* ACL connection */
        if (n!=11 || c->state!=CONNECT || !same(c,p+3)) return;
        if (p[0] || p[9]!=1) { fail(c,"Connection failed"); return; }
        c->handle=word(p+1);
        step(c,AUTH,30); issue(c,0x0411,p+1,2);
        break;
    case 5:
        if (n==4 && !p[0] && word(p+1)==c->handle) {
            c->handle=0xffff;
            step(c,READY,0);
        }
        break;
    case 0x16: /* no legacy PIN */
    case 0x17: /* no stored link key */
        if (n==6) issue(c,e[0]==0x16 ? 0x040e : 0x040c,p,6);
        break;
    case 0x31:
        if (n!=6 || !same(c,p) || c->state!=AUTH) return;
        memcpy(args,p,6);
        args[6]=1; /* DisplayYesNo */
        args[8]=1; /* MITM required, no bonding */
        issue(c,0x042b,args,9);
        break;
    case 0x32:
        if (n==9 && same(c,p) && c->state==AUTH)
            c->comparable=(p[6]==1 || p[6]==4);
        break;
    case 0x33:
        if (n!=10) return;
        if (!same(c,p) || c->state!=AUTH || !c->comparable) {
            issue(c,0x042d,p,6);
            if (same(c,p)) fail(c,"Numeric comparison unavailable");
            return;
        }
        c->number=word(p+6) | ((u32)word(p+8)<<16);
        if (c->number>999999) { fail(c,"Invalid comparison"); return; }
        step(c,CHECK,25);
        break;
    case 0x36:
        if (n==7 && p[0] && same(c,p+1)) fail(c,"Pairing rejected");
        break;
    case 0x18:
        if (n==23 && c->state==APPROVED && same(c,p))
            c->authenticated=(p[22]==5 || p[22]==8);
        break;
    case 6:
        if (n!=3 || word(p+1)!=c->handle) return;
        if (p[0] || c->state!=APPROVED || !c->authenticated) {
            fail(c,"Authenticated pairing required"); return;
        }
        args[0]=p[1]; args[1]=p[2]; args[2]=1;
        step(c,ENCRYPT,6); issue(c,0x0413,args,3);
        break;
    case 8:
        if (n!=4 || word(p+1)!=c->handle) return;
        if (p[0] || (p[3]!=1 && p[3]!=2)) fail(c,"Encryption unavailable");
        else if (c->state==ENCRYPT) step(c,ONLINE,0);
        break;
    }
}

static void scan(client *c) {
    c->count=0; c->error=0; c->handle=0xffff;
    step(c,RESET,5); issue(c,0x0c03,0,0);
}
static void pair(client *c,unsigned i) {
    if (c->state!=READY || i>=c->count) return;
    c->selected=i; c->authenticated=c->comparable=false;
    u8 a[13]={0};
    memcpy(a,c->peer[i],6);
    a[6]=0x18; a[7]=0xcc; a[8]=2; a[12]=1;
    step(c,CONNECT,15); issue(c,0x0405,a,sizeof a);
}
static void confirm(client *c,const char *code) {
    if (c->state!=CHECK) return;
    char expected[7];
    kformat(expected,sizeof expected,"%06u",c->number);
    if (strcmp(expected,code) || timer_ticks()>=c->deadline) {
        issue(c,0x042d,c->peer[c->selected],6);
        fail(c,"Comparison rejected");
        return;
    }
    step(c,APPROVED,20);
    issue(c,0x042c,c->peer[c->selected],6);
}

void bt_attach(u8 id,const u8 *cfg,u32 len,bool full) {
    if (slot) return;
    bool hci=false;
    for (u32 i=0;i+2<=len;) {
        const u8 *r=cfg+i;
        if (r[0]<2 || r[0]>len-i) return;
        if (r[1]==4)
            hci=r[0]>=9 && !r[3] && r[5]==0xe0 && r[6]==1 && r[7]==1;
        if (hci && r[1]==5 && r[0]>=7 && r[2]>0x80 && r[2]<=0x8f &&
            (r[3]&3)==3 && word(r+4)>=8 && word(r+4)<=64 && r[6]) {
            u8 interval=0;
            if (full) {
                interval=3;
                for (int ms=r[6];ms>1;ms>>=1) interval++;
            } else {
                if (r[6]>16) return;
                interval=r[6]-1;
            }
            if (!dma) {
                void *mem=kmalloc(511);
                if (!mem) return;
                dma=(u8 *)(((u64)mem+255)&~255ull);
            }
            packet_size=r[4]; endpoint=2*(r[2]&15)+1;
            if (!xhci_open_interrupt_in(id,endpoint,packet_size,interval)) return;
            slot=id;
            radio=(client){.send=send_usb,.state=IDLE,.handle=0xffff};
            if (!xhci_listen(slot,endpoint,dma,packet_size)) bt_detach(id);
            return;
        }
        i+=r[0];
    }
}
void bt_detach(u8 id) {
    if (id!=slot) return;
    slot=0; partial=head=tail=0; overflow=false;
    wipe(queue,sizeof queue); wipe(&radio,sizeof radio);
}

static void receive(const u8 *data,u32 n) {
    while (n && !overflow) {
        if (head-tail>=EVENTS) { overflow=true; return; }
        u8 *p=queue[head%EVENTS].data;
        p[partial++]=*data++; n--;
        if (partial>=2 && partial==2u+p[1]) {
            partial=0;
            __sync_synchronize();
            head++;
        }
    }
}
bool bt_report(u8 id,u8 ep,u32 residual) {
    if (!slot || id!=slot || ep!=endpoint) return false;
    if (residual<packet_size) receive(dma,packet_size-residual);
    wipe(dma,packet_size);
    if (!xhci_listen(slot,endpoint,dma,packet_size)) overflow=true;
    return true;
}
void bt_service(void) {
    if (!slot) return;
    if (overflow) {
        if (radio.state!=FAILED) fail(&radio,"USB events lost, reconnect radio");
        return;
    }
    for (int i=0;i<EVENTS && tail!=head;i++) {
        __sync_synchronize();
        u8 *p=queue[tail%EVENTS].data;
        if (radio.state!=IDLE && radio.state!=FAILED) event(&radio,p,2u+p[1]);
        wipe(p,257);
        __sync_synchronize();
        tail++;
    }
    if (radio.deadline && timer_ticks()>=radio.deadline) {
        if (radio.state==CHECK) confirm(&radio,"");
        else fail(&radio,"Bluetooth operation timed out");
    }
}

const char *bt_status(void) {
    static const char *names[]={
        "No compatible USB radio","Classic radio ready, use bt scan","Resetting","Configuring",
        "Starting pairing mode","Discovering Classic devices","Scan complete, use bt list",
        "Connecting","Authenticating","Compare numbers with bt list","Waiting for peer",
        "Enabling encryption","Encrypted link, no profiles","Disconnecting","Failed"};
    return radio.state==FAILED && radio.error ? radio.error : names[radio.state];
}
void bt_command(u32 argc,char **argv) {
    client *c=&radio;
    bt_service();
    if (slot && argc>=2) {
        if (!strcmp(argv[1],"scan") && !overflow &&
            (c->state==IDLE || c->state==READY || c->state==FAILED)) scan(c);
        else if (!strcmp(argv[1],"pair") && argc==3 && argv[2][0] && !argv[2][1])
            pair(c,(unsigned)(argv[2][0]-'1'));
        else if (!strcmp(argv[1],"confirm") && argc==3) confirm(c,argv[2]);
        else if (!strcmp(argv[1],"cancel") && c->state==CHECK) confirm(c,"");
        else if (!strcmp(argv[1],"disconnect") && c->handle!=0xffff) {
            u8 p[]={c->handle,c->handle>>8,0x13};
            step(c,CLOSING,6); issue(c,0x0406,p,3);
        }
    }
    kprintf("Bluetooth  %s\n",bt_status());
    if (c->state==READY || c->state==CHECK) {
        for (int i=0;i<c->count;i++) {
            if (c->state==CHECK && i!=c->selected) continue;
            const u8 *a=c->peer[i];
            kprintf("%d  %02x:%02x:%02x:%02x:%02x:%02x\n",i+1,a[5],a[4],a[3],a[2],a[1],a[0]);
        }
        if (c->state==CHECK)
            kprintf("Compare %06u on BOTH screens. Only if identical enter bt confirm %06u, otherwise bt cancel.\n",c->number,c->number);
        else kprintf("Use bt pair NUMBER then bt list to compare numbers.\n");
    }
}

static u16 last_op;
static bool trace(u16 op,const u8 *p,u8 n) {
    (void)p; (void)n; last_op=op; return true;
}
bool bt_test(void) {
    client c={.send=trace};
#define EV(...) do { const u8 e[]={__VA_ARGS__}; event(&c,e,sizeof e); } while (0)
    scan(&c);
    EV(14,4,1,3,12,0); EV(14,4,1,1,12,0); EV(14,4,1,0x56,12,0);
    if (c.state!=SCAN || last_op!=0x0401) return false;
    EV(2,15,1,1,2); /* truncated */
    if (c.count) return false;
    EV(2,15,1,1,2,3,4,5,6,1,0,0,0,0,0,0,0);
    EV(1,1,0);
    pair(&c,0);
    if (last_op!=0x0405) return false;
    EV(3,11,0,7,0,1,2,3,4,5,6,1,0);
    EV(0x31,6,1,2,3,4,5,6);
    EV(0x32,9,1,2,3,4,5,6,1,0,1);
    EV(0x33,10,1,2,3,4,5,6,42,0,0,0);
    if (c.state!=CHECK || last_op!=0x042b) return false;
    client bad=c;
    confirm(&bad,"000041");
    if (bad.state!=FAILED) return false;
    confirm(&c,"000042");
    if (last_op!=0x042c) return false;
    bad=c;
    u8 key[25]={0x18,23,1,2,3,4,5,6};
    key[24]=5; event(&c,key,sizeof key);
    EV(6,3,0,7,0);
    if (c.state!=ENCRYPT || last_op!=0x0413) return false;
    EV(8,4,0,7,0,1);
    if (c.state!=ONLINE) return false;
    EV(5,4,0,7,0,0x13);
    if (c.state!=READY) return false;
    c=bad;
    EV(6,3,0,7,0);
#undef EV
    return c.state==FAILED;
}
