/* Outgoing Classic HID boot keyboard and stereo AVDTP source.
   One encrypted link and two dynamic L2CAP channels per session. */
#include "btprofile.h"
#include "usb.h"
#include "xhci.h"
#include "sound.h"
#include "sbc.h"
#include "string.h"
#include "heap.h"
#include "timer.h"

enum { LIMIT=1024, SIGNAL=1, LOCAL=0x40, QUEUE=12 };
typedef struct {
    u16 remote, mtu;
    u8 req, config;
    bool ours, theirs, open, retried;
    u8 options[72],used;
} channel;
enum stage { DOWN, OPENING, BOOT, KEYS_READY, DISCOVER, CAPS, SET, OPEN, START, PLAY, PAUSED, DRAIN, ERROR };
typedef struct {
    int role, state;
    u16 handle, mtu, credits, max_credits;
    channel ch[2];
    u8 serial, label, sink;
    u64 candidates;
    u8 pending_signal, boot_retries;
    u8 response[LIMIT], remaining;
    unsigned response_size;
    u64 retry_at, interrupt_at, initiate_at;
    struct { u16 size; u8 data[96]; } tx[QUEUE];
    unsigned in,out;
    /* One outbound L2CAP frame may span several HCI credits. */
    u8 frame[LIMIT+8];
    unsigned total,sent;
    u8 packet[LIMIT+4];
    unsigned used;
    u8 usb[LIMIT+8];
    unsigned received;
    u64 deadline, epoch;
    u32 timestamp, epoch_sample;
    u16 sequence;
    sbc_state encoder;
    bool test,unplug,query_boot,alternate_rate,alternate_method,both_rates;
    u64 boot_check;
    u32 reports;
} session;
static session link;
static u8 slot, input, output;
static u8 *rx,*tx;
static u32 mark, max_packet;
static bool reading;
static u16 get(const u8 *p) { return p[0]|(p[1]<<8); }
static void put(u8 *p,u16 v) { p[0]=v; p[1]=v>>8; }

static void transition(session *s,int state) {
    s->state=state;
    s->deadline=timer_ticks()+10ull*timer_hz();
}
static void stop_output(session *s) {
    if (!s->test && (s->state==PLAY || s->state==PAUSED)) sound_bt_route(0);
    if (!s->test && s->state==KEYS_READY) usb_bt_keys(0);
}
static void abort_link(session *s) {
    stop_output(s);
    s->state=ERROR;
}
bool profile_unplugged(void) { return link.unplug; }
void profile_stop(void) {
    if (link.state==DOWN) return;
    stop_output(&link);
    memset(&link,0,sizeof link);
}
void profile_detach(void) {
    profile_stop();
    slot=input=output=0;
    reading=false;
}
void profile_attach(u8 id,const u8 *cfg,u32 len) {
    bool hci=false;
    u8 ep[2]={0};
    u16 size[2]={0};
    for (u32 i=0;i+2<=len;) {
        const u8 *d=cfg+i;
        if (d[0]<2 || d[0]>len-i) return;
        if (d[1]==4) {
            if (hci) break;
            hci=d[0]>=9 && !d[3] && d[5]==0xe0 && d[6]==1 && d[7]==1;
        } else if (hci && d[1]==5 && d[0]>=7 && (d[3]&3)==2 && (d[2]&15)) {
            int j=d[2]>>7;
            ep[j]=2*(d[2]&15)+j;
            size[j]=get(d+4);
            if (!size[j] || size[j]>1024) return;
        }
        i+=d[0];
    }
    if (!ep[0] || !ep[1]) return;
    if (!rx) {
        void *mem=kmalloc(8191);
        if (!mem) return;
        rx=(u8 *)(((u64)mem+4095)&~4095ull);
        tx=rx+2048;
    }
    if (!xhci_open_endpoint(id,ep[0],XHCI_EP_BULK_OUT,size[0],0) ||
        !xhci_open_endpoint(id,ep[1],XHCI_EP_BULK_IN,size[1],0)) return;
    slot=id; input=ep[1]; output=ep[0]; max_packet=size[1];
}

static void queue(session *s,u16 cid,const u8 *p,unsigned n) {
    if (!cid || n>88 || s->in-s->out>=QUEUE) { abort_link(s); return; }
    unsigned at=s->in++%QUEUE;
    u8 *b=s->tx[at].data;
    put(b,s->handle|0x2000); put(b+2,n+4);
    put(b+4,n); put(b+6,cid);
    memcpy(b+8,p,n);
    s->tx[at].size=n+8;
}
static void signal(session *s,u8 code,u8 id,const u8 *data,u32 n) {
    u8 buf[88]={code,id};
    if (n>84) { abort_link(s); return; }
    put(buf+2,n); memcpy(buf+4,data,n);
    queue(s,SIGNAL,buf,n+4);
}
static void connect(session *s,int i) {
    u8 req[4];
    put(req,s->role==KEYS ? (i ? 0x13:0x11) : 0x19);
    put(req+2,LOCAL+i);
    transition(s,OPENING);
    signal(s,2,s->ch[i].req=++s->serial,req,4);
}
static void command(session *s,int state,u8 code) {
    u8 b[]={0,code,s->sink,4,1,0,7,6,0,0,0x12,0x1a,32,32};
    b[10]=s->encoder.rate44 ? 0x22:0x12;
    b[11]=s->encoder.loudness ? 0x19:0x1a;
    b[12]=b[13]=sbc_pool(&s->encoder);
    s->label=(s->label+1)&15;
    b[0]=s->label<<4;
    s->remaining=0;
    s->pending_signal=code;
    transition(s,state);
    queue(s,s->ch[0].remote,b,code==1 ? 2 : code==3 ? sizeof b : 3);
}
static void opened(session *s,int i) {
    channel *ch=&s->ch[i];
    if (ch->open || !ch->ours || !ch->theirs || !ch->remote) return;
    ch->open=true;
    if (s->role==KEYS) {
        /* Some keyboards wait for both channels before answering SET_PROTOCOL. */
        if (!s->ch[1].open || !s->ch[0].open) {
            if (s->ch[0].open && !s->ch[1].req)
                s->interrupt_at=timer_ticks()+1+timer_hz()/10;
            transition(s,OPENING);
        } else {
            const u8 boot=0x70;
            transition(s,BOOT);
            s->boot_check=timer_ticks()+2ull*timer_hz();
            queue(s,s->ch[0].remote,&boot,1);
        }
    } else if (!i) command(s,DISCOVER,1);
    else command(s,START,7);
}

/* Stop delivering input/audio now, but keep the link until the peer's
   close acknowledgment has left the controller or the deadline passes. */
static void drain(session *s) {
    if (s->state==ERROR) return;
    stop_output(s);
    transition(s,DRAIN);
    s->deadline=timer_ticks()+timer_hz();
}
static bool drained(session *s) {
    return (s->out==s->in && s->sent==s->total && s->credits==s->max_credits) ||
        timer_ticks()>=s->deadline;
}

/* Both HID and AVDTP use Basic L2CAP framing here. Do not silently
   accept an enhanced channel and then parse its control field as data.
   A continued request can split even the two-byte option header. */
static void configure_peer(session *s,channel *ch,u8 id,const u8 *p,unsigned n) {
    u8 reply[84]={0};
    put(reply,ch->remote);
    unsigned flags=get(p+2);
    if (flags>1 || n-4>sizeof ch->options-ch->used) {
        ch->used=0;
        put(reply+4,2);
        signal(s,5,id,reply,6);
        return;
    }
    memcpy(ch->options+ch->used,p+4,n-4);
    ch->used+=n-4;
    if (flags) { signal(s,5,id,reply,6); return; }
    unsigned len=ch->used,unknown=0,mtu=ch->mtu;
    ch->used=0;
    bool basic=false;
    for (unsigned at=0;at<len;) {
        const u8 *opt=ch->options+at;
        if (len-at<2 || opt[1]>len-at-2) { abort_link(s); return; }
        unsigned type=opt[0]&127,bytes=opt[1]+2;
        if (type==1 && bytes==4) mtu=get(opt+2);
        else if (type==4 && bytes==11) basic|=opt[2]!=0;
        else if (type==2 && bytes==4) { /* Peer controls its own flush timeout. */ }
        else if (!(opt[0]&128)) {
            memcpy(reply+6+unknown,opt,bytes);
            unknown+=bytes;
        }
        at+=bytes;
    }
    unsigned size=6;
    if (unknown) {
        put(reply+4,3);
        size+=unknown;
    } else if (basic) {
        put(reply+4,1);
        reply[6]=4; reply[7]=9;
        size+=11;
    } else if (mtu<48) {
        put(reply+4,1);
        reply[6]=1; reply[7]=2; put(reply+8,48);
        size+=4;
    } else {
        ch->mtu=mtu;
        ch->theirs=true;
    }
    signal(s,5,id,reply,size);
}

static void control(session *s,u8 code,u8 id,const u8 *p,unsigned n) {
    u8 reply[12]={0};
    if (!id || s->state==DRAIN) return;
    if (code==2 && n==4) {
        /* Profiles run only after authentication and encryption. Some
           devices initiate the signalling link immediately after pairing.
           Accept only the selected service and one channel per purpose. */
        u16 remote=get(p+2),psm=get(p);
        int i=(s->role==KEYS && psm==0x13) ? 1:0;
        bool expected=s->role==KEYS ? (i ? s->ch[0].remote!=0:psm==0x11)
                                     : s->role==AUDIO && psm==0x19;
        channel *ch=&s->ch[i];
        if (expected && s->state==OPENING && remote>=64 && remote!=s->ch[1-i].remote &&
            !ch->remote && !ch->req) {
            if (i) s->interrupt_at=0;
            else s->initiate_at=0;
            ch->req=id;
            ch->remote=remote;
            ch->mtu=672;
            put(reply,LOCAL+i); put(reply+2,remote);
            signal(s,3,id,reply,8);
            put(reply,remote); put(reply+2,0);
            reply[4]=1; reply[5]=2; put(reply+6,LIMIT);
            signal(s,4,ch->config=++s->serial,reply,8);
            return;
        }
        put(reply+2,get(p+2)); put(reply+4,2); signal(s,3,id,reply,8); return;
    }
    if (code==10 && n==2) {
        u16 type=get(p);
        put(reply,type); put(reply+2,type==2 ? 0:1);
        signal(s,11,id,reply,type==2 ? 8:4); return;
    }
    if (code==8 && n<=84) { signal(s,9,id,p,n); return; }
    if (n<2) return;
    u16 local=code==3 && n>=4 ? get(p+2):get(p);
    if (local<LOCAL || local>LOCAL+1) return;
    int i=local-LOCAL;
    channel *ch=&s->ch[i];
    if (!ch->req) return;
    if (code==3 && n==8 && id==ch->req && !ch->remote) {
        if (get(p+4)==1) return;
        if (get(p+4) || get(p)<64 || get(p)==s->ch[1-i].remote) { abort_link(s); return; }
        ch->remote=get(p); ch->mtu=672;
        put(reply,ch->remote); reply[4]=1; reply[5]=2; put(reply+6,LIMIT);
        signal(s,4,ch->config=++s->serial,reply,8);
    } else if (ch->remote && code==4 && n>=4) {
        configure_peer(s,ch,id,p,n);
    } else if (code==5 && n>=6 && ch->remote && id==ch->config) {
        if (get(p+4)==4) return;
        /* Some peers reject an explicit MTU and propose a lower one.
           Retry once with their value, or omit the rejected option. */
        u16 result=get(p+4);
        if (!ch->retried && !ch->ours && !get(p+2) && (result==1 || result==3) &&
            n==10 && p[6]==1 && p[7]==2) {
            u16 proposed=get(p+8);
            if (result==1 && (proposed<48 || proposed>LIMIT)) { abort_link(s); return; }
            ch->retried=true;
            put(reply,ch->remote);
            reply[4]=1; reply[5]=2; put(reply+6,proposed);
            signal(s,4,ch->config=++s->serial,reply,result==1 ? 8:4);
            return;
        }
        if (get(p+4) || get(p+2)) { abort_link(s); return; }
        ch->ours=true;
    } else if (code==6 && n==4 && get(p+2)==ch->remote) {
        signal(s,7,id,p,4); drain(s); return;
    }
    if (s->state!=ERROR) opened(s,i);
}

/* A headset may advertise several codecs in any order. Visit each
   unused audio sink once, including when a capability request is refused. */
static void next_sink(session *s) {
    for (int id=1;id<=62;id++) {
        u64 bit=1ull<<id;
        if (!(s->candidates&bit)) continue;
        s->candidates&=~bit;
        s->sink=id<<2;
        command(s,CAPS,2);
        return;
    }
    abort_link(s);
}

/* Single-packet requests from the sink have their own transaction labels.
   Keep the audio route reserved during suspend. */
static void sink_request(session *s,const u8 *p,unsigned n) {
    u8 reply[12]={p[0]|2,p[1],1,0,7,6,0,0,0x32,0x1b,12,32};
    unsigned bytes=2;
    bool active=s->state==PLAY || s->state==PAUSED;
    if (p[1]==1 && n==2) {
        reply[2]=(active || s->state==OPEN || s->state==START || s->ch[1].req) ? 6:4;
        reply[3]=0;
        bytes=4;
    } else if ((p[1]==2 || p[1]==12) && n==3 && p[2]==4) {
        bytes=sizeof reply;
    } else if (p[1]==4) {
        /* GET_CONFIGURATION reports the negotiated SBC settings, not
           the entire capability range advertised during discovery. */
        if (n!=3 || p[2]!=4 || !(active || s->state==OPEN || s->state==START)) {
            reply[0]|=1;
            reply[2]=n!=3 ? 0x11 : p[2]!=4 ? 0x12 : 0x31;
            bytes=3;
        } else {
            reply[8]=s->encoder.rate44 ? 0x22:0x12;
            reply[9]=s->encoder.loudness ? 0x19:0x1a;
            reply[10]=reply[11]=sbc_pool(&s->encoder);
            bytes=sizeof reply;
        }
    } else if (p[1]==8 || p[1]==10) {
        if (n!=3 || p[2]!=4 || (!active && s->state!=OPEN && s->state!=START)) {
            reply[0]|=1;
            reply[2]=n!=3 ? 0x11 : p[2]!=4 ? 0x12 : 0x31;
            bytes=3;
        } else {
            queue(s,s->ch[0].remote,reply,bytes);
            drain(s);
            return;
        }
    } else if (p[1]==7 || p[1]==9) {
        if (n!=3 || p[2]!=4 || (p[1]==7 ? s->state!=PAUSED : s->state!=PLAY)) {
            reply[0]|=1;
            reply[2]=n>2 ? p[2]&0xfc : 0;
            reply[3]=n!=3 ? 0x11 : p[2]!=4 ? 0x12 : 0x31;
            bytes=4;
        } else if (p[1]==9) transition(s,PAUSED);
        else {
            s->epoch=timer_ticks();
            s->epoch_sample=s->timestamp;
            transition(s,PLAY);
        }
    } else {
        reply[0]=p[0]|1;
    }
    queue(s,s->ch[0].remote,reply,bytes);
}

static void avdtp(session *s,const u8 *p,unsigned n) {
    if (n>=2 && !(p[0]&15)) { sink_request(s,p,n); return; }
    if (!n || (p[0]>>4)!=s->label || !s->pending_signal) return;
    /* AVDTP signalling can be split independently of ACL and USB.
       Only assemble accepted responses to our outstanding request. */
    unsigned type=(p[0]>>2)&3;
    if (type) {
        if ((p[0]&3)!=2 || n<2) return;
        if (type==1) {
            if (n<3 || p[2]!=s->pending_signal || p[1]<2 || n-1>LIMIT) return;
            s->remaining=p[1]-1;
            s->response[0]=p[0]&0xf3;
            memcpy(s->response+1,p+2,n-2);
            s->response_size=n-1;
            return;
        }
        if (!s->remaining) return;
        if ((type==3)!=(s->remaining==1) || n-1>LIMIT-s->response_size) {
            s->remaining=0;
            return;
        }
        memcpy(s->response+s->response_size,p+1,n-1);
        s->response_size+=n-1;
        if (--s->remaining) return;
        p=s->response;
        n=s->response_size;
    }
    if (n<2 || p[1]!=s->pending_signal) return;
    if ((p[0]&15)==3 || (p[0]&15)==1) {
        if (s->state==SET && s->alternate_rate && (p[0]&15)==3) {
            /* Both rates advertised, but the sink rejected 48 kHz.
               A fresh transaction label prevents a late reply matching. */
            s->alternate_rate=false;
            s->encoder.rate44=true;
            command(s,SET,3);
        } else if (s->state==SET && s->alternate_method && (p[0]&15)==3) {
            s->alternate_method=false;
            s->encoder.loudness=true;
            s->alternate_rate=s->both_rates;
            if (s->both_rates) s->encoder.rate44=false;
            command(s,SET,3);
        } else if (s->state==CAPS || s->state==SET) next_sink(s);
        else abort_link(s);
        return;
    }
    if ((p[0]&15)!=2) return;
    s->pending_signal=0;
    if (s->state==DISCOVER && p[1]==1) {
        for (unsigned j=2;j+1<n;j+=2) {
            if ((p[j]&2) || (p[j+1]&0xf8)!=8) continue;
            s->candidates|=1ull<<(p[j]>>2);
        }
        next_sink(s);
    } else if (s->state==CAPS && p[1]==2) {
        for (unsigned j=2;j+2<=n;) {
            if (p[j+1]>n-j-2) break;
            if (p[j]==7 && p[j+1]>=6 && p[j+2]==0 && p[j+3]==0 &&
                (p[j+4]&0x30) && (p[j+4]&2) && (p[j+5]&0x18)==0x18 && (p[j+5]&3) &&
                p[j+6]>=2 && p[j+6]<=32 && p[j+7]>=12 && p[j+7]>=p[j+6]) {
                s->both_rates=s->alternate_rate=(p[j+4]&0x30)==0x30;
                s->alternate_method=(p[j+5]&3)==3;
                s->encoder.rate44=!(p[j+4]&0x10);
                s->encoder.pool=p[j+7]<32 ? p[j+7]:32;
                s->encoder.loudness=!(p[j+5]&2);
                command(s,SET,3);
                return;
            }
            j+=2+p[j+1];
        }
        next_sink(s);
    } else if (s->state==SET && p[1]==3) command(s,OPEN,6);
    else if (s->state==OPEN && p[1]==6) connect(s,1);
    else if (s->state==START && p[1]==7) {
        if (s->ch[1].mtu<13+sbc_bytes(&s->encoder)) { abort_link(s); return; }
        transition(s,PLAY); s->epoch=timer_ticks();
        if (!s->test) sound_bt_route(s->encoder.rate44 ? 44100:48000);
    }
}

/* Some boot keyboards switch modes but lose the SET_PROTOCOL reply
   while waking. Ask for the mode once. Never guess a report layout. */
static void query_mode(session *s) {
    const u8 get_protocol=0x60;
    s->query_boot=true;
    s->retry_at=s->boot_check=0;
    queue(s,s->ch[0].remote,&get_protocol,1);
}

static void data(session *s,u16 cid,const u8 *p,unsigned n) {
    if (s->state==DRAIN) return;
    if (cid==SIGNAL) {
        while (n>=4 && s->state!=ERROR) {
            unsigned size=get(p+2);
            if (size>n-4) return;
            control(s,p[0],p[1],p+4,size);
            p+=size+4; n-=size+4;
        }
    } else if (cid==LOCAL && s->ch[0].open) {
        if (s->role==AUDIO) avdtp(s,p,n);
        else if (n==1 && p[0]==0x15 && (s->state==KEYS_READY || s->state==BOOT)) {
            /* HID Virtual Cable Unplug on the control channel only.
               Release held modifiers before asking HCI to close. */
            s->unplug=true;
            abort_link(s);
        } else if (s->state==BOOT && s->query_boot) {
            if (n==2 && p[0]==0xa0 && !p[1]) transition(s,KEYS_READY);
            else if (!(n==1 && !p[0])) abort_link(s);
        } else if (s->state==BOOT && n==1) {
            if (!p[0]) transition(s,KEYS_READY);
            else if (p[0]==3) query_mode(s);
            else if (p[0]==1 && s->boot_retries<3) {
                /* HID NOT_READY while the keyboard is waking up. */
                s->boot_retries++;
                s->retry_at=timer_ticks()+1+timer_hz()/5;
            }
            else abort_link(s);
        }
    } else if (cid==LOCAL+1 && s->state==KEYS_READY && s->role==KEYS &&
               (n==9 || n==10) && p[0]==0xa1) {
        /* Only boot reports on the already authenticated HID channel.
           Some keyboards omit the keyboard report ID in boot mode. */
        if (n==10 && p[1]!=1) return;
        const u8 *keys=p+n-8;
        if (keys[1]) return;
        for (int i=2;i<8;i++) {
            if (keys[i] && keys[i]<4) return;
            for (int j=2;j<i;j++) if (keys[i] && keys[i]==keys[j]) return;
        }
        if (!s->test) usb_bt_keys(keys);
        s->reports++;
    }
}

/* HCI fragmentation is independent of USB packet size. */
static void acl(session *s,const u8 *p,unsigned n) {
    if (n<4 || get(p+2)!=n-4 || (get(p)&0xfff)!=s->handle || (p[1]&0xc0)) return;
    int boundary=(p[1]>>4)&3;
    if (boundary==1) { if (!s->used) return; }
    else s->used=0;
    n-=4;
    if (n>sizeof s->packet-s->used) { s->used=0; return; }
    memcpy(s->packet+s->used,p+4,n); s->used+=n;
    if (s->used<4) return;
    unsigned size=get(s->packet);
    if (size<=LIMIT && size+4>s->used) return;
    if (size+4==s->used) data(s,get(s->packet+2),s->packet+4,size);
    s->used=0;
}

/* An ACL packet can end at an exact multiple of the USB packet size.
   Consume one endpoint packet at a time so no short transfer is needed
   to release a finished report. L2CAP fragmentation is separate. */
static void usb_bytes(session *s,const u8 *p,unsigned n) {
    while (n && s->state!=ERROR) {
        unsigned goal=s->received<4 ? 4 : 4u+get(s->usb+2);
        if (goal>sizeof s->usb) { abort_link(s); return; }
        unsigned take=goal-s->received;
        if (take>n) take=n;
        memcpy(s->usb+s->received,p,take);
        s->received+=take;
        p+=take; n-=take;
        if (s->received>=4 && s->received==4u+get(s->usb+2)) {
            acl(s,s->usb,s->received);
            s->received=0;
        }
    }
}

/* Keep the original frame immutable while transmitting continuations.
   Never interleave signalling or another RTP frame on the same handle. */
static unsigned fragment(session *s,u8 *dst) {
    if (!s->credits || s->sent>=s->total || !s->mtu) return 0;
    unsigned n=s->total-s->sent;
    if (n>s->mtu) n=s->mtu;
    put(dst,s->handle|(s->sent ? 0x1000 : 0x2000));
    put(dst+2,n);
    memcpy(dst+4,s->frame+4+s->sent,n);
    s->sent+=n;
    s->credits--;
    return n+4;
}
static bool flush_frame(session *s) {
    while (s->sent<s->total) {
        unsigned n=fragment(s,tx);
        if (!n) return false;
        if (xhci_bulk(slot,output,tx,n,false)!=(int)n) {
            abort_link(s);
            return false;
        }
    }
    return true;
}
static void media_packet(session *s,u8 *dst,unsigned count) {
    unsigned bytes=sbc_bytes(&s->encoder),n=13+count*bytes;
    put(dst,s->handle|0x2000); put(dst+2,n+4);
    put(dst+4,n); put(dst+6,s->ch[1].remote);
    u8 *rtp=dst+8;
    rtp[0]=0x80; rtp[1]=96;
    rtp[2]=s->sequence>>8; rtp[3]=s->sequence++;
    for (int k=0;k<4;k++) rtp[4+k]=s->timestamp>>(24-k*8);
    rtp[8]='Z'; rtp[9]='e'; rtp[10]='l'; rtp[11]='r'; rtp[12]=count;
    for (unsigned k=0;k<count;k++) {
        i16 pcm[128];
        if (s->test) memset(pcm,0,sizeof pcm);
        else sound_bt_pull(pcm);
        sbc_frame(&s->encoder,pcm,rtp+13+k*bytes);
    }
}

static void stream(session *s) {
    /* Prefer one packet, but allow a small controller to split a frame. */
    u32 bytes=sbc_bytes(&s->encoder);
    u32 cap=s->mtu<17+bytes ? 13+bytes : s->mtu-4;
    if (cap>s->ch[1].mtu) cap=s->ch[1].mtu;
    if (cap>LIMIT) cap=LIMIT;
    u32 per=(cap-13)/bytes;
    if (!per) { abort_link(s); return; }
    if (per>15) per=15; /* RTP frame count is a four-bit field. */
    u64 elapsed=timer_ticks()-s->epoch;
    unsigned rate=s->encoder.rate44 ? 44100:48000;
    u32 due=(u32)(elapsed*rate/timer_hz())-(s->timestamp-s->epoch_sample);
    if (due>rate) { s->epoch=timer_ticks(); s->epoch_sample=s->timestamp; return; }
    for (int j=0;j<16 && due>=64 && s->credits;j++) {
        unsigned count=due/64;
        if (count>per) count=per;
        media_packet(s,s->frame,count);
        s->sent=0;
        s->total=17+count*bytes;
        s->timestamp+=count*64; due-=count*64;
        if (!flush_frame(s)) return;
    }
}
void profile_credit(u16 handle,u16 count) {
    if (link.handle!=handle) return;
    u32 available=link.credits+count;
    link.credits=available>link.max_credits ? link.max_credits:available;
}
void profile_run(u16 handle,int role,u16 mtu,u16 credits) {
    session *s=&link;
    if (role==LINK || s->state==ERROR) return;
    if (s->state==DOWN) {
        /* A completion left by the previous handle cannot be input for
           the newly selected peer, even if the controller reused its ID. */
        if (reading && xhci_bulk_finished(slot,input,max_packet,mark)!=XHCI_NOT_YET)
            reading=false;
        if (!slot || mtu<48 || !credits) { abort_link(s); return; }
        s->handle=handle; s->role=role; s->mtu=mtu;
        s->credits=s->max_credits=credits;
        transition(s,OPENING);
        s->initiate_at=timer_ticks()+1+timer_hz()/8;
    }
    if (s->handle!=handle || s->role!=role) { abort_link(s); return; }
    if (reading) {
        int bytes=xhci_bulk_finished(slot,input,max_packet,mark);
        if (bytes!=XHCI_NOT_YET) {
            reading=false;
            if (bytes<0) { abort_link(s); return; }
            if (bytes) usb_bytes(s,rx,bytes);
        }
    }
    if (!reading) {
        reading=xhci_bulk_queue(slot,input,rx,max_packet,&mark);
        if (!reading) { abort_link(s); return; }
    }
    if (s->state==ERROR) return;
    if (s->state==DRAIN && drained(s)) { s->unplug=true; return; }
    if (s->state!=PLAY && s->state!=PAUSED && s->state!=KEYS_READY &&
        timer_ticks()>=s->deadline) { abort_link(s); return; }
    if (s->state==OPENING && s->initiate_at && timer_ticks()>=s->initiate_at) {
        s->initiate_at=0;
        connect(s,0);
        if (s->state==ERROR) return;
    }
    if (s->state==OPENING && s->interrupt_at && timer_ticks()>=s->interrupt_at) {
        s->interrupt_at=0;
        connect(s,1);
        if (s->state==ERROR) return;
    }
    if (s->state==BOOT && s->boot_check && timer_ticks()>=s->boot_check &&
        s->out==s->in && s->sent==s->total) {
        query_mode(s);
        if (s->state==ERROR) return;
    }
    if (s->state==BOOT && s->retry_at && timer_ticks()>=s->retry_at) {
        const u8 boot=0x70;
        s->retry_at=0;
        queue(s,s->ch[0].remote,&boot,1);
        if (s->state==ERROR) return;
    }
    if (!flush_frame(s)) return;
    while (s->out!=s->in && s->credits) {
        unsigned i=s->out++%QUEUE;
        s->sent=0;
        s->total=s->tx[i].size-4;
        memcpy(s->frame,s->tx[i].data,s->tx[i].size);
        if (!flush_frame(s)) return;
    }
    if (s->state==PLAY) stream(s);
}
const char *profile_status(void) {
    switch (link.state) {
    case DRAIN: return "Closing Bluetooth channels";
    case DOWN: return "Encrypted link";
    case PAUSED: return "SBC stereo suspended";
    case PLAY: return "SBC stereo streaming";
    case KEYS_READY: return "Classic keyboard ready";
    case ERROR: return "Profile failed, disconnect";
    default: return "Opening profile";
    }
}

/* Exercise both directions of channel configuration without a radio. */
static void test_open(session *s,int i) {
    u8 peer[]={80+i,0,LOCAL+i,0,0,0,0,0};
    control(s,3,s->ch[i].req,peer,8);
    control(s,4,9,peer+2,4);
    control(s,5,s->ch[i].config,peer+2,6);
}
bool profile_test(void) {
    static session s;
    s=(session){.test=true,.role=AUDIO,.state=OPENING};
    s.ch[0]=(channel){.remote=80,.mtu=672,.req=1};
    const u8 enhanced[]={LOCAL,0,0,0,4,9,3,1,0,0,0,0,0,0,0};
    control(&s,4,5,enhanced,sizeof enhanced);
    if (s.ch[0].theirs || get(s.tx[0].data+16)!=1 ||
        s.tx[0].data[18]!=4 || s.tx[0].data[20]!=0) return false;
    const u8 unknown_opt[]={LOCAL,0,0,0,0x44,1,0};
    control(&s,4,6,unknown_opt,sizeof unknown_opt);
    if (s.ch[0].theirs || get(s.tx[1].data+16)!=3 || s.tx[1].data[18]!=0x44) return false;
    const u8 opt_first[]={LOCAL,0,1,0,1},opt_last[]={LOCAL,0,0,0,2,0,2,0xc4,1,1};
    control(&s,4,7,opt_first,sizeof opt_first);
    if (s.ch[0].theirs || s.ch[0].used!=1) return false;
    control(&s,4,8,opt_last,sizeof opt_last);
    if (!s.ch[0].theirs || s.ch[0].mtu!=512 || s.ch[0].used) return false;
    for (int k=0;k<2;k++) {
        s=(session){.test=true,.role=k ? AUDIO:KEYS,.handle=1,.state=OPENING,.initiate_at=10};
        u8 inbound[]={k ? 0x11:0x19,0,80,0};
        control(&s,2,8,inbound,4);
        if (!s.initiate_at || s.ch[0].remote || get(s.tx[0].data+16)!=2) return false;
        inbound[0]=k ? 0x19:0x11;
        control(&s,2,9,inbound,4);
        if (s.initiate_at || s.ch[0].remote!=80 || get(s.tx[1].data+12)!=LOCAL) return false;
        u8 config[]={LOCAL,0,0,0,0,0};
        control(&s,4,10,config,4);
        control(&s,5,s.ch[0].config,config,6);
        if (!s.ch[0].open || (k ? s.state!=DISCOVER:!s.interrupt_at)) return false;
    }
    s=(session){.test=true,.role=KEYS,.mtu=1024,.handle=1};
    connect(&s,0);
    u8 peer[]={80,0,LOCAL,0,0,0,0,0};
    control(&s,3,s.ch[0].req,peer,8);
    u8 original=s.ch[0].config;
    u8 lower[]={LOCAL,0,0,0,1,0,1,2,0xa0,2};
    control(&s,5,original,lower,sizeof lower);
    if (s.ch[0].config==original || !s.ch[0].retried || s.in!=3 ||
        get(s.tx[2].data+18)!=672) return false;
    control(&s,5,original,peer+2,6);
    if (s.ch[0].ours) return false;
    control(&s,5,s.ch[0].config,peer+2,6);
    if (!s.ch[0].ours) return false;
    s=(session){.test=true,.role=KEYS,.mtu=1024,.handle=1};
    connect(&s,0); test_open(&s,0);
    if (s.state!=OPENING || !s.interrupt_at || s.ch[1].req) return false;
    const u8 inbound[]={0x13,0,81,0};
    control(&s,2,12,inbound,4);
    if (s.interrupt_at || s.ch[1].remote!=81 || s.ch[1].open) return false;
    const u8 config_in[]={LOCAL+1,0,0,0,0,0};
    control(&s,4,13,config_in,4);
    control(&s,5,s.ch[1].config,config_in,6);
    if (s.state!=BOOT) return false;
    /* Interrupt configuration may finish first. Do not select the boot
       protocol until both channels have been fully configured. */
    s=(session){.test=true,.role=KEYS,.mtu=1024,.handle=1};
    connect(&s,0);
    control(&s,3,s.ch[0].req,peer,8);
    control(&s,2,12,inbound,4);
    control(&s,4,13,config_in,4);
    control(&s,5,s.ch[1].config,config_in,6);
    if (s.state!=OPENING || s.ch[0].open || !s.ch[1].open) return false;
    control(&s,4,14,peer+2,4);
    control(&s,5,s.ch[0].config,peer+2,6);
    if (s.state!=BOOT || s.interrupt_at) return false;
    const u8 close[]={LOCAL+1,0,81,0};
    control(&s,6,15,close,4);
    if (s.state!=DRAIN || drained(&s) || s.tx[(s.in-1)%QUEUE].data[8]!=7) return false;
    s.out=s.in;
    if (!drained(&s)) return false;
    s=(session){.test=true,.role=KEYS,.mtu=1024,.handle=1};
    connect(&s,0); test_open(&s,0);
    s.interrupt_at=0; connect(&s,1);
    test_open(&s,1);
    const u8 *request=s.tx[(s.in-1)%QUEUE].data;
    if (s.state!=BOOT || get(request+6)!=80 || request[8]!=0x70) return false;
    const u8 ok=0,not_ready=1;
    const u8 unsupported=3,boot_mode[]={0xa0,0},report_mode[]={0xa0,1};
    data(&s,LOCAL,&unsupported,1);
    if (!s.query_boot || s.tx[(s.in-1)%QUEUE].data[8]!=0x60) return false;
    data(&s,LOCAL+1,boot_mode,2);
    if (s.state!=BOOT) return false;
    data(&s,LOCAL,report_mode,2);
    if (s.state!=ERROR) return false;
    s=(session){.test=true,.role=KEYS,.mtu=1024,.handle=1};
    connect(&s,0); test_open(&s,0);
    s.interrupt_at=0; connect(&s,1); test_open(&s,1);
    query_mode(&s);
    data(&s,LOCAL,boot_mode,2);
    if (s.state!=KEYS_READY) return false;
    s=(session){.test=true,.role=KEYS,.mtu=1024,.handle=1};
    connect(&s,0); test_open(&s,0);
    s.interrupt_at=0; connect(&s,1); test_open(&s,1);
    data(&s,LOCAL,&not_ready,1);
    if (!s.retry_at || s.state!=BOOT || s.boot_retries!=1) return false;
    data(&s,LOCAL,&ok,1);
    if (s.state!=KEYS_READY) return false;
    u8 first[]={1,32,6,0,10,0,65,0,0xa1,1};
    u8 end[]={1,16,8,0,2,0,4,0,0,0,0,0};
    acl(&s,end,sizeof end);
    acl(&s,first,sizeof first);
    end[0]=3; acl(&s,end,sizeof end);
    if (s.reports) return false;
    end[0]=1; acl(&s,end,sizeof end);
    if (s.reports!=1) return false;
    u8 boot[]={0xa1,2,0,4,0,0,0,0,0};
    data(&s,LOCAL+1,boot,sizeof boot);
    boot[4]=4;
    data(&s,LOCAL+1,boot,sizeof boot);
    if (s.reports!=2) return false;
    /* Each report crosses an endpoint boundary and an ACL boundary. */
    for (unsigned i=0;i<sizeof first;i++) usb_bytes(&s,first+i,1);
    usb_bytes(&s,end,8); usb_bytes(&s,end+8,4);
    if (s.reports!=3 || s.received || s.used) return false;
    const u8 unplug=0x15;
    data(&s,LOCAL+1,&unplug,1);
    if (s.unplug || s.state!=KEYS_READY) return false;
    data(&s,LOCAL,&unplug,1);
    if (!s.unplug || s.state!=ERROR) return false;
    s.unplug=false;
    s.state=KEYS_READY;
    u8 bad[]={1,32,255,255,0};
    usb_bytes(&s,bad,sizeof bad);
    if (s.state!=ERROR) return false;
    s=(session){.test=true,.role=AUDIO,.mtu=1024,.state=DISCOVER,
                .pending_signal=1,.label=14};
    s.ch[0].remote=80;
    const u8 list[]={0xe2,1,4,8,8,8,12,8,18,8};
    const u8 other[]={0xf2,2,7,6,0,2,0,0,0,0};
    const u8 reject[]={0x03,2,0x31};
    avdtp(&s,list,sizeof list);
    if (s.sink!=4) return false;
    avdtp(&s,other,sizeof other);
    if (s.sink!=8 || s.label!=0) return false;
    avdtp(&s,reject,sizeof reject);
    if (s.sink!=12 || s.state!=CAPS) return false;
    const u8 low[]={0x12,2,1,0,7,6,0,0,0x22,0x19,2,21};
    avdtp(&s,low,sizeof low);
    if (s.state!=SET || !s.encoder.loudness || sbc_bytes(&s.encoder)!=50) return false;
    const u8 *config=s.tx[(s.in-1)%QUEUE].data;
    if (config[18]!=0x22 || config[19]!=0x19 || config[20]!=21 || config[21]!=21) return false;
    u8 short_packet[122]={0};
    media_packet(&s,short_packet,2);
    if (get(short_packet+4)!=113 || short_packet[22]!=0xb8 || short_packet[23]!=21 ||
        short_packet[71]!=0x9c || short_packet[121]) return false;
    s=(session){.test=true,.role=AUDIO,.mtu=1024,.handle=1};
    connect(&s,0); test_open(&s,0);
    const u8 sinks[]={0x12,1,4,8};
    const u8 caps[]={0x22,2,1,0,7,6,0,0,0xff,0xff,2,53};
    avdtp(&s,sinks,sizeof sinks);
    const u8 start_caps[]={0x26,3,2,1,0,7};
    const u8 mid_caps[]={0x2a,6,0,0};
    const u8 end_caps[]={0x2e,0xff,0xff,2,53};
    avdtp(&s,start_caps,sizeof start_caps);
    avdtp(&s,end_caps,sizeof end_caps);
    if (s.remaining || s.state!=CAPS) return false;
    avdtp(&s,start_caps,sizeof start_caps);
    avdtp(&s,mid_caps,sizeof mid_caps);
    if (s.remaining!=1 || s.state!=CAPS) return false;
    avdtp(&s,end_caps,sizeof end_caps);
    if (s.response_size!=sizeof caps || memcmp(s.response,caps,sizeof caps)) return false;
    if (s.state!=SET || s.tx[5].data[18]!=0x12) return false;
    const u8 refused[]={0x33,3,7,0x29},stale[]={0x32,3};
    avdtp(&s,refused,sizeof refused);
    if (s.state!=SET || !s.encoder.rate44 || s.alternate_rate ||
        s.tx[(s.in-1)%QUEUE].data[18]!=0x22) return false;
    avdtp(&s,stale,2);
    if (s.state!=SET) return false;
    /* Exercise a receiver rejecting both SNR rates before accepting
       loudness allocation. Keep the normal success path below intact. */
    static session fallback;
    fallback=s;
    fallback.out=fallback.in;
    const u8 retry[]={0x43,3,7,0x29};
    avdtp(&fallback,retry,sizeof retry);
    if (fallback.state!=SET || !fallback.encoder.loudness || fallback.encoder.rate44 ||
        fallback.alternate_method || fallback.tx[fallback.out%QUEUE].data[19]!=0x19) return false;
    const u8 set[]={0x42,3},opened_ok[]={0x52,6},started[]={0x62,7};
    avdtp(&s,set,2); avdtp(&s,opened_ok,2); test_open(&s,1);
    avdtp(&s,started,2);
    if (s.state!=PLAY) return false;
    s.out=s.in;
    const u8 query[]={0x80,4,4};
    avdtp(&s,query,3);
    const u8 *reply=s.tx[s.out%QUEUE].data+8;
    if (reply[0]!=0x82 || reply[8]!=0x22 || reply[9]!=0x1a || reply[10]!=32 || reply[11]!=32) return false;
    s.out=s.in;
    avdtp(&s,query,2);
    if (s.tx[s.out%QUEUE].data[10]!=0x11) return false;
    s.out=s.in;
    const u8 suspend[]={0x90,9,4},resume[]={0xa0,7,4},wrong[]={0xb0,7,8};
    avdtp(&s,suspend,3);
    if (s.state!=PAUSED || s.tx[s.out%QUEUE].data[8]!=0x92) return false;
    avdtp(&s,wrong,3);
    if (s.state!=PAUSED || s.tx[(s.out+1)%QUEUE].data[11]!=0x12) return false;
    s.timestamp=128;
    avdtp(&s,resume,3);
    if (s.state!=PLAY || s.epoch_sample!=128 || s.timestamp!=128) return false;
    u8 payload[166]={0};
    media_packet(&s,payload,2);
    /* Reassemble one fragment per credit, including the short final one. */
    memcpy(s.frame,payload,165);
    s.total=161; s.mtu=48; s.sent=0;
    for (unsigned off=0;off<161;off+=48) {
        u8 part[52];
        if (fragment(&s,part)) return false;
        s.credits=1;
        unsigned n=fragment(&s,part);
        if (n!=(off==144 ? 21u:52u) || get(part)!=(off ? 0x1001:0x2001) ||
            get(part+2)!=n-4 || memcmp(part+4,payload+4+off,n-4)) return false;
    }
    if (s.sent!=161 || s.credits) return false;
    const u8 stop[]={0xd0,8,4};
    avdtp(&s,stop,3);
    if (s.state!=DRAIN || s.tx[(s.in-1)%QUEUE].data[8]!=0xd2) return false;
    /* Two silent frames, stereo, sequence zero, no write past end. */
    return get(payload)==0x2001 && get(payload+2)==161 && get(payload+4)==157 &&
           get(payload+6)==81 && payload[8]==0x80 && payload[20]==2 &&
           payload[21]==0x9c && payload[93]==0x9c && !payload[165] && s.sequence==1;
}
