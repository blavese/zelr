/* Single-head guest resize service. Only active on VMware SVGA.
   No host file, clipboard or guest command services are registered. */
#include "svga.h"
#include "io.h"
#include "string.h"
#include "printf.h"
#include "display.h"

enum { OPEN, SEND_SIZE, SEND_WORD, RECV_SIZE, RECV_WORD, ACK, CLOSE };
typedef struct { u32 id, high, low; } channel;
static channel control;
static bool connected, ping, registered;

bool vmfit_ready(void) { return connected && registered; }
static int cooldown;

/* VMware message port, using the four-byte transfer protocol. */
static u32 message(channel *ch, u32 op, u32 arg, u32 *value) {
    u32 a = 0x564d5868, b = arg, c = (op << 16) | 30;
    u32 d = (ch->id << 16) | 0x5658, si = ch->high, di = ch->low;
    __asm__ volatile("inl %%dx, %%eax"
                     : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(si), "+D"(di)
                     : : "memory", "cc");
    if (op == OPEN && (c & 0x10000)) *ch = (channel){d >> 16, si, di};
    if (value) *value = b;
    return c >> 16;
}

static bool send(channel *ch, const char *s) {
    u32 len = (u32)strlen(s);
    if (!(message(ch, SEND_SIZE, len, 0) & 1)) return false;
    for (u32 i = 0; i < len; i += 4) {
        u32 word = 0;
        memcpy(&word, s+i, len-i < 4 ? len-i : 4);
        if (!(message(ch, SEND_WORD, word, 0) & 1)) return false;
    }
    return true;
}

static int receive(channel *ch, char *s, u32 capacity) {
    u32 len;
    u32 flags = message(ch, RECV_SIZE, 0, &len);
    if (!(flags & 1)) return -1;
    if (!(flags & 2)) return 0;
    if (len >= capacity) return -1;
    for (u32 i = 0; i < len; i += 4) {
        u32 word;
        if (!(message(ch, RECV_WORD, 1, &word) & 1)) return -1;
        memcpy(s+i, &word, len-i < 4 ? len-i : 4);
    }
    s[len] = 0;
    return (message(ch, ACK, 1, 0) & 1) ? (int)len : -1;
}

static bool announce(const char *s) {
    channel ch = {0};
    char reply[128];
    if (!(message(&ch, OPEN, 0x49435052u | 0x80000000u, 0) & 1)) return false;
    bool ok = send(&ch, s) && receive(&ch, reply, sizeof(reply)) > 0 && reply[0] == '1';
    message(&ch, CLOSE, 0, 0);
    return ok;
}

static bool dimension(const char **s, u32 *n) {
    while (**s == ' ') (*s)++;
    *n = 0;
    while (**s >= '0' && **s <= '9') {
        *n = *n * 10 + *(*s)++ - '0';
        if (*n > 4096) return false;
    }
    return *n > 0;
}

bool vmfit_size(const char *request, u32 *w, u32 *h) {
    static const char simple[] = "Resolution_Set ";
    static const char topology[] = "DisplayTopology_Set ";
    const char *p;
    if (!strncmp(request, simple, sizeof(simple)-1)) {
        p = request + sizeof(simple)-1;
    } else if (!strncmp(request, topology, sizeof(topology)-1)) {
        /* One display at the origin. Never collapse a multi-head request
           onto one panel or silently discard its other rectangles. */
        p = request + sizeof(topology)-1;
        u32 count;
        if (!dimension(&p, &count) || count != 1) return false;
        while (*p == ' ') p++;
        if (*p++ != ',') return false;
        for (int axis = 0; axis < 2; axis++) {
            while (*p == ' ') p++;
            if (*p++ != '0' || *p != ' ') return false;
        }
    } else return false;
    u32 x, y;
    if (!dimension(&p, &x) || *p != ' ' || !dimension(&p, &y)) return false;
    while (*p == ' ') p++;
    if (*p || x < 640 || y < 480 || !display_score(x, y, 0, 0)) return false;
    *w = x;
    *h = y;
    return true;
}

void vmfit_close(void) {
    if (connected) message(&control, CLOSE, 0, 0);
    connected = registered = false;
    control = (channel){0};
}

/* Poll from the compositor, never from an interrupt or a drawing routine. */
void vmfit_poll(bool (*resize)(u32, u32)) {
    if (!svga_present()) return;
    if (cooldown) { cooldown--; return; }
    if (!connected) {
        u32 a,b,c,d;
        cpuid_read(0x40000000, &a,&b,&c,&d);
        if (b != 0x61774d56 || c != 0x4d566572 || d != 0x65726177) return;
        if (!(message(&control, OPEN, 0x4f4c4354u | 0x80000000u, 0) & 1)) goto failed;
        connected = ping = true;
        kputs("vmfit: display channel open\n");
    }
    /* An empty keepalive is legal only after an empty poll. If the
       previous batch filled its budget, fetch the queued request first. */
    if (ping && !send(&control, "")) goto failed;
    ping = false;
    for (int i = 0; i < 8; i++) {
        char request[512];
        int n = receive(&control, request, sizeof(request));
        if (n < 0) goto failed;
        if (!n) { ping = true; return; }
        const char *reply = "ERROR Unknown command";
        if (!strcmp(request, "reset")) {
            registered = false;
            reply = "OK ATR toolbox";
        }
        else if (!strcmp(request, "ping")) reply = "OK ";
        else if (!strcmp(request, "Capabilities_Register")) {
            announce("vmx.capability.unified_loop toolbox");
            announce("tools.set.version 2147483647");
            bool ok = announce("tools.capability.resolution_set 1");
            ok &= announce("tools.capability.resolution_server toolbox 1");
            registered = ok;
            announce("tools.capability.display_topology_set 1");
            kprintf("vmfit: registration %d\n", ok);
            reply = "OK ";
        } else {
            u32 w, h;
            if (vmfit_size(request, &w, &h))
                reply = resize(w, h) ? "OK " : "ERROR Unsupported size";
        }
        if (!send(&control, reply)) goto failed;
    }
    return;
failed:
    vmfit_close();
    cooldown = 12;
}
