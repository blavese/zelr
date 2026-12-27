/* maptest — memory that costs what it is used rather than what it is asked
 * for.
 *
 * A mapping is a promise. Nothing is allocated when one is made; a page
 * arrives the first time the program touches one. The whole point of that
 * is a number, so this measures the number: it asks the machine how much
 * memory is free, maps sixty-four megabytes, and asks again. A kernel that
 * allocated on the promise loses sixty-four megabytes at that line. This one
 * should lose nothing worth measuring.
 *
 * Then it touches the pages one at a time and watches memory go down in step
 * with what it touched, which is the same claim from the other side.
 *
 * The rest is the things a mapping has to be, and each of them is a way to
 * get it wrong that looks fine from inside:
 *
 *   the pages are zeroed, because a page handed over with the last
 *     program's secrets in it is worse than no mapping at all
 *   what is written stays written, so the fault handler is not quietly
 *     handing over a fresh page every time
 *   unmapping gives the memory back
 *   an address just past the end is not the program's, and reaching for it
 *     ends the program rather than growing the mapping
 *   a child inherits the promise, and what it writes is its own
 */
#include "zelr.h"

static int fails = 0;

static void ok(const char *what, int cond) {
    puts(cond ? "  ok   " : "  FAIL ");
    puts(what);
    putc('\n');
    if (!cond) fails++;
}

#define MEG (1024u * 1024u)
#define BIG (64u * MEG)

static u32 free_kb(void) {
    zelr_sysinfo s;
    if (sysinfo(&s) != 0) return 0;
    return s.mem_free_kb;
}

/* Zero data the program never asked for at all: an eight megabyte table in
   its image, which the kernel gives a page at a time as it is touched, as it
   does a mapping. Given out at the start, as it was, the browser's six
   megabytes of tables were memory spent before a page was loaded. */
static volatile char zeros[8 * MEG];

/* 139 is what a program killed by a memory fault exits with. */
#define FAULTED 139

int main(void) {
    puts("maptest\n");

    /* --- a program's zero data costs what it touches -------------------- */
    volatile char *tail = sbrk(8192);
    if (tail) {
        tail[4096] = 11;
        u32 low = free_kb();
        sbrk(-4096);
        ok("heap shrink returns a frame", free_kb() >= low + 4);
        ok("regrown heap starts clean", sbrk(4096) == tail+4096 && !tail[4096]);
        sbrk(-8192);
    } else ok("heap allocation", 0);
    char *scratch = map(12288, PROT_READ|PROT_WRITE);
    if (scratch) {
        scratch[0] = scratch[4096] = scratch[8192] = 9;
        ok("discard is bounded", discard_pages(scratch+1,4096)<0 &&
           discard_pages(scratch+8192,8192)<0 && discard_pages(scratch,0)<0);
        ok("discard preserves neighbours", !discard_pages(scratch+4096,4096) &&
           scratch[0]==9 && !scratch[4096] && scratch[8192]==9);
        unmap(scratch,12288);
    } else ok("scratch allocation", 0);
    u32 zb = free_kb();
    for (u32 i = 0; i < 8; i++) zeros[i * MEG] = (char)(i + 1);
    int zcost = (int)zb - (int)free_kb();
    ok("touching eight pages of the program's zero data costs about eight pages", zcost >= 24 && zcost < 256);
    puts("      touching 8 pages of zero data moved memory by ");
    putn(zcost);
    puts(" KiB\n");
    int zread = 1;
    for (u32 i = 0; i < 8; i++) if (zeros[i * MEG] != (char)(i + 1) || zeros[i * MEG + 1] != 0) zread = 0;
    ok("and they keep what was written, zero where nothing was", zread);

    /* --- the promise costs nothing ------------------------------------- */
    u32 before = free_kb();
    ok("reject lengths that wrap during page rounding", !map(~0ull, PROT_READ));
    ok("reject unknown memory permissions", !map(4096, 8));
    char *p = (char *)map(BIG, PROT_READ | PROT_WRITE);
    ok("sixty-four megabytes can be asked for", p != 0);
    if (!p) { puts("MAPTEST_FAIL\n"); return 1; }

    u32 after_map = free_kb();
    int cost_kb = (int)before - (int)after_map;
    ok("and asking costs almost nothing", cost_kb < 256);
    puts("      asking for 65536 KiB moved memory by ");
    putn(cost_kb);
    puts(" KiB\n");

    /* --- and touching costs what it touched ---------------------------- */
    //
    // A page at a time, a megabyte apart, so each one is its own fault
    // rather than the same page written twice.
    for (u32 i = 0; i < 16; i++) p[i * MEG] = (char)(i + 1);
    u32 after_touch = free_kb();
    int touched_kb = (int)after_map - (int)after_touch;
    ok("and touching sixteen pages costs about sixteen pages",
       touched_kb >= 64 && touched_kb < 512);
    puts("      touching 16 pages moved memory by ");
    putn(touched_kb);
    puts(" KiB\n");

    /* --- what is in them ------------------------------------------------ */
    int zeroed = 1;
    for (u32 i = 0; i < 16; i++)
        for (u32 j = 1; j < 64; j++)
            if (p[i * MEG + j] != 0) zeroed = 0;
    ok("a page arrives zeroed", zeroed);

    int kept = 1;
    for (u32 i = 0; i < 16; i++)
        if (p[i * MEG] != (char)(i + 1)) kept = 0;
    ok("and what was written to it stays written", kept);

    /* --- a call writing into a page not yet touched ---------------------- */
    //
    // A page the program was promised is its own before it touches it, so
    // a system call can write its answer there. It was refused as a bad
    // pointer: the browser maps its page buffer and receives the network's
    // bytes straight into it.
    char here[128];
    int hl = getcwd(here, (int)sizeof(here));
    char *fresh = p + 50 * MEG + 123;          /* never touched */
    int fl = getcwd(fresh, 128);
    int same = hl > 0 && fl == hl;
    for (int i = 0; same && i <= hl; i++) if (fresh[i] != here[i]) same = 0;
    ok("a call can write into a mapped page the program has not touched", same);

    /* A buffer bigger than any path is a buffer, not an error: the call
       refused one past 128 bytes until 0.210.0. */
    int bl = getcwd(fresh + 4096, 4096);
    ok("getcwd takes a buffer bigger than any path", bl == hl);

    /* --- the end of it is the end of it --------------------------------- */
    //
    // One page past the mapping. A kernel that answers every fault by
    // handing over a page would grow the mapping forever and never say no,
    // which is a program that cannot be wrong about its own memory.
    int kid = fork();
    if (kid == 0) {
        volatile char *past = (volatile char *)(p + BIG);
        past[0] = 1;
        exit(0);
    }
    ok("and a page past the end is not the program's",
       kid > 0 && wait_for(kid) == FAULTED);

    /* --- a child inherits the promise ----------------------------------- */
    int heir = fork();
    if (heir == 0) {
        /* Not touched by the parent, so this page has never existed. */
        p[40 * MEG] = 42;
        exit(p[40 * MEG] == 42 ? 0 : 1);
    }
    ok("a child can use what its parent mapped",
       heir > 0 && wait_for(heir) == 0);

    /* What the child wrote is the child's. The page was never in this
       program's copy of the address space, so it is still not. */
    ok("and what the child wrote is the child's", p[40 * MEG] == 0);

    /* --- giving it back -------------------------------------------------- */
    ok("a mapping can be given back", unmap(p, BIG) == 0);

    /* Waited for, rather than read once. The two children above have ended,
       and what they held comes back when the kernel collects them, which it
       does on its own time rather than the moment wait_for returns: measured,
       about sixty kilobytes were still out just after the second one, and
       none three tenths of a second later. Read at once, the first run after
       a boot came out sixty eight kilobytes short and failed, on a kernel
       giving everything back. So it looks again for up to two seconds: pages
       that never come back still fail it. */
    u32 after_unmap = free_kb();
    for (int i = 0; i < 40 && (int)after_unmap - (int)after_touch < 48; i++) {
        sleep_ms(50);
        after_unmap = free_kb();
    }
    ok("and the pages that arrived come back",
       (int)after_unmap - (int)after_touch >= 48);
    puts("      giving it back moved memory by ");
    putn((int)after_unmap - (int)after_touch);
    puts(" KiB\n");

    /* And the range stops being the program's. */
    int gone = fork();
    if (gone == 0) { p[0] = 1; exit(0); }
    ok("and it is not the program's any more",
       gone > 0 && wait_for(gone) == FAULTED);

    /* --- more than the kernel will hold ---------------------------------- */
    zelr_sysinfo *ro = map(4096, PROT_READ);
    ok("system calls refuse read-only output pages", ro && sysinfo(ro) < 0);
    if (ro) unmap(ro,4096);
    zelr_sysinfo *shared = map(4096, PROT_READ|PROT_WRITE);
    if (shared) *(volatile char *)shared = 1;
    int child_writer = shared ? fork() : -1;
    if (child_writer == 0) exit(sysinfo(shared) == 0 ? 0 : 1);
    ok("system calls write to a private copy after fork",
       child_writer > 0 && wait_for(child_writer) == 0 && *(volatile char *)shared == 1);
    if (shared) unmap(shared,4096);
    volatile char *guard = map(4096, PROT_NONE);
    int probe = guard ? fork() : -1;
    if (probe == 0) { char v = guard[0]; exit(v); }
    ok("reserved guard pages cannot be read", probe > 0 && wait_for(probe) == FAULTED);
    if (guard) unmap((void *)guard, 4096);
    int capped = fork();
    if (!capped) {
        if (limit_memory(8192) || !sbrk(1)) exit(1);
        void *only = map(4096, PROT_READ);
        if (!only || map(1, PROT_READ) || sbrk(4096) || !limit_memory(4096)) exit(2);
        int sub = fork();
        if (!sub) exit(limit_memory(16384) < 0 && !map(1, PROT_READ) ? 0 : 3);
        if (sub < 0 || wait_for(sub) || unmap(only,4096) || !sbrk(4096)) exit(4);
        exit(0);
    }
    ok("combined heap and mapping limit survives fork and releases room",
       capped > 0 && wait_for(capped) == 0);
    /* Three large lazy reservations cannot all fit between the heap
       and image. Touch both ends and verify a released range is clean. */
    char *a = map(BIG, PROT_READ|PROT_WRITE);
    char *b = map(BIG, PROT_READ|PROT_WRITE);
    char *c = map(BIG, PROT_READ|PROT_WRITE);
    if (a && b && c) {
        a[0] = 1; b[0] = 2; c[0] = 3; c[BIG-1] = 4;
        ok("sparse mappings beyond the original gap stay independent",
           a[0] == 1 && b[0] == 2 && c[0] == 3 && c[BIG-1] == 4);
        ok("an extended mapping can be released", unmap(c, BIG) == 0);
        c = map(BIG, PROT_READ|PROT_WRITE);
        ok("a reused extended mapping has no old contents", c && !c[0] && !c[BIG-1]);
    } else ok("reserve several sparse mappings", 0);
    if (c) unmap(c, BIG);
    if (b) unmap(b, BIG);
    if (a) unmap(a, BIG);
    int held = 0;
    for (int i = 0; i < 32; i++)
        if (map(4096, PROT_READ | PROT_WRITE)) held++;
    ok("more mappings than there are slots is refused, not invented",
       held > 0 && held <= 16);
    puts("      ");
    putn(held);
    puts(" of 32 were given\n");

    puts(fails ? "MAPTEST_FAIL\n" : "MAPTEST_PASS\n");
    return fails ? 1 : 0;
}
