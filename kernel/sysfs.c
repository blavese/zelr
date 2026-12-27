#include "bt.h"
/* The live tree.
 *
 * Every file here is a function. Reading /sys/memory runs the code that asks
 * the frame allocator how much is left and formats the answer; nothing is
 * stored between reads, so what comes back is what is true now.
 *
 * The alternative was a pile of shell commands that each print their own
 * thing, which is what this replaces. A file can be read by any program, not
 * just the shell, and it can be piped, copied and searched with the same
 * tools as anything else. That is the whole reason for putting kernel state
 * in the filesystem rather than behind commands.
 *
 * /bin is here for a different reason: the programs built into the kernel
 * image have to live somewhere, and the root is where the user's files are.
 */
#include "sysfs.h"
#include "user.h"
#include "paging.h"
#include "rtl8168.h"
#include "synaptics.h"
#include "fat.h"
#include "theme.h"
#include "usb.h"
#include "usbdisk.h"
#include "printf.h"
#include "string.h"
#include "pmm.h"
#include "heap.h"
#include "sched.h"
#include "timer.h"
#include "zone.h"
#include "timesync.h"
#include "smp.h"
#include "lapic.h"
#include "blockdev.h"
#include "netdev.h"
#include "sound.h"
#include "net.h"
#include "wlan.h"
#include "wifi.h"
#include "tcp.h"
#include "fb.h"
#include "svga.h"
#include "wm.h"
#include "vfs.h"
#include "wait.h"
#include "blackbox.h"
#include "clipboard.h"
#include "rtc.h"
#include "parts.h"                      /* crc32 */

/* The programs are carried packed (tools/packprogs.py) and inflated with the
   browser's own inflate, which needs only the integer types. While it runs
   inside a call, the processor is given away every 64 KiB it writes: the
   browser's program is 3.6 MB, and inflating it whole with interrupts off
   would stop the clock and the serial line for as long as that takes. */
static void sysfs_pace(void) { if (task_current()) task_yield(); }
#define INF_TYPES_GIVEN
#define INF_PACE() sysfs_pace()
#include "../userland/inflate.h"

/* --- built-in programs, which are what /bin holds ----------------------- */

#define MAX_PROGRAMS SYSFS_MAX_PROGRAMS

typedef struct {
    const char *name;
    const u8   *data;           /* the deflate, or the program itself if not packed */
    u32         size;           /* the program's own length */
    u32         packed;         /* the deflate's length, 0 when not packed */
    u32         crc;            /* the program's CRC-32, when packed */
} program_t;

static program_t programs[MAX_PROGRAMS];
static u32 n_programs;

static u32 le32_at(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* A program as builtin.S carries it: "ZPK1", its length and CRC-32, then the
   deflate; or, without the mark, the program as it is. */
void sysfs_add_program(const char *name, const u8 *data, u32 size) {
    if (n_programs >= MAX_PROGRAMS) return;
    program_t *p = &programs[n_programs];
    p->name = name;
    if (size >= 12 && data[0] == 'Z' && data[1] == 'P' && data[2] == 'K' && data[3] == '1') {
        p->size = le32_at(data + 4);
        p->crc = le32_at(data + 8);
        p->data = data + 12;
        p->packed = size - 12;
    } else {
        p->size = size;
        p->crc = 0;
        p->data = data;
        p->packed = 0;
    }
    n_programs++;
}

/* A packed program into `buf`: all of it, checked against its length and
   CRC, when `cap` holds it, and its front when it does not (a read of the
   first bytes, as the ELF loader's of the header). -1 when it does not
   inflate as it should: a damaged image runs nothing rather than garbage. */
int sysfs_unpack(const u8 *deflate, u32 packed, u32 size, u32 crc, void *buf, u32 cap) {
    int got = 0;
    int err = inf_run(deflate, (int)packed, (u8 *)buf, (int)(cap < size ? cap : size), &got);
    if (cap < size) return err == INF_OK || err == INF_FULL ? got : -1;
    if (err != INF_OK || (u32)got != size || crc32(buf, size) != crc) return -1;
    return got;
}

u32 sysfs_program_count(void) { return n_programs; }

static const program_t *program_named(const char *name) {
    for (u32 i = 0; i < n_programs; i++)
        if (strcmp(programs[i].name, name) == 0) return &programs[i];
    return 0;
}

/* --- the generated files ------------------------------------------------ */

/* A tiny appender, because every one of these builds a few lines and
   checking the remaining space at each step by hand would bury what the
   file actually says. */
typedef struct { char *buf; u32 cap; u32 len; } out_t;

static void put(out_t *o, const char *fmt, ...) {
    if (o->len >= o->cap) return;
    va_list ap;
    va_start(ap, fmt);
    char line[256];
    kvformat(line, sizeof(line), fmt, ap);
    va_end(ap);
    for (u32 i = 0; line[i] && o->len < o->cap - 1; i++) o->buf[o->len++] = line[i];
    o->buf[o->len] = 0;
}

static u32 render_version(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    put(&o, "name      %s\n", KERNEL_NAME);
    put(&o, "version   %s\n", KERNEL_VERSION);
    put(&o, "mode      x86-64 long mode\n");
    put(&o, "programs  %d built in\n", n_programs);
    return o.len;
}

static u32 render_memory(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    u64 total = pmm_total_frames(), used = pmm_used_frames();
    put(&o, "frames    %d total, %d used, %d free\n",
        (u32)total, (u32)used, (u32)(total - used));
    put(&o, "physical  %d KiB total, %d KiB free\n",
        (u32)(total * 4), (u32)((total - used) * 4));
    put(&o, "heap      %d KiB of %d KiB used\n",
        heap_used() / 1024, heap_total() / 1024);
    put(&o, "faults    %d pages filled on demand\n", (u32)user_fills());
    put(&o, "unmapped  %d mapped pages released\n", (u32)user_returns());
    put(&o, "cow       %d shared at fork, %d copied on write\n",
        (u32)paging_cow_saved(), (u32)paging_cow_copies());
    return o.len;
}

static u32 render_tasks(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    put(&o, "pid  state     ring  slices  name\n");

    task_t *head = task_list();
    if (!head) return o.len;
    task_t *p = head;
    do {
        put(&o, "%-4d %-9s %-5s %-7d %s\n",
            p->pid, task_state_name(p->state), p->user ? "3" : "0",
            p->slices, p->name);
        p = p->next;
    } while (p != head);
    return o.len;
}

static u32 render_uptime(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    u64 ticks = timer_ticks();
    u32 hz = timer_hz();
    u32 secs = hz ? (u32)(ticks / hz) : 0;
    put(&o, "ticks     %d at %d Hz\n", (u32)ticks, hz);
    put(&o, "uptime    %dh %dm %ds\n", secs / 3600, (secs / 60) % 60, secs % 60);
    put(&o, "tasks     %d, %d of them blocked\n",
        task_count(), task_blocked_count());
    put(&o, "wakeups   %d, %d blocked now\n", wait_wakeups(), wait_blocked_now());
    return o.len;
}

static u32 render_cpu(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    put(&o, "described %d\n", smp_cpu_count());
    put(&o, "started   %d\n", smp_started());
    put(&o, "apictimer %d counts per second\n", lapic_timer_hz());
    for (u32 i = 0; i < smp_cpu_count(); i++) {
        const cpu_t *c = smp_cpu(i);
        if (!c) continue;
        put(&o, "cpu%-6d apic %d, %-8s %d slices, %d ticks, %d busy, %d kept\n",
            i, c->apic_id, c->started ? "running" : "halted",
            (u32)c->user_slices, (u32)c->local_ticks,
            (u32)c->lock_misses, (u32)c->lock_kept);
    }
    return o.len;
}

static u32 render_devices(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    if (blk_present())
        put(&o, "disk      %s via %s, %d MiB\n",
            blk_model(), blk_driver(), blk_sectors() / 2048);
    else
        put(&o, "disk      none\n");
    blk_io_t io;
    blk_io(&io);
    put(&o, "disk io   %d reads of %d sectors, %d writes of %d, %d flushes\n",
        io.reads, (u32)io.sectors_read, io.writes, (u32)io.sectors_written, io.flushes);

    /* Where the play position comes from, which is worth reporting rather
       than hiding: some controllers read the buffer perfectly well and never
       say how far through it they are, and the kernel keeps time for them. */
    if (sound_present()) {
        put(&o, "sound     %s, %d Hz, %d channels, position %s\n",
            sound_describe(), sound_rate(), sound_channels(),
            sound_clocked() ? "timed here" : "from the controller");
        u32 left, right;
        sound_peaks(&left, &right);
        put(&o, "peaks     %d %d\n", left, right);
    } else
        put(&o, "sound     none\n");

    if (netdev_up()) {
        const u8 *m = netdev_mac();
        put(&o, "network   %s %02x:%02x:%02x:%02x:%02x:%02x\n",
            netdev_name(), m[0], m[1], m[2], m[3], m[4], m[5]);
    } else {
        put(&o, "network   none\n");
    }

    if (fb_active()) put(&o, "video     %dx%d 32bpp\n", fb_width(), fb_height());
    else             put(&o, "video     vga text\n");

    if (usb_present())
        put(&o, "usb       %s, %d report(s)\n", usb_describe(), usb_reports());
    else
        put(&o, "usb       no controller\n");
    put(&o, "keyboard  ps/2%s\n", usb_keyboards() ? " and usb" : "");
    if (vfs_disk_backed()) put(&o, "storage   fat%d on disk\n", fat_type());
    else put(&o, "storage   memory only\n");
    if (usbdisk_present())
        put(&o, "usbdisk   %s, %d sector(s) of %d bytes\n",
            usbdisk_model(), usbdisk_sectors(), usbdisk_block_size());
    return o.len;
}

static u32 render_hardware(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    u16 vendor, device;
    if (gbe_up()) {
        u32 mbps = gbe_speed();
        if (mbps) put(&o, "Network  RTL8168/8111  %d Mbps\n", mbps);
        else put(&o, "Network  RTL8168/8111  check cable\n");
        put(&o, "Traffic  %d received, %d sent, %d dropped\n",
            gbe_rx_count(), gbe_tx_count(), gbe_drops());
    } else if (netdev_up()) put(&o, "Network  %s driver active\n", netdev_name());
    else if (netdev_undriven(&vendor, &device)) {
        if (vendor == 0x10ec && device == 0x8168)
            put(&o, "Network  RTL8168/8111  %s\n", gbe_status());
        else put(&o, "Network  %04x:%04x has no active driver\n", vendor, device);
    } else put(&o, "Network  No adapter detected\n");
    if (wlan_is_network()) put(&o, "Wireless  %s\n", wlan_radio_of()->name);
    else if (wifi_vendor() == 0x10ec && wifi_device() == 0xb852)
        put(&o, "Wireless  %s\n", wifi_describe());
    else if (wifi_vendor()) put(&o, "Wireless  %04x:%04x needs a driver\n",
                               wifi_vendor(), wifi_device());
    else put(&o, "Wireless  No PCI radio detected\n");
    put(&o, "Sound  %s\n", sound_present() ? sound_describe() : "No supported output");
    put(&o, "USB audio  %s\n", usb_pcm_available() ? "48 kHz stereo endpoint" : usb_audio_devices() ? "Unsupported stream format" : "Not detected");
    put(&o, "Bluetooth  %s\n", usb_bluetooth_devices() ? bt_status() : "No USB radio detected");
    put(&o, "USB input  %d keyboards, %d mice, %d disks, %d hubs\n",
        usb_keyboards(), usb_mice(), usb_disks(), usb_hubs());
    put(&o, "Touchpad  %s\n", syn_present() ? "Synaptics PS/2 active" : "No Synaptics PS/2 pad detected");
    put(&o, "Display  %dx%d  %s\n", fb_width(), fb_height(),
        svga_present() ? "VMware SVGA" : fb_mode_settable() ? "VGA" : "Firmware mode");
    if (svga_present()) put(&o, "Graphics  Batched SVGA, %u sync timeouts\n",svga_timeouts());
    else put(&o, "Graphics  CPU rendering, one display\n");
    if (blk_storage_disabled()) put(&o, "Disk  Live mode, storage disabled\n");
    else if (blk_present()) put(&o, "Disk  %s  %d MiB\n", blk_driver(), blk_sectors()/2048);
    put(&o, "Files  %s\n", vfs_disk_backed() ? "Persistent volume mounted" : "Memory only, lost at shutdown");
    return o.len;
}

static u32 render_net(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    if (!netdev_up()) { put(&o, "no network card\n"); return o.len; }

    char ip[20];
    net_format_ip(net_ip(), ip);      put(&o, "address   %s\n", ip);
    net_format_ip(net_netmask(), ip); put(&o, "netmask   %s\n", ip);
    net_format_ip(net_gateway(), ip); put(&o, "gateway   %s\n", ip);
    net_format_ip(net_dns(), ip);     put(&o, "dns       %s\n", ip);
    put(&o, "state     %s\n", net_ip() ? "configured" : "no address yet");
    put(&o, "dhcp      %s\n", net_dhcp_status());
    put(&o, "packets   %d in, %d out\n", net_rx_packets(), net_tx_packets());
    if (gbe_up()) put(&o, "ethernet  %u Mbps, %u pending, %u deferred, %u drops\n",
                       gbe_speed(),gbe_pending(),gbe_deferred(),gbe_drops());
    put(&o, "queue     %d waiting, %d deepest, %d dropped\n",
        net_rx_queued(), net_rx_deepest(), net_rx_dropped());
    /* What the connection had to cope with. Segments arriving in the wrong
       order are ordinary and are counted because for a while the answer to
       one was to end the connection where it stood. */
    put(&o, "tcp       %d resent, %d out of order, %d reset\n",
        tcp_retransmits(), tcp_out_of_order(), tcp_resets());
    return o.len;
}

/* Wireless, for Settings: where the station is, then the networks heard,
   one a line -- "network CHANNEL SIGNAL PROTECTION NAME", the name last
   because it can have spaces in it. */
static u32 render_wifi(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    if (!wlan_is_network()) {
        put(&o, "card      %s\n", wifi_describe());
        put(&o, "state     %s\n", wifi_state() == WIFI_NONE ? "no wireless card" : "no driver yet runs it");
        return o.len;
    }
    put(&o, "card      %s\n", wlan_radio_of()->name);
    wlan_state_t s = wlan_state();
    const char *word = s == WLAN_CONNECTED ? "joined" : s == WLAN_SCANNING ? "looking"
                     : s == WLAN_FAILED ? "failed" : s == WLAN_IDLE ? "idle" : "joining";
    put(&o, "state     %s\n", word);
    put(&o, "joined    %s\n", s == WLAN_CONNECTED ? wlan_ssid() : "");
    put(&o, "why       %s\n", wlan_why());
    wlan_bss nb[WLAN_BSS_MAX];
    int n = wlan_networks(nb, WLAN_BSS_MAX);
    for (int i = 0; i < n; i++)
        put(&o, "network   %d %d %s %s\n", nb[i].channel, nb[i].signal,
            nb[i].secure == 1 ? "wpa2" : nb[i].secure ? "other" : "open", nb[i].ssid);
    return o.len;
}

static u32 render_programs(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    for (u32 i = 0; i < n_programs; i++)
        put(&o, "%-16s %d bytes\n", programs[i].name, programs[i].size);
    return o.len;
}

/* --- the tree ----------------------------------------------------------- */

typedef struct {
    const char     *path;
    sysfs_render_t  render;
} node_t;

/* This boot's log, as the black box has it. Copied rather than rendered:
   the text is already formatted, and reformatting it here would mean two
   places that decide what a log line looks like. */
static u32 render_boot(char *b, u32 cap) {
    const char *t = bb_text();
    u32 n = bb_len();
    if (n > cap - 1) {
        /* Keep the end. The last line is the one being looked for. */
        t += n - (cap - 1);
        n = cap - 1;
    }
    memcpy(b, t, n);
    b[n] = 0;
    return n;
}

/* The boot before this one, off the disk. This is the file that matters
   after a machine has failed to come up: reboot it from something that
   works, read this, and the last mark says where it died. */
static u32 render_lastboot(char *b, u32 cap) {
    u32 n = bb_prev(b, cap);
    if (n) return n;
    out_t o = { b, cap, 0 };
    put(&o, "no record\n");
    put(&o, "\n");
    put(&o, "There is one only after a boot that reached the scheduler, or\n");
    put(&o, "that panicked, on a volume this kernel formatted.\n");
    return o.len;
}

/* What is on the clipboard. Reading it from a shell is how you find out
   whether a copy in one window actually reached the thing a paste in
   another would read, which is not a question the programs can answer
   about each other. */
static u32 render_clipboard(char *b, u32 cap) {
    u32 n = clip_get(b, cap);
    if (n == 0) {
        out_t o = { b, cap, 0 };
        put(&o, "(empty)\n");
        return o.len;
    }
    return n;
}

/* The wall clock, which is the one thing here that does not come from
   counting since boot. `now` is UTC and stays the first line, since the
   browser's Date reads the first date here as UTC; `local` is the same
   moment where the machine is (zone.h). */
static u32 render_time(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    /* The zone and the clock's switch as the file has them now: a program
       that writes /zelr.cfg and then asks the time is answered by what it
       wrote, desktop or no desktop. Nothing is read if nothing changed. */
    theme_reload();
    zone_time_t z;
    bool known = zone_now(&z);
    /* UTC, which is the clock's reading only when the clock keeps UTC. */
    if (known)
        put(&o, "now       %04d-%02d-%02d %02d:%02d:%02d\n", z.at_utc.year, z.at_utc.month,
            z.at_utc.day, z.at_utc.hour, z.at_utc.minute, z.at_utc.second);
    else
        put(&o, "now       no clock\n");
    if (known)
        put(&o, "local     %04d-%02d-%02d %02d:%02d:%02d\n", z.local.year, z.local.month,
            z.local.day, z.local.hour, z.local.minute, z.local.second);
    put(&o, "zone      %s\n", zone_name());
    put(&o, "zonefrom  %s\n", zone_source());
    if (known) {
        put(&o, "offset    %d\n", z.offset);
        put(&o, "summer    %d\n", z.summer ? 1 : 0);
    }
    put(&o, "source    %s\n", rtc_present() ? "cmos clock" : "none");
    put(&o, "clock     %s\n", theme()->clock_local ? "local" : "utc");
    put(&o, "network   %s\n", timesync_said());
    put(&o, "uptime    %d s\n", (u32)(timer_ticks() / (timer_hz() ? timer_hz() : 100)));
    return o.len;
}

/* What the screen is, written for a program to read rather than for a
   person. The settings window offers a list of sizes, and whether
   offering one is honest depends on how this screen was obtained: a
   mode this kernel set can be set again, and one the firmware handed
   over cannot be changed at all once its boot services are gone. */
static u32 render_screen(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    put(&o, "width %d\n", fb_active() ? fb_width() : 0);
    put(&o, "height %d\n", fb_active() ? fb_height() : 0);
    put(&o, "settable %d\n", fb_mode_settable() ? 1 : 0);
    put(&o, "source %s\n", fb_backend());
    put(&o, "hostfit %d\n", vmfit_ready() ? 1 : 0);
    put(&o, "frames %d\n", (u32)fb_frames());
    put(&o, "shared %d\n", (u32)fb_shared_frames());
    put(&o, "stalled %d\n", (u32)fb_stalled_frames());
    put(&o, "lastkib %d\n", (u32)(fb_last_sent() / 1024));
    put(&o, "fullkib %d\n", (u32)(fb_screen_bytes() / 1024));
    put(&o, "sentkib %d\n", (u32)(fb_total_sent() / 1024));
    /* What the desktop's drawing has cost, apart from the sending: frames
       drawn, and millions of cycles spent drawing them. */
    put(&o, "draws %d\n", wm_draws());
    put(&o, "drawmc %d\n", wm_draw_mcycles());
    /* Pointer moves that put the arrow somewhere else without drawing the
       desktop again, which is most of them. */
    put(&o, "pointeronly %d\n", wm_pointer_only_moves());
    /* Of the draws, the ones that drew only the part of the screen that
       changed rather than the whole desktop. */
    put(&o, "partial %d\n", wm_partial_draws());
    /* Pointer moves drawn as the title bar, dock, icons or menu they were
       over rather than as the whole desktop. */
    put(&o, "hover %d\n", wm_hover_frames());
    return o.len;
}

/* Every setting there is, with what it is called, what it is now, and
 * what it may be set to.
 *
 * This exists so a settings program does not have to know the list. It
 * used to: the window had a control per setting, hand written, and the
 * kernel had a parser arm per setting, hand written, and the two were
 * maintained separately by whoever remembered. The comments in
 * userland/settings.c are the record of what that cost.
 *
 * A program that reads this can offer a control for a setting nobody has
 * written a control for, which means the answer to "can I change that" is
 * yes for everything in the file rather than for the subset somebody got
 * round to.
 *
 * The colours are not here. A colour is not a number with a range, and a
 * slider from nought to sixteen million is not a way to choose one.
 */
static u32 render_settings(char *b, u32 cap) {
    out_t o = { b, cap, 0 };
    put(&o, "# key value low high default label\n");
    for (int i = 0; i < theme_knob_count(); i++) {
        const theme_knob *k = theme_knob_at(i);
        put(&o, "%s %d %d %d %d %s\n", k->key, (u32)theme_knob_get(k),
            (u32)k->lo, (u32)k->hi, (u32)k->def, k->label);
    }
    return o.len;
}

/* The palette the desktop is actually using.
 *
 * A program in ring 3 works its own colours out of preset, light and look,
 * which is right while those three are the only things that decide a
 * colour and wrong the moment somebody sets one by hand: the window
 * manager would use the colour and the windows in front of it would not.
 * Reading this is how a program asks rather than guesses. */
static u32 render_theme(char *b, u32 cap) {
    const theme_t *t = theme();
    out_t o = { b, cap, 0 };
    put(&o, "accent 0x%06x\n", t->accent);
    put(&o, "desktop 0x%06x\n", t->desktop);
    put(&o, "surface 0x%06x\n", t->surface);
    put(&o, "text 0x%06x\n", t->text);
    put(&o, "text_dim 0x%06x\n", t->text_dim);
    put(&o, "light %d\n", t->light ? 1 : 0);
    put(&o, "look %d\n", (int)t->look);
    put(&o, "preset %d\n", (u32)theme_current_preset());
    return o.len;
}

/* The disk's room and a stick's, a line each: "disk      N KiB, M KiB free"
   or "none". Settings' Storage page reads it four times a second while it is
   open, which fat.c's kept count makes cheap. Both are asked before anything
   is written, because asking can wait for the filesystem, and while it waits
   another task's read of /sys can use the one scratch buffer this is
   rendered into. */
static u32 render_storage(char *b, u32 cap) {
    u64 dt = 0, df = 0, st = 0, sf = 0;
    bool disk = vfs_space("/", &dt, &df);
    bool stick = vfs_space("/usb", &st, &sf);
    out_t o = { b, cap, 0 };
    if (disk) put(&o, "disk      %u KiB, %u KiB free\n", (u32)(dt / 1024), (u32)(df / 1024));
    else      put(&o, "disk      none\n");
    if (stick) put(&o, "stick     %u KiB, %u KiB free\n", (u32)(st / 1024), (u32)(sf / 1024));
    else       put(&o, "stick     none\n");
    return o.len;
}

static const node_t nodes[] = {
    { "/sys/version",  render_version  },
    { "/sys/memory",   render_memory   },
    { "/sys/tasks",    render_tasks    },
    { "/sys/uptime",   render_uptime   },
    { "/sys/cpu",      render_cpu      },
    { "/sys/devices",  render_devices  },
    { "/sys/net",      render_net      },
    { "/sys/programs", render_programs },
    { "/sys/boot",     render_boot     },
    { "/sys/lastboot", render_lastboot },
    { "/sys/clipboard", render_clipboard },
    { "/sys/time",     render_time      },
    { "/sys/screen",   render_screen    },
    { "/sys/settings", render_settings  },
    { "/sys/theme",    render_theme     },
    { "/sys/wifi",     render_wifi      },
    { "/sys/storage",  render_storage   },
    { "/sys/hardware", render_hardware  },
};
#define N_NODES (sizeof(nodes) / sizeof(nodes[0]))

void sysfs_init(void) { n_programs = 0; }

/* Rendering into a scratch buffer is how the size of a generated file is
   found, because there is no other way to know it without producing it. One
   buffer is enough: nothing here is re-entrant, and it is only ever touched
   with the caller's own stack live. */
static char scratch[SYSFS_MAX];

bool sysfs_owns(const char *abs) {
    return strncmp(abs, "/sys", 4) == 0 && (abs[4] == 0 || abs[4] == '/');
}

/* True for the directories the tree provides. */
static bool is_dir_path(const char *abs) {
    return strcmp(abs, "/sys") == 0 || strcmp(abs, "/bin") == 0;
}

static const node_t *node_at(const char *abs) {
    for (u32 i = 0; i < N_NODES; i++)
        if (strcmp(nodes[i].path, abs) == 0) return &nodes[i];
    return 0;
}

/* "/bin/name" with no further slashes. */
static const char *bin_name(const char *abs) {
    if (strncmp(abs, "/bin/", 5) != 0) return 0;
    const char *name = abs + 5;
    if (!*name) return 0;
    for (const char *p = name; *p; p++) if (*p == '/') return 0;
    return name;
}

bool sysfs_stat(const char *abs, u32 *size_out, bool *dir_out) {
    if (is_dir_path(abs)) {
        if (size_out) *size_out = 0;
        if (dir_out)  *dir_out = true;
        return true;
    }

    const node_t *n = node_at(abs);
    if (n) {
        if (size_out) *size_out = n->render(scratch, sizeof(scratch));
        if (dir_out)  *dir_out = false;
        return true;
    }

    const char *name = bin_name(abs);
    if (name) {
        const program_t *p = program_named(name);
        if (!p) return false;
        if (size_out) *size_out = p->size;
        if (dir_out)  *dir_out = false;
        return true;
    }
    return false;
}

int sysfs_read(const char *abs, void *buf, u32 cap) {
    const node_t *n = node_at(abs);
    if (n) {
        u32 len = n->render(scratch, sizeof(scratch));
        if (len > cap) len = cap;
        memcpy(buf, scratch, len);
        return (int)len;
    }

    const char *name = bin_name(abs);
    if (name) {
        const program_t *p = program_named(name);
        if (!p) return -1;
        if (p->packed) return sysfs_unpack(p->data, p->packed, p->size, p->crc, buf, cap);
        u32 len = p->size < cap ? p->size : cap;
        memcpy(buf, p->data, len);
        return (int)len;
    }
    return -1;
}

int sysfs_list(const char *abs, u32 index, char *name_out, u32 *size_out, bool *dir_out) {
    if (strcmp(abs, "/sys") == 0) {
        if (index >= N_NODES) return 0;
        const char *leaf = nodes[index].path + 5;    /* past "/sys/" */
        if (name_out) { strncpy(name_out, leaf, VFS_NAME_MAX - 1); name_out[VFS_NAME_MAX - 1] = 0; }
        if (size_out) *size_out = nodes[index].render(scratch, sizeof(scratch));
        if (dir_out)  *dir_out = false;
        return 1;
    }

    if (strcmp(abs, "/bin") == 0) {
        if (index >= n_programs) return 0;
        if (name_out) { strncpy(name_out, programs[index].name, VFS_NAME_MAX - 1); name_out[VFS_NAME_MAX - 1] = 0; }
        if (size_out) *size_out = programs[index].size;
        if (dir_out)  *dir_out = false;
        return 1;
    }
    return 0;
}
