#pragma once
#include "fpu.h"
#include "types.h"
#include "idt.h"
#include "signal.h"

/* One range a program asked to have mapped. See task_t below. */
#define VMA_MAX 16

typedef struct {
    u64 base;                 /* page aligned, 0 when the slot is free */
    u64 len;                  /* a whole number of pages */
    u32 prot;                 /* PROT_READ, PROT_WRITE */
} vma_t;

/* Matches VFS_PATH_MAX. Spelled out rather than included, because the
   scheduler has no other reason to know about the filesystem. */
#define TASK_CWD_MAX 256

/* Every task gets a kernel stack of this size, and nothing grows one, so it
   has to be big enough for the deepest path in the kernel with an interrupt
   landing at the bottom of it.
 *
 * That path is certificate verification, and it is genuinely large: a
 * parsed certificate carries a 4096 bit modulus, and the modular
 * exponentiation underneath it holds five numbers of that size at once plus
 * a product one limb wider. It comes to a little over sixteen kilobytes,
 * which is what 16384 used to be, and the margin was 168 bytes. The timer
 * interrupt spends a few hundred of those the moment it lands in the middle
 * of the arithmetic, and then it is the heap block underneath the stack
 * being written to rather than the stack. */
#define TASK_STACK_SIZE 32768u

/* BLOCKED is different from SLEEPING: a sleeping task has a time it wants to
   wake at, a blocked one is waiting for something to happen and may have no
   deadline at all. The scheduler skips both, but only one of them can be
   woken early by another task. */
typedef enum {
    TASK_READY, TASK_RUNNING, TASK_SLEEPING, TASK_BLOCKED, TASK_DEAD
} task_state_t;

/* The name of a state, for anything in the kernel that prints one. Written
   once because it was written twice: a table of four indexed by a state that
   has five in it read past the end of itself, and `ps` printed the bytes of
   whatever came after it in place of the word. */
const char *task_state_name(task_state_t s);

/* How many files one task can have open. Matches FD_MAX in include/fd.h,
   spelled out here for the same reason TASK_CWD_MAX is: the scheduler holds
   the array and has no other reason to know what is in it. kernel/fd.c
   asserts the two numbers are still the same. */
#define TASK_MAX_FD 16


typedef struct task {
    u64  rsp;                 /* saved kernel stack pointer */
    u64  stack_base;

    /* The floating point and vector registers, as FXSAVE writes them.
     *
       Sixteen bytes more than the instruction needs, because FXSAVE faults
       unless the address is 16 byte aligned and the heap this task record
       came from only promises 8. The extra is the slack the alignment is
       taken out of, which costs sixteen bytes per task and removes a whole
       class of fault that would otherwise depend on where the allocator
       happened to put things. */
    u8   fpu[FPU_AREA + 16];
    u32  pid;
    char name[32];
    task_state_t state;
    u64  wake_at;             /* tick to wake on; 0 means no deadline */
    const void *wait_on;      /* what it is blocked on, or null */
    int  exit_status;         /* what it returned, once it is dead */
    bool reaped;              /* somebody has collected that status */
    u64  died_at;             /* when it finished, for the grace period */
    u32  slices;              /* how many times it has been scheduled */

    /* Of those, the ones it spent halted waiting for something to happen.
       The scheduler cannot tell work from waiting: it hands out a slice on
       every tick to whatever is runnable, and a task sitting in a poll loop
       looks exactly like a task doing arithmetic. So the waiting says so
       itself, and slices minus these is what the task actually did. */
    u64  idle_ticks;
    u64  dir;                 /* address space, 0 means the kernel's */

    /* Where this program's heap has grown to.
     *
       Nothing in ring 3 could allocate at all before this: every program
       was a set of fixed arrays decided at compile time, and the browser's
       limit on how big a page it could show was a number in a header. A
       program asks for more by moving this, and the pages behind it are
       mapped as it moves.

       Zero until the first request, because a program that never allocates
       should not be charged a page for the privilege. */
    u64  brk, brk_base;
    u64  memory_limit;   /* 0 uses the full heap and mapping ranges */

    /* Who forked this one, so a program can be asked about its parent and so
       a wait can be refused when the waiter is not entitled to it. Zero for
       anything the kernel started itself. */
    u32  parent_pid;
    bool user;                /* runs in ring 3 */
    char cwd[TASK_CWD_MAX];   /* working directory, inherited at creation */

    /* The numbers this task uses for its open files, each an index into the
       machine's table of them, or -1. Per task rather than global, which is
       what makes 1 mean this program's output rather than whatever was
       opened ninth on this machine. Copied by fork and kept by exec. */
    i16  fd[TASK_MAX_FD];

    /* What has been raised against this task, a bit per signal. Acted on by
       the scheduler rather than at the end of a system call, because a
       program spinning in a loop makes no system calls and is exactly the
       program somebody is interrupting. */
    u32  sig_pending;

    /* Which signals are inside their own handler. A second one of the same
       kind is left pending until the first returns, which is what stops a
       handler that is slow to finish from being entered on top of itself
       until the stack runs out. */
    u32  sig_running;

    /* What this task wants done with each: SIG_DFL, SIG_IGN, or the address
       of a function in ring 3. One array rather than a disposition bitmask
       and a table, because two places saying what a signal means is how they
       come to disagree.

       Inherited across fork, because the child is the same program. Cleared
       by exec, because the new one is not, and a handler address that
       belonged to the old program is a jump into whatever is there now. */
    u64  sig_handler[SIG_MAX];

    /* What this program has asked to have mapped, and has not been given
       yet.
     *
       A mapping is a promise rather than memory: nothing is allocated when
       it is made, and a page appears the first time the program touches
       one. So this is the list the page fault handler consults to tell a
       program reaching for something it asked for from a program reaching
       for something that was never its.

       A fixed array, because it is read inside the fault handler and an
       allocation there is a fault inside a fault. Sixteen is what a
       program that maps its heap, a file and a guard page or two needs;
       asking for a seventeenth is refused and says so. */
    vma_t vma[VMA_MAX];
    int   nvma;

    /* The pages of its image that hold nothing but zeros (its .bss past the
       last page with bytes from the file), given a page only when first
       touched (elf.c, user_fault_fill); 0 and 0 for none. */
    u64   zero_lo, zero_hi;

    /* A page user_fault_fill could not give it, for want of a free frame: a
       fault there ends it as out of memory, which the log and the desktop
       say, rather than as a bad pointer (idt.c end_the_program). 0 for
       none. */
    u64   oom_at;

    /* Where a handler returns to: a few instructions in the program itself
       that ask the kernel to put the frame back. The kernel cannot supply
       this -- it has no code mapped in ring 3 -- so the program hands its
       address over when it asks for a handler. */
    u64  sig_trampoline;

    /* Which processor is running it, or -1. A task is one thread of
       execution and cannot be two, so a processor looking for something to
       run has to be able to see that another one already has this. With a
       single processor the question could not be asked. */
    int  on_cpu;

    struct task *next;
} task_t;

/* --- one lock for the kernel ----------------------------------------------
 *
 * A processor holds this whenever it is not executing ring 3 code: from the
 * moment an interrupt or a system call arrives from a program until the
 * moment it returns to one, and for the whole time it is running a task
 * that lives in the kernel.
 *
 * That is the coarsest lock there is and it is the honest one to start
 * with. The alternative is a lock on the heap, the task list, the
 * filesystem and every driver, which is not one change but forty, and the
 * first wrong one is a machine that corrupts itself occasionally.
 *
 * What it costs is that two processors cannot be inside the kernel at once.
 * What it does not cost is parallelism where it is worth having: ring 3 is
 * where programs spend their time, and nothing there holds it.
 *
 * The kernel is already non-preemptive, which is what makes this tractable.
 * System calls arrive through an interrupt gate, so the processor clears
 * the interrupt flag on the way in and no timer lands in the middle of one.
 * There is no path that takes this lock twice.
 */
void   kernel_lock_acquire(void);
bool   kernel_lock_try(void);
void   kernel_lock_release(void);
bool   kernel_lock_held_here(void);

/* Whether a task is a processor's idle task. A processor asleep does not
   hold the kernel lock: holding it while doing nothing is how one sleeping
   processor would stop every other one from making a system call. */
bool   task_is_idle(const task_t *t);

/* Whether a processor is in its own idle task right now, which is the only
   place work handed to it (smp_run) is picked up. One running a program
   takes the wake-up and goes straight back to the program. */
bool   sched_cpu_idle(u32 cpu);

/* For the self test: whether the collector would free this task's record,
   stack and address space on its next pass. */
bool   sched_test_collectable(u32 pid);

/* For the self test: called while a new task is being joined to the ring,
   between finding the tail and linking to it. */
extern void (*sched_test_probe)(void);

/* A task's floating point state back to what a new program starts with,
   live registers included if it is running here. exec uses it. */
void   task_fpu_reset(task_t *t);

/* Counted where the switch happens, and reported by /sys/cpu. */
void   sched_note_user_slice(u32 cpu);

/* Paints a kernel stack the way task_create does, for a stack the
   scheduler did not allocate. Every task's stack carries a known pattern so
   that the bottom word can be checked on every switch and the paint left
   over says how deep the deepest path went. */
void   sched_paint_stack(u64 stack_base);

/* A processor that has just come up, adopting the stack it is standing on
   as its own idle task. Until it has a task record the scheduler cannot
   save anything about it, and the first interrupt would have nowhere to
   put the context it interrupted. */
void   sched_adopt_ap(u32 cpu, u64 stack_base);

void   sched_init(void);
task_t *task_create(const char *name, void (*entry)(void));

/* Builds a ring 3 task in its own address space. entry and stack_top are
   addresses in that space, not the kernel's; [zero_lo, zero_hi) are its
   pages of zeros the fault handler gives out (elf_zero_range), set before
   the task can run. */
task_t *task_create_user(const char *name, u64 dir, u64 entry, u64 stack_top,
                         u64 zero_lo, u64 zero_hi);

/* A copy of the calling task, sharing nothing but the code it was built
   from. `frame` is the interrupt frame the caller will itself return
   through, and `child_rax` is what the copy finds in the register the
   system call's answer arrives in. */
task_t *task_fork(const char *name, u64 dir, const registers_t *frame,
                  u64 child_rax);
void   sched_start(void);

/* Ends the running task with a status somebody may later collect. */
void   task_exit_with(int status);
void   task_exit(void);
void   task_sleep(u32 ms);

/* Parks the processor until something happens, and does not count the time
   against the task. For a loop that has nothing to do until input arrives or
   the next frame is due: it is a halt, so any interrupt ends it, and the
   ticks it slept through are taken off what the task is charged for. */
void   task_idle_wait(void);
void   task_yield(void);
task_t *task_current(void);
task_t *task_list(void);

/* True while a pid is still in the run queue and not finished. */
bool   task_alive(u32 pid);

/* Blocks until the task finishes and returns what it exited with, or -1 if
   there is no such task. Collecting the status is what lets the task record
   finally be freed. */
int    task_wait(u32 pid);

/* Bytes of this task's kernel stack that nothing has written yet. Kernel
   stacks are painted at creation, so this is a high water mark and not a
   reading of where the stack happens to be now. Zero would mean the whole
   of it has been used, which is one step from using more than there is. */
u32    task_stack_headroom(const task_t *t);

u32    task_count(void);
u32    task_blocked_count(void);
task_t *task_by_pid(u32 pid);
