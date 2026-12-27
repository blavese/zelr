#pragma once
#include "types.h"
#include "wm.h"
#include "paging.h"

/* The window server: the half of the window manager that ring 3 can reach.
   It hands out window handles rather than pointers, and maps a window's
   pixels into the calling program's address space. */

#define WINSRV_MAX 8

/* Where a program's first surface appears in its own address space. Inside
   user space, well clear of where a program's own code and stack go.

   Display modes include portrait, ultrawide and UHD. Each slot reserves
   32 MiB of virtual address space. Only actual surface pages are backed. */
#define WINSRV_MAX_W 4096
#define WINSRV_MAX_H 4096
#define WINSRV_SURFACE_BASE (USER_SPACE_BASE + 0x60000000ull)
#define WINSRV_SURFACE_STEP 0x02000000ull

static inline bool winsrv_valid_size(int w, int h) {
    return w>=32 && h>=32 && w<=WINSRV_MAX_W && h<=WINSRV_MAX_H &&
           w*h<=3840*2160 && (u64)w*h*4<=WINSRV_SURFACE_STEP;
}

void winsrv_init(void);

int  winsrv_create(u32 pid, const char *title, int cw, int ch);

/* Gives a window a different size. The surface is reallocated and remapped
   at the same address the program already has, so its pointer stays good,
   but everything it drew is gone and it is told to draw again.

   Only windows whose owner asked to be resizable are ever resized, because
   a program that does not expect it would carry on writing to the size it
   last saw. */
bool winsrv_resize(u32 pid, int handle, int cw, int ch);
bool winsrv_want_hover(u32 pid, int handle);
bool winsrv_allow_resize(u32 pid, int handle);
int winsrv_display_trial(u32 pid, int handle, int width, int height);

/* The window's program has a use for Escape (SYS_WIN_ESCAPE). */
bool winsrv_want_escape(u32 pid, int handle);

/* The window manager's way in, for a window it is resizing itself. This
   only records the size; see the note on want_cw in wm.h. */
bool winsrv_resize_window(window_t *w, int cw, int ch);

/* Frees surfaces that have been replaced. Called by the window manager at a
   point where it is holding no pointer into one. */
void winsrv_reap_retired(void);
u64  winsrv_surface(u32 pid, int handle, u64 dir);   /* user address, or 0 */
int  winsrv_begin_frame(u32 pid, int handle);
int  winsrv_size(u32 pid, int handle);               /* cw << 16 | ch, or -1 */
bool winsrv_poll(u32 pid, int handle, wm_event_t *out);

/* Whether win_poll would hand over something now: 1 if an event is queued or
   the window has gone (that is a close waiting to be heard), 0 if not, -1 for
   a handle that is not this program's. */
int  winsrv_pending(u32 pid, int handle);
bool winsrv_commit(u32 pid, int handle);
/* Only x, y, w, h of the surface, clipped to it; nothing at all is still true. */
bool winsrv_commit_rect(u32 pid, int handle, int x, int y, int w, int h);

/* Both commits copy only what differs from what the desktop shows, and mark
   only that. winsrv_test_diff is that copy on two buffers of cw pixels to a
   row, over x0..x1, y0..y1: false if nothing differed, else the box round it
   in out[4] as x0, y0, x1, y1. winsrv_compared counts the bytes looked at. */
bool winsrv_test_diff(u32 *shown, const u32 *pixels, int cw, int x0, int y0,
                      int x1, int y1, int out[4]);
u64  winsrv_compared(void);
bool winsrv_close(u32 pid, int handle);

/* The window behind a handle, for kernel-side callers. Null if the handle is
   not this program's, or the window has already gone. */
window_t *winsrv_window(u32 pid, int handle);

/* Drops every window a task owned. Called when the task goes away, so a
   program that crashes does not leave a dead window on the desktop. */
void winsrv_release(u32 pid);
