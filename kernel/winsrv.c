/* The window server.
 *
 * A graphical program in ring 3 cannot touch the framebuffer and cannot be
 * handed a kernel pointer, so the surface it draws into has to be mapped
 * into its own address space. That is the whole job here:
 *
 *   - a window's pixels are allocated page aligned, so whole pages can be
 *     handed out without exposing anything else that shares them
 *   - those pages are mapped into the caller's directory with PTE_USER, at a
 *     fixed address the program is told about
 *   - the program draws into that memory directly, then asks for a repaint
 *
 * The kernel keeps the window; the program only ever gets a small integer
 * handle and a pointer to its own pixels. Nothing else crosses over.
 */
#include "winsrv.h"
#include "wm.h"
#include "paging.h"
#include "pmm.h"
#include "heap.h"
#include "sched.h"
#include "string.h"
#include "printf.h"
#include "io.h"
#include "fb.h"

/* The displayed buffer stays in the kernel. Keep its retirement link
   outside the pixel data so a pending compositor can still read it. */
typedef struct display_buffer {
    struct display_buffer *next;
    u32 pixels[];
} display_buffer;

typedef struct {
    bool      used, framed;
    u32       pid;             /* who owns it */
    window_t *win;
    u32      *raw;             /* what kmalloc returned, for kfree */
    u32      *pixels;          /* page aligned inside raw, and what is mapped */

    /* --- the one the desktop reads ---------------------------------------
     *
     * There was one surface. The program drew into it and the compositor
     * read it, the same memory, at whatever moment the compositor happened
     * to run -- and win_commit did not swap anything, it only said the
     * window had changed. So a program whose frame begins by painting over
     * everything genuinely contained, for a while, a background and nothing
     * else. The compositor is a task like any other and it ran in that gap.
     *
     * What that looked like was a maximised card game with no cards, no
     * seats and no buttons in it, which reads as a drawing fault and was a
     * timing one. Two programs carried a shadow buffer of their own to get
     * round it, which is a workaround every graphical program would have
     * had to repeat.
     *
     * So the window server keeps the second one, and every program gets it.
     * The program draws into `pixels`, which nothing else ever reads;
     * commit copies that into `shown`, which is what the window points at.
     *
     * The copy is not atomic -- three megabytes with the interrupts off
     * would stall the timer for milliseconds, which is a worse fault than
     * the one being fixed. What the compositor can still catch is part of
     * one finished frame and part of another, which for two frames of the
     * same window is nothing at all, and is a different thing from catching
     * a frame that has been erased and not yet redrawn. */
    display_buffer *shown_raw;
    u32      *shown;

    u64       bytes;           /* rounded up to whole pages */
    u64       user_addr;       /* where the owner sees it, 0 until mapped */
    u64       dir;             /* the address space it was mapped into */
} slot_t;

/* What a frame costs to publish, counted so /sys can be asked: commits, the
   bytes they copied, and the bytes looked at to find what to copy. */
static u64 published_frames, published_bytes, compared_bytes;

u64 winsrv_frames(void)  { return published_frames; }
u64 winsrv_bytes(void)   { return published_bytes; }

/* The copy, of what changed and nothing else.
 *
 * Every program here draws the whole of its surface and commits the whole
 * of it, whatever it changed: a caret blinking in a text field, one digit of
 * the calculator, a character typed at the terminal. So the copy compares
 * each row of x0..x1, y0..y1 with what the desktop is showing, copies the run
 * of it that differs, and says where all of that was, in out[4] as x0, y0,
 * x1, y1; false when nothing did, which is a commit with nothing to draw. The
 * desktop then draws that box and no more, whichever program it was and
 * however it drew.
 *
 * A row the same is one memcmp. Only the changed span uses the bulk copy path. */
static bool publish_diff(u32 *shown, const u32 *pixels, int cw,
                         int x0, int y0, int x1, int y1, int out[4]) {
    bool any = false;
    int bx0 = x1, by0 = y1, bx1 = x0, by1 = y0;
    for (int y = y0; y < y1; y++) {
        u32 *d = shown + (u64)y * (u64)cw;
        const u32 *b = pixels + (u64)y * (u64)cw;
        compared_bytes += (u64)(x1 - x0) * 4;
        if (memcmp(d + x0, b + x0, (u32)(x1 - x0) * 4) == 0) continue;
        int l = x0, r = x1 - 1;
        while (l<=r && d[l] == b[l]) l++;
        if (l>r) continue;
        while (r>l && d[r] == b[r]) r--;
        memcpy(d+l,b+l,(u64)(r-l+1)*sizeof(u32));
        published_bytes += (u64)(r - l + 1) * 4;
        if (l < bx0) bx0 = l;
        if (r + 1 > bx1) bx1 = r + 1;
        if (y < by0) by0 = y;
        by1 = y + 1;
        any = true;
    }
    out[0] = bx0; out[1] = by0; out[2] = bx1; out[3] = by1;
    return any;
}

/* Rows x..x+w of y..y+h of a slot's surface, which is cw pixels to a row
   (how the desktop reads it), and the window marked where they changed. */
static void publish(slot_t *s, int x, int y, int w, int h) {
    if (!s->shown || !s->pixels || !s->win) return;
    int box[4];
    published_frames++;
    if (publish_diff(s->shown, s->pixels, s->win->cw, x, y, x + w, y + h, box))
        wm_mark_dirty(s->win, box[0], box[1], box[2] - box[0], box[3] - box[1]);
}

/* For the self test, which gives it two buffers of its own. */
bool winsrv_test_diff(u32 *shown, const u32 *pixels, int cw, int x0, int y0,
                      int x1, int y1, int out[4]) {
    return publish_diff(shown, pixels, cw, x0, y0, x1, y1, out);
}

u64 winsrv_compared(void) { return compared_bytes; }

static slot_t slots[WINSRV_MAX];

/* Surfaces that have been swapped out and are waiting to be freed.
 *
 * The swap happens in the owning program's context, and the window manager
 * runs in another task that may be part way through compositing the very
 * buffer being replaced. Freeing it there and then would pull it out from
 * under that read, so it is parked here and released by the manager itself
 * at the top of a frame, where it is holding no pointer into one. */
static display_buffer *retired;

/* A burst of resizes must never evict a buffer before the frame ends.
   Linking the old allocation needs no extra memory under pressure. */
static void retire(display_buffer *old) {
    if (!old) return;
    bool were_on = interrupts_enabled();
    cli();
    old->next = retired;
    retired = old;
    if (were_on) sti();
}

void winsrv_reap_retired(void) {
    bool were_on = interrupts_enabled();
    cli();
    display_buffer *chain = retired;
    retired = 0;
    if (were_on) sti();
    while (chain) {
        display_buffer *next = chain->next;
        kfree(chain);
        chain = next;
    }
}

void winsrv_init(void) {
    memset(slots, 0, sizeof(slots));
    retired = 0;
}

/* Defined below, but every door into the server calls it first. */
static void apply_pending(slot_t *s);

static slot_t *lookup(u32 pid, int handle) {
    if (handle < 0 || handle >= WINSRV_MAX) return 0;
    slot_t *s = &slots[handle];
    if (!s->used || s->pid != pid) return 0;
    return s;
}

/* The window manager calls this when the close button is used. The program
   still owns its handle; it finds out through a WM_EV_CLOSE event. */
static void on_wm_close(window_t *w) {
    for (int i = 0; i < WINSRV_MAX; i++)
        if (slots[i].used && slots[i].win == w) slots[i].win = 0;
}

static void free_slot(slot_t *s) {
    if (s->user_addr && s->dir) {
        /* Named rather than assumed to be the live one. A program killed by
           something else has its windows released from the killer's context,
           and leaving those pages mapped while freeing them would point a
           task at memory that had been handed back. The address space itself
           is still there either way: it is freed when the task is reaped,
           which is always after this. */
        for (u64 off = 0; off < s->bytes; off += PAGE_SIZE)
            unmap_page_in(s->dir, s->user_addr + off);
    }
    if (s->win) { s->win->on_close = 0; wm_close(s->win); }
    if (s->raw) kfree(s->raw);
    retire(s->shown_raw);
    memset(s, 0, sizeof(*s));
}

int winsrv_create(u32 pid, const char *title, int cw, int ch) {
    if (!winsrv_valid_size(cw,ch)) return -1;

    int handle = -1;
    for (int i = 0; i < WINSRV_MAX; i++)
        if (!slots[i].used) { handle = i; break; }
    if (handle < 0) return -1;

    slot_t *s = &slots[handle];
    u64 bytes = ((u64)(cw * ch) * 4 + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    /* Over-allocate and align up. The heap is inside the identity mapped
       region, so an aligned virtual address is an aligned physical one, and
       the pages can be handed to a user directory as they are. */
    u32 *raw = (u32 *)kmalloc(bytes + PAGE_SIZE);
    if (!raw) return -1;
    u32 *pixels = (u32 *)(((u64)raw + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1));
    memset(pixels, 0, bytes);

    display_buffer *shown_raw = kmalloc(bytes + sizeof(*shown_raw));
    if (!shown_raw) { kfree(raw); return -1; }
    u32 *shown = shown_raw->pixels;
    memset(shown, 0, bytes);

    /* Cascade windows so two programs do not open on top of each other. The
       vertical step has to clear a title bar, or the window underneath is
       there but cannot be clicked on.
     *
     * Starting clear of the icon column, because the desktop icons are what
     * is there to look at when nothing is running and the first window used
     * to open square on top of them.
     *
     * Then pulled back on to the screen. The cascade walks right and down,
     * and a window wide enough to begin with walks off the edge by the
     * fifth one: what opens is a title bar whose buttons are past the end
     * of the screen, so the window cannot be closed. */
    int step = handle % 5;
    int x = wm_icons_right() + 14 + step * 48, y = 36 + step * 38;

    int maxx = (int)fb_width() - (cw + WM_BORDER * 2);
    int maxy = wm_work_height() - (ch + WM_TOP + WM_BORDER);
    if (x > maxx) x = maxx;
    if (y > maxy) y = maxy;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    /* And a window too big for the cascade is pulled back to the same
       corner every time, so a second browser opened exactly over the first
       and looked like nothing had happened. Stepped back up and left from
       there while a window already has that corner. */
    for (int tries = 0; tries < 5 && (x > 0 || y > 0) && wm_corner_taken(x, y); tries++) {
        x = x > 48 ? x - 48 : 0;
        y = y > 38 ? y - 38 : 0;
    }
    window_t *w = wm_create_on(title, x, y, cw, ch, shown);
    if (!w) { kfree(raw); kfree(shown_raw); return -1; }

    /* Which program this is. The task was named after the path it was
       loaded from, which is what the taskbar matches a pinned app against. */
    task_t *owner = task_by_pid(pid);
    if (owner) {
        strncpy(w->app, owner->name, sizeof(w->app) - 1);
        w->app[sizeof(w->app) - 1] = 0;
    }

    w->on_close = on_wm_close;

    s->used = true;
    s->framed = false;
    s->pid = pid;
    s->win = w;
    s->raw = raw;                 /* kfree wants the address kmalloc returned */
    s->pixels = pixels;           /* the mapping starts here, not at raw */
    s->shown_raw = shown_raw;
    s->shown = shown;
    s->bytes = bytes;
    s->user_addr = 0;
    s->dir = 0;
    return handle;
}

u64 winsrv_surface(u32 pid, int handle, u64 dir) {
    slot_t *s = lookup(pid, handle);
    if (!s) return 0;
    if (!s->framed) apply_pending(s);
    if (s->user_addr) return s->user_addr;

    u64 base = WINSRV_SURFACE_BASE + (u64)handle * WINSRV_SURFACE_STEP;
    for (u64 off = 0; off < s->bytes; off += PAGE_SIZE) {
        u64 phys = (u64)s->pixels + off;      /* identity mapped, so this is it */
        if (!map_page_in(dir, base + off, phys, PTE_PRESENT | PTE_RW | PTE_USER | PTE_BORROWED)) {
            for (u64 back = 0; back < off; back += PAGE_SIZE) unmap_page_in(dir, base + back);
            return 0;
        }
    }

    s->user_addr = base;
    s->dir = dir;
    return base;
}

/* Opt-in frame boundary. A callback, event poll or partial commit may
   happen halfway through painting. Never remap the surface there. */
int winsrv_begin_frame(u32 pid, int handle) {
    slot_t *s = lookup(pid, handle);
    if (!s || !s->win) return -1;
    s->framed = true;
    apply_pending(s);
    return (s->win->cw << 16) | s->win->ch;
}

int winsrv_size(u32 pid, int handle) {
    slot_t *s = lookup(pid, handle);
    if (!s || !s->win) return -1;
    if (!s->framed) apply_pending(s);
    return (s->win->cw << 16) | (s->win->ch & 0xFFFF);
}

bool winsrv_poll(u32 pid, int handle, wm_event_t *out) {
    slot_t *s = lookup(pid, handle);
    if (!s) return false;
    if (!s->framed) apply_pending(s);
    if (!s->win) {
        /* The window is gone but the program has not noticed yet. */
        out->type = WM_EV_CLOSE;
        out->x = out->y = 0;
        out->buttons = out->key = 0;
        return true;
    }
    if (!wm_pop_event(s->win, out)) return false;
    if (out->type==WM_EV_RESIZE && !s->framed) {
        out->x=s->win->cw;
        out->y=s->win->ch;
    }
    return true;
}

int winsrv_pending(u32 pid, int handle) {
    slot_t *s = lookup(pid, handle);
    if (!s) return -1;
    if (!s->framed) apply_pending(s);
    if (!s->win) return 1;
    return s->win->want_cw || wm_has_event(s->win) ? 1 : 0;
}

/* Swaps a window's pixels for a new block of a different size.
 *
 * The mapping has to end up at the same user address, because the program
 * was given that address once and has no reason to ask again. So the old
 * pages are unmapped from under it and the new ones put in their place,
 * which is only safe because nothing else can run in that address space
 * while this is happening. */
static bool resize_slot(slot_t *s, int cw, int ch) {
    if (!winsrv_valid_size(cw,ch)) return false;
    if (!s->win) return false;
    if (s->win->cw == cw && s->win->ch == ch) return true;

    /* This must be the owning program's own address space, because the
       mapping is about to be pulled apart and rebuilt underneath it. Called
       from anywhere else it would be doing that to a program that might be
       part way through a draw. */
    if (s->dir && paging_current_directory() != s->dir) return false;

    u64 bytes = ((u64)((u64)cw * (u64)ch) * 4 + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (bytes > WINSRV_SURFACE_STEP) return false;   /* would reach the next window */

    u32 *raw = (u32 *)kmalloc(bytes + PAGE_SIZE);
    if (!raw) return false;
    u32 *pixels = (u32 *)(((u64)raw + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1));
    memset(pixels, 0, bytes);

    display_buffer *shown_raw = kmalloc(bytes + sizeof(*shown_raw));
    if (!shown_raw) { kfree(raw); return false; }
    u32 *shown = shown_raw->pixels;
    memset(shown, 0, bytes);

    /* Remap in the owner's address space, which is almost never the live
       one: the resize is usually the window manager acting on a window
       belonging to a program that is not currently running. That is why
       every page here names its directory rather than assuming it.
       Dropping the bookkeeping and freeing the old pages instead would
       leave that program mapped to memory that had been handed back. */
    if (s->user_addr && s->dir) {
        for (u64 off = 0; off < s->bytes; off += PAGE_SIZE)
            unmap_page_in(s->dir, s->user_addr + off);

        for (u64 off = 0; off < bytes; off += PAGE_SIZE) {
            if (map_page_in(s->dir, s->user_addr + off, (u64)pixels + off,
                            PTE_PRESENT | PTE_RW | PTE_USER | PTE_BORROWED)) continue;
            /* Out of frames partway through. Put the old pages back rather
               than leaving the program with half a surface. */
            for (u64 back = 0; back < off; back += PAGE_SIZE)
                unmap_page_in(s->dir, s->user_addr + back);
            for (u64 old = 0; old < s->bytes; old += PAGE_SIZE)
                map_page_in(s->dir, s->user_addr + old, (u64)s->pixels + old,
                            PTE_PRESENT | PTE_RW | PTE_USER | PTE_BORROWED);
            kfree(raw);
            kfree(shown_raw);
            return false;
        }
    }

    /* Only the one the compositor reads has to be parked rather than
       freed: the manager may be part way through a pass over it. The one
       the program draws into is not read by anything else, and the program
       is the caller here, so it can go now. */
    if (s->raw) kfree(s->raw);
    display_buffer *old = s->shown_raw;
    s->raw = raw;
    s->pixels = pixels;
    s->shown_raw = shown_raw;
    s->shown = shown;
    s->bytes = bytes;

    /* The three fields the compositor reads together, changed together, so
       it cannot catch a new surface paired with the old dimensions and read
       past the end of it. */
    bool were_on = interrupts_enabled();
    cli();
    s->win->canvas = shown;
    s->win->cw = cw;
    s->win->ch = ch;
    if (were_on) sti();
    retire(old);

    s->win->dirty = true;
    wm_invalidate(s->win);
    return true;
}

/* Takes up a size the desktop asked for, if one is waiting. Every way into
   the server goes through here first, so the swap always happens on a call
   the program made rather than at a moment chosen for it. */
static void apply_pending(slot_t *s) {
    if (!s->win || !s->win->want_cw || !s->win->want_ch) return;
    int cw = s->win->want_cw, ch = s->win->want_ch;
    s->win->want_cw = s->win->want_ch = 0;
    if (!resize_slot(s, cw, ch) && s->win) {
        /* A failed allocation must leave the existing surface usable. */
        s->win->snap_zone=SNAP_NONE;
        wm_invalidate(s->win);
    }
}

bool winsrv_resize(u32 pid, int handle, int cw, int ch) {
    slot_t *s = lookup(pid, handle);
    if (!s || !s->win || !winsrv_valid_size(cw,ch)) return false;
    s->win->want_cw = s->win->want_ch = 0;
    return resize_slot(s, cw, ch);
}

int winsrv_display_trial(u32 pid, int handle, int width, int height) {
    slot_t *s = lookup(pid, handle);
    return s && s->win ? wm_display_trial(s->win, width, height) : -1;
}

bool winsrv_allow_resize(u32 pid, int handle) {
    slot_t *s = lookup(pid, handle);
    if (!s || !s->win) return false;
    s->win->resizable = true;
    return true;
}

bool winsrv_want_hover(u32 pid, int handle) {
    slot_t *s = lookup(pid, handle);
    if (!s || !s->win) return false;
    s->win->wants_hover = true;
    return true;
}

bool winsrv_want_escape(u32 pid, int handle) {
    slot_t *s = lookup(pid, handle);
    if (!s || !s->win) return false;
    s->win->wants_escape = true;
    return true;
}

/* What the window manager calls when it is the one doing the resizing.
   It only writes down the size and tells the program; the surface is left
   exactly as it is until the program next calls in. */
bool winsrv_resize_window(window_t *w, int cw, int ch) {
    if (!w) return false;
    if (!winsrv_valid_size(cw,ch)) return false;
    if (w->want_cw == cw && w->want_ch == ch) return true;
    /* Returning to the current size also cancels an unapplied resize.
       Tell the owner the final size even when no swap is needed. */
    bool same = w->cw == cw && w->ch == ch;
    if (same && !w->want_cw) return true;
    w->want_cw = same ? 0 : cw;
    w->want_ch = same ? 0 : ch;

    wm_event_t ev = { WM_EV_RESIZE, cw, ch, 0, 0 };
    wm_push_event(w, &ev);
    return true;
}

/* Commit now means what its name says.
 *
 * It used to mark the window dirty and nothing else: the pixels the
 * compositor read were the pixels the program was still writing, so there
 * was no moment a frame became finished. Now the finished frame is copied
 * where the desktop is looking, and only then is the window marked. */
bool winsrv_commit(u32 pid, int handle) {
    slot_t *s = lookup(pid, handle);
    if (!s || !s->win) return false;
    if (!s->framed) apply_pending(s);
    /* Only marked, and only where it changed: the desktop's next pass, a
       tick away at most, draws that and nothing else, or nothing at all
       while the window is put away. wm_invalidate asks for the whole screen,
       and every blink of a terminal's cursor drew the whole desktop. A new
       size (apply_pending, above) still asks for the whole screen, since
       the old one was bigger. */
    publish(s, 0, 0, s->win->cw, s->win->ch);
    return true;
}

bool winsrv_commit_rect(u32 pid, int handle, int x, int y, int w, int h) {
    slot_t *s = lookup(pid, handle);
    if (!s || !s->win) return false;
    /* A new size waiting is a new surface, and a rectangle of the old one
       means nothing in it: the whole of it is committed instead. */
    if (s->win->want_cw && s->win->want_ch) return winsrv_commit(pid, handle);

    /* In 64 bits: the numbers are the program's, and x + w can be made to
       wrap in 32. */
    i64 cw = s->win->cw, ch = s->win->ch;
    i64 x0 = x, y0 = y, x1 = x0 + w, y1 = y0 + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > cw) x1 = cw;
    if (y1 > ch) y1 = ch;
    if (x1 <= x0 || y1 <= y0) return true;        /* nothing, which is allowed */

    publish(s, (int)x0, (int)y0, (int)(x1 - x0), (int)(y1 - y0));
    return true;
}

bool winsrv_close(u32 pid, int handle) {
    slot_t *s = lookup(pid, handle);
    if (!s) return false;
    free_slot(s);
    return true;
}

window_t *winsrv_window(u32 pid, int handle) {
    slot_t *s = lookup(pid, handle);
    return s ? s->win : 0;
}

void winsrv_release(u32 pid) {
    for (int i = 0; i < WINSRV_MAX; i++)
        if (slots[i].used && slots[i].pid == pid) free_slot(&slots[i]);
}
