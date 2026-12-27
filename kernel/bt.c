/* USB Bluetooth Classic HCI. Outgoing, non-bonding Numeric Comparison.
 * Session keys are not persisted. Profiles start only after encryption. */
#include "btprofile.h"
#include "bt.h"
#include "vfs.h"
#include "xhci.h"
#include "heap.h"
#include "timer.h"
#include "string.h"
#include "printf.h"

enum phase { OFF, IDLE, RESET, MASK, SIMPLE, SCAN, READY, CONNECT, AUTH,
             CHECK, APPROVED, ENCRYPT, ONLINE, CLOSING, FAILED, NAMING, VERSION, INQUIRY_MODE,
             ROM_QUERY, PATCH, VERIFY, COMMANDS, SECURE, KEY_SIZE, KEY_ID, FIXUP, FINISH, ADDRESS, LOCAL_NAME, DEVICE_CLASS };
enum { PEERS=8, EVENTS=16 };
typedef struct {
    enum phase state;
    u8 peer[PEERS][6], count, selected;
    u8 repetition[PEERS], clock[PEERS][2], major[PEERS];
    char name[PEERS][40];
    u16 handle, mtu, credits;
    u16 maker, revision, subversion;
    u8 hci;
    struct {
        u8 *file, *image;
        u32 size, length, sent;
        u8 index, record, fix;
        bool v3, last;
    } patch;
    int role;
    bool keyboard, no_display, passkey, consent, retried_page;
    u32 number;
    bool comparable, authenticated, p256;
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
    if (!slot || n>253) return false;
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
static void drop_patch(client *c) {
    if (c->patch.file) kfree(c->patch.file);
    memset(&c->patch,0,sizeof c->patch);
}
static void fail(client *c, const char *why) {
    drop_patch(c);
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
/* Optional USB RTL8852B v1 epatch. This is structural validation, not
   authentication. Never run automatically on discovery or media insertion. */
static bool rtl_rom(const client *c) {
    return c->maker==0x5d && c->hci==11 && c->revision==11 && c->subversion==0x8852;
}
static bool select_patch(client *c,u8 rom) {
    u8 *p=c->patch.file;
    u32 n=c->patch.size;
    static const u8 tail[]={20,1,0,0x51,4,0xfd,0x77};
    if (!p || n<29 || memcmp(p,"Realtech",8) || memcmp(p+n-7,tail,7)) return false;
    u32 count=word(p+12), end=14+8*count;
    if (!count || count>256 || end>n-7) return false;
    u32 chosen=0,length=0,previous=end;
    for (u32 i=0;i<count;i++) {
        const u8 *a=p+14+4*count+4*i;
        u32 offset=word(a)|((u32)word(a+2)<<16);
        u32 bytes=word(p+14+2*count+2*i);
        if (offset<previous || offset>n-7 || bytes<8 || bytes>n-7-offset) return false;
        previous=offset+bytes;
        if (word(p+14+2*i)==rom+1) {
            if (chosen) return false;
            chosen=offset; length=bytes;
        }
    }
    if (!chosen) return false;
    c->patch.image=p+chosen;
    c->patch.length=length;
    memcpy(p+chosen+length-4,p+8,4);
    return true;
}
/* BTNIC003 opcode 1, project 20 ECO 2. Only the observed three
   layouts are allowed. Never use a file-supplied register address. */
static const u32 destination[]={0x8010f730,0x8010e990,0x801084e0};
static const u32 length_v3[]={0xfb19,0x234,0xde8};
static u32 dword(const u8 *p) { return word(p)|((u32)word(p+2)<<16); }
static bool v3_image(const u8 *file,u32 size) {
    if (size!=71561 || memcmp(file,"BTNIC003",8) || dword(file+16) ||
        dword(file+20)!=3) return false;
    unsigned at=24;
    for (unsigned i=0;i<3;i++) {
        const u8 *p=file+at;
        unsigned bytes=1032+length_v3[i];
        if (size-at<12+bytes || dword(p)!=1 || dword(p+4)!=bytes || dword(p+8))
            return false;
        p+=12;
        if (dword(p)!=0x20014 || p[1023]!=i || dword(p+1024)!=length_v3[i] ||
            dword(p+1028)) return false;
        for (unsigned j=4;j<991;j++) if (p[j]) return false;
        const u32 fields[]={0x8012008c,0,destination[i],0,
                             i ? 0:0x80120564,0,i ? 0:0x211,0};
        for (unsigned j=0;j<8;j++) if (dword(p+991+4*j)!=fields[j]) return false;
        at+=12+bytes;
    }
    return at==size;
}

static void position_v3(client *c,unsigned record,unsigned fix) {
    unsigned at=24;
    for (unsigned i=0;i<record;i++) at+=1044+length_v3[i];
    c->patch.image=c->patch.file+at+1044;
    c->patch.length=length_v3[record];
    c->patch.sent=0;
    c->patch.record=record;
    c->patch.fix=fix;
    u32 reg=fix==1 ? 0x80120564:0x8012008c;
    u32 value=fix==1 ? 0x211:destination[record];
    if (fix==2) value+=length_v3[0]-0x211;
    u8 args[9]={0x21};
    memcpy(args+1,&reg,4);
    memcpy(args+5,&value,4);
    step(c,FIXUP,4);
    issue(c,0xfc62,args,sizeof args);
}

static void send_patch(client *c) {
    u8 packet[253];
    unsigned left=c->patch.length-c->patch.sent;
    unsigned part=c->patch.sent/252;
    u8 seq=part ? 1+(part-1)%127 : 0;
    c->patch.last=left<252;
    if (c->patch.v3) seq=1+part%127;
    else if (left<252) seq|=128;
    unsigned bytes=left<252 ? left:252;
    packet[0]=c->patch.index=seq;
    memcpy(packet+1,c->patch.image+c->patch.sent,bytes);
    c->patch.sent+=bytes;
    step(c,PATCH,4);
    issue(c,0xfc20,packet,1+bytes);
}
static void scan(client *c);
static void begin_patch(client *c,const char *path) {
    u32 bytes;
    bool dir;
    if ((c->state!=IDLE && c->state!=READY && c->state!=FAILED) ||
        c->handle!=0xffff || c->patch.file) {
        kprintf("Requires an idle USB Bluetooth controller.\n");
        return;
    }
    if (!vfs_stat(path,&bytes,&dir) || dir || bytes<29 || bytes>1024*1024) {
        kprintf("Expected a trusted RTL8852BU patch up to 1 MiB\n");
        return;
    }
    u8 *file=kmalloc(bytes);
    if (!file || vfs_read(path,file,bytes)!=(int)bytes ||
        (memcmp(file,"Realtech",8) && !v3_image(file,bytes))) {
        if (file) kfree(file);
        kprintf("Expected RTL8852B v1 epatch or supported ECO 2 BTNIC003 DAT.\n");
        return;
    }
    c->patch.file=file; c->patch.size=bytes;
    c->patch.v3=!memcmp(file,"BTNIC003",8);
    /* ROM-only adapters can fail inquiry before accepting their patch.
       Identify the controller afresh before any vendor command. */
    scan(c);
}
static bool same(client *c,const u8 *addr) {
    return c->selected<c->count && !memcmp(addr,c->peer[c->selected],6);
}
/* A device name is untrusted display text, never a pairing identity. */
static void name_of(char *dst,const u8 *data,unsigned n) {
    unsigned i=0;
    for (;i<n && i<39 && data[i];i++)
        dst[i]=data[i]>=32 && data[i]<127 ? data[i]:'?';
    dst[i]=0;
}
static void remember(client *c,const u8 *p,u8 kind) {
    int i=0;
    while (i<c->count && memcmp(p,c->peer[i],6)) i++;
    if (i==PEERS) return;
    if (i==c->count) {
        c->count++;
        memcpy(c->peer[i],p,6);
        c->name[i][0]=0;
    }
    unsigned k=kind==2 ? 9:8;
    c->repetition[i]=p[6]<=2 ? p[6]:2;
    c->major[i]=p[k+1]&31;
    c->clock[i][0]=p[k+3];
    c->clock[i][1]=p[k+4]|0x80;
    if (kind==0x2f) {
        for (unsigned j=14;j<254 && p[j];j+=1+p[j]) {
            if (p[j]>=254-j) break;
            if (p[j+1]==8 || p[j+1]==9) {
                name_of(c->name[i],p+j+2,p[j]-1);
                if (p[j+1]==9) break;
            }
        }
    }
}
static void address_args(client *c,u8 *a,unsigned i) {
    memcpy(a,c->peer[i],6);
    a[6]=c->repetition[i];
    a[7]=0;
    memcpy(a+8,c->clock[i],2);
}
static void request_name(client *c,unsigned i) {
    if (i>=c->count || c->state!=READY) return;
    u8 a[10];
    address_args(c,a,i);
    c->selected=i;
    step(c,NAMING,8);
    issue(c,0x0419,a,10);
}
/* A sleeping peer may have drifted since inquiry. Retry a page timeout
   once without the cached clock hint. Never retry authentication. */
static void page_peer(client *c,bool retry) {
    u8 args[13]={0};
    unsigned i=c->selected;
    memcpy(args,c->peer[i],6);
    args[6]=0x18; args[7]=0xcc;
    args[8]=retry ? 2:c->repetition[i];
    if (!retry) memcpy(args+10,c->clock[i],2);
    args[12]=1;
    c->retried_page=retry;
    step(c,CONNECT,15);
    issue(c,0x0405,args,sizeof args);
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
        /* Optional identity commands can be absent on older radios.
           No page scan or discoverability is enabled by these writes. */
        if (c->state==LOCAL_NAME && op==0x0c13 && n==4) {
            const u8 computer[]={0,1,8};
            step(c,DEVICE_CLASS,4); issue(c,0x0c24,computer,sizeof computer);
            return;
        }
        if (c->state==DEVICE_CLASS && op==0x0c24 && n==4) {
            args[0]=2;
            step(c,INQUIRY_MODE,4); issue(c,0x0c45,args,1);
            return;
        }
        /* Extended inquiry gives names without a second connection.
           Older controllers may reject the mode and retain basic inquiry. */
        if (c->state==INQUIRY_MODE && op==0x0c45) {
            const u8 inquiry[]={0x33,0x8b,0x9e,6,PEERS};
            step(c,SCAN,12); issue(c,0x0401,inquiry,5);
            return;
        }
        if (p[3]) { fail(c,"Controller rejected command"); return; }
        if (c->state==ROM_QUERY && op==0xfc6d) {
            if (c->patch.v3) {
                if (n!=5 || p[4]!=1) { fail(c,"Requires ECO 2 Bluetooth ROM"); return; }
                const u8 key_reg[]={0x10,0xa4,0xad,0,0xb0};
                step(c,KEY_ID,4); issue(c,0xfc61,key_reg,sizeof key_reg);
                return;
            }
            if (n!=5 || !select_patch(c,p[4])) { fail(c,"No matching RTL8852B patch"); return; }
            send_patch(c);
        } else if (c->state==KEY_ID && op==0xfc61) {
            if (n!=6 || p[4]) { fail(c,"Bluetooth patch key ID mismatch"); return; }
            position_v3(c,0,0);
        } else if (c->state==FIXUP && op==0xfc62) {
            if (n!=4) { fail(c,"Unexpected RTL register response"); return; }
            if (c->patch.fix==2) {
                args[0]=0x80;
                step(c,FINISH,4); issue(c,0xfc20,args,1);
            } else if (!c->patch.record && !c->patch.fix) position_v3(c,0,1);
            else send_patch(c);
        } else if (c->state==FINISH && op==0xfc20) {
            if (n!=5 || p[4]!=0x80) { fail(c,"RTL activation unconfirmed"); return; }
            drop_patch(c);
            step(c,VERIFY,4); issue(c,0x1001,0,0);
        } else if (c->state==PATCH && op==0xfc20) {
            if (n!=5 || p[4]!=c->patch.index) { fail(c,"Patch acknowledgement mismatch"); return; }
            if (!c->patch.last) { send_patch(c); return; }
            if (c->patch.v3) {
                if (c->patch.record==2) position_v3(c,0,2);
                else position_v3(c,c->patch.record+1,0);
                return;
            }
            drop_patch(c);
            step(c,VERIFY,4); issue(c,0x1001,0,0);
        } else if (c->state==RESET && op==0x0c03) {
            step(c,VERSION,4); issue(c,0x1001,0,0);
        } else if ((c->state==VERSION || c->state==VERIFY) && op==0x1001) {
            if (n!=12) { fail(c,"Invalid controller version"); return; }
            c->hci=p[4]; c->revision=word(p+5);
            c->maker=word(p+8); c->subversion=word(p+10);
            if (c->state==VERSION && c->patch.file) {
                if (!rtl_rom(c)) { fail(c,"Expected RTL8852B USB ROM"); return; }
                step(c,ROM_QUERY,4); issue(c,0xfc6d,0,0);
                return;
            }
            if (c->state==VERIFY && (rtl_rom(c) || c->maker!=0x5d)) {
                fail(c,"Patch not confirmed by controller"); return;
            }
            /* Core events and Secure Simple Pairing notifications. */
            const u8 mask[]={0xff,0xff,0xfb,0xff,0x07,0xf8,0xbf,0x3d};
            step(c,MASK,4); issue(c,0x0c01,mask,8);
        } else if (c->state==MASK && op==0x0c01) {
            step(c,SIMPLE,4); args[0]=1; issue(c,0x0c56,args,1);
        } else if (c->state==SIMPLE && op==0x0c56) {
            step(c,COMMANDS,4); issue(c,0x1002,0,0);
        } else if (c->state==COMMANDS && op==0x1002) {
            if (n!=68) { fail(c,"Invalid command bitmap"); return; }
            if (p[4+32]&8) {
                args[0]=1;
                step(c,SECURE,4); issue(c,0x0c7a,args,1);
            } else {
                step(c,SIMPLE,4); issue(c,0x1005,0,0);
            }
        } else if (c->state==SECURE && op==0x0c7a) {
            if (n!=4) { fail(c,"Invalid Secure Connections response"); return; }
            step(c,SIMPLE,4); issue(c,0x1005,0,0);
        } else if (c->state==KEY_SIZE && op==0x1408) {
            if (n!=7 || word(p+4)!=c->handle || p[6]!=16) {
                fail(c,"Invalid Secure Connections key size"); return;
            }
            step(c,ONLINE,0);
        } else if (c->state==SIMPLE && op==0x1005 && n>=11) {
            c->mtu=word(p+4); c->credits=word(p+7);
            if (c->mtu<48 || !c->credits) { fail(c,"No usable ACL buffers"); return; }
            step(c,ADDRESS,4); issue(c,0x1009,0,0);
        } else if (c->state==ADDRESS && op==0x1009) {
            /* ROM-only adapters can report success with a blank address.
               Validate in place without retaining or printing the value. */
            if (n!=10) { fail(c,"Invalid controller address reply"); return; }
            unsigned any=0,all=255;
            for (int i=4;i<10;i++) { any|=p[i]; all&=p[i]; }
            if (!any || all==255) {
                fail(c,rtl_rom(c) ? "RTL ROM needs matching firmware, see bt info":
                                    "Bluetooth controller has no usable address");
                return;
            }
            static const u8 host[248]="Zelr";
            step(c,LOCAL_NAME,4); issue(c,0x0c13,host,sizeof host);
        }
        break;
    }
    case 0x0f:
        if (n>=4 && p[0]) {
            if (c->state==NAMING && word(p+2)==0x0419) step(c,READY,0);
            else fail(c,"Controller refused operation");
        }
        break;
    case 7:
        if (n>=7 && c->state==NAMING && same(c,p+1)) {
            if (!p[0]) name_of(c->name[c->selected],p+7,n-7);
            step(c,READY,0);
        }
        break;
    case 0x02: /* inquiry results */
    case 0x22:
    case 0x2f:
        if (c->state!=SCAN || !n || !p[0]) return;
        if (e[0]==0x2f) {
            if (n==255 && p[0]==1) remember(c,p+1,e[0]);
        } else if (n==1+14u*p[0]) {
            for (int i=0;i<p[0];i++) remember(c,p+1+14*i,e[0]);
        }
        break;
    case 1:
        if (c->state==SCAN && n==1) {
            if (p[0]) fail(c,"Inquiry failed"); else step(c,READY,0);
        }
        break;
    case 3: /* ACL connection */
        if (n!=11 || c->state!=CONNECT || !same(c,p+3)) return;
        if (p[0]==4) {
            if (!c->retried_page) page_peer(c,true);
            else fail(c,"Device did not answer. Wake it and scan again");
            return;
        }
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
    case 0x13: /* completed ACL packets */
        if (c==&radio && c->state==ONLINE && n && n==1u+4u*p[0])
            for (unsigned i=1;i<n;i+=4) profile_credit(word(p+i),word(p+i+2));
        break;
    case 0x16: /* no legacy PIN */
    case 0x17: /* no stored link key */
        if (n==6) issue(c,e[0]==0x16 ? 0x040e : 0x040c,p,6);
        break;
    case 0x31:
        if (n!=6 || !same(c,p) || c->state!=AUTH) return;
        memcpy(args,p,6);
        args[6]=1; /* DisplayYesNo */
        /* Audio-only sessions may request standard no-display pairing.
           They cannot open an input channel. */
        args[8]=c->role==AUDIO ? 0:1;
        issue(c,0x042b,args,9);
        break;
    case 0x32:
        if (n==9 && same(c,p) && c->state==AUTH) {
            c->comparable=(p[6]==1 || p[6]==4);
            c->keyboard=c->role==KEYS && p[6]==2;
            c->no_display=c->role==AUDIO && p[6]==3;
        }
        break;
    case 0x3b: /* Passkey Notification: type on the selected keyboard. */
        if (n!=10 || !same(c,p) || c->state!=AUTH || !c->keyboard) return;
        c->number=word(p+6) | ((u32)word(p+8)<<16);
        if (c->number>999999) { fail(c,"Invalid passkey"); return; }
        c->passkey=true;
        step(c,APPROVED,30);
        break;
    case 0x33:
        if (n!=10) return;
        if (!same(c,p) || c->state!=AUTH || (!c->comparable && !c->no_display)) {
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
        if (n==23 && c->state==APPROVED && same(c,p)) {
            c->p256=p[22]==7 || p[22]==8;
            c->authenticated=(p[22]==5 || p[22]==8 ||
                (c->role==AUDIO && c->no_display && c->consent && (p[22]==4 || p[22]==7)));
        }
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
        if (p[0] || p[3]!=(c->p256 ? 2:1)) fail(c,"Encryption unavailable");
        else if (c->state==ENCRYPT && p[3]==2) {
            step(c,KEY_SIZE,4); issue(c,0x1408,p+1,2);
        } else if (c->state==ENCRYPT) step(c,ONLINE,0);
        break;
    }
}

static void scan(client *c) {
    c->hci=0; c->mtu=c->credits=0;
    c->count=0; c->error=0; c->handle=0xffff;
    step(c,RESET,5); issue(c,0x0c03,0,0);
}
static void pair(client *c,unsigned i) {
    if (c->state!=READY || i>=c->count) return;
    c->keyboard=c->passkey=c->no_display=c->consent=false;
    c->selected=i; c->p256=c->authenticated=c->comparable=false;
    page_peer(c,false);
}
static void confirm(client *c,const char *code) {
    if (c->state!=CHECK) return;
    char expected[7];
    kformat(expected,sizeof expected,"%06u",c->number);
    bool accepted=c->no_display ? c->role==AUDIO && !strcmp(code,"audio-only")
                                : !strcmp(expected,code);
    if (!accepted || timer_ticks()>=c->deadline) {
        issue(c,0x042d,c->peer[c->selected],6);
        fail(c,"Comparison rejected");
        return;
    }
    c->consent=true;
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
                void *mem=kmalloc(1023);
                if (!mem) return;
                dma=(u8 *)(((u64)mem+511)&~511ull);
            }
            packet_size=r[4]; endpoint=2*(r[2]&15)+1;
            if (!xhci_open_interrupt_in(id,endpoint,packet_size,interval)) return;
            slot=id;
            radio=(client){.send=send_usb,.state=IDLE,.handle=0xffff};
            if (!xhci_listen(slot,endpoint,dma,packet_size)) bt_detach(id);
            else profile_attach(id,cfg,len);
            return;
        }
        i+=r[0];
    }
}
void bt_detach(u8 id) {
    if (id!=slot) return;
    profile_detach();
    drop_patch(&radio);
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
bool bt_busy(void) {
    return slot && radio.state!=IDLE && radio.state!=FAILED && radio.state!=READY;
}

static void close_peer(client *c) {
    u8 p[]={c->handle,c->handle>>8,0x13};
    profile_stop();
    step(c,CLOSING,6); issue(c,0x0406,p,3);
}

/* Only one task may consume HCI completions or advance the same profile.
   USB interrupts still enqueue events while a command is in flight. */
static unsigned servicing;
static void service_events(void) {
    if (!slot) return;
    if (overflow) {
        profile_stop();
        if (radio.state!=FAILED) fail(&radio,"USB events lost, reconnect radio");
        return;
    }
    for (int i=0;i<EVENTS && tail!=head;i++) {
        __sync_synchronize();
        u8 *p=queue[tail%EVENTS].data;
        if (radio.state!=IDLE && radio.state!=FAILED) event(&radio,p,2u+p[1]);
        if (radio.state!=ONLINE) profile_stop();
        wipe(p,257);
        __sync_synchronize();
        tail++;
    }
    if (radio.state==ONLINE) profile_run(radio.handle,radio.role,radio.mtu,radio.credits);
    else profile_stop();
    if (radio.state==ONLINE && profile_unplugged()) close_peer(&radio);
    if (radio.deadline && timer_ticks()>=radio.deadline) {
        if (radio.state==NAMING) {
            step(&radio,READY,0);
            issue(&radio,0x041a,radio.peer[radio.selected],6);
        } else if (radio.state==CHECK) confirm(&radio,"");
        else fail(&radio,"Bluetooth operation timed out");
    }
}

void bt_service(void) {
    if (__sync_lock_test_and_set(&servicing,1)) return;
    service_events();
    __sync_lock_release(&servicing);
}

const char *bt_status(void) {
    static const char *names[]={
        "No compatible USB radio","Classic radio ready, use bt scan","Resetting","Configuring",
        "Starting pairing mode","Discovering Classic devices","Scan complete, use bt list",
        "Connecting","Authenticating","Compare numbers with bt list","Waiting for peer",
        "Enabling encryption","Encrypted link","Disconnecting","Failed","Requesting name, use bt list","Reading radio version",
        "Requesting device names","Reading RTL ROM","Loading RTL patch","Checking RTL patch",
        "Reading Bluetooth capabilities","Enabling Secure Connections","Checking encryption key size",
        "Checking RTL key ID","Setting RTL patch destination","Activating RTL patch",
        "Checking radio address","Setting computer name","Setting Bluetooth class"};
    if (radio.state==ONLINE) return profile_status();
    if (radio.state==APPROVED && radio.passkey) return "Keyboard passkey, use bt list";
    if (radio.state==CHECK && radio.no_display) return "Audio only, use bt list";
    return radio.state==FAILED && radio.error ? radio.error : names[radio.state];
}
bool bt_snapshot(bt_view *v,unsigned index) {
    if (__sync_lock_test_and_set(&servicing,1)) return false;
    client *c=&radio;
    memset(v,0,sizeof *v);
    v->present=slot!=0;
    v->ready=slot && c->state==READY;
    v->scan=slot && !overflow && (v->ready || c->state==IDLE || c->state==FAILED);
    v->check=slot && c->state==CHECK;
    v->audio_only=v->check && c->no_display;
    v->passkey=slot && c->state==APPROVED && c->passkey;
    v->connected=slot && c->state==ONLINE;
    if (v->check || v->passkey) v->number=c->number;
    if (v->ready || v->check || v->passkey || v->connected) {
        if (!v->ready) index=c->selected;
        v->count=c->count;
        if (index>=c->count) index=0;
        if (c->count) {
            v->index=index;
            memcpy(v->address,c->peer[index],6);
            memcpy(v->name,c->name[index],sizeof v->name);
        }
    }
    const char *msg=!slot ? "No compatible USB radio" :
        v->ready ? (v->count ? "Choose a device" : "No devices found") :
        v->check ? "Confirm pairing" : v->passkey ? "Keyboard verification" :
        c->state==IDLE ? "Ready to scan" : bt_status();
    strncpy(v->status,msg,sizeof v->status-1);
    __sync_lock_release(&servicing);
    return true;
}

static bool same_view(client *c,const bt_view *v) {
    return v->count && v->index<c->count && !memcmp(v->address,c->peer[v->index],6);
}

void bt_action(enum bt_action act,const bt_view *v) {
    if (__sync_lock_test_and_set(&servicing,1)) return;
    client *c=&radio;
    if (slot && act==BT_SCAN && v->scan && !overflow &&
        (c->state==IDLE || c->state==READY || c->state==FAILED)) scan(c);
    else if (slot && same_view(c,v)) {
        if (v->ready && c->state==READY && (act==BT_KEYS || act==BT_AUDIO)) {
            c->role=act==BT_KEYS ? KEYS : AUDIO;
            pair(c,v->index);
        } else if (v->index==c->selected) {
            if (act==BT_DROP && v->connected && c->state==ONLINE) close_peer(c);
            else if (v->check && c->state==CHECK && v->number==c->number &&
                     v->audio_only==c->no_display && (act==BT_CANCEL || act==BT_ACCEPT)) {
                char code[8];
                kformat(code,sizeof code,"%06u",v->number);
                confirm(c,act==BT_CANCEL ? "" : v->audio_only ? "audio-only" : code);
                wipe(code,sizeof code);
            }
        }
    }
    __sync_lock_release(&servicing);
}

static bool replay_patch(u8 *file,u32 bytes);
static void inspect_patch(const char *path) {
    u32 size;
    bool dir;
    if (!vfs_stat(path,&size,&dir) || dir || size!=71561) {
        kprintf("Expected RTL8852B ECO 2 DAT\n");
        return;
    }
    u8 *file=kmalloc(size);
    if (!file) { kprintf("Out of memory\n"); return; }
    if (vfs_read(path,file,size)!=(int)size || !v3_image(file,size)) {
        kfree(file);
        kprintf("Unsupported Bluetooth patch layout\n");
        return;
    }
    if (replay_patch(file,size))
        kprintf("RTL8852B ECO 2 BTNIC003, 3 records replayed in RAM. No device accessed.\n");
    else kprintf("Bluetooth patch replay failed\n");
}

static void run_command(u32 argc,char **argv) {
    if (argc==3 && !strcmp(argv[1],"inspect")) { inspect_patch(argv[2]); return; }
    client *c=&radio;
    service_events();
    if (slot && argc>=2) {
        if (argc==3 && !strcmp(argv[1],"load-trusted") && !overflow)
            begin_patch(c,argv[2]);
        else if (!strcmp(argv[1],"scan") && !overflow &&
            (c->state==IDLE || c->state==READY || c->state==FAILED)) scan(c);
        else if (argc==3 && !strcmp(argv[1],"name") && argv[2][0] && !argv[2][1])
            request_name(c,(unsigned)(argv[2][0]-'1'));
        else if (c->state==READY && argc==3 && argv[2][0] && !argv[2][1] &&
                 (!strcmp(argv[1],"pair") || !strcmp(argv[1],"keyboard") || !strcmp(argv[1],"audio"))) {
            c->role=!strcmp(argv[1],"keyboard") ? KEYS : !strcmp(argv[1],"audio") ? AUDIO : LINK;
            pair(c,(unsigned)(argv[2][0]-'1'));
        }
        else if (!strcmp(argv[1],"confirm") && argc==3) confirm(c,argv[2]);
        else if (!strcmp(argv[1],"cancel") && c->state==CHECK) confirm(c,"");
        else if (!strcmp(argv[1],"disconnect") && c->handle!=0xffff) {
            close_peer(c);
        }
    }
    kprintf("Bluetooth  %s\n",bt_status());
    if (argc==2 && !strcmp(argv[1],"info")) {
        if (c->hci) kprintf("HCI %u revision %x manufacturer %x LMP subversion %x\n",
                            c->hci,c->revision,c->maker,c->subversion);
        if (rtl_rom(c)) kprintf("RTL8852B ROM. Optional bt load-trusted PATH for v1 or ECO 2 DAT.\n");
        if (c->mtu) kprintf("ACL %u bytes, %u controller buffers\n",c->mtu,c->credits);
        if (slot && !c->hci) kprintf("Use bt scan to query the controller\n");
        return;
    }
    if (c->state==APPROVED && c->passkey && argc==2 && !strcmp(argv[1],"list"))
        kprintf("Type %06u on the selected Bluetooth keyboard and press Enter.\n",c->number);
    if (c->state==READY || c->state==CHECK) {
        for (int i=0;i<c->count;i++) {
            if (c->state==CHECK && i!=c->selected) continue;
            const u8 *a=c->peer[i];
            const char *type=c->major[i]==4 ? "Audio" : c->major[i]==5 ? "Peripheral" : "Device";
            kprintf("%d  %02x:%02x:%02x:%02x:%02x:%02x  %s  %s\n",
                    i+1,a[5],a[4],a[3],a[2],a[1],a[0],type,c->name[i]);
        }
        if (c->state==CHECK && c->no_display)
            kprintf("No identity check. Only for trusted headphones. bt confirm audio-only or bt cancel.\n");
        else if (c->state==CHECK)
            kprintf("Compare %06u on BOTH screens. Only if identical enter bt confirm %06u, otherwise bt cancel.\n",c->number,c->number);
        else kprintf("Use bt name N, bt keyboard N, bt audio N or bt pair N, then bt list.\n");
    }
}

void bt_command(u32 argc,char **argv) {
    if (__sync_lock_test_and_set(&servicing,1)) {
        kprintf("Bluetooth busy, retry command\n");
        return;
    }
    run_command(argc,argv);
    __sync_lock_release(&servicing);
}

static u8 last_index,last_len;
static u16 last_op,last_clock;
static u8 last_repetition;
static bool trace(u16 op,const u8 *p,u8 n) {
    if (op==0x0405 && n==13) {
        last_clock=word(p+10);
        last_repetition=p[8];
    }
    last_len=n; last_index=n ? p[0]:0; last_op=op; return true;
}
/* Replay through the same event handler with a RAM-only command sink.
   Ownership of file passes to the test client. */
static bool replay_patch(u8 *file,u32 bytes) {
    client c={.send=trace,.state=ROM_QUERY,.handle=0xffff};
    c.patch.file=file; c.patch.size=bytes; c.patch.v3=true;
    const u8 rom[]={14,5,1,0x6d,0xfc,0,1},key[]={14,6,1,0x61,0xfc,0,0,0};
    event(&c,rom,sizeof rom);
    if (c.state!=KEY_ID || last_op!=0xfc61) goto bad;
    event(&c,key,sizeof key);
    unsigned writes=0,total=0,fragments=0;
    for (unsigned i=0;i<300;i++) {
        if (c.state==FIXUP && last_op==0xfc62 && last_len==9 && last_index==0x21) {
            const u8 ok[]={14,4,1,0x62,0xfc,0};
            writes++;
            event(&c,ok,sizeof ok);
        } else if (c.state==PATCH && last_op==0xfc20 && last_index && last_index<128) {
            const u8 ack[]={14,5,1,0x20,0xfc,0,last_index};
            total+=last_len-1;
            fragments++;
            event(&c,ack,sizeof ack);
        } else if (c.state==FINISH && last_op==0xfc20 && last_index==128 && last_len==1) {
            const u8 done[]={14,5,1,0x20,0xfc,0,128};
            event(&c,done,sizeof done);
            if (c.state==VERIFY && !c.patch.file && last_op==0x1001 &&
                writes==5 && total==68405 && fragments==274) return true;
            break;
        } else break;
    }
bad:
    drop_patch(&c);
    return false;
}
bool bt_dat_test(void) {
    u8 *p=kcalloc(71561);
    if (!p) return false;
    memcpy(p,"BTNIC003",8); p[20]=3;
    unsigned at=24;
    for (unsigned i=0;i<3;i++) {
        u32 bytes=1032+length_v3[i];
        p[at]=1;
        memcpy(p+at+4,&bytes,4);
        u8 *h=p+at+12;
        h[0]=20; h[2]=2; h[1023]=i;
        memcpy(h+1024,length_v3+i,4);
        const u32 fields[]={0x8012008c,0,destination[i],0,
                             i ? 0:0x80120564,0,i ? 0:0x211,0};
        memcpy(h+991,fields,sizeof fields);
        at+=12+bytes;
    }
    if (!v3_image(p,71561) || v3_image(p,71560)) goto bad;
    p[38]=4;
    if (v3_image(p,71561)) goto bad;
    p[38]=2;
    p[36+991]^=1;
    if (v3_image(p,71561)) goto bad;
    p[36+991]^=1;
    return replay_patch(p,71561);
bad:
    kfree(p);
    return false;
}

bool bt_patch_test(void) {
    client c={.send=trace,.state=ROM_QUERY,.handle=0xffff};
    u8 *p=kmalloc(281);
    if (!p) return false;
    memset(p,0,281);
    memcpy(p,"Realtech",8);
    p[8]=7; p[12]=1; p[14]=3; p[16]=252; p[18]=22;
    const u8 end[]={20,1,0,0x51,4,0xfd,0x77};
    memcpy(p+274,end,7);
    c.patch.file=p; c.patch.size=281;
    if (select_patch(&c,1)) goto bad;
    p[274]=18;
    if (select_patch(&c,2)) goto bad;
    p[274]=20;
    scan(&c);
    const u8 reset[]={14,4,1,3,12,0};
    const u8 boot[]={14,12,1,1,16,0,11,11,0,11,0x5d,0,0x52,0x88};
    event(&c,reset,sizeof reset);
    if (last_op!=0x1001) goto bad;
    event(&c,boot,sizeof boot);
    if (last_op!=0xfc6d || c.state!=ROM_QUERY) goto bad;
    const u8 rom[]={14,5,1,0x6d,0xfc,0,2};
    event(&c,rom,sizeof rom);
    if (c.state!=PATCH || last_op!=0xfc20 || last_len!=253 || last_index || p[270]!=7) goto bad;
    u8 ack[]={14,5,1,0x20,0xfc,0,0};
    event(&c,ack,sizeof ack);
    if (last_index!=0x81 || last_len!=1 || c.state!=PATCH) goto bad;
    ack[6]=0x81;
    event(&c,ack,sizeof ack);
    if (c.state!=VERIFY || c.patch.file || last_op!=0x1001) goto bad;
    const u8 version[]={14,12,1,1,16,0,11,2,0,11,0x5d,0,0x34,0x12};
    event(&c,version,sizeof version);
    if (c.state!=MASK || last_op!=0x0c01) return false;
    c.state=PATCH;
    event(&c,ack,sizeof ack);
    return c.state==FAILED;
bad:
    drop_patch(&c);
    return false;
}
bool bt_test(void) {
    client c={.send=trace};
#define EV(...) do { const u8 e[]={__VA_ARGS__}; event(&c,e,sizeof e); } while (0)
    scan(&c);
    EV(14,4,1,3,12,0);
    if (last_op!=0x1001 || c.state!=VERSION) return false;
    EV(14,12,1,1,16,0,11,2,0,11,0x5d,0,0x52,0x88);
    if (c.maker!=0x5d || c.subversion!=0x8852 || last_op!=0x0c01) return false;
    EV(14,4,1,1,12,0); EV(14,4,1,0x56,12,0);
    if (last_op!=0x1002) return false;
    client caps=c;
    u8 supported[70]={14,68,1,2,16};
    event(&c,supported,sizeof supported);
    if (last_op!=0x1005) return false;
    c=caps; supported[38]=8;
    event(&c,supported,sizeof supported);
    if (last_op!=0x0c7a) return false;
    EV(14,4,1,0x7a,12,0);
    if (last_op!=0x1005) return false;
    EV(14,11,1,5,16,0,0,4,0,8,0,0,0);
    if (last_op!=0x1009 || c.state!=ADDRESS) return false;
    caps=c;
    EV(14,10,1,9,16,0,0,0,0,0,0,0);
    if (c.state!=FAILED) return false;
    c=caps;
    EV(14,10,1,9,16,0,1,2,3,4,5,6);
    if (last_op!=0x0c13 || last_len!=248 || last_index!='Z') return false;
    EV(14,4,1,0x13,12,0);
    if (last_op!=0x0c24 || last_len!=3) return false;
    EV(14,4,1,0x24,12,0x11);
    if (last_op!=0x0c45 || c.state!=INQUIRY_MODE) return false;
    client legacy=c;
    EV(14,4,1,0x45,12,0);
    u8 extended[257]={0x2f,255,1,1,2,3,4,5,6,1,0,0,5,0,4,0,0,4,9,'K','e','y'};
    event(&c,extended,sizeof extended);
    if (c.count!=1 || strcmp(c.name[0],"Key") || c.major[0]!=5 ||
        c.clock[0][0]!=4 || c.clock[0][1]!=0x80) return false;
    c=legacy;
    EV(14,4,1,0x45,12,0x11);
    if (c.mtu!=1024 || c.credits!=8 || c.state!=SCAN || last_op!=0x0401) return false;
    EV(2,15,1,1,2); /* truncated */
    if (c.count) return false;
    EV(2,15,1,1,2,3,4,5,6,1,0,0,0,0,0,0,0);
    EV(1,1,0);
    request_name(&c,0);
    if (last_op!=0x0419 || c.state!=NAMING) return false;
    EV(7,10,0,1,2,3,4,5,7,'B','a','d');
    if (c.state!=NAMING) return false;
    EV(7,10,0,1,2,3,4,5,6,'K',10,'B');
    if (c.state!=READY || strcmp(c.name[0],"K?B")) return false;
    pair(&c,0);
    if (last_op!=0x0405 || last_clock!=0x8000 || last_repetition!=1) return false;
    EV(3,11,4,0,0,1,2,3,4,5,7,1,0);
    if (c.retried_page) return false;
    EV(3,11,4,0,0,1,2,3,4,5,6,1,0);
    if (!c.retried_page || last_clock || last_repetition!=2 || c.state!=CONNECT) return false;
    client retry=c;
    EV(3,11,4,0,0,1,2,3,4,5,6,1,0);
    if (c.state!=FAILED) return false;
    c=retry;
    EV(3,11,0,7,0,1,2,3,4,5,6,1,0);
    client initial=c;
    c.role=KEYS;
    EV(0x32,9,1,2,3,4,5,6,2,0,1);
    EV(0x3b,10,1,2,3,4,5,6,46,0,0,0);
    if (!c.passkey || c.number!=46 || c.state!=APPROVED) return false;
    c=initial; c.role=KEYS;
    EV(0x32,9,1,2,3,4,5,6,3,0,0);
    EV(0x33,10,1,2,3,4,5,6,42,0,0,0);
    if (c.state!=FAILED) return false;
    c=initial; c.role=AUDIO;
    EV(0x32,9,1,2,3,4,5,6,3,0,0);
    EV(0x33,10,1,2,3,4,5,6,42,0,0,0);
    if (c.state!=CHECK || c.consent) return false;
    confirm(&c,"audio-only");
    if (!c.consent || c.state!=APPROVED) return false;
    c=initial;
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
    caps=c;
    c=bad;
    key[24]=8; event(&c,key,sizeof key);
    EV(6,3,0,7,0);
    EV(8,4,0,7,0,2);
    if (last_op!=0x1408 || c.state!=KEY_SIZE) return false;
    EV(14,7,1,8,20,0,7,0,12);
    if (c.state!=FAILED) return false;
    c=bad;
    key[24]=8; event(&c,key,sizeof key);
    EV(6,3,0,7,0);
    EV(8,4,0,7,0,2);
    EV(14,7,1,8,20,0,7,0,16);
    if (c.state!=ONLINE) return false;
    c=caps;
    EV(8,4,0,7,0,1);
    if (c.state!=ONLINE) return false;
    EV(5,4,0,7,0,0x13);
    if (c.state!=READY) return false;
    c=bad;
    EV(6,3,0,7,0);
#undef EV
    return c.state==FAILED;
}
