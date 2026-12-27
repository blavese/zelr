#include "rtl8168.h"
/* A small IPv4 stack: ethernet, ARP, IP, ICMP, UDP, DHCP and DNS.
 *
 * There are no sockets. Frames arrive from the card into a queue, and a task
 * takes them out of it one at a time and runs them through everything below;
 * the card's interrupt does nothing but fill the queue. That split is the
 * only structure here, and the comment above the queue says what it cost to
 * learn that it was needed. */
#include "net.h"
#include "rng.h"
#include "wlan.h"
#include "netdev.h"
#include "timer.h"
#include "printf.h"
#include "string.h"
#include "heap.h"
#include "netpriv.h"
#include "io.h"
#include "tcp.h"
#include "sched.h"
#include "wait.h"
#include "theme.h"
#include "timesync.h"
#include "zone.h"

#define ETH_P_IP   0x0800
#define ETH_P_ARP  0x0806

#define IP_ICMP 1
#define IP_UDP  17

void net_poll(void);

static inline u16 hs(u16 v) { return (u16)((v << 8) | (v >> 8)); }
static inline u32 hl(u32 v) {
    return ((v & 0xFFu) << 24) | ((v & 0xFF00u) << 8) |
           ((v >> 8) & 0xFF00u) | ((v >> 24) & 0xFFu);
}

typedef struct {
    u8  dst[6], src[6];
    u16 type;
} __attribute__((packed)) eth_t;

typedef struct {
    u16 htype, ptype;
    u8  hlen, plen;
    u16 oper;
    u8  sha[6]; u32 spa;
    u8  tha[6]; u32 tpa;
} __attribute__((packed)) arp_t;

typedef struct {
    u8  ver_ihl, tos;
    u16 len, id, frag;
    u8  ttl, proto;
    u16 csum;
    u32 src, dst;
} __attribute__((packed)) ip_t;

typedef struct {
    u8  type, code;
    u16 csum, id, seq;
} __attribute__((packed)) icmp_t;

typedef struct {
    u16 sport, dport, len, csum;
} __attribute__((packed)) udp_t;

typedef struct {
    u8  op, htype, hlen, hops;
    u32 xid;
    u16 secs, flags;
    u32 ciaddr, yiaddr, siaddr, giaddr;
    u8  chaddr[16];
    u8  sname[64], file[128];
    u32 cookie;
    u8  options[312];
} __attribute__((packed)) dhcp_t;

static u8    my_mac[6];
static ipv4_t my_ip, my_mask, my_gw, my_dns;
static bool  bound = false;

static const u8 BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

/* --- arp cache ---------------------------------------------------------- */

#define ARP_N 16
static struct { ipv4_t ip; u8 mac[6]; bool used; } arp_cache[ARP_N];

static void arp_store(ipv4_t ip, const u8 *mac) {
    for (int i = 0; i < ARP_N; i++)
        if (arp_cache[i].used && arp_cache[i].ip == ip) {
            memcpy(arp_cache[i].mac, mac, 6);
            return;
        }
    for (int i = 0; i < ARP_N; i++)
        if (!arp_cache[i].used) {
            arp_cache[i].used = true;
            arp_cache[i].ip = ip;
            memcpy(arp_cache[i].mac, mac, 6);
            return;
        }
    arp_cache[0].ip = ip;                       /* evict the first */
    memcpy(arp_cache[0].mac, mac, 6);
}

static bool arp_get(ipv4_t ip, u8 *out) {
    for (int i = 0; i < ARP_N; i++)
        if (arp_cache[i].used && arp_cache[i].ip == ip) {
            memcpy(out, arp_cache[i].mac, 6);
            return true;
        }
    return false;
}

/* --- checksums ---------------------------------------------------------- */

static u16 checksum(const void *data, u32 len, u32 start) {
    const u8 *p = (const u8 *)data;
    u32 sum = start;
    while (len > 1) { sum += (u32)((p[0] << 8) | p[1]); p += 2; len -= 2; }
    if (len) sum += (u32)(p[0] << 8);
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (u16)(~sum & 0xFFFF);
}

/* --- transmit ----------------------------------------------------------- */

static u8 txbuf[1600];

static void eth_send(const u8 *dst, u16 type, const void *payload, u16 len) {
    if ((u32)sizeof(eth_t) + len > sizeof(txbuf)) return;

    /* Filling the buffer and handing it over are one step. See above. */
    bool were_on = interrupts_enabled();
    if (were_on) cli();

    eth_t *e = (eth_t *)txbuf;
    memcpy(e->dst, dst, 6);
    memcpy(e->src, my_mac, 6);
    e->type = hs(type);
    memcpy(txbuf + sizeof(eth_t), payload, len);
    netdev_send(txbuf, (u16)(sizeof(eth_t) + len));

    if (were_on) sti();
}

static void arp_send(u16 oper, const u8 *target_mac, ipv4_t target_ip) {
    arp_t a;
    a.htype = hs(1);
    a.ptype = hs(ETH_P_IP);
    a.hlen = 6; a.plen = 4;
    a.oper = hs(oper);
    memcpy(a.sha, my_mac, 6);
    a.spa = hl(my_ip);
    memcpy(a.tha, target_mac, 6);
    a.tpa = hl(target_ip);
    eth_send(oper == 1 ? BCAST : target_mac, ETH_P_ARP, &a, sizeof(a));
}

/* One turn of a wait that found nothing yet: the processor goes to somebody
 * else for a tick.
 *
 * Every wait in this file and in tcp.c used to be a loop around net_poll that
 * ended when timer_ticks() passed a deadline. From a kernel task that works.
 * From a system call it never ends: int 0x80 is an interrupt gate, so the whole
 * call runs with interrupts off, the timer never ticks, and a deadline counted
 * in ticks never comes. Answers that did arrive still worked, because net_poll
 * asks the card directly, and that is why it went unnoticed. A peer that never
 * answered -- a firewalled port, a silent name server, a web server that took
 * the connection and then hung -- stopped the machine for good: the clock
 * frozen, the shell gone, nothing left but the power button.
 *
 * Sleeping instead of spinning is what lets the clock move. The task is put
 * down for a tick, something else runs -- the idle task at worst, which runs
 * with interrupts on -- and the scheduler hands the processor back once the
 * tick has passed. Every other program now runs while one waits on the
 * network, which none could before, and on a machine with several processors
 * the kernel lock is given back rather than held against all of them for the
 * length of a timeout.
 *
 * Before there are tasks there is nobody to hand the processor to, and nothing
 * in the stack waits then; halting with interrupts on is the fallback.
 *
 * Put down until the next frame arrives, or a tick at most, rather than for
 * the tick whatever happens. The handshake, the answer to a request and every
 * acknowledgement of a send are waited for here, and a wait that could have
 * ended in a fraction of a millisecond sat out the rest of the tick: on the
 * wire, connections that took 11 ms took 18 or 28 whenever one landed badly.
 * The card's interrupt wakes the wait (net_receive); a card that is only
 * polled wakes nobody and the tick is the limit, as it was. */
static u8 net_arrived;               /* the address a waiter sleeps on */

void net_wait(void) {
    if (task_current()) { wait_on(&net_arrived, 10); return; }
    if (interrupts_enabled()) hlt();
}

void net_wake(void) { wake_all(&net_arrived); }

static bool resolve_mac(ipv4_t ip, u8 *out, u32 timeout_ms) {
    /* Anything off our subnet goes via the gateway. */
    if (my_mask && ((ip & my_mask) != (my_ip & my_mask)) && my_gw) ip = my_gw;

    if (arp_get(ip, out)) return true;

    u64 deadline = timer_ticks() + (timeout_ms * timer_hz()) / 1000u;
    for (int tries = 0; tries < 4; tries++) {
        arp_send(1, BCAST, ip);
        u64 wait = timer_ticks() + (timer_hz() / 4);
        while (timer_ticks() < wait) {
            net_poll();
            if (arp_get(ip, out)) return true;
            if (timer_ticks() > deadline) return false;
            net_wait();
        }
        if (timer_ticks() > deadline) break;
    }
    return arp_get(ip, out);
}

static u16 ip_id = 1;

static bool ip_send(ipv4_t dst, u8 proto, const void *payload, u16 len) {
    u8 pkt[1500];
    /* Checked before the ARP, so an oversized payload costs nothing and can
       never be copied past the end of the staging buffer. */
    if ((u32)sizeof(ip_t) + len > sizeof(pkt)) return false;

    u8 mac[6];
    if (!resolve_mac(dst, mac, 2000)) return false;

    ip_t *ip = (ip_t *)pkt;
    ip->ver_ihl = 0x45;
    ip->tos = 0;
    ip->len = hs((u16)(sizeof(ip_t) + len));
    ip->id = hs(ip_id++);
    ip->frag = 0;
    ip->ttl = 64;
    ip->proto = proto;
    ip->csum = 0;
    ip->src = hl(my_ip);
    ip->dst = hl(dst);
    ip->csum = hs(checksum(ip, sizeof(ip_t), 0));

    memcpy(pkt + sizeof(ip_t), payload, len);
    eth_send(mac, ETH_P_IP, pkt, (u16)(sizeof(ip_t) + len));
    return true;
}

u16  np_hs(u16 v) { return hs(v); }
u32  np_hl(u32 v) { return hl(v); }
u32  np_nl(u32 v) { return hl(v); }
bool np_ip_send(ipv4_t dst, u8 proto, const void *payload, u16 len) {
    return ip_send(dst, proto, payload, len);
}

/* --- receive ------------------------------------------------------------ */

static volatile bool  ping_got;
static volatile u16   ping_seq;

static volatile bool  dhcp_offer_got, dhcp_ack_got;
static volatile ipv4_t dhcp_offer_ip, dhcp_server_ip;
static volatile ipv4_t dhcp_mask, dhcp_gw, dhcp_dns;
static u32 dhcp_xid;
static volatile bool dhcp_asking;
static volatile u32 link_generation;
static const char *dhcp_result = "idle";
static char dhcp_zone[40];

static volatile bool  dns_got;
static volatile ipv4_t dns_result;
static volatile u16   dns_port;
static u8 dns_query[512];
static u16 dns_query_size;

static void handle_arp(const u8 *p, u16 len) {
    if (len < sizeof(arp_t)) return;
    const arp_t *a = (const arp_t *)p;
    ipv4_t spa = hl(a->spa), tpa = hl(a->tpa);

    arp_store(spa, a->sha);

    if (hs(a->oper) == 1 && my_ip && tpa == my_ip)
        arp_send(2, a->sha, spa);            /* somebody is asking for us */
}

static void handle_icmp(const ip_t *ip, const u8 *p, u16 len) {
    if (len < sizeof(icmp_t)) return;
    const icmp_t *ic = (const icmp_t *)p;

    if (ic->type == 8) {                     /* echo request: answer it */
        u8 reply[1500 - sizeof(ip_t)];
        if (len > sizeof(reply)) return;
        memcpy(reply, p, len);
        icmp_t *r = (icmp_t *)reply;
        r->type = 0;
        r->csum = 0;
        r->csum = hs(checksum(reply, len, 0));
        ip_send(hl(ip->src), IP_ICMP, reply, len);
    } else if (ic->type == 0) {              /* echo reply to ours */
        if (hs(ic->seq) == ping_seq) ping_got = true;
    }
}

static const u8 *dhcp_option(const dhcp_t *d, u16 len, u8 want, u8 *len_out) {
    const u8 *o = d->options;
    /* Replies often use less than the full options array. */
    const u8 *end = (const u8 *)d + len;
    while (o < end && *o != 0xFF) {
        u8 code = *o++;
        if (code == 0) continue;
        if (o >= end) break;
        u8 l = *o++;
        if (end - o < l) break;
        if (code == want) { if (len_out) *len_out = l; return o; }
        o += l;
    }
    return 0;
}

static void handle_dhcp(const u8 *p, u16 len) {
    if (!dhcp_asking || len < 240) return;
    const dhcp_t *d = (const dhcp_t *)p;
    if (d->xid != dhcp_xid || d->op != 2 || d->htype != 1 || d->hlen != 6 ||
        d->cookie != hl(0x63825363u) || memcmp(d->chaddr, my_mac, 6)) return;

    u8 l = 0;
    const u8 *t = dhcp_option(d, len, 53, &l);
    if (!t || l < 1) return;

    if (t[0] == 2 && !dhcp_offer_got && d->yiaddr) { /* OFFER */
        dhcp_offer_ip = hl(d->yiaddr);
        const u8 *sid = dhcp_option(d, len, 54, &l);
        dhcp_server_ip = (sid && l >= 4)
            ? ((ipv4_t)sid[0] << 24 | (ipv4_t)sid[1] << 16 | (ipv4_t)sid[2] << 8 | sid[3])
            : hl(d->siaddr);
        dhcp_offer_got = true;
    } else if (t[0] == 5 && dhcp_offer_got && !dhcp_ack_got &&
               hl(d->yiaddr) == dhcp_offer_ip) { /* ACK */
        const u8 *m = dhcp_option(d, len, 1, &l);
        if (m && l >= 4) dhcp_mask = (ipv4_t)m[0] << 24 | (ipv4_t)m[1] << 16 | (ipv4_t)m[2] << 8 | m[3];
        const u8 *g = dhcp_option(d, len, 3, &l);
        if (g && l >= 4) dhcp_gw = (ipv4_t)g[0] << 24 | (ipv4_t)g[1] << 16 | (ipv4_t)g[2] << 8 | g[3];
        const u8 *n = dhcp_option(d, len, 6, &l);
        if (n && l >= 4) dhcp_dns = (ipv4_t)n[0] << 24 | (ipv4_t)n[1] << 16 | (ipv4_t)n[2] << 8 | n[3];
        /* RFC 4833 option 101 is a TZ database name, without a NUL.
           Ignore binary, oversized and unknown names. */
        const u8 *tz = dhcp_option(d, len, 101, &l);
        dhcp_zone[0] = 0;
        if (tz && l && l < sizeof(dhcp_zone)) {
            u8 i = 0;
            while (i < l && tz[i] >= 33 && tz[i] <= 126) i++;
            if (i == l) { memcpy(dhcp_zone, tz, l); dhcp_zone[l] = 0; }
        }
        dhcp_ack_got = true;
    }
}

static void handle_dns_reply(const u8 *p, u16 len);
static void handle_sntp_reply(u16 dport, const u8 *p, u16 len);

static void handle_udp(const ip_t *ip, const u8 *p, u16 len) {
    if (len < sizeof(udp_t)) return;
    const udp_t *u = (const udp_t *)p;
    u16 dport = hs(u->dport);
    const u8 *body = p + sizeof(udp_t);
    u16 blen = (u16)(len - sizeof(udp_t));

    if (dport == 68) {
        u16 size = hs(u->len);
        if (hs(u->sport) == 67 && size >= sizeof(udp_t) && size <= len)
            handle_dhcp(body, (u16)(size - sizeof(udp_t)));
    }
    else if (dport >= 39000 && dport < 40000) handle_sntp_reply(dport, body, blen);
    else if (dns_port && dport == dns_port && hs(u->sport) == 53 &&
             hl(ip->src) == my_dns && hl(ip->dst) == my_ip) {
        u16 size = hs(u->len);
        if (size >= sizeof(udp_t) && size <= len)
            handle_dns_reply(body, (u16)(size - sizeof(udp_t)));
    }
}

static void handle_ip(const u8 *p, u16 len) {
    if (len < sizeof(ip_t)) return;
    const ip_t *ip = (const ip_t *)p;
    if ((ip->ver_ihl >> 4) != 4) return;

    u16 ihl = (u16)((ip->ver_ihl & 0x0F) * 4);
    u16 total = hs(ip->len);
    if (ihl < sizeof(ip_t) || total < ihl || total > len) return;

    ipv4_t dst = hl(ip->dst);
    /* Accept our own address, broadcast, and anything while unbound so the
       DHCP reply is not thrown away before we have an address. */
    const u8 *body = p + ihl;
    u16 blen = (u16)(total - ihl);
    if (my_ip && dst != my_ip && dst != 0xFFFFFFFFu && bound) {
        /* A server may unicast its answer to the offered address while
           ordinary traffic still uses the current address. */
        if (!dhcp_asking || ip->proto != IP_UDP || blen < sizeof(udp_t) ||
            hs(((const udp_t *)body)->dport) != 68) return;
    }

    if (ip->proto == IP_ICMP) handle_icmp(ip, body, blen);
    else if (ip->proto == IP_UDP) handle_udp(ip, body, blen);
    else if (ip->proto == 6) tcp_input(hl(ip->src), body, blen);
}

/* --- the queue between the card and the stack --------------------------- */
/*
 * A frame that has arrived, and the stack that reads it, used to be the same
 * call. The card raised an interrupt, the handler walked the receive ring,
 * and every frame in it went straight into the code below, all of it on
 * whichever task happened to be interrupted and all of it with interrupts
 * off. It worked for one frame at a time and it was not survivable.
 *
 * What it does when a frame has to be answered is the part that killed it.
 * Answering means ip_send, and ip_send needs the peer's hardware address, and
 * not having one means resolve_mac, which broadcasts a request and then waits
 * for the reply by polling the card -- which walks the receive ring, and
 * hands whatever is in it to the stack, which answers, which polls. There is
 * no bottom to that. Each turn of it costs about five kilobytes of stack
 * between the staging buffers in ip_send and its caller, a kernel stack is
 * thirty two, and the seventh turn writes through the end of it into the heap
 * block underneath. Then a fault, on a stack that is no longer a stack, so
 * the fault handler faults, and the processor gives up.
 *
 * That is not a hypothetical. It is the triple fault on a VMware machine with
 * a working network: a burst of frames arrives about ten seconds in, the host
 * logs a few hundred it could not deliver because the ring never drained, and
 * the guest is gone. On a boot where nothing happened to arrive in that
 * window it did not happen at all, which is what made it look random.
 *
 * So the two halves are separated. The interrupt copies frames into here and
 * returns, which is all an interrupt should ever do. The stack runs them from
 * an ordinary task, with interrupts on and a stack it owns.
 *
 * The recursion still exists -- a frame delivered here can still need an
 * address resolved, which still polls -- but it is now bounded, counted, and
 * happening somewhere it can afford to.
 */
#define RXQ_FRAMES    64
#define RXQ_FRAME_MAX 1536

typedef struct {
    u16 len;
    u8  data[RXQ_FRAME_MAX];
} rxq_slot_t;

static rxq_slot_t *rxq;
static volatile u32 rxq_head;        /* where the card writes */
static volatile u32 rxq_tail;        /* where the stack reads */
static u32 rxq_dropped;
static u32 rxq_deepest;

/* Delivery is one frame at a time and does not nest.
 *
 * It used to be able to, on purpose: a frame whose answer needs an address
 * resolved broadcasts an ARP request and then polls for the reply, and the
 * reply is a frame, so handling it meant going round again. Allowing that to
 * a bounded depth would work and would cost another five kilobytes of kernel
 * stack per level, on top of the sixteen the deepest task here already uses.
 *
 * There is a cheaper answer, because the nesting was never general. The only
 * thing a send inside a delivery can be waiting for is an address, so that
 * is the only thing the wait has to look at. arp_only below walks the queue
 * and handles the ARP frames in it, leaving everything else exactly where it
 * is for the drain that is already running to pick up in its own time. It
 * costs a couple of hundred bytes and it cannot recurse, because ARP has no
 * answer that needs an address resolved.
 */
static volatile u32   deliver_depth;
static void *volatile deliver_owner;

u32 net_rx_queued(void) {
    u32 h = rxq_head, t = rxq_tail;
    return (h >= t) ? h - t : RXQ_FRAMES - t + h;
}

u32 net_rx_dropped(void) { return rxq_dropped; }
u32 net_rx_deepest(void) { return rxq_deepest; }

/* Called by every driver, from its interrupt handler or from its poll. It
   copies and returns; nothing above the card runs here. */
void net_receive(const u8 *frame, u16 len) {
    if (!rxq || len < sizeof(eth_t) || len > RXQ_FRAME_MAX) return;

    u32 head = rxq_head;
    u32 next = (head + 1) % RXQ_FRAMES;
    if (next == rxq_tail) { rxq_dropped++; return; }   /* nobody is draining */

    rxq[head].len = len;
    memcpy(rxq[head].data, frame, len);
    /* The length is written before the slot is published, because the
       consumer reads the two in that order. */
    __sync_synchronize();
    rxq_head = next;

    u32 depth = net_rx_queued();
    if (depth > rxq_deepest) rxq_deepest = depth;
    wake_all(&net_arrived);          /* whoever is waiting has something to look at */
}

static u16 frame_type(const rxq_slot_t *slot) {
    const eth_t *e = (const eth_t *)slot->data;
    return hs(e->type);
}

static void deliver(const u8 *frame, u16 len) {
    const eth_t *e = (const eth_t *)frame;
    const u8 *body = frame + sizeof(eth_t);
    u16 blen = (u16)(len - sizeof(eth_t));

    switch (hs(e->type)) {
        case ETH_P_ARP: handle_arp(body, blen); break;
        case ETH_P_IP:  handle_ip(body, blen);  break;
        default: break;
    }
}

/* The ARP frames waiting, and nothing else.
 *
 * A slot that has been handled is emptied rather than removed: the queue is
 * a ring and there is no taking something out of the middle of one. The
 * drain skips empty slots, and the producer never looks at a slot between
 * the tail and the head, so writing to one here is safe. */
static void arp_only(void) {
    if (!rxq) return;
    /* One pass of the queue at most. The head moves while this runs, and a
       card delivering faster than this can walk would otherwise keep it here
       for as long as the flood lasted. */
    u32 n = 0;
    for (u32 i = rxq_tail; i != rxq_head && n < RXQ_FRAMES;
         i = (i + 1) % RXQ_FRAMES, n++) {
        if (rxq[i].len < sizeof(eth_t)) continue;
        if (frame_type(&rxq[i]) != ETH_P_ARP) continue;
        u16 len = rxq[i].len;
        rxq[i].len = 0;
        handle_arp(rxq[i].data + sizeof(eth_t), (u16)(len - sizeof(eth_t)));
    }
}

/* Everything waiting, handed to the stack one frame at a time.
 *
 * Nothing is allowed in here twice. Another task is turned away -- it will
 * get its turn, and the frames it wants are not going anywhere. The same
 * task arriving again is a send inside a delivery, and that gets arp_only,
 * which is the only thing it can actually be waiting for. */
static void net_deliver(void) {
    if (!rxq) return;

    /* Taking the turn is one step. Two tasks that both read the flag as
       clear before either set it are two tasks inside the stack at once,
       and the window between the two is a few instructions: small enough
       never to be seen and large enough to happen. */
    void *me = (void *)task_current();
    bool were_on = interrupts_enabled();
    if (were_on) cli();
    bool mine = !deliver_depth;
    if (mine) { deliver_owner = me; deliver_depth = 1; }
    if (were_on) sti();

    if (!mine) {
        if (deliver_owner == me) arp_only();
        return;
    }

    /* A frame is copied out before its slot is released, so a card filling
       the queue behind us cannot write over the one being read. The budget
       is one pass: a flood must not keep a caller in here indefinitely when
       what it came for has already gone past. */
    for (u32 n = 0; n < RXQ_FRAMES; n++) {
        u32 tail = rxq_tail;
        if (tail == rxq_head) break;

        u16 len = rxq[tail].len;
        if (len >= sizeof(eth_t) && len <= RXQ_FRAME_MAX) {
            u8 frame[RXQ_FRAME_MAX];
            memcpy(frame, rxq[tail].data, len);
            rxq_tail = (tail + 1) % RXQ_FRAMES;
            deliver(frame, len);
        } else {
            /* Empty: arp_only got to it first. */
            rxq_tail = (tail + 1) % RXQ_FRAMES;
        }
    }

    deliver_depth = 0;
    deliver_owner = 0;
}

/* The card first, so that anything sitting in its ring joins the queue, and
   then the queue. Every wait in this file and in tcp.c is a loop around this
   call, which is what makes a stack with no threads work at all. */
void net_poll(void) {
    netdev_poll();
    net_deliver();
}

/* Frames arrive whether or not anybody is waiting for them, and until this
   existed the only thing that ran the stack was a caller blocked on an
   answer. A connection nobody is currently reading from still has to be
   acknowledged, or the peer stops sending; so does an ARP request for our
   own address, which is how anything finds us in the first place.
 *
 * A hundredth of a second between passes is far below what a round trip
 * costs, and a caller that is waiting is spinning on net_poll anyway and
 * does not depend on this. But it was a hundred passes a second on a machine
 * with nothing arriving. A card with an interrupt hands each frame over from
 * it (net_receive), which wakes this, so for one of those the task sleeps
 * until a frame comes, a second at most; a card that is only heard when it is
 * asked -- the USB one -- is still asked a hundred times a second. */
/* A wireless network joined is asked for an address, as a cable is at
   startup, from wherever it was joined; one left forgets its address, which
   the network may give to somebody else once we have gone.
 *
 * Asked once any exchange already going has ended: one begun before the join
 * (the shell's dhcp typed a moment early) was asking a network that was not
 * there yet, and taking it for this one's left the machine joined with no
 * address. */
/* A USB or virtual adapter may come up immediately, while the Realtek
   PHY may finish negotiating seconds after the network service starts. */
static void net_follow_carrier(void) {
    static bool joined, wanted;
    if (!gbe_up() && !wlan_is_network()) return;
    bool now = gbe_up() ? gbe_link() : wlan_state() == WLAN_CONNECTED;
    static u64 retry;
    static unsigned delay;
    if (now && !joined) {
        wanted=true;
        delay=10;
        retry=timer_ticks();
    }
    /* Allow a switch to finish forwarding after link negotiation. */
    if (gbe_up() && now && !my_ip && timer_ticks()>=retry) wanted=true;
    if (wanted && now && !net_dhcp_busy()) {
        wanted = false;
        if (!my_ip) {
            net_dhcp_start();
            retry=timer_ticks()+(u64)delay*timer_hz();
            if (delay<60) delay=delay>30 ? 60 : delay*2;
        }
    }
    if (!now && joined) {
        wanted = false;
        link_generation++;
        dhcp_result = "idle";
        my_ip = my_mask = my_gw = my_dns = 0;
        zone_network(0);
        bound = false;
        memset(arp_cache, 0, sizeof(arp_cache));
    }
    joined = now;
}

static void net_task(void) {
    for (;;) {
        net_follow_carrier();
        net_poll();
        wait_on(&net_arrived, netdev_interrupts() ? 1000 : 10);
    }
}

void net_start_service(void) {
    static bool started;
    if (started) return;
    started = true;
    task_create("net", net_task);
}


/* --- udp ---------------------------------------------------------------- */

static bool udp_send_to(ipv4_t dst, u16 sport, u16 dport,
                        const void *data, u16 len, bool broadcast) {
    u8 pkt[1400];
    if (len + sizeof(udp_t) > sizeof(pkt)) return false;

    udp_t *u = (udp_t *)pkt;
    u->sport = hs(sport);
    u->dport = hs(dport);
    u->len   = hs((u16)(sizeof(udp_t) + len));
    u->csum  = 0;                            /* optional in IPv4, left off */
    memcpy(pkt + sizeof(udp_t), data, len);

    u16 total = (u16)(sizeof(udp_t) + len);

    if (broadcast) {
        u8 ipbuf[1500];
        ip_t *ip = (ip_t *)ipbuf;
        ip->ver_ihl = 0x45; ip->tos = 0;
        ip->len = hs((u16)(sizeof(ip_t) + total));
        ip->id = hs(ip_id++); ip->frag = 0;
        ip->ttl = 64; ip->proto = IP_UDP; ip->csum = 0;
        /* DISCOVER and SELECTING use the unspecified source even when
           the existing address is still available to applications. */
        ip->src = sport == 68 && dport == 67 ? 0 : hl(my_ip);
        ip->dst = hl(0xFFFFFFFFu);
        ip->csum = hs(checksum(ip, sizeof(ip_t), 0));
        memcpy(ipbuf + sizeof(ip_t), pkt, total);
        eth_send(BCAST, ETH_P_IP, ipbuf, (u16)(sizeof(ip_t) + total));
        return true;
    }
    return ip_send(dst, IP_UDP, pkt, total);
}

bool net_udp_send(ipv4_t dst, u16 sport, u16 dport, const void *data, u16 len) {
    return udp_send_to(dst, sport, dport, data, len, false);
}

/* --- dhcp --------------------------------------------------------------- */

static void dhcp_build(dhcp_t *d, u8 type, ipv4_t req_ip, ipv4_t server) {
    memset(d, 0, sizeof(*d));
    d->op = 1; d->htype = 1; d->hlen = 6;
    d->xid = dhcp_xid;
    d->flags = hs(0x8000);                   /* please broadcast the reply */
    memcpy(d->chaddr, my_mac, 6);
    d->cookie = hl(0x63825363u);

    u8 *o = d->options;
    *o++ = 53; *o++ = 1; *o++ = type;        /* message type */
    if (req_ip) {
        *o++ = 50; *o++ = 4;
        *o++ = (u8)(req_ip >> 24); *o++ = (u8)(req_ip >> 16);
        *o++ = (u8)(req_ip >> 8);  *o++ = (u8)req_ip;
    }
    if (server) {
        *o++ = 54; *o++ = 4;
        *o++ = (u8)(server >> 24); *o++ = (u8)(server >> 16);
        *o++ = (u8)(server >> 8);  *o++ = (u8)server;
    }
    *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 101;
    *o++ = 0xFF;
}

static u32 dhcp_generation;

static bool dhcp_connected(void) {
    return netdev_up() && (!gbe_up() || gbe_link()) && (!wlan_is_network() || wlan_state() == WLAN_CONNECTED);
}

static bool dhcp_begin(void) {
    bool enabled = interrupts_enabled();
    if (enabled) cli();
    bool start = !dhcp_asking && dhcp_connected();
    if (start) {
        dhcp_generation = link_generation;
        dhcp_asking = true;
    }
    if (enabled) sti();
    return start;
}

static bool dhcp_current(void) {
    return dhcp_generation == link_generation && dhcp_connected();
}

static bool dhcp_exchange(u32 timeout_ms) {
    if (!dhcp_current()) return false;
    dhcp_xid = 0x5A4C5200u ^ (u32)timer_ticks();
    dhcp_offer_got = dhcp_ack_got = false;
    dhcp_mask = dhcp_gw = dhcp_dns = 0;

    dhcp_t d;
    dhcp_build(&d, 1, 0, 0);                 /* DISCOVER */
    udp_send_to(0xFFFFFFFFu, 68, 67, &d, sizeof(d), true);

    u64 deadline = timer_ticks() + (timeout_ms * timer_hz()) / 1000u;
    while (!dhcp_offer_got && dhcp_current() && timer_ticks() < deadline) {
        net_poll();
        if (!dhcp_offer_got) net_wait();
    }
    if (!dhcp_offer_got || !dhcp_current()) return false;

    dhcp_build(&d, 3, dhcp_offer_ip, dhcp_server_ip);   /* REQUEST */
    udp_send_to(0xFFFFFFFFu, 68, 67, &d, sizeof(d), true);

    while (!dhcp_ack_got && dhcp_current() && timer_ticks() < deadline) {
        net_poll();
        if (!dhcp_ack_got) net_wait();
    }
    if (!dhcp_ack_got || !dhcp_current()) return false;

    /* A timeout keeps the previous configuration intact. Only an ACK
       replaces it, and a different route invalidates cached neighbours. */
    if (my_ip != dhcp_offer_ip || my_gw != dhcp_gw || my_mask != dhcp_mask)
        memset(arp_cache, 0, sizeof(arp_cache));

    my_ip   = dhcp_offer_ip;
    my_mask = dhcp_mask ? dhcp_mask : 0xFFFFFF00u;
    my_gw   = dhcp_gw;
    my_dns  = dhcp_dns;
    zone_network(dhcp_zone);
    bound = true;
    return true;
}

static bool dhcp_finish(bool success) {
    dhcp_result = success ? "configured" : dhcp_current() ? "failed" : "idle";
    dhcp_asking = false;
    return success;
}

bool net_dhcp(u32 timeout_ms) {
    return dhcp_begin() && dhcp_finish(dhcp_exchange(timeout_ms));
}

bool net_dhcp_busy(void) { return dhcp_asking; }
const char *net_dhcp_status(void) {
    return dhcp_asking ? "requesting" : dhcp_result;
}

static void dhcp_task(void) {
    bool bound = dhcp_finish(dhcp_exchange(6000));
    /* With an address, the time: a clock out by years fails every
       certificate (timesync.h). In this task, so nobody waits for it. The
       settings are read again first, since this can come before anything
       else has read the file. */
    if (bound) {
        theme_reload();
        if (theme()->clock_net) timesync_now(theme_timeserver());
    }
    task_exit();
}

bool net_dhcp_start(void) {
    if (!dhcp_begin()) return false;
    if (!task_create("dhcp", dhcp_task)) return dhcp_finish(false);
    return true;
}

/* --- icmp echo ---------------------------------------------------------- */

int net_ping(ipv4_t dst, u32 timeout_ms) {
    if (!netdev_up() || !my_ip) return -1;

    static u16 seq = 0;
    seq++;
    ping_seq = seq;
    ping_got = false;

    u8 buf[64];
    icmp_t *ic = (icmp_t *)buf;
    ic->type = 8; ic->code = 0; ic->csum = 0;
    ic->id = hs(0x4E59); ic->seq = hs(seq);
    for (u32 i = sizeof(icmp_t); i < sizeof(buf); i++) buf[i] = (u8)i;
    ic->csum = hs(checksum(buf, sizeof(buf), 0));

    u64 start = timer_ticks();
    if (!ip_send(dst, IP_ICMP, buf, sizeof(buf))) return -1;

    u64 deadline = start + (timeout_ms * timer_hz()) / 1000u;
    while (!ping_got && timer_ticks() < deadline) {
        net_poll();
        if (!ping_got) net_wait();
    }
    if (!ping_got) return -1;

    u64 elapsed = timer_ticks() - start;
    return (int)((elapsed * 1000u) / timer_hz());
}

/* --- dns ---------------------------------------------------------------- */

/* Match the uncompressed question we sent, including A and IN. A
   temporary resolver error must leave the retry timer running. A real
   negative answer ends the wait. See RFC 1035, 5452 and 9520. */
static void handle_dns_reply(const u8 *p, u16 len) {
    u32 off = dns_query_size;
    if (dns_got || off < 17 || len < off ||
        p[0] != dns_query[0] || p[1] != dns_query[1] ||
        (p[2] & 0xfa) != 0x80 || p[4] != 0 || p[5] != 1) return;
    for (u32 i = 12; i < off; i++) {
        u8 a = p[i], b = dns_query[i];
        if (a >= 'A' && a <= 'Z') a += 'a'-'A';
        if (b >= 'A' && b <= 'Z') b += 'a'-'A';
        if (a != b) return;
    }
    int code = p[3] & 15;
    if (code == 2) return;                         /* SERVFAIL */
    u16 an = (u16)((p[6] << 8) | p[7]);
    for (u32 a = 0; !code && a < an; a++) {
        /* Advance over a possibly compressed owner without following
           pointers. Keep offsets wide so a bad length cannot wrap. */
        for (;;) {
            if (off >= len) return;
            u8 n = p[off++];
            if (!n) break;
            if ((n & 0xc0) == 0xc0) {
                if (off >= len || ((u32)(n & 63)*256 + p[off]) >= off-1) return;
                off++;
                break;
            }
            if (n > 63) return;
            off += n;
        }
        if (off + 10 > len) return;
        u16 type = (u16)((p[off] << 8) | p[off+1]);
        u16 cls = (u16)((p[off+2] << 8) | p[off+3]);
        u16 size = (u16)((p[off+8] << 8) | p[off+9]);
        off += 10;
        if (off + size > len) return;
        if (type == 1 && cls == 1 && size == 4) {
            dns_result = (ipv4_t)p[off] << 24 | (ipv4_t)p[off+1] << 16 |
                         (ipv4_t)p[off+2] << 8 | p[off+3];
            dns_got = true;
            return;
        }
        off += size;
    }
    dns_result = 0;
    dns_got = true;
}

/* One question at a time.
 *
 * The answer is matched against an id kept in this file, and a wait now gives
 * the processor away. So a second program asking while the first waits would
 * take the id over, and the first would be handed the second one's answer:
 * a page from one site fetched from another site's address, with nothing
 * anywhere saying so. The one asking is remembered rather than just a flag,
 * so that a program ended while it waits can be let go of (net_abandon). */
static void *volatile dns_asker;
static void *volatile sntp_asker;      /* the same, for the time server's question below */

static bool dns_take(u32 timeout_ms) {
    void *me = (void *)task_current();
    if (!me) me = (void *)&dns_asker;          /* before there are tasks */
    u64 deadline = timer_ticks() + (timeout_ms * timer_hz()) / 1000u;
    for (;;) {
        bool were_on = interrupts_enabled();
        if (were_on) cli();
        bool mine = !dns_asker;
        if (mine) dns_asker = me;
        if (were_on) sti();
        if (mine) return true;
        if (timer_ticks() >= deadline) return false;
        net_wait();
    }
}

static bool ask_dns(const char *host, ipv4_t *out, u32 timeout_ms);

bool net_resolve(const char *host, ipv4_t *out, u32 timeout_ms) {
    if (!netdev_up() || !my_dns) return false;
    if (!dns_take(timeout_ms)) return false;
    bool ok = ask_dns(host, out, timeout_ms);
    dns_port = 0;
    dns_asker = 0;
    return ok;
}

/* A task that ends while it is inside the stack -- killed from another
   program, or by an interrupt from the keyboard -- never comes back to let go
   of what it held. Before a wait gave the processor away that could not
   happen; now it is the usual way a hung download is stopped. What it can
   hold is the one-at-a-time turn at delivery and the one-at-a-time question
   above, and either left held stops the network for everybody. */
void net_abandon(const void *task) {
    if (!task) return;
    bool were_on = interrupts_enabled();
    if (were_on) cli();
    if (deliver_owner == task) { deliver_depth = 0; deliver_owner = 0; }
    if (dns_asker == task) { dns_port = 0; dns_asker = 0; }
    if (sntp_asker == task) sntp_asker = 0;
    if (were_on) sti();
}

static bool ask_dns(const char *host, ipv4_t *out, u32 timeout_ms) {
    u8 nonce[4];
    rng_bytes(nonce, sizeof(nonce));
    dns_got = false;
    dns_result = 0;

    u8 *q = dns_query;
    u32 n = 0;
    q[n++] = nonce[0]; q[n++] = nonce[1];
    q[n++] = 0x01; q[n++] = 0x00;            /* recursion desired */
    q[n++] = 0; q[n++] = 1;                  /* one question */
    q[n++] = 0; q[n++] = 0;
    q[n++] = 0; q[n++] = 0;
    q[n++] = 0; q[n++] = 0;

    /* name, as length-prefixed labels */
    const char *s = host;
    while (*s) {
        const char *dot = s;
        while (*dot && *dot != '.') dot++;
        u32 l = (u32)(dot - s);
        if (l == 0 || l > 63 || n + l + 1 + 5 > sizeof(dns_query)) return false;
        q[n++] = (u8)l;
        for (u32 i = 0; i < l; i++) q[n++] = (u8)s[i];
        s = *dot ? dot + 1 : dot;
    }
    q[n++] = 0;
    q[n++] = 0; q[n++] = 1;                  /* A */
    q[n++] = 0; q[n++] = 1;                  /* IN */

    u16 sport = (u16)(49152 + ((nonce[2] & 63) << 8) + nonce[3]);
    dns_query_size = (u16)n;
    dns_port = sport;

    /* Asked more than once, because this is one UDP datagram each way and
       either of them is allowed to go missing. A resolver client that sends
       one query and gives up when nothing comes back reports that a name
       does not exist, which is a different and much more alarming thing
       than a packet having been dropped, and it is the answer everything
       above this gets told. The ARP above does the same for the same
       reason.
     *
       The identifier stays the same across the attempts: a late answer to
       the first query is a perfectly good answer to the second. */
    u64 deadline = timer_ticks() + (timeout_ms * timer_hz()) / 1000u;
    u64 gap = (timer_hz() * 3) / 4;             /* three quarters of a second */

    for (int tries = 0; tries < 3 && !dns_got; tries++) {
        if (!net_udp_send(my_dns, sport, 53, q, (u16)n)) return false;

        u64 until = timer_ticks() + gap;
        if (until > deadline || tries == 2) until = deadline;
        while (!dns_got && timer_ticks() < until) {
            net_poll();
            if (!dns_got) net_wait();
        }

        if (timer_ticks() >= deadline) break;
        gap *= 2;
    }

    if (!dns_got || !dns_result) return false;

    *out = dns_result;
    return true;
}

/* --- sntp ---------------------------------------------------------------
 *
 * One question to a time server and its answer (RFC 4330), forty eight bytes
 * each way. What the answer says is timesync.c's to read; this carries it.
 * The answer taken is the one that comes to the port asked from and whose
 * originate stamp is the transmit stamp sent, eight bytes of nonce, so a
 * stray packet, or one forged by something that did not see the question,
 * is not taken. One question at a time, as the resolver is. */
static volatile bool sntp_got;
static volatile u16  sntp_port;
static u8 sntp_nonce[8];
static u8 sntp_reply[48];

static void handle_sntp_reply(u16 dport, const u8 *p, u16 len) {
    if (sntp_got || dport != sntp_port || len < 48) return;
    for (int i = 0; i < 8; i++) if (p[24 + i] != sntp_nonce[i]) return;
    memcpy(sntp_reply, p, 48);
    sntp_got = true;
}

bool net_sntp(ipv4_t server, u16 port, const u8 nonce[8], u8 reply[48], u32 timeout_ms) {
    if (!netdev_up() || !my_ip || !server) return false;

    void *me = (void *)task_current();
    if (!me) me = (void *)&sntp_asker;
    u64 deadline = timer_ticks() + (timeout_ms * timer_hz()) / 1000u;
    for (;;) {
        bool were_on = interrupts_enabled();
        if (were_on) cli();
        bool mine = !sntp_asker;
        if (mine) sntp_asker = me;
        if (were_on) sti();
        if (mine) break;
        if (timer_ticks() >= deadline) return false;
        net_wait();
    }

    memcpy(sntp_nonce, nonce, 8);
    sntp_got = false;
    sntp_port = (u16)(39000 + timer_ticks() % 1000);
    u8 q[48];
    memset(q, 0, sizeof(q));
    q[0] = 0x23;                          /* no warning, version 4, a client */
    memcpy(q + 40, nonce, 8);             /* the transmit stamp, which the answer echoes */

    /* Asked again if nothing comes, as the resolver asks: one datagram each
       way, and either may be lost. */
    u64 gap = (timer_hz() * 3) / 4;
    for (int tries = 0; tries < 3 && !sntp_got; tries++) {
        if (!net_udp_send(server, sntp_port, port, q, sizeof(q))) break;
        u64 until = timer_ticks() + gap;
        if (until > deadline) until = deadline;
        while (!sntp_got && timer_ticks() < until) {
            net_poll();
            if (!sntp_got) net_wait();
        }
        if (timer_ticks() >= deadline) break;
        gap *= 2;
    }
    bool got = sntp_got;
    if (got) memcpy(reply, sntp_reply, 48);
    sntp_port = 0;
    sntp_asker = 0;
    return got;
}

/* --- helpers ------------------------------------------------------------ */

ipv4_t net_parse_ip(const char *s) {
    u32 parts[4] = { 0, 0, 0, 0 };
    int idx = 0;
    bool any = false;
    for (const char *p = s; *p; p++) {
        if (*p >= '0' && *p <= '9') { parts[idx] = parts[idx] * 10 + (u32)(*p - '0'); any = true; }
        else if (*p == '.') { if (++idx > 3) return 0; }
        else return 0;
    }
    if (!any || idx != 3) return 0;
    for (int i = 0; i < 4; i++) if (parts[i] > 255) return 0;
    return (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3];
}

void net_format_ip(ipv4_t ip, char *out) {
    u32 a = (ip >> 24) & 0xFF, b = (ip >> 16) & 0xFF, c = (ip >> 8) & 0xFF, d = ip & 0xFF;
    u32 n = 0;
    u32 vals[4] = { a, b, c, d };
    for (int i = 0; i < 4; i++) {
        u32 v = vals[i];
        if (v >= 100) out[n++] = (char)('0' + v / 100);
        if (v >= 10)  out[n++] = (char)('0' + (v / 10) % 10);
        out[n++] = (char)('0' + v % 10);
        if (i < 3) out[n++] = '.';
    }
    out[n] = 0;
}

void net_init(void) {
    if (!rxq) {
        rxq = (rxq_slot_t *)kmalloc(sizeof(rxq_slot_t) * RXQ_FRAMES);
        if (rxq) memset(rxq, 0, sizeof(rxq_slot_t) * RXQ_FRAMES);
    }
    rxq_head = rxq_tail = 0;
    rxq_dropped = rxq_deepest = 0;
    deliver_depth = 0;
    deliver_owner = 0;
    dns_asker = 0;

    memset(arp_cache, 0, sizeof(arp_cache));
    my_ip = my_mask = my_gw = my_dns = 0;
    bound = false;
    if (netdev_up()) memcpy(my_mac, netdev_mac(), 6);
}

bool  net_up(void)        { return netdev_up(); }
ipv4_t net_ip(void)       { return my_ip; }
ipv4_t net_gateway(void)  { return my_gw; }
ipv4_t net_netmask(void)  { return my_mask; }
ipv4_t net_dns(void)      { return my_dns; }
const u8 *net_mac(void)   { return my_mac; }
u32 net_rx_packets(void)  { return netdev_rx_count(); }
u32 net_tx_packets(void)  { return netdev_tx_count(); }
