#include "svga.h"
#include "sbc.h"
#include "btprofile.h"
#include "wifi.h"
#include "bt.h"
#include "rtl8168.h"
/* Boot-time self test. `run.sh -T` boots with this enabled, so the whole
   kernel can be checked from a script without a human watching a screen. */
#include "selftest.h"
#include "sound.h"
#include "hda.h"
#include "ens.h"
#include "printf.h"
#include "string.h"
#include "heap.h"
#include "pmm.h"
#include "paging.h"
#include "fs.h"
#include "vfs.h"
#include "fd.h"
#include "pipe.h"
#include "layout.h"
#include "sysfs.h"
#include "parts.h"
#include "timer.h"
#include "power.h"
#include "apps.h"
#include "synaptics.h"
#include "crypto.h"
#include "gcm.h"
#include "x25519.h"
#include "testcerts.h"
#include "rsa.h"
#include "ec.h"
#include "roots.h"
#include "x509.h"
#include "sha256.h"
#include "sha512.h"
#include "wpa.h"
#include "ccmp.h"
#include "wlan.h"
#include "wlansim.h"
#include "sched.h"
#include "wait.h"
#include "syscall.h"
#include "idt.h"
#include "blockdev.h"
#include "ata.h"
#include "diskfs.h"
#include "fat.h"
#include "ahci.h"
#include "nvme.h"
#include "elf.h"
#include "user.h"
#include "paging.h"
#include "sched.h"
#include "syscall.h"
#include "net.h"
#include "netdev.h"
#include "fb.h"
#include "fbcon.h"
#include "mouse.h"
#include "gfx.h"
#include "wm.h"
#include "font.h"
#include "winsrv.h"
#include "theme.h"
#include "svga.h"
#include "display.h"
#include "pins.h"
#include "smp.h"
#include "gdt.h"
#include "builtin.h"
#include "blackbox.h"
#include "pci.h"
#include "acpi.h"
#include "io.h"
#include "ioapic.h"
#include "lapic.h"
#include "pic.h"
#include "clipboard.h"
#include "rtc.h"
#include "zone.h"
#include "shot.h"
#include "timesync.h"
#include "rng.h"
#include "tls.h"
#include "tcp.h"
#include "signal.h"
#include "keyboard.h"
#include "ps2.h"

static int passed, failed;

static void ok(const char *what, bool cond) {
    if (cond) { passed++; kprintf("  PASS  %s\n", what); }
    else      { failed++; kprintf("  FAIL  %s\n", what); }
}

static void test_string(void) {
    char b[32];
    ok("strlen", strlen("hello") == 5);
    ok("strcmp equal", strcmp("abc", "abc") == 0);
    ok("strcmp order", strcmp("abc", "abd") < 0);
    strcpy(b, "copy me");
    ok("strcpy", strcmp(b, "copy me") == 0);
    memset(b, 'x', 4); b[4] = 0;
    ok("memset", strcmp(b, "xxxx") == 0);
    char s[8] = "source";
    char d[8];
    memcpy(d, s, 7);
    ok("memcpy", strcmp(d, "source") == 0);
    ok("memcmp", memcmp("ab", "ab", 2) == 0 && memcmp("ab", "ac", 2) != 0);
    char ov[16] = "abcdef";
    memmove(ov + 1, ov, 5); ov[6] = 0;
    ok("memmove overlap", strcmp(ov, "aabcde") == 0);

    /* Spaces in front of the sign, zeros after it. */
    char fmt[40];
    kformat(fmt, sizeof fmt, "%4d|%04d|%-4d|%d", -5, -5, -5, (i32)0x80000000);
    ok("a negative number is padded in front of its sign with spaces and after it with zeros",
       strcmp(fmt, "  -5|-005|-5  |-2147483648") == 0);
}

/* A second kernel task after the same block, and the pause that lets it in:
   inside kmalloc, between one task choosing a block and claiming it, which is
   exactly where a timer tick used to be able to switch tasks. */
#define RIVAL_BYTES 2984
static volatile int heap_rival_go, heap_rival_done;
static void *volatile heap_rival_p;
static task_t *probe_task;

static void heap_rival(void) {
    while (!heap_rival_go) task_yield();
    heap_rival_p = kmalloc(RIVAL_BYTES);
    heap_rival_done = 1;
    task_exit();
}

static void heap_yield_once(void) {
    if (task_current() != probe_task) return;
    heap_test_probe = 0;
    if (interrupts_enabled()) task_yield();      /* a tick, landing here */
}

/* The same pause inside the frame allocator, and a task after a frame. */
static volatile int pmm_rival_go, pmm_rival_done;
static volatile u64 pmm_rival_frame;

static void pmm_rival(void) {
    while (!pmm_rival_go) task_yield();
    pmm_rival_frame = pmm_alloc_frame();
    pmm_rival_done = 1;
    task_exit();
}

static void pmm_yield_once(void) {
    if (task_current() != probe_task) return;
    pmm_test_probe = 0;
    if (interrupts_enabled()) task_yield();
}

/* And in the middle of joining a task to the ring: the tail found and not
   yet linked to, while the tail itself is due to be collected. */
static void ring_idle(void) { for (;;) task_yield(); }

static void ring_yield_once(void) {
    if (task_current() != probe_task) return;
    sched_test_probe = 0;
    if (interrupts_enabled()) task_yield();
}

static void test_ring(void) {
    probe_task = task_current();
    task_t *tail = task_create("selftest-tail", ring_idle);
    if (!tail || !probe_task) {
        kprintf("  SKIP  no task to put at the end of the ring\n");
        return;
    }
    /* Finished and collected, so the collector's next pass frees it -- and
       it is the tail, which the next task is joined to. It cannot be
       running: kernel tasks stay on this processor, which is running this. */
    bool on = interrupts_enabled();
    cli();
    tail->state = TASK_DEAD;
    tail->died_at = timer_ticks();
    tail->reaped = true;
    if (on) sti();

    sched_test_probe = ring_yield_once;
    task_t *next = task_create("selftest-next", ring_idle);
    sched_test_probe = 0;
    bool joined = next && task_by_pid(next->pid) == next;
    ok("a task started while the last one is collected is in the ring", joined);
    if (joined) {
        cli();
        next->state = TASK_DEAD;
        next->died_at = timer_ticks();
        next->reaped = true;
        if (on) sti();
    }
}

/* The heap from two processors at once, one of them without the kernel
   lock -- which is how work handed out with smp_run runs, and how a
   processor coming up at boot runs. Every block is filled with a pattern
   and checked before it is freed. */
static volatile u32 hammer_bad;

static void heap_hammer(void *arg) {
    u8 tag = (u8)(u64)arg;
    u32 seed = 12345u + tag;
    u8 *slot[16];
    u32 size[16];
    for (int k = 0; k < 16; k++) { slot[k] = 0; size[k] = 0; }
    for (u32 i = 0; i < 20000; i++) {
        seed = seed * 1103515245u + 12345u;
        u32 k = (seed >> 16) & 15;
        if (slot[k]) {
            for (u32 j = 0; j < size[k]; j++)
                if (slot[k][j] != (u8)(tag ^ k)) { hammer_bad++; break; }
            kfree(slot[k]);
            slot[k] = 0;
        } else {
            size[k] = 8 + ((seed >> 4) & 255);
            slot[k] = (u8 *)kmalloc(size[k]);
            if (slot[k]) for (u32 j = 0; j < size[k]; j++) slot[k][j] = (u8)(tag ^ k);
        }
    }
    for (int k = 0; k < 16; k++) if (slot[k]) kfree(slot[k]);
}

static void test_heap(void) {
    u32 before = heap_used();
    void *a = kmalloc(64), *b = kmalloc(128), *c = kmalloc(32);
    ok("kmalloc returns distinct blocks", a && b && c && a != b && b != c);
    memset(a, 0xAA, 64);
    ok("heap memory is writable", *(u8 *)a == 0xAA);
    kfree(a); kfree(b); kfree(c);
    ok("heap coalesces back to baseline", heap_used() == before);

    void *big = kmalloc(1024 * 512);
    ok("large allocation", big != 0);
    kfree(big);

    u32 *z = (u32 *)kcalloc(64);
    bool zeroed = z != 0;
    for (int i = 0; i < 16 && zeroed; i++) if (z[i]) zeroed = false;
    ok("kcalloc zeroes", zeroed);
    kfree(z);

    ok("the heap adds up", heap_check());

    /* Block sizes are 32 bits, and rounding used to cut anything from 4 GiB
       up down to its low bits and hand back a small block. */
    ok("an impossible size is refused rather than cut down",
       kmalloc((size_t)1 << 32) == 0 && kmalloc(~(size_t)0) == 0);

    heap_rival_go = heap_rival_done = 0;
    heap_rival_p = 0;
    probe_task = task_current();
    task_t *rival = task_create("heap-rival", heap_rival);
    if (!rival || !probe_task) {
        kprintf("  SKIP  no second task to race the heap with\n");
        return;
    }
    heap_rival_go = 1;
    heap_test_probe = heap_yield_once;
    void *mine = kmalloc(RIVAL_BYTES);
    heap_test_probe = 0;
    for (int w = 0; w < 200 && !heap_rival_done; w++) task_sleep(10);
    ok("two tasks asking at once are given different blocks",
       mine && heap_rival_p && mine != heap_rival_p);
    ok("and the heap still adds up afterwards", heap_check());
    kfree(mine);
    if (heap_rival_p != mine) kfree(heap_rival_p);
}

/* The identity map, now that it covers whatever the machine has rather than
   a fixed 64 MiB. */
static void test_identity_map(void) {
    u64 low = KERNEL_LOW_MB * 1024ull * 1024ull;
    u64 mapped = paging_mapped_bytes();

    ok("the identity map covers at least the low region", mapped >= low);

    /* One to one, which is the whole reason it exists: a pointer the kernel
       holds is a physical address a device can be given. */
    bool one_to_one = true;
    for (u64 a = 0x100000; a < low; a += 4ull * 1024 * 1024)
        if (virt_to_phys(a) != a) one_to_one = false;
    ok("and every address in it translates to itself", one_to_one);

    /* Except the first page, which is not mapped at all: a NULL pointer the
       kernel follows faults and says where, where it read and wrote the
       real mode interrupt table and said nothing. */
    ok("the first page is not mapped, so a NULL dereference faults",
       !paging_entry_present(paging_kernel_directory(), 0)
       && !paging_entry_present(paging_kernel_directory(), 0x40E));

    /* Memory above the low region is mapped in 2 MiB pages, and the point of
       mapping it is being able to use it. Written through a pointer and read
       back, because a page table entry that is present and wrong looks
       exactly like one that is right until something touches it. */
    if (mapped > low + 4ull * 1024 * 1024) {
        u64 a = low + 2ull * 1024 * 1024;
        ok("memory above it is mapped too", virt_to_phys(a) == a);

        volatile u64 *p = (volatile u64 *)a;
        u64 keep = *p;
        *p = 0x5A5AC3C3A5A53C3Cull;
        ok("and can be written and read back", *p == 0x5A5AC3C3A5A53C3Cull);
        *p = keep;

        /* A single page inside one of those large ones can still be mapped
           on its own, which means the large one came apart correctly and
           everything around it survived. */
        u64 probe = a + 8ull * 1024 * 1024;
        if (probe + PAGE_SIZE < mapped) {
            u64 frame = pmm_alloc_frame();
            if (frame) {
                u64 neighbour = probe + PAGE_SIZE;
                bool remapped = map_page(probe, frame, PTE_PRESENT | PTE_RW);
                ok("a 2 MiB page can be split to remap one page inside it",
                   remapped && virt_to_phys(probe) == frame);
                ok("and the pages beside it are undisturbed",
                   virt_to_phys(neighbour) == neighbour);
                map_page(probe, probe, PTE_PRESENT | PTE_RW);
                pmm_free_frame(frame);
            }
        }
    }

    /* The gap between the memory below 4 GiB and the memory above it is
       where devices live, and it must not be mapped as ordinary memory: a
       driver that found it already mapped would use it cached, and a cached
       write to a device register does not reach the device. Only checked on
       a machine big enough to have the gap at all. */
    if (mapped > 4ull * 1024 * 1024 * 1024) {
        ok("the hole below 4 GiB is left for devices to claim",
           virt_to_phys(0xC0000000ull) == 0);
    }
}

static void test_pmm(void) {
    u32 free_before = pmm_free_frames();
    u32 f1 = pmm_alloc_frame(), f2 = pmm_alloc_frame();
    ok("frames allocate", f1 && f2 && f1 != f2);
    ok("frames are page aligned", (f1 & 0xFFF) == 0 && (f2 & 0xFFF) == 0);
    ok("free count dropped", pmm_free_frames() == free_before - 2);
    pmm_free_frame(f1); pmm_free_frame(f2);
    ok("free count restored", pmm_free_frames() == free_before);

    /* Every frame the allocator could hand out is one the kernel can reach
       at its own address. The ragged ends of memory regions above 64 MiB
       were free and unmapped, so the first write to one was a panic; on a
       machine with 256 MiB there were 480 of them. */
    u64 unmapped = 0;
    for (u64 f = 0; f < pmm_total_frames(); f++) {
        u64 a = f * PAGE_SIZE;
        if (pmm_frame_free(a) && virt_to_phys_in(paging_kernel_directory(), a) != a)
            unmapped++;
    }
    ok("every frame that can be handed out is mapped", unmapped == 0);
    if (unmapped) kprintf("        %d free frames have no mapping\n", (u32)unmapped);

    /* Two tasks after a frame, with the pause a tick used to be able to
       land in, between one choosing a frame and claiming it. */
    pmm_rival_go = pmm_rival_done = 0;
    pmm_rival_frame = 0;
    probe_task = task_current();
    task_t *rival = task_create("pmm-rival", pmm_rival);
    if (!rival || !probe_task) {
        kprintf("  SKIP  no second task to race the frames with\n");
        return;
    }
    pmm_rival_go = 1;
    pmm_test_probe = pmm_yield_once;
    u64 mine = pmm_alloc_frame();
    pmm_test_probe = 0;
    for (int w = 0; w < 200 && !pmm_rival_done; w++) task_sleep(10);
    ok("two tasks asking at once are given different frames",
       mine && pmm_rival_frame && mine != pmm_rival_frame);
    if (mine) pmm_free_frame(mine);
    if (pmm_rival_frame && pmm_rival_frame != mine) pmm_free_frame(pmm_rival_frame);
}

/* An address space cloned with memory running out at each allocation in
   turn: freed, the clone and the space it came from give back every frame.
   A table whose copy failed was in no directory, so it and the shares taken
   for the pages in it were lost for good. */
static bool clone_cut_short_gives_back(void) {
    u64 before = pmm_used_frames();
    u64 dir = paging_new_directory();
    if (!dir) return false;
    /* Pages in four page tables under two page directories. */
    static const u64 at[] = { 0x8000000000ull, 0x8000200000ull, 0x8040000000ull, 0x8040200000ull };
    for (u32 k = 0; k < 4; k++) {
        u64 f = pmm_alloc_frame();
        if (!f || !map_page_in(dir, at[k], f, PTE_PRESENT | PTE_RW | PTE_USER)) return false;
    }
    bool none_left = true;
    __asm__ volatile ("cli");
    for (u32 k = 0; k < 12; k++) {
        pmm_test_fail_after(k);
        u64 c = paging_clone_directory(dir);
        pmm_test_fail_after(0xFFFFFFFFu);
        if (c) paging_free_directory(c);
    }
    __asm__ volatile ("sti");
    paging_free_directory(dir);
    if (pmm_used_frames() != before) none_left = false;
    if (!none_left) kprintf("        %d frames not given back\n", (u32)(pmm_used_frames() - before));
    return none_left;
}

static void test_paging(void) {
    ok("a clone of an address space that runs out of memory part way gives back every frame",
       clone_cut_short_gives_back());

    u64 phys = pmm_alloc_frame();
    const u64 v = 0x00D00000;
    ok("map_page", map_page(v, phys, PTE_PRESENT | PTE_RW));
    volatile u32 *p = (volatile u32 *)v;
    *p = 0xDEADBEEF;
    ok("write through mapping", *p == 0xDEADBEEF);
    ok("virt_to_phys agrees", (virt_to_phys(v) & ~0xFFFu) == phys);
    unmap_page(v);
    ok("unmap clears translation", virt_to_phys(v) == 0);

    /* And put it back the way it was found, which is the part that was
       missing. This address is 13 MiB: it is ordinary low memory, it is
       inside the kernel heap, and leaving it unmapped leaves a hole in the
       heap's free space that waits for the heap to grow far enough to hand
       it out. Nothing connects the fault that follows to a paging test that
       passed and said so. */
    ok("and the identity mapping is put back",
       map_page(v, v, PTE_PRESENT | PTE_RW) && virt_to_phys(v) == v);

    pmm_free_frame(phys);
}

/* The rule a system call leans on when it validates a pointer: being mapped
   in the caller's address space is not the same as being reachable from ring
   3. Every space inherits the kernel's high mappings, so a check that only
   asked whether a page was present would accept the framebuffer and the
   controllers' register windows. */
static void test_user_access(void) {
    u32 dir = paging_new_directory();
    if (!dir) { ok("scratch address space", false); return; }

    u32 kp = pmm_alloc_frame(), up = pmm_alloc_frame(), kp2 = pmm_alloc_frame();
    if (!kp || !up || !kp2) { ok("scratch frames", false); return; }

    /* A kernel mapping above where user space begins, which is exactly what
       the framebuffer aperture is. */
    map_page_in(dir, 0x38000000, kp, PTE_PRESENT | PTE_RW);
    ok("a kernel page above user space is mapped",
       virt_to_phys_in(dir, 0x38000000) != 0);
    ok("but ring 3 cannot reach it", !virt_is_user_in(dir, 0x38000000));

    /* Two pages sharing one table: mapping the user one widens the directory
       entry, and its kernel neighbour must stay out of reach anyway. */
    map_page_in(dir, 0x39000000, up,  PTE_PRESENT | PTE_RW | PTE_USER);
    map_page_in(dir, 0x39001000, kp2, PTE_PRESENT | PTE_RW);
    ok("a user page is reachable", virt_is_user_in(dir, 0x39000000));
    ok("its kernel neighbour in the same table is not",
       !virt_is_user_in(dir, 0x39001000));
    ok("an unmapped address is not", !virt_is_user_in(dir, 0x3A000000));

    paging_free_directory(dir);
    pmm_free_frame(kp);
    pmm_free_frame(kp2);
}

static void test_fs(void) {
    char buf[64];
    u32 size = 0;

    vfs_delete("/t.txt");
    ok("write file", vfs_write("/t.txt", "hello", 5));
    ok("read it back", vfs_read("/t.txt", buf, sizeof(buf)) == 5 && memcmp(buf, "hello", 5) == 0);
    ok("stat reports the size", vfs_stat("/t.txt", &size, 0) && size == 5);
    ok("oversized append refused before allocation", !vfs_append("/t.txt", "!", 0xffffffffu));
    ok("append", vfs_append("/t.txt", "!!", 2));
    ok("append grew the file",
       vfs_read("/t.txt", buf, sizeof(buf)) == 7 && memcmp(buf, "hello!!", 7) == 0);

    u32 n = vfs_count("/");
    ok("create second file", vfs_write("/u.txt", "x", 1) && vfs_count("/") == n + 1);
    ok("delete", vfs_delete("/t.txt") && !vfs_stat("/t.txt", 0, 0));
    vfs_delete("/u.txt");
}

static void test_paths(void) {
    char out[VFS_PATH_MAX];

    ok("an absolute path is left alone",
       vfs_resolve("/a/b", out, sizeof(out)) && strcmp(out, "/a/b") == 0);
    ok("repeated slashes collapse",
       vfs_resolve("//a///b", out, sizeof(out)) && strcmp(out, "/a/b") == 0);
    ok("a dot goes nowhere",
       vfs_resolve("/a/./b", out, sizeof(out)) && strcmp(out, "/a/b") == 0);
    ok("dot dot climbs one",
       vfs_resolve("/a/b/..", out, sizeof(out)) && strcmp(out, "/a") == 0);
    ok("dot dot in the middle",
       vfs_resolve("/a/../b", out, sizeof(out)) && strcmp(out, "/b") == 0);
    ok("dot dot stops at the root",
       vfs_resolve("/../../..", out, sizeof(out)) && strcmp(out, "/") == 0);
    ok("the root resolves to itself",
       vfs_resolve("/", out, sizeof(out)) && strcmp(out, "/") == 0);

    /* Relative paths are joined to wherever the caller is. */
    ok("a directory can be entered", vfs_mkdir("/sub") && vfs_chdir("/sub"));
    ok("the working directory follows", strcmp(vfs_cwd(), "/sub") == 0);
    ok("a relative name resolves inside it",
       vfs_resolve("f.txt", out, sizeof(out)) && strcmp(out, "/sub/f.txt") == 0);
    ok("and dot dot leaves it",
       vfs_resolve("../g.txt", out, sizeof(out)) && strcmp(out, "/g.txt") == 0);
    vfs_chdir("/");
    vfs_rmdir("/sub");

    /* A path near the longest (255 bytes since 0.210.0; 127 before, and an
       archive's deep folders could not be written): four folders of 55
       letters under /lp, 227 bytes, and a file in the last, 233. */
    char dir[VFS_PATH_MAX], file[VFS_PATH_MAX], level[4][VFS_PATH_MAX];
    u32 n = 0;
    for (const char *s = "/lp"; *s; s++) dir[n++] = *s;
    dir[n] = 0;
    bool made = vfs_mkdir(dir);
    for (int k = 0; k < 4; k++) {
        dir[n++] = '/';
        for (int i = 0; i < 55; i++) dir[n++] = (char)('a' + k);
        dir[n] = 0;
        strcpy(level[k], dir);
        made = made && vfs_mkdir(dir);
    }
    strcpy(file, dir);
    strcpy(file + n, "/f.txt");
    char buf[8];
    ok("folders four deep make a path of 227 bytes", made && n == 227);
    ok("a file at the bottom, 233 bytes, is written and read back",
       vfs_write(file, "deep", 4) && vfs_read(file, buf, sizeof(buf)) == 4 && memcmp(buf, "deep", 4) == 0);
    ok("the working directory holds all 227", vfs_chdir(dir) && strcmp(vfs_cwd(), dir) == 0);
    ok("and a name is found from there", vfs_read("f.txt", buf, sizeof(buf)) == 4);
    char past[VFS_PATH_MAX + 64];
    for (u32 i = 0; i < sizeof(past) - 1; i++) past[i] = (i % 32) ? 'z' : '/';
    past[sizeof(past) - 1] = 0;
    ok("a path past the longest is refused, not cut short", !vfs_resolve(past, out, sizeof(out)));
    char tall[VFS_PATH_MAX];
    u32 t = 0;
    for (int k = 0; k < 60; k++) { tall[t++] = '/'; tall[t++] = 'q'; }
    tall[t] = 0;
    ok("a path sixty folders deep resolves (thirty two was the most)",
       vfs_resolve(tall, out, sizeof(out)) && strcmp(out, tall) == 0);
    vfs_chdir("/");
    vfs_delete(file);
    for (int k = 3; k >= 0; k--) vfs_rmdir(level[k]);
    vfs_rmdir("/lp");
}

static void test_directories(void) {
    vfs_delete("/d/inner.txt");
    vfs_rmdir("/d/deep");
    vfs_rmdir("/d");

    ok("mkdir creates one", vfs_mkdir("/d"));
    bool is_dir = false;
    ok("it stats as a directory", vfs_stat("/d", 0, &is_dir) && is_dir);
    ok("making it twice fails", !vfs_mkdir("/d"));

    ok("a file can be written inside it", vfs_write("/d/inner.txt", "nested", 6));
    char buf[16];
    ok("and read back out", vfs_read("/d/inner.txt", buf, sizeof(buf)) == 6 &&
                            memcmp(buf, "nested", 6) == 0);
    ok("it lists inside, not outside", vfs_count("/d") == 1);

    ok("directories nest", vfs_mkdir("/d/deep") && vfs_write("/d/deep/x", "y", 1));
    ok("the nested file reads back", vfs_read("/d/deep/x", buf, sizeof(buf)) == 1);
    ok("a path through two levels resolves",
       vfs_stat("/d/deep/../deep/x", 0, 0));

    ok("rmdir refuses a directory with things in it", !vfs_rmdir("/d"));
    ok("emptying it lets rmdir work",
       vfs_delete("/d/deep/x") && vfs_rmdir("/d/deep") &&
       vfs_delete("/d/inner.txt") && vfs_rmdir("/d"));
    ok("and it is gone", !vfs_stat("/d", 0, 0));
}

static void test_timer(void) {
    u64 a = timer_ticks();
    sleep_ms(60);
    u64 b = timer_ticks();
    ok("timer advances", b > a);
    ok("timer roughly matches the requested delay", (b - a) >= 4 && (b - a) <= 20);

    /* And that nothing but the timer moves the clock.
     *
     * A task that gives up the rest of its slice raises an interrupt to get
     * a switch, and for a long time the interrupt it raised was the timer's
     * own, because the timer's handler ends in the scheduler and that was
     * the cheapest way to reach it. What it also reached was the rest of
     * that handler, starting with the tick counter. So every yield counted
     * as a hundredth of a second that had not happened, and the clock ran at
     * whatever rate the machine happened to be giving up slices: measured
     * against the chip that keeps the date, a hundred hertz timer read two
     * hundred with one task sleeping in a loop.
     *
     * Nothing else in the kernel could have noticed. Every sleep, timeout
     * and deadline is counted in these ticks, so they were all short
     * together and all agreed with each other.
     *
     * Measured this way rather than against the clock chip: the rate a guest
     * sees under a hypervisor is not the rate it asked for -- interrupts
     * arrive late and are dropped outright while it is halted, and the same
     * kernel on the same machine reads anywhere between sixty and ninety
     * against a hundred. Fifty yields against a counter that should barely
     * move has no such slack in it. */
    u64 quiet = timer_ticks();
    for (int i = 0; i < 50; i++) task_yield();
    u64 gained = timer_ticks() - quiet;
    ok("giving up a slice is not a tick of the clock", gained < 10);
    if (gained >= 10)
        kprintf("        fifty yields added %d ticks\n", (u32)gained);

    /* A deadline that passes with interrupts off, which a wait inside a
       system call or at boot needs: measured in ticks, an NVMe command that
       never came back was waited on for ever. Fifty milliseconds and a
       hundred, interrupts off, timed by the cycle counter: the second about
       twice the first, and the first near fifty by a rate taken from a
       sleep (a guest's ticks run slow, so the bounds are wide; the ratio has
       no such slack). A tick dropped during that sleep makes the rate too
       high and fifty read short, never long: on a host running the gate's
       other machines at once it read under 25, so the floor is 10, which
       still fails a deadline counting port reads (it read 1). */
    u64 c0 = rdtsc(), k0 = timer_ticks();
    sleep_ms(100);
    u64 cycles = rdtsc() - c0, ticked = timer_ticks() - k0;
    u64 per_ms = ticked ? cycles / (ticked * (1000 / timer_hz())) : 0;
    u64 took[2];
    u32 asked[2] = { 50, 100 };
    for (int i = 0; i < 2; i++) {
        __asm__ volatile ("cli");
        spin_deadline_t d;
        spin_deadline_start(&d, asked[i]);
        u64 s = rdtsc();
        while (!spin_deadline_passed(&d)) __asm__ volatile ("pause");
        took[i] = rdtsc() - s;
        __asm__ volatile ("sti");
    }
    u64 ms50 = per_ms ? took[0] / per_ms : 0;
    ok("a deadline passes with interrupts off, twice as long for twice the time",
       took[1] > took[0] * 3 / 2 && took[1] < took[0] * 5 / 2);
    ok("and fifty milliseconds of it is near fifty", ms50 >= 10 && ms50 <= 400);

    /* Powering off is asked for through a system call, interrupts off, and
       waited on with sleep_ms, a halt until a tick that never came: a
       firmware that took no notice was a machine hung for good. */
    power_test_ignored(true);
    __asm__ volatile ("cli");
    bool still_on = !power_off();
    __asm__ volatile ("sti");
    power_test_ignored(false);
    ok("powering off with interrupts off says so and comes back when the firmware takes no notice", still_on);
    if (ms50 < 10 || ms50 > 400) kprintf("        fifty took %d\n", (u32)ms50);
}

static volatile int bp_hits = 0;
static void on_breakpoint(registers_t *r) { (void)r; bp_hits++; }

static void test_interrupts(void) {
    /* If the IDT were broken this would have triple faulted long ago, but
       take an explicit software interrupt to be sure the whole path still
       works: stub, dispatcher, handler, and the return. */
    register_interrupt_handler(3, on_breakpoint);
    int before = bp_hits;
    __asm__ volatile ("int $3");
    ok("software interrupt reached its handler", bp_hits == before + 1);
    __asm__ volatile ("int $3");
    __asm__ volatile ("int $3");
    ok("handler is re-entrant", bp_hits == before + 3);
}


static u32 small_capacity(void) { return 4; }
static u32 single_sector(void) { return 1; }
static u32 commands;
static bool count_command(u32 lba, u32 count, const void *src) {
    (void)lba; (void)count; (void)src;
    commands++;
    return true;
}

static void test_disk(void) {
    static const blkdev_t fake = { .driver="bounds", .sectors=small_capacity,
        .max_run=single_sector, .write=count_command };
    u32 id = blk_register(&fake);
    if (id != BLK_NONE) {
        static const u8 zeros[1024];
        commands = 0;
        ok("reject whole write before sector split", !blk_write_on(id,3,2,zeros) &&
           !blk_write_on(id,2,0xffffffffu,zeros) && !commands);
        ok("write through final sector", blk_write_on(id,2,2,zeros) && commands == 2);
        blk_unregister(id);
    }
    if (!blk_present()) { kprintf("  SKIP  no disk attached\n"); return; }
    ok("disk reports a size", blk_sectors() > 0);

    /* Use a sector well past the filesystem so nothing real is disturbed,
       and put back whatever was there. */
    u32 lba = blk_sectors() - 4;
    u8 original[SECTOR_SIZE], probe[SECTOR_SIZE], back[SECTOR_SIZE];
    ok("read a sector", blk_read(lba, 1, original));

    for (u32 i = 0; i < SECTOR_SIZE; i++) probe[i] = (u8)(i * 7 + 3);
    ok("write a sector", blk_write(lba, 1, probe));
    ok("read it back", blk_read(lba, 1, back));
    ok("what came back is what went out", memcmp(probe, back, SECTOR_SIZE) == 0);

    blk_write(lba, 1, original);
    ok("original contents restored", blk_read(lba, 1, back) && memcmp(original, back, SECTOR_SIZE) == 0);

    /* More sectors than any one driver command can carry.
     *
     * The AHCI driver stops at eight and the ATA one at 255, so a request
     * for sixteen is a single command on one of them and has to be split on
     * the other. Nothing above this layer should be able to tell which,
     * and until the block layer split them, nothing above it could: the
     * boot log asked for 32 and quietly wrote nothing on every AHCI
     * machine while passing on every ATA one. */
    if (blk_sectors() > 64) {
        static u8 big_out[16 * SECTOR_SIZE], big_in[16 * SECTOR_SIZE];
        static u8 big_keep[16 * SECTOR_SIZE];
        u32 at = blk_sectors() - 24;

        ok("a run longer than one command reads", blk_read(at, 16, big_keep));

        /* A pattern that differs between sectors, so a split that repeats or
           drops one is visible rather than averaging out. */
        for (u32 i = 0; i < sizeof(big_out); i++)
            big_out[i] = (u8)((i / SECTOR_SIZE) * 31 + (i % SECTOR_SIZE) * 7 + 11);

        ok("a run longer than one command writes", blk_write(at, 16, big_out));
        ok("and reads back", blk_read(at, 16, big_in));
        ok("every sector of it survived the round trip",
           memcmp(big_out, big_in, sizeof(big_out)) == 0);

        blk_write(at, 16, big_keep);
        ok("the long run was put back",
           blk_read(at, 16, big_in) && memcmp(big_keep, big_in, sizeof(big_keep)) == 0);

        /* A count of zero is not a short request, it is a caller mistake. */
        ok("a zero length request is refused", blk_read(at, 0, big_in) == false);
    }
}

static void test_net(void) {
    ok("RTL8852BE receive-only beacon filters and restoration",wifi_route_test());
    ok("RTL8852BE download-to-station handoff and DMA idle guards",wifi_station_test());
    ok("RTL8852BE TX descriptors, queue wrap, backpressure and bounds",wifi_tx_test());
    ok("RTL8852BE packet partitions, ownership and timeout",wifi_buffer_test());
    ok("RTL8852BE receiver tuning, path agreement and lock guards",wifi_tune_test());
    ok("RTL8852BE cold MAC, crystal timeout and two-path RC rollback",wifi_radio_test());
    ok("RTL8852BE receive queue ownership, wrap and stale cursor rejection",wifi_ring_test());
    ok("RTL8852BE channel 12 isolation, descriptor ownership and readiness",wifi_queue_test());
    ok("RTL8852BE PCI resume guards and power status preservation",wifi_power_test());
    ok("RTL8852BE staging rejects bad destinations, wrong cuts and partial writes",wifi_stage_test());
    ok("RTL8852BE bounded channel power tables and board matching",wifi_limits_test());
    ok("RTL8852BE firmware directory bounds and cut matching",wifi_directory_test());
    ok("RTL8852B ECO 2 firmware layout and multi-record replay",bt_dat_test());
    ok("RTL8852B USB ROM match, patch fragments, acknowledgement and version",bt_patch_test());
    {
        u32 old=sound_volume(),l=0,r=0;
        i16 frames[128]={1200,-2600},played[128];
        sound_bt_route(48000);
        sound_set_volume(100);
        bool queued=sound_write(frames,64)==64 && sound_queued()==64;
        sound_peaks(&l,&r);
        sound_bt_pull(played);
        bool same=!memcmp(frames,played,sizeof frames) && !sound_queued();
        sound_write(frames,64);
        sound_bt_route(44100);
        sound_bt_pull(played);
        memset(frames,0,sizeof frames);
        bool clear=!memcmp(frames,played,sizeof frames);
        sound_bt_route(0);
        sound_set_volume(old);
        ok("Bluetooth stereo queue, meter and clean route switch",queued && same &&
           l==1200 && r==2600 && clear);
    }
    ok("Bluetooth SBC allocation, silent frame CRC and channel separation",sbc_test());
    ok("Bluetooth HID and AVDTP negotiation and fragmented input",profile_test());
    ok("Bluetooth Classic inquiry, comparison, rejection and encrypted link events",bt_test());
    ok("RTL8168 ring wrap, burst backlog, link loss and receive bounds", gbe_ring_test());
    /* Before the skip, because the interesting case for this one is the
       machine that has no driven card: a network controller sitting on the
       bus with nothing here able to drive it must be reported as that and
       not as an empty slot, and a machine that is working must never
       report one. */
    u16 uv = 0, ud = 0;
    bool stranded = netdev_undriven(&uv, &ud);
    ok("a card that is driven is not also reported as undriven",
       !(net_up() && stranded));
    ok("an undriven card is named by its ids", !stranded || (uv && uv != 0xFFFF));

    if (!net_up()) { kprintf("  SKIP  no network card\n"); return; }
    const u8 *m = net_mac();
    bool nonzero = false;
    for (int i = 0; i < 6; i++) if (m[i]) nonzero = true;
    ok("card has a mac address", nonzero);

    ok("dhcp obtained a lease", net_dhcp(8000));
    if (net_ip()) {
        ok("address is not zero", net_ip() != 0);
        ok("gateway was supplied", net_gateway() != 0);
        ok("resolver was supplied", net_dns() != 0);
        ok("gateway answers icmp", net_ping(net_gateway(), 3000) >= 0);
        ipv4_t ip = 0;
        ok("dns resolves a name", net_resolve("example.com", &ip, 6000) && ip != 0);
    }
}

/* What the filesystem asks of the disk, counted, so a return to a sector a
   request cannot quietly pass. Bounded by the file's own runs of clusters,
   so a disk whose free space is in pieces does not make it fail: it was 1023
   writes to write 256 KiB and 513 reads to read it, 2045 reads to list a
   directory of forty files, and a cache flush after every write on ATA. */
static void test_fat_io(void) {
    if (!fat_mounted()) { kprintf("  SKIP  no disk mounted\n"); return; }
    u32 big = 256 * 1024, sectors = big / SECTOR_SIZE;
    u8 *p = (u8 *)kmalloc(big), *q = (u8 *)kmalloc(big);
    if (!p || !q) { kfree(p); kfree(q); kprintf("  SKIP  no memory\n"); return; }
    for (u32 i = 0; i < big; i++) p[i] = (u8)(i * 7 + (i >> 9));
    bool ata = strcmp(blk_driver(), "ata") == 0;
    blk_io_t a, b;

    blk_io(&a);
    u32 ata_before = ata_flushes();
    bool wrote = fat_write_file("/runs.bin", p, big);
    blk_io(&b);
    u32 runs = fat_test_runs("/runs.bin");
    ok("a file of 256 KiB is written a run of sectors to a request",
       wrote && runs && b.writes - a.writes <= 5 * runs + sectors / 8 + 4);
    if (ata)
        ok("and the ata disk flushes only when it is asked to",
           ata_flushes() - ata_before == b.flushes - a.flushes);

    blk_io(&a);
    int got = fat_read_file("/runs.bin", q, big);
    blk_io(&b);
    ok("and it reads back whole", got == (int)big && memcmp(p, q, big) == 0);
    ok("a run of sectors to a request",
       b.reads - a.reads <= 2 * runs + sectors / 8 + 4);
    fat_delete_file("/runs.bin");
    kfree(p);
    kfree(q);

    char name[32], nm[64];
    u32 sz;
    bool dir;
    fat_mkdir("/iodir");
    for (int i = 0; i < 40; i++) {
        kformat(name, sizeof name, "/iodir/file%d.txt", i);
        fat_write_file(name, (const u8 *)"x", 1);
    }
    u32 n = fat_count("/iodir");
    for (u32 i = 0; i < n; i++) fat_list("/iodir", i, nm, &sz, &dir);
    blk_io(&a);
    u32 again = fat_count("/iodir");
    for (u32 i = 0; i < again; i++) fat_list("/iodir", i, nm, &sz, &dir);
    blk_io(&b);
    ok("a directory of forty files listed twice is read once",
       n == 40 && again == 40 && b.reads == a.reads);

    /* Long names beginning the same way, past what the directory cache
       holds: the short name for each was found by asking the directory
       about ~1, ~2 and so on, a whole pass for each number. */
    fat_mkdir("/aliases");
    for (int i = 0; i < 100; i++) {
        kformat(name, sizeof name, "/aliases/Screenshot %03d.png", i);
        fat_write_file(name, (const u8 *)"x", 1);
    }
    blk_io(&a);
    bool made = fat_write_file("/aliases/Screenshot 100.png", (const u8 *)"x", 1);
    blk_io(&b);
    ok("the hundred and first name beginning the same way reads its folder a few times, not a hundred",
       made && fat_count("/aliases") == 101 && b.reads - a.reads < 200);
    ok("and every one of them has a short name of its own",
       fat_test_short_names_unique("/aliases"));
    kprintf("        the hundred and first file took %u reads\n",
            b.reads - a.reads);
    for (int i = 0; i <= 100; i++) {
        kformat(name, sizeof name, "/aliases/Screenshot %03d.png", i);
        fat_delete_file(name);
    }
    fat_rmdir("/aliases");

    /* And past the last number: the thousandth such name was handed ~999,
       which another file already had. */
    u8 al[11];
    static const u8 none[1][11] = { { 0 } };
    bool gave = fat_test_alias("Screenshot 2026.png", 998, none, al);
    ok("the last number is still used before anything else",
       gave && memcmp(al, "SCRE~999PNG", 11) == 0);
    gave = fat_test_alias("Screenshot 2026.png", 999, none, al);
    bool hex = true;
    for (u32 k = 2; k < 6; k++)
        if (!((al[k] >= '0' && al[k] <= '9') || (al[k] >= 'A' && al[k] <= 'F'))) hex = false;
    ok("with all 999 taken, a short name none of them has",
       gave && memcmp(al, "SC", 2) == 0 && hex && al[6] == '~' && al[7] == '1'
       && memcmp(al + 8, "PNG", 3) == 0);
    u8 first[2][11];
    memcpy(first[0], al, 11);
    memset(first[1], 0, 11);
    u8 al2[11];
    gave = fat_test_alias("Screenshot 2026.png", 999, first, al2);
    ok("and when that one is taken too, another",
       gave && memcmp(al2, al, 11) != 0 && al2[6] == '~');

    /* A write from outside the filesystem -- here the same bytes put back
       where the disk check keeps its probe -- could have been to a directory,
       so what is kept goes. */
    u8 keep[SECTOR_SIZE];
    u32 lba = blk_sectors() - 4;
    if (blk_read(lba, 1, keep)) blk_write(lba, 1, keep);
    blk_io(&a);
    fat_count("/iodir");
    blk_io(&b);
    ok("and read again once anybody else has written to the disk", b.reads > a.reads);

    for (int i = 0; i < 40; i++) {
        kformat(name, sizeof name, "/iodir/file%d.txt", i);
        fat_delete_file(name);
    }
    fat_rmdir("/iodir");
}
static void test_tcp(void) {
    /* The receive side on its own, fed by hand, starting just short of the
       wrap so the sequence numbers cross it. Bytes past a hole used to be
       thrown away, and a card that lost the tail of a burst then cost a
       download the peer's whole retransmission timer. */
    int h = tcp_test_open();
    ok("a connection with no wire under it can be opened", h >= 0);
    if (h < 0) return;
    u8 got[64];
    u32 n;

    tcp_test_segment(h, 0, "abc", 3, false);
    tcp_test_segment(h, 5, "fgh", 3, false);
    ok("bytes past a hole are kept and not acknowledged", tcp_test_next(h) == 3);
    n = tcp_recv(h, got, 2, 0);
    ok("and what came before the hole reads as usual", n == 2 && memcmp(got, "ab", 2) == 0);

    tcp_test_segment(h, 3, "de", 2, false);
    ok("the hole filled, the bytes past it are acknowledged with it", tcp_test_next(h) == 8);
    n = tcp_recv(h, got, sizeof(got), 0);
    ok("and read in their places, though a read came in between",
       n == 6 && memcmp(got, "cdefgh", 6) == 0);

    tcp_test_segment(h, 12, "mnop", 4, true);
    ok("an end that arrives past a hole does not end the stream",
       !tcp_ended(h) && tcp_test_next(h) == 8);
    tcp_test_segment(h, 6, "ghijkl", 6, false);   /* g and h are here already */
    n = tcp_recv(h, got, sizeof(got), 0);
    ok("a resend overlapping what arrived adds only its new bytes",
       n == 8 && memcmp(got, "ijklmnop", 8) == 0);
    ok("and the end counts once every byte before it is in",
       tcp_ended(h) && tcp_test_next(h) == 17);
    tcp_test_close(h);

    ok("a reply and FIN arriving together acknowledge the sent payload", tcp_test_fast_close(true));
    ok("a close with a partial acknowledgement still fails the send", tcp_test_fast_close(false));

    /* A peer that answers seven seconds late, as badssl.com's servers did
       on 2026-11-20, is waited for; one that never answers is let go at the
       deadline asked for, not held. */
    ok("a connection answered seven seconds late is made", tcp_test_connect(TCP_CONNECT_MS, 7000));
    u64 asked = timer_ticks();
    bool none = !tcp_test_connect(1500, 0);
    ok("one never answered is let go at its deadline",
       none && timer_ticks() - asked < (u64)timer_hz() * 4);
}


static void test_video(void) {
    ok("SVGA queues whole commands across wrap and rejects a full FIFO",svga_queue_test());
    if (!fb_active()) { kprintf("  SKIP  no framebuffer\n"); return; }
    ok("mode is the one that was asked for", fb_width() == 1024 && fb_height() == 768);
    ok("pitch matches the width", fb_pitch() == fb_width() * 4);
    ok("text grid derives from the font", fbcon_cols() == fb_width() / FONT_W);

    /* A screen a UEFI firmware set up red first gets its pixels red first.
       It used to get them blue first, like every other screen, and showed
       everything with red and blue swapped. QEMU's firmware only offers
       blue first, so the card here is a stand-in. */
    {
        u8 rgbx[4], bgrx[4];
        if (fb_test_orders(rgbx, bgrx)) {
            ok("a screen that takes red first is sent red first",
               rgbx[0] == 0x12 && rgbx[1] == 0x34 && rgbx[2] == 0x56);
            ok("and one that takes blue first is sent blue first",
               bgrx[0] == 0x56 && bgrx[1] == 0x34 && bgrx[2] == 0x12);
        } else {
            kprintf("  SKIP  drawing goes straight to the card here\n");
        }
    }

    /* Write a pixel and read it back out of the back buffer. */
    u32 probe = RGB(0x12, 0x34, 0x56);
    u32 keep = fb_get(900, 700);
    if (fb_double_buffered()) {
        fb_flush();
        fb_put(900,700,keep^0xffffff);
        fb_flush();
        u64 changed=fb_last_sent();
        fb_flush();
        ok("one changed pixel costs one cache line then no transfer",
           changed==64 && !fb_last_sent());
    }
    fb_put(900, 700, probe);
    ok("pixel round trips", fb_get(900, 700) == probe);

    fb_rect(880, 690, 20, 20, RGB(1, 2, 3));
    ok("rect fills its interior", fb_get(890, 700) == RGB(1, 2, 3));
    ok("rect stops at its edge", fb_get(905, 700) != RGB(1, 2, 3));
    fb_put(900, 700, keep);

    bool inked = false;
    for (u32 y = 0; y < FONT_H; y++) if (font8x16[(u8)'A' - FONT_FIRST][y]) inked = true;
    ok("font has glyph data", inked);
}

/* A press and a release that both happen between two reads of the state.
 *
 * Nothing samples fast enough to be sure of catching one: the window manager
 * reads the mouse once a pass of its loop and a pass that composites the
 * whole screen is not short. So the driver keeps every change until it is
 * taken, and this is that. Without it a click on a busy desktop does nothing
 * and there is nothing anywhere to say why. */
static void test_mouse_edges(void) {
    mouse_edge_t e;
    while (mouse_take_edge(&e)) { }             /* start from empty */

    /* Down and up again with no reading in between, which is the case. */
    mouse_inject(0, 0, 1);
    mouse_inject(0, 0, 0);

    bool saw_down = false, saw_up = false;
    int n = 0;
    while (mouse_take_edge(&e)) {
        if (e.buttons & 1) saw_down = true;
        else if (saw_down) saw_up = true;
        n++;
    }
    ok("a press and release inside one frame are both kept", saw_down && saw_up);
    ok("and in the order they happened", n == 2);

    /* And the position each one happened at, which is what a click is: where
       the button went down, not where the pointer drifted to afterwards. */
    while (mouse_take_edge(&e)) { }
    i32 was_x = mouse_x();
    mouse_inject(7, 0, 1);                      /* moved and pressed */
    mouse_inject(9, 0, 1);                      /* moved again, still down */
    mouse_inject(0, 0, 0);
    bool right_place = false;
    while (mouse_take_edge(&e))
        if (e.buttons & 1) right_place = (e.x == was_x + 7);
    ok("a press carries where the pointer was when it happened", right_place);

    while (mouse_take_edge(&e)) { }
    mouse_inject(-16, 0, 0);                    /* put it back */
}

/* The console, counted. Once the text reached the bottom, every line moved
   the whole screen up a line and sent all of it to the card, and every
   character took the pointer off and put it back wherever it was: a third of
   this test's own time went on printing it. Driven through fbcon_putc, so
   none of it reaches the serial log. */
static void test_console(void) {
    if (!fb_double_buffered()) { kprintf("  SKIP  no back buffer\n"); return; }
    u32 rows = fbcon_rows();
    u64 f0 = fb_frames();
    for (u32 i = 0; i < 2 * rows; i++) fbcon_putc('\n');
    ok("text past the bottom sends the whole screen now and then, not every line",
       fb_frames() - f0 <= 12);

    /* The pointer into the top left corner, far from the text at the bottom. */
    bool pointer = mouse_present();
    i32 x0 = mouse_x(), y0 = mouse_y();
    u8 b = mouse_buttons();
    if (pointer) mouse_inject(-100000, 100000, b);
    /* Both counted before either is reported: reporting prints a line, and a
       line can scroll, which takes the pointer off wherever it is. */
    u32 h0 = mouse_hides();
    u64 r0 = fb_rect_flushes();
    for (int i = 0; i < 8; i++) fbcon_putc('.');
    u64 rects = fb_rect_flushes() - r0;
    u32 hides = mouse_hides() - h0;
    bool far = pointer && mouse_over(0, 0, 1, 1);
    ok("a character sends its cells once", rects == 8);
    if (far) ok("and leaves a pointer far from it where it is", hides == 0);

    /* What a character looks like, against the font: one colour where the
       glyph has a bit and another where it has none. After a clear it is in
       the corner, and the cursor it leaves is in the next cell along; the
       pointer goes to the opposite corner, out of its way. */
    if (pointer) mouse_inject(100000, -100000, b);
    fbcon_clear();
    fbcon_putc('A');
    const u8 *g = font8x16['A' - FONT_FIRST];
    u32 ink = 0, paper = 0;
    bool seen_ink = false, seen_paper = false, same = true;
    for (u32 y = 0; y < FONT_H; y++)
        for (u32 x = 0; x < FONT_W; x++) {
            u32 px = fb_get(x, y);
            if (g[y] & (0x80 >> x)) { if (!seen_ink) { ink = px; seen_ink = true; } same &= px == ink; }
            else { if (!seen_paper) { paper = px; seen_paper = true; } same &= px == paper; }
        }
    ok("and draws it as the font has it", same && seen_ink && seen_paper && ink != paper);

    /* Held, as the desktop holds it, two screens of lines and a letter
       leave the screen as it was: nothing drawn, nothing scrolled, nothing
       sent. */
    u64 f1 = fb_frames(), r1 = fb_rect_flushes();
    fbcon_hold(true);
    for (u32 i = 0; i < 2 * rows; i++) fbcon_putc('\n');
    fbcon_putc('B');
    fbcon_hold(false);
    bool kept = true;
    for (u32 y = 0; y < FONT_H; y++)
        for (u32 x = 0; x < FONT_W; x++)
            kept &= fb_get(x, y) == ((g[y] & (0x80 >> x)) ? ink : paper);
    ok("while the desktop holds the screen the console draws nothing on it",
       kept && fb_frames() == f1 && fb_rect_flushes() == r1);
    if (pointer) mouse_inject(x0 - mouse_x(), mouse_y() - y0, b);   /* back where it was */
}

static void test_mouse(void) {
    if (!mouse_present()) { kprintf("  SKIP  no mouse\n"); return; }
    ok("pointer starts on screen",
       mouse_x() >= 0 && mouse_x() < (i32)fb_width() &&
       mouse_y() >= 0 && mouse_y() < (i32)fb_height());
}


static void test_fat(void) {
    if (!blk_present()) { kprintf("  SKIP  no disk attached\n"); return; }
    ok("volume is mounted", fat_mounted());
    /* The count is what decides the width, so the range it has to be in
       is the range for the width it came out as. A volume that claims to
       be one and counts as the other is the corruption this catches. */
    ok("cluster count is in range for the width it is",
       fat_type() == 32 ? (fat_total_clusters() >= 65525 &&
                           fat_total_clusters() <= 0x0FFFFFF5u)
                        : (fat_total_clusters() >= 4085 &&
                           fat_total_clusters() <= 65524));
    ok("clusters are a sensible size", fat_cluster_bytes() >= 512);

    /* A file that spans more than one cluster exercises chain following,
       which a single sector write would not. */
    u32 big = fat_cluster_bytes() * 2 + 137;
    u8 *out = (u8 *)kmalloc(big);
    u8 *in  = (u8 *)kmalloc(big);
    if (!out || !in) { ok("scratch buffers", false); return; }
    for (u32 i = 0; i < big; i++) out[i] = (u8)(i * 31 + 7);

    ok("write a multi-cluster file", fat_write_file("/sptest.bin", out, big));
    int got = fat_read_file("/sptest.bin", in, big);
    ok("read back the same length", got == (int)big);
    ok("read back the same bytes", got == (int)big && memcmp(out, in, big) == 0);
    ok("it appears in the directory", fat_count("/") > 0);
    ok("delete removes it", fat_delete_file("/sptest.bin"));
    ok("and it is gone", fat_read_file("/sptest.bin", in, big) < 0);

    /* A subdirectory is a cluster chain rather than the fixed root area, so
       it exercises a different path through the same code. */
    fat_delete_file("/sub/deep.bin");
    fat_rmdir("/sub");
    ok("a subdirectory can be made", fat_mkdir("/sub"));
    ok("a file spanning clusters fits in it", fat_write_file("/sub/deep.bin", out, big));
    ok("and reads back byte for byte",
       fat_read_file("/sub/deep.bin", in, big) == (int)big && memcmp(out, in, big) == 0);
    ok("the root does not show what is inside it", fat_count("/sub") == 1);
    ok("cleaning up works",
       fat_delete_file("/sub/deep.bin") && fat_rmdir("/sub"));

    kfree(out);
    kfree(in);
}

/* --- names that are not quite each other, and the order of a delete --------
 *
 * Four faults that each hit the wrong file or lose one, and none of which a
 * test that only ever uses one short name at a time could see. */
static bool reads_as(const char *path, const char *want) {
    char buf[32];
    u32 n = (u32)strlen(want);
    int got = fat_read_file(path, (u8 *)buf, sizeof(buf));
    return got == (int)n && memcmp(buf, want, n) == 0;
}

/* A 16 GiB FAT32 volume that exists only as the answers to reads: a boot
   sector, the first sector of each FAT holding the reserved entries and an
   empty root directory, and zeros everywhere else, which is every cluster
   free. Nothing can be written to it. It is how free space past 4 GiB gets
   counted without a 16 GiB image. */
#define BIG_SECTORS 33554432u
#define BIG_FAT     4096u
#define BIG_RESERVED 32u

static bool big_read(u32 lba, u32 count, void *buf) {
    u8 *out = (u8 *)buf;
    for (u32 i = 0; i < count; i++, out += 512) {
        memset(out, 0, 512);
        u32 s = lba + i;
        if (s == 0) {
            out[0] = 0xEB; out[1] = 0x58; out[2] = 0x90;
            memcpy(out + 3, "MSDOS5.0", 8);
            *(u16 *)(out + 11) = 512;
            out[13] = 64;                             /* 32 KiB clusters */
            *(u16 *)(out + 14) = BIG_RESERVED;
            out[16] = 2;
            out[21] = 0xF8;
            *(u32 *)(out + 32) = BIG_SECTORS;
            *(u32 *)(out + 36) = BIG_FAT;
            *(u32 *)(out + 44) = 2;                   /* root directory cluster */
            *(u16 *)(out + 48) = 1;
            *(u16 *)(out + 50) = 6;
            out[64] = 0x80; out[66] = 0x29;
            *(u32 *)(out + 67) = 0x12345678;
            memcpy(out + 71, "BIG        ", 11);
            memcpy(out + 82, "FAT32   ", 8);
            out[510] = 0x55; out[511] = 0xAA;
        } else if (s == BIG_RESERVED || s == BIG_RESERVED + BIG_FAT) {
            *(u32 *)(out + 0) = 0x0FFFFFF8;
            *(u32 *)(out + 4) = 0x0FFFFFFF;
            *(u32 *)(out + 8) = 0x0FFFFFFF;           /* the root, one cluster */
        }
    }
    return true;
}

static bool big_write(u32 lba, u32 count, const void *buf) {
    (void)lba; (void)count; (void)buf;
    return false;
}
static bool big_flush(void) { return true; }
static u32 big_sectors(void) { return BIG_SECTORS; }
static u32 big_max_run(void) { return 128; }
static const char *big_model(void) { return "selftest 16 GiB"; }
static const blkdev_t big_dev = {
    "selftest", big_read, big_write, big_flush, big_sectors, big_max_run, big_model, true,
};

static void test_fat_big(void) {
    if (fat_mounted_on(FAT_VOL_USB)) { kprintf("  SKIP  a stick is using the second volume\n"); return; }
    u32 id = blk_register(&big_dev);
    if (id == BLK_NONE) { kprintf("  SKIP  no room for another disk\n"); return; }

    u32 was = fat_selected();
    bool mounted = fat_mount_on(FAT_VOL_USB, id, 0);
    u64 free = 0, want = 0;
    if (mounted) {
        fat_select(FAT_VOL_USB);
        free = fat_free_bytes();
        want = (u64)(fat_total_clusters() - 1) * 32768ull;
        fat_select(was);
    }
    ok("a 16 GiB volume can be mounted", mounted);
    ok("and says how much of it is free, past 4 GiB",
       mounted && free == want && free > 0x100000000ull);
    fat_forget_volume(FAT_VOL_USB);
    blk_unregister(id);
    fat_select(was);
}

/* Whether a directory lists a name exactly as given. */
static bool listed(const char *dir, const char *name) {
    char buf[VFS_NAME_MAX];
    for (u32 i = 0; ; i++) {
        memset(buf, 'X', sizeof buf);
        if (fat_list(dir, i, buf, 0, 0) != 1) return false;
        if (strcmp(buf, name) == 0) return true;
    }
}

/* The filesystem is held by one task at a time: a rival asking about a path
   while the self test holds it, with the stick's volume chosen, has to wait
   and must not choose the disk under it. */
static volatile int fs_rival_done;
static void fs_rival(void) {
    u32 size = 0;
    bool dir = false;
    vfs_stat("/", &size, &dir);
    vfs_stat("/zelr.cfg", &size, &dir);
    fs_rival_done = 1;
    task_exit();
}

static volatile int fs_holder_in, fs_holder_stop;
static void fs_holder(void) {
    fat_enter();
    fs_holder_in = 1;
    /* Held until told to stop, and then gone without giving it back: what a
       task killed in the middle of a file operation leaves behind. */
    while (!fs_holder_stop) task_sleep(10);
    task_exit();
}

static void test_fs_lock(void) {
    ok("nobody holds the filesystem to begin with", fat_held_by_nobody());
    fs_rival_done = 0;
    fat_enter();
    u32 was = fat_selected();
    fat_select(FAT_VOL_USB);
    task_t *rival = task_create("fs-rival", fs_rival);
    if (!rival) {
        fat_select(was);
        fat_leave();
        kprintf("  SKIP  no second task to race the filesystem with\n");
        return;
    }
    task_sleep(150);
    ok("a second task waits while one holds the filesystem", !fs_rival_done);
    ok("and does not choose the other volume under it", fat_selected() == FAT_VOL_USB);
    fat_select(was);
    fat_leave();
    for (int w = 0; w < 200 && !fs_rival_done; w++) task_sleep(10);
    ok("and goes on when it is given back", fs_rival_done && fat_held_by_nobody());

    fs_holder_in = fs_holder_stop = 0;
    task_t *holder = task_create("fs-holder", fs_holder);
    for (int w = 0; w < 200 && holder && !fs_holder_in; w++) task_sleep(10);
    ok("a task can hold it", holder && fs_holder_in && !fat_held_by_nobody());
    if (holder) syscall_abandon(holder->pid);
    ok("and a task killed holding it gives it back", fat_held_by_nobody());
    /* Given back here if it was not, or every call after this would wait
       for it for ever. */
    if (holder && !fat_held_by_nobody()) fat_abandon(holder);
    fs_holder_stop = 1;
}

static void test_fat_names(void) {
    if (!blk_present() || !fat_mounted()) { kprintf("  SKIP  no volume\n"); return; }

    /* The longest name there is room for, sixty three bytes, comes back from
       a listing with its terminator. strncpy with room for sixty three
       wrote none at exactly that length, and the listing ran on into
       whatever followed it. */
    char name63[FAT_NAME_MAX], path63[FAT_NAME_MAX + 1];
    for (u32 i = 0; i < 59; i++) name63[i] = (char)('a' + i % 26);
    memcpy(name63 + 59, ".txt", 5);
    path63[0] = '/';
    memcpy(path63 + 1, name63, 64);
    fat_delete_file(path63);
    ok("a sixty three byte name can be written",
       fat_write_file(path63, (const u8 *)"full", 4));
    bool whole = false;
    {
        char buf[VFS_NAME_MAX];
        for (u32 i = 0; ; i++) {
            memset(buf, 'X', sizeof buf);
            if (fat_list("/", i, buf, 0, 0) != 1) break;
            if (memcmp(buf, name63, 59) == 0) {
                whole = buf[63] == 0 && strcmp(buf, name63) == 0;
                break;
            }
        }
    }
    ok("and lists whole, with its terminator", whole);
    fat_delete_file(path63);

    /* Names past ASCII, written as UTF-16 and read back as the UTF-8 they
       were given in. Each byte used to go down as a character of its own
       and come back as a question mark, so the file could not be opened by
       its name again; and a name starting with 0xE5, as the UTF-8 for much
       of CJK does, was written as a short entry marked deleted. */
    fat_delete_file("/caf\xC3\xA9 au lait.txt");
    fat_delete_file("/\xE5\xA4\xA7.txt");
    ok("a name past ASCII can be written",
       fat_write_file("/caf\xC3\xA9 au lait.txt", (const u8 *)"cup", 3));
    ok("and read back by the same name", reads_as("/caf\xC3\xA9 au lait.txt", "cup"));
    ok("and it lists as it was written", listed("/", "caf\xC3\xA9 au lait.txt"));
    ok("a name whose first byte is 0xE5 is a file, not a deleted entry",
       fat_write_file("/\xE5\xA4\xA7.txt", (const u8 *)"big", 3) &&
       reads_as("/\xE5\xA4\xA7.txt", "big") && listed("/", "\xE5\xA4\xA7.txt"));
    ok("a name that is not UTF-8 is refused rather than stored as something else",
       !fat_write_file("/bad\xFF.txt", (const u8 *)"x", 1));
    fat_delete_file("/caf\xC3\xA9 au lait.txt");
    fat_delete_file("/\xE5\xA4\xA7.txt");

    fat_delete_file("/chapter1.txt");
    fat_delete_file("/chapter10.txt");
    fat_delete_file("/longername.txt");
    fat_delete_file("/longer~1.txt");
    fat_delete_file("/orderme.txt");
    fat_delete_file("/x.txt");
    fat_delete_file("/y.txt");
    fat_delete_file("/rcdir/keep.txt");
    fat_rmdir("/rcdir");

    /* A long name that packs down to another file's short one: chapter10
       truncates to CHAPTER1TXT, which is chapter1.txt. */
    ok("chapter1.txt can be written", fat_write_file("/chapter1.txt", (const u8 *)"one", 3));
    ok("and chapter10.txt beside it", fat_write_file("/chapter10.txt", (const u8 *)"ten", 3));
    ok("chapter1.txt still says one", reads_as("/chapter1.txt", "one"));
    ok("and chapter10.txt reads back what was written to it", reads_as("/chapter10.txt", "ten"));
    ok("a name that was never written is not found by its truncation",
       !fat_stat("/chapter100.txt", 0, 0));
    ok("deleting chapter10.txt", fat_delete_file("/chapter10.txt"));
    ok("leaves chapter1.txt where it was", reads_as("/chapter1.txt", "one"));

    /* A file renamed to its own short name. The destination was found, it
       was the file itself, and it was deleted as being in the way. */
    ok("a file with a long name can be written",
       fat_write_file("/longername.txt", (const u8 *)"kept", 4));
    ok("renaming it to its own short name succeeds",
       fat_rename("/longername.txt", "/longer~1.txt"));
    ok("and the file is still there, whole", reads_as("/longer~1.txt", "kept"));

    /* Renames that take a second entry: to a long name, into another
       directory, a directory with what is in it. They were refused, and
       Files and the terminal copied and deleted instead. */
    ok("a file renamed to a long name in its directory",
       fat_write_file("/shortnm.txt", (const u8 *)"renamed", 7) &&
       fat_rename("/shortnm.txt", "/a much longer name for it.txt"));
    ok("is there under the new name, whole, and not under the old, nothing left marked",
       reads_as("/a much longer name for it.txt", "renamed") && !fat_stat("/shortnm.txt", 0, 0) &&
       fat_test_short_names_unique("/") && fat_test_renaming("/") == 0);
    ok("and moves into a directory under another long name",
       fat_mkdir("/mvdir") && fat_rename("/a much longer name for it.txt", "/mvdir/moved here.txt") &&
       reads_as("/mvdir/moved here.txt", "renamed") && !fat_stat("/a much longer name for it.txt", 0, 0));
    ok("a path through .. inside the filesystem resolves",
       fat_mkdir("/mvdir/sub") && reads_as("/mvdir/sub/../moved here.txt", "renamed"));
    /* Its ".." has to follow it: through the old one, the marker below is
       not there. */
    ok("a directory moves with what is in it, and its .. is its new parent",
       fat_write_file("/mvdir/sub/inner.txt", (const u8 *)"inside", 6) && fat_mkdir("/mvdest") &&
       fat_write_file("/mvdest/marker.txt", (const u8 *)"here", 4) &&
       fat_rename("/mvdir/sub", "/mvdest/sub moved") && !fat_stat("/mvdir/sub", 0, 0) &&
       reads_as("/mvdest/sub moved/inner.txt", "inside") &&
       reads_as("/mvdest/sub moved/../marker.txt", "here"));
    ok("a directory is not moved inside itself",
       !fat_rename("/mvdest", "/mvdest/sub moved/deeper") && fat_stat("/mvdest/sub moved", 0, 0));

    /* The same kind of rename cut by the power after each write in turn,
       what was cut off forgotten as a restart forgets it and the volume swept
       as its mount sweeps it: at every point the file has one name, and is
       whole, and nothing is left marked. Two names for one chain is what the
       mark is for: deleting either would free the other's clusters. */
    ok("a file to rename while the power fails", fat_write_file("/cut me.txt", (const u8 *)"survivor", 8));
    const char *cut_names[2] = { "/cut me.txt", "/mvdest/cut me, now longer.txt" };
    bool one_name = true, cut_whole = true, unmarked = true, finished = false;
    u32 cuts = 0;
    for (u32 k = 1; k < 64 && !finished; k++) {
        bool at_first = fat_stat(cut_names[0], 0, 0);
        fat_test_writes_left(k);
        finished = fat_rename(cut_names[at_first ? 0 : 1], cut_names[at_first ? 1 : 0]);
        fat_test_writes_left(0xFFFFFFFFu);
        fat_test_forget();
        fat_reclaim();
        bool a = fat_stat(cut_names[0], 0, 0), b = fat_stat(cut_names[1], 0, 0);
        if (a == b) one_name = false;
        if (!reads_as(cut_names[a ? 0 : 1], "survivor")) cut_whole = false;
        if (fat_test_renaming("/") || fat_test_renaming("/mvdest")) unmarked = false;
        if (!finished) cuts++;
    }
    ok("a rename cut at each write leaves one name, the file whole, nothing marked",
       finished && cuts >= 3 && one_name && cut_whole && unmarked);
    fat_delete_file(cut_names[0]);
    fat_delete_file(cut_names[1]);
    fat_delete_file("/mvdest/sub moved/inner.txt");
    fat_rmdir("/mvdest/sub moved");
    fat_delete_file("/mvdest/marker.txt");
    fat_rmdir("/mvdest");
    fat_delete_file("/mvdir/moved here.txt");
    fat_rmdir("/mvdir");

    /* A rename from one volume to another. Nothing is mounted at /usb here,
       which is the point: the disk's own /x.txt must not be what moves. */
    fat_write_file("/x.txt", (const u8 *)"disk", 4);
    ok("a rename between the stick and the disk is refused",
       !vfs_rename("/usb/x.txt", "/y.txt"));
    ok("and the disk's file of the same name was not moved instead",
       reads_as("/x.txt", "disk") && !fat_stat("/y.txt", 0, 0));

    /* A delete that the power interrupts, after the first write. The entry
       has to be what went: the other order frees the clusters first, and an
       entry left pointing at free clusters is two files sharing a disk as
       soon as anything else is written. */
    ok("a file to delete can be written",
       fat_write_file("/orderme.txt", (const u8 *)"doomed", 6));
    u64 free_before = fat_free_bytes();
    fat_test_writes_left(1);
    fat_delete_file("/orderme.txt");
    fat_test_writes_left(0xFFFFFFFFu);
    ok("a delete cut short after one write has removed the entry",
       !fat_stat("/orderme.txt", 0, 0));
    ok("and left its clusters allocated rather than free",
       fat_free_bytes() == free_before);
    ok("which the next reclaim gives back", fat_reclaim() >= 1 &&
       fat_free_bytes() > free_before);

    /* The count is kept until the table or the disk changes: Settings'
       Storage page asks four times a second, and each count was a read of
       the whole table. Kept too long, it would say a file written took
       nothing. */
    u64 free_kept = fat_free_bytes();
    blk_io_t io_was, io_now;
    blk_io(&io_was);
    u64 free_again = fat_free_bytes();
    blk_io(&io_now);
    ok("free space asked again reads nothing from the disk",
       free_again == free_kept && io_now.reads == io_was.reads);
    static u8 roomy[40000];
    for (u32 i = 0; i < sizeof(roomy); i++) roomy[i] = (u8)i;
    bool roomy_ok = fat_write_file("/roomy.bin", roomy, sizeof(roomy));
    u64 free_taken = fat_free_bytes();
    fat_delete_file("/roomy.bin");
    ok("and a file written takes from it, and gives it back deleted",
       roomy_ok && free_taken + sizeof(roomy) <= free_kept && fat_free_bytes() == free_kept);

    /* A reclaim that cannot see everything must free nothing. A directory
       it cannot read used to be taken as empty, so the files in it were
       counted as leaked and their clusters swept up. */
    ok("a directory with a file in it", fat_mkdir("/rcdir") &&
       fat_write_file("/rcdir/keep.txt", (const u8 *)"precious", 8));
    u64 free_now = fat_free_bytes();
    fat_test_subdirs_unreadable(true);
    u32 swept = fat_reclaim();
    fat_test_subdirs_unreadable(false);
    ok("a reclaim that cannot read every directory frees nothing",
       swept == 0 && fat_free_bytes() == free_now);

    fat_delete_file("/chapter1.txt");
    fat_delete_file("/longer~1.txt");
    fat_delete_file("/x.txt");
    fat_delete_file("/rcdir/keep.txt");
    fat_rmdir("/rcdir");
}


/* Builds a minimal but structurally valid ELF32 header in a caller supplied
   buffer, so individual fields can then be corrupted one at a time. */
/* A minimal but well formed ELF64 executable, which each test then damages
   in one specific way. The offsets are the ones in the specification rather
   than a struct, so that a mistake in the loader's own struct cannot hide
   here as well. */
#define ELF_PHOFF 64
static void make_elf(u8 *buf, u64 vaddr) {
    memset(buf, 0, 192);
    buf[0] = 0x7F; buf[1] = 'E'; buf[2] = 'L'; buf[3] = 'F';
    buf[4] = 2;                       /* 64 bit */
    buf[5] = 1;                       /* little endian */
    *(u16 *)(buf + 16) = 2;           /* ET_EXEC */
    *(u16 *)(buf + 18) = 62;          /* EM_X86_64 */
    *(u64 *)(buf + 24) = vaddr;       /* entry */
    *(u64 *)(buf + 32) = ELF_PHOFF;   /* phoff */
    *(u16 *)(buf + 54) = 56;          /* phentsize */
    *(u16 *)(buf + 56) = 1;           /* phnum */

    u8 *ph = buf + ELF_PHOFF;
    *(u32 *)(ph + 0)  = 1;            /* PT_LOAD */
    *(u32 *)(ph + 4)  = 5;            /* read and execute */
    *(u64 *)(ph + 8)  = 0;            /* offset */
    *(u64 *)(ph + 16) = vaddr;        /* vaddr */
    *(u64 *)(ph + 32) = 16;           /* filesz */
    *(u64 *)(ph + 40) = 16;           /* memsz */
}

static void test_elf(void) {
    u8 buf[192];
    u64 entry = 0;
    u64 dir = paging_new_directory();
    if (!dir) { ok("scratch address space", false); return; }

    ok("rejects a buffer too short to hold a header",
       elf_load(dir, buf, 8, &entry) == ELF_ERR_SHORT);

    make_elf(buf, USER_SPACE_BASE + 0x40000000ull);
    buf[1] = 'X';
    ok("rejects a bad magic number", elf_load(dir, buf, sizeof(buf), &entry) == ELF_ERR_MAGIC);

    make_elf(buf, USER_SPACE_BASE + 0x40000000ull);
    buf[4] = 1;                                     /* claims 32 bit */
    ok("rejects the wrong class", elf_load(dir, buf, sizeof(buf), &entry) == ELF_ERR_CLASS);

    make_elf(buf, USER_SPACE_BASE + 0x40000000ull);
    *(u16 *)(buf + 18) = 40;                        /* ARM */
    ok("rejects another machine", elf_load(dir, buf, sizeof(buf), &entry) == ELF_ERR_TYPE);

    /* The important one: a program must not be able to ask to be mapped
       over the kernel. */
    make_elf(buf, 0x00100000);
    ok("rejects a segment inside kernel memory",
       elf_load(dir, buf, sizeof(buf), &entry) == ELF_ERR_RANGE);

    /* Nor over the room its stack grows into. */
    make_elf(buf, USER_STACK_TOP - USER_STACK_MAX + 4096);
    ok("rejects a segment in the room the stack grows into",
       elf_load(dir, buf, sizeof(buf), &entry) == ELF_ERR_RANGE);

    make_elf(buf, USER_SPACE_BASE + 0x40000000ull);
    *(u64 *)(buf + ELF_PHOFF + 32) = 4096;          /* filesz past the end */
    ok("rejects a segment that runs off the end of the file",
       elf_load(dir, buf, sizeof(buf), &entry) == ELF_ERR_OVERFLOW);

    /* A segment of three pages with bytes from the file in its first: the
       other two are zeros, left for the fault handler to give out. */
    make_elf(buf, USER_SPACE_BASE + 0x40000000ull);
    *(u64 *)(buf + ELF_PHOFF + 40) = 3 * 4096;      /* memsz */
    u64 zlo = 0, zhi = 0;
    int zrc = elf_load(dir, buf, sizeof(buf), &entry);
    elf_zero_range(&zlo, &zhi);
    u64 seg = USER_SPACE_BASE + 0x40000000ull;
    ok("a segment's pages of nothing but zeros are left for when they are touched",
       zrc == ELF_OK && virt_to_phys_in(dir, seg) && !virt_to_phys_in(dir, seg + 4096)
       && !virt_to_phys_in(dir, seg + 8192) && zlo == seg + 4096 && zhi == seg + 3 * 4096);
    paging_free_directory(dir);
    dir = paging_new_directory();
    if (!dir) { ok("a second scratch address space", false); return; }

    make_elf(buf, USER_SPACE_BASE + 0x40000000ull);
    ok("accepts a well formed header",
       elf_load(dir, buf, sizeof(buf), &entry) == ELF_OK && entry == USER_SPACE_BASE + 0x40000000ull);

    paging_free_directory(dir);
}

/* A program waiting at the console, in machine code: read(0, buf, 16) into
   the stack below it, then exit. */
static const u8 console_reader[] = {
    0xB8, SYS_FREAD, 0, 0, 0,       /* mov eax, SYS_FREAD */
    0x31, 0xDB,                     /* xor ebx, ebx: descriptor 0 */
    0x48, 0x8D, 0x4C, 0x24, 0xC0,   /* lea rcx, [rsp - 64] */
    0xBA, 16, 0, 0, 0,              /* mov edx, 16 */
    0xCD, 0x80,                     /* int 0x80 */
    0xB8, SYS_EXIT, 0, 0, 0,        /* mov eax, SYS_EXIT */
    0x31, 0xDB,                     /* xor ebx, ebx */
    0xCD, 0x80,                     /* int 0x80 */
    0xEB, 0xFE,                     /* and, in case, stay here */
};

/* It used to halt inside the read, holding the kernel lock and staying
   runnable, so the scheduler kept handing it the processor and no other
   processor's system call got in until a key came. Waiting should be
   blocked, and cost nothing until the key. */
/* A program whose first instruction writes to its zero data: an ELF of one
   segment, two pages in memory and only the headers and these few bytes in
   the file, so its second page is the loader's to give out on first touch
   (elf_zero_range). It writes 7 there and leaves with what it reads back. */
static u8 zero_writer[0x78 + 32];

static void put_le(u8 *p, u64 v, int n) { for (int i = 0; i < n; i++) p[i] = (u8)(v >> (8 * i)); }

static u32 zero_writer_make(void) {
    static const u8 code[] = {
        0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,         /* mov rax, base + 0x1008 */
        0x48, 0xC7, 0x00, 7, 0, 0, 0,               /* mov qword [rax], 7 */
        0x8B, 0x18,                                 /* mov ebx, [rax] */
        0xB8, SYS_EXIT, 0, 0, 0,                    /* mov eax, SYS_EXIT */
        0xCD, 0x80,                                 /* int 0x80 */
        0xEB, 0xFE,                                 /* and, in case, stay here */
    };
    u64 base = USER_CODE_BASE;
    u8 *e = zero_writer;
    for (u32 i = 0; i < sizeof(zero_writer); i++) e[i] = 0;
    e[0] = 0x7F; e[1] = 'E'; e[2] = 'L'; e[3] = 'F';
    e[4] = 2; e[5] = 1; e[6] = 1;                   /* 64-bit, little endian */
    put_le(e + 16, 2, 2);                           /* an executable */
    put_le(e + 18, 0x3E, 2);                        /* for x86-64 */
    put_le(e + 20, 1, 4);
    put_le(e + 24, base + 0x78, 8);                 /* entered at the code */
    put_le(e + 32, 64, 8);                          /* program headers here */
    put_le(e + 52, 64, 2);
    put_le(e + 54, 56, 2);
    put_le(e + 56, 1, 2);                           /* one of them */
    u8 *p = e + 64;
    put_le(p, 1, 4);                                /* PT_LOAD */
    put_le(p + 4, 7, 4);                            /* read, write, run */
    put_le(p + 16, base, 8);
    put_le(p + 24, base, 8);
    put_le(p + 32, 0x78 + sizeof(code), 8);         /* in the file */
    put_le(p + 40, 0x2000, 8);                      /* in memory: two pages */
    put_le(p + 48, 0x1000, 8);
    for (u32 i = 0; i < sizeof(code); i++) e[0x78 + i] = code[i];
    put_le(e + 0x78 + 2, base + 0x1008, 8);
    return 0x78 + sizeof(code);
}

/* Lets the new task run before its starter goes on, as a tick there would. */
static void spawn_run_first(u32 pid) {
    spawn_test_probe = 0;
    for (int i = 0; i < 200; i++) {
        task_t *x = task_by_pid(pid);
        if (!x || x->state == TASK_DEAD || x->slices > 0) break;
        sleep_ms(2);
    }
}

/* A notice asked for by a program while there is no desktop to show it:
   refused. Leaves with what the call answered, plus two. */
static const u8 notice_asker[] = {
    0x48, 0x8D, 0x1D, 0x11, 0, 0, 0,   /* lea rbx, [rip + 17]: the words below */
    0xB8, SYS_NOTICE, 0, 0, 0,         /* mov eax, SYS_NOTICE */
    0xCD, 0x80,                        /* int 0x80 */
    0x8D, 0x58, 0x02,                  /* lea ebx, [rax + 2] */
    0xB8, SYS_EXIT, 0, 0, 0,           /* mov eax, SYS_EXIT */
    0xCD, 0x80,                        /* int 0x80 */
    'h', 'e', 'l', 'l', 'o', 0,
};

static void test_notice_call(void) {
    int pid = user_spawn_flat("selftest-notice", notice_asker, sizeof(notice_asker));
    int status = pid > 0 ? task_wait((u32)pid) : -100;
    ok("a program asking for a notice with no desktop up is refused", status == 1);
}

static void test_spawn_zero(void) {
    u32 size = zero_writer_make();
    u64 lo = 0, hi = 0;
    u64 dir = paging_new_directory();
    u64 entry = 0;
    int rc = dir ? elf_load(dir, zero_writer, size, &entry) : -1;
    if (rc == ELF_OK) elf_zero_range(&lo, &hi);
    if (dir) paging_free_directory(dir);
    ok("a program's second page, past its file, is zeros given on first touch",
       rc == ELF_OK && hi - lo == 0x1000);

    /* Started as the shell starts a program, and run before the shell goes
       on: its zero range is its own from its first instruction. */
    spawn_test_probe = spawn_run_first;
    int pid = user_spawn_elf("selftest-zero", zero_writer, size);
    spawn_test_probe = 0;
    int status = pid > 0 ? task_wait((u32)pid) : -100;
    ok("a program that runs before its starter goes on has its zero data", status == 7);
}

/* A program ended for want of memory says so. The zero writer above, with
   every frame refused once it is started: its first touch of its zero data
   cannot be backed, so it ends at that page, and the log has to say out of
   memory, not page fault. */
static bool contains(const char *hay, const char *needle);

static void oom_run_first(u32 pid) {
    spawn_test_probe = 0;
    pmm_test_fail_after(0);
    for (int i = 0; i < 400; i++) {
        task_t *x = task_by_pid(pid);
        if (!x || x->state == TASK_DEAD) break;
        sleep_ms(2);
    }
    pmm_test_fail_after(0xFFFFFFFFu);
}

static void test_oom_reported(void) {
    u32 size = zero_writer_make();
    spawn_test_probe = oom_run_first;
    int pid = user_spawn_elf("selftest-oom", zero_writer, size);
    spawn_test_probe = 0;
    pmm_test_fail_after(0xFFFFFFFFu);
    int status = pid > 0 ? task_wait((u32)pid) : -100;
    const char *log = bb_text();
    ok("a program that touches a page no frame can back is ended", status == 139);
    ok("and the log says it ran out of memory, not that it faulted",
       contains(log, "selftest-oom ended: out of memory at")
       && !contains(log, "selftest-oom ended: page fault"));
}

/* The lock's password, as Settings writes it: "SALT HEX", the hex of
   SHA-256 over the salt and the password. */
static void test_lock_password(void) {
    vfs_delete("/cfg/lock");
    ok("with no password set, the lock opens with return", wm_lock_matches(""));
    const char *salt = "0123abcd", *pass = "open sesame";
    u8 msg[64], d[SHA256_SIZE];
    int m = 0;
    for (const char *p = salt; *p; p++) msg[m++] = (u8)*p;
    for (const char *p = pass; *p; p++) msg[m++] = (u8)*p;
    sha256(msg, (u32)m, d);
    char line[100];
    int n = 0;
    for (const char *p = salt; *p; p++) line[n++] = *p;
    line[n++] = ' ';
    for (int i = 0; i < SHA256_SIZE; i++) {
        line[n++] = "0123456789abcdef"[d[i] >> 4];
        line[n++] = "0123456789abcdef"[d[i] & 15];
    }
    line[n++] = '\n';
    vfs_mkdir("/cfg");
    bool wrote = vfs_write("/cfg/lock", line, (u32)n);
    ok("with one set, the right password opens it", wrote && wm_lock_matches(pass));
    ok("and a wrong one, or none, does not", !wm_lock_matches("open") && !wm_lock_matches(""));
    vfs_write("/cfg/lock", "not a hash\n", 11);
    ok("a file that is not a salt and a hash opens to anything, so nobody is shut out", wm_lock_matches("x"));
    vfs_delete("/cfg/lock");
}

static void test_console_wait(void) {
    int pid = user_spawn_flat("selftest-reader", console_reader, sizeof(console_reader));
    ok("a program that reads the console can be started", pid > 0);
    if (pid <= 0) return;

    task_t *t = 0;
    for (int w = 0; w < 200; w++) {
        t = task_by_pid((u32)pid);
        if (!t || t->state == TASK_BLOCKED) break;
        task_sleep(10);
    }
    t = task_by_pid((u32)pid);
    ok("waiting for a key, it is blocked rather than running",
       t && t->state == TASK_BLOCKED);

    u32 slices = t ? t->slices : 0;
    task_sleep(200);
    t = task_by_pid((u32)pid);
    ok("and is hardly given the processor while it waits",
       t && t->slices - slices <= 2);

    keyboard_inject('\n');
    bool ended = false;
    for (int w = 0; w < 200 && !ended; w++) {
        if (!task_alive((u32)pid)) ended = true;
        else task_sleep(10);
    }
    ok("and the key ends the wait", ended);
    if (ended) task_wait((u32)pid);
}

/* A key reaching a task that waits for input, while this processor is idle:
   handed over on the way out of the keyboard's interrupt rather than at the
   next tick. The key is a real one as far as the kernel can tell -- the 8042
   is told to put a byte in its output buffer as though it had been typed
   ("write keyboard output buffer"), which raises the keyboard's interrupt --
   and it is queued with interrupts off just before this task goes to sleep,
   so it lands in the idle task. */
static volatile u64 key_woke_at;
static volatile int key_state;

static void key_waiter(void) {
    key_state = 1;
    input_wait(3000);
    key_woke_at = timer_ticks();
    key_state = 2;
    task_exit();
}

static void ps2_wait_writable(void) {
    for (u32 i = 0; i < 100000 && (inb(0x64) & 2); i++) { }
}

static void test_input_handover(void) {
    if (!ps2_present()) { kprintf("  SKIP  no 8042 to type with\n"); return; }
    bool prompt = false;
    for (int attempt = 0; attempt < 5 && !prompt; attempt++) {
        while (kbd_trygetchar() >= 0) { }
        key_state = 0;
        key_woke_at = 0;
        task_t *w = task_create("selftest-keys", key_waiter);
        if (!w) break;
        for (int i = 0; i < 100 && !(key_state == 1 && w->state == TASK_BLOCKED); i++)
            task_sleep(10);

        bool was = interrupts_enabled();
        cli();
        ps2_wait_writable();
        outb(0x64, 0xD2);
        ps2_wait_writable();
        outb(0x60, 0x1E);                     /* 'a' going down, scan set 1 */
        u64 t0 = timer_ticks();
        task_sleep(50);                       /* the idle task takes the key */
        if (was) sti();

        for (int i = 0; i < 100 && key_state != 2; i++) task_sleep(10);
        if (key_state == 2 && key_woke_at == t0) prompt = true;
    }
    while (kbd_trygetchar() >= 0) { }
    ok("a key reaches a task waiting for input before the next tick", prompt);
}

static void test_userspace(void) {
    /* The stub makes six putc calls and then exits, so the syscall counter
       moving is direct evidence that ring 3 code ran and crossed back in.
       Counting tasks would race: it can finish before the check. */
    u32 before = syscall_count();
    u32 free_before = pmm_free_frames();
    int pid = user_spawn_stub("selftest-ring3");
    ok("a ring 3 task can be created", pid > 0);
    if (pid <= 0) return;

    task_wait((u32)pid);
    ok("it reached exit on its own", !task_alive((u32)pid));
    ok("ring 3 code issued system calls", syscall_count() >= before + 7);
    /* Waited for rather than asserted outright.
     *
     * task_wait returns as soon as the task is dead, and the address space
     * is freed afterwards by the collector, which runs on a scheduler tick.
     * Those are not the same moment. Under software emulation a tick almost
     * always landed in between and this passed as a plain equality; with
     * hardware acceleration the check outruns the collector and it failed
     * about one run in three. The memory is reclaimed either way, so what
     * this should say is that it comes back, not that it comes back before
     * anything else has had a turn. */
    u32 reclaimed = 0;
    for (int i = 0; i < 50 && !reclaimed; i++) {
        if (pmm_free_frames() >= free_before) reclaimed = 1;
        else sleep_ms(10);
    }
    ok("its address space was reclaimed", reclaimed);
}


static void test_gfx(void) {
    const int W = 32, H = 24;
    u32 *px = (u32 *)kmalloc((u32)(W * H) * 4);
    if (!px) { ok("scratch surface", false); return; }

    surf_clear(px, W, H, 0x111111);
    ok("clear fills every pixel", px[0] == 0x111111 && px[W * H - 1] == 0x111111);

    surf_rect(px, W, H, 4, 4, 8, 8, 0x222222);
    ok("rect fills its interior", px[6 * W + 6] == 0x222222);
    ok("rect leaves the outside alone", px[2 * W + 2] == 0x111111);

    /* A rectangle hanging off the edge must clip rather than write past the
       end of the surface. */
    surf_rect(px, W, H, -4, -4, 8, 8, 0x333333);
    ok("rect clips at the top left", px[0] == 0x333333 && px[3 * W + 3] == 0x333333);
    surf_rect(px, W, H, W - 4, H - 4, 8, 8, 0x444444);
    ok("rect clips at the bottom right", px[(H - 1) * W + (W - 1)] == 0x444444);

    surf_clear(px, W, H, 0);
    surf_line(px, W, H, 2, 2, 20, 12, 1, 0x555555);
    ok("line marks its start", px[2 * W + 2] == 0x555555);
    ok("line marks its end", px[12 * W + 20] == 0x555555);

    surf_clear(px, W, H, 0);
    surf_disc(px, W, H, 16, 12, 4, 0x666666);
    ok("disc fills its centre", px[12 * W + 16] == 0x666666);
    ok("disc stays inside its radius", px[12 * W + 25] == 0);

    surf_clear(px, W, H, 0);
    surf_text(px, W, H, 1, 1, "A", 0x777777);
    bool inked = false;
    for (int i = 0; i < W * H; i++) if (px[i] == 0x777777) inked = true;
    ok("text puts ink on the surface", inked);

    char buf[32];
    kformat(buf, sizeof(buf), "%d/%s/%x", 42, "ok", 255);
    ok("kformat formats", strcmp(buf, "42/ok/ff") == 0);
    kformat(buf, sizeof(buf), "%-4s/%-3d", "x", 7);
    ok("kformat left aligns", strcmp(buf, "x   /7  ") == 0);
    kformat(buf, 6, "abcdefghij");
    ok("kformat respects the buffer size", strlen(buf) == 5);

    kfree(px);
}

/* Something in every pixel that is not the colour about to be drawn, so a
   mix over it shows up if it is wrong. */
static void pattern_back(void) {
    for (int y = 0; y < (int)fb_height(); y++) {
        u32 *row = fb_row(y);
        for (int x = 0; row && x < (int)fb_width(); x++)
            row[x] = RGB((x * 7) & 0xFF, (y * 5) & 0xFF, ((x ^ y) * 3) & 0xFF);
    }
}

static void test_frame_drawing(void) {
    if (!fb_active()) { kprintf("  SKIP  no framebuffer\n"); return; }
    u32 bytes = fb_width() * fb_height() * 4;
    u32 *want = (u32 *)kmalloc(bytes), *got = (u32 *)kmalloc(bytes);
    if (!want || !got) {
        ok("room for two frames to compare", false);
        kfree(want);
        kfree(got);
        return;
    }

    /* A window frame's hairline drawn as a ring is the same picture as the
       two whole rounded rectangles it replaces, over a busy background,
       for square and round corners, both alphas the desktop uses, and a
       frame hanging off the top left and the bottom of the screen. */
    {
        static const int radii[] = { 0, 1, 6, 12 };
        static const int alphas[] = { 235, 110 };
        const u32 surf = RGB(0xF4, 0xF4, 0xF7), edge = RGB(0x50, 0x60, 0xC8);
        int places[3][2] = { { 40, 30 }, { -20, -15 }, { 100, (int)fb_height() - 120 } };
        bool same = true;
        for (int p = 0; p < 3; p++)
            for (int ri = 0; ri < 4; ri++)
                for (int ai = 0; ai < 2; ai++) {
                    int x = places[p][0], y = places[p][1], w = 300, h = 200;
                    int r = radii[ri], a = alphas[ai];
                    pattern_back();
                    fb_round_rect_aa(x, y, w, h, r, surf, 255);
                    fb_round_rect_aa(x, y, w, h, r, edge, a);
                    fb_round_rect_aa(x + 1, y + 1, w - 2, h - 2, r > 0 ? r - 1 : 0, surf, 255);
                    fb_back_save(want);
                    pattern_back();
                    fb_round_rect_aa(x, y, w, h, r, surf, 255);
                    fb_round_ring_aa(x, y, w, h, r, edge, a, surf);
                    fb_back_save(got);
                    if (memcmp(want, got, bytes) != 0) same = false;
                }
        ok("a frame's hairline drawn as a ring is the same pixels as the passes it replaced",
           same);

        /* The solid runs every rounded rectangle is mostly made of, now
           written through the row rather than a pixel call at a time,
           against the answer worked out here a pixel at a time: square
           corners, so every row is a run, solid and mixed, cut off at the
           left and bottom of the screen. */
        const u32 over = RGB(0x20, 0xA0, 0x60);
        bool runs = true;
        for (int a = 0; a < 2; a++) {
            int alpha = a ? 140 : 255;
            int x = -30, y = (int)fb_height() - 50, w = 200, h = 80;
            pattern_back();
            fb_back_save(want);
            fb_round_rect_aa(x, y, w, h, 0, over, alpha);
            for (int py = 0; py < (int)fb_height() && runs; py++)
                for (int px = 0; px < (int)fb_width(); px++) {
                    u32 was = want[py * fb_width() + px];
                    bool in = px >= x && px < x + w && py >= y && py < y + h;
                    u32 expect = !in ? was : alpha >= 255 ? over : gfx_mix(was, over, alpha);
                    if (fb_get((u32)px, (u32)py) != expect) { runs = false; break; }
                }
        }
        ok("and a rectangle's solid runs are the pixels worked out one at a time", runs);
    }

    /* The wallpaper a frame starts from is the one drawn from nothing, and
       it follows the theme: a copy kept past a change of colour would be a
       desktop that ignored its settings. */
    {
        char cfg[96];
        int n = kformat(cfg, sizeof(cfg), "wallpaper %d\ndesktop 0x102030\n", WALLPAPER_BLOOM);
        vfs_write(THEME_FILE, cfg, (u32)n);
        theme_reload();
        wm_test_wallpaper(want, true);
        wm_test_wallpaper(got, false);                    /* draws it and keeps it */
        bool kept = wm_test_wallpaper(got, false);        /* and now starts from it */
        if (!kept) {
            kprintf("  SKIP  no room to keep a copy of the wallpaper\n");
        } else {
            ok("the wallpaper a frame starts from is the one drawn afresh",
               memcmp(want, got, bytes) == 0);

            /* The gradient, which is drawn from the desktop colour: the
               bloom above has colours of its own, and changing the desktop
               under it proved nothing -- a copy that ignored the colour
               passed. */
            n = kformat(cfg, sizeof(cfg), "wallpaper %d\ndesktop 0x102030\n", WALLPAPER_GRADIENT);
            vfs_write(THEME_FILE, cfg, (u32)n);
            theme_reload();
            wm_test_wallpaper(got, false);                /* kept, in the first colour */
            n = kformat(cfg, sizeof(cfg), "desktop 0x405060\n");
            vfs_write(THEME_FILE, cfg, (u32)n);
            theme_reload();
            wm_test_wallpaper(want, true);
            wm_test_wallpaper(got, false);
            ok("and when the desktop colour changes, it is the new one",
               memcmp(want, got, bytes) == 0);
        }
        vfs_delete(THEME_FILE);
        theme_init();
    }

    kfree(want);
    kfree(got);
}

/* A quarter of a megabyte through a pipe, a task at each end.
 *
 * Whole, first, since the ring now goes in and out in one or two copies
 * rather than a byte at a time with a division each. And without the writer
 * stopping more than a few times: every time it finds the pipe full it
 * stops and the reader has to be scheduled to empty it, and at four
 * kilobytes that was sixty four stops for this. */
static pipe_t *pt_pipe;
static volatile u32 pt_got, pt_sum;
static volatile int pt_done;

static void pipe_reader_task(void) {
    /* Odd sizes at both ends, so reads and writes land across the end of the
       ring and back to its start: sizes that divide the ring never take the
       second copy, so a check written with them could not see it broken. */
    static u8 buf[1500];
    for (;;) {
        int n = pipe_read(pt_pipe, buf, sizeof buf);
        if (n <= 0) break;
        for (int i = 0; i < n; i++) pt_sum = pt_sum * 31 + buf[i];
        pt_got += (u32)n;
    }
    pipe_close(pt_pipe, false);
    pt_done = 1;
    task_exit_with(0);
}

static u8 pipe_pattern(u32 k) { return (u8)(k * 13 + (k >> 7)); }

static void test_pipe_big(void) {
    /* Round the end of the ring and back, in one task. Two tasks cannot be
       relied on for it: on one processor the reader runs only once the pipe
       is full, empties all of it, and the writer starts again from the top,
       so every copy stays lined up with the end of the ring -- a check done
       that way passed with the wrap's second copy put in the wrong place.
       So: forty thousand in, thirty thousand out, forty thousand more in
       across the end, and fifty thousand out across it again. */
    {
        pipe_t *r = pipe_new();
        u8 *buf = (u8 *)kmalloc(50000);
        bool whole = r && buf;
        u32 at = 0, got_at = 0;
        for (int step = 0; whole && step < 4; step++) {
            u32 n = step == 0 || step == 2 ? 40000 : (step == 1 ? 30000 : 50000);
            if (step % 2 == 0) {
                for (u32 i = 0; i < n; i++) buf[i] = pipe_pattern(at + i);
                whole = pipe_write(r, buf, n) == (int)n;
                at += n;
            } else {
                whole = pipe_read(r, buf, n) == (int)n;
                for (u32 i = 0; whole && i < n; i++) whole = buf[i] == pipe_pattern(got_at + i);
                got_at += n;
            }
        }
        ok("bytes that go round the end of a pipe's ring come out in order", whole && got_at == 80000);
        if (r) { pipe_close(r, true); pipe_close(r, false); }
        kfree(buf);
    }

    u32 total = 256 * 1024, chunk = 10007;
    u8 *src = (u8 *)kmalloc(chunk);
    pt_pipe = pipe_new();
    if (!src || !pt_pipe) { kfree(src); kprintf("  SKIP  no memory for a pipe\n"); return; }
    pt_got = pt_sum = 0;
    pt_done = 0;
    task_t *t = task_create("pipereader", pipe_reader_task);
    if (!t) { kfree(src); pipe_close(pt_pipe, true); pipe_close(pt_pipe, false); return; }

    u32 want = 0, sent = 0, s0 = pipe_stalls();
    while (sent < total) {
        u32 n = total - sent < chunk ? total - sent : chunk;
        for (u32 i = 0; i < n; i++) {
            src[i] = (u8)((sent + i) * 7 + ((sent + i) >> 9));
            want = want * 31 + src[i];
        }
        if (pipe_write(pt_pipe, src, n) != (int)n) break;
        sent += n;
    }
    u32 stopped = pipe_stalls() - s0;
    pipe_close(pt_pipe, true);
    for (int i = 0; i < 500 && !pt_done; i++) sleep_ms(10);
    ok("a quarter of a megabyte goes through a pipe whole",
       sent == total && pt_done && pt_got == total && pt_sum == want);
    ok("and the writer stops for room only a few times, not sixty four", stopped <= 16);
    task_wait(t->pid);
    kfree(src);
}

static window_t *winwait_win;
static volatile int winwait_state;      /* 1 asleep, 2 woken, 3 timed out */

static void winwait_task(void) {
    winwait_state = 1;
    winwait_state = wait_on(winwait_win, 3000) ? 2 : 3;
    task_exit_with(0);
}

static void test_wm(void) {
    if (!fb_active()) { kprintf("  SKIP  no framebuffer\n"); return; }

    window_t *a = wm_create("a", 10, 10, 120, 80);
    window_t *b = wm_create("b", 40, 40, 120, 80);
    ok("windows can be created", a && b);
    if (!a || !b) return;

    /* WM_TOP, not WM_TITLE_H: the title bar sits below the top border
       rather than replacing it, so the frame is a border all the way round
       with a bar inside it. Written as WM_TITLE_H this was short by a
       border and stayed right only while the border was one pixel. */
    ok("outer size allows for the chrome",
       wm_outer_w(a) == 120 + WM_BORDER * 2 &&
       wm_outer_h(a) == 80 + WM_TOP + WM_BORDER);

    /* --- the event queue --------------------------------------------------
     *
     * Built on a window nobody is looking at, so what goes in is the only
     * thing that comes out. */
    {
        wm_event_t ev, out;
        int got;

        /* Two moves in a row are one move, at the newer position. */
        ev = (wm_event_t){ WM_EV_MOUSE, 10, 10, 0, 0 };
        wm_push_event(b, &ev);
        ev.x = 20; ev.y = 21;
        wm_push_event(b, &ev);
        got = 0;
        while (wm_pop_event(b, &out)) got++;
        ok("a move that only moved replaces the last one",
           got == 1 && out.x == 20 && out.y == 21);

        /* A press is not a move and is never folded into one. */
        ev = (wm_event_t){ WM_EV_MOUSE, 30, 30, 0, 0 };
        wm_push_event(b, &ev);
        ev.buttons = 0x81;
        wm_push_event(b, &ev);
        ev.buttons = 0x81;
        wm_push_event(b, &ev);
        got = 0;
        while (wm_pop_event(b, &out)) got++;
        ok("a press stays a separate event, and so does a second one",
           got == 3);

        /* And the thing this was written for: a backlog of moves must not
           be able to push a press off the end. Twice the queue's worth,
           which is fewer than one walk across the screen produces. */
        for (int i = 0; i < WM_EVENT_QUEUE * 2; i++) {
            ev = (wm_event_t){ WM_EV_MOUSE, i, i, 0, 0 };
            wm_push_event(b, &ev);
        }
        ev = (wm_event_t){ WM_EV_MOUSE, 99, 99, 0x81, 0 };
        wm_push_event(b, &ev);

        bool pressed = false;
        while (wm_pop_event(b, &out))
            if (out.buttons & 0x80) pressed = true;
        ok("a press survives a backlog of moves", pressed);

        /* And the other half of a click. The release carries no buttons and
           neither does the move after it, so folding one into the other on
           the strength of that alone puts the release wherever the pointer
           went next, and a button let go somewhere else was not clicked. */
        ev = (wm_event_t){ WM_EV_MOUSE, 50, 50, 0x81, 0 };
        wm_push_event(b, &ev);
        ev = (wm_event_t){ WM_EV_MOUSE, 51, 51, 0x01, 0 };
        wm_push_event(b, &ev);
        ev = (wm_event_t){ WM_EV_MOUSE, 52, 52, 0, 0 };
        wm_push_event(b, &ev);
        ev = (wm_event_t){ WM_EV_MOUSE, 900, 900, 0, 0 };
        wm_push_event(b, &ev);

        int released_at = -1;
        bool down_first = false;
        while (wm_pop_event(b, &out)) {
            if (out.buttons & 1) down_first = true;
            else if (down_first && released_at < 0) released_at = out.x;
        }
        ok("the release stays where the button was let go",
           down_first && released_at == 52);
    }

    /* A program in win_wait sleeps on its window record until an event is
       pushed for the window. A task put to sleep the same way has to be woken
       by the push, not by its three seconds running out: without the wake the
       programs still worked, a timeout late for every key. */
    {
        winwait_win = b;
        winwait_state = 0;
        task_t *t = task_create("winwait", winwait_task);
        for (int i = 0; i < 100 && winwait_state == 0; i++) sleep_ms(10);
        wm_event_t ev = { WM_EV_KEY, 0, 0, 0, 'k' };
        wm_push_event(b, &ev);
        for (int i = 0; i < 150 && winwait_state < 2; i++) sleep_ms(10);
        ok("a program asleep on its window is woken by the event, not the clock",
           t && winwait_state == 2);
        wm_event_t out;
        while (wm_pop_event(b, &out)) { }
        if (t) task_wait(t->pid);
    }

    /* Closing must also drop the manager's reference, or the next composite
       walks freed memory. */
    wm_close(a);
    wm_close(b);
    ok("windows can be closed", true);
}

/* What reached a kernel window's key handler, for the checks below. */
static int keys_seen[8], nkeys_seen;
static void record_key(window_t *w, char c) {
    (void)w;
    if (nkeys_seen < 8) keys_seen[nkeys_seen++] = (u8)c;
}

/* After a scene drawn only inside x0..x1, y0..y1: 1 if a pixel inside is not
   the whole frame's, 2 if a pixel outside is not the pattern it was left as. */
static int partial_differs(const u32 *want, const u32 *pat, int x0, int y0, int x1, int y1) {
    int W = (int)fb_width(), H = (int)fb_height(), bad = 0;
    for (int y = 0; y < H; y++) {
        const u32 *row = fb_row(y), *w = want + y * W, *p = pat + y * W;
        if (y < y0 || y >= y1) {
            if (memcmp(row, p, (u32)W * 4)) bad |= 2;
            continue;
        }
        if (x0 > 0 && memcmp(row, p, (u32)x0 * 4)) bad |= 2;
        if (x1 > x0 && memcmp(row + x0, w + x0, (u32)(x1 - x0) * 4)) bad |= 1;
        if (x1 < W && memcmp(row + x1, p + x1, (u32)(W - x1) * 4)) bad |= 2;
    }
    return bad;
}

/* One scene drawn whole, then only inside each of the rectangles over a
   pattern, as partial_differs reckons it. Tried again if the scene itself
   changed while it was being compared: the dock's clock turning a minute over
   is the one thing that can. `fresh` drops the kept wallpaper before each
   rectangle, so it is painted through the clip rather than copied. */
static int partial_pass(u32 *want, const u32 *pat, int rects[][4], int n, bool fresh) {
    int W = (int)fb_width(), H = (int)fb_height();
    int got = 0;
    for (int attempt = 0; attempt < 3; attempt++) {
        wm_test_draw_scene(0, 0, 0, 0, false);
        fb_back_save(want);
        got = 0;
        for (int i = 0; i < n; i++) {
            int x0 = rects[i][0], y0 = rects[i][1];
            int x1 = x0 + rects[i][2], y1 = y0 + rects[i][3];
            pattern_back();
            if (fresh) wm_test_forget_wallpaper();
            wm_test_draw_scene(rects[i][0], rects[i][1], rects[i][2], rects[i][3], true);
            if (x0 < 0) x0 = 0;
            if (y0 < 0) y0 = 0;
            if (x1 > W) x1 = W;
            if (y1 > H) y1 = H;
            got |= partial_differs(want, pat, x0, y0, x1, y1);
        }
        wm_test_draw_scene(0, 0, 0, 0, false);
        bool still = true;
        for (int y = 0; y < H && still; y++)
            still = memcmp(fb_row(y), want + y * W, (u32)W * 4) == 0;
        if (still) break;
    }
    return got;
}

/* A frame that draws only what changed, against one that draws everything.
 *
 * The desktop is drawn whole once. Then, for each rectangle, a pattern goes
 * over every pixel and only that rectangle of the same scene is drawn: inside
 * it every pixel must be the whole frame's, and outside it the pattern must be
 * untouched. The rectangles are every tile of a grid across the screen, so
 * every pixel of the scene is drawn through a clip, and then the awkward
 * ones: wholly inside a window's contents (where the frame starts from that
 * window), inside one window's contents but under another's frame and
 * shadow, on nothing but a shadow (a window's or the dock's, which is where
 * a box drawn too tight around them would leave them out), across the icons
 * and the dock, off each edge, and one pixel. All of it twice: once with the
 * wallpaper coming from its kept copy and once painted afresh, which are
 * two different ways into a clip. */
static void test_partial_frames(void) {
    if (!fb_active()) { kprintf("  SKIP  no framebuffer\n"); return; }
    int W = (int)fb_width(), H = (int)fb_height();

    int d[4];
    ok("damage off the top and the left is kept to the screen",
       wm_test_damage(-10, -20, 50, 60, d) && d[0] == 0 && d[1] == 0 && d[2] == 40 && d[3] == 40);
    ok("and off the right and the bottom",
       wm_test_damage(W - 10, H - 10, 50, 50, d) && d[0] == W - 10 && d[1] == H - 10
       && d[2] == W && d[3] == H);
    ok("and damage wholly off the screen is none", !wm_test_damage(-60, 10, 40, 10, d));
    ok("a whole frame asked for while one is drawn is still asked for after it",
       wm_test_asked_mid_frame(1));
    ok("and so is a rectangle", wm_test_asked_mid_frame(2));

    /* The calendar's note for today, as the desktop says it. */
    const char *cal = "2026-11-19\tthe day before\n2026-11-20\tthe dentist at ten\r\n2026-11-21 no tab here\n"
                      "2026-11-22\tlast, with no newline";
    char day[112];
    ok("the desktop finds today's note in the calendar's file",
       wm_test_day_note(cal, 2026, 11, 20, day, sizeof(day)) && !strcmp(day, "today: the dentist at ten"));
    ok("and the last line's, with nothing after it",
       wm_test_day_note(cal, 2026, 11, 22, day, sizeof(day)) && !strcmp(day, "today: last, with no newline"));
    ok("and none for a day with no note", !wm_test_day_note(cal, 2026, 11, 23, day, sizeof(day)));
    ok("nor for a line with no tab after its date", !wm_test_day_note(cal, 2026, 11, 21, day, sizeof(day)));

    /* The alarms, as the desktop finds them for a minute. */
    const char *al = "07:30 wake up\r\n12:05\n7:45 no leading nought\n23:59 last thing";
    ok("the alarm for its minute is found",
       wm_test_alarm(al, 7, 30, day, sizeof(day)) && !strcmp(day, "alarm: wake up"));
    ok("and one with no words says it is time",
       wm_test_alarm(al, 12, 5, day, sizeof(day)) && !strcmp(day, "alarm: it is time"));
    ok("and the last line's", wm_test_alarm(al, 23, 59, day, sizeof(day)) && !strcmp(day, "alarm: last thing"));
    ok("none for another minute, nor for a time not written HH:MM",
       !wm_test_alarm(al, 7, 31, day, sizeof(day)) && !wm_test_alarm(al, 7, 45, day, sizeof(day)));

    /* A day's note with times in it rings at them, part by part. */
    const char *times = "2026-11-20\tlunch; 09:00 standup ; 14:30 the dentist; call at 16:00\n"
                        "2026-11-21\t09:00 another day\n";
    ok("a part of today's note that begins with a time is due at it",
       wm_test_calendar_due(times, 2026, 11, 20, 9, 0, day, sizeof(day)) && !strcmp(day, "calendar: 09:00 standup"));
    ok("and the next part at its own time",
       wm_test_calendar_due(times, 2026, 11, 20, 14, 30, day, sizeof(day))
       && !strcmp(day, "calendar: 14:30 the dentist"));
    ok("a time inside a part is words, not an appointment",
       !wm_test_calendar_due(times, 2026, 11, 20, 16, 0, day, sizeof(day)));
    ok("and another day's time is not today's",
       !wm_test_calendar_due(times, 2026, 11, 22, 9, 0, day, sizeof(day))
       && wm_test_calendar_due(times, 2026, 11, 21, 9, 0, day, sizeof(day)));

    /* Drawn whole before the two copies below are taken, so the wallpaper
       is kept while there is still room for it. */
    window_t *a = wm_create("under", 150, 120, 300, 200);
    window_t *b = wm_create("over, and in front", 330, 220, 360, 240);
    wm_test_draw_scene(0, 0, 0, 0, false);
    bool kept = wm_test_forget_wallpaper();
    wm_test_draw_scene(0, 0, 0, 0, false);
    u32 bytes = (u32)W * (u32)H * 4;
    u32 *want = (u32 *)kmalloc(bytes), *pat = (u32 *)kmalloc(bytes);
    if (!want || !pat || !a || !b) {
        ok("room for a scene and two frames to compare", false);
        kfree(want); kfree(pat);
        if (a) wm_close(a);
        if (b) wm_close(b);
        return;
    }
    /* Contents that are nothing like the desktop, so a surface drawn in the
       wrong place or not at all cannot pass for right. */
    for (int i = 0; i < a->cw * a->ch; i++) a->canvas[i] = RGB(i & 0xFF, (i >> 3) & 0xFF, 0x40);
    for (int i = 0; i < b->cw * b->ch; i++) b->canvas[i] = RGB(0x30, i & 0xFF, (i >> 5) & 0xFF);

    pattern_back();
    fb_back_save(pat);

    int ax = a->x + WM_BORDER, ay = a->y + WM_TOP;
    int bx = b->x + WM_BORDER, by = b->y + WM_TOP;
    int rects[128][4], n = 0;
    for (int ty = 0; ty < 8; ty++)
        for (int tx = 0; tx < 8; tx++) {
            rects[n][0] = tx * W / 8; rects[n][1] = ty * H / 8;
            rects[n][2] = (tx + 1) * W / 8 - rects[n][0];
            rects[n][3] = (ty + 1) * H / 8 - rects[n][1];
            n++;
        }
    int dock[4];
    wm_test_dock(dock);
    int bw = wm_outer_w(b), bh = wm_outer_h(b);
    int odd[][4] = {
        { b->x - 7, b->y + 50, 7, 30 },          /* the front window's shadow, left */
        { b->x + bw, b->y + 50, 7, 30 },         /* and right */
        { b->x + 40, b->y + bh, 60, 9 },         /* and below, where it sits two low */
        { a->x - 7, a->y + 40, 7, 30 },          /* the back window's */
        { dock[0] + 10, dock[1] - 8, dock[2] - 20, 8 },   /* the dock's, above it */
        { bx + 20, by + 30, 200, 20 },           /* inside the front window's contents */
        { ax + 10, ay + 10, 100, 40 },           /* inside the back one's, clear of the front */
        { b->x - 12, ay + 60, 30, 40 },          /* the back one's contents, the front one's edge and shadow */
        { 0, 0, 140, H },                        /* down the icons */
        { 0, H - 80, W, 80 },                    /* along the dock */
        { -20, -20, 60, 60 },                    /* off the top left */
        { W - 30, H - 30, 80, 80 },              /* off the bottom right */
        { b->x + 3, b->y + 3, 1, 1 },            /* one pixel of a frame */
    };
    for (u32 i = 0; i < sizeof(odd) / sizeof(odd[0]); i++, n++)
        for (int k = 0; k < 4; k++) rects[n][k] = odd[i][k];
    /* And the front window's title bar a row at a time, so that some row is
       the last or the first of a letter: a glyph left out a row too soon at
       the edge of a clip shows there and nowhere else. */
    for (int y = b->y; y < b->y + WM_TOP && n < 128; y++, n++) {
        rects[n][0] = b->x; rects[n][1] = y; rects[n][2] = bw; rects[n][3] = 1;
    }

    int bad = partial_pass(want, pat, rects, n, false)
            | partial_pass(want, pat, rects, n, true);   /* painted afresh, through the clip */
    ok("the wallpaper is kept, so frames from its copy are compared too", kept);
    ok("a frame drawn only inside a rectangle is the whole frame's pixels there",
       !(bad & 1));
    ok("and leaves every pixel outside it as it was", !(bad & 2));

    /* And under each wallpaper that moves. Every frame under one used to be
       the whole desktop, because a rectangle of it painted at another moment
       would not meet the rest; a frame paints it at the moment of the last
       whole one now (wall_now), which is the same for all of these. */
    int moving = 0;
    for (int wp = 0; wp < WALLPAPER_COUNT; wp++) {
        if (!wallpaper_moves((wallpaper_t)wp)) continue;
        char cfg[40];
        int len = kformat(cfg, sizeof(cfg), "wallpaper %d\n", wp);
        vfs_write(THEME_FILE, cfg, (u32)len);
        theme_reload();
        moving |= partial_pass(want, pat, rects, n, false);
    }
    vfs_delete(THEME_FILE);
    theme_init();
    ok("and so is one under every wallpaper that moves", moving == 0);

    wm_close(b);
    wm_close(a);
    kfree(want);
    kfree(pat);
}

static void test_wm_keys(void) {
    if (!fb_active()) { kprintf("  SKIP  no framebuffer\n"); return; }

    /* The dock's buttons answer where they are drawn. The hit test measured
       the front window's title in bold and the drawing in the regular
       weight; the two faces happen to have the same advances today, so it
       was right by luck, and one width is now asked of one function. The
       widths here are worked out apart from it. */
    {
        window_t *a = wm_create("a", 10, 10, 120, 80);
        window_t *b = wm_create("WWWWWWWWWW", 60, 60, 120, 80);
        if (a && b) {
            int wa = face_width("a", FACE_BODY) + 22;
            int wb = face_width("WWWWWWWWWW", FACE_BODY) + 22;
            int bx = wm_test_chips_x() + wa + 6;
            ok("a dock button answers across the width it is drawn",
               wm_test_chip_at(bx) == 1 && wm_test_chip_at(bx + wb - 1) == 1);
            ok("and not past it", wm_test_chip_at(bx + wb + 1) != 1);
        }
        wm_close(a);
        wm_close(b);
    }

    {
        window_t *wins[WM_MAX_WINDOWS];
        int count = 0;
        for (; count < WM_MAX_WINDOWS; count++) {
            wins[count] = wm_create("a long document title to shorten", 48, 64, 100, 80);
            if (!wins[count]) break;
        }
        ok("the dock can represent every window", count == WM_MAX_WINDOWS);
        ok("narrow docks page through every app without collisions",
           wm_test_dock_pages(56) && wm_test_dock_pages(93) && wm_test_dock_pages(155));
        ok("compact and wide buttons all fit before the tray",
           wm_test_dock_pages(250) && wm_test_dock_pages(502) && wm_test_dock_pages(1460));
        bool hit = true;
        for (int i = 0; i < count; i++) {
            bool found = false;
            for (int x = wm_test_chips_x(); x < (int)fb_width(); x++)
                if (wm_test_chip_at(x) == i) { found = true; break; }
            if (!found) hit = false;
        }
        ok("every compact button answers the pointer", hit);
        while (count) wm_close(wins[--count]);
    }

    /* The chords act on the window being used. Putting the front window
       away leaves it on top of the stack, and alt+m went on minimising it
       rather than the window that was now in front. */
    {
        window_t *a = wm_create("under", 10, 10, 120, 80);
        window_t *b = wm_create("over", 60, 60, 120, 80);
        if (a && b) {
            wm_test_key(KEY_MOD_ALT | 'm');
            ok("alt+m puts away the window in front", b->minimized && !a->minimized);
            wm_test_key(KEY_MOD_ALT | 'm');
            ok("and a second puts away the one being used now", a->minimized);
        }
        wm_close(a);
        wm_close(b);
    }

    /* alt+tab walks the stack while alt is held. It raised the window
       behind the front one, so a second tab raised the first again and a
       third window could never be reached. */
    {
        window_t *a = wm_create("one", 10, 10, 120, 80);
        window_t *b = wm_create("two", 30, 30, 120, 80);
        window_t *c = wm_create("three", 50, 50, 120, 80);
        if (a && b && c) {
            keyboard_set_mods(true, false, false);
            wm_test_key(KEY_MOD_ALT | '\t');
            wm_test_poll();
            wm_test_key(KEY_MOD_ALT | '\t');
            wm_test_poll();
            ok("two tabs with alt held reach the third window", wm_test_nth(0) == a);
            keyboard_set_mods(false, false, false);
            wm_test_poll();
            ok("letting go leaves it in front, the one that was in front behind it",
               wm_test_nth(0) == a && wm_test_nth(1) == c && wm_test_nth(2) == b);
            wm_test_key(KEY_MOD_ALT | '\t');
            wm_test_poll();
            ok("and one tab on its own swaps the front two",
               wm_test_nth(0) == c && wm_test_nth(1) == a);
            wm_test_key(KEY_MOD_ALT | KEY_MOD_SHIFT | '\t');
            wm_test_poll();
            ok("reverse switching reaches the bottom of the stack", wm_test_nth(0) == b);
            wm_test_key(KEY_MOD_ALT | 'm');
            wm_test_key(KEY_MOD_ALT | 'd');
            ok("show desktop hides every visible window", a->minimized && b->minimized && c->minimized);
            wm_test_key(KEY_MOD_ALT | 'd');
            ok("restore keeps the prior order and leaves a manual minimize alone",
               !a->minimized && b->minimized && !c->minimized &&
               wm_test_nth(0) == b && wm_test_nth(1) == c && wm_test_nth(2) == a);
            wm_test_key(KEY_MOD_ALT | 'd');
            wm_close(c);
            c = 0;
            wm_test_key(KEY_MOD_ALT | 'd');
            ok("restore ignores a window closed while hidden", !a->minimized && b->minimized);
            wm_close(b);
            b = 0;
            wm_test_key(KEY_MOD_ALT | 'm');
            wm_test_key(KEY_MOD_ALT | '\t');
            wm_test_poll();
            ok("Alt+Tab restores the only minimized window", !a->minimized);
        }
        keyboard_set_mods(false, false, false);
        wm_close(a);
        wm_close(b);
        wm_close(c);
    }

    /* Escape. It never reached a program, so Escape in a field did nothing
       but end the session; now a program that says it has a use for it
       gets it, whatever the desktop has open is put away first, and
       alt+Escape always leaves. */
    {
        window_t *w = wm_create("wants", 20, 20, 120, 80);
        if (w) {
            w->on_key = record_key;
            nkeys_seen = 0;
            ok("escape leaves when nothing wants it", !wm_test_key(27));
            w->wants_escape = true;
            ok("to a window with a use for it, escape stays", wm_test_key(27));
            ok("and arrives there as a key", nkeys_seen == 1 && keys_seen[0] == 27);
            ok("alt+escape leaves all the same", !wm_test_key(KEY_MOD_ALT | 27));
            wm_test_key(6);                                  /* ctrl+f */
            bool opened = wm_test_find_open();
            nkeys_seen = 0;
            ok("with the find bar up, escape puts it away and goes no further",
               opened && wm_test_key(27) && !wm_test_find_open() && nkeys_seen == 0);
        }
        wm_close(w);
    }

    /* A window that opened smaller than a window may be resized to can be
       restored after a maximise: its restore was refused, and it stayed
       maximised for good. */
    {
        window_t *small = wm_create("small", 30, 30, 100, 50);
        if (small) {
            small->resizable = true;
            bool up = wm_test_maximize(small);
            bool down = !wm_test_maximize(small);
            ok("a window smaller than the least resize maximises and comes back",
               up && down && small->cw >= 100 && small->cw < 400 && small->ch < 300);
        }
        wm_close(small);
    }

    {
        window_t *w = wm_create("tile", 32, 38, 300, 180);
        if (w) {
            w->resizable = true;
            int fw = (int)fb_width(), fh = wm_work_height();
            wm_test_key(KEY_MOD_ALT | '1');
            ok("the first quarter leaves its neighbours clear",
               w->x == 0 && w->y == 0 && wm_outer_w(w) == fw/2 && wm_outer_h(w) == fh/2);
            wm_test_key(KEY_MOD_ALT | '4');
            ok("the last quarter reaches the right and bottom edges exactly",
               w->x == fw/2 && w->y == fh/2 && w->x + wm_outer_w(w) == fw && w->y + wm_outer_h(w) == fh);
            wm_test_key(KEY_MOD_ALT | KEY_LEFT);
            wm_test_key(KEY_MOD_ALT | KEY_UP);
            wm_test_key(KEY_MOD_ALT | '3');
            wm_test_key(KEY_MOD_ALT | KEY_DOWN);
            ok("restoring after repeated tiles and maximise returns to the first rectangle",
               w->snap_zone == SNAP_NONE && !w->minimized && w->x == 32 && w->y == 38 &&
               w->cw == 300 && w->ch == 180);
            wm_test_key(KEY_MOD_ALT | KEY_DOWN);
            ok("Alt+Down still minimises a free window", w->minimized);
        } else ok("create a window for quarter placement", false);
        wm_close(w);
    }

    /* Find walks every match once, front to back as the windows stood when
       the word was typed. Going to a match raises its window, and the next
       return was numbered from the new front: it skipped the rest of that
       window's matches and went back to the first window's. */
    {
        window_t *back = wm_create("back", 40, 40, 160, 100);
        window_t *front = wm_create("front", 60, 60, 160, 100);
        if (back && front) {
            wm_set_text(back, "ab ab ab", 8);
            wm_set_text(front, "ab ab", 5);
            wm_test_key(6);                                  /* ctrl+f */
            wm_test_key('a');
            wm_test_key('b');
            window_t *want[6] = { front, front, back, back, back, front };
            int want_at[6] = { 0, 1, 0, 1, 2, 0 };
            bool walked = true;
            for (int i = 0; i < 6; i++) {
                if (i) wm_test_key('\n');
                int local = -1;
                window_t *at = wm_test_find_last(&local);
                if (at != want[i] || local != want_at[i]) walked = false;
            }
            ok("return walks every match once, in the order the windows stood", walked);
            wm_test_key(27);
        }
        wm_close(front);
        wm_close(back);
    }
}

static void winsrv_checks(void);

/* In an address space of its own, loaded for the length of the checks.
 *
 * These used to map the surface into whatever directory was live, which for
 * the self test task is the kernel's -- and the kernel's top level table is
 * copied into every address space made afterwards, so the user half it grew
 * here was then shared by all of them. Interrupts stay off while the scratch
 * space is loaded, because a switch back to this task would load the
 * kernel's again under the writes below. */
/* A commit copies only what differs from what the desktop is showing, and
   says where that was: tried on two buffers of its own, for nothing changed,
   one pixel, the two far corners, and a change outside the rectangle asked
   about, which has to be left where it is. */
static void test_commit_diff(void) {
    enum { CW = 40, CH = 30 };
    u32 *shown = (u32 *)kmalloc(CW * CH * 4), *drawn = (u32 *)kmalloc(CW * CH * 4);
    if (!shown || !drawn) {
        ok("room for two small surfaces", false);
        kfree(shown); kfree(drawn);
        return;
    }
    int box[4];
    for (int i = 0; i < CW * CH; i++) shown[i] = drawn[i] = RGB(i & 0xFF, 0x20, 0x40);

    ok("a commit that changed nothing copies nothing",
       !winsrv_test_diff(shown, drawn, CW, 0, 0, CW, CH, box));

    drawn[7 * CW + 5] = RGB(0xFF, 0, 0);
    bool one = winsrv_test_diff(shown, drawn, CW, 0, 0, CW, CH, box);
    ok("one pixel changed is a box one pixel big, where it was",
       one && box[0] == 5 && box[1] == 7 && box[2] == 6 && box[3] == 8);
    ok("and it is copied", shown[7 * CW + 5] == RGB(0xFF, 0, 0));

    drawn[0] = RGB(1, 2, 3);
    drawn[CW * CH - 1] = RGB(4, 5, 6);
    bool corners = winsrv_test_diff(shown, drawn, CW, 0, 0, CW, CH, box);
    ok("the two far corners are the whole of it",
       corners && box[0] == 0 && box[1] == 0 && box[2] == CW && box[3] == CH
       && memcmp(shown, drawn, CW * CH * 4) == 0);

    drawn[2 * CW + 2] = RGB(9, 9, 9);            /* outside what is asked about */
    drawn[20 * CW + 30] = RGB(8, 8, 8);          /* inside it */
    bool part = winsrv_test_diff(shown, drawn, CW, 10, 10, CW, CH, box);
    ok("a rectangle's commit copies what changed inside it",
       part && box[0] == 30 && box[1] == 20 && box[2] == 31 && box[3] == 21
       && shown[20 * CW + 30] == RGB(8, 8, 8));
    ok("and leaves what changed outside it", shown[2 * CW + 2] != RGB(9, 9, 9));

    kfree(shown);
    kfree(drawn);
}

static void test_winsrv(void) {
    test_commit_diff();
    u64 space = paging_new_directory();
    if (!space) { ok("a scratch address space for the window server", false); return; }
    bool were_on = interrupts_enabled();
    cli();
    paging_switch(space);
    winsrv_checks();
    paging_switch(paging_kernel_directory());
    if (were_on) sti();
    paging_free_directory(space);
}

static void winsrv_checks(void) {
    const u32 PID = 4242, OTHER = 4243;

    int h = winsrv_create(PID, "selftest", 64, 48);
    ok("a window can be created for a program", h >= 0);
    if (h < 0) return;

    ok("its size comes back", winsrv_size(PID, h) == ((64 << 16) | 48));
    ok("another program cannot see the handle", winsrv_size(OTHER, h) == -1);

    u64 ua = winsrv_surface(PID, h, paging_current_directory());
    ok("the surface maps into the caller", ua == WINSRV_SURFACE_BASE);

    /* Writing through the address the program was given must land in the
       pixels the window manager composites from. Those pages are identity
       mapped for the kernel, so the physical address is readable here. */
    if (ua) {
        *(volatile u32 *)ua = 0xDEADBEEF;
        u64 phys = virt_to_phys(ua);
        ok("it aliases the window pixels", phys && *(volatile u32 *)phys == 0xDEADBEEF);

        /* What the program draws into is not what the desktop reads.
           That is the whole of the double buffering: these two checks used
           to assert the opposite, because there was one surface and the
           window pointed straight at it. */
        window_t *win = winsrv_window(PID, h);
        ok("and it is not the surface the desktop reads",
           win && phys != (u64)win->canvas);
        ok("which does not have it yet", win && win->canvas[0] != 0xDEADBEEF);

        /* The last pixel must be inside the mapping too. Written before the
           commit, so one commit carries both. */
        u64 last = ua + (64ull * 48ull - 1) * 4;
        *(volatile u32 *)last = 0xFEEDFACE;

        winsrv_commit(PID, h);
        ok("committing hands the whole frame over",
           win && win->canvas[0] == 0xDEADBEEF);
        ok("including its last pixel, so the whole surface is mapped",
           win && win->canvas[64 * 48 - 1] == 0xFEEDFACE);

        /* And a frame that has not been committed since does not appear.
           Without this the two above pass against a server that copies on
           every access rather than on commit, which is the same picture
           and not the same guarantee. */
        *(volatile u32 *)ua = 0xC0FFEE;
        ok("and what is drawn after it does not, until the next one",
           win && win->canvas[0] == 0xDEADBEEF);

        ok("asking again returns the same address",
           winsrv_surface(PID, h, paging_current_directory()) == ua);
    }

    ok("a foreign program cannot map it", winsrv_surface(OTHER, h, paging_current_directory()) == 0);
    ok("commit is accepted", winsrv_commit(PID, h));
    ok("a foreign commit is not", !winsrv_commit(OTHER, h));

    /* SYS_WIN_ESCAPE's half in here: the owner can say its window wants
       Escape, and nobody else can say it for them. */
    {
        window_t *win = winsrv_window(PID, h);
        ok("a window does not want escape until its program says so",
           win && !win->wants_escape && !winsrv_want_escape(OTHER, h) && !win->wants_escape);
        ok("and its program can say so",
           winsrv_want_escape(PID, h) && win && win->wants_escape);
    }

    {
        window_t *win = winsrv_window(PID, h);
        ok("only the owner can request passive pointer events",
           win && !win->wants_hover && !winsrv_want_hover(OTHER, h) &&
           !win->wants_hover && winsrv_want_hover(PID, h) && win->wants_hover);
        if (win && fb_active()) {
            wm_raise(win);
            int x = win->x + WM_BORDER + 15, y = win->y + WM_TOP + 16;
            wm_event_t ev;
            while (wm_pop_event(win, &ev)) {}
            wm_test_pointer(x, y, 0);
            wm_test_pointer(x+1, y, 0);
            ok("hover coalesces in content coordinates",
               wm_pop_event(win, &ev) && ev.type == WM_EV_HOVER &&
               ev.x == 16 && ev.y == 16 && !wm_has_event(win));
            wm_test_pointer(x+1, y, 0);
            ok("stationary hover does not wake a client", !wm_has_event(win));
            window_t *other = wm_create("cover", 10, 10, 80, 60);
            if (other) {
                wm_raise(other);
                wm_test_pointer(x+1, y, 0);
                wm_test_pointer(x+3, y, 0);
                ok("loss of focus yields one leave without outside coordinates",
                   wm_pop_event(win, &ev) && ev.type == WM_EV_HOVER &&
                   ev.x == -1 && ev.y == -1 && !wm_has_event(win));
                wm_close(other);
                wm_test_pointer(x+3, y, 0);
                ok("a window uncovered under the cursor sees the pointer again",
                   wm_pop_event(win, &ev) && ev.type == WM_EV_HOVER && ev.x == 18);
            }
        }
    }

    /* Closing goes through wm_close, which must not release a surface the
       server carved out of a larger allocation: that pointer is not one
       kmalloc returned, and the server frees the real one itself. A heap
       that still balances afterwards is the evidence. */
    u32 heap_before_close = heap_used();
    ok("the window closes", winsrv_close(PID, h));
    ok("the handle is dead afterwards", winsrv_surface(PID, h, paging_current_directory()) == 0);
    ok("closing it gave the heap back rather than corrupting it",
       heap_used() < heap_before_close);

    /* Everything a task owned goes away with it. */
    int a = winsrv_create(PID, "one", 40, 40);
    int b = winsrv_create(PID, "two", 40, 40);
    ok("a program can hold more than one window", a >= 0 && b >= 0 && a != b);
    winsrv_release(PID);
    ok("its windows go when the program does", winsrv_size(PID, a) == -1 && winsrv_size(PID, b) == -1);
}

/* --- what the pointer holds, and a window's pixels across fork and exit ---
 *
 * Four faults in how windows are owned. None shows while everything goes in
 * the expected order, which is why the checks force the unexpected one. */
static void test_window_lifetimes(void) {
    const u32 PID = 4244;

    /* A window closed while it is being resized by its corner. */
    window_t *a = wm_create("held", 40, 40, 200, 120);
    ok("a window for the pointer to hold", a != 0);
    if (a) {
        if (fb_active()) {
            a->resizable = true;
            wm_raise(a);
            for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                if (!dx && !dy) continue;
                int x = a->x, y = a->y, width = a->cw, height = a->ch;
                int mx = x + (dx < 0 ? 1 : dx ? wm_outer_w(a)-2 : width/2);
                int my = y + (dy < 0 ? 1 : dy ? wm_outer_h(a)-2 : height/2);
                wm_test_pointer(mx, my, 0);
                wm_test_pointer(mx, my, 1);
                wm_test_pointer(mx+dx*6, my+dy*6, 1);
                wm_test_pointer(mx+dx*6, my+dy*6, 0);
                ok("edge resize preserves the opposite edge",
                   a->x == x - (dx < 0 ? 6 : 0) && a->y == y - (dy < 0 ? 6 : 0) &&
                   a->cw == width + (dx ? 6 : 0) && a->ch == height + (dy ? 6 : 0));
            }
        }
        wm_test_begin_resize(a);
        ok("it can be the one being resized", wm_test_holds(a));
        wm_close(a);
        ok("closing it mid-resize lets go of it", !wm_test_holds(a));
    }

    /* The right button, pressed in a window and let go. */
    window_t *b = wm_create("right", 60, 60, 200, 120);
    if (b) {
        wm_raise(b);
        int cx = b->x + WM_BORDER + 20, cy = b->y + WM_TOP + 20;
        wm_test_pointer(cx, cy, 0);
        wm_test_pointer(cx, cy, 2);
        ok("a right press in a window captures the pointer", wm_test_holds(b));
        wm_test_pointer(cx, cy, 0);
        ok("and letting go of the right button releases it", !wm_test_holds(b));
        wm_close(b);
    }

    /* A window's surface in a process that forks, and in one that goes. Done
       in a scratch address space: the kernel's own is shared into every
       process and must not grow a user half. */
    u64 dir = paging_new_directory();
    int h = dir ? winsrv_create(PID, "owned", 64, 48) : -1;
    u64 ua = h >= 0 ? winsrv_surface(PID, h, dir) : 0;
    ok("a surface mapped into a program's space", ua == WINSRV_SURFACE_BASE);
    if (ua) {
        u64 child = paging_clone_directory(dir);
        ok("a fork is made", child != 0);
        ok("the child is not given the parent's window pixels",
           child && virt_to_phys_in(child, ua) == 0);
        ok("and the parent's surface stays writable, so its window keeps drawing",
           virt_is_user_in(dir, ua) && paging_entry_writable(dir, ua));
        if (child) paging_free_directory(child);
    }
    if (h >= 0) winsrv_release(PID);
    if (dir) paging_free_directory(dir);

    /* An address space torn down with a kernel-owned page still mapped in it,
       which is what exec did to a program's surfaces. The frame belongs to
       the heap and must not come back from the frame allocator as free. */
    u64 scratch = paging_new_directory();
    u8 *raw = (u8 *)kmalloc(PAGE_SIZE * 2);
    u64 page = raw ? (((u64)raw + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1)) : 0;
    if (scratch && page &&
        map_page_in(scratch, WINSRV_SURFACE_BASE, page,
                    PTE_PRESENT | PTE_RW | PTE_USER | PTE_BORROWED)) {
        paging_free_directory(scratch);
        scratch = 0;
        ok("tearing down a space leaves a kernel-owned page to its owner",
           !pmm_frame_free(page));
    } else {
        ok("a scratch space for the teardown check", false);
    }
    if (scratch) paging_free_directory(scratch);
    if (raw) kfree(raw);

    ok("UHD, portrait and ultrawide surfaces fit separate mapping slots",
       winsrv_valid_size(3840,2160) && winsrv_valid_size(2160,3840) &&
       winsrv_valid_size(3440,1440) && !winsrv_valid_size(4096,4096) &&
       !winsrv_valid_size(5000,300) && !winsrv_valid_size(-1,200));
    int frame=winsrv_create(PID,"stable",320,240);
    window_t *fw=frame<0 ? 0 : winsrv_window(PID,frame);
    wm_event_t event;
    ok("a shrink during drawing waits for the next frame",
       fw && winsrv_begin_frame(PID,frame)==((320<<16)|240) &&
       winsrv_resize_window(fw,160,120) && winsrv_poll(PID,frame,&event) &&
       winsrv_commit(PID,frame) && winsrv_size(PID,frame)==((320<<16)|240) &&
       winsrv_begin_frame(PID,frame)==((160<<16)|120));
    bool burst=fw!=0;
    for (int k=0;k<16 && burst;k++)
        burst=winsrv_resize(PID,frame,80+k,64) && winsrv_commit(PID,frame);
    ok("rapid resizes keep the display alive until a frame boundary",burst);
    winsrv_release(PID);
    winsrv_reap_retired();

    /* Maximising a program's window on a screen wider than 1600. Only where
       the mode can be set, which is every machine this runs on but a UEFI
       one; the machine goes back to its own mode afterwards. */
    if (fb_mode_settable()) {
        u32 ow = fb_width(), oh = fb_height();
        if (fb_set_mode(1920, 1080)) {
            int wide = winsrv_create(PID, "wide", 400, 300);
            window_t *w = wide >= 0 ? winsrv_window(PID, wide) : 0;
            if (w) winsrv_allow_resize(PID, wide);
            ok("on a 1920 wide screen a program's window maximises",
               w && wm_test_maximize(w) && w->want_cw > 1600);
            ok("and says it is maximised only because it is",
               w && (w->snap_zone == SNAP_FULL) == (w->want_cw > 1600));
            if (w) {
                wm_test_key(KEY_MOD_ALT | '2');
                wm_test_key(KEY_MOD_ALT | KEY_DOWN);
                ok("restoring before a program polls cancels its outstanding resize",
                   w->snap_zone == SNAP_NONE && !w->want_cw && !w->want_ch && w->cw == 400 && w->ch == 300);
                wm_event_t e;
                int sizes = 0;
                while (wm_pop_event(w, &e))
                    if (e.type == WM_EV_RESIZE) sizes += e.x == 400 && e.y == 300 ? 1 : 10;
                ok("consecutive resize events collapse to the final surface size", sizes == 1);
            }
            winsrv_release(PID);
            fb_set_mode(ow, oh);
        } else {
            kprintf("  SKIP  the screen cannot be made 1920 wide here\n");
        }

        /* And the About window on a screen of 800 by 600, which it opened
           mostly off, at 682 across, its close button out of reach. */
        if (fb_set_mode(800, 600)) {
            app_about();
            window_t *ab = app_about_window();
            ok("on an 800 by 600 screen the About window opens on it",
               ab && ab->x >= 0 && ab->x + ab->cw <= 800 && ab->y >= 0 && ab->y + ab->ch <= 600);
            if (ab) wm_close(ab);
            fb_set_mode(ow, oh);
        }
    } else {
        kprintf("  SKIP  the screen mode is the firmware's\n");
    }
}

static void test_builtin(void) {
    ok("programs ship with the kernel", builtin_count_programs() >= 3);

    /* And every one of them arrived. This used to say "three or more",
       which is true of a list that has lost the end of itself: the table
       registering them had room for sixteen, the seventeenth was dropped
       without a word, and the seventeenth was the browser. Comparing the
       two numbers is the check that would have said so. */
    ok("and every one of them is in /bin",
       vfs_builtin_count() == builtin_count_programs());

    /* The last one in the list by name, because the failure this is here
       for takes the last one and nothing else. */
    u32 last = 0;
    ok("including the last of them", vfs_stat("/bin/browser", &last, 0) && last > 1024);

    u32 size = 0;
    ok("paint is one of them", vfs_stat("/bin/paint", &size, 0) && size > 1024);

    u8 head[4] = { 0, 0, 0, 0 };
    vfs_read("/bin/paint", head, sizeof(head));
    ok("and it is a real ELF",
       head[0] == 0x7F && head[1] == 'E' && head[2] == 'L' && head[3] == 'F');

    /* Carried packed and inflated as they are read: each comes out at the
       length /bin lists, its CRC checked as it is. A damaged one is refused
       rather than run, and a short read is the front of it. */
    u32 whole = 0, failed_at = 0;
    for (u32 i = 0; ; i++) {
        char name[VFS_NAME_MAX];
        u32 listed = 0;
        bool dir = false;
        if (vfs_list("/bin", i, name, &listed, &dir) != 1) break;
        char path[VFS_NAME_MAX + 8];
        memcpy(path, "/bin/", 5);
        strncpy(path + 5, name, VFS_NAME_MAX);
        path[sizeof path - 1] = 0;
        u32 got = 0;
        u8 *img = vfs_slurp(path, &got);
        if (img && got == listed && listed > 64 && img[0] == 0x7F && img[1] == 'E') whole++;
        else if (!failed_at) failed_at = i + 1;
        if (img) kfree(img);
    }
    ok("every program in /bin inflates whole, at the length it is listed at",
       whole == builtin_count_programs() && !failed_at);
    if (failed_at) kprintf("        the first that did not is number %d\n", failed_at);
    {
        static const u8 hello[] = "hello, packed";
        /* The deflate of those bytes (zlib, level 9, raw), and a copy with one
           bit of its end turned over. */
        static const u8 packed[] = { 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0xd7, 0x51, 0x28, 0x48, 0x4c,
                                     0xce, 0x4e, 0x4d, 0x01, 0x00 };
        u8 damaged[sizeof packed];
        memcpy(damaged, packed, sizeof packed);
        damaged[sizeof packed - 3] ^= 0x10;
        u32 crc = crc32(hello, sizeof hello - 1);
        u8 out[32];
        ok("a packed program unpacks to what was packed",
           sysfs_unpack(packed, sizeof packed, sizeof hello - 1, crc, out, sizeof out) == (int)sizeof hello - 1
           && memcmp(out, hello, sizeof hello - 1) == 0);
        ok("and one damaged, or whose CRC is not its own, is refused",
           sysfs_unpack(damaged, sizeof packed, sizeof hello - 1, crc, out, sizeof out) < 0
           && sysfs_unpack(packed, sizeof packed, sizeof hello - 1, crc ^ 1, out, sizeof out) < 0);
        ok("and a read shorter than it is its front",
           sysfs_unpack(packed, sizeof packed, sizeof hello - 1, crc, out, 5) == 5 && memcmp(out, "hello", 5) == 0);
    }

    ok("they cannot be overwritten", !vfs_write("/bin/paint", "x", 1));
    ok("nor deleted", !vfs_delete("/bin/paint"));

    /* The disk must not be holding its own copy, or rebuilding the kernel
       would change nothing on a machine that had already booted once. */
    if (blk_present() && fat_mounted()) {
        char name[VFS_NAME_MAX];
        bool on_disk = false;
        for (u32 i = 0; ; i++) {
            if (fat_list("/", i, name, 0, 0) != 1) break;
            if (strcmp(name, "paint") == 0) on_disk = true;
        }
        ok("and are not written to the disk", !on_disk);
    }
}

static void test_open_files(void) {
    vfs_delete("/fd.txt");
    u32 before = fd_live();

    int fd = fd_open("/fd.txt", O_WRITE | O_CREATE);
    ok("a file can be opened for writing", fd >= 0);
    if (fd < 0) return;

    /* The first file a program opens is 3, every time, because 0, 1 and 2
       are already the console. A number that depended on what else was
       open on the machine would make redirection impossible to write. */
    ok("and it is descriptor three, whatever else is open", fd == 3);

    ok("writing reports what it took", fd_write(fd, "abcdefgh", 8) == 8);
    ok("oversized descriptor write leaves position intact",
       fd_write(fd,"!",0xffffffffu)<0 && fd_size(fd)==8);
    ok("seeking back works", fd_seek(fd, 0, 0) == 0);
    ok("overwriting in place works", fd_write(fd, "ABC", 3) == 3);
    ok("the size is what was written", fd_size(fd) == 8);
    ok("closing writes it out", fd_close(fd));

    char buf[16];
    ok("and the file has the edit",
       vfs_read("/fd.txt", buf, sizeof(buf)) == 8 && memcmp(buf, "ABCdefgh", 8) == 0);

    fd = fd_open("/fd.txt", O_READ);
    ok("reading a chunk at a time works", fd >= 0 && fd_read(fd, buf, 3) == 3);
    ok("it starts where it left off", fd_read(fd, buf, 3) == 3 && memcmp(buf, "def", 3) == 0);
    ok("seeking to the end reports the size", fd_seek(fd, 0, 2) == 8);
    ok("reading past the end gives nothing", fd_read(fd, buf, 4) == 0);
    fd_close(fd);

    ok("a missing file will not open without create", fd_open("/nope.txt", O_READ) < 0);

    /* --- two numbers, one file ------------------------------------------
     *
     * The thing a shell needs. Duplicating does not copy the file: both
     * numbers refer to the same open, so they share the position, and
     * closing one leaves the other working. */
    fd = fd_open("/fd.txt", O_WRITE | O_TRUNC);
    int other = fd_dup(fd);
    ok("a descriptor can be duplicated", other >= 0 && other != fd);
    if (other > 0) {
        ok("writing through one moves the other", fd_write(fd, "12345", 5) == 5 &&
           fd_seek(other, 0, 1) == 5);
        ok("closing one leaves the other open", fd_close(fd) && fd_write(other, "6", 1) == 1);
        fd_close(other);
        ok("and what both wrote is in the file",
           vfs_read("/fd.txt", buf, sizeof(buf)) == 6 && memcmp(buf, "123456", 6) == 0);
    }

    fd = fd_open("/fd.txt", O_READ);
    ok("a descriptor can be put at a chosen number", fd_dup2(fd, 9) == 9);
    ok("and the chosen number reads the same file", fd_read(9, buf, 3) == 3 &&
       memcmp(buf, "123", 3) == 0);
    fd_close(9);
    fd_close(fd);
    ok("duplicating something that is not open is refused", fd_dup2(11, 12) < 0);
    vfs_delete("/fd.txt");

    /* --- pipes ----------------------------------------------------------- */
    int ends[2];
    ok("a pipe can be made", fd_pipe(ends));
    ok("and its two ends are different numbers", ends[0] != ends[1]);
    ok("what goes in one end", fd_write(ends[1], "hello", 5) == 5);
    ok("comes out of the other", fd_read(ends[0], buf, 5) == 5 && memcmp(buf, "hello", 5) == 0);
    ok("writing to the reading end is refused", fd_write(ends[0], "x", 1) < 0);
    ok("reading from the writing end is refused", fd_read(ends[1], buf, 1) < 0);
    ok("a pipe cannot be seeked", fd_seek(ends[0], 0, 0) < 0);

    /* Closing the writing end is what ends the file. Without this a
       pipeline's right hand side waits forever for a left hand side that
       has already finished. */
    fd_close(ends[1]);
    ok("and when the writer has gone, reading says end of file",
       fd_read(ends[0], buf, 5) == 0);
    fd_close(ends[0]);
    ok("both ends closed takes the pipe back", pipe_live() == 0);

    ok("and nothing was left open behind any of it", fd_live() == before);
}

static void test_pins(void) {
    vfs_delete(PIN_FILE);
    pins_init();

    /* A machine that has never been told otherwise starts with the programs
       it ships, which is also what makes the taskbar worth looking at the
       first time somebody opens the desktop. */
    ok("a machine with no list starts with one", pins_count() > 0);
    ok("and the terminal is on it", pins_find("/bin/term") >= 0);
    ok("something that is not a program is not", pins_find("/bin/nope") < 0);

    int had = pins_count();
    ok("an app can be pinned", pins_add("Count", "/bin/count"));
    ok("and is then on the list", pins_count() == had + 1);
    ok("pinning the same one twice does nothing", !pins_add("Count", "/bin/count"));

    /* The order is the list, because the order is what a person drags an
       icon along the panel to change. */
    int from = pins_find("/bin/count");
    pins_move(from, 0);
    ok("an app can be moved to the front", pins_find("/bin/count") == 0);
    ok("and what was in front moved along", pins_find("/bin/term") == 1);
    pins_move(0, pins_count() - 1);
    ok("and to the back", pins_find("/bin/count") == pins_count() - 1);

    /* Out of range is a thing a drag does at both ends of the panel. */
    pins_move(0, -4);
    ok("moving past the front stays at the front", pins_find("/bin/term") == 0);
    pins_move(0, 99);
    ok("and past the back stays at the back", pins_find("/bin/term") == pins_count() - 1);

    /* What survives a reboot is what is in the file. */
    int want = pins_count();
    ok("the list saves", pins_save());
    pins_init();
    ok("and comes back the same length", pins_count() == want);
    ok("in the same order", pins_find("/bin/term") == want - 1);
    ok("with the names it was given",
       !strcmp(pin_at(pins_find("/bin/count"))->label, "Count"));

    /* Emptying it has to stick. A list somebody cleared that came back full
       on the next boot would be the taskbar refusing to be configured. */
    while (pins_count()) pins_remove(0);
    ok("everything can be unpinned", pins_count() == 0);
    pins_init();
    ok("and an emptied list stays empty", pins_count() == 0);

    /* There is a limit and it is the array's. */
    for (int i = 0; i < PIN_MAX + 4; i++) {
        char path[16];
        kformat(path, sizeof(path), "/bin/p%d", i);
        pins_add("X", path);
    }
    ok("the list stops at what it can hold", pins_count() == PIN_MAX);

    vfs_delete(PIN_FILE);
    pins_init();
}

static void test_vmfit(void) {
    u32 w = 0, h = 0;
    ok("host resize accepts an odd-sized window",
       vmfit_size("Resolution_Set 1379 811", &w, &h) && w == 1379 && h == 811);
    ok("host resize accepts a rotated output",
       vmfit_size("Resolution_Set  1080 1920 ", &w, &h) && w == 1080 && h == 1920);
    ok("host resize rejects overflow and out-of-budget dimensions",
       !vmfit_size("Resolution_Set 42949672960 800", &w, &h) &&
       !vmfit_size("Resolution_Set 4096 4096", &w, &h));
    ok("a malformed resize cannot replace the last valid dimensions",
       !vmfit_size("Resolution_Set 800 600x", &w, &h) &&
       !vmfit_size("Resolution_Set -1 600", &w, &h) &&
       !vmfit_size("Resolution_Set 1 2", &w, &h) && w == 1080 && h == 1920);
    ok("single VMware display topology accepts a window at the origin",
       vmfit_size("DisplayTopology_Set 1 , 0 0 1623 905", &w, &h) && w == 1623 && h == 905);
    ok("a second monitor, offsets and incomplete requests are refused",
       !vmfit_size("DisplayTopology_Set 2, 0 0 1024 768, 1024 0 800 600", &w, &h) &&
       !vmfit_size("DisplayTopology_Set 1, 1 0 800 600", &w, &h) &&
       !vmfit_size("DisplayTopology_Set 1, 0 0 800", &w, &h) && w == 1623 && h == 905);
    w = 3840; h = 2160;
    ok("an eight MiB card fits a 4K panel without stretching",
       display_fit(&w, &h, 8*1024*1024) && w == 1920 && h == 1080);
    w = 2160; h = 3840;
    ok("portrait fallback respects the same budget and alignment",
       display_fit(&w, &h, 8*1024*1024) && w == 1080 && h == 1920);
    ok("too little memory leaves the dimensions unchanged",
       !display_fit(&w, &h, 1024) && w == 1080 && h == 1920);
    w = 5120; h = 1440;
    ok("an ultra-wide panel beyond the renderer limit keeps its aspect ratio",
       display_fit(&w, &h, 16*1024*1024) && w == 3840 && h == 1080);
    u8 ext[128] = {0x70, 0x13, 23, 3, 0, 3, 0, 20, 0x70, 0x53, 1, 0x88,
                   0xff, 14, 63, 5, 191, 3, 114, 0, 111, 8, 74, 0, 9, 0, 9, 0, 24};
    ext[127] = 0x90;
    ok("DisplayID preferred progressive timing", display_extended(ext, &w, &h) &&
       w == 3840 && h == 2160);
    ext[12]--; ext[127]++;
    ok("a corrupt inner checksum invalidates the timing", !display_extended(ext, &w, &h));
    ext[2] = 255;
    ok("an oversized DisplayID section stops at the outer block", !display_extended(ext, &w, &h));
    u8 tv[256] = {0,255,255,255,255,255,255,0};
    tv[18] = 1; tv[19] = 4; tv[126] = 1;
    for (int j = 0; j < 127; j++) tv[127] -= tv[j];
    u8 *cta = tv+128;
    cta[0] = 2; cta[1] = 3; cta[2] = 9;
    cta[4] = 0x44; cta[5] = 4; cta[6] = 0x85; cta[7] = 0xd0; cta[8] = 0x90;
    for (int j = 0; j < 127; j++) cta[127] -= cta[j];
    ok("a TV chooses native progressive 1080p over ordinary, interlaced and extended codes",
       display_preferred(tv, 256, &w, &h) && w == 1920 && h == 1080);
    ok("a truncated TV extension is ignored", !display_preferred(tv, 255, &w, &h));
    cta[3] = 1;
    cta[9] = 1; cta[11] = 0; cta[13] = 0x50; cta[14] = 0xd0; cta[16] = 0x20;
    cta[127] = 0;
    for (int j = 0; j < 127; j++) cta[127] -= cta[j];
    ok("the native detailed TV timing comes first",
       display_preferred(tv, 256, &w, &h) && w == 1280 && h == 720);
    cta[4]++; cta[127]--;
    ok("TV video blocks cannot cross into detailed timings",
       !display_preferred(tv, 256, &w, &h) && w == 1280 && h == 720);
    cta[4]--;
    ok("a corrupt TV checksum invalidates the extension", !display_preferred(tv, 256, &w, &h));
}

static void test_theme(void) {
    u32 heard_before = sound_volume();
    i16 input[2] = {-32768, 32767}, output[2];
    sound_pair(output, input, sound_levels(100, 50, false, false));
    ok("centred audio preserves both signed extremes", output[0] == -32768 && output[1] == 32767);
    sound_pair(output, input, sound_levels(100, 0, false, true));
    ok("speaker balance follows channel reversal", output[0] == 32767 && output[1] == 0);
    sound_pair(output, input, sound_levels(100, 50, true, false));
    ok("opposite signals cancel in mono", !output[0] && !output[1]);
    input[1] = -32768;
    sound_pair(output, input, sound_levels(50, 75, true, true));
    ok("mono averages before volume and balance without overflow",
       output[0] == -8192 && output[1] == -16384);
    sound_pair(output, input, sound_levels(200, 200, false, false));
    ok("excess output gain and balance are bounded", !output[0] && output[1] == -32768);
    sound_pair(output, input, sound_levels(0, 25, true, true));
    ok("zero volume is silent with every option on", !output[0] && !output[1]);
    vfs_delete(THEME_FILE);
    theme_init();

    ok("there is a default accent", theme()->accent != 0);
    ok("and it is one of the presets", theme_current_preset() >= 0);

    /* A preset changes the palette without touching anything else. */
    int corner_before = theme()->corner;
    theme_apply_preset(3);
    ok("a preset changes the accent", theme()->accent == theme_preset_accent(3));
    ok("and leaves the rest alone", theme()->corner == corner_before);

    /* Saving and reloading has to round trip, or the settings window would
       appear to work and then forget. */
    theme_apply_preset(4);
    ok("the theme saves", theme_save());
    theme_apply_preset(0);
    ok("reloading reports a change", theme_reload());
    ok("and brings the saved accent back", theme()->accent == theme_preset_accent(4));
    ok("reloading again reports no change", !theme_reload());

    /* The file is the interface a ring 3 program writes, so hand-written
       text has to work exactly as well as what theme_save produces. */
    const char *hand = "# by hand\npreset 2\nwallpaper 1\ncorner 14\nshadows 0\n";
    ok("a hand written config writes", vfs_write(THEME_FILE, hand, (u32)strlen(hand)));
    ok("and is picked up", theme_reload());
    ok("preset applied", theme()->accent == theme_preset_accent(2));
    ok("wallpaper applied", theme()->wallpaper == WALLPAPER_GRID);
    ok("corner applied", theme()->corner == 14);
    ok("shadows applied", !theme()->shadows);

    /* Put back to the defaults, the file is read again though nothing was
       written since it was last looked at: the shell looks after every
       command, and the desktop's theme_init after that opened on the
       defaults. */
    theme_init();
    ok("put back to the defaults, the file is read again, changed or not",
       theme()->corner == 14 && !theme()->shadows);

    /* A ground set by hand under a preset's accent survives a save: it was
       written as the preset alone and came back as the preset's ground. A
       palette that is all the preset's is still written as just that. */
    {
        const char *mine = "light 0\npreset 2\ndesktop 0x123456\n";
        vfs_write(THEME_FILE, mine, (u32)strlen(mine));
        theme_reload();
        bool read = theme()->desktop == 0x123456 && theme()->accent == theme_preset_accent(2);
        theme_save();
        theme_apply_preset(0);
        theme_reload();
        ok("a ground set by hand under a preset's accent is kept through a save",
           read && theme()->desktop == 0x123456 && theme()->accent == theme_preset_accent(2));
        theme_apply_preset(4);
        theme_save();
        char back[1600];
        int got = vfs_read(THEME_FILE, back, sizeof(back) - 1);
        bool plain = got > 0;
        if (plain) {
            back[got] = 0;
            for (int i = 0; back[i]; i++)
                if (!strncmp(back + i, "\ndesktop ", 9)) plain = false;
        }
        ok("and a preset's own palette is saved as the preset alone", plain);

        /* And a look or light line keeps an accent set by hand before it. */
        const char *acc = "accent 0x123456\nlook 1\nlight 1\n";
        vfs_write(THEME_FILE, acc, (u32)strlen(acc));
        theme_reload();
        ok("an accent set by hand is kept when a look or light line follows it", theme()->accent == 0x123456);

        const char *vol = "volume 33\n";
        vfs_write(THEME_FILE, vol, (u32)strlen(vol));
        theme_reload();
        ok("a volume read from the file is the one the sound is played at", sound_volume() == 33);
    }

    /* A value out of range must be clamped rather than believed, and to
       the bound the table gives rather than to a number written down here.
       This said twenty; the table said twenty four; the check then failed
       on a clamp that was working perfectly, which is the whole failure
       this table exists to stop happening. */
    const char *bad = "wallpaper 99\ncorner 900\n";
    vfs_write(THEME_FILE, bad, (u32)strlen(bad));
    theme_reload();
    ok("a silly wallpaper falls back", theme()->wallpaper < WALLPAPER_COUNT);

    const theme_knob *corner = 0;
    for (int i = 0; i < theme_knob_count(); i++)
        if (!strcmp(theme_knob_at(i)->key, "corner")) corner = theme_knob_at(i);
    ok("the settings table has the corner in it", corner != 0);
    ok("and a silly corner is clamped to what it says",
       corner && theme()->corner == corner->hi);

    /* And so is every other setting, which is one loop rather than thirty
       one checks nobody would write. Each is asked for far too much and far
       too little in turn and has to come back holding the bound. */
    {
        bool high = true, low = true;
        for (int i = 0; i < theme_knob_count(); i++) {
            const theme_knob *k = theme_knob_at(i);
            char line[64];
            int n = 0;
            for (const char *p = k->key; *p; p++) line[n++] = *p;
            line[n++] = ' ';
            line[n++] = '9'; line[n++] = '9'; line[n++] = '9';
            line[n++] = '9'; line[n++] = '9'; line[n++] = '\n';
            vfs_write(THEME_FILE, line, (u32)n);
            theme_reload();
            if (theme_knob_get(k) != k->hi) high = false;

            n = 0;
            for (const char *p = k->key; *p; p++) line[n++] = *p;
            line[n++] = ' '; line[n++] = '0'; line[n++] = '\n';
            vfs_write(THEME_FILE, line, (u32)n);
            theme_reload();
            if (theme_knob_get(k) != (k->lo > 0 ? k->lo : 0)) low = false;
        }
        ok("every setting clamps to the top of its range", high);
        ok("and to the bottom of it", low);
    }

    vfs_delete(THEME_FILE);
    sound_set_output(50, false, false);
    sound_set_volume(heard_before);          /* the loop above left it at nothing */
}

/* --- the other processors -------------------------------------------------

   These have to prove three separate things, because a processor that
   started but never runs anything looks exactly like one that works:

     - it executes code we gave it, and the code sees the right argument
     - it runs at the same time as this one rather than instead of it
     - the lock between them actually excludes

   The counter test does the last two together. Every participant adds the
   same number of times under the lock, and the total has to be exact. A
   broken lock loses increments; a processor that never ran loses all of
   them at once. */

#define SMP_ADDS 20000

static spinlock_t test_lock;
static volatile u32 shared_counter;
static volatile u32 seen_arg[SMP_MAX_CPUS];

static void smp_add_work(void *arg) {
    u64 who = (u64)arg;
    if (who < SMP_MAX_CPUS) seen_arg[who] = who + 1;
    for (u32 i = 0; i < SMP_ADDS; i++) {
        spin_lock(&test_lock);
        shared_counter++;
        spin_unlock(&test_lock);
    }
}

/* What one processor says about its own task state segment.
 *
 * Read from the task register rather than from the table: what is worth
 * knowing is which segment the processor is actually using, and a table
 * that was filled in correctly and never loaded looks identical from
 * anywhere else. */
typedef struct { u16 selector; u64 rsp0; } tss_report_t;
static volatile tss_report_t tss_seen;

static void report_tss(void *arg) {
    (void)arg;
    tss_seen.selector = tss_current_selector();
    tss_seen.rsp0 = tss_stack_of(smp_this_cpu());
}

/* Work that holds its processor until told to let go, standing in for half
   a frame that takes a while. */
static volatile u32 held_started, held_release, held_finished;

static void held_job(void *arg) {
    (void)arg;
    held_started = 1;
    while (!held_release) __asm__ volatile ("pause");
    held_finished = 1;
}

/* Another processor holding the kernel lock, with interrupts off, for about
   thirty ticks' worth of cycles, and what the clock did meanwhile. */
static volatile u64 hold_cycles, hold_t0, hold_t1;

static void hold_lock_job(void *arg) {
    (void)arg;
    cli();
    kernel_lock_acquire();
    hold_t0 = timer_ticks();
    u64 start = rdtsc();
    while (rdtsc() - start < hold_cycles) __asm__ volatile ("pause");
    hold_t1 = timer_ticks();
    kernel_lock_release();
    sti();
}

/* CR0 as another processor has it. */
static volatile u64 cr0_seen;
static void report_cr0(void *arg) {
    (void)arg;
    u64 v;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(v));
    cr0_seen = v;
}

/* Work that is only ever meant to be taken back, and says if it ran. */
static volatile u32 taken_ran;

static void taken_job(void *arg) { (void)arg; taken_ran = 1; }

/* A program that does nothing but run: two bytes, a jump to itself. */
static const u8 spin_forever[] = { 0xEB, 0xFE };

static void test_smp(void) {
    ok("the firmware described at least one processor", smp_cpu_count() >= 1);
    ok("this one is running", smp_cpu(0) && smp_cpu(0)->started);

    /* --- a task state segment of its own ----------------------------------
     *
     * The processor finds the stack to switch to on an interrupt from ring
     * 3 in here, so two processors sharing one would take their interrupts
     * onto the same kernel stack at the same time -- two frames written
     * over each other as they are pushed. There was one segment for the
     * machine until the other processors had programs to run. */
    ok("this processor is using the first task state segment",
       tss_current_selector() == GDT_TSS(0));
    ok("and it has a stack for an interrupt from ring 3",
       tss_stack_of(0) != 0);

    if (smp_cpu_count() < 2) {
        kprintf("  SKIP  only one processor on this machine\n");
        return;
    }

    ok("every processor found was started", smp_started() == smp_cpu_count());

    u32 helpers = 0;
    for (u32 i = 1; i < smp_cpu_count(); i++)
        if (smp_cpu(i)->started) helpers++;
    ok("at least one other processor came up", helpers > 0);

    /* And the second one is not using the first one's. Asked of that
       processor, by handing it the question, because a selector read here
       is this processor's answer however many there are. */
    tss_seen.selector = 0;
    tss_seen.rsp0 = 0;
    if (smp_run(1, report_tss, 0) && smp_wait(1, 1000)) {
        ok("another processor is using a different one",
           tss_seen.selector == GDT_TSS(1));
        ok("and it has a kernel stack of its own",
           tss_seen.rsp0 != 0 && tss_seen.rsp0 != tss_stack_of(0));
    } else {
        kprintf("  SKIP  the second processor did not answer\n");
    }

    /* Its caches on, which after INIT and SIPI are as a reset leaves them:
       off. QEMU starts its processors so. */
    cr0_seen = 0;
    if (smp_run(1, report_cr0, 0) && smp_wait(1, 1000)) {
        ok("another processor runs with its caches on, and x87 errors as faults",
           cr0_seen && !(cr0_seen & ((1u << 30) | (1u << 29))) && (cr0_seen & (1u << 5)));
        if (cr0_seen & ((1u << 30) | (1u << 29))) kprintf("        cr0 %p\n", (void *)cr0_seen);
    }

    /* An idle processor should be asleep, not burning a core.
     *
     * This used to check the opposite: that the spin counter was climbing,
     * which it was, because the idle loop never stopped running. That is
     * exactly the thing that stopped zelr booting on a machine given more
     * than one processor, and the check said it was working as intended.
     * A counter that moves a handful of times is one that woke, looked and
     * went back to sleep; one that moves thousands of times is spinning. */
    u64 spins_before = smp_cpu(1)->spins;
    sleep_ms(50);
    u64 moved = smp_cpu(1)->spins - spins_before;
    ok("an idle processor is asleep rather than spinning", moved < 100);

    /* Its own clock ticks at the rate asked for. It is calibrated against the
       8254 at boot, and the 8254 used to be in the mode that reloads twice a
       period while the calibration counted reloads as periods, so these
       ticked about twice as fast as the machine's clock. */
    u64 lt0 = smp_cpu(1)->local_ticks, pt0 = timer_ticks();
    task_sleep(500);
    u64 dl = smp_cpu(1)->local_ticks - lt0, dp = timer_ticks() - pt0;
    ok("another processor's clock keeps time with the machine's",
       dp > 0 && dl * 4 >= dp * 3 && dl * 4 <= dp * 5);
    if (!(dp > 0 && dl * 4 >= dp * 3 && dl * 4 <= dp * 5))
        kprintf("        %d of its ticks against %d\n", (u32)dl, (u32)dp);

    /* And the rate they were set from is the rate the counter really runs
       at, measured a second way: over a second of the battery-backed clock.
       Counting their ticks cannot show a clock that runs twice as fast -- an
       emulator merges timer interrupts a busy host is slow to deliver, and
       the old calibration, half the true rate, came out as 1.12 ticks per
       tick rather than 2 -- and the machine's own tick is no better a ruler,
       for the same reason. */
    u32 measured = lapic_timer_measure();
    u32 calibrated = lapic_timer_hz();
    bool rate_ok = measured && calibrated &&
                   (u64)calibrated * 10 >= (u64)measured * 9 &&
                   (u64)calibrated * 10 <= (u64)measured * 11;
    ok("their clocks were calibrated at the rate the counter really runs", rate_ok);
    if (!rate_ok) kprintf("        calibrated %d, measured %d\n", calibrated, measured);

    /* And the machine's clock keeps going while another processor holds the
       kernel lock. The boot processor used to wait for the lock before
       counting its tick, with interrupts off, so all but one of the ticks
       that came meanwhile were lost. Measured in cycles first, then held for
       thirty ticks' worth; the sleep is what lets the other processor have
       the lock at all. */
    u64 c0 = rdtsc(), tk0 = timer_ticks();
    task_sleep(200);
    u64 per_tick = (rdtsc() - c0) / ((timer_ticks() - tk0) ? (timer_ticks() - tk0) : 1);
    hold_cycles = per_tick * 30;
    hold_t0 = hold_t1 = 0;
    bool held = false;
    for (int try = 0; try < 50 && !held; try++) {
        held = smp_run(1, hold_lock_job, 0);
        if (!held) task_sleep(10);
    }
    task_sleep(600);
    smp_wait(1, 3000);
    ok("the clock keeps time while another processor holds the lock",
       held && hold_t1 - hold_t0 >= 25);
    if (held && hold_t1 - hold_t0 < 25)
        kprintf("        %d ticks counted in thirty ticks' worth\n",
                (u32)(hold_t1 - hold_t0));

    /* The heap from here and from another processor at once. The other one
       runs the work without the kernel lock, so only the heap's own lock
       stands between the two. */
    hammer_bad = 0;
    bool hammering = false;
    for (int try = 0; try < 50 && !hammering; try++) {
        hammering = smp_run(1, heap_hammer, (void *)0xA5);
        if (!hammering) task_sleep(10);
    }
    heap_hammer((void *)0x5A);
    bool hammered = hammering && smp_wait(1, 20000);
    ok("two processors using the heap at once, one without the kernel lock, keep it whole",
       hammered && hammer_bad == 0 && heap_check());

    /* Hand the same job to all of them and join in.
     *
     * What each of them had done before now is written down first, because
     * this is no longer the only thing that uses them: the compositor hands
     * half of every frame to whichever processor is free, and on a machine
     * with a screen that is happening while these lines are being printed.
     * A count that starts from zero is a count that was right when nothing
     * else in the kernel had ever asked for a second processor. */
    u64 jobs_before[SMP_MAX_CPUS];
    for (u32 i = 0; i < SMP_MAX_CPUS; i++) jobs_before[i] = 0;
    for (u32 i = 1; i < smp_cpu_count(); i++) jobs_before[i] = smp_cpu(i)->jobs;

    shared_counter = 0;
    test_lock = 0;
    for (u32 i = 0; i < SMP_MAX_CPUS; i++) seen_arg[i] = 0;

    u32 dispatched = 0;
    for (u64 i = 1; i < smp_cpu_count(); i++) {
        /* Retried, for the same reason: a processor that is halfway through
           a band of the screen is busy, and busy is a refusal. */
        for (int try = 0; try < 20; try++) {
            if (smp_run((u32)i, smp_add_work, (void *)i)) { dispatched++; break; }
            sleep_ms(10);
        }
    }
    ok("work was accepted by every other processor", dispatched == helpers);

    smp_add_work((void *)0);              /* this processor does a share too */

    bool joined = true;
    for (u32 i = 1; i < smp_cpu_count(); i++)
        if (!smp_wait(i, 8000)) joined = false;
    ok("they all finished", joined);

    ok("the count is exact, so the lock held",
       shared_counter == SMP_ADDS * (helpers + 1));

    bool args_ok = (seen_arg[0] == 1);
    for (u32 i = 1; i < smp_cpu_count(); i++)
        if (smp_cpu(i)->started && seen_arg[i] != i + 1) args_ok = false;
    ok("each one was handed its own argument", args_ok);

    bool counted = true;
    for (u32 i = 1; i < smp_cpu_count(); i++)
        if (smp_cpu(i)->started && smp_cpu(i)->jobs < jobs_before[i] + 1)
            counted = false;
    ok("each one recorded the job it was given", counted);

    /* Nothing should be left holding the lock. */
    spin_lock(&test_lock);
    spin_unlock(&test_lock);
    ok("the lock is free afterwards", true);

    /* --- work under way keeps its processor ----------------------------
     *
     * Work is claimed by clearing the slot, and the slot was all the
     * scheduler looked at to keep a processor idle for it. So the first
     * tick that found the lock free gave a processor halfway through half
     * a frame a program instead, and the half was never finished while
     * there were programs to run (atlas 02 section 10, B12). Here: work
     * that holds on until told, more programs than processors, and the lock
     * let go for a while by sleeping. */
    u32 target = 0;
    for (u32 i = 1; i < smp_cpu_count() && !target; i++)
        if (smp_cpu(i)->started) target = i;
    held_started = held_release = held_finished = 0;
    bool handed = false;
    for (int try = 0; try < 50 && !handed; try++) {
        handed = smp_run(target, held_job, 0);
        if (!handed) task_sleep(10);
    }
    for (int w = 0; w < 100 && handed && !held_started; w++) task_sleep(10);

    int spinners[SMP_MAX_CPUS + 1];
    u32 nspin = 0;
    for (u32 i = 0; i <= smp_cpu_count() && nspin < SMP_MAX_CPUS + 1; i++) {
        int pid = user_spawn_flat("selftest-spin", spin_forever, sizeof(spin_forever));
        if (pid > 0) spinners[nspin++] = pid;
    }
    task_sleep(300);

    /* Every other processor has a program by now. One of them used to be
       offered as a helper all the same, took the wake-up, went back to its
       program, and left the frame that handed it half waiting out its whole
       bound. */
    ok("a processor running a program is not offered as a helper",
       smp_helper() == 0);

    /* And work handed to one of them can be had back before it starts. It
       cannot start while this holds the lock, and taken back it must not
       start afterwards either, when the sleep lets the lock go. */
    u32 busy = 0;
    for (u32 i = 1; i < smp_cpu_count() && !busy; i++)
        if (i != target && smp_cpu(i)->started) busy = i;
    if (busy) {
        taken_ran = 0;
        bool took = smp_run(busy, taken_job, 0) && smp_take_back(busy, taken_job);
        task_sleep(50);
        ok("work taken back before it started never runs", took && !taken_ran);
    } else {
        kprintf("  SKIP  no second processor to take work back from\n");
    }

    /* A program ended while another processor is running it is not freed
       under that processor (atlas 02 section 10, B28). Ended the way a
       signal ends it and collected the way a wait collects it, with
       interrupts off so nothing switches in between; then again once that
       processor has let go of it, which is what stops the first half from
       passing on a collector that never collects anything. */
    int victim = -1;
    bool kept = false;
    bool was = interrupts_enabled();
    cli();
    for (u32 i = 0; i < nspin && victim < 0; i++) {
        task_t *t = task_by_pid((u32)spinners[i]);
        if (t && t->state != TASK_DEAD && t->on_cpu > 0) {
            victim = spinners[i];
            signal_end_task((u32)victim, 128 + SIGKILL);
            t->reaped = true;
            kept = !sched_test_collectable((u32)victim);
        }
    }
    if (was) sti();
    ok("a program ended on another processor is not freed while it runs there",
       victim > 0 && kept);
    bool let_go = false;
    for (int w = 0; w < 200 && victim > 0 && !let_go; w++) {
        cli();
        task_t *t = task_by_pid((u32)victim);
        if (!t) let_go = true;                    /* collected once it stopped */
        else if (t->on_cpu < 0) let_go = sched_test_collectable((u32)victim);
        if (was) sti();
        if (!let_go) task_sleep(10);
    }
    ok("and is freed once it has stopped", let_go);

    held_release = 1;
    for (int w = 0; w < 100 && !held_finished; w++) task_sleep(10);
    ok("a processor in the middle of handed work is not given a program",
       handed && held_started && held_finished);

    /* Ended by a signal, and collected only once no processor is still on
       one: the collector frees a dead task's stack and tables without
       asking whether another processor is still running it (atlas 02
       section 10, B28), and a killed program runs on until its processor's
       next tick. */
    for (u32 i = 0; i < nspin; i++) signal_send((u32)spinners[i], SIGKILL);
    bool gone = false;
    for (int w = 0; w < 300 && !gone; w++) {
        gone = true;
        for (u32 i = 0; i < nspin; i++) {
            task_t *t = task_by_pid((u32)spinners[i]);
            if (t && (t->state != TASK_DEAD || t->on_cpu >= 0)) gone = false;
        }
        if (!gone) task_sleep(10);
    }
    ok("and the programs started for it end", nspin == smp_cpu_count() + 1 && gone);
    if (gone) for (u32 i = 0; i < nspin; i++) task_wait((u32)spinners[i]);
    smp_wait(target, 2000);
}

/* --- waiting --------------------------------------------------------------

   The point of a wait queue is that a waiting task costs nothing. Proving it
   works needs two things shown separately: that a blocked task really is
   woken by somebody else, and that while it is blocked it is not being
   scheduled at all. The second is what a spin loop would fail. */

static volatile int waiter_state;   /* 0 not started, 1 blocked, 2 woken */
static volatile u32 waiter_slices;
static int wait_channel;

static void waiter_task(void) {
    waiter_state = 1;
    wait_on(&wait_channel, 0);          /* no deadline: only a wake ends this */
    task_t *me = task_current();
    waiter_slices = me ? me->slices : 0;
    waiter_state = 2;
    task_exit_with(7);
}

static void test_waiting(void) {
    waiter_state = 0;
    waiter_slices = 0;

    task_t *t = task_create("waiter", waiter_task);
    ok("a task can be created to wait", t != 0);
    if (!t) return;
    u32 pid = t->pid;

    /* Let it reach the wait. */
    for (int i = 0; i < 50 && waiter_state == 0; i++) sleep_ms(10);
    ok("it got as far as blocking", waiter_state == 1);
    ok("and the scheduler knows it is blocked", task_blocked_count() >= 1);

    /* While blocked it must not be running. A spin loop would climb here. */
    u32 before = t->slices;
    sleep_ms(150);
    ok("a blocked task is not scheduled at all", t->slices == before);
    ok("and it has not woken by itself", waiter_state == 1);

    wake_all(&wait_channel);
    for (int i = 0; i < 50 && waiter_state != 2; i++) sleep_ms(10);
    ok("waking it lets it run again", waiter_state == 2);

    /* And the status it exited with comes back to whoever asks. */
    ok("its exit status is collected", task_wait(pid) == 7);
    ok("waiting on a task that never existed says so", task_wait(999999) == -1);
}

/* --- work against waiting -------------------------------------------------
 *
 * A slice is a tick the scheduler handed a task. It is not a tick the task
 * used: this kernel is round robin, so a loop waiting for a key is picked
 * every tick and spends the slice halted. Counting slices as work made an
 * idle machine read a hundred per cent, and the system monitor said so for
 * a whole release before anyone worked out that it could not be right.
 *
 * So both directions are checked here. Spinning has to show up as work, and
 * waiting has to show up as waiting, and neither is allowed to look like the
 * other. Getting either backwards fails this. */
static void test_idle_accounting(void) {
    /* Every state has its own word for it.
     *
     * Distinct rather than merely present, because what went wrong was a
     * table of four indexed by a state that has five: blocked came out as
     * "dead", and dead read the pointer past the end of the array and
     * printed whatever bytes were there. `ps` had been showing a line of
     * machine code where the state should be. */
    {
        const char *n[] = {
            task_state_name(TASK_READY),   task_state_name(TASK_RUNNING),
            task_state_name(TASK_SLEEPING), task_state_name(TASK_BLOCKED),
            task_state_name(TASK_DEAD),
        };
        bool distinct = true, plain = true;
        for (int i = 0; i < 5; i++) {
            for (int j = 0; j < i; j++)
                if (!strcmp(n[i], n[j])) distinct = false;
            for (int k = 0; n[i][k]; k++)
                if (n[i][k] < 'a' || n[i][k] > 'z') plain = false;
        }
        ok("every task state has a word of its own", distinct);
        ok("and it is a word", plain);
    }

    task_t *me = task_current();
    ok("there is a task to measure", me != 0);
    if (!me) return;

    /* Spinning. The tick count is read straight from the timer, so the loop
       ends after a known stretch of time whatever the processor's speed. */
    u32 slices = me->slices;
    u64 idle = me->idle_ticks;
    u64 until = timer_ticks() + 30;
    while (timer_ticks() < until) { /* busy on purpose */ }

    u32 spun_slices = me->slices - slices;
    u64 spun_idle = me->idle_ticks - idle;
    ok("a spinning task is given slices", spun_slices > 10);
    ok("and none of them count as waiting", spun_idle == 0);

    /* Waiting. The same stretch of time, spent halted. */
    slices = me->slices;
    idle = me->idle_ticks;
    until = timer_ticks() + 30;
    while (timer_ticks() < until) task_idle_wait();

    u32 waited_slices = me->slices - slices;
    u64 waited_idle = me->idle_ticks - idle;
    ok("a waiting task is given slices too", waited_slices > 10);
    ok("and nearly all of them count as waiting",
       waited_idle * 10 >= (u64)waited_slices * 8);

    /* Which is the whole point: the two are told apart. */
    ok("so waiting and working do not look the same",
       waited_idle > spun_idle + 10);
}

/* --- the arithmetic a password is made of ---------------------------------
 *
 * Every one of these is somebody else's answer. The point of a cryptographic
 * check is not that the code agrees with itself, it is that it agrees with a
 * number published by the people who defined the thing, arrived at on other
 * machines by other implementations. Anything less and a quietly wrong
 * cipher passes its own tests forever.
 *
 * The sources, in order: FIPS 180-1 for SHA-1, RFC 2202 for HMAC, RFC 6070
 * for PBKDF2, IEEE 802.11i annex H for the two that turn a passphrase into a
 * wireless key, FIPS-197 for AES and RFC 3394 for unwrapping. */

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool is_hex(const u8 *got, u32 len, const char *want) {
    for (u32 i = 0; i < len; i++) {
        int hi = hex_digit(want[i * 2]), lo = hex_digit(want[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        if (got[i] != (u8)((hi << 4) | lo)) return false;
    }
    return want[len * 2] == 0;
}

static void from_hex(const char *s, u8 *out, u32 len) {
    for (u32 i = 0; i < len; i++)
        out[i] = (u8)((hex_digit(s[i * 2]) << 4) | hex_digit(s[i * 2 + 1]));
}

/* --- telling a server why, and following it to new keys -------------------
 *
 * Records sealed and opened here with the same primitives the session uses,
 * under the traced handshake's secrets from RFC 8448, so what the session
 * sends can be read back and what it is sent is real. */
static bool record_keys(const u8 secret[32], gcm_t *g, u8 iv[12]) {
    u8 key[16];
    return hkdf_expand_label(secret, "key", 0, 0, key, 16) &&
           hkdf_expand_label(secret, "iv", 0, 0, iv, 12) && gcm_init(g, key, 128);
}

static u32 seal_record(const u8 secret[32], u64 seq, const u8 *plain, u32 len, u8 *out) {
    gcm_t g; u8 iv[12];
    if (!record_keys(secret, &g, iv)) return 0;
    for (int i = 0; i < 8; i++) iv[11 - i] ^= (u8)(seq >> (i * 8));
    u32 total = len + GCM_TAG;
    out[0] = 0x17; out[1] = 3; out[2] = 3; out[3] = (u8)(total >> 8); out[4] = (u8)total;
    memcpy(out + 5, plain, len);
    gcm_seal(&g, iv, out, 5, out + 5, len, out + 5 + len);
    return 5 + total;
}

static bool open_record(const u8 secret[32], u64 seq, const u8 *rec, u32 n,
                        u8 *plain, u32 *plain_len) {
    gcm_t g; u8 iv[12];
    if (n < 5 + GCM_TAG + 1 || !record_keys(secret, &g, iv)) return false;
    for (int i = 0; i < 8; i++) iv[11 - i] ^= (u8)(seq >> (i * 8));
    u32 body = n - 5 - GCM_TAG;
    memcpy(plain, rec + 5, body);
    if (!gcm_open(&g, iv, rec, 5, plain, body, rec + 5 + body)) return false;
    *plain_len = body;
    return true;
}

static void test_tls_alerts(void) {
    /* A failure used to be kept to ourselves: the connection just stopped.
       Before this end has a key, an alert goes in the clear; after, sealed
       as the next record. Fatal, and bad_certificate (42) here. */
    u8 out[64], plain[32];
    u32 pl = 0;
    u32 n = tls_test_alert(0, 42, out, sizeof(out));
    ok("an alert before there is a key goes in the clear, fatal, saying why",
       n == 7 && is_hex(out, 7, "1503030002022a"));
    /* In one write, header and body together. They went as two, and the
       header waited alone for an acknowledgement the server was holding
       back in the hope of something to carry it with. */
    ok("and goes to TCP in one piece, header and all", tls_test_writes() == 1);

    u8 c_hs[32];
    from_hex("b3eddb126e067f35a780b3abf45e2d8f3b1a950738f52e9600746a0e27a55a21", c_hs, 32);
    n = tls_test_alert(c_hs, 42, out, sizeof(out));
    ok("and once there is one, sealed under it as the next record",
       n == 24 && is_hex(out, 5, "1703030013") &&
       open_record(c_hs, 0, out, n, plain, &pl) && pl == 3 && is_hex(plain, 3, "022a15"));
    ok("a sealed record goes in one piece as well", tls_test_writes() == 1);

    /* A key update from the server, asking for one back, and then a record
       under its next key. It used to be skipped as if it were a ticket, and
       the record after it would not authenticate. The next secrets are
       RFC 8446's "traffic upd" step from the traced ones, worked out apart
       from this code. */
    u8 s_app[32], c_app[32], s_next[32];
    from_hex("a11af9f05531f856ad47116b45a950328204b4f44bfb6b3a4b4f1f3fcb631643", s_app, 32);
    from_hex("9e40646ce79a7f9dc05af8889bce6552875afa0b06df0087f792ebb7c17504a5", c_app, 32);
    from_hex("51921b8aa3001976eb401d0a4319a8516416a6c56001a357e5d162031e84f916", s_next, 32);
    static const u8 update[6] = { 0x18, 0, 0, 1, 1, 0x16 };   /* requested; handshake */
    static const u8 data[3] = { 'h', 'i', 0x17 };             /* application data */
    u8 in[128];
    u32 at = seal_record(s_app, 0, update, sizeof(update), in);
    at += seal_record(s_next, 0, data, sizeof(data), in + at);

    u8 got[16], sent[64], s_after[32], c_after[32];
    u32 sent_len = 0;
    u32 g = tls_test_recv(s_app, c_app, in, at, got, sizeof(got), sent, sizeof(sent),
                          &sent_len, s_after, c_after);
    ok("a key update from the server moves its key on, and what follows reads",
       g == 2 && got[0] == 'h' && got[1] == 'i' && memcmp(s_after, s_next, 32) == 0);
    ok("asked to, this end says so under its old key and moves its own key on",
       sent_len == 27 && open_record(c_app, 0, sent, sent_len, plain, &pl) &&
       pl == 6 && is_hex(plain, 6, "180000010016") &&
       is_hex(c_after, 32, "fcdfcc72725aaee48bf64e4fd8b749cdbdbab39d90da0b26e2245ca6ea167207"));

    /* A record that arrives in two parts, the read in between running out of
       time: split in its header and then in its body. The time allowed was
       twenty seconds for each part whatever the caller asked, and running
       out threw away what had come and ended the session, so a slow server's
       answer looked finished. */
    static const u8 later[6] = { 'l', 'a', 't', 'e', 'r', 0x17 };
    u8 split[64], two[16];
    u32 sl = seal_record(s_app, 0, later, sizeof(later), split);
    bool waited = true, whole = true;
    for (u32 cut = 3; cut <= 9; cut += 6) {
        u32 first = 1;
        bool ended = true;
        memset(two, 0, sizeof(two));
        u32 g2 = tls_test_recv_split(s_app, split, cut, sl, two, sizeof(two), &first, &ended);
        if (first != 0 || ended) waited = false;
        if (g2 != 5 || memcmp(two, "later", 5) != 0) whole = false;
    }
    ok("a record half arrived is waited for, and the session goes on", waited);
    ok("and it reads whole once the rest has come", whole);
}

/* --- SHA-256, FIPS 180-4 --------------------------------------------- */
static void test_sha256(void) {
    u8 d[64];

    sha256("abc", 3, d);
    ok("sha-256 of abc", is_hex(d, 32,
       "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

    sha256("", 0, d);
    ok("sha-256 of nothing at all", is_hex(d, 32,
       "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));

    sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, d);
    ok("sha-256 of a message that spans two blocks", is_hex(d, 32,
       "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));

    /* The length counter, past anything one block holds. */
    {
        sha256_t s;
        sha256_init(&s);
        for (int i = 0; i < 1000; i++) {
            char chunk[1000];
            for (int j = 0; j < 1000; j++) chunk[j] = 'a';
            sha256_update(&s, chunk, 1000);
        }
        sha256_final(&s, d);
        ok("sha-256 of a million letters", is_hex(d, 32,
           "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    }

    /* A message that lands exactly on a block boundary, where the padding
       has to add a whole further block rather than fitting in the last. */
    {
        char b[56];
        for (int i = 0; i < 56; i++) b[i] = 'a';
        sha256(b, 55, d);
        ok("sha-256 where the padding just fits", is_hex(d, 32,
           "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"));
        sha256(b, 56, d);
        ok("sha-256 where the padding needs a block of its own", is_hex(d, 32,
           "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"));
    }

    /* --- HMAC-SHA256, RFC 4231 ------------------------------------------ */
    {
        u8 key[131];
        for (int i = 0; i < 20; i++) key[i] = 0x0b;
        hmac_sha256(key, 20, (const u8 *)"Hi There", 8, d);
        ok("hmac-sha256, rfc 4231 case 1", is_hex(d, 32,
           "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));

        hmac_sha256((const u8 *)"Jefe", 4,
                    (const u8 *)"what do ya want for nothing?", 28, d);
        ok("hmac-sha256, rfc 4231 case 2", is_hex(d, 32,
           "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));

        /* A key longer than the block, which is the case that is replaced by
           its own hash and the one an implementation can get wrong while
           passing everything else. */
        for (int i = 0; i < 131; i++) key[i] = 0xaa;
        hmac_sha256(key, 131,
                    (const u8 *)"Test Using Larger Than Block-Size Key - "
                                "Hash Key First", 54, d);
        ok("hmac-sha256 with a key longer than a block", is_hex(d, 32,
           "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
    }

    /* --- HKDF, RFC 5869 -------------------------------------------------- */
    {
        u8 ikm[22], salt[13], info[10], prk[32], okm[42];
        for (int i = 0; i < 22; i++) ikm[i] = 0x0b;
        for (int i = 0; i < 13; i++) salt[i] = (u8)i;
        for (int i = 0; i < 10; i++) info[i] = (u8)(0xf0 + i);

        hkdf_extract(salt, 13, ikm, 22, prk);
        ok("hkdf extract, rfc 5869 case 1", is_hex(prk, 32,
           "077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5"));

        ok("hkdf expand, rfc 5869 case 1",
           hkdf_expand(prk, info, 10, okm, 42) && is_hex(okm, 42,
           "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf"
           "34007208d5b887185865"));

        /* No salt at all, which is a different path: the zero block stands
           in for one, and an implementation that skips it gets a different
           answer without complaining. */
        hkdf_extract(0, 0, ikm, 22, prk);
        ok("hkdf extract with no salt, rfc 5869 case 3", is_hex(prk, 32,
           "19ef24a32c717b167f33a91d6f648bdf96596776afdb6377ac434c1c293ccb04"));
        ok("hkdf expand with no info, rfc 5869 case 3",
           hkdf_expand(prk, (const u8 *)"", 0, okm, 42) && is_hex(okm, 42,
           "8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d"
           "9d201395faa4b61a96c8"));
    }

    /* --- the labelled form TLS 1.3 uses ---------------------------------- */
    {
        /* From RFC 8448, the traced handshake: the early secret with no
           pre-shared key, and the secret derived from it. Checking this
           rather than only the pieces is the point, because the label
           construction is where a key schedule goes wrong silently. */
        u8 early[32], derived[32], empty[32];
        /* The input is thirty two zero bytes and not an empty string: with
           no pre-shared key the specification says to use a block of zeros
           the length of the hash, and the two give different answers. */
        u8 no_psk[32];
        memset(no_psk, 0, sizeof(no_psk));
        hkdf_extract(0, 0, no_psk, sizeof(no_psk), early);
        ok("tls 1.3 early secret with no pre-shared key", is_hex(early, 32,
           "33ad0a1c607ec03b09e6cd9893680ce210adf300aa1f2660e1b22e10f170f92a"));

        sha256("", 0, empty);
        ok("tls 1.3 derived secret", tls13_derive_secret(
               early, "derived", empty, 32, derived) && is_hex(derived, 32,
           "6f2615a108c702c5678f54fc9dbab69716c076189c48250cebeac3576c3611ba"));
    }
}

/* --- the rest of the key schedule, against the same traced handshake -----
 *
 * RFC 8448 records one real 1-RTT handshake from end to end, every
 * intermediate value included. The two above are where it starts; these are
 * the ones that decide whether a record can be read, and they were the
 * untested part.
 *
 * This is worth doing as known answers rather than as a round trip with
 * itself, because a key schedule that is wrong in a consistent way encrypts
 * and decrypts its own records perfectly and cannot talk to anything else.
 * The failure that produces is "a record did not authenticate", arriving
 * from a server that did nothing wrong, and there is no way to tell from
 * that end which side is at fault. */
static void test_tls_schedule(void) {
    /* The shared secret the traced handshake's x25519 produced, and the
       transcript hash over its ClientHello and ServerHello. */
    static const u8 shared[32] = {
        0x8b,0xd4,0x05,0x4f,0xb5,0x5b,0x9d,0x63,0xfd,0xfb,0xac,0xf9,
        0xf0,0x4b,0x9f,0x0d,0x35,0xe6,0xd6,0x3f,0x53,0x75,0x63,0xef,
        0xd4,0x62,0x72,0x90,0x0f,0x89,0x49,0x2d
    };
    static const u8 th_hello[32] = {
        0x86,0x0c,0x06,0xed,0xc0,0x78,0x58,0xee,0x8e,0x78,0xf0,0xe7,
        0x42,0x8c,0x58,0xed,0xd6,0xb4,0x3f,0x2c,0xa3,0xe6,0xe9,0x5f,
        0x02,0xed,0x06,0x3c,0xf0,0xe1,0xca,0xd8
    };

    u8 zeros[32], early[32], derived[32], empty[32];
    u8 hs[32], c_hs[32], s_hs[32], key[16], iv[12];

    memset(zeros, 0, sizeof(zeros));
    sha256("", 0, empty);
    hkdf_extract(0, 0, zeros, sizeof(zeros), early);
    ok("the schedule reaches the same early secret",
       tls13_derive_secret(early, "derived", empty, 32, derived));

    /* The handshake secret: the derived value as salt, the shared secret as
       input. Getting these two the wrong way round still produces thirty two
       bytes that look exactly as good. */
    hkdf_extract(derived, 32, shared, 32, hs);
    ok("tls 1.3 handshake secret", is_hex(hs, 32,
       "1dc826e93606aa6fdc0aadc12f741b01046aa6b99f691ed221a9f0ca043fbeac"));

    ok("the client's handshake traffic secret",
       tls13_derive_secret(hs, "c hs traffic", th_hello, 32, c_hs) &&
       is_hex(c_hs, 32,
       "b3eddb126e067f35a780b3abf45e2d8f3b1a950738f52e9600746a0e27a55a21"));

    ok("the server's handshake traffic secret",
       tls13_derive_secret(hs, "s hs traffic", th_hello, 32, s_hs) &&
       is_hex(s_hs, 32,
       "b67b7d690cc16c4e75e54213cb2d37b4e9c912bcded9105d42befd59d391ad38"));

    /* And what the record layer is actually handed. The label goes through
       the same function every other key does, so a mistake in it would have
       shown up above; what these catch is the lengths, which are the one
       thing that differs between a key and the secret it came from. */
    ok("the server's handshake record key",
       hkdf_expand_label(s_hs, "key", 0, 0, key, 16) &&
       is_hex(key, 16, "3fce516009c21727d0f2e4e86ee403bc"));
    ok("and its nonce",
       hkdf_expand_label(s_hs, "iv", 0, 0, iv, 12) &&
       is_hex(iv, 12, "5d313eb2671276ee13000b30"));

    ok("the client's handshake record key",
       hkdf_expand_label(c_hs, "key", 0, 0, key, 16) &&
       is_hex(key, 16, "dbfaa693d1762c5b666af5d950258d01"));
    ok("and its nonce",
       hkdf_expand_label(c_hs, "iv", 0, 0, iv, 12) &&
       is_hex(iv, 12, "5bd3c71b836e0b76bb73265f"));

    /* The master secret, and the keys the conversation proper runs under. */
    {
        u8 master[32], c_ap[32], s_ap[32];
        static const u8 th_finished[32] = {
            0x96,0x08,0x10,0x2a,0x0f,0x1c,0xcc,0x6d,0xb6,0x25,0x0b,0x7b,
            0x7e,0x41,0x7b,0x1a,0x00,0x0e,0xaa,0xda,0x3d,0xaa,0xe4,0x77,
            0x7a,0x76,0x86,0xc9,0xff,0x83,0xdf,0x13
        };
        ok("the schedule moves on from the handshake secret",
           tls13_derive_secret(hs, "derived", empty, 32, derived) &&
           is_hex(derived, 32,
           "43de77e0c77713859a944db9db2590b53190a65b3ee2e4f12dd7a0bb7ce254b4"));

        hkdf_extract(derived, 32, zeros, 32, master);
        ok("tls 1.3 master secret", is_hex(master, 32,
           "18df06843d13a08bf2a449844c5f8a478001bc4d4c627984d5a41da8d0402919"));

        ok("the client's application traffic secret",
           tls13_derive_secret(master, "c ap traffic", th_finished, 32, c_ap) &&
           is_hex(c_ap, 32,
           "9e40646ce79a7f9dc05af8889bce6552875afa0b06df0087f792ebb7c17504a5"));
        ok("the server's application traffic secret",
           tls13_derive_secret(master, "s ap traffic", th_finished, 32, s_ap) &&
           is_hex(s_ap, 32,
           "a11af9f05531f856ad47116b45a950328204b4f44bfb6b3a4b4f1f3fcb631643"));
    }
}

/* --- the generator the keys come out of ----------------------------------
 *
 * There is no test that can show bytes are unpredictable; anything checkable
 * about them is checkable by whoever is guessing. What is checkable is that
 * a source was found at all, and that the obvious ways of being broken are
 * not happening: handing out the same block twice, or handing out a pool
 * that was never stirred.
 *
 * The first of those is the one that matters. A generator seeded with
 * nothing produces a perfectly good looking connection that anybody can
 * read, and the only moment it can be caught is here. */
static void test_rng(void) {
    u8 a[64], b[64];

    /* The jitter source is collected in the timer interrupt and is the only
       one an emulated machine has, so it is not there the instant the
       machine boots. Waiting for it is the test: if it never arrives, this
       machine cannot make a key and says so rather than making a bad one. */
    for (int i = 0; i < 400 && !rng_ready(); i++) sleep_ms(10);
    ok("a source of randomness was found", rng_ready());

    /* The timing source counts only if its intervals vary: a steady interval
       passed, so ready meant only that the cycle counter ran. */
    {
        static u64 iv[200];
        for (u32 i = 0; i < 200; i++) iv[i] = 4000000u;
        bool steady = rng_test_judge(iv, 200);
        for (u32 i = 0; i < 200; i++) iv[i] = 4000000u + ((i * 2654435761u) >> 20 & 0x3FF);
        bool varied = rng_test_judge(iv, 200);
        for (u32 i = 0; i < 200; i++) iv[i] = (i & 1) ? 4000000u : 4000001u;
        bool few = rng_test_judge(iv, 60);
        ok("timing that does not vary is not counted as randomness, timing that does is",
           !steady && varied && !few);
    }
    ok("and it says which", rng_sources()[0] && strcmp(rng_sources(), "none") != 0);

    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    rng_bytes(a, sizeof(a));
    rng_bytes(b, sizeof(b));

    {
        bool all_zero = true;
        for (u32 i = 0; i < sizeof(a); i++) if (a[i]) { all_zero = false; break; }
        ok("the bytes are not a block of zeros", !all_zero);
    }

    ok("asking twice does not give the same bytes",
       memcmp(a, b, sizeof(a)) != 0);

    /* A request longer than one hash block is built from several, and each
       has to differ. A counter that does not move gives back the same block
       repeated, which passes every check above. */
    ok("a long request is not one block repeated",
       memcmp(a, a + 32, 32) != 0);
}

/* The same generator reached from ring 3 (SYS_RANDOM), by a program in
 * machine code that asks and checks what it was given, and exits with 100
 * when all of it held or with the number of the first thing that did not:
 * 1, 64 bytes into its stack are 64 bytes; 2, they are not all zeros; 3, a
 * second 64 are not the first again; 4, a buffer in kernel memory is
 * refused; 5, asking for more than RANDOM_CALL_MAX is given that many. Its
 * stack is lowered by 136 KB first, which the last request writes into:
 * pages the program was promised and has not touched are its own. */
static const u8 random_asker[] = {
    0x48, 0x81, 0xEC, 0x00, 0x20, 0x02, 0x00,       /* sub rsp, 0x22000 */
    0xB8, SYS_RANDOM, 0, 0, 0,                      /* mov eax, SYS_RANDOM */
    0x48, 0x89, 0xE3,                               /* mov rbx, rsp */
    0xB9, 0x40, 0, 0, 0,                            /* mov ecx, 64 */
    0xCD, 0x80,                                     /* int 0x80 */
    0x48, 0x83, 0xF8, 0x40,                         /* cmp rax, 64 */
    0x75, 0x71,                                     /* jne fail1 */
    0x31, 0xD2,                                     /* xor edx, edx */
    0x48, 0x89, 0xE6,                               /* mov rsi, rsp */
    0xB9, 0x08, 0, 0, 0,                            /* mov ecx, 8 */
    0x48, 0x0B, 0x16,                               /* 1: or rdx, [rsi] */
    0x48, 0x83, 0xC6, 0x08,                         /* add rsi, 8 */
    0xFF, 0xC9,                                     /* dec ecx */
    0x75, 0xF5,                                     /* jnz 1b */
    0x48, 0x85, 0xD2,                               /* test rdx, rdx */
    0x74, 0x5E,                                     /* jz fail2 */
    0xB8, SYS_RANDOM, 0, 0, 0,                      /* mov eax, SYS_RANDOM */
    0x48, 0x8D, 0x5C, 0x24, 0x40,                   /* lea rbx, [rsp + 64] */
    0xB9, 0x40, 0, 0, 0,                            /* mov ecx, 64 */
    0xCD, 0x80,                                     /* int 0x80 */
    0x48, 0x89, 0xE6,                               /* mov rsi, rsp */
    0x48, 0x8D, 0x7C, 0x24, 0x40,                   /* lea rdi, [rsp + 64] */
    0xB9, 0x40, 0, 0, 0,                            /* mov ecx, 64 */
    0xF3, 0xA6,                                     /* repe cmpsb */
    0x74, 0x43,                                     /* je fail3 */
    0xB8, SYS_RANDOM, 0, 0, 0,                      /* mov eax, SYS_RANDOM */
    0xBB, 0x00, 0x00, 0x10, 0x00,                   /* mov ebx, 0x100000: the kernel */
    0xB9, 0x10, 0, 0, 0,                            /* mov ecx, 16 */
    0xCD, 0x80,                                     /* int 0x80 */
    0x48, 0x83, 0xF8, 0xFF,                         /* cmp rax, -1 */
    0x75, 0x33,                                     /* jne fail4 */
    0xB8, SYS_RANDOM, 0, 0, 0,                      /* mov eax, SYS_RANDOM */
    0x48, 0x89, 0xE3,                               /* mov rbx, rsp */
    0xB9, 0x00, 0x00, 0x02, 0x00,                   /* mov ecx, 0x20000 */
    0xCD, 0x80,                                     /* int 0x80 */
    0x48, 0x3D, 0x00, 0x00, 0x01, 0x00,             /* cmp rax, 0x10000 */
    0x75, 0x23,                                     /* jne fail5 */
    0xBB, 100, 0, 0, 0,                             /* mov ebx, 100 */
    0xEB, 0x21,                                     /* jmp out */
    0xBB, 1, 0, 0, 0, 0xEB, 0x1A,                   /* fail1: mov ebx, 1; jmp out */
    0xBB, 2, 0, 0, 0, 0xEB, 0x13,                   /* fail2 */
    0xBB, 3, 0, 0, 0, 0xEB, 0x0C,                   /* fail3 */
    0xBB, 4, 0, 0, 0, 0xEB, 0x05,                   /* fail4 */
    0xBB, 5, 0, 0, 0,                               /* fail5 */
    0xB8, SYS_EXIT, 0, 0, 0,                        /* out: mov eax, SYS_EXIT */
    0xCD, 0x80,                                     /* int 0x80 */
    0xEB, 0xFE,                                     /* and, in case, stay here */
};

static void test_rng_call(void) {
    /* The cap in the machine code is 0x10000; if the header moves, so must
       this program. */
    ok("a program's call is capped where the program expects", RANDOM_CALL_MAX == 0x10000);
    int pid = user_spawn_flat("selftest-random", random_asker, sizeof(random_asker));
    ok("a program that asks for random bytes can be started", pid > 0);
    if (pid <= 0) return;
    int status = task_wait((u32)pid);
    if (status != 100) kprintf("        it stopped at step %d\n", status);
    ok("a program is given random bytes, never kernel memory, and no more than a call gives",
       status == 100);
}

/* --- the kernel stack this is all running on --------------------------
 *
 * Every check above has run on one kernel stack, and the deepest path
 * through them is the certificate one: a chain walk holds a parsed
 * certificate, which holds a 512 byte modulus, and underneath that the
 * modular exponentiation holds several numbers of that size at once, while
 * every interrupt that lands in the middle of it is pushed on top.
 *
 * This is last on purpose. The stack is painted when the task is made and
 * nothing repaints it, so what is left here is the deepest the whole run
 * ever went rather than the depth at this moment. A margin that has quietly
 * gone to nothing is a thing to find out about here, rather than from a
 * fault in an allocator in some other task some time later.
 *
 * The number is printed either way, because "it still fits" and "it fits
 * with sixty bytes to spare" are not the same report. */
static void test_stack(void) {
    task_t *self = task_current();
    ok("this task can be asked about its own stack", self != 0);
    if (!self) return;

    u32 room = task_stack_headroom(self);
    kprintf("        the deepest this run went left %d bytes of %d spare\n",
            room, TASK_STACK_SIZE);

    /* A quarter of it. Below that, the next thing added to a deep path
       reaches the end, and what is at the end of a kernel stack is the
       heap block header underneath it. */
    ok("and a quarter of it was never needed", room >= TASK_STACK_SIZE / 4);
}

/* --- what the TLS layer does before it has a connection -------------------
 *
 * The handshake itself needs a server, and there is not one here. What can
 * be checked without one is that the refusals happen: a client that sends
 * anything at all before it knows who it is talking to has already lost,
 * whatever it does afterwards. */
static void test_tls(void) {
    u8 buf[16];

    ok("nothing is connected to begin with", !tls_any());

    /* No name means nothing to check a certificate against, which is a
       refusal rather than a connection with the check skipped. */
    /* -1 is not a connection, which is the point: a handshake is asked
       for over a connection that is already open, and there is none. */
    ok("a connection with no host name is refused", !tls_connect(-1, ""));
    ok("and it says why",
       tls_error(-1)[0] && strcmp(tls_error(-1), "no error") != 0);
    ok("and nothing was opened by trying", !tls_any());

    ok("sending on a connection that is not open fails",
       !tls_send(0, "hello", 5));
    ok("and reading from one gives nothing",
       tls_recv(0, buf, sizeof(buf), 0) == 0);

    /* Closing something that was never open is allowed and does nothing,
       because the alternative is every caller checking first. */
    tls_close(0);
    ok("closing a connection that was never open is harmless", !tls_any());

    /* And the sessions are separate, which is the whole of this change: a
       failure on one connection is not an answer about another. */
    ok("a handle out of range is not somebody else's session",
       !tls_active(-1) && !tls_active(TCP_MAX) && !tls_active(TCP_MAX + 99));
    for (int i = 0; i < TCP_MAX; i++)
        ok("every session starts closed", !tls_active(i));
}

/* --- the order the server's encrypted messages must come in ----------------
 *
 * The signature over the handshake is the only message a server cannot make
 * without the site's private key; the chain is public and the finished MAC is
 * keyed from a secret agreed with whoever answered. So a handshake that can
 * reach finished without a signature authenticates nobody. It could, until
 * this rule existed: the loop took the messages in any order, stopped at the
 * first finished, and never asked whether a signature had come. */
static int flight(const u8 *types, u32 n, const char **why) {
    int step = TLS_FLIGHT_START;
    for (u32 i = 0; i < n; i++) {
        step = tls_flight_step(step, types[i], why);
        if (step < 0) return -1;
    }
    return step;
}

/* --- a server that asks to start again ------------------------------------
 *
 * Microsoft's servers, Zillow's and others have no x25519, and answer a hello
 * that offers it with a request to start again with P-256. RFC 8448 traces
 * such a handshake from end to end; its messages are here, as it prints
 * them, and the transcript, which treats the first hello differently once
 * there has been a request, has to come out as the trace's. Then a
 * handshake is run against the trace's server, its two messages giving back
 * our session id, and what was sent and why it stopped are looked at. */
/* RFC 8448 5's first ClientHello (180 bytes) */
static const char HRR_CH1[] =
    "010000b00303b0b1c5a5aa37c5919f2ed1d5c6fff7fcb7849716945a2b8cee92"
    "58a346677b6f000006130113031302010000810000000b000900000673657276"
    "6572ff01000100000a00080006001d00170018003300260024001d0020e8e8e3"
    "f3b93a25ed97a14a7dcacb8a272c6288e585c6484d05262fcad062ad1f002b00"
    "03020304000d0020001e04030503060302030804080508060401050106010201"
    "0402050206020202002d00020101001c00024001";
/* its HelloRetryRequest (176) */
static const char HRR_REQUEST[] =
    "020000ac0303cf21ad74e59a6111be1d8c021e65b891c2a211167abb8c5e079e"
    "09e2c8a8339c001301000084003300020017002c0074007271dcd04bb88bc318"
    "9119398a00000000eefafc76c146b823b096f8aacad365dd0030953f4edf6256"
    "36e5f21bb2e23fcc654b1b5b40318d10d137abcbb87574e36e8a1f025f7dfa5d"
    "6e50781b5eda4aa15b0c8be778257d16aa3030e9e7841dd9e4c0342267e8ca0c"
    "af571fb2b7cff0f934b0002b00020304";
/* its second ClientHello, less the 175 noughts it ends with (512) */
static const char HRR_CH2[] =
    "010001fc0303b0b1c5a5aa37c5919f2ed1d5c6fff7fcb7849716945a2b8cee92"
    "58a346677b6f000006130113031302010001cd0000000b000900000673657276"
    "6572ff01000100000a00080006001d001700180033004700450017004104a6da"
    "7392ec591e17abfd535964b99894d13befb221b3def2ebe3830eac8f01518126"
    "77c4d6d2237e85cf01d6910cfb83954e76ba7352830534159897e8065780002b"
    "0003020304000d0020001e040305030603020308040805080604010501060102"
    "010402050206020202002c0074007271dcd04bb88bc3189119398a00000000ee"
    "fafc76c146b823b096f8aacad365dd0030953f4edf625636e5f21bb2e23fcc65"
    "4b1b5b40318d10d137abcbb87574e36e8a1f025f7dfa5d6e50781b5eda4aa15b"
    "0c8be778257d16aa3030e9e7841dd9e4c0342267e8ca0caf571fb2b7cff0f934"
    "b0002d00020101001c00024001001500af";
/* its ServerHello (123) */
static const char HRR_SH[] =
    "020000770303bb341d847fd789c47c387172dc0c9bf147fccacb5043d86ca4c5"
    "98d3ff571b9800130100004f003300450017004104583e054b7a66672ae020ad"
    "9d2686fcc85b5ad41a134a0f03ee72b893052bd85b4c8de6776f5b04ac07d835"
    "40eab3e3d9c547bc6528c4317d294686093a6cad7d002b00020304";
/* the request as a record, giving back a session id of 32 0x5a bytes */
static const char HRR_REQUEST_REC[] =
    "16030300d0020000cc0303cf21ad74e59a6111be1d8c021e65b891c2a211167a"
    "bb8c5e079e09e2c8a8339c205a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a"
    "5a5a5a5a5a5a5a5a5a5a5a5a1301000084003300020017002c0074007271dcd0"
    "4bb88bc3189119398a00000000eefafc76c146b823b096f8aacad365dd003095"
    "3f4edf625636e5f21bb2e23fcc654b1b5b40318d10d137abcbb87574e36e8a1f"
    "025f7dfa5d6e50781b5eda4aa15b0c8be778257d16aa3030e9e7841dd9e4c034"
    "2267e8ca0caf571fb2b7cff0f934b0002b00020304";
/* and the hello after it */
static const char HRR_SH_REC[] =
    "160303009b020000970303bb341d847fd789c47c387172dc0c9bf147fccacb50"
    "43d86ca4c598d3ff571b98205a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a5a"
    "5a5a5a5a5a5a5a5a5a5a5a5a130100004f003300450017004104583e054b7a66"
    "672ae020ad9d2686fcc85b5ad41a134a0f03ee72b893052bd85b4c8de6776f5b"
    "04ac07d83540eab3e3d9c547bc6528c4317d294686093a6cad7d002b00020304";
/* the cookie in the request */
static const char HRR_COOKIE[] =
    "71dcd04bb88bc3189119398a00000000eefafc76c146b823b096f8aacad365dd"
    "0030953f4edf625636e5f21bb2e23fcc654b1b5b40318d10d137abcbb87574e3"
    "6e8a1f025f7dfa5d6e50781b5eda4aa15b0c8be778257d16aa3030e9e7841dd9"
    "e4c0342267e8ca0caf571fb2b7cff0f934b0";

static u32 hex_into(const char *s, u8 *out) {
    u32 n = (u32)strlen(s) / 2;
    from_hex(s, out, n);
    return n;
}

static int find_bytes(const u8 *hay, u32 n, const u8 *needle, u32 m) {
    for (u32 i = 0; i + m <= n; i++)
        if (memcmp(hay + i, needle, m) == 0) return (int)i;
    return -1;
}

/* Sets the byte `off` past the first place pat appears. */
static bool patch_after(u8 *buf, u32 n, const u8 *pat, u32 m, u32 off, u8 val) {
    int at = find_bytes(buf, n, pat, m);
    if (at < 0) return false;
    buf[at + off] = val;
    return true;
}

static u8 retry_random[128];
static u8 retry_sent[2048];

static bool retry_stops(const u8 *in, u32 n, const char *want) {
    char why[128];
    u32 sent_len = 0;
    bool done = tls_test_connect(retry_random, "server", in, n, retry_sent, sizeof(retry_sent),
                                 &sent_len, why, sizeof(why));
    return !done && strcmp(why, want) == 0;
}

static void test_tls_retry(void) {
    static u8 ch1[180], req[176], rest[512 + 123];
    u8 out[32];
    u32 n1 = hex_into(HRR_CH1, ch1), n2 = hex_into(HRR_REQUEST, req);
    memset(rest, 0, sizeof(rest));
    hex_into(HRR_CH2, rest);
    hex_into(HRR_SH, rest + 512);
    tls_test_restart(ch1, n1, req, n2, rest, sizeof(rest), out);
    ok("the transcript after a request to start again is rfc 8448's",
       n1 == 180 && n2 == 176 && is_hex(out, 32,
       "8aa8e828ec2f8a884fec95a3139de01c15a3daa7ff5bfc3f4bfcc21b438d7bf8"));

    /* The trace's client random, a session id of 0x5a bytes, and the trace's
       x25519 and P-256 keys. */
    from_hex("b0b1c5a5aa37c5919f2ed1d5c6fff7fcb7849716945a2b8cee9258a346677b6f", retry_random, 32);
    memset(retry_random + 32, 0x5a, 32);
    from_hex("0ed02f8e8117efc75ca7ac32aa7e34eda64cdc0ddad154a5e85289f959f63204", retry_random + 64, 32);
    from_hex("ab5473467e19346ceb0a0414e41da21d4d2445bc3025afe97c4e8dc8d513da39", retry_random + 96, 32);

    static u8 in[512], bad[1024];
    u32 nreq = hex_into(HRR_REQUEST_REC, in);
    u32 nin = nreq + hex_into(HRR_SH_REC, in + nreq);

    /* Taken, its share agreed, and on to wait for the encrypted flight that
       the test has no more of. */
    ok("a request to start again with p-256 is answered, and the hello after it taken",
       retry_stops(in, nin, "the connection stopped"));

    u32 sent_len = 0;
    char why[128];
    tls_test_connect(retry_random, "server", in, nin, retry_sent, sizeof(retry_sent),
                     &sent_len, why, sizeof(why));
    const u8 *h1 = retry_sent;
    u32 l1 = sent_len >= 5 ? (((u32)h1[3] << 8) | h1[4]) + 5 : 0;
    const u8 *h2 = retry_sent + l1;
    u32 l2 = sent_len >= l1 + 5 ? (((u32)h2[3] << 8) | h2[4]) + 5 : 0;

    static const u8 groups[] = { 0x00,0x0a,0x00,0x06,0x00,0x04,0x00,0x1d,0x00,0x17 };
    ok("the first hello offers x25519 and p-256",
       l1 && find_bytes(h1, l1, groups, sizeof(groups)) > 0);
    ok("asked, a second hello goes, with the same random and session id",
       l1 && l2 && l1 + l2 == sent_len && h1[5] == 1 && h2[5] == 1 &&
       memcmp(h1 + 11, h2 + 11, 65) == 0);

    u8 share[75];
    static const u8 share_head[10] = { 0x00,0x33,0x00,0x47,0x00,0x45,0x00,0x17,0x00,0x41 };
    memcpy(share, share_head, 10);
    from_hex("04a6da7392ec591e17abfd535964b99894d13befb221b3def2ebe3830eac8f01"
             "51812677c4d6d2237e85cf01d6910cfb83954e76ba7352830534159897e8065780", share + 10, 65);
    ok("carrying only the p-256 share of its key",
       l2 && find_bytes(h2, l2, share, 75) > 0);

    u8 cookie[6 + 114];
    static const u8 cookie_head[6] = { 0x00,0x2c,0x00,0x74,0x00,0x72 };
    memcpy(cookie, cookie_head, 6);
    hex_into(HRR_COOKIE, cookie + 6);
    ok("and the server's cookie, given back as it came",
       l2 && find_bytes(h2, l2, cookie, sizeof(cookie)) > 0);

    /* What is refused. */
    static const u8 want_group[] = { 0x00,0x33,0x00,0x02,0x00 };
    memcpy(bad, in, nin);
    ok("a request for the share the first hello carried is refused",
       patch_after(bad, nreq, want_group, sizeof(want_group), 5, 0x1d) &&
       retry_stops(bad, nin, "the server asked for the key share it was sent"));
    memcpy(bad, in, nin);
    ok("and one for a group not offered",
       patch_after(bad, nreq, want_group, sizeof(want_group), 5, 0x18) &&
       retry_stops(bad, nin, "the server wants a key exchange group this does not have"));

    memcpy(bad, in, nreq);
    memcpy(bad + nreq, in, nreq);
    ok("and a second request to start again",
       retry_stops(bad, 2 * nreq, "the server asked to start again twice"));

    static const u8 cookie_ext[] = { 0x00,0x2c,0x00,0x74 };
    memcpy(bad, in, nin);
    ok("and one that changes nothing, with neither a group nor a cookie",
       patch_after(bad, nreq, want_group, 4, 0, 0xfa) &&
       patch_after(bad, nreq, cookie_ext, 4, 0, 0xfa) &&
       retry_stops(bad, nin, "the server asked to start again and changed nothing"));

    static const u8 sh_share[] = { 0x00,0x33,0x00,0x45,0x00 };
    memcpy(bad, in, nin);
    ok("a hello after it with a share in another group is refused",
       patch_after(bad + nreq, nin - nreq, sh_share, sizeof(sh_share), 5, 0x1d) &&
       retry_stops(bad, nin, "the server chose a key exchange this does not have"));

    memcpy(bad, in, nin);
    bad[nreq + 5 + 4 + 2 + 32 + 1] ^= 1;
    ok("and one giving back another session id",
       retry_stops(bad, nin, "the server answered a hello this did not send"));

    memcpy(bad, in, nin);
    bad[nin - 7] ^= 1;
    ok("and one whose p-256 share is not a point on the curve",
       retry_stops(bad, nin, "the server's key share is not usable"));
}

/* --- TLS 1.2 -----------------------------------------------------------------
 *
 * For the servers that have nothing newer. The PRF against an answer worked
 * out apart from this code (Python's hmac). The record layer against records
 * sealed and opened here as RFC 5288 lays them out, with the GCM the session
 * uses (itself checked against NIST's vectors). And a server's first flight,
 * made by tools outside the kernel (scratch gen12.py: an RSA key, a
 * certificate for "server" signed by itself, an x25519 share signed over the
 * fixed client random), taken as far as the certificate's authority, which
 * no root vouches for, and refused for each fault put into it. A whole 1.2
 * handshake is checked outward, against real servers, by tlscheck. */
/* a TLS 1.2 server's first flight: ServerHello (ECDHE-RSA-AES128-GCM-SHA256,
   extended master secret), its certificate, its x25519 share signed over the client random
   b0b1c5a5..., and ServerHelloDone, a record each (1120 bytes) */
static const char V12_FLIGHT[] =
    "160303005b020000570303404142434445464748494a4b4c4d4e4f5051525354"
    "55565758595a5b5c5d5e5f207777777777777777777777777777777777777777"
    "777777777777777777777777c02f00000fff0100010000170000000b00020100"
    "16030302c10b0002bd0002ba0002b7308202b33082019ba00302010202021234"
    "300d06092a864886f70d01010b05003011310f300d06035504030c0673657276"
    "6572301e170d3230303130313030303030305a170d3439313233313233353935"
    "395a3011310f300d06035504030c0673657276657230820122300d06092a8648"
    "86f70d01010105000382010f003082010a0282010100c55dd7a98020e97e46eb"
    "8eb1c0cca4a9aa7c472ab023dad061ae35a3fe61dab1b292711f5ad6740c0729"
    "75f458bcab13c680a11e16cb10127de67e08a7c25109ee2b5bab225c51926e09"
    "4f383044c3087181e5f90345d70bfe05123662b5b6da795e606aedb7e606aabe"
    "5fa39f1aa258a5cd0798d79cd276f86bcb90645fbe2ec3a816fbee25b0215da4"
    "2eb675d6bc41c9e671bb4616dfd30b00c53b6f785e1ccd8a0aa98ebffbc359a7"
    "9705ab893ee554884a9fa1afc72ea6b5b5f7143d5e9c599861926cdeca78f215"
    "03ed1af6e8befa6dfd9de2f3bce402827cb9fe8d86187f4ec05342d3c0a65e37"
    "f04b7e16cf721f48a693c8d2295295abbf9b1be341710203010001a315301330"
    "110603551d11040a30088206736572766572300d06092a864886f70d01010b05"
    "000382010100a90d3d5a5c0a6d576bbef3952d094f2a5411a810f9dcd9b4e923"
    "a854736e935aef0e8d09cc07b897236470554e5f92c5c93151fd28e4df0e8065"
    "9c491b59542a5c5240a1905a805e856b10280c992a2ba26d7bdbbeacbcfc4cf2"
    "8d686b1c418a31ed09c21bb0e6e8cf993900e41b1a646a377e1f679cce2b2743"
    "188e1b78bac27e38238fb067b2c923041dcf60339c82fd71d3a37c4d7e7d9eaa"
    "4509e5e8ae701bf8c2cce043ffa1cc13f9946f6f145063d6f38bf69eb9d1f46b"
    "542d32613d6d9b905ca8c33fe985bf5ea7a673fbb0656641422d6ea4e2edc403"
    "4c997208fe2abe5261d51c5fa1920fca4b679bd06bbf14350fb5a3a8ceb2cdc5"
    "fc80826ef06b160303012c0c00012803001d2007a37cbc142093c8b755dc1b10"
    "e86cb426374ad16aa853ed0bdfc0b2b86d1c7c040101008fb644394bc75112cc"
    "e2657a29d5d0bb7841277d343bd5834cb7a1f09f4d673f347526cbf6f1185c2c"
    "ee21958025d67ac48d88c7c8ecb4e7e86236725a9e89a2eefa7e4aab407bb3b1"
    "82da487cc787b4572282be4cd5db4b8e1fce17c78e9c207691318bffa2b90095"
    "da96245321066603266c0040448a3630dab5a8de4c85fa450cfa636bd9094227"
    "e3ec90f286f2ff683f8a34b3e4be1f4561ae1ca00434ad3dd0bb6c26db164fb0"
    "e00cd641a2cc7c694157a5c1aef6c1b1d4ddde8d167cf3a01a75fe1351712453"
    "fd10ce22ff5c815600cfbf26558b641648811d26be7f7adcdddac027302630a6"
    "91ddad345d160a56c373954857fb7967a7b5b31662e17616030300040e000000";
/* the TLS 1.2 PRF of 9bbe436b... with "test label" and a0ba9f93..., 100 bytes */
static const char V12_PRF[] =
    "e3f229ba727be17b8d122620557cd453c2aab21d07c3d495329b52d4e61edb5a"
    "6b301791e90d35c9c9a46b4e14baf9af0fa022f7077def17abfd3797c0564bab"
    "4fbc91666e9def9b97fce34f796789baa48082d122ee42c5a72e5a5110fff701"
    "87347b66";

static u32 seal12(const u8 *key, const u8 *iv4, u64 seq, u8 type, const u8 *plain, u32 len, u8 *out) {
    gcm_t g;
    u8 nonce[12], aad[13];
    if (!gcm_init(&g, key, 128)) return 0;
    memcpy(nonce, iv4, 4);
    for (int i = 0; i < 8; i++) nonce[4 + i] = aad[i] = (u8)(seq >> (56 - 8 * i));
    aad[8] = type; aad[9] = 3; aad[10] = 3; aad[11] = (u8)(len >> 8); aad[12] = (u8)len;
    u32 total = 8 + len + GCM_TAG;
    out[0] = type; out[1] = 3; out[2] = 3; out[3] = (u8)(total >> 8); out[4] = (u8)total;
    memcpy(out + 5, nonce + 4, 8);
    memcpy(out + 13, plain, len);
    gcm_seal(&g, nonce, aad, 13, out + 13, len, out + 13 + len);
    return 5 + total;
}

static bool open12_record(const u8 *key, const u8 *iv4, u64 seq, const u8 *rec, u32 n,
                          u8 *plain, u32 *plain_len) {
    gcm_t g;
    u8 nonce[12], aad[13];
    if (n < 5 + 8 + GCM_TAG || !gcm_init(&g, key, 128)) return false;
    u32 len = n - 5 - 8 - GCM_TAG;
    memcpy(nonce, iv4, 4);
    memcpy(nonce + 4, rec + 5, 8);
    for (int i = 0; i < 8; i++) aad[i] = (u8)(seq >> (56 - 8 * i));
    aad[8] = rec[0]; aad[9] = 3; aad[10] = 3; aad[11] = (u8)(len >> 8); aad[12] = (u8)len;
    memcpy(plain, rec + 13, len);
    if (!gcm_open(&g, nonce, aad, 13, plain, len, rec + 13 + len)) return false;
    *plain_len = len;
    return true;
}

/* Where the k-th record of a run of them starts. */
static u32 record_at(const u8 *b, u32 n, int k) {
    u32 o = 0;
    while (k-- > 0 && o + 5 <= n) o += 5 + (((u32)b[o + 3] << 8) | b[o + 4]);
    return o;
}

static u8 v12_random[128];
static u8 v12_sent[2048];

static bool v12_stops(const u8 *in, u32 n, const char *want, u32 *sent_len) {
    char why[128];
    u32 got = 0;
    bool done = tls_test_connect(v12_random, "server", in, n, v12_sent, sizeof(v12_sent), &got, why, sizeof(why));
    if (sent_len) *sent_len = got;
    if (strcmp(why, want) != 0) kprintf("      it said: %s\n", why);
    return !done && strcmp(why, want) == 0;
}

static void test_tls12(void) {
    {
        u8 secret[16], seed[16], out[100];
        from_hex("9bbe436ba940f017b17652849a71db35", secret, 16);
        from_hex("a0ba9f936cda311827a6f796ffd5198c", seed, 16);
        ok("the tls 1.2 prf, against an answer worked out apart from this code",
           tls12_prf(secret, 16, "test label", seed, 16, out, 100) && is_hex(out, 100, V12_PRF));
    }

    /* The record layer, under a key block of 1, 2, ... 40: our key, the
       server's, our four bytes of nonce, the server's. Two records each way,
       so that the second has to carry its number. */
    {
        u8 block[40], in[128], got[32], sent[128], plain[16];
        for (int i = 0; i < 40; i++) block[i] = (u8)(i + 1);
        char why[128];
        u32 sent_len = 0, pl = 0, pl2 = 0;
        u32 n = seal12(block + 16, block + 36, 0, 0x17, (const u8 *)"hello", 5, in);
        n += seal12(block + 16, block + 36, 1, 0x17, (const u8 *)"world", 5, in + n);
        u32 g = tls_test_v12(block, in, n, got, sizeof(got), (const u8 *)"ping", 4,
                             sent, sizeof(sent), &sent_len, why, sizeof(why));
        u32 one = 5 + 8 + 4 + GCM_TAG;
        ok("1.2 records from the server are opened, and ours sealed as rfc 5288 lays them out",
           g == 10 && memcmp(got, "helloworld", 10) == 0 && sent_len == 2 * one &&
           is_hex(sent, 13, "170303001c0000000000000000") &&
           is_hex(sent + one, 13, "170303001c0000000000000001") &&
           open12_record(block, block + 32, 0, sent, one, plain, &pl) && pl == 4 &&
           memcmp(plain, "ping", 4) == 0 &&
           open12_record(block, block + 32, 1, sent + one, one, plain + 4, &pl2) && pl2 == 4 &&
           memcmp(plain + 4, "ping", 4) == 0);

        n = seal12(block + 16, block + 36, 0, 0x17, (const u8 *)"hello", 5, in);
        n += seal12(block + 16, block + 36, 0, 0x17, (const u8 *)"hello", 5, in + n);
        g = tls_test_v12(block, in, n, got, sizeof(got), 0, 0, sent, sizeof(sent), &sent_len, why, sizeof(why));
        ok("a record played a second time does not authenticate",
           g == 5 && strcmp(why, "a record did not authenticate") == 0);

        n = seal12(block + 16, block + 36, 1, 0x17, (const u8 *)"hello", 5, in);
        g = tls_test_v12(block, in, n, got, sizeof(got), 0, 0, sent, sizeof(sent), &sent_len, why, sizeof(why));
        ok("nor one numbered out of turn",
           g == 0 && strcmp(why, "a record did not authenticate") == 0);

        n = seal12(block + 16, block + 36, 0, 0x17, (const u8 *)"hello", 5, in);
        in[0] = 0x16;
        g = tls_test_v12(block, in, n, got, sizeof(got), 0, 0, sent, sizeof(sent), &sent_len, why, sizeof(why));
        ok("nor one whose type was changed on the way",
           g == 0 && strcmp(why, "a record did not authenticate") == 0);
    }

    /* The scripted server. The client random is the one the flight's
       signature is over; the session id is 0x5a bytes. */
    from_hex("b0b1c5a5aa37c5919f2ed1d5c6fff7fcb7849716945a2b8cee9258a346677b6f", v12_random, 32);
    memset(v12_random + 32, 0x5a, 32);
    from_hex("0ed02f8e8117efc75ca7ac32aa7e34eda64cdc0ddad154a5e85289f959f63204", v12_random + 64, 32);
    from_hex("ab5473467e19346ceb0a0414e41da21d4d2445bc3025afe97c4e8dc8d513da39", v12_random + 96, 32);

    static u8 flight[1200], bad[1400];
    u32 nf = hex_into(V12_FLIGHT, flight);
    u32 ske = record_at(flight, nf, 2), shd = record_at(flight, nf, 3);
    u32 ske_last = shd - 1;
    u32 sent_len = 0;

    ok("a 1.2 server's flight is taken as far as its certificate's authority",
       v12_stops(flight, nf, "no trusted authority signed this", &sent_len));
    /* After the hello, only the alert saying why (unknown_ca, in the clear):
       no share of ours, no finished, before the certificate is believed. */
    {
        u32 alert = record_at(v12_sent, sent_len, 1);
        ok("and nothing of ours went after the hello but the alert saying why",
           sent_len > 5 && v12_sent[0] == 0x16 && v12_sent[5] == 1 && alert + 7 == sent_len &&
           is_hex(v12_sent + alert, 7, "15030300020230"));
    }

    memcpy(bad, flight, nf);
    memcpy(bad + 35, "DOWNGRD\x01", 8);
    ok("a 1.3 server talked down to 1.2 is caught by its random",
       v12_stops(bad, nf, "the server can do TLS 1.3 and was made to answer as an older one", 0));

    memcpy(bad, flight, nf);
    bad[10] = 2;
    ok("a server that would answer as 1.1 is refused",
       v12_stops(bad, nf, "the server does not do TLS 1.2 or 1.3", 0));

    memcpy(bad, flight, nf);
    memset(bad + 44, 0x5a, 32);
    ok("and one that would resume a session there never was",
       v12_stops(bad, nf, "the server tried to resume a session this never had", 0));

    memcpy(bad, flight, nf);
    bad[85] = 1;
    ok("and one whose renegotiation extension is not empty",
       v12_stops(bad, nf, "the server's renegotiation extension is not empty", 0));

    memcpy(bad, flight, nf);
    bad[77] = 0x2b;
    ok("an ecdsa suite with an rsa certificate is refused",
       v12_stops(bad, nf, "the server's certificate does not fit the cipher it chose", 0));

    memcpy(bad, flight, nf);
    bad[ske_last] ^= 1;
    ok("a key exchange whose signature is wrong is refused",
       v12_stops(bad, nf, "the server's signature over its key is wrong", 0));

    memcpy(bad, flight, nf);
    bad[ske + 9 + 36] = 0x02;
    ok("and one signed with sha-1, which was not offered",
       v12_stops(bad, nf, "the server signed with something this cannot check", 0));

    memcpy(bad, flight, nf);
    bad[ske + 9 + 2] = 0x18;
    ok("and one in a group not offered",
       v12_stops(bad, nf, "the server chose a key exchange this does not have", 0));

    {
        u32 sh_end = record_at(flight, nf, 1);
        static const u8 change[6] = { 0x14, 3, 3, 0, 1, 1 };
        memcpy(bad, flight, sh_end);
        memcpy(bad + sh_end, change, 6);
        memcpy(bad + sh_end + 6, flight + sh_end, nf - sh_end);
        ok("a change of cipher before ours is refused",
           v12_stops(bad, nf + 6, "the server changed cipher out of turn", 0));
    }

    memcpy(bad, flight, ske);
    memcpy(bad + ske, flight + shd, nf - shd);
    ok("a flight with no key exchange is refused",
       v12_stops(bad, ske + (nf - shd), "the server sent no key exchange", 0));

    {
        u32 nreq = hex_into(HRR_REQUEST_REC, bad);
        u32 sh_end = record_at(flight, nf, 1);
        memcpy(bad + nreq, flight, sh_end);
        ok("and a 1.2 hello after a request to start again",
           v12_stops(bad, nreq + sh_end, "the server asked to start again and then answered as TLS 1.2", 0));
    }
}

static void test_tls_order(void) {
    enum { EXT = 8, CERT = 11, VERIFY = 15, FINISHED = 20 };
    const char *why = 0;

    static const u8 whole[] = { EXT, CERT, VERIFY, FINISHED };
    ok("extensions, certificate, signature, finished is a whole handshake",
       flight(whole, 4, &why) == TLS_FLIGHT_DONE);

    static const u8 unsigned_[] = { EXT, CERT, FINISHED };
    why = 0;
    ok("finished without a signature is refused", flight(unsigned_, 3, &why) < 0);
    ok("and the reason says the key was never proved",
       why && strcmp(why, "the server never proved it holds the certificate's key") == 0);

    static const u8 bare[] = { EXT, FINISHED };
    ok("finished with no certificate at all is refused", flight(bare, 2, &why) < 0);

    static const u8 early[] = { EXT, VERIFY };
    ok("a signature before the certificate is refused", flight(early, 2, &why) < 0);

    static const u8 twice[] = { EXT, CERT, CERT };
    why = 0;
    ok("a second certificate is refused as out of order",
       flight(twice, 3, &why) < 0 &&
       why && strcmp(why, "the server sent its handshake out of order") == 0);

    static const u8 first[] = { CERT };
    ok("a certificate before the extensions is refused", flight(first, 1, &why) < 0);

    ok("nothing is allowed after finished",
       tls_flight_step(TLS_FLIGHT_DONE, FINISHED, &why) < 0);
}

/* --- AES-GCM, the NIST test vectors ---------------------------------- */
static void test_gcm(void) {
    gcm_t g;
    u8 key[16], iv[12], buf[64], tag[16], aad[20];

    /* Case 1: no key, no nonce, nothing to encrypt. It checks the field
       multiplication alone, since there is no data for anything else to go
       wrong in. */
    memset(key, 0, 16);
    memset(iv, 0, 12);
    ok("aes-gcm takes a 128 bit key", gcm_init(&g, key, 128));
    gcm_seal(&g, iv, 0, 0, buf, 0, tag);
    ok("aes-gcm tag over nothing at all", is_hex(tag, 16,
       "58e2fccefa7e3061367f1d57a4e7455a"));

    /* Case 2: one block of zeros. */
    memset(buf, 0, 16);
    gcm_seal(&g, iv, 0, 0, buf, 16, tag);
    ok("aes-gcm encrypts a block of zeros", is_hex(buf, 16,
       "0388dace60b6a392f328c2b971b2fe78"));
    ok("aes-gcm tags a block of zeros", is_hex(tag, 16,
       "ab6e47d42cec13bdf53a67b21257bddf"));

    /* Case 4: a real key, four blocks of data and twenty bytes of header
       that is authenticated but not encrypted, which is the shape TLS uses.
       The last block is partial, which is the case a loop that assumes
       whole blocks gets wrong. */
    from_hex("feffe9928665731c6d6a8f9467308308", key, 16);
    from_hex("cafebabefacedbaddecaf888", iv, 12);
    from_hex("feedfacedeadbeeffeedfacedeadbeefabaddad2", aad, 20);
    from_hex("d9313225f88406e5a55909c5aff5269a"
             "86a7a9531534f7da2e4c303d8a318a72"
             "1c3c0c95956809532fcf0e2449a6b525"
             "b16aedf5aa0de657ba637b39", buf, 60);

    gcm_init(&g, key, 128);
    gcm_seal(&g, iv, aad, 20, buf, 60, tag);
    ok("aes-gcm with a header and a partial last block", is_hex(buf, 60,
       "42831ec2217774244b7221b784d0d49c"
       "e3aa212f2c02a4e035c17e2329aca12e"
       "21d514b25466931c7d8f6a5aac84aa05"
       "1ba30b396a0aac973d58e091"));
    ok("and its tag", is_hex(tag, 16, "5bc94fbc3221a5db94fae95ae7121a47"));

    /* And back again. Encrypting correctly is half of it; the half that
       matters is refusing a message that was changed. */
    ok("aes-gcm opens what it sealed",
       gcm_open(&g, iv, aad, 20, buf, 60, tag)
       && is_hex(buf, 16, "d9313225f88406e5a55909c5aff5269a"));

    gcm_seal(&g, iv, aad, 20, buf, 60, tag);
    buf[7] ^= 1;
    ok("a changed message is refused", !gcm_open(&g, iv, aad, 20, buf, 60, tag));

    gcm_seal(&g, iv, aad, 20, buf, 60, tag);
    tag[0] ^= 1;
    ok("a changed tag is refused", !gcm_open(&g, iv, aad, 20, buf, 60, tag));

    /* The header is authenticated and not encrypted, so changing it has to
       be caught even though not a byte of the message moved. In TLS the
       header carries the length, so this is the check that stops a record
       being claimed to be a different size than it is. */
    gcm_seal(&g, iv, aad, 20, buf, 60, tag);
    aad[3] ^= 1;
    ok("a changed header is refused", !gcm_open(&g, iv, aad, 20, buf, 60, tag));
    aad[3] ^= 1;

    /* A refused message must not leave the decryption lying about. */
    gcm_seal(&g, iv, aad, 20, buf, 60, tag);
    tag[15] ^= 0x80;
    gcm_open(&g, iv, aad, 20, buf, 60, tag);
    bool cleared = true;
    for (int i = 0; i < 60; i++) if (buf[i]) cleared = false;
    ok("and it leaves nothing behind to be used by mistake", cleared);
}

/* --- X25519, RFC 7748 ------------------------------------------------- */
static void test_x25519(void) {
    u8 sk[32], pk[32], got[32];

    /* The two scalar multiplications given in section 5.2. */
    from_hex("a546e36bf0527c9d3b16154b82465edd"
             "62144c0ac1fc5a18506a2244ba449ac4", sk, 32);
    from_hex("e6db6867583030db3594c1a424b15f7c"
             "726624ec26b3353b10a903a6d0ab1c4c", pk, 32);
    ok("x25519, the first vector in rfc 7748",
       x25519(sk, pk, got) && is_hex(got, 32,
       "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"));

    from_hex("4b66e9d4d1b4673c5ad22691957d6af5"
             "c11b6421e0ea01d42ca4169e7918ba0d", sk, 32);
    from_hex("e5210f12786811d3f4b7959d0538ae2c"
             "31dbe7106fc03c3efc4cd549c715a493", pk, 32);
    ok("x25519, the second vector in rfc 7748",
       x25519(sk, pk, got) && is_hex(got, 32,
       "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957"));

    /* The base point vectors from section 6.1: a private key turned into
       the public value that is actually sent, and both sides arriving at
       the same secret, which is the only property that matters. */
    {
        u8 a_priv[32], b_priv[32], a_pub[32], b_pub[32], s1[32], s2[32];

        from_hex("77076d0a7318a57d3c16c17251b26645"
                 "df4c2f87ebc0992ab177fba51db92c2a", a_priv, 32);
        from_hex("5dab087e624a8a4b79e17f8b83800ee6"
                 "6f3bb1292618b6fd1c2f8b27ff88e0eb", b_priv, 32);

        x25519_public(a_priv, a_pub);
        ok("a private key makes the published public value", is_hex(a_pub, 32,
           "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a"));

        x25519_public(b_priv, b_pub);
        ok("and so does the other one", is_hex(b_pub, 32,
           "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f"));

        ok("each side works out the shared secret from the other's public value",
           x25519(a_priv, b_pub, s1) && is_hex(s1, 32,
           "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742"));
        ok("and both arrive at the same one",
           x25519(b_priv, a_pub, s2) && memcmp(s1, s2, 32) == 0);
    }

    /* A peer value of zero drives the answer to zero whatever the private
       key is, which is a peer choosing the key rather than agreeing one.
       Accepting it is the difference between a private connection and one
       that only looks private. */
    {
        u8 zero[32];
        memset(zero, 0, 32);
        from_hex("77076d0a7318a57d3c16c17251b26645"
                 "df4c2f87ebc0992ab177fba51db92c2a", sk, 32);
        ok("a peer value that forces a known secret is refused",
           !x25519(sk, zero, got));

        /* And the other low order points, which do the same thing less
           obviously. */
        u8 one[32];
        memset(one, 0, 32); one[0] = 1;
        ok("and so is the next one", !x25519(sk, one, got));
    }
}

/* --- RSA verification, against signatures made by a real authority ---- */
static void test_rsa(void) {
    static rsa_key_t key;

    /* The root's key, and the intermediate it signed. A 4096 bit modulus,
       which is the size the roots actually use and the one an arithmetic
       bug is most likely to show up at. */
    memcpy(key.n, root_signed_intermediate_mod,
           sizeof(root_signed_intermediate_mod));
    key.n_len = sizeof(root_signed_intermediate_mod);
    key.e = root_signed_intermediate_e;

    ok("a real 4096 bit signature from a certificate authority verifies",
       rsa_verify_pkcs1(&key, root_signed_intermediate_sig,
                        sizeof(root_signed_intermediate_sig),
                        root_signed_intermediate_hash, 32));

    /* One bit of a different message must not. */
    {
        u8 h[32];
        memcpy(h, root_signed_intermediate_hash, 32);
        h[31] ^= 1;
        ok("and it does not verify a different hash",
           !rsa_verify_pkcs1(&key, root_signed_intermediate_sig,
                             sizeof(root_signed_intermediate_sig), h, 32));
    }

    /* Nor must a changed signature. */
    {
        static u8 s[512];
        memcpy(s, root_signed_intermediate_sig,
               sizeof(root_signed_intermediate_sig));
        s[100] ^= 0x40;
        ok("nor a signature with a byte changed",
           !rsa_verify_pkcs1(&key, s, sizeof(root_signed_intermediate_sig),
                             root_signed_intermediate_hash, 32));
    }

    /* The other size, and the other real signature: the intermediate's
       2048 bit key over the leaf for *.google.com. */
    memcpy(key.n, intermediate_signed_leaf_mod,
           sizeof(intermediate_signed_leaf_mod));
    key.n_len = sizeof(intermediate_signed_leaf_mod);
    key.e = intermediate_signed_leaf_e;

    ok("a real 2048 bit signature verifies too",
       rsa_verify_pkcs1(&key, intermediate_signed_leaf_sig,
                        sizeof(intermediate_signed_leaf_sig),
                        intermediate_signed_leaf_hash, 32));

    /* And the right signature under the wrong key does not, which is the
       whole point of a chain: it is not enough that a signature is valid,
       it has to be valid under the key that was supposed to have made it. */
    memcpy(key.n, root_signed_intermediate_mod,
           sizeof(root_signed_intermediate_mod));
    key.n_len = sizeof(root_signed_intermediate_mod);
    ok("and a valid signature under the wrong key does not",
       !rsa_verify_pkcs1(&key, intermediate_signed_leaf_sig,
                         sizeof(intermediate_signed_leaf_sig),
                         intermediate_signed_leaf_hash, 32));

    /* A signature the length of the modulus is required. Short ones are
       where a verifier that left pads without noticing goes wrong. */
    memcpy(key.n, intermediate_signed_leaf_mod,
           sizeof(intermediate_signed_leaf_mod));
    key.n_len = sizeof(intermediate_signed_leaf_mod);
    ok("a signature of the wrong length is refused",
       !rsa_verify_pkcs1(&key, intermediate_signed_leaf_sig, 255,
                         intermediate_signed_leaf_hash, 32));

    /* A signature is a number below the modulus. One that is not is
       either a broken encoder or somebody probing, and either way there is
       nothing to verify. */
    {
        static u8 s[256];
        memcpy(s, intermediate_signed_leaf_mod, sizeof(s));
        ok("a signature not below the modulus is refused",
           !rsa_verify_pkcs1(&key, s, sizeof(s),
                             intermediate_signed_leaf_hash, 32));
        memset(s, 0, sizeof(s));
        ok("and so is one of nothing at all",
           !rsa_verify_pkcs1(&key, s, sizeof(s),
                             intermediate_signed_leaf_hash, 32));
    }
}

/* --- agreeing a key on P-256 ----------------------------------------------
 *
 * Against RFC 8448's trace of a handshake that was asked to start again with
 * P-256: the client's key pair, and the secret it and the server's share
 * make, which is the trace's input to its handshake secret. Each was worked
 * out again apart from this code, in plain affine arithmetic. */
static void test_p256_agree(void) {
    u8 priv[32], pub[65], peer[65], shared[32], spriv[32], spub[65], back[32];
    from_hex("ab5473467e19346ceb0a0414e41da21d4d2445bc3025afe97c4e8dc8d513da39", priv, 32);
    ok("a p-256 key pair, rfc 8448's client's",
       ec_public(EC_P256, priv, 32, pub) && is_hex(pub, 65,
       "04a6da7392ec591e17abfd535964b99894d13befb221b3def2ebe3830eac8f01"
       "51812677c4d6d2237e85cf01d6910cfb83954e76ba7352830534159897e8065780"));

    from_hex("04583e054b7a66672ae020ad9d2686fcc85b5ad41a134a0f03ee72b893052bd8"
             "5b4c8de6776f5b04ac07d83540eab3e3d9c547bc6528c4317d294686093a6cad7d", peer, 65);
    ok("and the secret it agrees with the server's share",
       ec_agree(EC_P256, priv, 32, peer, 65, shared) && is_hex(shared, 32,
       "c142ce13ca11b5c2233652e63ad3d97844f1621fbfb9de69d547dc8fedeabeb4"));

    from_hex("8c510601f9765bfb8ed693449a48989859b5cfa879cb9f5443c41c5ff10634ed", spriv, 32);
    ok("the server's key makes its share, and the same secret from the client's",
       ec_public(EC_P256, spriv, 32, spub) && memcmp(spub, peer, 65) == 0 &&
       ec_agree(EC_P256, spriv, 32, pub, 65, back) && memcmp(back, shared, 32) == 0);

    /* The ends of the range, where the stand-in for k (k + n, or k + 2n) is
       nearest to going wrong: one gives the base point, and the order less
       one its negative. */
    memset(priv, 0, 32); priv[31] = 1;
    ok("a private key of one has the base point for its share",
       ec_public(EC_P256, priv, 32, pub) && is_hex(pub, 65,
       "046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
       "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5"));
    from_hex("ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632550", priv, 32);
    ok("and the order less one has its negative",
       ec_public(EC_P256, priv, 32, pub) && is_hex(pub, 65,
       "046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"
       "b01cbd1c01e58065711814b583f061e9d431cca994cea1313449bf97c840ae0a"));

    memset(priv, 0, 32);
    ok("a private key of nought makes no key", !ec_public(EC_P256, priv, 32, pub));
    from_hex("ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551", priv, 32);
    ok("nor does the order itself", !ec_public(EC_P256, priv, 32, pub));

    from_hex("ab5473467e19346ceb0a0414e41da21d4d2445bc3025afe97c4e8dc8d513da39", priv, 32);
    peer[64] ^= 1;
    ok("a share that is not a point on the curve is refused",
       !ec_agree(EC_P256, priv, 32, peer, 65, shared));
    peer[64] ^= 1;
    peer[0] = 0x02;
    ok("and so is one in the compressed form",
       !ec_agree(EC_P256, priv, 32, peer, 33, shared) && !ec_agree(EC_P256, priv, 32, peer, 65, shared));
    peer[0] = 0x04;
    ok("and one cut short", !ec_agree(EC_P256, priv, 32, peer, 64, shared));
}

/* --- ECDSA on P-256, against a signature a real authority made -------- */
static void test_p256(void) {
    /* The curve arithmetic on its own, against points anybody can look up.
       When a signature check fails these say whether the arithmetic or the
       signature logic is at fault, which is otherwise a long afternoon. */
    {
        u8 k[32], x[32];

        memset(k, 0, 32); k[31] = 1;
        ok("one times the base point is the base point",
           ec_base_x(EC_P256, k, 32, x) && is_hex(x, 32,
           "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"));

        memset(k, 0, 32); k[31] = 2;
        ok("twice the base point is the published doubling",
           ec_base_x(EC_P256, k, 32, x) && is_hex(x, 32,
           "7cf27b188d034f7e8a52380304b51ac3c08969e277f21b35a60b48fc47669978"));

        memset(k, 0, 32); k[31] = 3;
        ok("and three times it",
           ec_base_x(EC_P256, k, 32, x) && is_hex(x, 32,
           "5ecbe4d1a6330a44c8f7ef951d4bf165e6c6b721efada985fb41661bc6e7fd6c"));

        /* The order of the group times the base point is the identity,
           which is the one fact that exercises the whole scalar loop and
           every carry in it. */
        from_hex("ffffffff00000000ffffffffffffffff"
                 "bce6faada7179e84f3b9cac2fc632551", k, 32);
        ok("the order times the base point is the point at infinity",
           !ec_base_x(EC_P256, k, 32, x));
    }

    ok("a real ecdsa signature over p-256 verifies",
       ec_verify(EC_P256, ec_signer_pubkey, 65, ec_signed_leaf_hash, 32,
                   ec_signed_leaf_r, sizeof(ec_signed_leaf_r),
                   ec_signed_leaf_s, sizeof(ec_signed_leaf_s)));

    /* A different message. */
    {
        u8 h[32];
        memcpy(h, ec_signed_leaf_hash, 32);
        h[0] ^= 1;
        ok("and it does not verify a different hash",
           !ec_verify(EC_P256, ec_signer_pubkey, 65, h, 32,
                        ec_signed_leaf_r, sizeof(ec_signed_leaf_r),
                        ec_signed_leaf_s, sizeof(ec_signed_leaf_s)));
    }

    /* Either half of the signature changed. Both halves matter, and a
       verifier that only really uses one of them exists. */
    {
        u8 r[32], s[32];
        memcpy(r, ec_signed_leaf_r, 32);
        memcpy(s, ec_signed_leaf_s, 32);
        r[31] ^= 1;
        ok("nor one with r changed",
           !ec_verify(EC_P256, ec_signer_pubkey, 65, ec_signed_leaf_hash, 32, r, 32,
                        ec_signed_leaf_s, sizeof(ec_signed_leaf_s)));
        memcpy(r, ec_signed_leaf_r, 32);
        s[31] ^= 1;
        ok("nor one with s changed",
           !ec_verify(EC_P256, ec_signer_pubkey, 65, ec_signed_leaf_hash, 32, r, 32, s, 32));
    }

    /* Zero is not a scalar, and a verifier that lets it through accepts
       signatures on anything. */
    {
        u8 zero[32];
        memset(zero, 0, 32);
        ok("a zero r is refused",
           !ec_verify(EC_P256, ec_signer_pubkey, 65, ec_signed_leaf_hash, 32, zero, 32,
                        ec_signed_leaf_s, sizeof(ec_signed_leaf_s)));
        ok("a zero s is refused",
           !ec_verify(EC_P256, ec_signer_pubkey, 65, ec_signed_leaf_hash, 32,
                        ec_signed_leaf_r, sizeof(ec_signed_leaf_r), zero, 32));
    }

    /* A key that is not a point on the curve. Feeding one of those to a
       verifier that does not check is a known way to extract information
       from it, so the check is that the key is rejected outright. */
    {
        u8 bad[65];
        memcpy(bad, ec_signer_pubkey, 65);
        bad[40] ^= 0x20;
        ok("a public key that is not on the curve is refused",
           !ec_verify(EC_P256, bad, 65, ec_signed_leaf_hash, 32,
                        ec_signed_leaf_r, sizeof(ec_signed_leaf_r),
                        ec_signed_leaf_s, sizeof(ec_signed_leaf_s)));

        memcpy(bad, ec_signer_pubkey, 65);
        bad[0] = 0x02;
        ok("and so is a point in a form this does not read",
           !ec_verify(EC_P256, bad, 65, ec_signed_leaf_hash, 32,
                        ec_signed_leaf_r, sizeof(ec_signed_leaf_r),
                        ec_signed_leaf_s, sizeof(ec_signed_leaf_s)));
    }

    /* And the signature under somebody else's key. */
    {
        ok("a valid signature under the wrong key does not verify",
           !ec_verify(EC_P256, ec_signer_pubkey, 65, intermediate_signed_leaf_hash, 32,
                        ec_signed_leaf_r, sizeof(ec_signed_leaf_r),
                        ec_signed_leaf_s, sizeof(ec_signed_leaf_s)));
    }
}

/* --- SHA-384 and SHA-512, FIPS 180-4 ---------------------------------- */
static void test_sha512(void) {
    u8 d[64];

    sha384("abc", 3, d);
    ok("sha-384 of abc", is_hex(d, 48,
       "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded163"
       "1a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7"));

    sha384("", 0, d);
    ok("sha-384 of nothing at all", is_hex(d, 48,
       "38b060a751ac96384cd9327eb1b1e36a21fdb71114be0743"
       "4c0cc7bf63f6e1da274edebfe76f65fbd51ad2f14898b95b"));

    sha512("abc", 3, d);
    ok("sha-512 of abc", is_hex(d, 64,
       "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea2"
       "0a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd"
       "454d4423643ce80e2a9ac94fa54ca49f"));

    /* A message that crosses the block boundary, where the length has to
       go in a block of its own. The block here is a hundred and twenty
       eight bytes and the length field sixteen, which is the pair most
       easily got wrong by analogy with the smaller hash. */
    sha384("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmn"
           "hijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu", 112, d);
    ok("sha-384 of a message that needs a padding block of its own",
       is_hex(d, 48,
       "09330c33f71147e83d192fc782cd1b4753111b173b3b05d2"
       "2fa08086e3b0f712fcc7c71a557e2db966c3e9fa91746039"));
}

/* --- ECDSA over P-384 ------------------------------------------------- */
static void test_p384(void) {
    u8 k[48], x[48];

    memset(k, 0, 48); k[47] = 1;
    ok("one times the p-384 base point is the base point",
       ec_base_x(EC_P384, k, 48, x) && is_hex(x, 48,
       "aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b98"
       "59f741e082542a385502f25dbf55296c3a545e3872760ab7"));

    memset(k, 0, 48); k[47] = 2;
    ok("twice it is the published doubling",
       ec_base_x(EC_P384, k, 48, x) && is_hex(x, 48,
       "08d999057ba3d2d969260045c55b97f089025959a6f434d6"
       "51d207d19fb96e9e4fe0e86ebe0e64f85b96a9c75295df61"));

    from_hex("ffffffffffffffffffffffffffffffffffffffffffffffff"
             "c7634d81f4372ddf581a0db248b0a77aecec196accc52973", k, 48);
    ok("the order times the base point is the point at infinity",
       !ec_base_x(EC_P384, k, 48, x));

    ok("a real ecdsa signature over p-384 verifies",
       ec_verify(EC_P384, p384_signer_pubkey, sizeof(p384_signer_pubkey),
                 p384_signed_hash, sizeof(p384_signed_hash),
                 p384_signed_r, sizeof(p384_signed_r),
                 p384_signed_s, sizeof(p384_signed_s)));

    {
        u8 h[48];
        memcpy(h, p384_signed_hash, 48);
        h[10] ^= 1;
        ok("and not a different hash",
           !ec_verify(EC_P384, p384_signer_pubkey, sizeof(p384_signer_pubkey),
                      h, 48, p384_signed_r, sizeof(p384_signed_r),
                      p384_signed_s, sizeof(p384_signed_s)));
    }

    /* A p-384 key handed to the p-256 code must be refused on its length
       rather than half read. */
    ok("a key for the other curve is refused",
       !ec_verify(EC_P256, p384_signer_pubkey, sizeof(p384_signer_pubkey),
                  p384_signed_hash, 32,
                  p384_signed_r, sizeof(p384_signed_r),
                  p384_signed_s, sizeof(p384_signed_s)));
}

/* --- certificates, and chains of them --------------------------------- */
static void test_x509(void) {
    static x509_t leaf, mid, root;

    ok("the leaf certificate parses",
       x509_parse(test_cert0, sizeof(test_cert0), &leaf));
    ok("the intermediate parses",
       x509_parse(test_cert1, sizeof(test_cert1), &mid));
    ok("and the one above it",
       x509_parse(test_cert2, sizeof(test_cert2), &root));

    ok("the leaf carries an elliptic key on p-256",
       leaf.key_type == X509_KEY_EC && leaf.curve == EC_P256 && leaf.ec_len == 65);
    ok("the intermediate carries a 2048 bit rsa key",
       mid.key_type == X509_KEY_RSA && mid.rsa.n_len == 256 && mid.rsa.e == 65537);
    ok("and the one above it a 4096 bit one",
       root.key_type == X509_KEY_RSA && root.rsa.n_len == 512);

    /* Who may sign. A leaf that could sign other certificates would let
       anybody with a certificate for one site issue one for another. */
    ok("the leaf is not allowed to sign certificates",
       leaf.has_basic_constraints && !leaf.is_ca);
    ok("the intermediate is", mid.has_basic_constraints && mid.is_ca);

    /* The names line up the way a chain requires. */
    ok("the leaf's issuer is the intermediate's subject",
       leaf.issuer_len == mid.subject_len &&
       memcmp(leaf.issuer, mid.subject, leaf.issuer_len) == 0);

    /* The signatures themselves, which is what the chain is for. */
    ok("the intermediate signed the leaf", x509_signed_by(&leaf, &mid));
    ok("and the one above signed the intermediate", x509_signed_by(&mid, &root));
    ok("but the leaf was not signed by the top one",
       !x509_signed_by(&leaf, &root));

    /* The dates were read, not invented. */
    ok("the leaf's validity was read",
       leaf.not_before > 20200000000000ULL && leaf.not_after > leaf.not_before);

    /* --- which host a certificate is for ------------------------------- */

    ok("a certificate for *.google.com is for www.google.com",
       x509_host_matches(&leaf, "www.google.com"));
    ok("and the match ignores case",
       x509_host_matches(&leaf, "WWW.Google.COM"));
    ok("a wildcard covers one label and not two",
       !x509_host_matches(&leaf, "a.b.google.com"));
    ok("and it is not the bare domain",
       !x509_host_matches(&leaf, "nonesuch.example.org"));
    ok("a certificate is not for a site it does not name",
       !x509_host_matches(&leaf, "example.com"));
    ok("nor for a name that merely ends the same way",
       !x509_host_matches(&leaf, "www.google.com.evil.example"));
    ok("nor for nothing at all", !x509_host_matches(&leaf, ""));

    /* --- the whole chain ------------------------------------------------ */
    {
        const u8 *ders[3] = { test_cert0, test_cert1, test_cert2 };
        u32 lens[3] = { sizeof(test_cert0), sizeof(test_cert1),
                        sizeof(test_cert2) };

        /* A fixed moment inside the leaf's validity, so this check does not
           start failing on a particular day in the future for a reason that
           has nothing to do with the code. */
        u64 when = 20261001000000ULL;

        ok("a real chain verifies to an authority this machine trusts",
           x509_verify_chain(ders, lens, 3, "www.google.com", when) == X509_OK);

        ok("the same chain is refused for a different host",
           x509_verify_chain(ders, lens, 3, "www.example.com", when)
           == X509_WRONG_NAME);

        ok("and refused before it was issued",
           x509_verify_chain(ders, lens, 3, "www.google.com",
                             20200101000000ULL) == X509_NOT_YET_VALID);
        ok("and after it expired",
           x509_verify_chain(ders, lens, 3, "www.google.com",
                             20300101000000ULL) == X509_EXPIRED);

        /* One byte of the signed part changed. The signature is over these
           bytes, so this must be caught by arithmetic rather than by
           anything noticing the value looks wrong. */
        {
            static u8 tampered[sizeof(test_cert0)];
            memcpy(tampered, test_cert0, sizeof(test_cert0));
            /* Inside the validity dates, which is the interesting place to
               change: it is a field the chain is supposed to protect. */
            tampered[110] = tampered[110] == '5' ? '6' : '5';
            const u8 *bad[3] = { tampered, test_cert1, test_cert2 };
            ok("a chain with one byte of the leaf altered is refused",
               x509_verify_chain(bad, lens, 3, "www.google.com", when)
               != X509_OK);
        }

        /* The chain without its top certificate, which is what a server
           normally sends: the root is expected to be in the store already,
           so leaving it out is the ordinary case rather than a short chain.
           This used to expect a refusal, because the store did not hold the
           anchor this intermediate leads to -- it does now, and expecting
           the old answer would be a check asserting that https is broken. */
        {
            u32 two[2] = { sizeof(test_cert0), sizeof(test_cert1) };
            ok("a chain whose root is in the store rather than sent verifies",
               x509_verify_chain(ders, two, 2, "www.google.com", when)
               == X509_OK);
        }

        /* And a chain of just the leaf. */
        {
            u32 one[1] = { sizeof(test_cert0) };
            ok("a lone leaf certificate proves nothing",
               x509_verify_chain(ders, one, 1, "www.google.com", when)
               != X509_OK);
        }

        /* The top of what was sent, a copy of a root the store trusts, past
           its own expiry. google.com sends GTS Root R1 cross-signed by
           GlobalSign, and that copy runs out in January 2028 while the root
           goes on for another decade. The store's copy is what is trusted, so
           the served one's dates are nothing to the chain. Bytes 154 and 155
           are the tens and units of its expiry year. */
        {
            static u8 old_root[sizeof(test_cert2)];
            memcpy(old_root, test_cert2, sizeof(test_cert2));
            old_root[154] = '2';
            old_root[155] = '5';
            const u8 *with_old[3] = { test_cert0, test_cert1, old_root };
            ok("an expired copy of a trusted root at the top does not fail the chain",
               x509_verify_chain(with_old, lens, 3, "www.google.com", when) == X509_OK);

            /* An intermediate is not a root, and its dates still count. */
            static u8 old_mid[sizeof(test_cert1)];
            memcpy(old_mid, test_cert1, sizeof(test_cert1));
            old_mid[138] = '2';
            old_mid[139] = '5';
            const u8 *with_old_mid[3] = { test_cert0, old_mid, test_cert2 };
            ok("but an expired intermediate still does",
               x509_verify_chain(with_old_mid, lens, 3, "www.google.com", when)
               == X509_EXPIRED);
        }

        /* A certificate the chain does not need and this code cannot read,
           left in by the server: it failed the whole connection. Only the
           leaf has to be readable; one the chain does need still fails it. */
        {
            static const u8 junk[] = { 0x30, 0x06, 0x02, 0x01, 0x05, 0x04, 0x01, 0x00 };
            const u8 *extra[4] = { test_cert0, junk, test_cert1, test_cert2 };
            u32 extra_lens[4] = { sizeof(test_cert0), sizeof(junk),
                                  sizeof(test_cert1), sizeof(test_cert2) };
            ok("a certificate the chain does not need and cannot be read does not fail it",
               x509_verify_chain(extra, extra_lens, 4, "www.google.com", when) == X509_OK);

            const u8 *no_mid[3] = { test_cert0, junk, test_cert2 };
            u32 no_mid_lens[3] = { sizeof(test_cert0), sizeof(junk), sizeof(test_cert2) };
            ok("but an intermediate that cannot be read still fails it, saying so",
               x509_verify_chain(no_mid, no_mid_lens, 3, "www.google.com", when)
               == X509_BAD_PARSE);

            const u8 *no_leaf[3] = { junk, test_cert1, test_cert2 };
            u32 no_leaf_lens[3] = { sizeof(junk), sizeof(test_cert1), sizeof(test_cert2) };
            ok("and so does a leaf that cannot be read",
               x509_verify_chain(no_leaf, no_leaf_lens, 3, "www.google.com", when)
               == X509_BAD_PARSE);
        }
    }

    /* --- a digest other than SHA-256 ------------------------------------
     *
     * A chain is not all one hash. The authority at the top signs with what
     * it chose, and SHA-384 over RSA is ordinary there. This checked only
     * SHA-256 once, and refused those chains with "a signature in the chain
     * is wrong", which is the same thing it says about a forgery. */
    {
        static x509_t r46, r3;
        const u8 *root = 0; u32 root_len = 0;

        ok("a certificate signed with sha-384 parses",
           x509_parse(test_cert_sha384, sizeof(test_cert_sha384), &r46));
        ok("and its algorithm is read as rsa with sha-384",
           r46.sig_alg == X509_SIG_RSA_SHA384);
        ok("its issuer is one this machine trusts",
           roots_find(r46.issuer, r46.issuer_len, &root, &root_len));

        if (root && x509_parse(root, root_len, &r3)) {
            ok("and the sha-384 signature over it checks out",
               x509_signed_by(&r46, &r3));

            /* The same certificate with one byte of the signed part moved.
               Supporting a digest is not worth much if it accepts anything
               hashed with it. */
            static u8 bent[sizeof(test_cert_sha384)];
            memcpy(bent, test_cert_sha384, sizeof(bent));
            bent[200] = (u8)(bent[200] ^ 0x01);
            static x509_t bad;
            ok("while one byte of it altered does not",
               !x509_parse(bent, sizeof(bent), &bad) || !x509_signed_by(&bad, &r3));
        } else {
            ok("and the sha-384 signature over it checks out", false);
            ok("while one byte of it altered does not", false);
        }
    }

    /* --- the parser against input that is not a certificate ------------- */
    {
        static x509_t junk;
        u8 empty[1] = { 0 };
        ok("nothing at all is not a certificate", !x509_parse(empty, 0, &junk));
        ok("one byte is not a certificate", !x509_parse(empty, 1, &junk));

        /* A truncated certificate: every length inside it now points past
           the end, which is the case a parser that trusts its lengths walks
           straight off. */
        for (u32 cut = 1; cut < 64; cut++) {
            if (x509_parse(test_cert0, sizeof(test_cert0) - cut * 17, &junk)) {
                ok("a truncated certificate is refused", false);
                break;
            }
            if (cut == 63) ok("a truncated certificate is refused", true);
        }

        /* A length claiming more than the buffer holds. */
        {
            static u8 lying[64];
            memcpy(lying, test_cert0, sizeof(lying));
            lying[2] = 0xff;             /* the outer length, made enormous */
            lying[3] = 0xff;
            ok("a certificate whose length runs past its own end is refused",
               !x509_parse(lying, sizeof(lying), &junk));
        }
    }

    /* --- the trust store ------------------------------------------------ */
    ok("there are trusted authorities to check against", roots_count() > 10);
    {
        const u8 *found; u32 found_len;
        ok("an authority nobody has heard of is not trusted",
           !roots_find((const u8 *)"not a name", 10, &found, &found_len));

        /* One the store does hold, asked for by its own name.
         *
           Taken from the store rather than from the captured chain above.
           That chain's root is a certificate authority which has since been
           retired and is no longer in any current store, so asking for it
           by name was a check that the store was out of date -- and it
           passed for as long as it was. */
        const root_t *any = roots_at(0);
        ok("and one the store does hold is found by its name",
           any && roots_find(any->der + any->sub_off, any->sub_len,
                             &found, &found_len));

        /* Every one of them, so a store with a wrong offset in it is not
           hidden by the first entry happening to be right. */
        u32 missing = 0;
        for (u32 r = 0; r < roots_count(); r++) {
            const root_t *e = roots_at(r);
            if (!e) { missing++; continue; }
            if (!roots_find(e->der + e->sub_off, e->sub_len, &found, &found_len))
                missing++;
        }
        ok("and so is every other one", missing == 0);
    }
}

static void test_crypto(void) {
    u8 d[32];

    /* --- SHA-1, FIPS 180-1 ------------------------------------------------ */
    sha1("abc", 3, d);
    ok("sha-1 of abc", is_hex(d, 20, "a9993e364706816aba3e25717850c26c9cd0d89d"));

    sha1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, d);
    ok("sha-1 of a message that spans two blocks",
       is_hex(d, 20, "84983e441c3bd26ebaae4aa1f95129e5e54670f1"));

    /* A million bytes, which is the one that exercises the length counter
       past anything a single block can hold. */
    {
        sha1_t s;
        sha1_init(&s);
        for (int i = 0; i < 1000; i++) {
            char chunk[1000];
            for (int j = 0; j < 1000; j++) chunk[j] = 'a';
            sha1_update(&s, chunk, 1000);
        }
        sha1_final(&s, d);
        ok("sha-1 of a million letters",
           is_hex(d, 20, "34aa973cd4c4daa4f61eeb2bdbad27316534016f"));
    }

    ok("sha-1 of nothing at all",
       (sha1("", 0, d), is_hex(d, 20,
                               "da39a3ee5e6b4b0d3255bfef95601890afd80709")));

    /* --- HMAC-SHA1, RFC 2202 --------------------------------------------- */
    {
        u8 key[80];
        for (int i = 0; i < 20; i++) key[i] = 0x0B;
        hmac_sha1(key, 20, (const u8 *)"Hi There", 8, d);
        ok("hmac-sha1, the first published case",
           is_hex(d, 20, "b617318655057264e28bc0b6fb378c8ef146be00"));

        hmac_sha1((const u8 *)"Jefe", 4,
                  (const u8 *)"what do ya want for nothing?", 28, d);
        ok("hmac-sha1 with a short key",
           is_hex(d, 20, "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79"));

        /* Longer than a block, so the key is replaced by its own hash. */
        for (int i = 0; i < 80; i++) key[i] = 0xAA;
        hmac_sha1(key, 80,
                  (const u8 *)"Test Using Larger Than Block-Size Key - "
                              "Hash Key First", 54, d);
        ok("hmac-sha1 with a key longer than a block",
           is_hex(d, 20, "aa4ae5e15272d00e95705637ce8a3b55ed402112"));
    }

    /* --- PBKDF2-HMAC-SHA1, RFC 6070 --------------------------------------- */
    pbkdf2_sha1("password", (const u8 *)"salt", 4, 1, d, 20);
    ok("pbkdf2 with one round",
       is_hex(d, 20, "0c60c80f961f0e71f3a9b524af6012062fe037a6"));

    pbkdf2_sha1("password", (const u8 *)"salt", 4, 2, d, 20);
    ok("pbkdf2 with two, which is where the folding starts to matter",
       is_hex(d, 20, "ea6c014dc72d6f8ccd1ed92ace1d41f0d8de8957"));

    pbkdf2_sha1("password", (const u8 *)"salt", 4, 4096, d, 20);
    ok("pbkdf2 with four thousand",
       is_hex(d, 20, "4b007901b765489abead49d926f721d065a429c1"));

    /* --- and the same thing as a wireless key, IEEE 802.11i annex H ------- */
    /* The salt is the network's name, which is why the same password on two
       networks is two different keys. */
    pbkdf2_sha1("password", (const u8 *)"IEEE", 4, 4096, d, 32);
    ok("the published wpa key for password on IEEE",
       is_hex(d, 32, "f42c6fc52df0ebef9ebb4b90b38a5f90"
                     "2e83fe1b135a70e23aed762e9710a12e"));

    pbkdf2_sha1("ThisIsAPassword", (const u8 *)"ThisIsASSID", 11, 4096, d, 32);
    ok("and the second one, which uses both blocks",
       is_hex(d, 32, "0dc0d6eb90555ed6419756b9a15ec3e3"
                     "209b63df707dd508d14581f8982721af"));

    /* --- AES, FIPS-197 ---------------------------------------------------- */
    {
        u8 key[32], in[16], out[16], back[16];
        aes_t a;

        from_hex("000102030405060708090a0b0c0d0e0f", key, 16);
        from_hex("00112233445566778899aabbccddeeff", in, 16);

        ok("a 128 bit key is accepted", aes_set_key(&a, key, 128));
        aes_encrypt_block(&a, in, out);
        ok("aes-128 encrypts the published block",
           is_hex(out, 16, "69c4e0d86a7b0430d8cdb78070b4c55a"));

        aes_decrypt_block(&a, out, back);
        ok("and decrypts it back", is_hex(back, 16,
                                          "00112233445566778899aabbccddeeff"));

        from_hex("000102030405060708090a0b0c0d0e0f"
                 "101112131415161718191a1b1c1d1e1f", key, 32);
        ok("a 256 bit key is accepted", aes_set_key(&a, key, 256));
        aes_encrypt_block(&a, in, out);
        ok("aes-256 encrypts the published block",
           is_hex(out, 16, "8ea2b7ca516745bfeafc49904b496089"));

        ok("and a key of a size that does not exist is refused",
           !aes_set_key(&a, key, 192));
    }

    /* --- unwrapping a key, RFC 3394 --------------------------------------- */
    {
        u8 kek[16], wrapped[24], out[16];
        from_hex("000102030405060708090A0B0C0D0E0F", kek, 16);
        from_hex("1FA68B0A8112B447AEF34BD8FB5A7B829D3E862371D2CFE5",
                 wrapped, 24);

        ok("a wrapped key comes out", aes_unwrap_key(kek, 128, wrapped, 24, out));
        ok("and is the key that went in",
           is_hex(out, 16, "00112233445566778899AABBCCDDEEFF"));

        /* One bit wrong anywhere and it has to say so, because this is the
           only thing standing between a wrong password and a wrong key
           being used as though it were right. */
        wrapped[5] ^= 0x01;
        ok("a wrapped key with a bit changed is refused",
           !aes_unwrap_key(kek, 128, wrapped, 24, out));
        wrapped[5] ^= 0x01;

        kek[0] ^= 0x80;
        ok("and so is the right key under the wrong one",
           !aes_unwrap_key(kek, 128, wrapped, 24, out));
        kek[0] ^= 0x80;

        /* Wrapping, as an access point sends the group key: the same
           vector the other way. */
        u8 key[16], made[24];
        from_hex("00112233445566778899AABBCCDDEEFF", key, 16);
        ok("a key wrapped is RFC 3394's wrapped key", aes_wrap_key(kek, 128, key, 16, made) &&
           is_hex(made, 24, "1FA68B0A8112B447AEF34BD8FB5A7B829D3E862371D2CFE5"));
    }
}

/* --- joining a protected network ------------------------------------------
 *
 * The published answers run out here. There are test vectors for the key a
 * password turns into and there is no widely published one for the rest of
 * the derivation, so these check two other things instead.
 *
 * First, that the expansion is assembled the way the standard describes it,
 * by composing the same HMAC calls in the check and requiring the same
 * bytes. That is not circular: HMAC itself is pinned to RFC 2202 above, and
 * what is in question here is whether the label, the zero byte, the data
 * and the counter go in in that order, which is exactly where these go
 * wrong.
 *
 * Second, the properties the standard requires, which are stronger than any
 * single vector: that both ends sorting the same pair arrive at the same
 * key however it reached them, and that anything else changing changes it.
 */
/* CCMP (ccmp.h): RFC 3610's packet vectors that use CCMP's parameters (an
 * eight byte MIC, a thirteen byte nonce) for the CCM underneath, and the
 * standard's own CCMP test frame (IEEE 802.11-2016 M.6.4) for the header,
 * nonce and AAD around it; then the frame decrypted again, and refused when
 * any byte of it has changed. */
static void test_ccmp(void) {
    static const struct { u8 key[16], nonce[13]; u32 hdr, len; u8 in[33], out[41]; } V[] = {
        { /* #1 */ { 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xce, 0xcf },
          { 0x00, 0x00, 0x00, 0x03, 0x02, 0x01, 0x00, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5 }, 8, 31,
          { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e },
          { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x58, 0x8c, 0x97, 0x9a, 0x61, 0xc6, 0x63, 0xd2, 0xf0, 0x66, 0xd0, 0xc2, 0xc0, 0xf9, 0x89, 0x80, 0x6d, 0x5f, 0x6b, 0x61, 0xda, 0xc3, 0x84, 0x17, 0xe8, 0xd1, 0x2c, 0xfd, 0xf9, 0x26, 0xe0 } },
        { /* #2 */ { 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xce, 0xcf },
          { 0x00, 0x00, 0x00, 0x04, 0x03, 0x02, 0x01, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5 }, 8, 32,
          { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f },
          { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x72, 0xc9, 0x1a, 0x36, 0xe1, 0x35, 0xf8, 0xcf, 0x29, 0x1c, 0xa8, 0x94, 0x08, 0x5c, 0x87, 0xe3, 0xcc, 0x15, 0xc4, 0x39, 0xc9, 0xe4, 0x3a, 0x3b, 0xa0, 0x91, 0xd5, 0x6e, 0x10, 0x40, 0x09, 0x16, 0x11 } },
        { /* #3 */ { 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xce, 0xcf },
          { 0x00, 0x00, 0x00, 0x05, 0x04, 0x03, 0x02, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5 }, 8, 33,
          { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20 },
          { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x51, 0xb1, 0xe5, 0xf4, 0x4a, 0x19, 0x7d, 0x1d, 0xa4, 0x6b, 0x0f, 0x8e, 0x2d, 0x28, 0x2a, 0xe8, 0x71, 0xe8, 0x38, 0xbb, 0x64, 0xda, 0x85, 0x96, 0x57, 0x4a, 0xda, 0xa7, 0x6f, 0xbd, 0x9f, 0xb0, 0xc5 } },
        { /* #4 */ { 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xce, 0xcf },
          { 0x00, 0x00, 0x00, 0x06, 0x05, 0x04, 0x03, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5 }, 12, 31,
          { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e },
          { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0xa2, 0x8c, 0x68, 0x65, 0x93, 0x9a, 0x9a, 0x79, 0xfa, 0xaa, 0x5c, 0x4c, 0x2a, 0x9d, 0x4a, 0x91, 0xcd, 0xac, 0x8c, 0x96, 0xc8, 0x61, 0xb9, 0xc9, 0xe6, 0x1e, 0xf1, 0x12 } },
        { /* #13 */ { 0xd7, 0x82, 0x8d, 0x13, 0xb2, 0xb0, 0xbd, 0xc3, 0x25, 0xa7, 0x62, 0x36, 0xdf, 0x93, 0xcc, 0x6b },
          { 0x00, 0x41, 0x2b, 0x4e, 0xa9, 0xcd, 0xbe, 0x3c, 0x96, 0x96, 0x76, 0x6c, 0xfa }, 8, 31,
          { 0x0b, 0xe1, 0xa8, 0x8b, 0xac, 0xe0, 0x18, 0xb1, 0x08, 0xe8, 0xcf, 0x97, 0xd8, 0x20, 0xea, 0x25, 0x84, 0x60, 0xe9, 0x6a, 0xd9, 0xcf, 0x52, 0x89, 0x05, 0x4d, 0x89, 0x5c, 0xea, 0xc4, 0x7c },
          { 0x0b, 0xe1, 0xa8, 0x8b, 0xac, 0xe0, 0x18, 0xb1, 0x4c, 0xb9, 0x7f, 0x86, 0xa2, 0xa4, 0x68, 0x9a, 0x87, 0x79, 0x47, 0xab, 0x80, 0x91, 0xef, 0x53, 0x86, 0xa6, 0xff, 0xbd, 0xd0, 0x80, 0xf8, 0xe7, 0x8c, 0xf7, 0xcb, 0x0c, 0xdd, 0xd7, 0xb3 } },
    };
    int all = 1, back = 1, refused = 1;
    for (u32 v = 0; v < sizeof(V) / sizeof(V[0]); v++) {
        aes_t a;
        aes_set_key(&a, V[v].key, 128);
        u8 ct[40], mic[8], pt[40];
        u32 m = V[v].len - V[v].hdr;
        ccm_encrypt(&a, V[v].nonce, V[v].in, V[v].hdr, V[v].in + V[v].hdr, m, ct, mic);
        if (memcmp(ct, V[v].out + V[v].hdr, m) || memcmp(mic, V[v].out + V[v].len, 8)) all = 0;
        if (!ccm_decrypt(&a, V[v].nonce, V[v].in, V[v].hdr, V[v].out + V[v].hdr, m, pt, V[v].out + V[v].len) ||
            memcmp(pt, V[v].in + V[v].hdr, m)) back = 0;
        u8 bad[40];
        memcpy(bad, V[v].out + V[v].hdr, m);
        bad[m / 2] ^= 1;
        if (ccm_decrypt(&a, V[v].nonce, V[v].in, V[v].hdr, bad, m, pt, V[v].out + V[v].len)) refused = 0;
    }
    ok("CCM matches RFC 3610's packet vectors with CCMP's parameters", all);
    ok("and decrypts them back", back);
    ok("and refuses one with a byte changed", refused);

    /* The standard's frame: a data frame, retry set, to no DS. */
    static const u8 tkb[16] = { 0xc9, 0x7c, 0x1f, 0x67, 0xce, 0x37, 0x11, 0x85,
                                0x51, 0x4a, 0x8a, 0x19, 0xf2, 0xbd, 0xd5, 0x2f };
    static const u8 hdr[24] = { 0x08, 0x48, 0xc3, 0x2c, 0x0f, 0xd2, 0xe1, 0x28, 0xa5, 0x7c, 0x50, 0x30,
                                0xf1, 0x84, 0x44, 0x08, 0xab, 0xae, 0xa5, 0xb8, 0xfc, 0xba, 0x80, 0x33 };
    static const u8 plain[20] = { 0xf8, 0xba, 0x1a, 0x55, 0xd0, 0x2f, 0x85, 0xae, 0x96, 0x7b,
                                  0xb6, 0x2f, 0xb6, 0xcd, 0xa8, 0xeb, 0x7e, 0x78, 0xa0, 0x50 };
    static const u8 want[60] = {
        0x08, 0x48, 0xc3, 0x2c, 0x0f, 0xd2, 0xe1, 0x28, 0xa5, 0x7c, 0x50, 0x30, 0xf1, 0x84, 0x44, 0x08,
        0xab, 0xae, 0xa5, 0xb8, 0xfc, 0xba, 0x80, 0x33, 0x0c, 0xe7, 0x00, 0x20, 0x76, 0x97, 0x03, 0xb5,
        0xf3, 0xd0, 0xa2, 0xfe, 0x9a, 0x3d, 0xbf, 0x23, 0x42, 0xa6, 0x43, 0xe4, 0x32, 0x46, 0xe8, 0x0c,
        0x3c, 0x04, 0xd0, 0x19, 0x78, 0x45, 0xce, 0x0b, 0x16, 0xf9, 0x76, 0x23 };
    aes_t tk;
    aes_set_key(&tk, tkb, 128);
    u8 frame[64];
    u32 n = ccmp_encrypt(&tk, 0xB5039776E70CULL, 0, hdr, 24, plain, 20, frame);
    ok("a frame encrypted is the standard's CCMP test frame, byte for byte", n == 60 && !memcmp(frame, want, 60));
    u8 body[32];
    u64 pn = 0;
    int got = ccmp_decrypt(&tk, want, 60, ccmp_hdr_len(want, 60), body, &pn);
    ok("and the standard's frame decrypts to its words, with its packet number",
       got == 20 && !memcmp(body, plain, 20) && pn == 0xB5039776E70CULL);
    /* Changing a byte the AAD covers (an address) is as fatal as changing
       the words; a retry bit, which it takes out, is not. */
    u8 bent[60];
    memcpy(bent, want, 60);
    bent[5] ^= 0x01;
    ok("a frame with an address changed is refused", ccmp_decrypt(&tk, bent, 60, 24, body, &pn) < 0);
    memcpy(bent, want, 60);
    bent[1] &= (u8)~0x08;
    ok("one sent again without its retry bit still decrypts", ccmp_decrypt(&tk, bent, 60, 24, body, &pn) == 20);
    u8 qos[26 + 8 + 20 + 8], qhdr[26];
    memcpy(qhdr, hdr, 24);
    qhdr[0] = 0x88;                               /* a QoS data frame, priority 5 */
    qhdr[24] = 5;
    qhdr[25] = 0;
    n = ccmp_encrypt(&tk, 7, 1, qhdr, 26, plain, 20, qos);
    ok("a QoS frame's header is 26 bytes and goes round, priority and key id kept",
       ccmp_hdr_len(qos, n) == 26 && ccmp_decrypt(&tk, qos, n, 26, body, &pn) == 20 && pn == 7 &&
       !memcmp(body, plain, 20) && (qos[26 + 3] >> 6) == 1);
}

/* The station (wlan.h) joining the simulated access point (wlansim.c):
 * found by a scan, refused with the wrong password, joined with the right
 * one, and then ARP and ping both ways under CCMP, a frame to everyone under
 * the group key, a frame sent twice and one bent dropped, and being sent
 * away told. Driven by hand: the access point's frames are delivered and the
 * station's clock moved on a poll at a time. */
static bool contains(const char *hay, const char *needle);
static u8 wlan_got[1600];
static u32 wlan_got_len;
static int wlan_got_n;
static void wlan_take(const u8 *eth, u32 len) {
    if (len > sizeof(wlan_got)) return;
    memcpy(wlan_got, eth, len);
    wlan_got_len = len;
    wlan_got_n++;
}

static void wlan_run(int polls, wlan_state_t until) {
    for (int i = 0; i < polls; i++) {
        wlansim_pump();
        if (wlan_state() == until) return;
        wlan_poll();
    }
}

static int tuned, probes;
static void test_tune(int ch) { tuned=ch; }
static void test_probe(const u8 *f,u32 bytes) {
    if (bytes>=36 && f[0]==0x40 && f[26]==1 && f[27]==8 && f[28]==0x8c) probes++;
}
static void test_wlan(void) {
    static const i16 channels[]={-52,36,0};
    static const wlan_radio test={.channel=test_tune,.tx=test_probe,.channels=channels};
    probes=0;
    wlan_attach(&test);
    wlan_scan();
    u8 beacon[48]={[0]=0x80,[16]=2,[34]=1,[36]=0,3,'a','p','1',61,1,52};
    wlan_rx(beacon,44,-55);
    wlan_bss heard;
    ok("passive scan uses the primary channel without sending probes",
       !probes && tuned==52 && wlan_networks(&heard,1)==1 && heard.channel==52);
    for (int i=0;i<12;i++) wlan_poll();
    beacon[16]=4;
    wlan_rx(beacon,41,-36);
    ok("active 5 GHz probes use OFDM and missing channel uses tuned frequency",
       tuned==36 && probes==1 && wlan_networks(&heard,1)==1);
    wlan_bss pair[2];
    ok("scan retains a beacon without a DS element",
       wlan_networks(pair,2)==2 && pair[1].channel==36);
    beacon[16]=6;
    beacon[43]=157;
    wlan_rx(beacon,44,-42);
    wlan_rx(beacon,43,-42);
    wlan_bss list[3];
    ok("ignore off-plan and incomplete beacons",wlan_networks(list,3)==2);
    static const u8 mac[6] = { 0x02, 0x00, 0x00, 0x5A, 0x45, 0x4C };
    ok("AX PCIe receive bounds, descriptor offsets and error flags",wifi_rx_test());
    wlansim_ax_transport(true);
    wlan_attach(wlansim_reset(mac));
    wlan_on_eth(wlan_take);
    wlan_scan();
    for (int i = 0; i < 400 && wlan_state() == WLAN_SCANNING; i++) {
        if (i % 7 == 0) wlansim_beacon();
        wlansim_pump();
        wlan_poll();
    }
    wlan_bss nets[WLAN_BSS_MAX];
    int n = wlan_networks(nets, WLAN_BSS_MAX), k = -1;
    for (int i = 0; i < n; i++) if (!strcmp(nets[i].ssid, wlansim_ssid())) k = i;
    ok("a scan of every channel finds the network, on its channel, protected as this can join",
       wlan_state() == WLAN_IDLE && k >= 0 && nets[k].channel == 6 && nets[k].secure == 1 &&
       !memcmp(nets[k].bssid, wlansim_bssid(), 6));

    ok("an incomplete WPA2 password is refused before joining",
       wlan_join(wlansim_ssid(), "short") < 0 && wlan_state() == WLAN_IDLE);
    ok("a password beyond the wireless field limit is refused",
       wlan_join(wlansim_ssid(), "1234567890123456789012345678901234567890123456789012345678901234") < 0 &&
       wlan_state() == WLAN_IDLE);
    ok("joining with the wrong password begins", wlan_join(wlansim_ssid(), "not the password") == 0);
    wlan_run(600, WLAN_FAILED);
    ok("and fails at the handshake, said so, the access point having found the MIC wrong",
       wlan_state() == WLAN_FAILED && wlansim_mic_failures() == 1 && !wlansim_keys() &&
       contains(wlan_why(), "password"));

    /* Third messages that are wrong in the ways an attacker's would be. */
    wlansim_misbehave(1);
    wlan_join(wlansim_ssid(), wlansim_password());
    wlan_run(600, WLAN_FAILED);
    ok("a third message offering less than the beacon did is refused, and said so",
       wlan_state() == WLAN_FAILED && contains(wlan_why(), "did not offer what its beacon did"));
    u32 was = wlan_dropped();
    wlansim_misbehave(2);
    wlan_join(wlansim_ssid(), wlansim_password());
    wlan_run(600, WLAN_FAILED);
    ok("one with another nonce than the first message's is not taken",
       wlan_state() == WLAN_FAILED && wlan_dropped() == was + 1 && !wlansim_keys());
    wlansim_misbehave(3);
    wlan_join(wlansim_ssid(), wlansim_password());
    wlan_run(600, WLAN_FAILED);
    ok("nor one whose replay counter has not moved on",
       wlan_state() == WLAN_FAILED && wlan_dropped() == was + 2 && !wlansim_keys());
    wlansim_misbehave(0);

    ok("joining with the right one", wlan_join(wlansim_ssid(), wlansim_password()) == 0);
    wlan_run(600, WLAN_CONNECTED);
    ok("is joined, both ends with the keys in", wlan_state() == WLAN_CONNECTED && wlansim_keys());

    /* ARP for the access point's address, and its answer. */
    u8 arp[42] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    memcpy(arp + 6, mac, 6);
    arp[12] = 0x08; arp[13] = 0x06;
    static const u8 req[8] = { 0, 1, 8, 0, 6, 4, 0, 1 };
    memcpy(arp + 14, req, 8);
    memcpy(arp + 22, mac, 6);
    arp[28] = 10; arp[29] = 77; arp[30] = 0; arp[31] = 2;
    memset(arp + 32, 0, 6);
    arp[38] = 10; arp[39] = 77; arp[40] = 0; arp[41] = 1;
    wlan_got_n = 0;
    ok("an ARP request goes out encrypted", wlan_send_eth(arp, 42));
    wlan_run(4, WLAN_IDLE);
    ok("and the access point's answer comes back, decrypted, as an Ethernet frame to us from it",
       wlan_got_n == 1 && wlan_got_len >= 42 && !memcmp(wlan_got, mac, 6) && !memcmp(wlan_got + 6, wlansim_bssid(), 6) &&
       wlan_got[12] == 0x08 && wlan_got[13] == 0x06 && wlan_got[21] == 2 && !memcmp(wlan_got + 22, wlansim_bssid(), 6));

    /* A ping with words in it, and its reply with the same words. */
    u8 ping[14 + 20 + 8 + 16];
    memcpy(ping, wlansim_bssid(), 6);
    memcpy(ping + 6, mac, 6);
    ping[12] = 0x08; ping[13] = 0x00;
    u8 *ip = ping + 14;
    memset(ip, 0, 20);
    ip[0] = 0x45; ip[3] = 20 + 8 + 16; ip[8] = 64; ip[9] = 1;
    ip[12] = 10; ip[13] = 77; ip[14] = 0; ip[15] = 2;
    ip[16] = 10; ip[17] = 77; ip[18] = 0; ip[19] = 1;
    u8 *icmp = ip + 20;
    memset(icmp, 0, 8);
    icmp[0] = 8;
    memcpy(icmp + 8, "over the air now", 16);
    wlan_got_n = 0;
    wlan_send_eth(ping, sizeof(ping));
    wlan_run(4, WLAN_IDLE);
    ok("a ping is answered, its words back unchanged",
       wlan_got_n == 1 && wlan_got_len == sizeof(ping) && wlan_got[14 + 9] == 1 && wlan_got[14 + 20] == 0 &&
       !memcmp(wlan_got + 14 + 28, "over the air now", 16));

    /* To everyone, under the group key. */
    wlan_got_n = 0;
    wlansim_broadcast();
    wlan_run(2, WLAN_IDLE);
    ok("a frame to everyone, under the group key, comes in",
       wlan_got_n == 1 && wlan_got[0] == 0xFF && wlan_got[12] == 0x08 && wlan_got[13] == 0x06);

    /* The same again, and one bent: both dropped, and nothing given up. */
    u32 before = wlan_dropped();
    wlan_got_n = 0;
    wlansim_replay();
    wlan_run(2, WLAN_IDLE);
    ok("a frame sent a second time is dropped", wlan_got_n == 0 && wlan_dropped() == before + 1);
    wlansim_bend();
    wlan_run(2, WLAN_IDLE);
    ok("and so is one with a byte changed", wlan_got_n == 0 && wlan_dropped() == before + 2 &&
       wlan_state() == WLAN_CONNECTED);

    wlansim_plain();
    wlan_run(2, WLAN_IDLE);
    ok("and so is one in the clear now that there are keys", wlan_got_n == 0 && wlan_dropped() == before + 3);

    wlansim_deauth(3);
    wlan_run(2, WLAN_IDLE);
    ok("being sent away is told, with why", wlan_state() == WLAN_FAILED && contains(wlan_why(), "going down") &&
       !wlan_send_eth(arp, 42));
    wlan_on_eth(0);
    wlan_attach(0);
    wlansim_ax_transport(false);
}

static void test_wpa(void) {
    u8 pmk[PMK_LEN];

    wpa_pmk("password", "IEEE", pmk);
    ok("the password and the network name make the published key",
       is_hex(pmk, 32, "f42c6fc52df0ebef9ebb4b90b38a5f90"
                       "2e83fe1b135a70e23aed762e9710a12e"));

    /* The name is part of it, so the same password elsewhere is not the
       same key. This is what stops one precomputed table opening every
       network with a common password on it. */
    u8 other[PMK_LEN];
    wpa_pmk("password", "IEEF", other);
    ok("the same password on another network is another key",
       memcmp(pmk, other, PMK_LEN) != 0);

    /* --- the expansion, against the same HMAC composed here --------------- */
    {
        const char *label = "Pairwise key expansion";
        u8 key[32], data[76];
        for (int i = 0; i < 32; i++) key[i] = (u8)(i * 7 + 1);
        for (int i = 0; i < 76; i++) data[i] = (u8)(i * 3);

        u8 got[40], want[SHA1_SIZE];
        wpa_prf(key, 32, label, data, sizeof(data), got, sizeof(got));

        u8 zero = 0, counter = 0;
        u32 label_len = 22;
        const u8 *parts[4] = { (const u8 *)label, &zero, data, &counter };
        u32 lens[4] = { label_len, 1, sizeof(data), 1 };

        hmac_sha1_vector(key, 32, parts, lens, 4, want);
        ok("the first block of the expansion is the hmac of label, zero, "
           "data and a counter", memcmp(got, want, SHA1_SIZE) == 0);

        counter = 1;
        hmac_sha1_vector(key, 32, parts, lens, 4, want);
        ok("and the second block is the same with the counter moved on",
           memcmp(got + SHA1_SIZE, want, 40 - SHA1_SIZE) == 0);
    }

    /* --- the ordering, which is the bug this always has ------------------- */
    {
        u8 aa[6]  = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
        u8 spa[6] = { 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF };
        u8 anonce[NONCE_LEN], snonce[NONCE_LEN];
        for (int i = 0; i < NONCE_LEN; i++) {
            anonce[i] = (u8)(i + 1);
            snonce[i] = (u8)(200 - i);
        }

        u8 ours[PTK_LEN], theirs[PTK_LEN];
        wpa_ptk(pmk, aa, spa, anonce, snonce, ours);

        /* The other end has the same four things the other way round, and
           has to arrive at the same key or nothing either of them sends
           afterwards can be read by the other. */
        wpa_ptk(pmk, spa, aa, snonce, anonce, theirs);
        ok("both ends derive the same key from the same four things",
           memcmp(ours, theirs, PTK_LEN) == 0);

        /* And it is this session's key. A new random number from either end
           has to produce a different one, or last week's traffic could be
           replayed into this week. */
        u8 again[PTK_LEN];
        snonce[0] ^= 0x01;
        wpa_ptk(pmk, aa, spa, anonce, snonce, again);
        ok("one bit of a different nonce makes a different key",
           memcmp(ours, again, PTK_LEN) != 0);
        snonce[0] ^= 0x01;

        aa[0] ^= 0x01;
        wpa_ptk(pmk, aa, spa, anonce, snonce, again);
        ok("and so does a different access point",
           memcmp(ours, again, PTK_LEN) != 0);
        aa[0] ^= 0x01;

        other[0] ^= 0x01;
        wpa_ptk(other, aa, spa, anonce, snonce, again);
        ok("and so does a different password",
           memcmp(ours, again, PTK_LEN) != 0);

        /* --- the signature on a message ----------------------------------- */
        const u8 *kck = ours;              /* the first 16 bytes of the ptk */
        u8 frame[EAPOL_MIN_LEN];
        for (u32 i = 0; i < sizeof(frame); i++) frame[i] = (u8)(i);

        u8 before[EAPOL_MIN_LEN];
        memcpy(before, frame, sizeof(frame));

        wpa_sign(kck, frame, sizeof(frame));
        ok("a signed message checks out", wpa_check_mic(kck, frame, sizeof(frame)));

        memcpy(before, frame, sizeof(frame));
        wpa_check_mic(kck, frame, sizeof(frame));
        ok("and checking it did not change it",
           memcmp(before, frame, sizeof(frame)) == 0);

        frame[40] ^= 0x01;
        ok("a message with a byte changed does not",
           !wpa_check_mic(kck, frame, sizeof(frame)));
        frame[40] ^= 0x01;

        frame[EAPOL_MIC_OFFSET] ^= 0x01;
        ok("nor does one with the signature itself changed",
           !wpa_check_mic(kck, frame, sizeof(frame)));
        frame[EAPOL_MIC_OFFSET] ^= 0x01;

        u8 wrong[KCK_LEN];
        memcpy(wrong, kck, KCK_LEN);
        wrong[0] ^= 0x01;
        ok("and somebody with the wrong key cannot check it",
           !wpa_check_mic(wrong, frame, sizeof(frame)));

        ok("a message too short to hold a signature is refused",
           !wpa_check_mic(kck, frame, 32));
    }

    /* --- the group key inside the third message --------------------------- */
    {
        u8 kek[16], wrapped[24], gtk[32];
        u32 gtk_len = 0;
        from_hex("000102030405060708090A0B0C0D0E0F", kek, 16);
        from_hex("1FA68B0A8112B447AEF34BD8FB5A7B829D3E862371D2CFE5",
                 wrapped, 24);

        ok("the group key comes out of its wrapping",
           wpa_unwrap_gtk(kek, wrapped, 24, gtk, &gtk_len));
        ok("and is the length the wrapping said", gtk_len == 16);
        ok("and is the right key",
           is_hex(gtk, 16, "00112233445566778899AABBCCDDEEFF"));

        ok("a wrapping that is not a whole number of blocks is refused",
           !wpa_unwrap_gtk(kek, wrapped, 20, gtk, &gtk_len));
        ok("and one too short to hold anything is refused",
           !wpa_unwrap_gtk(kek, wrapped, 8, gtk, &gtk_len));
    }
}

/* --- the trackpad ---------------------------------------------------------
 *
 * No emulator has a Synaptics pad, so nothing here can show that one is
 * found: that has to happen on a real laptop. What can be shown is
 * everything after a report arrives, by building reports and feeding them
 * to the decoder.
 *
 * Which is the half where the mistakes are. A pad reports where the finger
 * is and a pointer needs how far it moved, and every one of the checks below
 * that is not about arithmetic is about a way that subtraction goes wrong:
 * a finger that lands somewhere else, a finger moving too slowly to divide,
 * a second finger arriving. */

/* A report, assembled the way the pad assembles one. The bits of x, y and w
   are scattered across four of the six bytes, which is the sort of layout
   that comes of adding fields to a three byte packet for twenty years. */
static void syn_pack(u8 out[6], i32 x, i32 y, u8 z, u8 w, u8 btns) {
    out[0] = (u8)(0x80 | (((w >> 2) & 3) << 4) | (((w >> 1) & 1) << 2)
                  | (btns & 3));
    out[1] = (u8)((((y >> 8) & 0x0F) << 4) | ((x >> 8) & 0x0F));
    out[2] = z;
    out[3] = (u8)(0xC0 | (((y >> 12) & 1) << 5) | (((x >> 12) & 1) << 4)
                  | ((w & 1) << 2) | (btns & 3));
    out[4] = (u8)(x & 0xFF);
    out[5] = (u8)(y & 0xFF);
}

static void syn_feed(i32 x, i32 y, u8 z, u8 w, u8 btns) {
    u8 p[6];
    syn_pack(p, x, y, z, w, btns);
    for (int i = 0; i < 6; i++) syn_byte(p[i]);
}

static void syn_lift(void) { syn_feed(0, 0, 0, 0, 0); }

/* Somewhere in the middle of the screen, so that nothing below is measuring
   the edge the pointer is clamped against. */
static bool park_pointer(void) {
    mouse_inject(-20000, 20000, 0);       /* into the corner */
    mouse_inject(400, -300, 0);           /* and out to a known place */
    return mouse_x() == 400 && mouse_y() == 300;
}

static void test_trackpad(void) {
    /* The knock must not mistake an ordinary mouse for a pad, which is what
       is on the other end of this in every emulator and on most desks.
       Asked at boot and answered wrongly, this machine would be driving a
       mouse through six byte reports and the pointer would be dead.
 
       Not by calling syn_detect again: that talks to the hardware, and by
       now the timer is draining the controller on every tick and would eat
       the answer. What is asked is what the machine concluded at boot. */
    ok("this machine did not conclude it has a trackpad", !syn_present());

    /* And the decision itself, which is the part an emulator can exercise:
       a pad's answer, a mouse's answer, and one bit between them. */
    {
        static const u8 pad[3]   = { 0x02, 0x47, 0x07 };
        static const u8 mouse[3] = { 0x00, 0x02, 0x64 };
        static const u8 near[3]  = { 0x02, 0x46, 0x07 };
        ok("a pad's answer is recognised", syn_answer_is_pad(pad));
        ok("a mouse's answer is not", !syn_answer_is_pad(mouse));
        ok("and neither is one bit away from a pad's",
           !syn_answer_is_pad(near));
    }

    syn_reset_state(true);
    ok("the pointer can be parked away from the edges", park_pointer());

    /* --- a position, turned into movement ------------------------------- */
    i32 x0 = mouse_x(), y0 = mouse_y();
    syn_feed(3000, 3000, 60, 4, 0);
    ok("the first report of a contact moves nothing",
       mouse_x() == x0 && mouse_y() == y0);

    syn_feed(3600, 3000, 60, 4, 0);       /* 600 units right, six to a pixel */
    ok("a finger moving right moves the pointer right",
       mouse_x() == x0 + 100);

    /* The pad counts y upward and the screen counts it downward. Getting
       this backwards is the one bug in a trackpad everybody notices. */
    syn_feed(3600, 3600, 60, 4, 0);
    ok("a finger moving up the pad moves the pointer up",
       mouse_y() == y0 - 100);
    syn_lift();

    /* --- slowly ---------------------------------------------------------- */
    /* Two units at a time, divided by six. Each one on its own is nothing,
       and three of them are a pixel only if the remainder is kept. Without
       that, a finger moved slowly does not move the pointer at all. */
    syn_reset_state(true);
    x0 = mouse_x();
    syn_feed(3000, 3000, 60, 4, 0);
    syn_feed(3002, 3000, 60, 4, 0);
    syn_feed(3004, 3000, 60, 4, 0);
    ok("two of six pixels is still nothing", mouse_x() == x0);
    syn_feed(3006, 3000, 60, 4, 0);
    ok("but the remainder is kept, so a slow finger still moves it",
       mouse_x() == x0 + 1);
    syn_lift();

    /* --- and too far ----------------------------------------------------- */
    /* A second finger landing changes which contact is being reported, and
       the difference looks like a flick across the whole pad. */
    syn_reset_state(true);
    x0 = mouse_x();
    syn_feed(3000, 3000, 60, 4, 0);
    syn_feed(4500, 3000, 60, 4, 0);
    ok("a jump no finger could make is not a movement", mouse_x() == x0);
    syn_lift();

    /* --- two fingers scroll ---------------------------------------------- */
    syn_reset_state(true);
    mouse_take_scroll();                  /* whatever was pending, cleared */
    x0 = mouse_x(); y0 = mouse_y();
    syn_feed(3000, 3000, 60, 0, 0);       /* width 0 is two fingers */
    syn_feed(3000, 2760, 60, 0, 0);       /* 240 units down the pad */
    ok("two fingers do not move the pointer",
       mouse_x() == x0 && mouse_y() == y0);
    ok("two fingers moved down the pad scroll down",
       mouse_take_scroll() == 2);
    syn_lift();

    /* The second finger landing is the real reason a position jumps, and it
       is caught by the count changing rather than by the distance. Without
       this, starting a scroll throws the pointer across the screen first. */
    syn_reset_state(true);
    mouse_take_scroll();
    x0 = mouse_x(); y0 = mouse_y();
    syn_feed(3000, 3000, 60, 4, 0);       /* one finger, the origin */
    syn_feed(3300, 3000, 60, 4, 0);       /* moving: 300 units, 50 pixels */
    ok("one finger moves the pointer", mouse_x() == x0 + 50);
    /* Away in both directions, because a second finger that lands at the
       same height would go straight down the scrolling path and the jump
       would never show as movement. This check missed exactly that until
       the decoder was broken on purpose to see whether it would. */
    syn_feed(3900, 2400, 60, 0, 0);       /* a second lands, far away */
    ok("a second finger landing does not move the pointer",
       mouse_x() == x0 + 50 && mouse_y() == y0);
    ok("nor does it scroll", mouse_take_scroll() == 0);

    /* And lifting one of them is the same problem the other way round. */
    syn_feed(3500, 2400, 60, 4, 0);       /* back to one, somewhere else */
    ok("a finger leaving does not move the pointer either",
       mouse_x() == x0 + 50 && mouse_y() == y0);
    syn_lift();

    /* --- tapping --------------------------------------------------------- */
    syn_reset_state(true);
    syn_feed(3000, 3000, 60, 4, 0);
    syn_lift();

    /* Both of these are looked at before either is reported.
     *
     * The hold is eight ticks, and printing one line of a result scrolls a
     * framebuffer console, which moves several megabytes and can take
     * longer than that. Asking the question after announcing the answer to
     * the one before it meant the hold had sometimes already expired, and
     * the check failed for having been slow to ask rather than for anything
     * being wrong with what it asked about. */
    bool down_at_lift = (mouse_buttons() == 0x01);
    syn_tick();
    bool down_next_pass = (mouse_buttons() == 0x01);

    ok("a quick touch that went nowhere is a left click", down_at_lift);

    /* The window manager reads the buttons once a pass, and a click let go
       before the next one never happened as far as it is concerned. */
    ok("and the click is not let go on the next pass", down_next_pass);

    sleep_ms(120);
    syn_tick();
    ok("and is let go after that", mouse_buttons() == 0);

    /* Two fingers tap the other button. */
    syn_reset_state(true);
    syn_feed(3000, 3000, 60, 0, 0);
    syn_lift();
    ok("two fingers tapping is a right click", mouse_buttons() == 0x02);
    sleep_ms(120);
    syn_tick();

    /* A finger resting is not a tap, or the pointer clicks wherever it is
       left. */
    syn_reset_state(true);
    syn_feed(3000, 3000, 60, 4, 0);
    sleep_ms(300);
    syn_lift();
    ok("a finger held down is not a tap", mouse_buttons() == 0);

    /* Neither is one that moved: that was a drag of the pointer. */
    syn_reset_state(true);
    syn_feed(3000, 3000, 60, 4, 0);
    syn_feed(3150, 3000, 60, 4, 0);
    syn_lift();
    ok("a touch that travelled is not a tap", mouse_buttons() == 0);

    /* --- finding the start of a report ----------------------------------- */
    /* Six bytes with no length prefix, read from a stream that can be joined
       half way through. The first byte of a report has its top two bits 10
       and the fourth has 11, and both are checked, so a stream out of step
       costs one report rather than decoding into a pointer that flies off. */
    syn_reset_state(true);
    x0 = mouse_x();
    syn_byte(0x40); syn_byte(0x00); syn_byte(0xFF);   /* none of them a start */
    syn_feed(3000, 3000, 60, 4, 0);                   /* the origin */
    syn_feed(3600, 3000, 60, 4, 0);
    ok("a report found mid stream is still decoded", mouse_x() == x0 + 100);

    /* And the second anchor: three good bytes then a fourth that cannot be
       one, which has to throw the report away rather than shift into it. */
    syn_reset_state(true);
    x0 = mouse_x();
    syn_feed(3000, 3000, 60, 4, 0);
    syn_byte(0x80); syn_byte(0x00); syn_byte(0x3C);
    syn_byte(0x00);                                   /* not 11 at the top */
    syn_feed(3600, 3000, 60, 4, 0);
    ok("a fourth byte that cannot be one throws the report away",
       mouse_x() == x0 + 100);

    syn_lift();
    syn_reset_state(false);
    mouse_inject(0, 0, 0);
}

static volatile int timeout_reached;

static void timeout_task(void) {
    /* Nothing ever wakes this address, so only the deadline can end it. */
    static int never;
    bool woken = wait_on(&never, 120);
    timeout_reached = woken ? 1 : 2;
    task_exit_with(0);
}

static void test_wait_timeout(void) {
    timeout_reached = 0;
    task_t *t = task_create("timeout", timeout_task);
    if (!t) { ok("scratch task", false); return; }

    u64 start = timer_ticks();
    for (int i = 0; i < 100 && timeout_reached == 0; i++) sleep_ms(10);
    u64 waited = timer_ticks() - start;

    ok("a wait with a deadline comes back", timeout_reached != 0);
    ok("and says it timed out rather than being woken", timeout_reached == 2);
    ok("after about the time it was given", waited >= 10 && waited <= 60);
    task_wait(t->pid);
}

/* --- the live tree --------------------------------------------------------

   /sys is generated on every read, which is the property worth checking:
   the same file read twice while something changes must not give the same
   answer twice. Everything else here is that nothing can write to it. */

static bool contains(const char *hay, const char *needle) {
    u32 n = strlen(needle);
    for (u32 i = 0; hay[i]; i++)
        if (strncmp(hay + i, needle, n) == 0) return true;
    return false;
}

static void test_live_tree(void) {
    char buf[SYSFS_MAX];
    bool is_dir = false;
    u32 size = 0;

    ok("/sys is a directory", vfs_stat("/sys", 0, &is_dir) && is_dir);
    ok("/bin is a directory", vfs_stat("/bin", 0, &is_dir) && is_dir);

    /* Both show up in a listing of the root, so ls finds them without them
       existing on any volume. */
    bool saw_sys = false, saw_bin = false;
    char name[VFS_NAME_MAX];
    for (u32 i = 0; vfs_list("/", i, name, 0, 0) == 1 && i < 64; i++) {
        if (strcmp(name, "sys") == 0) saw_sys = true;
        if (strcmp(name, "bin") == 0) saw_bin = true;
    }
    ok("and both are listed in the root", saw_sys && saw_bin);

    int n = vfs_read("/sys/version", buf, sizeof(buf) - 1);
    ok("a generated file reads", n > 0);
    if (n > 0) buf[n] = 0; else buf[0] = 0;
    ok("and says what this is", contains(buf, KERNEL_NAME) && contains(buf, KERNEL_VERSION));

    ok("its size is known before reading it",
       vfs_stat("/sys/version", &size, 0) && size == (u32)n);

    n = vfs_read("/sys/memory", buf, sizeof(buf) - 1);
    if (n > 0) buf[n] = 0; else buf[0] = 0;
    ok("memory reports frames", contains(buf, "frames"));
    ok("and the heap", contains(buf, "heap"));

    n = vfs_read("/sys/tasks", buf, sizeof(buf) - 1);
    if (n > 0) buf[n] = 0; else buf[0] = 0;
    ok("tasks lists this one", contains(buf, "selftest"));

    n = vfs_read("/sys/devices", buf, sizeof(buf) - 1);
    if (n > 0) buf[n] = 0; else buf[0] = 0;
    ok("devices reports the video mode", contains(buf, "video"));

    /* The room on each volume, for Settings' Storage page. */
    n = vfs_read("/sys/storage", buf, sizeof(buf) - 1);
    if (n > 0) buf[n] = 0; else buf[0] = 0;
    u64 room = 0, room_free = 0;
    char room_said[96];
    if (vfs_space("/", &room, &room_free))
        kformat(room_said, sizeof(room_said), "disk      %u KiB, %u KiB free\n",
                (u32)(room / 1024), (u32)(room_free / 1024));
    else
        kformat(room_said, sizeof(room_said), "disk      none\n");
    ok("storage says the disk's size and room", contains(buf, room_said) &&
       (!vfs_disk_backed() || (room > 0 && room_free <= room)));
    ok("and a stick's, or none", contains(buf, fat_mounted_on(FAT_VOL_USB) ? "stick     " : "stick     none"));
    ok("but no room for what is not on a volume",
       !vfs_space("/sys/memory", 0, 0) && !vfs_space("/bin", 0, 0));

    /* The point of the whole thing: nothing is cached. Read the clock twice
       with time passing in between and the two must differ. */
    char first[SYSFS_MAX];
    int a = vfs_read("/sys/uptime", first, sizeof(first) - 1);
    if (a > 0) first[a] = 0; else first[0] = 0;
    sleep_ms(60);
    int b = vfs_read("/sys/uptime", buf, sizeof(buf) - 1);
    if (b > 0) buf[b] = 0; else buf[0] = 0;
    ok("reading the same file twice gives what is true now",
       a > 0 && b > 0 && strcmp(first, buf) != 0);

    /* And it is genuinely read-only, through every door. */
    ok("a generated file cannot be written", !vfs_write("/sys/memory", "x", 1));
    ok("nor deleted", !vfs_delete("/sys/memory"));
    ok("nor opened for writing", fd_open("/sys/memory", O_WRITE) < 0);
    ok("generated files reject implicit write access",
       fd_open("/sys/memory",O_TRUNC)<0 && fd_open("/sys/memory",O_APPEND)<0 &&
       fd_open("/sys/memory",O_CREATE)<0);
    ok("a directory cannot be made inside it", !vfs_mkdir("/sys/mine"));
    ok("and /bin is the same", !vfs_write("/bin/paint", "x", 1));
    int sysfd = fd_open("/sys/memory", O_READ);
    ok("but it can be opened for reading", sysfd >= 0);
    fd_close(sysfd);

    ok("something that is not there says so", vfs_read("/sys/nothing", buf, 16) < 0);
    ok("and does not stat", !vfs_stat("/sys/nothing", 0, 0));

    /* With no stick, /usb is nowhere: a file written there went into memory
       and was gone at the next start. */
    if (fat_mounted_on(FAT_VOL_USB)) { kprintf("  SKIP  a stick is mounted at /usb\n"); return; }
    ok("with no stick, nothing can be written under /usb", !vfs_write("/usb/lost.txt", "x", 1));
    ok("nor a directory made there", !vfs_mkdir("/usb") && !vfs_mkdir("/usb/d"));
    ok("nor a file opened there to be written", fd_open("/usb/lost.txt", O_WRITE | O_CREATE) < 0);
    ok("and nothing is found there", !vfs_stat("/usb/lost.txt", 0, 0) && !vfs_stat("/usb", 0, 0)
       && vfs_read("/usb/lost.txt", buf, 16) < 0);
}

static void test_ahci_waits(void) {
    ok("a wait on a disk port that never finishes gives up", ahci_test_bounded_wait());
    /* NVMe's waits were measured in ticks, which do not move inside a call
       or at boot: a command nothing answered was waited on for ever. And a
       late answer to a command given up on was taken as the next one's. */
    u32 nv = nvme_test_waits();
    ok("an nvme command nothing answers is given up on, interrupts off", nv & 1);
    ok("and a late answer to another command is passed over for its own", nv & 2);
}

static void test_layout(void) {
    layout_init();

    bool is_dir = false;
    ok("/home exists", vfs_stat("/home", 0, &is_dir) && is_dir);
    ok("/doc exists", vfs_stat("/doc", 0, &is_dir) && is_dir);
    ok("/cfg exists", vfs_stat("/cfg", 0, &is_dir) && is_dir);
    ok("/tmp exists", vfs_stat("/tmp", 0, &is_dir) && is_dir);

    u32 size = 0;
    ok("the documentation shipped with it", vfs_stat("/doc/readme", &size, 0) && size > 100);

    /* Seeding is once per disk, not once per boot: a second pass must not
       put back a file somebody deleted. */
    vfs_delete("/home/notes");
    vfs_write("/home/kept", "mine", 4);
    layout_init();
    ok("running it again does not restore a deleted file", !vfs_stat("/home/notes", 0, 0));
    ok("and leaves what the user wrote alone", vfs_stat("/home/kept", &size, 0) && size == 4);

    /* /tmp is emptied, which is the only thing that makes it a scratch
       directory rather than another place files accumulate. */
    vfs_write("/tmp/scratch", "gone next boot", 14);
    ok("a file can be put in /tmp", vfs_stat("/tmp/scratch", 0, 0));
    layout_init();
    ok("and starting up empties it", !vfs_stat("/tmp/scratch", 0, 0));

    /* A folder with something in it, first in the listing, used to stop the
       emptying there, and everything after it stayed. */
    vfs_mkdir("/tmp/deep");
    vfs_mkdir("/tmp/deep/er");
    vfs_write("/tmp/deep/er/left.txt", "x", 1);
    vfs_write("/tmp/after.txt", "y", 1);
    layout_empty_tmp();
    ok("folders in /tmp go with what is in them", !vfs_stat("/tmp/deep", 0, 0));
    ok("and so does what comes after them", !vfs_stat("/tmp/after.txt", 0, 0) && vfs_count("/tmp") == 0);

    vfs_delete("/home/kept");
}

/* The black box has to hold up in exactly the conditions where nothing else
   is working, so the parts worth checking are the ones that only matter
   then: that a long boot does not push the fault off the end, that a torn
   write is not read back as a good record, and that it refuses a disk it
   did not make. That last one is the dangerous direction: a false positive
   there overwrites somebody's partition table. */
static char bb_scratch[BB_BYTES];

static bool bb_contains(const char *needle) {
    const char *hay = bb_text();
    u32 n = bb_len(), m = strlen(needle);
    if (m > n) return false;
    for (u32 i = 0; i + m <= n; i++) {
        u32 j = 0;
        while (j < m && hay[i + j] == needle[j]) j++;
        if (j == m) return true;
    }
    return false;
}

static void test_blackbox(void) {
    bb_log("selftest marker alpha");
    ok("a line reaches the log", bb_contains("selftest marker alpha"));

    u32 before = bb_len();
    bb_mark("selftest phase");
    ok("a mark is written as a phase", bb_contains("== selftest phase"));
    ok("the log grew", bb_len() > before);

    /* A fault, without taking one: the register dump is the part of this
       that a real fault cannot be relied on to reach. */
    registers_t r;
    memset(&r, 0, sizeof(r));
    /* An address that needs all sixty-four bits, because every address on
       this machine does: a program lives above 0x8040000000 and the
       kernel's own half starts at 0xFFFF800000000000.

       %p used to cast to u32 and print eight digits, so every address in
       every panic and every fault report was the bottom half of the real
       one -- not a rounded answer but a different address, and usually a
       plausible looking one. This check asked for `0xdead1000` and was
       satisfied by exactly that truncation. */
    r.int_no = 14; r.err_code = 2; r.rip = 0x804000DEAD1000ull; r.rsp = 0x7FF0;
    bb_fault(&r, "a test fault");
    ok("a fault names itself", bb_contains("!! a test fault"));
    ok("a fault records the vector", bb_contains("vec=14"));
    ok("a fault records rip, all of it",
       bb_contains("0x00804000dead1000"));

    /* Overflow. What must survive is the end, because the end is the fault. */
    for (int i = 0; i < 400; i++)
        bb_log("filler %d ........................................", i);
    bb_log("selftest marker omega");
    ok("the log stays inside its buffer", bb_len() < BB_BYTES);
    ok("the newest line survives overflow", bb_contains("selftest marker omega"));
    ok("the oldest line was dropped", !bb_contains("selftest marker alpha"));

    if (!blk_present()) { kprintf("  SKIP  no disk, cannot test the record\n"); return; }

    u8 boot[SECTOR_SIZE];
    if (!blk_read(0, 1, boot)) { ok("read the boot sector", false); return; }

    /* Where the log goes depends on the width of the volume, so it is
       asked of the boot sector rather than assumed. A FAT16 volume keeps
       it right after the boot sector; a FAT32 one keeps three things of
       its own in the reserved area first. */
    u32 lba = fat_boot_log_lba(boot);
    bool ours = fat_boot_is_ours(boot) &&
                fat_boot_reserved(boot) >= lba + BB_SECTORS;
    if (!ours) { kprintf("  SKIP  not a zelr volume with room reserved\n"); return; }

    /* Write, then recover, because bb_prev answers out of what the last
       recover found rather than off the disk. That indirection is the whole
       point: this boot's own flush lands on the sectors the last boot left,
       so the record has to be lifted into memory before that happens. */
    ok("the record is written", bb_flush());
    u32 want = bb_len();
    bb_recover();
    u32 n = bb_prev(bb_scratch, sizeof(bb_scratch));
    ok("the record reads back", n > 0);
    ok("what came back is what went out",
       n == want && memcmp(bb_scratch, bb_text(), n) == 0);

    /* A half written record must not be trusted. Flip one byte of the text
       and leave the checksum alone, which is what a power cut looks like. */
    u8 sec[SECTOR_SIZE];
    ok("read the record", blk_read(lba, 1, sec));
    u8 keep = sec[64];
    sec[64] = (u8)(keep ^ 0xFF);
    blk_write(lba, 1, sec);
    bb_recover();
    ok("a torn record is refused", bb_prev(bb_scratch, sizeof(bb_scratch)) == 0);
    sec[64] = keep;
    blk_write(lba, 1, sec);
    bb_recover();
    ok("the good record is readable again",
       bb_prev(bb_scratch, sizeof(bb_scratch)) > 0);

    /* Somebody else's disk. The name is the cheapest of the four checks to
       break, and breaking any one of them has to be enough. */
    u8 saved_name[8];
    memcpy(saved_name, boot + 3, 8);
    memcpy(boot + 3, "MSWIN4.1", 8);
    blk_write(0, 1, boot);
    ok("a volume we did not format is refused", bb_flush() == false);
    bb_recover();
    ok("and it is not read from either",
       bb_prev(bb_scratch, sizeof(bb_scratch)) == 0);

    memcpy(boot + 3, saved_name, 8);
    blk_write(0, 1, boot);
    blk_flush();
    ok("our own volume is accepted again", bb_flush());

    /* Each flush read the boot number back off the record this boot had
       just written, and counted the boot again. */
    u32 counted_once = bb_boot_number();
    bb_flush();
    bb_flush();
    ok("a boot is counted once however often its log is written",
       counted_once > 0 && bb_boot_number() == counted_once);

    /* Something else in the reserved sectors, which is what a second stage
       bootloader would look like. The volume still passes every check about
       who formatted it, so this is the only thing standing between the log
       and whatever else came to live there. */
    u8 keep_first[SECTOR_SIZE], intruder[SECTOR_SIZE];
    ok("read the reserved sector", blk_read(lba, 1, keep_first));
    memset(intruder, 0, sizeof(intruder));
    memcpy(intruder, "NOT A BLACK BOX", 15);
    blk_write(lba, 1, intruder);
    ok("data we do not recognise is not written over", bb_flush() == false);

    /* Or anywhere further in, behind a first sector that is blank: only
       the first was looked at. */
    u8 keep_later[SECTOR_SIZE];
    u32 later = lba + BB_SECTORS - 3;
    ok("read a later reserved sector", blk_read(later, 1, keep_later));
    memset(intruder, 0, sizeof(intruder));
    blk_write(lba, 1, intruder);
    memcpy(intruder, "NOT A BLACK BOX", 15);
    blk_write(later, 1, intruder);
    ok("nor is it further in, behind a blank first sector", bb_flush() == false);
    blk_write(later, 1, keep_later);

    /* And a blank region is fine, which is what a fresh format leaves --
       blank all through, now that all of it is looked at. */
    memset(intruder, 0, sizeof(intruder));
    for (u32 s = 0; s < BB_SECTORS; s++) blk_write(lba + s, 1, intruder);
    ok("a blank region is written to", bb_flush());

    /* The first sector put back, and a record written over it that agrees
       with itself. */
    blk_write(lba, 1, keep_first);
    blk_flush();
    bb_flush();
}

/* The two ways of reaching configuration space have to agree.
 *
 * This is the check worth having, because the mapped path is arithmetic on a
 * base address and arithmetic is exactly what goes wrong silently: a wrong
 * shift gives you a different device's registers, which read as plausible
 * numbers rather than as an error. The port pair is implemented here rather
 * than called, so the comparison is against something this file computes
 * itself and not against the code being tested. */
static u32 legacy_read32(u8 bus, u8 slot, u8 func, u8 offset) {
    u32 addr = 0x80000000u | ((u32)bus << 16) | ((u32)slot << 11)
             | ((u32)func << 8) | (offset & 0xFC);
    outl(0xCF8, addr);
    return inl(0xCFC);
}

static void test_pcie(void) {
    const acpi_info_t *a = acpi();
    ok("the acpi tables were found", a->found);

    /* A sixteen bit config write is one, not the thirty two around it: the
       command register's neighbour is the status register, whose error bits
       a write of ones clears, and the read, change and write of the dword
       wrote back every one it read. Recorded rather than made. */
    pci_test_capture(true);
    pci_write16(0, 0, 0, 0x04, 0x0006);
    u16 woff = 0;
    u8 wwidth = 0;
    u32 wval = pci_test_captured(&woff, &wwidth);
    pci_test_capture(false);
    ok("a sixteen bit config write writes sixteen bits, not the status word beside them",
       wwidth == 16 && woff == 0x04 && wval == 0x0006);

    /* A scan of every bus maps only the buses with something on them: it
       mapped every bus the firmware listed, 256 megabytes of page tables'
       worth on q35. Asked for a device nothing has, which reads everything. */
    if (pci_ecam_active()) {
        pci_dev_t none;
        pci_find(0x1234, 0xFEDC, &none);
        u32 buses = pci_test_buses_mapped();
        ok("a scan of every bus maps only buses with something on them", buses >= 1 && buses <= 8);
        if (buses > 8) kprintf("        %d buses mapped\n", buses);
    }
    if (a->found) {
        ok("a directory of tables was read", a->ntables > 0);
        ok("at least one processor is described", a->ncpus > 0);
    }

    if (!pci_ecam_active()) {
        kprintf("  SKIP  no mcfg on this machine, legacy ports only\n");
        /* The fallback still has to behave. Past 256 there is no answer and
           the caller must be told so rather than handed a wrapped offset. */
        ok("extended space reads as absent without a mapping",
           pci_read32(0, 0, 0, 0x100) == 0xFFFFFFFFu);
        return;
    }

    ok("a base address was published", pci_ecam_base() != 0);
    ok("the base is page aligned", (pci_ecam_base() & 0xFFF) == 0);

    /* Walk what is actually on the bus and compare every function both ways.
       Anything present is a real test; an empty slot reads as all ones down
       both paths and proves nothing, so those are counted and not asserted. */
    u32 compared = 0, disagreed = 0;
    for (u16 bus = 0; bus <= pci_ecam_last_bus() && bus < 4; bus++) {
        for (u8 slot = 0; slot < 32; slot++) {
            for (u8 func = 0; func < 8; func++) {
                u32 viaport = legacy_read32((u8)bus, slot, func, 0x00);
                if ((u16)(viaport & 0xFFFF) == 0xFFFF) continue;

                u32 viamap = pci_read32((u8)bus, slot, func, 0x00);
                u32 cls_p  = legacy_read32((u8)bus, slot, func, 0x08);
                u32 cls_m  = pci_read32((u8)bus, slot, func, 0x08);
                compared++;
                if (viaport != viamap || cls_p != cls_m) disagreed++;
            }
        }
    }
    ok("there was something on the bus to compare", compared > 0);
    ok("both paths report the same ids and classes", disagreed == 0);

    /* The host bridge is function zero of slot zero and is on every machine
       that has a bus at all. Its extended space is only reachable one way. */
    pci_dev_t host;
    bool have_host = pci_find_class(0x06, 0x00, 0x00, &host);
    if (have_host) {
        u32 lo = pci_read32(host.bus, host.slot, host.func, 0x00);
        ok("the bridge answers through the mapping", (u16)(lo & 0xFFFF) != 0xFFFF);

        /* Reading past 256 must not alias back to the start of the function,
           which is what a missing offset in the address arithmetic does. */
        u32 ext = pci_read32(host.bus, host.slot, host.func, 0x100);
        ok("extended space does not alias the header", ext != lo);
    }

    /* An offset nothing can satisfy is refused rather than wrapped. */
    ok("an out of range offset reads as absent",
       pci_read32(0, 0, 0, 0x1000) == 0xFFFFFFFFu);
    ok("an impossible slot reads as absent",
       pci_read32(0, 32, 0, 0x00) == 0xFFFFFFFFu);

    if (a->nmcfg) {
        bool sane = true;
        for (u32 i = 0; i < a->nmcfg; i++)
            if (!a->mcfg[i].base || a->mcfg[i].start_bus > a->mcfg[i].end_bus)
                sane = false;
        ok("every mcfg entry describes a real range", sane);
    }
}

/* Interrupt routing.
 *
 * The thing worth checking is not that the IOAPIC was found, it is that the
 * timer still ticks through it. Almost every machine wires IRQ 0 to input 2
 * rather than input 0, and a kernel that ignores the firmware's list of such
 * moves routes a line nothing is connected to. Nothing reports an error:
 * interrupts are simply never delivered, the scheduler never preempts
 * anything, and the machine appears to hang at whatever it was doing. So the
 * clock is measured rather than assumed.
 */
static void test_irqs(void) {
    /* The local APIC's spurious vector is set to 0xFF on every processor,
       and there was no gate for it: one delivered was a not-present fault,
       which in the kernel is a panic. Only raised here if the gate is there,
       so a machine without it reports that rather than stopping. */
    ok("the spurious interrupt vector has a gate", idt_gate_present(0xFF));
    if (idt_gate_present(0xFF)) {
        u64 before = spurious_interrupts;
        __asm__ volatile ("int $0xff");
        ok("and one taken is counted and returned from",
           spurious_interrupts == before + 1);
    }

    if (!ioapic_active()) {
        kprintf("  SKIP  no ioapic on this machine, 8259 only\n");
        ok("the clock still runs on the 8259", timer_hz() > 0);
        return;
    }

    ok("the local apic is up", lapic_present());
    ok("the controller reports its inputs", ioapic_inputs() >= 16);

    /* Every override the firmware listed has to name a real input, or
       routing through it writes to a register that is not there. */
    const acpi_info_t *a = acpi();
    bool sane = true;
    for (u32 i = 0; i < a->noverride; i++)
        if (a->override[i].gsi >= ioapic_inputs()) sane = false;
    ok("every override names an input that exists", sane);

    /* The timer is the one that matters, and it is the one that moves. */
    u32 timer_gsi = ioapic_gsi_for_irq(0);
    ok("the timer's line is known", timer_gsi < ioapic_inputs());
    kprintf("        irq0 arrives on input %d\n", timer_gsi);

    /* And it is ticking. Interrupts are on by now, so a tick count that
       moves is proof that a routed line is delivering to a handler and that
       the handler's acknowledgement is reaching the right controller: miss
       the EOI and exactly one interrupt is ever delivered. */
    u64 before = timer_ticks();
    sleep_ms(60);
    u64 after = timer_ticks();
    ok("the clock advances through the ioapic", after > before);

    /* Masking has to actually stop it, or the mask bit is being written to
       the wrong half of the entry and everything above is a coincidence.
     *
     * Nothing in here may wait on the clock, because the clock is the thing
     * being switched off. sleep_ms waits for a tick count to move and so
     * never returns while the timer is masked, which is a hang rather than
     * a failure. (Which is exactly what the first version of this test did.)
     * So the wait is a spin, and how long to spin is measured against the
     * running clock first rather than guessed at. */
    u32 per_tick = 0;
    u64 mark = timer_ticks();
    while (timer_ticks() == mark) { }            /* to a tick boundary */
    mark = timer_ticks();
    while (timer_ticks() == mark && per_tick < 100000000) per_tick++;
    ok("the spin was calibrated against the clock", per_tick > 0);

    u32 spin = per_tick * 4;                     /* four ticks' worth */

    ioapic_mask_irq(0);
    u64 a1 = timer_ticks();
    for (volatile u32 i = 0; i < spin; i++) { }
    u64 a2 = timer_ticks();
    ioapic_unmask_irq(0);
    ok("masking the timer stops it", a2 == a1);

    u64 b1 = timer_ticks();
    for (volatile u32 i = 0; i < spin * 4 && timer_ticks() == b1; i++) { }
    ok("unmasking starts it again", timer_ticks() > b1);

    /* A line no controller owns is refused rather than written somewhere. */
    ok("an input past the end is refused", ioapic_route_irq(200, 100) == false);
}

/* The clipboard. Small enough that the only things worth checking are the
   edges: that it round trips, that it refuses more than it can hold rather
   than truncating, and that asking with no room answers the length. */
static void test_clipboard(void) {
    clip_init();
    ok("a fresh clipboard is empty", clip_len() == 0);

    const char *msg = "copied between programs";
    ok("text goes in", clip_set(msg, strlen(msg)));
    ok("the length is what went in", clip_len() == strlen(msg));

    char back[64];
    u32 n = clip_get(back, sizeof(back));
    ok("it comes back the same length", n == strlen(msg));
    ok("and the same bytes", strcmp(back, msg) == 0);

    /* A caller sizing a buffer asks with no room at all. */
    ok("asking with no buffer answers the length", clip_len() == strlen(msg));

    /* Short buffers truncate and still terminate, because the alternative
       is a caller reading past the end of its own array. */
    char small[8];
    n = clip_get(small, sizeof(small));
    ok("a short buffer gets what fits", n == sizeof(small) - 1);
    ok("and is still terminated", small[sizeof(small) - 1] == 0);

    /* More than the buffer holds is refused outright. A paste that silently
       loses the end of a file is worse than one that does not happen. */
    static char huge[CLIP_MAX + 16];
    memset(huge, 'x', sizeof(huge));
    ok("more than it can hold is refused", clip_set(huge, sizeof(huge)) == false);
    ok("and what was there is untouched", clip_len() == strlen(msg));

    /* Exactly the maximum is accepted, so the refusal is off by nothing. */
    ok("the largest it can hold is accepted", clip_set(huge, CLIP_MAX - 1));
    ok("at its full length", clip_len() == CLIP_MAX - 1);

    ok("setting it again replaces rather than appends",
       clip_set(msg, strlen(msg)) && clip_len() == strlen(msg));

    u32 g = clip_generation();
    clip_set("again", 5);
    ok("every set is visible to a watcher", clip_generation() == g + 1);

    clip_init();
}

/* The clock.
 *
 * What can be checked without knowing what time it actually is: that the
 * fields are in range, that reading it twice does not go backwards, and that
 * it advances. The last one is the interesting one, because the failure this
 * chip invites is reading during an update and getting a mixture of the old
 * time and the new. That produces a value that is in range, looks entirely
 * reasonable, and is an hour wrong.
 */
static void test_clock(void) {
    if (!rtc_present()) {
        kprintf("  SKIP  no cmos clock on this machine\n");
        return;
    }

    rtc_time_t t;
    ok("the clock reads", rtc_read(&t));
    ok("the month is a month", t.month >= 1 && t.month <= 12);
    ok("the day is a day", t.day >= 1 && t.day <= 31);
    ok("the hour is an hour", t.hour <= 23);
    ok("the minute is a minute", t.minute <= 59);
    ok("the second is a second", t.second <= 59);

    /* Four digits, and this century. A two digit year that was never widened
       reads as 26, which passes every range check above. */
    ok("the year is a four digit year", t.year >= 1970 && t.year < 2200);

    /* Read it again straight away. Nothing should have gone backwards, and a
       read that lands mid update usually does. */
    rtc_time_t again;
    ok("it reads a second time", rtc_read(&again));
    ok("the date did not change under us",
       again.year == t.year && again.month == t.month && again.day == t.day);

    int moved_back = 0;
    if (again.hour < t.hour) moved_back = 1;
    else if (again.hour == t.hour && again.minute < t.minute) moved_back = 1;
    else if (again.hour == t.hour && again.minute == t.minute &&
             again.second < t.second) moved_back = 1;
    ok("time did not run backwards", !moved_back);

    /* And it moves. Waiting for the second to turn over proves the chip is
       running rather than returning one frozen value. */
    u8 started = again.second;
    int changed = 0;
    for (int i = 0; i < 30 && !changed; i++) {
        sleep_ms(100);
        rtc_time_t now;
        if (rtc_read(&now) && now.second != started) changed = 1;
    }
    ok("the clock is running", changed);

    /* Hammer it across several update boundaries.
     *
     * The chip updates in place once a second, and a read taken during that
     * update returns a mixture of the old time and the new: 11:59:59
     * becoming 12:00:00 can be read as 11:00:00, which is an hour wrong and
     * passes every range check above. One read cannot see this, because the
     * window is about two milliseconds in every thousand. Several thousand
     * reads across a few seconds cross it repeatedly, and any torn value
     * shows up as time going backwards.
     *
     * It has never caught anything here and probably cannot: removing the
     * double read entirely still passes, because QEMU updates its emulated
     * chip atomically as far as the guest is concerned and so never produces
     * a torn value at all. The protection in rtc.c is against what the real
     * part does, and this check is left in to catch a regression on hardware
     * that does it. Treat it as unverified rather than as passing. */
    rtc_time_t prev;
    int back = 0, reads = 0;
    if (rtc_read(&prev)) {
        for (int i = 0; i < 4000; i++) {
            rtc_time_t now;
            if (!rtc_read(&now)) continue;
            reads++;
            u32 a = (u32)prev.hour * 3600 + (u32)prev.minute * 60 + prev.second;
            u32 b = (u32)now.hour * 3600 + (u32)now.minute * 60 + now.second;
            /* Midnight is the one legitimate way round. */
            if (b + 60 < a && !(prev.hour == 23 && now.hour == 0)) back++;
            prev = now;
        }
    }
    ok("several thousand reads were taken", reads > 1000);
    ok("none of them read a time earlier than the one before", back == 0);

    char text[24];
    rtc_format(text, sizeof(text));
    ok("it formats to the full width", strlen(text) == 19);
    ok("with dashes where a date has them", text[4] == '-' && text[7] == '-');
    ok("and colons where a time has them", text[13] == ':' && text[16] == ':');

    char shortform[8];
    rtc_format_short(shortform, sizeof(shortform));
    ok("the short form is hh:mm", strlen(shortform) == 5 && shortform[2] == ':');

    /* A buffer too small must be refused rather than written past. */
    char tiny[4];
    tiny[3] = '#';
    rtc_format(tiny, 3);
    ok("a buffer too small is not written past", tiny[3] == '#');
}

/* --- time zones --------------------------------------------------------------
 *
 * The dock's clock and /sys/time's local time, in the zone /zelr.cfg names
 * (zone.h, on userland/zones.h's table, which the browser's Intl shares).
 * The moments are a second either side of 2026's changes of clock, and the
 * answers are Windows' own zone data for the same moments, not this table's.
 * Each check sets a zone and the one the machine was in is put back. */
static void test_time_zones(void) {
    char was[40];
    strncpy(was, zone_setting(), sizeof(was) - 1);
    was[sizeof(was) - 1] = 0;

    rtc_time_t t = { 2026, 10, 17, 12, 34, 56, 0 };
    ok("a time off the clock is counted from 1970", zone_utc_of(&t) == 1792240496);
    rtc_time_t leap = { 2000, 2, 29, 12, 0, 0, 0 };
    ok("through a leap day", zone_utc_of(&leap) == 951825600);

    ok("automatic zone is a persistent setting", zone_set("auto") && !strcmp(zone_setting(), "auto"));
    zone_set(was);
    ok("a zone it does not know is refused", !zone_set("Mars/Olympus"));
    ok("and leaves the zone as it was", !strcmp(zone_setting(), was));
    ok("a zone is found by its name in any case",
       zone_set("europe/london") && !strcmp(zone_name(), "Europe/London"));
    ok("and GMT is UTC", zone_set("GMT") && !strcmp(zone_name(), "UTC"));

    static const struct { const char *zone; i64 utc; int before, after; } CHANGES[] = {
        { "America/New_York", 1772953199, -300, -240 },
        { "America/New_York", 1793512799, -240, -300 },
        { "Europe/London",    1774745999,    0,   60 },
        { "Europe/London",    1792889999,   60,    0 },
        { "Australia/Sydney", 1775318399,  660,  600 },
        { "Australia/Sydney", 1791043199,  600,  660 },
        { "Pacific/Auckland", 1775311199,  780,  720 },
        { "Pacific/Auckland", 1790431199,  720,  780 },
    };
    int right = 0, n = (int)(sizeof(CHANGES) / sizeof(CHANGES[0]));
    for (int i = 0; i < n; i++) {
        zone_time_t a, b;
        zone_set(CHANGES[i].zone);
        zone_at(CHANGES[i].utc, &a);
        zone_at(CHANGES[i].utc + 1, &b);
        if (a.offset == CHANGES[i].before && b.offset == CHANGES[i].after) right++;
        else kprintf("    %s at %d: %d then %d minutes\n", CHANGES[i].zone,
                     (i32)CHANGES[i].utc, a.offset, b.offset);
    }
    ok("the clocks change at the second each zone's law says, on all four rules", right == n);

    zone_time_t z;
    zone_set("Australia/Sydney");
    zone_at(1798747200, &z);
    ok("eight in the evening of New Year's Eve in UTC is seven on Friday morning in Sydney",
       z.local.year == 2027 && z.local.month == 1 && z.local.day == 1 && z.local.hour == 7
       && z.local.minute == 0 && z.local.weekday == 5 && z.summer && z.offset == 660);
    zone_set("Asia/Kolkata");
    zone_at(1792267200, &z);
    ok("half an hour is kept, and a zone with no summer never has one",
       z.local.day == 18 && z.local.hour == 1 && z.local.minute == 30 && !z.summer && z.offset == 330);
    zone_set("America/Los_Angeles");
    zone_at(0, &z);
    ok("west of London, 1970 starts on the Wednesday before",
       z.local.year == 1969 && z.local.month == 12 && z.local.day == 31 && z.local.hour == 16
       && z.local.weekday == 3);

    zone_set("Australia/Sydney");
    char clock[16];
    wm_test_clock_text(1798747200, clock, sizeof(clock));
    ok("the dock's clock reads the hour in the zone",
       !strcmp(clock, theme()->clock_24 ? "07:00" : "7:00 am"));

    /* The file, as Settings and the shell's write set it, and as a save of
       the settings writes it back. What was there is put back after. */
    char *kept = (char *)kmalloc(2048), *buf = (char *)kmalloc(2048);
    if (!kept || !buf) { ok("memory for the settings file", false); kfree(kept); kfree(buf); zone_set(was); return; }
    int had = vfs_read(THEME_FILE, kept, 2047);
    vfs_write(THEME_FILE, "zone Asia/Tokyo\n", 16);
    theme_reload();
    ok("a zone line in /zelr.cfg sets the zone", !strcmp(zone_name(), "Asia/Tokyo"));

    int got = vfs_read("/sys/time", buf, 2047);
    buf[got > 0 ? got : 0] = 0;
    ok("/sys/time says the zone, how far from UTC and the time there",
       contains(buf, "zone      Asia/Tokyo\n")
       && (!rtc_present() || (contains(buf, "offset    540\n") && contains(buf, "summer    0\n")
                              && contains(buf, "local     "))));

    theme_save();
    got = vfs_read(THEME_FILE, buf, 2047);
    buf[got > 0 ? got : 0] = 0;
    ok("and saving the settings writes it back", contains(buf, "\nzone Asia/Tokyo\n"));

    /* A clock that keeps local time (clock_local), read as zone_now reads
       it: seven on New Year's morning on Sydney's clock is the evening
       before in UTC; the same reading taken as UTC is eleven hours on. */
    const char *local_clock = "zone Australia/Sydney\nclock_local 1\n";
    vfs_write(THEME_FILE, local_clock, (u32)strlen(local_clock));
    /* Not reloaded here: /sys/time reads the file itself, as a program that
       writes it and asks the time with no desktop running needs. */
    got = vfs_read("/sys/time", buf, 2047);
    buf[got > 0 ? got : 0] = 0;
    bool told = contains(buf, "clock     local\n");
    rtc_time_t reading = { 2027, 1, 1, 7, 0, 0, 0 };
    zone_from_reading(&reading, &z);
    ok("a clock that keeps local time is read as the wall clock in the zone",
       z.utc == 1798747200 && z.local.hour == 7 && z.at_utc.day == 31 && z.at_utc.hour == 20);
    rtc_time_t skipped = { 2026, 10, 4, 2, 30, 0, 0 };
    zone_from_reading(&skipped, &z);
    ok("and a reading in the hour the clocks skip, on the offset from before",
       z.utc == 1791045000 && z.local.hour == 3 && z.local.minute == 30);
    /* A certificate's times are UTC, so its clock is the zone's UTC too:
       the same minute as zone_now's, read twice in case one turns over. */
    bool same_minute = !rtc_present();
    for (int i = 0; i < 2 && !same_minute; i++) {
        u64 x = x509_now() / 100;
        zone_time_t n;
        if (!zone_now(&n)) break;
        same_minute = x == (u64)n.at_utc.year * 100000000ULL + (u64)n.at_utc.month * 1000000ULL
                         + (u64)n.at_utc.day * 10000ULL + (u64)n.at_utc.hour * 100ULL + n.at_utc.minute;
    }
    ok("/sys/time reads the switch from the file itself and says so, and certificates are checked against "
       "the clock in UTC", told && same_minute);
    vfs_write(THEME_FILE, "clock_local 0\n", (u32)strlen("clock_local 0\n"));
    theme_reload();
    zone_from_reading(&reading, &z);
    ok("a clock that keeps UTC is read as UTC", z.utc == 1798747200 + 11 * 3600 && z.local.hour == 18);

    if (had > 0) vfs_write(THEME_FILE, kept, (u32)had);
    else vfs_delete(THEME_FILE);
    theme_reload();
    kfree(kept);
    kfree(buf);
    zone_set(was);
}

/* --- screenshots ------------------------------------------------------------
 *
 * The deflate behind Print Screen's PNG (shot.c), inflated back by the
 * inflate the kernel unpacks its programs with: flat runs, a pattern with
 * noise in it, and noise alone; and a small PNG taken apart again, its
 * chunks' checksums and its rows unfiltered back to the pixels. */
static u32 lcg_next(u32 *s) { *s = *s * 1103515245u + 12345u; return *s >> 8; }

static bool deflates_back(const u8 *data, u32 n, u32 *packed_out) {
    u32 cap = n + n / 8 + 64;
    u8 *z = (u8 *)kmalloc(cap), *back = (u8 *)kmalloc(n + 16);
    bool same = false;
    if (z && back) {
        u32 packed = shot_deflate(data, n, z, cap);
        *packed_out = packed;
        same = packed && sysfs_unpack(z, packed, n, crc32(data, n), back, n + 16) == (int)n
               && !memcmp(back, data, n);
    }
    kfree(z);
    kfree(back);
    return same;
}

/* A gradient along the first row, which the left neighbour filters to the
   same small step, and rows after it one shade on and then alike, which
   the row above filters to nothing: so both filters are chosen, and a
   picture taken back with either mistaken comes back wrong. */
static u32 shot_test_pixel(u32 x, u32 y) { return x * 0x141414u + (y ? 0x010101u : 0); }

static u32 shot_test_rowbuf[7];
static const u32 *shot_test_row(u32 y, void *arg) {
    (void)arg;
    for (u32 x = 0; x < 7; x++) shot_test_rowbuf[x] = shot_test_pixel(x, y);
    return shot_test_rowbuf;
}

static u32 rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

static void test_screenshots(void) {
    u32 n = 200000, packed = 0;
    u8 *d = (u8 *)kmalloc(n);
    if (!d) { ok("memory for the screenshot checks", false); return; }

    memset(d, 0x5A, n);
    bool flat = deflates_back(d, n, &packed);
    /* 258 bytes a match at thirteen bits with the fixed codes: 200000 bytes
       come to about 1260. */
    ok("a flat run deflates and inflates back, to a hundredth of its size", flat && packed < n / 100);

    u32 seed = 7;
    for (u32 i = 0; i < n; i++) d[i] = (u8)((i % 40 < 30 ? (i / 40) % 7 : lcg_next(&seed)) & 0xFF);
    bool pattern = deflates_back(d, n, &packed);
    ok("a pattern with noise in it comes back whole, and smaller", pattern && packed < n / 2);

    for (u32 i = 0; i < 30000; i++) d[i] = (u8)lcg_next(&seed);
    bool noise = deflates_back(d, 30000, &packed);
    ok("noise comes back whole, no more than an eighth larger", noise && packed <= 30000 + 30000 / 8 + 8);
    kfree(d);

    /* A seven by five picture, made into a PNG and taken apart again. */
    u32 len = 0;
    u8 *png = shot_png(7, 5, shot_test_row, 0, &len);
    bool sig = png && len > 57 && png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G';
    bool ihdr = sig && rd32(png + 8) == 13 && !memcmp(png + 12, "IHDR", 4) && rd32(png + 16) == 7
                && rd32(png + 20) == 5 && png[24] == 8 && png[25] == 2;
    bool crcs = ihdr, pixels = false, used_sub = false, used_up = false;
    u32 at = 8;
    const u8 *zdata = 0;
    u32 zlen = 0;
    while (crcs && at + 12 <= len) {
        u32 clen = rd32(png + at);
        if (at + 12 + clen > len || crc32(png + at + 4, 4 + clen) != rd32(png + at + 8 + clen)) { crcs = false; break; }
        if (!memcmp(png + at + 4, "IDAT", 4)) { zdata = png + at + 8; zlen = clen; }
        at += 12 + clen;
    }
    crcs = crcs && at == len && zdata;
    if (crcs && zlen > 6 && zdata[0] == 0x78) {
        u32 rawlen = 5 * (1 + 7 * 3);
        u8 raw[5 * 22 + 16], prev[21], cur[21];
        /* The inflate checks a CRC of what comes out, and a PNG carries an
           Adler-32 instead: so the rows are unfiltered first, then made
           into the CRC the inflate wants, by inflating twice. */
        int got = sysfs_unpack(zdata + 2, zlen - 6, rawlen, 0, raw, sizeof(raw));
        (void)got;
        u32 crc = crc32(raw, rawlen);
        if (sysfs_unpack(zdata + 2, zlen - 6, rawlen, crc, raw, sizeof(raw)) == (int)rawlen) {
            pixels = true;
            memset(prev, 0, sizeof(prev));
            for (u32 y = 0; y < 5 && pixels; y++) {
                const u8 *r = raw + y * 22;
                used_sub |= r[0] == 1;
                used_up |= r[0] == 2;
                for (u32 k = 0; k < 21; k++) {
                    u8 left = k >= 3 ? cur[k - 3] : 0;
                    cur[k] = (u8)(r[1 + k] + (r[0] == 1 ? left : r[0] == 2 ? prev[k] : 0));
                }
                for (u32 x = 0; x < 7; x++) {
                    u32 p = shot_test_pixel(x, y);
                    if (cur[3 * x] != (u8)(p >> 16) || cur[3 * x + 1] != (u8)(p >> 8) || cur[3 * x + 2] != (u8)p) pixels = false;
                }
                memcpy(prev, cur, sizeof(prev));
            }
        }
    }
    ok("a PNG is made: its signature and header say seven by five, eight bit colour", sig && ihdr);
    ok("each chunk's checksum holds", crcs);
    ok("and its rows, inflated and unfiltered, are the pixels, the left neighbour's filter and the row above's both "
       "used", pixels && used_sub && used_up);
    kfree(png);
}

/* --- network time -----------------------------------------------------------
 *
 * What a time server answers, read by timesync_read: answers made here, the
 * good ones carrying known moments and the rest one way each to be refused;
 * and the adjustment an answer leads to, added to a reading of the clock.
 * The asking itself, over the network, is ntpcheck's. */
static void put_be32(u8 *p, u32 v) {
    p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v;
}

static void ntp_answer(u8 *a, const u8 *nonce, u32 secs, u32 frac) {
    memset(a, 0, 48);
    a[0] = 0x24;                       /* no warning, version 4, a server */
    a[1] = 2;                          /* stratum 2 */
    memcpy(a + 24, nonce, 8);          /* our transmit stamp, echoed */
    put_be32(a + 40, secs);
    put_be32(a + 44, frac);
}

static void test_network_time(void) {
    const u8 nonce[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    u8 a[48];
    i64 t = 0;
    const char *why = "";

    /* 20:00 UTC on New Year's Eve 2026 is 4007736000 seconds from 1900. */
    ntp_answer(a, nonce, 4007736000u, 0);
    ok("a time server's answer gives its time", timesync_read(a, 48, nonce, &t, &why) && t == 1798747200);
    ntp_answer(a, nonce, 4007736000u, 0x80000000u);
    ok("half a second over rounds up", timesync_read(a, 48, nonce, &t, &why) && t == 1798747201);
    /* NTP's seconds start again in 2036: 1 January 2040 is 123010304. */
    ntp_answer(a, nonce, 123010304u, 0);
    ok("and a time past 2036, when NTP's seconds start again",
       timesync_read(a, 48, nonce, &t, &why) && t == 2208988800LL);

    int refused = 0;
    const u8 other[8] = { 1, 2, 3, 4, 5, 6, 7, 9 };
    ntp_answer(a, other, 4007736000u, 0);
    refused += !timesync_read(a, 48, nonce, &t, &why);     /* not to this question */
    ntp_answer(a, nonce, 4007736000u, 0); a[0] = 0x23;
    refused += !timesync_read(a, 48, nonce, &t, &why);     /* a client's, not a server's */
    ntp_answer(a, nonce, 4007736000u, 0); a[1] = 0;
    refused += !timesync_read(a, 48, nonce, &t, &why);     /* stratum 0: a refusal */
    ntp_answer(a, nonce, 4007736000u, 0); a[0] = 0xE4;
    refused += !timesync_read(a, 48, nonce, &t, &why);     /* its own clock not set */
    ntp_answer(a, nonce, 0, 0);
    refused += !timesync_read(a, 48, nonce, &t, &why);     /* no time in it */
    ntp_answer(a, nonce, 4007736000u, 0);
    refused += !timesync_read(a, 47, nonce, &t, &why);     /* short */
    ntp_answer(a, nonce, 4007736000u, 0); a[0] = 0x14;
    refused += !timesync_read(a, 48, nonce, &t, &why);     /* version 2 */
    ok("an answer to another question, a client's, a refusal, an unset clock's, an empty, a short and an old "
       "one are each refused", refused == 7);
    ntp_answer(a, nonce, 4007736000u, 0); a[1] = 0;
    timesync_read(a, 48, nonce, &t, &why);
    ok("and say why", !strcmp(why, "the server refused"));

    /* The adjustment, added to whatever the clock reads. */
    i64 was = zone_adjust();
    zone_set_adjust(3600);
    rtc_time_t reading = { 2026, 12, 31, 20, 0, 0, 0 };
    zone_time_t z;
    zone_from_reading(&reading, &z);
    ok("a clock found an hour slow is read an hour on", z.utc == 1798747200 + 3600);
    zone_set_adjust(was);

    char buf[512];
    int got = vfs_read("/sys/time", buf, sizeof(buf) - 1);
    buf[got > 0 ? got : 0] = 0;
    ok("/sys/time says what the time server said", contains(buf, "network   "));
}

/* --- file times -------------------------------------------------------------
 *
 * Every entry was stamped 1 January 2025 at midnight. Now a file says when it
 * was written and when it was made, in local time as FAT keeps it, through
 * vfs_times. The clock is fixed (zone_test_fix) at New Year's morning in
 * Sydney and moved on for the second write, and put back after. */
static bool when_is(const rtc_time_t *t, u32 y, u8 mo, u8 d, u8 h, u8 mi, u8 s) {
    return t->year == y && t->month == mo && t->day == d && t->hour == h && t->minute == mi && t->second == s;
}

static void test_file_times(void) {
    if (!fat_mounted()) { kprintf("  SKIP  no disk mounted\n"); return; }
    char was[40];
    strncpy(was, zone_setting(), sizeof(was) - 1);
    was[sizeof(was) - 1] = 0;
    const char *f = "/st-when.txt", *g = "/st-when2.txt", *d = "/st-whend";
    vfs_delete(f);
    vfs_delete(g);
    vfs_rmdir(d);

    zone_set("Australia/Sydney");
    zone_test_fix(1798747200);                 /* 20:00 UTC on New Year's Eve: 07:00 on New Year's Day there */
    rtc_time_t w, m;
    bool wrote = vfs_write(f, "first", 5);
    ok("a file is stamped with when it was written, where the machine is",
       wrote && vfs_times(f, &w, &m) && when_is(&w, 2027, 1, 1, 7, 0, 0));
    ok("and with when it was made", when_is(&m, 2027, 1, 1, 7, 0, 0));

    zone_test_fix(1798747200 + 3600 + 61);     /* an hour, a minute and a second on */
    vfs_write(f, "second", 6);
    ok("written again, it says so, to the two seconds the disk keeps",
       vfs_times(f, &w, &m) && when_is(&w, 2027, 1, 1, 8, 1, 0));
    ok("and still when it was made", when_is(&m, 2027, 1, 1, 7, 0, 0));
    ok("a rename keeps both", vfs_rename(f, g) && vfs_times(g, &w, &m)
       && when_is(&w, 2027, 1, 1, 8, 1, 0) && when_is(&m, 2027, 1, 1, 7, 0, 0));
    ok("a directory made is stamped too", vfs_mkdir(d) && vfs_times(d, &w, &m)
       && when_is(&w, 2027, 1, 1, 8, 1, 0) && when_is(&m, 2027, 1, 1, 8, 1, 0));
    ok("the files the kernel makes up keep none", !vfs_times("/sys/version", &w, &m));
    ok("nor does the root", !vfs_times("/", &w, &m));

    vfs_delete(g);
    vfs_rmdir(d);
    zone_test_fix(-1);
    zone_set(was);
}

/* Whether the controller is actually reading the buffer.
 *
 * Every other thing a sound driver can be asked reports success while the
 * machine is silent: the device is found, the codec answers, the descriptor
 * is written, the run bit is set, and nothing comes out. The one thing that
 * cannot be faked without hardware is time.
 *
 * The ring holds about a third of a second. A note four times longer than
 * that cannot be handed over in one go: the writer fills the ring, and then
 * it can only carry on as fast as the hardware empties it. So a note that
 * takes about as long to write as it lasts is a controller that is reading
 * the buffer, and nothing else is.
 *
 * Both ends are checked. Far too quick means the play position is running
 * away on its own and the writer never waits, which is a position register
 * read wrongly. Far too slow means nothing is consuming at all, and the
 * writer is waiting out its stall timer over and over.
 *
 * This is the check that can be run on a machine nothing else here can
 * reach. There is no way to record what came out of somebody's laptop, but
 * there is a way to find out whether the bytes left. */
/* --- a route out through a codec ---------------------------------------------
 *
 * hda.c's walk from a pin to a converter, against codecs simulated here,
 * since QEMU's has one input on every widget and a machine's do not. The
 * first is laid out as the codecs in machines are: the internal speaker's
 * pin takes the fifth of its five inputs (so its list takes two answers),
 * which is a mixer whose second input is the converter, with another
 * converter at a lower number wired to nothing; a headphone socket behind a
 * selector loses to the speaker; the function group describes the output
 * amplifiers and the mixer its own inputs, nought decibels below the top
 * step of each. The second describes no connections and no amplifiers at
 * all, and gets its first converter at the most gain. */
#define CODEC_LOG 64
static struct { u8 nid; u32 payload; } codec_log[CODEC_LOG];
static int ncodec_log;
static int codec_bare;                       /* the second codec: no connection lists */

static u32 fake_widget_type(u8 nid) {
    switch (nid) {
        case 0x02: case 0x03: case 0x04: return 0;      /* converters */
        case 0x0c: return 2 | 0x80;                      /* a mixer, its own amplifiers */
        case 0x07: return 3;                             /* a selector */
        case 0x0a: case 0x0d: return 4;                  /* pins */
        case 0x0b: return 7;                             /* the beep */
        default: return 0xF;                             /* the maker's own */
    }
}

/* The connection list of a widget, as nids. */
static int fake_conns(u8 nid, const u8 **list) {
    static const u8 SPEAKER[] = { 0x0e, 0x0f, 0x10, 0x11, 0x0c };
    static const u8 MIXER[] = { 0x0b, 0x03 };
    static const u8 RANGE[] = { 0x0e, 0x91, 0x0c };
    if (codec_bare == 3 && nid == 0x0d) { *list = RANGE; return 3; }
    static const u8 HEADPHONE[] = { 0x07 };
    static const u8 SELECTOR[] = { 0x04 };
    if (codec_bare == 1 || (codec_bare == 2 && nid == 0x0d)) return 0;
    switch (nid) {
        case 0x0d: *list = SPEAKER; return 5;
        case 0x0c: *list = MIXER; return 2;
        case 0x0a: *list = HEADPHONE; return 1;
        case 0x07: *list = SELECTOR; return 1;
        default: return 0;
    }
}

static bool fake_codec(u8 nid, u32 payload, u32 *out) {
    u32 verb = payload >> 8, low = payload & 0xFF;
    u32 v = 0;
    if (verb == 0xF00) {                         /* a parameter */
        if (low == 0x04) v = nid == 0 ? (0x01u << 16) | 1 : nid == 0x01 ? (0x02u << 16) | 0x1E : 0;
        else if (low == 0x05) v = nid == 0x01 ? 1 : 0;
        else if (low == 0x09) {
            u32 t = fake_widget_type(nid);
            v = ((t & 0x0F) << 20) | ((t & 0x80) ? (1u << 3) | (1u << 1) : 0);
        }
        else if (low == 0x0D) v = (!codec_bare && nid == 0x0c) ? 0x80051F17u : 0;
        else if (low == 0x12) v = (!codec_bare && nid == 0x01) ? 0x80055740u : 0;
        else if (low == 0x0C) v = (nid == 0x0a || nid == 0x0d) ? (1u << 4) : 0;
        else if (low == 0x0E) { const u8 *l; v = (u32)fake_conns(nid, &l); }
    } else if (verb == 0xF02) {                  /* four entries from low, rounded down */
        const u8 *l;
        int n = fake_conns(nid, &l);
        for (int k = 0; k < 4; k++) {
            int at = (int)(low & ~3u) + k;
            if (at < n) v |= (u32)l[at] << (8 * k);
        }
    } else if (verb == 0xF1C) {                  /* the pin's configuration default */
        if (nid == 0x0d) v = (2u << 30) | (1u << 20);   /* fixed, a speaker */
        if (nid == 0x0a) v = (0u << 30) | (2u << 20);   /* a socket, headphones */
    } else if (ncodec_log < CODEC_LOG) {
        codec_log[ncodec_log].nid = nid;
        codec_log[ncodec_log].payload = payload;
        ncodec_log++;
    }
    if (out) *out = v;
    return true;
}

static bool codec_was_told(u8 nid, u32 payload) {
    for (int i = 0; i < ncodec_log; i++)
        if (codec_log[i].nid == nid && codec_log[i].payload == payload) return true;
    return false;
}

static void test_codec_routes(void) {
    u8 pin = 0, dac = 0;
    ncodec_log = 0;
    codec_bare = 0;
    bool found = hda_test_route(fake_codec, &pin, &dac);
    ok("a route goes from the speaker, past a mixer, to the converter behind it",
       found && pin == 0x0d && dac == 0x03);
    ok("the pin is told to take the fifth of its five inputs", codec_was_told(0x0d, 0x70104));
    ok("the mixer's input from the converter is unmuted, at its own nought decibels",
       codec_was_told(0x0c, 0x37117));
    ok("and the pin is switched to output with its amplifier at the group's nought decibels",
       codec_was_told(0x0d, 0x707C0) && codec_was_told(0x0d, 0x70C02) && codec_was_told(0x0d, 0x3B040)
       && codec_was_told(0x03, 0x3B040));

    ncodec_log = 0;
    codec_bare = 3;
    found = hda_test_route(fake_codec, &pin, &dac);
    ok("HDA expands connection ranges before selecting the fifth input",
       found && pin == 0x0d && dac == 3 && codec_was_told(0x0d, 0x70104));
    ncodec_log = 0;
    codec_bare = 2;
    found = hda_test_route(fake_codec, &pin, &dac);
    ok("a connected headphone path wins over a speaker with no connection list",
       found && pin == 0x0a && dac == 0x04);
    ncodec_log = 0;
    codec_bare = 1;
    found = hda_test_route(fake_codec, &pin, &dac);
    ok("a codec that describes no connections still plays through its first converter",
       found && pin == 0x0d && dac == 0x02);
    ok("and an amplifier that describes nothing is asked for the most",
       codec_was_told(0x0d, 0x3B07F) && codec_was_told(0x02, 0x3B07F));
    codec_bare = 0;
}

/* --- the ES1371, simulated ---------------------------------------------------
 *
 * QEMU has the ES1370 only, and VMware gives most guests the ES1371, so its
 * front end is run here against a chip simulated as its manual has it: the
 * converter's state shows only while a write asks for it, cycling through
 * three; it locks for good if switched on with a channel it runs not set
 * up; the codec's port is busy for a while after each command, a read is
 * answered once it is not, and a write is safe only in the converter's
 * first state. */
static struct {
    u16  ram[0x80];
    u32  src;                   /* the converter's switches and address */
    u16  latch;                 /* the word last asked for */
    bool show;
    u32  state, last_state;
    bool locked;
    u16  ac97[0x40];
    u32  busy_reads, reads_26;
    bool answered;
    u16  answer;
    int  writes, writes_free, clobbered;
} es;

static void es_ac97_reset(void) {
    memset(es.ac97, 0, sizeof es.ac97);
    es.ac97[0x02 / 2] = es.ac97[0x04 / 2] = es.ac97[0x06 / 2] = 0x8000;
    es.ac97[0x18 / 2] = 0x8808;
    es.ac97[0x7C / 2] = 0x8384;
    es.ac97[0x7E / 2] = 0x7609;
    es.reads_26 = 0;
}

/* Whether a channel's numbers are set: its truncation and its integer
   registers, nought in a file just cleared. */
static bool es_channel_set(u32 base) {
    return es.ram[base] && es.ram[base + 1];
}

static u32 fake_ens(u16 reg, u32 v, bool write) {
    if (reg == 0x10) {
        if (!write) {
            u32 r = (es.locked ? (1u << 23) : 0) | (es.src & (0xFu << 19)) | es.latch;
            if (es.show) {
                static const u32 STATES[3] = { 0, 0x00010000u, 0x00020000u };
                es.last_state = STATES[es.state];
                es.state = (es.state + 1) % 3;
                r |= es.last_state;
            } else {
                es.last_state = 0x00070000u;
                r |= es.last_state;
            }
            return r;
        }
        if (es.locked) return 0;
        u32 addr = (v >> 25) & 0x7F;
        if (v & (1u << 24)) es.ram[addr] = (u16)v;
        else es.latch = es.ram[addr];
        es.src = v;
        es.show = (v & (1u << 16)) != 0;
        if (!(v & (1u << 22))) {                     /* the converter on */
            if ((!(v & (1u << 21)) && !es_channel_set(0x70)) ||
                (!(v & (1u << 20)) && !es_channel_set(0x74)) ||
                (!(v & (1u << 19)) && !es_channel_set(0x78)))
                es.locked = true;
        }
        return 0;
    }
    if (reg == 0x14) {
        if (!write) {
            if (es.busy_reads) { es.busy_reads--; return 1u << 30; }
            return es.answered ? (1u << 31) | es.answer : 0;
        }
        if (es.busy_reads) es.clobbered++;
        u32 r = (v >> 16) & 0x7F;
        es.busy_reads = 2;
        if (v & (1u << 23)) {                        /* a read */
            es.answer = es.ac97[r / 2];
            if (r == 0x26) es.answer = ++es.reads_26 >= 3 ? 0x000F : 0x0003;
            es.answered = true;
            return 0;
        }
        es.answered = false;
        es.writes++;
        if (es.show && es.last_state == 0x00010000u) es.writes_free++;
        if (r == 0) es_ac97_reset();
        else es.ac97[r / 2] = (u16)v;
        return 0;
    }
    return 0;
}

static void test_es1371(void) {
    memset(&es, 0, sizeof es);
    es_ac97_reset();
    es.ac97[0x02 / 2] = 0x1F1F;                      /* found turned down */
    u32 codec = 0;
    ens_test_1371(fake_ens, 44100, &codec);
    ok("the converter is switched on only with every channel it runs set up",
       !es.locked && !(es.src & (1u << 22)));
    /* 44100 against the 3 kHz the converter counts in, in fifteen bits of
       fraction: 481690, so 0x3800 in the integer register's top and 22938. */
    ok("and its second playback channel runs at the rate asked for",
       (es.ram[0x75] & 0xFC00) == 0x3800 && es.ram[0x77] == 22938);
    ok("every word to the codec goes in the converter's free state, none over another",
       es.writes >= 6 && es.writes == es.writes_free && !es.clobbered);
    ok("master, headphones and pcm are left unmuted at unity",
       es.ac97[0x02 / 2] == 0 && es.ac97[0x04 / 2] == 0 && es.ac97[0x18 / 2] == 0x0808);
    ok("the codec's ready sections are waited for and its name read for the log",
       es.reads_26 >= 3 && codec == 0x83847609u);
}

static void test_sound(void) {
    if (!sound_present()) { kprintf("  SKIP  no sound controller\n"); return; }

    ok("the ring the controller reads starts on a 128-byte boundary",
       ((u64)sound_ring_address() & 127) == 0);

    ok("it says what rate it is running at",
       sound_rate() >= 8000 && sound_rate() <= 96000);
    ok("and how many channels it has",
       sound_channels() >= 1 && sound_channels() <= 8);

    /* How far the hardware got in a fifth of a second, against how far a
       part running at the rate it claims would have got. Nothing else here
       is evidence: this is the hardware reporting its own position, and a
       controller that was set up and never started reports the same number
       forever. */
    u32 frame = sound_channels() * 2;
    u64 a = sound_played();
    sleep_ms(200);
    u64 moved = sound_played() - a;
    u32 want = (sound_rate() / 5) * frame;

    kprintf("        the play position moved %d bytes in 200 ms, against "
            "%d at %d Hz%s\n", (u32)moved, want, sound_rate(),
            sound_clocked() ? " (timed, not from the controller)" : "");
    /* Within a factor of four, and no tighter, because what it is measured
       against is our own tick counter and under a hypervisor that is worth
       about as much as the check on it says. The same kernel on the same
       machine reads half of what it expects and then half again as much,
       depending on how many processors the host gave it.
     *
       What it catches is the thing that matters and has no slack in it at
       all: a controller that was found, configured, started and reports
       success while never reading a byte of the buffer reads zero here, and
       nothing else in this file can tell that apart from working. */
    ok("the play position advances at about the rate it claims",
       moved > (u64)want / 4 && moved < (u64)want * 4);

    /* Room to write into, so a program playing a stream need not wait in a
       write: with nothing queued more than a second of it, and after a
       write less by about what was written (the hardware reads on
       meanwhile, so a little is given back). */
    u32 empty = sound_room();
    ok("with nothing queued there is room for more than a second",
       empty > sound_rate() && empty <= 65536);
    static i16 quiet[4096 * 8];
    for (u32 i = 0; i < sizeof(quiet) / sizeof(quiet[0]); i++) quiet[i] = 0;
    u32 put = sound_write(quiet, 4096);
    u32 after = sound_room();
    ok("and a write takes room for what it wrote", put == 4096 && after < empty && empty - after > 2048);
    u32 queued = sound_queued();
    ok("and is counted as queued until it is played", queued <= 4096 && queued > 2048);

    /* The ring holds most notes whole; a note still lasts about its length,
       so a second one is a second note. */
    sound_tone(440, 600);
    u32 left = sound_queued();
    kprintf("        a 600 ms note came back with %d frames of it still queued\n", left);
    ok("a note comes back with no more than a third of a second left to play",
       left <= sound_rate() / 3 + 512);

    /* How long a note takes to hand over would say the same thing from the
       other side, and it is not checked here: it is measured in the ticks
       above, and under a hypervisor those are worth about as much as the
       check on them says they are. The position is the hardware's own
       answer and needs no clock of ours to read. */
}

int selftest_run(void) {
    passed = failed = 0;
    kprintf("\n=== zelr self test ===\n");
    kprintf("[string]\n");     test_string();
    kprintf("[the identity map]\n"); test_identity_map();
    kprintf("[physical memory]\n"); test_pmm();
    kprintf("[paging]\n");     test_paging();
    kprintf("[user access]\n"); test_user_access();
    kprintf("[heap]\n");       test_heap(); test_ring();
    kprintf("[filesystem]\n"); test_fs();
    kprintf("[paths]\n");      test_paths();
    kprintf("[directories]\n"); test_directories();
    kprintf("[open files]\n");  test_open_files(); test_pipe_big();
    kprintf("[timer]\n");      test_timer();
    kprintf("[interrupts]\n"); test_interrupts();
    kprintf("[disk]\n");       test_disk(); test_ahci_waits();
    kprintf("[fat]\n");        test_fat(); test_fat_names(); test_fat_big(); test_fat_io(); test_fs_lock();
    kprintf("[network]\n");    test_net();
    kprintf("[tcp]\n");        test_tcp();
    kprintf("[elf]\n");        test_elf();
    kprintf("[userspace]\n");  test_userspace(); test_spawn_zero(); test_oom_reported(); test_notice_call(); test_console_wait(); test_input_handover();
    kprintf("[video]\n");      test_video(); test_console();
    kprintf("[mouse]\n");      test_mouse(); test_mouse_edges();
    kprintf("[graphics]\n");   test_gfx(); test_frame_drawing();
    kprintf("[windows]\n");    test_wm(); test_wm_keys(); test_partial_frames(); test_lock_password();
    kprintf("[window server]\n"); test_winsrv(); test_window_lifetimes();
    kprintf("[built-in programs]\n"); test_builtin();
    kprintf("[theme]\n");      test_theme(); test_vmfit();
    kprintf("[taskbar]\n");    test_pins();
    kprintf("[live tree]\n"); test_live_tree();
    kprintf("[layout]\n");    test_layout();
    kprintf("[waiting]\n");    test_waiting();
    test_idle_accounting();
    kprintf("[trackpad]\n");   test_trackpad();
    kprintf("[crypto]\n");     test_crypto();
    kprintf("[sha-256]\n");    test_sha256();
    kprintf("[aes-gcm]\n");    test_gcm();
    kprintf("[x25519]\n");     test_x25519();
    kprintf("[rsa]\n");        test_rsa();
    kprintf("[p-256]\n");      test_p256(); test_p256_agree();
    kprintf("[sha-512]\n");    test_sha512();
    kprintf("[p-384]\n");      test_p384();
    kprintf("[certificates]\n"); test_x509();
    kprintf("[randomness]\n"); test_rng(); test_rng_call();
    kprintf("[tls 1.3]\n");    test_tls_schedule(); test_tls(); test_tls_order(); test_tls_alerts();
                               test_tls_retry();
    kprintf("[tls 1.2]\n");    test_tls12();
    kprintf("[wpa]\n");        test_wpa();
    kprintf("[ccmp]\n");       test_ccmp();
    kprintf("[wireless]\n");   test_wlan();
    kprintf("[wait timeouts]\n"); test_wait_timeout();
    kprintf("[processors]\n"); test_smp();
    kprintf("[black box]\n"); test_blackbox();
    kprintf("[acpi and pcie]\n"); test_pcie();
    kprintf("[interrupt routing]\n"); test_irqs();
    kprintf("[clipboard]\n"); test_clipboard();
    kprintf("[clock]\n"); test_clock();
    kprintf("[time zones]\n"); test_time_zones();
    kprintf("[file times]\n"); test_file_times();
    kprintf("[network time]\n"); test_network_time();
    kprintf("[screenshots]\n"); test_screenshots();
    kprintf("[codec routes]\n"); test_codec_routes();
    kprintf("[es1371]\n"); test_es1371();
    kprintf("[sound]\n"); test_sound();
    kprintf("[kernel stack]\n"); test_stack();
    /* Last, after every section has allocated and freed with the other
       tasks running beside it. */
    ok("the heap still adds up after all of that", heap_check());
    kprintf("\n%d passed, %d failed\n", passed, failed);
    kprintf(failed ? "SELFTEST_FAIL\n" : "SELFTEST_PASS\n");
    return failed;
}
