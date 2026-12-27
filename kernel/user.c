/* Building and launching ring 3 processes. */
#include "user.h"
#include "io.h"
#include "paging.h"
#include "pmm.h"
#include "sched.h"
#include "printf.h"
#include "string.h"
#include "fs.h"
#include "heap.h"
#include "elf.h"
#include "user.h"

/* A program is entered with the stack pointer on a sixteen byte boundary,
 * which is what System V says and what the startup code in sdk/zelr.h
 * is written against.
 *
 * It used to be eight below one, because every program's entry point was an
 * ordinary compiled function and a compiled function assumes a call pushed
 * a return address for it. Handing such a function an aligned pointer put
 * every sixteen byte slot in its frame eight bytes out, which nothing
 * noticed until the vector instructions went on: then the first aligned
 * move to one of those slots was a general protection fault, landing in
 * whatever function happened to be complicated enough for the compiler to
 * want a vector spill. The allocator test found it, and the same allocator
 * running twenty thousand rounds on the host without complaint is what said
 * the fault was not in the allocator at all.
 *
 * The entry point is startup code now rather than a function, and it does
 * its own aligning before it calls anything, which is how every other
 * machine arranges this.
 */
/* Sixteen pages, which is sixty four kilobytes.
 *
 * Four was enough for a program that draws a window and reads a key. It is
 * not enough for one that lays out a web page: a style sheet is matched
 * against a tree, and a tree is walked by descending it, so the depth of
 * the page is the depth of the walk. Nesting a hundred divs deep is not
 * unusual on the web and it is not the page being strange.
 *
 * Unlike the kernel's own stacks there is nothing underneath this one: only
 * these pages are mapped, so running off the end is a page fault naming the
 * program rather than silent damage to whatever was below. That is the
 * better failure of the two and it is still a failure, which is why the
 * number is chosen against what the work needs rather than left at what the
 * first program happened to use. */
#define USER_STACK_PAGES 16

extern u8 user_stub_start[], user_stub_end[];

/* Maps a fresh, zeroed frame into a user address space. Frames come from the
   identity mapped pool, so the kernel can still reach them by their physical
   address to fill them in. */
static u64 alloc_user_page(u64 dir, u64 virt) {
    u64 frame = pmm_alloc_frame();
    if (!frame) return 0;
    memset((void *)frame, 0, PAGE_SIZE);
    if (!map_page_in(dir, virt, frame, PTE_PRESENT | PTE_RW | PTE_USER)) {
        pmm_free_frame(frame);
        return 0;
    }
    return frame;
}

/* The stack a program starts on, and the words it starts with.
 *
 * System V says what is there when a process is entered, and this builds
 * exactly that, from the top of the last stack page downward:
 *
 *     the strings, argv[0] last so argv[0] is highest
 *     a null word            the environment, which is empty here
 *     a null word            the end of the vector
 *     argv[argc-1] .. argv[0]
 *     argc                   <- the stack pointer, on a 16 byte boundary
 *
 * It is built here rather than handed over through a system call because a
 * program's words have to be there before its first instruction runs. The
 * old arrangement was a single string in the task, copied out by a call the
 * program made at startup, and it needed interrupts off across creating the
 * task and filling the field in -- a task is runnable the moment it is on
 * the list, and a program that asked early enough would have found it empty.
 * Memory that is already on the stack cannot lose that race.
 *
 * It also means a program built somewhere else, by a toolchain that has
 * never heard of this kernel, finds its arguments where its startup code
 * already looks for them.
 */
bool user_build_stack(u64 dir, int argc, const char *const *argv,
                      u64 *rsp_out) {
    u64 top = 0;
    for (u64 i = 1; i <= USER_STACK_PAGES; i++) {
        u64 f = alloc_user_page(dir, USER_STACK_TOP - i * PAGE_SIZE);
        if (!f) return false;
        if (i == 1) top = f;                  /* the page the block goes in */
    }

    if (argc < 0) argc = 0;
    if (argc > USER_ARGV_MAX) return false;

    u8 *page = (u8 *)top;
    u64 at = PAGE_SIZE;                       /* an offset inside that page */
    u64 ptr[USER_ARGV_MAX];

    for (int i = argc - 1; i >= 0; i--) {
        const char *w = argv && argv[i] ? argv[i] : "";
        u64 n = strlen(w) + 1;
        if (n > at) return false;
        at -= n;
        memcpy(page + at, w, n);
        ptr[i] = USER_STACK_TOP - (PAGE_SIZE - at);
    }

    /* argc, the vector, and the two nulls that end the vector and the
       environment. Rounded down to sixteen so the entry point is reached on
       a boundary, which is what the ABI promises and what a compiler's
       aligned vector stores depend on. */
    u64 need = ((u64)argc + 3) * 8;
    if (need > at) return false;
    at = (at - need) & ~15ull;

    u64 *block = (u64 *)(page + at);
    block[0] = (u64)argc;
    for (int i = 0; i < argc; i++) block[1 + i] = ptr[i];
    block[1 + argc] = 0;                      /* the end of argv */
    block[2 + argc] = 0;                      /* and of an empty environ */

    if (rsp_out) *rsp_out = USER_STACK_TOP - (PAGE_SIZE - at);
    return true;
}

/* Copies a blob into consecutive user pages starting at base. */
static bool load_flat(u64 dir, u64 base, const u8 *data, u64 size) {
    u64 done = 0;
    while (done < size) {
        u64 frame = alloc_user_page(dir, base + done);
        if (!frame) return false;
        u64 n = size - done;
        if (n > PAGE_SIZE) n = PAGE_SIZE;
        memcpy((void *)frame, data + done, n);
        done += PAGE_SIZE;
    }
    return true;
}

/* --- the heap a program grows for itself ---------------------------------
 *
 * Release only whole pages. The allocator keeps the partial tail.
 */
static u64 faults_filled, pages_returned;
static void give_back(task_t *t, u64 first, u64 end) {
    bool changed = false;
    for (u64 a = first; a < end; a += PAGE_SIZE) {
        u64 phys = virt_to_phys_in(t->dir, a);
        if (!phys) continue;
        unmap_page_in(t->dir, a);
        pmm_free_frame(phys);
        pages_returned++;
        changed = true;
    }
    if (changed) paging_switch(t->dir);
}

static u64 reserved_bytes(task_t *t) {
    u64 total = (t->brk - t->brk_base + PAGE_SIZE-1) & ~(PAGE_SIZE-1);
    for (int i=0; i<t->nvma; i++)
        if (t->vma[i].base) total += t->vma[i].len;
    return total;
}

bool user_limit_memory(u64 bytes) {
    task_t *t = task_current();
    if (!t || !t->dir || !bytes || bytes > USER_MMAP_MAX-USER_HEAP_BASE ||
        (t->memory_limit && bytes > t->memory_limit) || reserved_bytes(t) > bytes)
        return false;
    t->memory_limit = bytes;
    return true;
}

u64 user_sbrk(i64 delta) {
    task_t *t = task_current();
    if (!t || !t->dir) return 0;

    if (!t->brk_base) {
        t->brk_base = USER_HEAP_BASE;
        t->brk = USER_HEAP_BASE;
    }
    u64 was = t->brk;
    if (delta == 0) return was;

    if (delta < 0) {
        u64 back = 0ull - (u64)delta;
        t->brk = back > was - t->brk_base ? t->brk_base : was - back;
        give_back(t, (t->brk + PAGE_SIZE-1) & ~(PAGE_SIZE-1), was);
        return was;
    }

    u64 want = was + (u64)delta;
    if (want < was) return 0;                     /* wrapped */
    if (want > USER_HEAP_MAX) return 0;

    u64 first = (was + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1);
    u64 last  = (want + PAGE_SIZE - 1) & ~(u64)(PAGE_SIZE - 1);
    if (t->memory_limit && reserved_bytes(t) + (last-first) > t->memory_limit) return 0;
    for (u64 va = first; va < last; va += PAGE_SIZE) {
        if (!alloc_user_page(t->dir, va)) {
            give_back(t, first, va);
            return 0;
        }
    }

    t->brk = want;
    return was;
}

/* --- what a program asked for, and what it has been given ----------------
 *
 * A mapping is a promise. user_mmap writes down a range and allocates
 * nothing; user_fault_fill hands over one page at a time as the program
 * reaches for them. So the cost of an address space is what it touches
 * rather than what it asked for, which is what lets an allocator ask for
 * room it might need.
 *
 * Anonymous only: a mapping is zeroed memory and nothing else. A file
 * mapping would need this to hold the file open behind the program's back,
 * or to remember a path and read it inside the fault handler, and neither
 * of those is a small thing done honestly. read() still reads files.
 */

/* Whether a range is one this program may reach for. */
static vma_t *vma_holding(task_t *t, u64 addr) {
    for (int i = 0; i < t->nvma; i++) {
        if (!t->vma[i].base) continue;
        if (addr >= t->vma[i].base && addr < t->vma[i].base + t->vma[i].len)
            return &t->vma[i];
    }
    return 0;
}

/* Cumulative counts, independent of the current process. */

u64 user_fills(void) { return faults_filled; }
u64 user_returns(void) { return pages_returned; }

static u64 place_mapping(task_t *t, int slot, u64 len, int prot, u64 start, u64 end) {
    /* A collision rules out every starting page before the end of the
       overlapping mapping. Skip directly there, even for sparse maps. */
    for (u64 at = start; at + len <= end;) {
        u64 next = at;
        for (int i = 0; i < t->nvma; i++) {
            const vma_t *v = &t->vma[i];
            if (v->base && v->base < at+len && v->base+v->len > next)
                next = v->base+v->len;
        }
        if (next != at) { at = next; continue; }
        t->vma[slot].base = at;
        t->vma[slot].len = len;
        t->vma[slot].prot = (u32)prot;
        return at;
    }

    return 0;
}

u64 user_mmap(u64 len, int prot) {
    task_t *t = task_current();
    if (!t || !t->dir || !len || (prot & ~(PROT_READ|PROT_WRITE))) return 0;
    if (len > USER_MMAP_MAX - USER_MMAP_BASE) return 0;

    len = (len + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    if (t->memory_limit && reserved_bytes(t)+len > t->memory_limit) return 0;
    int slot = -1;
    for (int i = 0; i < t->nvma; i++) if (!t->vma[i].base) { slot = i; break; }
    if (slot < 0 && t->nvma < VMA_MAX) slot = t->nvma++;
    if (slot < 0) return 0;                  /* too many; said rather than hidden */

    u64 at = place_mapping(t, slot, len, prot, USER_MMAP_BASE, USER_MMAP_MAX);
    if (at) return at;
    at = place_mapping(t, slot, len, prot, USER_MMAP_EXTRA, USER_MMAP_END);
    if (at) return at;
    t->vma[slot].base = 0;
    return 0;
}

/* Retain the mapping. Future faults supply fresh zero pages. */
bool user_discard(u64 at, u64 len) {
    task_t *t = task_current();
    if (!t || !t->dir || !len || ((at|len) & (PAGE_SIZE-1))) return false;
    vma_t *v = vma_holding(t, at);
    if (!v || len > v->len - (at-v->base)) return false;
    give_back(t, at, at+len);
    return true;
}

bool user_munmap(u64 at, u64 len) {
    task_t *t = task_current();
    if (!t || !t->dir || !len || len > USER_MMAP_MAX - USER_MMAP_BASE) return false;

    len = (len + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    at &= ~(PAGE_SIZE - 1);

    /* Whole ranges only. A partial unmap would mean splitting one entry
       into two and finding a slot for the second, which can fail -- and an
       unmap that fails halfway has taken the pages and kept the promise,
       which is the worst of both. */
    for (int i = 0; i < t->nvma; i++) {
        if (t->vma[i].base != at || t->vma[i].len != len) continue;

        give_back(t, at, at+len);
        t->vma[i].base = 0;
        t->vma[i].len = 0;
        return true;
    }
    return false;
}

bool user_fault_fill(u64 addr, u64 err) {
    /* Present already means this is not a page that was missing: it is a
       write to something read-only, which copy on write has already had its
       chance at. Filling here would hand over a second page and lose
       whatever was in the first. */
    if (err & 1) return false;

    task_t *t = task_current();
    if (!t || !t->dir) return false;

    /* The stack, which grows down.

       Every program has one and none of them asked for it, so it is not in
       the list below; it is a range like any other and this is the same
       filling, done for the region between where the stack started and how
       far down it is allowed to reach.

       A wild pointer that lands inside that range gets a page rather than
       an error, which is the price of not asking the program to declare
       its own stack. It is the program's own memory either way. */
    if ((addr < USER_STACK_TOP && addr >= USER_STACK_TOP - USER_STACK_MAX)
        || (addr >= t->zero_lo && addr < t->zero_hi)) {
        u64 page = addr & ~(PAGE_SIZE - 1);
        if (virt_to_phys_in(t->dir, page)) return true;

        u64 frame = pmm_alloc_frame();
        if (!frame) { t->oom_at = page; return false; }
        memset((void *)frame, 0, PAGE_SIZE);
        if (!map_page_in(t->dir, page, frame,
                         PTE_PRESENT | PTE_RW | PTE_USER)) {
            pmm_free_frame(frame);
            return false;
        }
        faults_filled++;
        return true;
    }

    vma_t *v = vma_holding(t, addr);
    if (!v || v->prot == PROT_NONE) return false;

    /* Writing to a range asked for read-only is the program's mistake, not
       a page that has not arrived. */
    if ((err & 2) && !(v->prot & PROT_WRITE)) return false;

    u64 page = addr & ~(PAGE_SIZE - 1);
    if (virt_to_phys_in(t->dir, page)) return true;   /* another processor won */

    u64 frame = pmm_alloc_frame();
    if (!frame) { t->oom_at = page; return false; }   /* out of memory: the program ends */
    memset((void *)frame, 0, PAGE_SIZE);

    u64 flags = PTE_PRESENT | PTE_USER;
    if (v->prot & PROT_WRITE) flags |= PTE_RW;
    if (!map_page_in(t->dir, page, frame, flags)) {
        pmm_free_frame(frame);
        return false;
    }
    faults_filled++;
    return true;
}

void user_drop_mappings(void) {
    task_t *t = task_current();
    if (!t) return;
    for (int i = 0; i < VMA_MAX; i++) { t->vma[i].base = 0; t->vma[i].len = 0; }
    t->nvma = 0;
}

int user_spawn_stub(const char *name) {
    u64 dir = paging_new_directory();
    if (!dir) return -1;

    u64 size = (u64)(user_stub_end - user_stub_start);
    u64 rsp = 0;
    if (!load_flat(dir, USER_CODE_BASE, user_stub_start, size) ||
        !user_build_stack(dir, 1, &name, &rsp)) {
        paging_free_directory(dir);
        return -2;
    }

    task_t *t = task_create_user(name, dir, USER_CODE_BASE, rsp, 0, 0);
    if (!t) { paging_free_directory(dir); return -3; }
    return (int)t->pid;
}

int user_spawn_flat(const char *name, const u8 *image, u32 size) {
    if (!image || size == 0) return -1;

    u64 dir = paging_new_directory();
    if (!dir) return -1;

    u64 rsp = 0;
    if (!load_flat(dir, USER_CODE_BASE, image, size) ||
        !user_build_stack(dir, 1, &name, &rsp)) {
        paging_free_directory(dir);
        return -2;
    }

    task_t *t = task_create_user(name, dir, USER_CODE_BASE, rsp, 0, 0);
    if (!t) { paging_free_directory(dir); return -3; }
    return (int)t->pid;
}

int user_spawn_elf(const char *name, const u8 *image, u32 size) {
    /* Started on its own name, which is what argv[0] is everywhere. */
    return user_spawn_elf_argv(name, image, size, 1, &name);
}

int user_spawn_elf_argv(const char *name, const u8 *image, u32 size,
                        int argc, const char *const *argv) {
    u64 dir = paging_new_directory();
    if (!dir) return ELF_ERR_MEMORY;

    u64 entry = 0;
    int rc = elf_load(dir, image, size, &entry);
    if (rc != ELF_OK) { paging_free_directory(dir); return rc; }
    u64 zlo, zhi;
    elf_zero_range(&zlo, &zhi);

    u64 rsp = 0;
    if (!user_build_stack(dir, argc, argv, &rsp)) {
        paging_free_directory(dir);
        return ELF_ERR_MEMORY;
    }

    task_t *t = task_create_user(name, dir, entry, rsp, zlo, zhi);
    if (!t) { paging_free_directory(dir); return ELF_ERR_MEMORY; }
    /* Nothing of the task's may be touched from here: it may have run, and
       ended, already. */
    u32 pid = t->pid;
    if (spawn_test_probe) spawn_test_probe(pid);
    return (int)pid;
}

void (*spawn_test_probe)(u32 pid);
