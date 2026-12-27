/* A window manager.
 *
 * Windows are off-screen surfaces; the manager owns the chrome around them,
 * the stacking order and the pointer. Everything is composited into the
 * framebuffer's back buffer and pushed once per frame, so a window moving
 * over another never leaves a trail.
 *
 * Compositing writes rows with memcpy rather than going through fb_put per
 * pixel. At 1024x768 that is the difference between a desktop that drags
 * smoothly and one that does not. The chrome is the exception: rounded
 * corners and shadows read the framebuffer back, so they are drawn per pixel
 * and only around the edges of a window rather than across it.
 *
 * Nothing here picks its own colours. They all come from theme.c, which
 * reads a file a ring 3 program writes, which is how the settings window
 * changes the look of a desktop it cannot otherwise reach. */
#include "wm.h"
#include "fb.h"
#include "svga.h"
#include "gfx.h"
#include "font.h"
#include "theme.h"
#include "rtc.h"
#include "zone.h"
#include "mouse.h"
#include "keyboard.h"
#include "heap.h"
#include "string.h"
#include "printf.h"
#include "timer.h"
#include "vfs.h"
#include "user.h"
#include "elf.h"
#include "apps.h"
#include "winsrv.h"
#include "power.h"
#include "sound.h"
#include "bt.h"
#include "diskfs.h"
#include "fbcon.h"
#include "sched.h"
#include "wait.h"
#include "net.h"
#include "netdev.h"
#include "wifi.h"
#include "wlan.h"
#include "io.h"
#include "shot.h"
#include "sha256.h"

/* A bar that floats clear of the edges rather than one welded to them.
 *
 * It used to be flush to the bottom and the full width, and the reason
 * written down here was that a panel is part of the machine rather than a
 * card lying on the desktop. That was true of a panel made of the same grey
 * as a window. It is not true of one made of glass: a floating bar with the
 * wallpaper running underneath and past it on every side reads as a layer
 * above the desktop, which is what it is, and it gives the wallpaper its
 * corners back.
 *
 * Forty four pixels by default. It was thirty four, which was a strip, and
 * then fifty six, which was a slab: a floating bar is read as an object,
 * and an object a quarter the height of nothing on the screen is furniture
 * rather than a dock. Forty four clears a twenty pixel clock with air
 * around it and nothing more.
 *
 * By default, though, and not by decree. Every number on this bar is in
 * the settings file now, including whether it floats at all: a gap of
 * nought welds it back to the bottom edge, which is what it used to be and
 * what somebody may well want again.
 *
 * The names stay so the eighty places that use them do not change, and so
 * that none of them can hold a number the settings window has since moved.
 */
static int dock_h_now(void) {
    int v = theme()->dock_h;
    return v >= 20 ? v : 44;
}
static int dock_gap_now(void)  { int v = theme()->dock_gap;  return v >= 0 ? v : 14; }
static int dock_side_now(void) {
    /* Keep a page button and at least one app between the badge and tray
       when a large inset follows the desktop onto a smaller display. */
    int side = theme()->dock_side, limit = ((int)fb_width()-480)/2;
    if (side < 0) side = 16;
    return limit < 0 ? 0 : side > limit ? limit : side;
}
static int dock_r_now(void)    { int v = theme()->dock_radius; return v >= 0 ? v : 14; }

#define TASKBAR_H   dock_h_now()
#define TASKBAR_GAP dock_gap_now()
#define DOCK_SIDE   dock_side_now()
#define DOCK_R      dock_r_now()
#define TASKBAR_R   0

/* Where the panel sits when it is out. Where it is actually drawn is
   somewhere between that and off the bottom of the screen, because it tucks
   itself away for a window that wants the room; taskbar_y below says where,
   and everything that draws it or asks what is under the pointer goes
   through that one function so the two can never disagree. */
static int panel_rest_y(void) {
    return (int)fb_height() - TASKBAR_H - TASKBAR_GAP;
}

/* The badge, then the pinned apps, then a chip for each remaining window. */
#define TASKBAR_BADGE_W 76

/* Find, which is a button in the tray and not a bar down the middle.
 *
 * It was a bar down the middle: a wide field, the height of the dock, sat
 * in the centre of it. Two things were wrong with that and only one of them
 * was the size. It took the part of the bar the window chips grow into, so
 * a machine with a few windows open had nowhere to put them; and what it
 * did was open the launcher, which is to say it was a second way to start a
 * program and the desktop already had one.
 *
 * So it is a button the size of the other things in the tray, and what it
 * opens looks through what is on the screen rather than through the list of
 * programs. ctrl+f opens it too, which is where a person's hand already
 * goes when they want to find a word.
 *
 * The width setting is now the width of the bar that opens, which is the
 * only width there is left to set. */
static int dock_x(void);
static int dock_w(void);
static int taskbar_net_x(void);

#define FIND_W      26          /* the button, beside the other tray icons */
#define FINDBAR_H   38

static int findbar_w(void) {
    int v = theme()->dock_search_w;
    if (v < 120) v = 120;
    int room = (int)fb_width() - TASKBAR_GAP * 2;
    if (v > room) v = room;
    return v;
}

static int dock_x(void) { return DOCK_SIDE; }
static int dock_w(void) { return (int)fb_width() - DOCK_SIDE * 2; }

static int taskbar_bt_x(void) { return taskbar_net_x()-32; }
static int taskbar_find_x(void) { return taskbar_bt_x() - FIND_W - 6; }

static int taskbar_chips_x(void) {
    if (!theme()->dock_brand) return dock_x() + 16;
    return dock_x() + 16 + TASKBAR_BADGE_W + 18;
}

/* Where the row of window chips has to stop.
 *
 * At the tray, and at the field before it if there is one. The field is
 * centred in the bar and the chips grow from the left, which is fine while
 * the bar is wide and is a collision the moment it is not: with the dock
 * inset two hundred pixels a side, the first chip was drawn straight
 * through the middle of the field. Both the drawing and the hit test ask
 * this, so neither can be right about where a chip ends while the other is
 * wrong. */
static int taskbar_chips_end(void) {
    int end = taskbar_bt_x() - 8;
    if (theme()->dock_search) {
        int before = taskbar_find_x() - 6;
        if (before < end) end = before;
    }
    return end;
}
/* The volume button, left of the clock, and the little panel it opens. */
#define VOL_W      30
#define VOLPOP_W   208
#define VOLPOP_H   78
#define TRACK_ROW  40

/* And the network, left of that. */
#define NET_W      26
#define NETPOP_W   268
#define NETPOP_H   202

/* The launcher, in two columns.
 *
 * It was one: thirteen rows of one word each, which is a list rather than a
 * menu and which got taller every time the machine learned to do something
 * new. Thirteen is already most of the height of the screen and there is no
 * number of programs at which that stops being true.
 *
 * Two columns do not get taller. The left is what kind of thing you want,
 * the right is the things of that kind, and the panel is as tall as the
 * longest of those -- five rows today and five rows after another dozen
 * programs, because a dozen programs is two or three more categories at
 * most and a category costs one row.
 */
#define MENU_RAIL  132          /* the kinds, down the left */
#define MENU_PANE  152          /* the things of that kind */
#define MENU_PAD   10
#define MENU_W     (MENU_PAD * 2 + MENU_RAIL + MENU_PANE)
#define MENU_ITEM  32

/* An index into the panel that says which column it came from, so that one
   hover and one click handler can serve both and neither can mistake the
   third kind for the third program. */
#define MENU_RIGHT 100
#define SHADOW     5

static window_t *stack[WM_MAX_WINDOWS];   /* index 0 is the bottom */
static int  nwin;
static bool running;
static window_t *trial_owner;
static u64 trial_until;
static u32 trial_w, trial_h, prior_w, prior_h;
static bool trial_restore;

/* The window being used: the frontmost one on screen, or -1 when every one
   is put away. Putting a window away leaves it where it was in the stack,
   so the top of the stack is not always it -- and keys went to this one
   while alt+q closed the one on top, which could not be seen. */
static int focus_index(void) {
    for (int i = nwin - 1; i >= 0; i--)
        if (!stack[i]->minimized) return i;
    return -1;
}

static window_t *focused_window(void) {
    int i = focus_index();
    return i >= 0 ? stack[i] : 0;
}

static void cycle_forget(window_t *w);

/* How wide a window's button on the dock is. Asked by the drawing and by the
   hit test both, which measured the front window's title in bold while it
   was drawn in the regular weight, so the edge of that button, and of every
   one after it, was somewhere other than where it could be seen. */
static int chip_width(const window_t *w) {
    int tw = face_width(w->title, FACE_BODY) + 22;
    return tw > 160 ? 160 : tw;
}

static window_t *dragging;
static int drag_off_x, drag_off_y, drag_start_x, drag_start_y;
static window_t *mouse_capture;           /* gets moves until the button lifts */

/* Anchor each moving edge to the original pointer press. */
static window_t *resizing;
static int resize_off_x, resize_off_y;
static int resize_x, resize_y, resize_dx, resize_dy;
static int resize_cw, resize_ch;      /* the size the outline is showing */

/* Where a window would land if the drag ended now. Shown as an outline
   while the button is still down, which is the only way somebody can tell
   what is about to happen before it happens. */
static snap_t snap_preview, drag_origin;

/* Dragging a window quickly back and forth clears everything else out of
   the way. The positions are kept so the gesture can be recognised, which
   needs a few of them rather than just the last. */
#define SHAKE_SAMPLES 8
static int  shake_x[SHAKE_SAMPLES];
static u64  shake_t[SHAKE_SAMPLES];
static int  shake_n;

static u8  last_buttons;
static int last_mx, last_my;
static bool needs_composite = true;

/* Which button started whatever the pointer is holding -- a drag, a resize,
 * a capture, the volume slider -- so that letting go of that button is what
 * ends it.
 *
 * Only the left button's release used to count. A right press in a window's
 * content captured the pointer, a right press on the grip started a resize,
 * and letting go of the right button ended neither: every event after that
 * went to the captured window until somebody happened to click and release
 * the left button, and that click was itself delivered to the captured
 * window as a plain move rather than to whatever was under the pointer. */
static u8 held_button;

/* What of the screen has to reach video memory this frame.
 *
 * Drawing is into ordinary memory and costs almost nothing. Copying the
 * result out is ninety two per cent of a frame, measured, because video
 * memory is uncached and every write goes to the device rather than to a
 * cache line. A full screen copy is three megabytes at this size and twenty
 * at a laptop's, so a frame that only moved a menu should not pay for one.
 *
 * Whole is the default and everything that has ever asked for a frame still
 * gets one. Only the animation asks for less, and only because it knows
 * exactly what it touched. */
static bool frame_is_whole = true;

/* The union of everything that changed, when it is not the whole screen.
   Empty when x1 is not past x0. */
static int dmg_x0, dmg_y0, dmg_x1, dmg_y1;

/* Kept to the screen. A menu near the left edge or a window against the top
   damages from a negative place, and fb_flush_rect takes unsigned numbers:
   it read one as far past the edge and sent nothing at all, so a context
   menu opened at the left stayed half faded on the screen. */
static void damage(int x, int y, int w, int h) {
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > (int)fb_width())  x1 = (int)fb_width();
    if (y1 > (int)fb_height()) y1 = (int)fb_height();
    if (x1 <= x || y1 <= y) return;
    if (dmg_x1 <= dmg_x0) {                 /* first of this frame */
        dmg_x0 = x; dmg_y0 = y; dmg_x1 = x1; dmg_y1 = y1;
        return;
    }
    if (x < dmg_x0) dmg_x0 = x;
    if (y < dmg_y0) dmg_y0 = y;
    if (x1 > dmg_x1) dmg_x1 = x1;
    if (y1 > dmg_y1) dmg_y1 = y1;
}

/* One rectangle rather than a list. Two windows redrawing in opposite
   corners therefore cost the whole screen, which is the price of not
   keeping a list, and the case that matters is one thing moving. */
/* The desktop's loop sleeps until something is due (idle_ms), so anything
   that asks it for a frame from outside it -- a program's window opening,
   closing or redrawing -- wakes it; from inside it this costs a wake of
   nobody. */
static void need_frame(void) {
    needs_composite = true;
    frame_is_whole = true;
    input_wake();
}

/* Another frame, but only this much of it has to be sent. */
static void need_frame_in(int x, int y, int w, int h) {
    needs_composite = true;
    damage(x, y, w, h);
    input_wake();
}

/* --- things that move ----------------------------------------------------
 *
 * There is one way of doing this and everything uses it: whatever is moving
 * records the tick it started on, and asks here how far along it is. Nothing
 * owns a timer, nothing counts frames, and nothing has to be told to stop.
 * The compositor keeps painting while anything is still in flight and goes
 * back to sleep when nothing is.
 *
 * The clock runs at a hundred ticks a second, so the shortest transition
 * worth having is around ten of them. Faster than that and it arrives in a
 * frame or two, which is a jump with extra work.
 *
 * All of it is integer: this kernel is built with no floating point at all,
 * so the curve below is fixed point where 256 means finished.
 */
#define ANIM_FULL  256

/* How long each transition takes.
 *
 * Three constants in a fixed ratio to one another, moved together by one
 * setting: what a person means by "faster" is the whole desktop rather
 * than the launcher in particular, and three sliders would mostly be three
 * ways to make the desktop disagree with itself. A hundred and twenty is
 * what these were written at. */
static u32 anim_scale(u32 ms) {
    int k = theme()->anim_ms;
    if (k < 20) k = 120;
    return (ms * (u32)k) / 120;
}

#define MENU_MS    anim_scale(200)   /* the launcher arriving */
#define HOVER_MS   anim_scale(110)   /* a highlight under the pointer */

static u64 anim_len(u32 ms) {
    u64 n = ((u64)ms * timer_hz()) / 1000u;
    return n ? n : 1;
}

/* Fast to begin with and settling at the end, which is what makes a
   transition read as something arriving rather than a number changing.
   Cubic, so 1 - (1-p)^3. */
static u32 ease_out(u32 p) {
    if (p >= ANIM_FULL) return ANIM_FULL;
    u32 inv = ANIM_FULL - p;
    inv = (inv * inv) / ANIM_FULL;
    inv = (inv * (ANIM_FULL - p)) / ANIM_FULL;
    return ANIM_FULL - inv;
}

/* How far into a transition that began on this tick, 0 to 256.
 *
 * With animation switched off everything is already finished, which is the
 * whole of what the toggle in the settings program does. Before this it was
 * read from the file, written back to it, and never once looked at. */
static u32 phase_of(u64 since, u32 ms) {
    if (!since || !theme()->animate) return ANIM_FULL;
    u64 len = anim_len(ms);
    u64 gone = timer_ticks() - since;
    if (gone >= len) return ANIM_FULL;
    return ease_out((u32)((gone * ANIM_FULL) / len));
}

static bool still_moving(u64 since, u32 ms) {
    return since && phase_of(since, ms) < ANIM_FULL;
}

/* The volume panel, open when someone clicks the speaker. */
static bool volume_open;
static bool net_open, bt_open;
static unsigned bt_index;
static bt_view bt_seen;
static void bt_hide(void) {
    bt_open=false;
    memset(&bt_seen,0,sizeof bt_seen);
}
static bool notices_open;              /* alt+N: the notices given, newest first */
static bool volume_drag;
static int  volume_before_mute = 70;

/* The launcher. Open when someone clicks the desktop or the taskbar badge. */
/* Find: what is being looked for and what was found. Up here with the rest
   of the dock's state because the bar is drawn long before the code that
   works on it is reached. */
static bool find_open;

/* The screen locked (alt+L, or Lock in the launcher): see lock_screen. */
static bool locked;
static char find_q[64];
static int  find_qn;
static int  find_total;      /* how many times it appears, everywhere */
static int  find_windows;    /* how many windows had anything to look at */
static int  find_at;         /* which match return is on */
static int  find_win;        /* the window holding it, or -1 */

static bool menu_open;
static int  menu_x, menu_y;
static int  menu_hover = -1;
static int  menu_left = -1;         /* the item the pointer has just left */
static u64  menu_since;             /* when it opened */
static u64  menu_hover_since;       /* when the highlight last changed */
static int  menu_cat;               /* which kind the right column shows */

/* The desktop's own menu, which is a different thing from the launcher.
 *
 * A launcher answers "what can this machine run"; a menu on the desktop
 * answers "what can I do here, now, to this". They were the same panel
 * because there was only one panel, and the result was that the right
 * button on the wallpaper offered thirteen programs and nothing at all
 * about the wallpaper. */
static bool ctx_open;
static int  ctx_x, ctx_y;
static int  ctx_hover = -1, ctx_left = -1;
static u64  ctx_since, ctx_hover_since;

#define CTX_W    204
#define CTX_ITEM 30
#define CTX_PAD  8

static const struct {
    const char *label;
    const char *program;
} CTX[] = {
    { "Open terminal",     "/bin/term" },
    { "Browse files",      "/bin/files" },
    { "Select all",        0 },
    { "Personalise",       "/bin/settings" },
    { "Close all windows", 0 },
    { "System info",       0 },
    { "Arrange icons",     0 },
};
#define CTX_N ((int)(sizeof(CTX) / sizeof(CTX[0])))
#define CTX_H (CTX_N * CTX_ITEM + CTX_PAD * 2)

static u64 last_theme_check, last_host_check;
static u64 last_dock_look;                /* the once a second look at the clock */
static u32 passes;                        /* of the loop, for the self test and framecheck */
static u64 marked_at;                     /* the tick a commit was first waiting */
static u32 late_commits;                  /* drawn more than five ticks after */
static u32 lag_ticks, lag_count;          /* and the ticks each waited, added up */

/* What the launcher offers. A null program means the kernel handles it. */
typedef struct {
    const char *label;
    const char *program;
} mitem_t;

static const mitem_t M_WORK[] = {
    { "Terminal",     "/bin/term" },
    { "Files",        "/bin/files" },
    { "Notes",        "/bin/notes" },
    { "Sheet",        "/bin/sheet" },
    { "Calculator",   "/bin/calc" },
    { "Calendar",     "/bin/calendar" },
    { "Clock",        "/bin/clock" },
};
static const mitem_t M_WEB[] = {
    { "Browser",      "/bin/browser" },
};
static const mitem_t M_MEDIA[] = {
    { "Paint",        "/bin/paint" },
    { "Music",        "/bin/music" },
    { "Pictures",     "/bin/pictures" },
};
static const mitem_t M_SYSTEM[] = {
    { "Settings",     "/bin/settings" },
    { "Monitor",      "/bin/monitor" },
    { "Help",         "/bin/help" },
    { "System info",  0 },
};
static const mitem_t M_GAMES[] = {
    { "Blackjack",    "/bin/blackjack" },
    { "Poker",        "/bin/poker" },
    { "Roulette",     "/bin/roulette" },
    { "Solitaire",    "/bin/solitaire" },
};
static const mitem_t M_SESSION[] = {
    { "Lock the screen", 0 },
    { "Close all",    0 },
    { "Leave desktop", 0 },
    { "Shut down",    0 },
};

/* Games went in the day there was a game to put in them. A category with
   nothing in it is a promise the machine cannot keep -- a row that opens
   onto an empty column reads as something broken rather than as something
   not written yet -- which is why this row did not exist until it had two
   things under it. */
#define CAT(a) a, ((int)(sizeof(a) / sizeof((a)[0])))
static const struct {
    const char *name;
    const mitem_t *items;
    int n;
} MCAT[] = {
    { "Productivity", CAT(M_WORK)    },
    { "Internet",     CAT(M_WEB)     },
    { "Media",        CAT(M_MEDIA)   },
    { "Games",        CAT(M_GAMES)   },
    { "System",       CAT(M_SYSTEM)  },
    { "Session",      CAT(M_SESSION) },
};
#undef CAT

#define MCAT_N ((int)(sizeof(MCAT) / sizeof(MCAT[0])))

/* As tall as the taller column, worked out rather than written down: a
   constant here is one that is wrong the first time a category grows. */
static int menu_rows(void) {
    int rows = MCAT_N;
    for (int i = 0; i < MCAT_N; i++)
        if (MCAT[i].n > rows) rows = MCAT[i].n;
    return rows;
}

/* The height with nothing typed, which is also the most it can be: the
   panel is laid out upward from the dock, so this is the room reserved
   for it whatever it ends up showing. */
static int menu_full_h(void) { return MENU_PAD * 2 + menu_rows() * MENU_ITEM; }

/* --- what has been typed into the field on the dock -----------------------
 *
 * The field was drawn and did nothing. It looked like somewhere to type,
 * which is the whole reason it is the shape it is, and a field that looks
 * like somewhere to type and is not is worse than no field: every person
 * who tries it learns that this desktop's controls are decoration.
 *
 * What it does now is the ordinary thing. Anything typed while the
 * launcher is up goes in here, the panel shows what matches instead of the
 * kinds, and return runs the first of them. There is no index and no
 * ranking: thirteen labels is a loop.
 */
#define MENU_QMAX 24
#define MENU_HITS 4             /* the query takes the top row of the panel */

static char menu_q[MENU_QMAX + 1];
static int  menu_qn;

static char menu_low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

/* The query anywhere in the label, not only at the front: somebody after
   the browser may well type "web" or "brow", and one of those working
   while the other silently finds nothing is the kind of search that
   teaches people not to use it. */
static bool menu_matches(const char *label) {
    if (menu_qn <= 0) return true;
    for (int at = 0; label[at]; at++) {
        int i = 0;
        while (i < menu_qn && label[at + i]
               && menu_low(label[at + i]) == menu_low(menu_q[i])) i++;
        if (i == menu_qn) return true;
    }
    return false;
}

static int menu_hits(const mitem_t **out, int max) {
    int n = 0;
    for (int c = 0; c < MCAT_N; c++)
        for (int j = 0; j < MCAT[c].n; j++) {
            if (!menu_matches(MCAT[c].items[j].label)) continue;
            if (n < max) out[n] = &MCAT[c].items[j];
            n++;
        }
    return n < max ? n : max;
}

/* As tall as what is in it. A panel that stays five rows deep while it is
   showing one match is a box with a word at the top of it, and the empty
   four rows read as four things that failed to load. */
static int menu_h(void) {
    if (menu_qn <= 0) return menu_full_h();
    const mitem_t *hit[MENU_HITS];
    int n = menu_hits(hit, MENU_HITS);
    if (n < 1) n = 1;                 /* the row that says there are none */
    return MENU_PAD * 2 + (n + 1) * MENU_ITEM;
}

/* It shrinks upward, because it hangs from the dock. menu_y is where the
   full panel's top would be, and everything that draws or hits the panel
   goes through this so the two can never disagree about where it is. */
static int menu_top(void) { return menu_y + menu_full_h() - menu_h(); }

/* The two the rest of the kernel asks for through wm.h. Both fall back to
   what they used to be when nobody has said otherwise, which matters at
   boot: the self test builds windows before theme_init has run, and a
   title bar of nought pixels is a window with no title bar. */
int wm_title_h(void) {
    int v = theme()->title_h;
    return v >= 16 ? v : 32;
}

int wm_border(void) {
    int v = theme()->border;
    return (v >= 0 && v <= 8) ? v : 1;
}

bool wm_active(void) { return running; }

int wm_outer_w(const window_t *w) { return w->cw + WM_BORDER * 2; }
int wm_outer_h(const window_t *w) { return w->ch + WM_TOP + WM_BORDER; }

void wm_invalidate(window_t *w) {
    if (w) { w->dirty = true; w->dirty_x0 = w->dirty_x1 = 0; }   /* all of it */
    need_frame();
}

void wm_mark_dirty(window_t *w, int x, int y, int cw, int ch) {
    if (!w || cw <= 0 || ch <= 0) return;
    if (w->dirty && w->dirty_x1 <= w->dirty_x0) return;      /* all of it already */
    if (!w->dirty) {
        w->dirty_x0 = x; w->dirty_y0 = y; w->dirty_x1 = x + cw; w->dirty_y1 = y + ch;
    } else {
        if (x < w->dirty_x0) w->dirty_x0 = x;
        if (y < w->dirty_y0) w->dirty_y0 = y;
        if (x + cw > w->dirty_x1) w->dirty_x1 = x + cw;
        if (y + ch > w->dirty_y1) w->dirty_y1 = y + ch;
    }
    w->dirty = true;
    /* When it was asked for, for the count of commits drawn late; and the
       loop woken, which may be asleep until the next look at the clock. */
    if (!w->minimized && !marked_at) marked_at = timer_ticks();
    input_wake();
}

window_t *wm_create(const char *title, int x, int y, int cw, int ch) {
    return wm_create_on(title, x, y, cw, ch, 0);
}

window_t *wm_create_on(const char *title, int x, int y, int cw, int ch, u32 *canvas) {
    if (nwin >= WM_MAX_WINDOWS) return 0;

    window_t *w = (window_t *)kcalloc(sizeof(window_t));
    if (!w) return 0;
    w->canvas = canvas ? canvas : (u32 *)kmalloc((u32)(cw * ch) * 4);
    if (!w->canvas) { kfree(w); return 0; }

    w->x = x; w->y = y; w->cw = cw; w->ch = ch;
    strncpy(w->title, title, sizeof(w->title) - 1);
    w->open = true;
    w->dirty = true;
    w->owned_by_user = canvas != 0;
    if (!canvas) surf_clear(w->canvas, cw, ch, theme()->surface);

    stack[nwin++] = w;                    /* new windows open on top */
    need_frame();
    return w;
}

void wm_close(window_t *w) {
    if (!w) return;
    if (trial_owner == w) { trial_owner = 0; trial_restore = true; }
    if (w->owned_by_user) {
        /* Tell the owner rather than pulling the surface out from under it. */
        wm_event_t ev = { WM_EV_CLOSE, 0, 0, 0, 0 };
        wm_push_event(w, &ev);
    }
    if (w->on_close) w->on_close(w);
    for (int i = 0; i < nwin; i++) {
        if (stack[i] != w) continue;
        for (int j = i; j < nwin - 1; j++) stack[j] = stack[j + 1];
        nwin--;
        break;
    }
    /* Every hold the pointer can have on a window goes with the window.
       `resizing` was missing from this, so a window closed in the middle of
       a corner drag -- its program exited, or alt+q -- went on being drawn
       as an outline every frame from freed memory, and letting go of the
       button resized it: a queue push into the freed record for a program's
       window, and a kfree of whatever its canvas pointer had become for the
       kernel's own. */
    if (dragging == w) dragging = 0;
    if (mouse_capture == w) mouse_capture = 0;
    if (resizing == w) resizing = 0;
    if (!dragging && !mouse_capture && !resizing && !volume_drag) held_button = 0;
    cycle_forget(w);
    /* The window server owns its display buffers and retires them at
       the next frame boundary. Only free manager-owned surfaces here. */
    if (w->canvas && !w->owned_by_user) kfree(w->canvas);
    /* Anything asleep on this window finds it gone and hears a close, rather
       than sleeping on a record that is about to be somebody else's. */
    wake_all(w);
    kfree(w);
    need_frame();
}

void wm_raise(window_t *w) {
    if (nwin == 0 || stack[nwin - 1] == w) return;
    for (int i = 0; i < nwin; i++) {
        if (stack[i] != w) continue;
        for (int j = i; j < nwin - 1; j++) stack[j] = stack[j + 1];
        stack[nwin - 1] = w;
        need_frame();
        return;
    }
}

/* --- events for programs outside the kernel ----------------------------- */

void wm_push_event(window_t *w, const wm_event_t *ev) {
    if (!w) return;

    /* When a resize is superseded before the owner polls, only the
       latest size can match the surface the owner will receive. */
    if ((ev->type == WM_EV_RESIZE || ev->type == WM_EV_HOVER) && w->q_head != w->q_tail) {
        u32 last = (w->q_head + WM_EVENT_QUEUE - 1) % WM_EVENT_QUEUE;
        if (w->queue[last].type == ev->type) {
            w->queue[last] = *ev;
            wake_all(w);
            return;
        }
    }

    /* A pointer that has only moved overwrites the last move rather than
       queueing behind it. Where the pointer is now is the only thing a
       program wants out of a move, and the walk across the screen that gets
       it somewhere is thirty of them.

       This is what a full queue used to be made of, and the queue dropped
       whatever arrived while it was full. The thing that arrived was the
       press, the release turned up once the backlog had drained, and a
       release with no press before it sets nothing: the program sees the
       button go up from a state where it was already up. So the click did
       not happen, three times over, with the pointer sitting on the button
       in the photograph. Nothing in the path reports a dropped event, which
       is why this looked like the button not working.

       What must never be folded away is the event that changed the buttons,
       and being a move is not enough to say an event did not: the release
       is a mouse event with no buttons in it, and so is the move that comes
       after it. Folding the second into the first moves the release to
       wherever the pointer went next, which for a button means it was let
       go somewhere else and the click is lost again. So an event is only
       overwritten when it carries the same buttons as this one and as the
       one before it, which is what makes it a move and nothing else. */
    if (ev->type == WM_EV_MOUSE && !(ev->buttons & 0x80)
        && w->q_head != w->q_tail) {
        u32 last = (w->q_head + WM_EVENT_QUEUE - 1) % WM_EVENT_QUEUE;
        wm_event_t *prev = &w->queue[last];
        if (prev->type == WM_EV_MOUSE && prev->buttons == ev->buttons
            && w->q_prev_buttons == ev->buttons) {
            *prev = *ev;
            wake_all(w);
            return;
        }
    }

    u32 next = (w->q_head + 1) % WM_EVENT_QUEUE;
    if (next == w->q_tail) { wake_all(w); return; }   /* full: drop this one, keep the backlog */
    w->queue[w->q_head] = *ev;
    w->q_head = next;

    if (ev->type == WM_EV_MOUSE) {
        w->q_prev_buttons = w->q_last_buttons;
        w->q_last_buttons = ev->buttons;
    }
    wake_all(w);                            /* a program in win_wait for this window */
}

bool wm_pop_event(window_t *w, wm_event_t *out) {
    if (!w || w->q_head == w->q_tail) return false;
    *out = w->queue[w->q_tail];
    w->q_tail = (w->q_tail + 1) % WM_EVENT_QUEUE;
    return true;
}

bool wm_has_event(const window_t *w) {
    return w && w->q_head != w->q_tail;
}

/* --- compositing -------------------------------------------------------- */

/* Into the clip only (fb_clip), which is the screen unless the frame is
   drawing just what changed. */
static void blit_surface(const u32 *px, int sw, int sh, int dx, int dy) {
    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);
    int sx = 0, sy = 0;
    int w = sw, h = sh;
    if (dx < cx0) { sx = cx0 - dx; w -= sx; dx = cx0; }
    if (dy < cy0) { sy = cy0 - dy; h -= sy; dy = cy0; }
    if (dx + w > cx1) w = cx1 - dx;
    if (dy + h > cy1) h = cy1 - dy;
    if (w <= 0 || h <= 0) return;

    u8 *dst = fb_pixels();
    u32 pitch = fb_pitch();
    for (int j = 0; j < h; j++) {
        const u32 *srow = px + (sy + j) * sw + sx;
        u8 *drow = dst + (u32)(dy + j) * pitch + (u32)dx * 4;
        memcpy(drow, srow, (u32)w * 4);
    }
}

/* --- the panel that tucks itself away ------------------------------------
 *
 * A bar welded to the bottom of the screen means a maximised window is not
 * maximised: it stops short, and the last thirty pixels of the display are
 * spent on something that is only occasionally looked at. A bar that is
 * always hidden means reaching for it every time, which is worse.
 *
 * So it is neither. Nothing wants the room, it is out, floating clear of
 * the edge with the wallpaper showing around it. Something does want the
 * room, it slides away and the window has the whole screen. Put the pointer
 * at the bottom and it comes back over the window, and stays as long as the
 * pointer is on it. No setting, nothing to turn on: it is a consequence of
 * what is on screen.
 */
#define PANEL_MS   anim_scale(170)   /* going away, and coming back */
#define PANEL_EDGE 3        /* how close to the bottom brings it back */

static bool panel_shown = true;
static u64  panel_since;

/* Where the panel is drawn this frame. */
static int taskbar_y(void) {
    int out = panel_rest_y();
    int away = (int)fb_height() + SHADOW;
    u32 p = phase_of(panel_since, PANEL_MS);
    int from = panel_shown ? away : out;
    int to   = panel_shown ? out  : away;
    return from + ((to - from) * (int)p) / ANIM_FULL;
}

/* True when something on screen wants the room the panel is in. Only a
   maximised window does: everything else leaves the panel where it is. */
static bool panel_in_the_way(void) {
    for (int i = 0; i < nwin; i++)
        if (!stack[i]->minimized && stack[i]->snap_zone == SNAP_FULL) return true;
    return false;
}

/* Everything above the panel, which is where a window is allowed to be.
   With the panel tucked away, that is the screen. */
static int work_h(void) {
    int mode = theme()->dock_hide;
    if (mode <= 0) return panel_rest_y();     /* it never moves, so nor does this */
    if (mode >= 2) return (int)fb_height();   /* it is never there to be avoided */
    return panel_in_the_way() ? (int)fb_height() : panel_rest_y();
}

int wm_work_height(void) { return work_h(); }

bool wm_corner_taken(int x, int y) {
    for (int i = 0; i < nwin; i++) {
        const window_t *w = stack[i];
        if (w->minimized) continue;
        int dx = w->x - x, dy = w->y - y;
        if (dx > -8 && dx < 8 && dy > -8 && dy < 8) return true;
    }
    return false;
}

/* The topmost window covering the whole screen, or -1.
 *
 * Nothing below one is drawn and neither is the wallpaper: all of it would
 * be painted over before the frame reached the screen. A maximised terminal
 * with a wallpaper that drifts was repainting the whole desktop twelve
 * times a second for nobody. */
static int covering_index(void) {
    for (int i = nwin - 1; i >= 0; i--) {
        window_t *w = stack[i];
        if (w->minimized || w->snap_zone != SNAP_FULL) continue;

        /* Measured rather than taken on trust. */
        if (w->x <= 0 && w->y <= 0
            && w->x + wm_outer_w(w) >= (int)fb_width()
            && w->y + wm_outer_h(w) >= (int)fb_height()) return i;
    }
    return -1;
}

/* A sine, as 64 steps of a period, running from -248 to 248. A table is
   smaller than the code to compute one, and this kernel has no floating
   point in it at all, so everything that curves curves through here. */
static const u8 SINE_Q[17] = {
    0, 24, 49, 73, 97, 120, 142, 163, 181, 198, 212, 224, 233, 240, 245,
    247, 248
};

static int sine64(u32 phase) {
    phase &= 63;
    if (phase < 16) return (int)SINE_Q[phase];
    if (phase < 32) return (int)SINE_Q[32 - phase];
    if (phase < 48) return -(int)SINE_Q[phase - 32];
    return -(int)SINE_Q[64 - phase];
}

/* A circle's outline, from one eighth of it mirrored eight ways. Two rows
   thick, or it disappears at the size these are drawn at. */
static void ring(int cx, int cy, int r, u32 c) {
    if (r <= 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        const int P[8][2] = {
            { x, y }, { y, x }, { -y, x }, { -x, y },
            { -x, -y }, { -y, -x }, { y, -x }, { x, -y }
        };
        for (int i = 0; i < 8; i++) {
            fb_put((u32)(cx + P[i][0]), (u32)(cy + P[i][1]), c);
            fb_put((u32)(cx + P[i][0]), (u32)(cy + P[i][1] + 1), c);
        }
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

/* Whether the panel should be out, given where the pointer is.
 *
 * Out whenever nothing needs the room. Tucked when something does, unless
 * the pointer is at the very bottom of the screen asking for it, and then
 * out for as long as the pointer is on it: a panel that goes away under the
 * hand reaching for it is worse than one that never moves. */
static bool panel_should_show(int my) {
    if (menu_open || ctx_open || dragging) return true;

    /* Never, when a window wants the room, or always: the middle one is
       what this did with no setting at all, and it is still the default.
       The other two are the two things people actually ask for. */
    int mode = theme()->dock_hide;
    if (mode <= 0) return true;
    if (mode == 1 && !panel_in_the_way()) return true;

    if (panel_shown) return my >= panel_rest_y() - 6;
    return my >= (int)fb_height() - PANEL_EDGE;
}

/* The band the panel moves through. Everything is composited whatever
   changed, so this is about what has to be copied to the card, and the
   panel sliding does not oblige the other nine tenths of the screen to
   make that trip. */
static void panel_frame(void) {
    need_frame_in(0, panel_rest_y() - SHADOW - 38, (int)fb_width(),
                  TASKBAR_H + TASKBAR_GAP + SHADOW * 2 + 42);
}

static void panel_update(int my) {
    bool want = panel_should_show(my);
    if (want == panel_shown) return;
    panel_shown = want;
    panel_since = timer_ticks();
    panel_frame();
}

/* Lighter and darker versions of a colour, for edges and hovers. */
static u32 lighten(u32 c, int amount) { return gfx_mix(c, RGB(0xFF, 0xFF, 0xFF), amount); }
static u32 darken(u32 c, int amount)  { return gfx_mix(c, 0, amount); }

/* A mark on the desktop, whichever ground it is.
 *
 * Every wallpaper was written as the background lightened by a little, which
 * is a mark on a dark desktop and nothing at all on a near-white one. This
 * is the same distance in whichever direction is away from the ground. */
static u32 paper(int amount) {
    const theme_t *t = theme();
    return t->light ? darken(t->desktop, amount) : lighten(t->desktop, amount);
}

/* --- the icons on the desktop ---------------------------------------------
 *
 * Drawn rather than stored, because a bitmap for each would be a file format,
 * a loader and a directory to keep them in before anything appeared on the
 * screen, and these are thirty two pixels square: at that size a drawn shape
 * and a stored one are the same picture.
 *
 * They open on a double click. Single click selects, which is what every
 * desktop that has ever had icons does, and the reason is that dragging one
 * has to start with putting the pointer on it.
 */
/* The pictogram is drawn in a thirty two unit square and scaled to
   whatever size the icons are set to, so that making them bigger moves the
   whole drawing rather than leaving a thirty two pixel picture in the
   middle of a sixty four pixel tile. IS() is that scaling, and every
   coordinate inside a pictogram goes through it. */
static int icon_tile(void) {
    int v = theme()->icon_size;
    return v >= 16 ? v : 32;
}
static int icon_gap(void) {
    int v = theme()->icon_gap;
    return v >= 8 ? v : 30;
}

#define ICON_TILE   icon_tile()
#define IS(v)       ((v) * ICON_TILE / 32)
#define ICON_CELL_W (ICON_TILE + icon_gap() * 2)
#define ICON_CELL_H (ICON_TILE + icon_gap() + 26)
#define ICON_LEFT  18
#define ICON_TOP   20

/* Where a window may start without landing on the icon column. With no
   icons on the desktop there is no column, and a window that still
   cascaded from behind one would be avoiding something that is not
   there. */
int wm_icons_right(void) {
    return theme()->desk_icons ? ICON_LEFT + ICON_CELL_W : ICON_LEFT;
}

static const struct {
    const char *label;
    const char *program;
    int kind;
    const char *arg;            /* what the program is started on, or none */
} DESK[] = {
    { "Terminal", "/bin/term",     0, 0 },
    { "Files",    "/bin/files",    1, 0 },
    { "Notes",    "/bin/notes",    2, 0 },
    { "Paint",    "/bin/paint",    3, 0 },
    { "Settings", "/bin/settings", 4, 0 },
    /* Files on the trash (0.168.0), where a thing deleted waits. */
    { "Trash",    "/bin/files",    5, "/home/trash" },
};
#define DESK_N ((int)(sizeof(DESK) / sizeof(DESK[0])))

/* Which icons are picked out. A set rather than one of them, because a
   band drawn across the desktop can land on more than one and a desktop
   that can only hold one selected icon cannot say what a band caught. */
static u32 desk_sel;
static int desk_last_click = -1;
static u64 desk_last_tick;

static bool desk_is_sel(int i) { return (desk_sel >> i) & 1u; }

/* The band itself: where it started, where the pointer is, and which
   button is holding it down, because either of them can draw one. */
static bool band_on;
static int  band_ax, band_ay, band_bx, band_by;
static u8   band_button;

/* The five pictograms, flat, and drawn to whatever size the icons are.
 *
 * They were drawn with bevels, which is what a picture of a thing looked
 * like when a screen had a hundred and thirty thousand pixels and every
 * edge had to be argued for. On a desktop made of light they read as five
 * embossed stickers. Flat shapes with one rounded corner apiece say the
 * same thing and stop drawing attention to their own edges.
 *
 * Every coordinate in them goes through IS(), which is the same number
 * measured in a thirty two unit square and scaled to the tile. Without it
 * an icon size of sixty four is a sixty four pixel tile with a thirty two
 * pixel drawing in the corner of it, which is not a bigger icon, it is a
 * broken one. IS1() is for thicknesses, which round to nothing at small
 * sizes and then the line they were drawing is simply absent.
 */
#define IS1(v) (IS(v) < 1 ? 1 : IS(v))

static void icon_terminal(int x, int y) {
    bool modern = theme()->look != LOOK_BUILT;
    if (modern) {
        fb_round_rect_aa(x, y, ICON_TILE, ICON_TILE, IS(8),
                         RGB(0x15, 0x19, 0x22), 255);
        fb_round_rect_aa(x, y, ICON_TILE, ICON_TILE, IS(8),
                         RGB(0x3A, 0x44, 0x58), 120);
    } else {
        fb_rect((u32)x, (u32)y, (u32)ICON_TILE, (u32)ICON_TILE,
                RGB(0x1A, 0x1E, 0x24));
        fb_bevel(x, y, ICON_TILE, ICON_TILE, RGB(0x60, 0x66, 0x70),
                 RGB(0x40, 0x46, 0x50), RGB(0x10, 0x12, 0x16),
                 RGB(0x06, 0x07, 0x09));
    }
    u32 green = RGB(0x4C, 0xD9, 0x8A);

    /* The chevron is stepped a pixel at a time rather than scaled step by
       step: scaling the steps leaves gaps between them at any size where
       one unit is more than one pixel, and a dotted chevron is not a
       chevron. */
    int n = IS1(4), th = IS1(2);
    for (int i = 0; i < n; i++) {
        fb_rect((u32)(x + IS(7) + i), (u32)(y + IS(10) + i),
                (u32)th, (u32)th, green);
        fb_rect((u32)(x + IS(7) + i), (u32)(y + IS(18) - i),
                (u32)th, (u32)th, green);
    }
    fb_rect((u32)(x + IS(14)), (u32)(y + IS(20)), (u32)IS1(10), (u32)th, green);
}

static void icon_folder(int x, int y) {
    u32 body = RGB(0xE2, 0xB8, 0x4E), edge = RGB(0x9A, 0x77, 0x22);
    if (theme()->look != LOOK_BUILT) {
        /* Two tones and no outline: the back of the folder a shade darker
           than its front is the whole of what makes it read as a folder. */
        fb_round_rect_aa(x + IS(2), y + IS(6), IS1(13), IS1(8), IS(3),
                         RGB(0xC9, 0xA0, 0x3E), 255);
        fb_round_rect_aa(x + IS(2), y + IS(9), ICON_TILE - IS(4), IS1(18),
                         IS(4), body, 255);
        fb_round_rect_aa(x + IS(2), y + IS(9), ICON_TILE - IS(4), IS1(9),
                         IS(4), RGB(0xFF, 0xFF, 0xFF), 26);
        return;
    }
    fb_rect((u32)(x + IS(2)), (u32)(y + IS(7)), (u32)IS1(12), (u32)IS1(4), body);
    fb_rect((u32)(x + IS(2)), (u32)(y + IS(10)), (u32)(ICON_TILE - IS(4)),
            (u32)IS1(17), body);
    fb_rect((u32)(x + IS(2)), (u32)(y + IS(10)), (u32)(ICON_TILE - IS(4)), 1,
            RGB(0xF4, 0xD8, 0x8E));
    fb_bevel_thin(x + IS(2), y + IS(7), IS1(12), IS1(5),
                  RGB(0xF4, 0xD8, 0x8E), edge);
    fb_bevel_thin(x + IS(2), y + IS(10), ICON_TILE - IS(4), IS1(17),
                  RGB(0xF4, 0xD8, 0x8E), edge);
}

/* A bin with its lid on, the lines down its side lighter than it. */
static void icon_trash(int x, int y) {
    u32 body = RGB(0x8C, 0x96, 0xA6), lid = RGB(0x6E, 0x78, 0x8A), line = RGB(0xB8, 0xC0, 0xCC);
    if (theme()->look != LOOK_BUILT) {
        fb_round_rect_aa(x + IS(12), y + IS(3), IS1(8), IS1(4), IS(2), lid, 255);
        fb_round_rect_aa(x + IS(4), y + IS(6), ICON_TILE - IS(8), IS1(4), IS(2), lid, 255);
        fb_round_rect_aa(x + IS(6), y + IS(11), ICON_TILE - IS(12), IS1(18), IS(3), body, 255);
        for (int k = 0; k < 3; k++)
            fb_round_rect_aa(x + IS(10) + k * IS(5), y + IS(14), IS1(2), IS1(12), IS(1), line, 255);
        return;
    }
    fb_rect((u32)(x + IS(12)), (u32)(y + IS(3)), (u32)IS1(8), (u32)IS1(3), lid);
    fb_rect((u32)(x + IS(4)), (u32)(y + IS(6)), (u32)(ICON_TILE - IS(8)), (u32)IS1(4), lid);
    fb_rect((u32)(x + IS(6)), (u32)(y + IS(11)), (u32)(ICON_TILE - IS(12)), (u32)IS1(18), body);
    for (int k = 0; k < 3; k++)
        fb_rect((u32)(x + IS(10) + k * IS(5)), (u32)(y + IS(14)), (u32)IS1(2), (u32)IS1(12), line);
    fb_bevel_thin(x + IS(6), y + IS(11), ICON_TILE - IS(12), IS1(18), line, lid);
}

static void icon_page(int x, int y) {
    if (theme()->look != LOOK_BUILT) {
        fb_round_rect_aa(x + IS(5), y + IS(2), IS1(22), IS1(28), IS(4),
                         RGB(0xFC, 0xFC, 0xFF), 255);
        /* The lines in two weights, because a page of writing is not five
           identical rules and the difference is what makes it read as one. */
        for (int i = 0; i < 5; i++)
            fb_round_rect_aa(x + IS(9), y + IS(8 + i * 4),
                             i == 4 ? IS1(7) : IS1(14), IS1(2), IS(1),
                             i == 0 ? RGB(0x37, 0x3D, 0x4A)
                                    : RGB(0x8A, 0x92, 0xA4), 255);
        return;
    }
    fb_rect((u32)(x + IS(6)), (u32)(y + IS(3)), (u32)IS1(20), (u32)IS1(26),
            RGB(0xFA, 0xFA, 0xF6));
    fb_bevel_thin(x + IS(6), y + IS(3), IS1(20), IS1(26),
                  RGB(0xFF, 0xFF, 0xFF), RGB(0x7A, 0x78, 0x74));
    for (int i = 0; i < 5; i++)
        fb_rect((u32)(x + IS(10)), (u32)(y + IS(8 + i * 4)),
                (u32)(i == 4 ? IS1(7) : IS1(12)), 1, RGB(0x50, 0x56, 0x62));
}

static void icon_paint(int x, int y) {
    u32 ring = RGB(0xC8, 0x8A, 0x58);
    if (theme()->look != LOOK_BUILT) {
        /* Five wells of colour on a rounded palette, and no rim: the
           colours are the picture. */
        fb_round_rect_aa(x + IS(3), y + IS(7), IS1(26), IS1(18), IS(6),
                         RGB(0xF3, 0xE3, 0xCC), 255);
        static const u32 WELL[5] = {
            RGB(0xE5, 0x48, 0x43), RGB(0x3C, 0x74, 0xD0),
            RGB(0x3F, 0xB9, 0x63), RGB(0xEF, 0xC1, 0x3C),
            RGB(0x2B, 0x2E, 0x38) };
        for (int i = 0; i < 3; i++)
            fb_round_rect_aa(x + IS(7 + i * 6), y + IS(11), IS1(5), IS1(5),
                             IS(2), WELL[i], 255);
        for (int i = 0; i < 2; i++)
            fb_round_rect_aa(x + IS(10 + i * 6), y + IS(18), IS1(5), IS1(5),
                             IS(2), WELL[3 + i], 255);
        return;
    }
    fb_rect((u32)(x + IS(4)), (u32)(y + IS(8)), (u32)IS1(24), (u32)IS1(16),
            RGB(0xE8, 0xC8, 0xA0));
    fb_bevel_thin(x + IS(4), y + IS(8), IS1(24), IS1(16),
                  RGB(0xFA, 0xE8, 0xCC), ring);
    static const u32 DAB[5] = {
        RGB(0xD8, 0x44, 0x40), RGB(0x3C, 0x74, 0xD0), RGB(0x50, 0xB0, 0x60),
        RGB(0xE0, 0xC0, 0x40), RGB(0x30, 0x30, 0x38) };
    for (int i = 0; i < 3; i++)
        fb_rect((u32)(x + IS(8 + i * 6)), (u32)(y + IS(12)),
                (u32)IS1(4), (u32)IS1(4), DAB[i]);
    for (int i = 0; i < 2; i++)
        fb_rect((u32)(x + IS(11 + i * 6)), (u32)(y + IS(18)),
                (u32)IS1(4), (u32)IS1(4), DAB[3 + i]);
}

static void icon_sliders(int x, int y) {
    const theme_t *t = theme();
    if (t->look != LOOK_BUILT) {
        /* Three rails and three knobs, on nothing. A panel behind them
           would be a second rectangle inside the tile that is already
           behind them. */
        for (int i = 0; i < 3; i++) {
            int ly = y + IS(9 + i * 7);
            fb_round_rect_aa(x + IS(5), ly, IS1(22), IS1(3), IS(1),
                             RGB(0x8A, 0x92, 0xA4), 255);
            int knob = x + IS(5) + IS(i == 0 ? 14 : i == 1 ? 4 : 10);
            fb_round_rect_aa(knob, ly - IS(3), IS1(7), IS1(9), IS(3),
                             t->accent, 255);
        }
        return;
    }
    fb_rect((u32)(x + IS(3)), (u32)(y + IS(4)), (u32)IS1(26), (u32)IS1(24),
            t->surface);
    fb_bevel(x + IS(3), y + IS(4), IS1(26), IS1(24), t->edge_hi, t->edge_light,
             t->edge_shadow, t->edge_dark);
    for (int i = 0; i < 3; i++) {
        int ly = y + IS(10 + i * 6);
        fb_rect((u32)(x + IS(7)), (u32)ly, (u32)IS1(18), (u32)IS1(2),
                t->edge_shadow);
        fb_rect((u32)(x + IS(7)), (u32)(ly + IS1(1)), (u32)IS1(18), 1,
                t->edge_hi);
        int knob = x + IS(8) + IS(i == 1 ? 11 : i * 6);
        fb_rect((u32)knob, (u32)(ly - IS(2)), (u32)IS1(4), (u32)IS1(6),
                t->accent);
        fb_bevel_thin(knob, ly - IS(2), IS1(4), IS1(6), t->edge_hi,
                      t->edge_dark);
    }
}

static void draw_desk_icon(int i, int x, int y, bool selected) {
    const theme_t *t = theme();
    int tx = x + (ICON_CELL_W - ICON_TILE) / 2;

    /* A tile behind it.
     *
     * The pictograms are small and were drawn to sit on a grey desktop; on
     * a photograph of one they are five loose shapes floating on a
     * gradient. A rounded square of the wallpaper's own light behind each
     * gives them somewhere to sit, which is what every desktop that stopped
     * looking like 1998 did first — and it costs one rectangle.
     */
    if (t->look != LOOK_BUILT) {
        int pad = IS1(10), r = IS1(14);
        int bx = tx - pad, by = y - pad;
        int bw = ICON_TILE + pad * 2, bh = ICON_TILE + pad * 2;

        bool hot = !band_on
                && last_mx >= x && last_mx < x + ICON_CELL_W
                && last_my >= y - pad && last_my < y + ICON_TILE + pad;

        if (selected) {
            fb_round_rect_aa(bx, by, bw, bh, r, t->accent, 110);
            fb_round_rect_aa(bx, by, bw, bh, r, RGB(0xFF, 0xFF, 0xFF), 60);
        } else if (t->look == LOOK_GLASS) {
            fb_round_rect_aa(bx, by, bw, bh, r, 0xffffff, hot ? 150 : 95);
            fb_round_rect_aa(bx+1, by+1, bw-2, bh-2, r-1, 0x142443, hot ? 62 : 124);
            fb_sheen(bx, by, bw, bh, r, hot ? 85 : 50);
        } else {
            fb_round_rect_aa(bx, by, bw, bh, r, RGB(0xFF, 0xFF, 0xFF),
                             hot ? 42 : 20);
            fb_round_rect_aa(bx, by, bw, bh, r, RGB(0xFF, 0xFF, 0xFF),
                             hot ? 55 : 28);
            fb_round_rect_aa(bx + 1, by + 1, bw - 2, bh - 2, r - 1,
                             RGB(0xFF, 0xFF, 0xFF), hot ? 34 : 14);
        }
    }

    switch (DESK[i].kind) {
        case 0: icon_terminal(tx, y); break;
        case 1: icon_folder(tx, y);   break;
        case 2: icon_page(tx, y);     break;
        case 3: icon_paint(tx, y);    break;
        case 5: icon_trash(tx, y);    break;
        default: icon_sliders(tx, y); break;
    }

    const char *label = DESK[i].label;
    int lw = face_width(label, FACE_BODY);
    int lx = x + (ICON_CELL_W - lw) / 2;
    int ly = y + ICON_TILE + (theme()->look != LOOK_BUILT ? 16 : 6);

    if (t->look != LOOK_BUILT) {
        /* White, with a soft dark copy underneath rather than a box behind.
           The wallpaper can be any colour at all, and one dark pixel offset
           by one is enough to keep the label readable on all of them
           without putting a panel on the desktop. */
        face_text(lx + 1, ly + 1, label, RGB(0x06, 0x09, 0x14), FACE_BODY);
        face_text(lx, ly, label,
                  selected ? RGB(0xFF, 0xFF, 0xFF) : RGB(0xEC, 0xF0, 0xF8),
                  FACE_BODY);
        return;
    }

    if (selected) {
        fb_rect((u32)(lx - 4), (u32)(ly - 2), (u32)(lw + 8),
                (u32)(face_height(FACE_BODY) + 4), t->accent);
        face_text(lx, ly, label, t->accent_text, FACE_BODY);
        return;
    }

    /* A shadow under the label rather than a panel behind it. The wallpaper
       can be any colour at all, including one the text would vanish into,
       and one dark pixel offset by one is enough to stop that without
       putting a box on the desktop. */
    face_text(lx + 1, ly + 1, label, RGB(0x10, 0x14, 0x1A), FACE_BODY);
    face_text(lx, ly, label, RGB(0xF2, 0xF4, 0xF8), FACE_BODY);
}

/* Store only moved icons. Clamp for the current display without losing
   their positions when a smaller screen is connected temporarily. */
static struct {
    u32 moved;
    u16 x[DESK_N], y[DESK_N];
} desk_layout;
static int desk_drag = -1, desk_ax, desk_ay;
static bool desk_moving;
static int desk_x[DESK_N], desk_y[DESK_N];
static bool desk_keep_group;
static void desk_pin(int i, int mx, int my);

static bool over_dock(int x, int y) {
    return x >= dock_x() && x < dock_x()+dock_w() &&
           y >= taskbar_y() && y < taskbar_y()+TASKBAR_H;
}

static void desk_cancel(void) {
    desk_drag = -1;
    desk_moving = false;
    desk_last_click = -1;
    need_frame();
}

static int desk_limit(int v, int high) {
    if (high < 4 || v < 4) return 4;
    return v > high ? high : v;
}

static void desk_icon_rect(int i, int *x, int *y, int *w, int *h) {
    *w = ICON_CELL_W;
    *h = ICON_CELL_H - 6;
    int rows = (work_h() - ICON_TOP) / ICON_CELL_H;
    if (rows < 1) rows = 1;
    bool moved = desk_layout.moved & (1u << i);
    int px = moved ? desk_layout.x[i] : ICON_LEFT + (i / rows) * ICON_CELL_W;
    int py = moved ? desk_layout.y[i] : ICON_TOP + (i % rows) * ICON_CELL_H;
    *x = desk_limit(px, (int)fb_width() - *w - 4);
    *y = desk_limit(py, work_h() - *h - 4);
}

static void draw_desk_icons(void) {
    if (!theme()->desk_icons) return;
    for (int i = 0; i < DESK_N; i++) {
        int x, y, w, h;
        if (desk_moving && desk_is_sel(i)) continue;
        desk_icon_rect(i, &x, &y, &w, &h);
        if (!fb_clip_misses(x-16, y-12, w+32, h+24))
            draw_desk_icon(i, x, y, desk_is_sel(i));
    }
}

static void save_desktop_positions(void) {
    vfs_mkdir("/cfg");
    if (!vfs_write("/cfg/desktop.pos", &desk_layout, sizeof(desk_layout)))
        wm_notice("Desktop positions could not be saved");
}

static void desk_move(int mx, int my, bool held) {
    int dx = mx - desk_ax, dy = my - desk_ay;
    if (dx < -4 || dx > 4 || dy < -4 || dy > 4) desk_moving = true;
    if (!desk_moving) {
        if (!held) {
            if (!desk_keep_group) desk_sel = 1u << desk_drag;
            desk_drag = -1;
            need_frame();
        }
        return;
    }
    desk_last_click = -1;
    /* Clamp the group as a unit so the icons keep their spacing. Nothing
       is written until every destination is clear. */
    int w, h;
    for (int i = 0; i < DESK_N; i++) {
        desk_icon_rect(i, &desk_x[i], &desk_y[i], &w, &h);
        if (!desk_is_sel(i)) continue;
        dx = desk_limit(desk_x[i]+dx, (int)fb_width()-w-4) - desk_x[i];
        dy = desk_limit(desk_y[i]+dy, work_h()-h-4) - desk_y[i];
    }
    for (int i = 0; i < DESK_N; i++) if (desk_is_sel(i)) {
        desk_x[i] += dx;
        desk_y[i] += dy;
    }
    if (held) { need_frame(); return; }
    int source = desk_drag;
    desk_cancel();
    if (over_dock(mx, my)) {
        desk_pin(source, mx, my);
        return;
    }
    for (int i = 0; i < DESK_N; i++) if (desk_is_sel(i)) {
        for (int j = 0; j < DESK_N; j++) if (!desk_is_sel(j)) {
            if (desk_x[i] < desk_x[j]+w && desk_x[j] < desk_x[i]+w &&
                desk_y[i] < desk_y[j]+h && desk_y[j] < desk_y[i]+h) return;
        }
    }
    if (!dx && !dy) return;
    for (int i = 0; i < DESK_N; i++) if (desk_is_sel(i)) {
        desk_layout.x[i] = desk_x[i];
        desk_layout.y[i] = desk_y[i];
        desk_layout.moved |= 1u << i;
    }
    save_desktop_positions();
}

/* The band, in the order a rectangle wants rather than the order it was
   drawn in: it is dragged in whichever of the four directions the hand
   went, and everything downstream wants a top left and a size. */
static void band_rect(int *x, int *y, int *w, int *h) {
    int x0 = band_ax < band_bx ? band_ax : band_bx;
    int x1 = band_ax < band_bx ? band_bx : band_ax;
    int y0 = band_ay < band_by ? band_ay : band_by;
    int y1 = band_ay < band_by ? band_by : band_ay;
    *x = x0; *y = y0; *w = x1 - x0; *h = y1 - y0;
}

static void band_select(void) {
    int bx, by, bw, bh;
    band_rect(&bx, &by, &bw, &bh);
    desk_sel = 0;
    for (int i = 0; i < DESK_N; i++) {
        int ix, iy, iw, ih;
        desk_icon_rect(i, &ix, &iy, &iw, &ih);
        if (bx < ix + iw && bx + bw > ix && by < iy + ih && by + bh > iy)
            desk_sel |= 1u << i;
    }
}

static void draw_band(void) {
    if (!band_on) return;
    const theme_t *t = theme();
    int x, y, w, h;
    band_rect(&x, &y, &w, &h);
    if (w < 1 || h < 1) return;

    if (t->look != LOOK_BUILT) {
        /* A wash with a line round it. The wash alone is a smudge on the
           wallpaper and the line alone is a frame with a hole in it; the
           two together are the only thing a person reads as "everything
           inside here". */
        fb_round_rect_aa(x, y, w, h, 3, t->accent, 46);
        fb_round_rect_aa(x, y, w, 1, 0, t->accent, 190);
        fb_round_rect_aa(x, y + h - 1, w, 1, 0, t->accent, 190);
        fb_round_rect_aa(x, y, 1, h, 0, t->accent, 190);
        fb_round_rect_aa(x + w - 1, y, 1, h, 0, t->accent, 190);
    } else {
        /* The dotted frame, which is what a machine with no alpha to
           spend drew instead and which still reads perfectly well. */
        for (int i = 0; i < w; i += 2) {
            fb_rect((u32)(x + i), (u32)y, 1, 1, t->text);
            fb_rect((u32)(x + i), (u32)(y + h - 1), 1, 1, t->text);
        }
        for (int i = 0; i < h; i += 2) {
            fb_rect((u32)x, (u32)(y + i), 1, 1, t->text);
            fb_rect((u32)(x + w - 1), (u32)(y + i), 1, 1, t->text);
        }
    }
}

static int desk_icon_at(int mx, int my) {
    if (!theme()->desk_icons) return -1;
    for (int i = 0; i < DESK_N; i++) {
        int x, y, w, h;
        desk_icon_rect(i, &x, &y, &w, &h);
        if (mx >= x && mx < x + w && my >= y && my < y + h) return i;
    }
    return -1;
}

/* A fold of light across the Glass Bloom background. Coordinates
   are normalised to keep the curves on portrait and wide screens. */
static void glass_bloom(int w, int h) {
    int l, top, right, bottom;
    fb_clip_get(&l, &top, &right, &bottom);
    for (int y = top; y < bottom; y++) {
        u32 *row = fb_row(y);
        int v = y*1024/h;
        u32 sky = gfx_mix(0x14265c, 0x6960ec, v/4);
        for (int x = l; x < right; x++) {
            int u = x*1024/w;
            int a = u-240, b = u-900;
            int d = v-675 + a*a/1120;
            int e = v-440 - b*b/1000;
            u32 c = gfx_mix(sky, 0x45d5fc, u*u/4600);
            if (d < 0 && d > -400) c = gfx_mix(c, 0xb7faff, (400+d)* (400+d)/820);
            if (d >= 0) {
                u32 fold = gfx_mix(0x132572, 0x128aff, d < 500 ? d/2 : 250);
                c = d < 5 ? gfx_mix(0xb7faff, fold, 55+d*40) : fold;
            }
            if (e < 0 && e > -310) c = gfx_mix(c, 0xe2cfff, (310+e)*(310+e)/530);
            if (e >= 0) {
                u32 fold = gfx_mix(0x4135ae, 0xb882ff, e < 500 ? e/2 : 250);
                c = e < 5 ? gfx_mix(0xe2cfff, fold, 55+e*40) : fold;
            }
            int f = v - 790 + (u-540)*260/1024;
            if (f > 0) c = gfx_mix(c, 0x0b247c, f < 300 ? f*3/4 : 225);
            row[x] = c;
        }
    }
}

/* The moment a moving wallpaper is drawn at: the tick of the last whole
   frame. A frame that draws only a rectangle paints it at the same moment,
   so what it draws meets what it leaves without a seam, and the wallpaper
   moves on at the next whole frame, a twelfth of a second away at most. */
static u64 wall_now;

/* Fixed-size palette and pixel data only. No file parser in the kernel.
   Cover and centre the image, including after a VM resolution change. */
extern const u32 lake_palette[256];
extern const u8 lake_pixels[720][1152];

/* Filter in RGB, never in palette indices. A 1:6:1 low-pass followed
   by linear interpolation gives four taps. Widen to 1:2:1 for smaller
   desktops. The three 20-bit lanes hold 255*2048 plus rounding each. */
#define LAKE_ONE ((1ull << 40) | (1ull << 20) | 1ull)

static inline u64 lake_rgb(u8 index) {
    u64 v = lake_palette[index];
    return ((v & 0xff0000) << 24) | ((v & 0xff00) << 12) | (v & 255);
}

static inline u64 lake_filter(u64 a, u64 b, u64 c, u64 d, int f, int side) {
    int centre = 8 - 2*side;
    u64 p = (a+c)*side + b*centre;
    u64 q = (b+d)*side + c*centre;
    return ((p*(256-f) + q*f + LAKE_ONE*1024) >> 11) & (LAKE_ONE*255);
}

static int lake_clamp(int at, int last) {
    return at < 0 ? 0 : at > last ? last : at;
}

static void paint_lake(int w, int h) {
    int left, top, right, bottom;
    fb_clip_get(&left, &top, &right, &bottom);
    int step = 1152 * 65536 / w;
    if (720 * 65536 / h < step) step = 720 * 65536 / h;
    /* Align pixel centres and replicate the edge samples. Use absolute
       coordinates so repainting a small rectangle leaves no seam. */
    int ox = (1152*65536 - (w-1)*step) / 2 - 32768;
    int oy = (720*65536 - (h-1)*step) / 2 - 32768;
    int side = step > 73728 ? 2 : 1;
    for (int y = top; y < bottom; y++) {
        u32 *row = fb_row(y);
        int v = oy + y*step, j = v >> 16, fy = (v >> 8) & 255;
        const u8 *a = lake_pixels[lake_clamp(j-1,719)], *b = lake_pixels[lake_clamp(j,719)];
        const u8 *c = lake_pixels[lake_clamp(j+1,719)], *d = lake_pixels[lake_clamp(j+2,719)];
        /* Slide across source columns. Upscaling reuses vertical samples
           without a second image buffer or even a scanline allocation. */
        u64 p = 0, q = 0, r = 0, t = 0;
        int u = ox + left*step, column = (u >> 16) - 1;
        for (int x = left; x < right; x++, u += step) {
            while (column <= (u >> 16) + 2) {
                int k = lake_clamp(column++,1151);
                p = q; q = r; r = t;
                t = lake_filter(lake_rgb(a[k]), lake_rgb(b[k]), lake_rgb(c[k]),
                                lake_rgb(d[k]), fy, side);
            }
            u64 rgb = lake_filter(p, q, r, t, (u >> 8) & 255, side);
            row[x] = (u32)((rgb >> 24 & 0xff0000) | (rgb >> 12 & 0xff00) | (rgb & 255));
        }
    }
}

#undef LAKE_ONE

static void paint_wallpaper(void) {
    const theme_t *t = theme();
    /* All the way down, because the panel no longer covers the bottom of
       the screen and the wallpaper shows around it. */
    int h = (int)fb_height();

    switch (t->wallpaper) {
    case WALLPAPER_LAKE:
        if (fb_width() && h > 0) paint_lake((int)fb_width(), h);
        break;
    case WALLPAPER_GRADIENT:
        /* Lit from the top left, which is where a desktop usually is. */
        fb_vgradient(0, 0, (int)fb_width(), h, paper(22), t->desktop);
        break;

    case WALLPAPER_BLOOM: {
        int W = (int)fb_width();
        if (t->look == LOOK_GLASS && t->glows) {
            glass_bloom(W, h);
            if (t->vignette > 0) fb_vignette(t->vignette);
            break;
        }
        fb_vgradient(0, 0, W, h, RGB(0x0A, 0x0F, 0x2A), RGB(0x07, 0x0A, 0x1B));

        /* Two lights, not four. Four is a pattern; two is a time of day.
           One large and cool, high and off to the left, and one smaller and
           warmer well below it on the other side, so the eye travels
           between them rather than settling in the middle. */
        if (t->glows) {
        fb_glow((W * 3) / 10, h / 4, (W * 3) / 5, (h * 3) / 5,
                RGB(0x3A, 0x7B, 0xFF), 96);
        fb_glow((W * 4) / 5, (h * 7) / 10, (W * 2) / 5, (h * 2) / 5,
                RGB(0x9B, 0x4B, 0xE0), 64);

        /* A small bright core inside the first, which is what gives the
           larger wash somewhere to fall away from and stops it reading as
           flat colour with the edges blurred. */
        fb_glow((W * 3) / 10, h / 4, W / 9, h / 9, RGB(0xC8, 0xDE, 0xFF), 70);
        }

        /* And the corners pulled down, which is the difference between a
           background and a wash. */
        if (t->vignette > 0) fb_vignette(t->vignette);
        break;
    }

    case WALLPAPER_GRID: {
        fb_rect(0, 0, fb_width(), (u32)h, t->desktop);
        u32 linec = paper(14);
        for (int y = 0; y < h; y += 32) fb_rect(0, (u32)y, fb_width(), 1, linec);
        for (u32 x = 0; x < fb_width(); x += 32) fb_rect(x, 0, 1, (u32)h, linec);
        break;
    }

    case WALLPAPER_DOTS: {
        fb_rect(0, 0, fb_width(), (u32)h, t->desktop);
        u32 dot = paper(26);
        for (int y = 16; y < h; y += 28)
            for (u32 x = 16; x < fb_width(); x += 28) {
                fb_put(x, (u32)y, dot);
                fb_put(x + 1, (u32)y, dot);
                fb_put(x, (u32)y + 1, dot);
                fb_put(x + 1, (u32)y + 1, dot);
            }
        break;
    }

    case WALLPAPER_STARS: {
        /* The field is not stored anywhere. Each star's place comes from
           multiplying its number by a large odd constant and keeping the
           middle bits, which scatters them well enough to look unplanned
           and costs nothing to keep. Drift comes from the clock, so the
           whole thing is a function of the time and the star's number. */
        fb_rect(0, 0, fb_width(), (u32)h, t->desktop);
        u32 drift = (u32)(wall_now / 3);

        for (u32 i = 0; i < 240; i++) {
            u32 hx = i * 2654435761u;
            u32 hy = i * 2246822519u;

            u32 speed = 1 + (i % 3);            /* nearer stars move faster */
            u32 x = ((hx >> 9) + drift * speed) % fb_width();
            u32 y = (hy >> 9) % (u32)h;

            u32 c = paper(25 + (int)(i % 3) * 45);
            fb_put(x, y, c);
            if (i % 9 == 0) {                   /* a few brighter ones */
                fb_put(x + 1, y, c);
                fb_put(x, y + 1, c);
                fb_put(x + 1, y + 1, c);
            }
        }
        break;
    }

    case WALLPAPER_WAVES: {
        /* Five lines whose height follows a sine. They travel: the phase
           carries the clock, so the whole set slides sideways rather than
           being a still picture of something that should be moving.
           A thousand columns of two pixels, five times, and nothing else. */
        fb_rect(0, 0, fb_width(), (u32)h, t->desktop);
        u32 drift = (u32)(wall_now / 4);

        for (u32 x = 0; x < fb_width(); x++) {
            for (int band = 0; band < 5; band++) {
                int v = sine64(x / 3 + drift + (u32)band * 5);
                int y = h * (band + 1) / 6 + v / 8;
                if (y < 0 || y >= h) continue;
                fb_rect(x, (u32)y, 1, 2,
                        gfx_mix(t->desktop, t->accent, 22 + band * 12));
            }
        }
        break;
    }

    case WALLPAPER_WEAVE: {
        /* Diagonals both ways. Two passes rather than one so the crossings
           come out brighter, which is what makes it read as woven. */
        fb_rect(0, 0, fb_width(), (u32)h, t->desktop);
        u32 line = paper(12);
        int span = (int)fb_width() + h;

        for (int d = 0; d < span; d += 24)
            for (int k = 0; k < h; k++) {
                int x = d - k;
                if (x >= 0 && x < (int)fb_width()) fb_put((u32)x, (u32)k, line);
            }
        for (int d = -h; d < (int)fb_width(); d += 24)
            for (int k = 0; k < h; k++) {
                int x = d + k;
                if (x >= 0 && x < (int)fb_width()) fb_put((u32)x, (u32)k, line);
            }
        break;
    }

    case WALLPAPER_AURORA: {
        /* Three bands of light leaning across the screen and drifting, each
           soft at its edges. Built as columns: for every x, one short run
           of pixels per band. There is no per pixel work over the screen
           anywhere in it, which is what keeps it affordable. */
        fb_vgradient(0, 0, (int)fb_width(), h, paper(18),
                     t->desktop);
        u32 drift = (u32)(wall_now / 6);
        const int REACH = 17;

        for (int band = 0; band < 3; band++) {
            u32 tint = band == 0 ? t->accent
                     : band == 1 ? lighten(t->accent, 70)
                                 : darken(t->accent, 50);
            int base = h / 3 + band * h / 8;
            u32 slow = 5 + (u32)band * 3;

            for (u32 x = 0; x < fb_width(); x++) {
                int y = base + sine64(x / slow + drift + (u32)band * 11) / 5;
                for (int dy = -REACH; dy <= REACH; dy++) {
                    int yy = y + dy;
                    if (yy < 0 || yy >= h) continue;
                    int d = dy < 0 ? -dy : dy;
                    int a = (REACH - d) * 40 / REACH;
                    fb_put(x, (u32)yy,
                           gfx_mix(fb_get(x, (u32)yy), tint, a));
                }
            }
        }
        break;
    }

    case WALLPAPER_RAIN: {
        /* Streaks falling at three speeds, each fading out behind its head.
           Where a drop is comes from its number and the clock, so none of
           them is stored anywhere. */
        fb_rect(0, 0, fb_width(), (u32)h, t->desktop);
        u32 now = (u32)wall_now;

        for (u32 i = 0; i < 170; i++) {
            u32 hx = i * 2654435761u;
            u32 speed = 4 + (i % 5) * 3;
            u32 x = (hx >> 11) % fb_width();
            u32 y = ((hx >> 3) + now * speed) % (u32)(h + 60);
            int len = 5 + (int)(i % 4) * 4;

            for (int k = 0; k < len; k++) {
                int yy = (int)y - k;
                if (yy < 0 || yy >= h) continue;
                fb_put(x, (u32)yy,
                       gfx_mix(t->desktop, t->accent, 75 - k * 65 / len));
            }
        }
        break;
    }

    case WALLPAPER_ORBS: {
        /* Five soft discs wandering on paths that never quite repeat,
           because each one's two sines run at rates with nothing in common.
           Brightness falls off with the square of the distance from the
           middle, which needs no square root and is the reason they have no
           edge to them. */
        fb_vgradient(0, 0, (int)fb_width(), h, paper(12),
                     t->desktop);
        u32 now = (u32)wall_now;

        for (int i = 0; i < 5; i++) {
            int r = 44 + i * 9;
            int span_x = (int)fb_width() / 2 - r;
            int span_y = h / 2 - r;
            int cx = (int)fb_width() / 2
                     + sine64(now / (7 + (u32)i * 2) + (u32)i * 9) * span_x / 248;
            int cy = h / 2
                     + sine64(now / (11 + (u32)i * 3) + (u32)i * 21) * span_y / 248;
            u32 tint = i & 1 ? lighten(t->accent, 60) : t->accent;
            int r2 = r * r;

            for (int dy = -r; dy <= r; dy++) {
                int yy = cy + dy;
                if (yy < 0 || yy >= h) continue;
                for (int dx = -r; dx <= r; dx++) {
                    int d2 = dx * dx + dy * dy;
                    if (d2 >= r2) continue;
                    int xx = cx + dx;
                    if (xx < 0 || xx >= (int)fb_width()) continue;
                    int a = (r2 - d2) * 34 / r2;
                    fb_put((u32)xx, (u32)yy,
                           gfx_mix(fb_get((u32)xx, (u32)yy), tint, a));
                }
            }
        }
        break;
    }

    case WALLPAPER_PULSE: {
        /* Rings going out from the middle, fading as they widen, spaced so
           that one leaves as the next arrives. An outline is a few thousand
           points however wide it gets, so this costs the same whatever the
           screen is. */
        fb_rect(0, 0, fb_width(), (u32)h, t->desktop);
        int reach = ((int)fb_width() + h) / 2;
        u32 now = (u32)(wall_now * 3);

        for (int k = 0; k < 7; k++) {
            int r = (int)((now + (u32)(k * reach / 7)) % (u32)reach);
            int fade = 90 - r * 80 / reach;
            if (fade < 6) continue;

            int cx = (int)fb_width() / 2, cy = h / 2;
            ring(cx, cy, r - 3, gfx_mix(t->desktop, t->accent, fade / 3));
            ring(cx, cy, r,     gfx_mix(t->desktop, t->accent, fade));
            ring(cx, cy, r + 3, gfx_mix(t->desktop, t->accent, fade / 2));
        }
        break;
    }

    default:
        fb_rect(0, 0, fb_width(), (u32)h, t->desktop);
        break;
    }
}

/* --- the wallpaper, drawn once ---------------------------------------------
 *
 * Every frame started by drawing the wallpaper from nothing: for the default,
 * a gradient, three soft lights and a vignette, two million pixels of
 * arithmetic with a division in each, and a pointer that moved asked for all
 * of it again. A still one is drawn once into a copy that frames start from,
 * and drawn again when something it is drawn from changes. The six that move
 * are drawn every frame, as they have to be, and so is the flat one, which a
 * copy would only slow down.
 *
 * The copy is a whole screen of heap, and window surfaces come from the same
 * heap, so it is taken only with plenty to spare. A program that could not
 * open a window because the wallpaper had the last of the memory would have
 * paid for a faster desktop with a broken one. */
typedef struct {
    int  wallpaper, vignette;
    u32  desktop, w, h;
    bool light, glows, glass;
} wall_key_t;

static u32 *wall_cache;
static u32 wall_cache_w, wall_cache_h;
static wall_key_t wall_key;
static bool wall_valid;

static bool wall_still(int wp) {
    return wp == WALLPAPER_LAKE || wp == WALLPAPER_GRADIENT || wp == WALLPAPER_BLOOM || wp == WALLPAPER_GRID
        || wp == WALLPAPER_DOTS || wp == WALLPAPER_WEAVE;
}

/* --- a picture for the wallpaper -------------------------------------------
 *
 * Pictures writes /cfg/wallpaper.raw (W on a picture): "ZWP1", the width and
 * the height as 32-bit numbers, then a 0xRRGGBB pixel each, already made the
 * screen's size, the decoders being ring 3's. While it is there and the size
 * of the screen it is the wallpaper, drawn as the kept copy of a still one
 * is; taken away (Settings, or a wallpaper chosen there), the chosen one is
 * back. Looked for when the theme is, and read only when something on the
 * disk was written since. */
#define WALL_PIC "/cfg/wallpaper.raw"
static u32 *wall_pic;
static u32  wall_pic_gen = 0xFFFFFFFF;          /* vfs_changes when last looked */

static void wall_pic_look(void) {
    u32 g = vfs_changes();
    if (g == wall_pic_gen) return;
    wall_pic_gen = g;
    u32 size = 0;
    bool dir = false;
    u32 w = fb_width(), h = fb_height(), want = 12 + w * h * 4;
    bool there = vfs_stat(WALL_PIC, &size, &dir) && !dir && size == want;
    if (!there) {
        if (wall_pic) {
            kfree(wall_pic);
            wall_pic = 0;
            wall_valid = false;
            kprintf("desktop: the wallpaper is no longer a picture\n");
            need_frame();
        }
        return;
    }
    if (heap_total() - heap_used() < want * 3) return;   /* as the kept wallpaper: only with room to spare */
    u8 *raw = (u8 *)kmalloc(want);
    if (!raw) return;
    int n = vfs_read(WALL_PIC, (char *)raw, want);
    bool good = n == (int)want && raw[0] == 'Z' && raw[1] == 'W' && raw[2] == 'P' && raw[3] == '1'
                && *(u32 *)(raw + 4) == w && *(u32 *)(raw + 8) == h;
    if (!good) { kfree(raw); return; }
    u32 *px = (u32 *)kmalloc(w * h * 4);
    if (!px) { kfree(raw); return; }
    memcpy(px, raw + 12, w * h * 4);
    kfree(raw);
    if (wall_pic) kfree(wall_pic);
    wall_pic = px;
    kprintf("desktop: the wallpaper is a picture now\n");
    need_frame();
}

static void draw_wallpaper(void) {
    const theme_t *t = theme();
    if (wall_pic) { fb_back_restore(wall_pic); return; }
    if (!wall_still(t->wallpaper)) { paint_wallpaper(); return; }

    wall_key_t k;
    memset(&k, 0, sizeof(k));             /* compared whole, padding included */
    k.wallpaper = t->wallpaper; k.vignette = t->vignette;
    k.desktop = t->desktop; k.light = t->light; k.glows = t->glows; k.glass = t->look == LOOK_GLASS;
    k.w = fb_width(); k.h = fb_height();

    if (wall_cache && wall_valid && memcmp(&k, &wall_key, sizeof(k)) == 0) {
        fb_back_restore(wall_cache);
        return;
    }

    paint_wallpaper();

    /* A frame drawing only a rectangle painted only that much of it, so
       there is no whole picture to keep. The next whole frame keeps one. */
    int cx0, cy0, cx1, cy1;
    fb_clip_get(&cx0, &cy0, &cx1, &cy1);
    if (cx0 != 0 || cy0 != 0 || cx1 != (int)k.w || cy1 != (int)k.h) return;

    if (!wall_cache || wall_cache_w != k.w || wall_cache_h != k.h) {
        if (wall_cache) kfree(wall_cache);
        wall_cache = 0;
        wall_valid = false;
        u32 bytes = k.w * k.h * 4;
        if (heap_total() - heap_used() > bytes * 4) {
            wall_cache = (u32 *)kmalloc(bytes);
            wall_cache_w = k.w;
            wall_cache_h = k.h;
        }
    }
    if (wall_cache) {
        fb_back_save(wall_cache);
        wall_key = k;
        wall_valid = true;
    }
}

/* The three buttons on a title bar, right to left: close, maximise,
   minimise. A fixed-size window skips maximise. */
static int btn_w(void) { int v = theme()->button_w; return v >= 12 ? v : 30; }
static int btn_h(void) { int v = theme()->button_h; return v >= 10 ? v : 24; }

#define BTN_W  btn_w()
#define BTN_H  btn_h()
#define BTN_GAP  2

typedef enum { BTN_NONE = 0, BTN_CLOSE, BTN_MAX, BTN_MIN } button_t;

static void button_box(const window_t *w, button_t which, int *bx, int *by) {
    int slot = (which == BTN_CLOSE) ? 0 : (which == BTN_MAX ? 1 : 2);
    *bx = w->x + wm_outer_w(w) - WM_BORDER - 2 - BTN_W
          - slot * (BTN_W + BTN_GAP);
    *by = w->y + WM_BORDER + (WM_TITLE_H - BTN_H) / 2;
}

static button_t button_at(const window_t *w, int mx, int my) {
    button_t order[3] = { BTN_CLOSE, BTN_MAX, BTN_MIN };
    for (int i = 0; i < 3; i++) {
        if (order[i] == BTN_MAX && !w->resizable) continue;
        int bx, by;
        button_box(w, order[i], &bx, &by);
        if (mx >= bx && mx < bx + BTN_W && my >= by && my < by + BTN_H)
            return order[i];
    }
    return BTN_NONE;
}

/* Widen corners without taking the application's scrollbar. */
static bool grip_axes(const window_t *w, int mx, int my, int *dx, int *dy) {
    if (!w->resizable || w->snap_zone == SNAP_FULL) return false;
    int l = mx - w->x, t = my - w->y;
    int r = wm_outer_w(w) - 1 - l, b = wm_outer_h(w) - 1 - t;
    if (l < 0 || r < 0 || t < 0 || b < 0) return false;
    int edge = WM_BORDER > 4 ? WM_BORDER : 4;
    int grip = (t < 12 || b < 16) && (l < 12 || r < 16) ? 16 : edge;
    *dx = l < grip ? -1 : r < grip ? 1 : 0;
    *dy = t < grip ? -1 : b < grip ? 1 : 0;
    return *dx || *dy;
}

static bool on_grip(const window_t *w, int mx, int my) {
    int dx, dy;
    return grip_axes(w, mx, my, &dx, &dy);
}

/* --- the pieces a built surface is made of --------------------------------
 *
 * Raised and sunk are the same routine with the light coming from the other
 * side, which is the entire trick and the reason it is worth having in one
 * place: every button, well, panel and groove on this desktop is one of
 * these two calls, so they all catch the light from the same direction. */
static void raised(int x, int y, int w, int h) {
    const theme_t *t = theme();
    fb_bevel(x, y, w, h, t->edge_hi, t->edge_light, t->edge_shadow, t->edge_dark);
}

static void sunken(int x, int y, int w, int h) {
    const theme_t *t = theme();
    fb_bevel(x, y, w, h, t->edge_dark, t->edge_shadow, t->edge_light, t->edge_hi);
}

/* A button, with its face, that goes down when it is held. Pressed is not a
   colour change: the bevel inverts and the label moves a pixel down and
   right, so the thing genuinely looks depressed rather than highlighted. */
static void button_face(int x, int y, int w, int h, bool down, bool hot) {
    const theme_t *t = theme();

    /* Modern, a button at rest is not drawn at all. It appears under the
       pointer as a soft rounded patch and it deepens when it is pressed,
       which is how every desktop of the last decade does it: a row of
       buttons that are each a raised slab is a row of boxes, and what
       somebody is actually looking at is the labels. */
    if (t->look != LOOK_BUILT) {
        int r = h / 3 > 8 ? 8 : h / 3;
        if (down)      fb_round_rect_aa(x, y, w, h, r, t->accent_soft, 235);
        else if (hot)  fb_round_rect_aa(x, y, w, h, r, t->sheen, 110);
        return;
    }

    u32 face = hot && !down ? gfx_mix(t->surface, t->edge_hi, 60) : t->surface;
    fb_rect((u32)x, (u32)y, (u32)w, (u32)h, face);
    if (down) sunken(x, y, w, h);
    else      raised(x, y, w, h);
}

/* --- the marks on the title bar buttons ----------------------------------- */

/* The three marks, centred in whatever size the button is. They were drawn
 * at fixed offsets from the top left, which was the same thing as centred
 * while the button was sixteen by fourteen and stopped being it the moment
 * the button grew. */
#define MARK 10

static void mark_minimise(int x, int y, u32 c) {
    fb_rect((u32)(x + (BTN_W - MARK) / 2), (u32)(y + BTN_H / 2), MARK, 1, c);
}

static void mark_maximise(int x, int y, u32 c) {
    int bx = x + (BTN_W - MARK) / 2, by = y + (BTN_H - MARK) / 2;
    fb_rect((u32)bx, (u32)by, MARK, MARK, c);
    fb_rect((u32)(bx + 1), (u32)(by + 1), MARK - 2, MARK - 2, theme()->surface);
}

static void mark_restore(int x, int y, u32 c) {
    /* Two boxes, the back one peeking out, which is what a window that is
       already filling the screen offers to undo. */
    fb_rect((u32)(x + 6), (u32)(y + 2), 6, 6, c);
    fb_rect((u32)(x + 7), (u32)(y + 4), 4, 3, theme()->surface);
    fb_rect((u32)(x + 3), (u32)(y + 5), 6, 6, c);
    fb_rect((u32)(x + 4), (u32)(y + 7), 4, 3, theme()->surface);
}

static void mark_close(int x, int y, u32 c) {
    int bx = x + (BTN_W - MARK) / 2, by = y + (BTN_H - MARK) / 2;
    for (int i = 0; i < MARK; i++) {
        fb_rect((u32)(bx + i), (u32)(by + i), 1, 1, c);
        fb_rect((u32)(bx + i), (u32)(by + MARK - 1 - i), 1, 1, c);
    }
}

static void draw_chrome(window_t *w, bool focused) {
    const theme_t *t = theme();
    int ow = wm_outer_w(w), oh = wm_outer_h(w);

    /* Built, the frame is a raised plane with the window sunk into it, and
       it is square, because a bevel has to turn a corner to read as one and
       a rounded corner has nowhere to put the four edges.
     *
       Modern, it is a pane: one fill, one hairline around it, rounded, with
       a shadow underneath saying which window is in front. The shadow is
       the whole of that job here, which is why an unfocused window gets a
       shallower one rather than a drained title bar. */
    if (t->look != LOOK_BUILT) {
        int r = t->corner;
        if (r > 0 && t->shadows)
            fb_shadow(w->x, w->y, ow, oh, r, focused ? 7 : 3);
        if (t->look == LOOK_GLASS) {
            fb_glass(w->x, w->y, ow, oh, r, t->glass, focused ? 164 : 190, WM_TOP);
            int l, top, right, bottom;
            fb_clip_get(&l, &top, &right, &bottom);
            int start = top > w->y + WM_TOP ? top : w->y + WM_TOP;
            if (start < bottom) {
                fb_clip(l, start, right-l, bottom-start);
                fb_round_rect_aa(w->x, w->y, ow, oh, r, t->surface, 255);
                fb_clip(l, top, right-l, bottom-top);
            }
        } else {
            fb_round_rect_aa(w->x, w->y, ow, oh, r, t->surface, 255);
            u32 edge = focused ? gfx_mix(t->stroke, t->accent, 190) : t->stroke;
            fb_round_ring_aa(w->x, w->y, ow, oh, r, edge, focused ? 235 : 110, t->surface);
        }
    } else {
        fb_rect((u32)w->x, (u32)w->y, (u32)ow, (u32)oh, t->surface);
        raised(w->x, w->y, ow, oh);
    }

    /* --- the title bar ---------------------------------------------------- */
    int tx = w->x + WM_BORDER;
    int ty = w->y + WM_BORDER;
    int tw = ow - WM_BORDER * 2;

    if (t->look != LOOK_BUILT) {
        /* No band of colour. The title bar is the same material as the
           window, and the thing that says a window is in front is the
           shadow under it and the weight of its title. A coloured bar is a
           second answer to a question already answered, and it is the
           loudest thing on a screen that is mostly somebody's document. */
        u32 fg = focused ? t->text : t->text_dim;
        face_text(tx + 10, ty + (WM_TITLE_H - face_height(FACE_BODY)) / 2,
                  w->title, fg, focused ? FACE_BODY_BOLD : FACE_BODY);
    } else {
        if (focused) fb_hgradient(tx, ty, tw, WM_TITLE_H, t->title_a, t->title_b);
        else         fb_hgradient(tx, ty, tw, WM_TITLE_H, t->title_off_a,
                                  t->title_off_b);

        u32 title_fg = focused ? t->title_fg : t->title_off_fg;
        face_text(tx + 6, ty + (WM_TITLE_H - face_height(FACE_BODY_BOLD)) / 2,
                  w->title, title_fg, FACE_BODY_BOLD);
    }

    button_t order[3] = { BTN_CLOSE, BTN_MAX, BTN_MIN };
    for (int i = 0; i < 3; i++) {
        if (order[i] == BTN_MAX && !w->resizable) continue;

        int bx, by;
        button_box(w, order[i], &bx, &by);
        bool hot = last_mx >= bx && last_mx < bx + BTN_W
                && last_my >= by && last_my < by + BTN_H;

        u32 mark = t->text;
        if (t->look == LOOK_GLASS) {
            u32 dot = order[i] == BTN_CLOSE ? 0xff605b : order[i] == BTN_MAX ? 0x30c764 : 0xffbb36;
            int d = hot ? 16 : 13;
            int dx = bx + (BTN_W-d)/2, dy = by + (BTN_H-d)/2;
            fb_round_rect_aa(dx-1, dy-1, d+2, d+2, d/2+1, 0x182336, focused || hot ? 65 : 32);
            fb_round_rect_aa(dx, dy, d, d, d/2, dot, focused || hot ? 255 : 155);
            if (focused && !hot)
                fb_round_rect_aa(dx+3, dy+2, d-6, 3, 1, 0xffffff, 85);
            if (!hot) continue;
            mark = 0x302535;
        } else if (t->look != LOOK_BUILT) {
            /* Nothing at rest, a patch under the pointer, and red under the
               pointer on close. Red on the one button that cannot be undone
               and on no other is the clearest thing a title bar does. */
            if (hot && order[i] == BTN_CLOSE) {
                fb_round_rect_aa(bx, by, BTN_W, BTN_H, 5,
                                 RGB(0xD9, 0x3A, 0x3A), 240);
                mark = RGB(0xFF, 0xFF, 0xFF);
            } else if (hot) {
                fb_round_rect_aa(bx, by, BTN_W, BTN_H, 5, t->sheen, 130);
            }
        } else {
            button_face(bx, by, BTN_W, BTN_H, false, hot);
        }
        switch (order[i]) {
        case BTN_CLOSE: mark_close(bx, by, mark); break;
        case BTN_MAX:
            if (w->snap_zone == SNAP_FULL) mark_restore(bx, by, mark);
            else              mark_maximise(bx, by, mark);
            break;
        default:        mark_minimise(bx, by, mark); break;
        }
    }

    /* --- and the client area, sunk into the frame ------------------------- */
    int cx = w->x + WM_BORDER;
    int cy = w->y + WM_TOP;
    if (t->look != LOOK_BUILT) {
        /* A hairline rather than a well. Sinking the page into the frame is
           what a built surface does to say "this part is the program"; with
           no bevels anywhere else it reads as a groove nobody asked for. */
        fb_frame((u32)(cx - 1), (u32)(cy - 1), (u32)(w->cw + 2),
                 (u32)(w->ch + 2), t->stroke);
    } else {
        sunken(cx - 1, cy - 1, w->cw + 2, w->ch + 2);
    }

    /* Three short strokes in the corner, which is how a grip has looked for
       long enough that nobody needs to be told. Bevelled rather than drawn
       in one colour, so it belongs to the same surface as everything else. */
    if (w->resizable && w->snap_zone != SNAP_FULL) {
        int gx = w->x + ow - 4, gy = w->y + oh - 4;
        for (int i = 0; i < 3; i++) {
            int d = i * 4;
            fb_rect((u32)(gx - d - 1), (u32)(gy - 2), 3, 1, t->edge_hi);
            fb_rect((u32)(gx - d - 1), (u32)(gy - 1), 3, 1, t->edge_dark);
            fb_rect((u32)(gx - 2), (u32)(gy - d - 1), 1, 3, t->edge_hi);
            fb_rect((u32)(gx - 1), (u32)(gy - d - 1), 1, 3, t->edge_dark);
        }
    }
}

/* Changes a window's size, whoever owns it.
 *
 * A window the kernel drew into owns its own pixels and they are simply
 * replaced. One a program draws into is the window server's business,
 * because the same memory is mapped into that program's address space and
 * the program has to be told. */
/* The smallest a window may be resized to. */
#define WM_MIN_CW 120
#define WM_MIN_CH 60

bool wm_resize(window_t *w, int cw, int ch) {
    if (!w || cw < WM_MIN_CW || ch < WM_MIN_CH) return false;
    if (w->owned_by_user) return winsrv_resize_window(w, cw, ch);
    if (w->cw == cw && w->ch == ch) return true;

    u32 *fresh = (u32 *)kmalloc((u32)(cw * ch) * 4);
    if (!fresh) return false;
    surf_clear(fresh, cw, ch, theme()->surface);
    kfree(w->canvas);
    w->canvas = fresh;
    w->cw = cw;
    w->ch = ch;
    w->dirty = true;
    need_frame();
    return true;
}

/* Remembers where a window was, so there is something to go back to. Only
   the first of a run of these counts: snapping a maximised window and then
   restoring it should give back where it was before any of it. */
static void remember_place(window_t *w) {
    if (w->snap_zone != SNAP_NONE || w->constrained) return;
    w->restore_x = dragging == w ? drag_start_x : w->x;
    w->restore_y = dragging == w ? drag_start_y : w->y;
    w->restore_cw = w->want_cw ? w->want_cw : w->cw;
    w->restore_ch = w->want_ch ? w->want_ch : w->ch;
}

static bool place(window_t *w, int x, int y, int cw, int ch) {
    if (!wm_resize(w, cw, ch)) return false;
    w->x = x;
    w->y = y;
    need_frame();
    return true;
}

/* A tile always leaves room for the dock unless it auto-hides. Using
   work_h() while leaving maximised mode would cover a newly visible dock. */
static int tile_height(void) {
    return theme()->dock_hide >= 2 ? (int)fb_height() : panel_rest_y();
}

static void snap_rect(snap_t zone, int *x, int *y, int *cw, int *ch) {
    int fw = (int)fb_width();
    int fh = zone == SNAP_FULL && theme()->dock_hide ? (int)fb_height() : tile_height();
    bool right = zone == SNAP_RIGHT || zone == SNAP_TOP_RIGHT || zone == SNAP_BOTTOM_RIGHT;
    bool bottom = zone == SNAP_BOTTOM_LEFT || zone == SNAP_BOTTOM_RIGHT;
    bool top = zone == SNAP_TOP_LEFT || zone == SNAP_TOP_RIGHT;
    *x = right ? fw / 2 : 0;
    *y = bottom ? fh / 2 : 0;
    *cw = (zone == SNAP_FULL || right ? fw : fw / 2) - *x - WM_BORDER * 2;
    *ch = (top ? fh / 2 : fh) - *y - WM_TOP - WM_BORDER;
}

/* The flag follows what happened, not what was asked for. It used to be set
   whether or not the resize went through, and the window server refused
   anything wider than 1600: on a 1920 screen every maximise left the window
   at its old size flagged as maximised, so the panel tucked itself away,
   the grip vanished and the button offered to restore a window that had
   never moved. */
static void apply_snap(window_t *w, snap_t zone) {
    if (!w->resizable || zone == SNAP_NONE) return;
    remember_place(w);
    int x, y, cw, ch;
    snap_rect(zone, &x, &y, &cw, &ch);
    if (place(w, x, y, cw, ch)) {
        w->snap_zone = zone;
        w->constrained = false;
    }
}

static bool restore_place(window_t *w) {
    int maxw = (int)fb_width() - WM_BORDER * 2;
    int maxh = tile_height() - WM_TOP - WM_BORDER;
    int cw = w->restore_cw < WM_MIN_CW ? WM_MIN_CW : w->restore_cw;
    int ch = w->restore_ch < WM_MIN_CH ? WM_MIN_CH : w->restore_ch;
    if (cw > maxw) cw = maxw;
    if (ch > maxh) ch = maxh;
    int x = w->restore_x, y = w->restore_y;
    if (x + cw > maxw) x = maxw - cw;
    if (y + ch > maxh) y = maxh - ch;
    if (!place(w, x < 0 ? 0 : x, y < 0 ? 0 : y, cw, ch)) return false;
    w->snap_zone = SNAP_NONE;
    w->constrained = w->restore_cw > maxw || w->restore_ch > maxh ||
                     w->restore_x > x || w->restore_y > y;
    return true;
}

static void toggle_maximize(window_t *w) {
    if (!w->resizable) return;
    if (w->snap_zone == SNAP_FULL) restore_place(w);
    else apply_snap(w, SNAP_FULL);
}

static void set_minimized(window_t *w, bool yes) {
    if (w->minimized == yes) return;
    w->minimized = yes;
    w->hidden_by_desktop = false;
    if (!yes) wm_raise(w);
    need_frame();
}

/* The size a corner drag is currently asking for, clamped so a window
   cannot be dragged smaller than something usable or off the work area. */
static void resize_from_pointer(int mx, int my, int *cw_out, int *ch_out) {
    if (!resizing) return;
    int cw = resizing->cw, ch = resizing->ch;
    int right = resizing->x + cw, bottom = resizing->y + ch;
    if (resize_dx) {
        int limit = resize_dx < 0 ? right : (int)fb_width() - resizing->x - WM_BORDER * 2;
        cw += resize_dx * (mx - resize_off_x);
        if (cw > limit) cw = limit;
        if (cw < 160) cw = 160;
    }
    if (resize_dy) {
        int limit = resize_dy < 0 ? bottom : work_h() - resizing->y - WM_TOP - WM_BORDER;
        ch += resize_dy * (my - resize_off_y);
        if (ch > limit) ch = limit;
        if (ch < 80) ch = 80;
    }
    resize_x = resize_dx < 0 ? right - cw : resizing->x;
    resize_y = resize_dy < 0 ? bottom - ch : resizing->y;
    *cw_out = cw;
    *ch_out = ch;
}

/* Which edge of the screen the pointer is close enough to for a snap. */
static snap_t snap_zone_at(int mx, int my) {
    if (!theme()->snap) return SNAP_NONE;
    const int EDGE = 12, CORNER = 44;
    bool left = mx < CORNER, right = mx >= (int)fb_width() - CORNER;
    bool near_side = mx <= EDGE || mx >= (int)fb_width() - EDGE;
    if ((left || right) && (near_side || my <= EDGE) && my < CORNER)
        return left ? SNAP_TOP_LEFT : SNAP_TOP_RIGHT;
    if ((left || right) && (near_side || my >= (int)fb_height() - EDGE)
        && my >= tile_height() - CORNER)
        return left ? SNAP_BOTTOM_LEFT : SNAP_BOTTOM_RIGHT;
    if (my <= EDGE) return SNAP_FULL;
    if (mx <= EDGE) return SNAP_LEFT;
    if (mx >= (int)fb_width() - EDGE) return SNAP_RIGHT;
    return SNAP_NONE;
}

/* Dragging a window quickly back and forth means "get everything else out
   of my way". Recognised as several changes of direction inside a second,
   which a person aiming at something never does by accident. */
static void shake_note(int mx) {
    u64 now = timer_ticks();
    if (shake_n >= SHAKE_SAMPLES) {
        for (int i = 1; i < SHAKE_SAMPLES; i++) {
            shake_x[i - 1] = shake_x[i];
            shake_t[i - 1] = shake_t[i];
        }
        shake_n = SHAKE_SAMPLES - 1;
    }
    shake_x[shake_n] = mx;
    shake_t[shake_n] = now;
    shake_n++;
}

static bool shake_detected(void) {
    if (shake_n < SHAKE_SAMPLES) return false;
    if (shake_t[SHAKE_SAMPLES - 1] - shake_t[0] > timer_hz()) return false;

    int turns = 0;
    int last_dir = 0;
    for (int i = 1; i < SHAKE_SAMPLES; i++) {
        int d = shake_x[i] - shake_x[i - 1];
        if (d > -24 && d < 24) continue;          /* too small to count */
        int dir = d > 0 ? 1 : -1;
        if (last_dir && dir != last_dir) turns++;
        last_dir = dir;
    }
    return turns >= 3;
}

static void shake_reset(void) { shake_n = 0; }

/* How strongly item i should be lit: rising for the one under the pointer,
   falling for the one it just left, nothing for the rest. */
static u32 item_light(int i) {
    u32 p = phase_of(menu_hover_since, HOVER_MS);
    if (i == menu_hover) return p;
    if (i == menu_left)  return ANIM_FULL - p;
    return 0;
}

static void draw_panel(int x, int y, int w, int h, int r, int alpha, bool inset) {
    const theme_t *t = theme();
    if (t->look == LOOK_GLASS) {
        fb_glass(x, y, w, h, r, t->overlay, 181, 0);
        return;
    }
    fb_round_rect_aa(x, y, w, h, r, t->overlay, alpha);
    fb_round_rect_aa(x, y, w, h, r, t->stroke, 85);
    if (inset) fb_round_rect_aa(x+1, y+1, w-2, h-2, r-1, t->overlay, 252);
}

static void menu_highlight(int x, int y, int w, int alpha) {
    const theme_t *t = theme();
    if (t->look == LOOK_GLASS) {
        fb_round_rect_aa(x, y+1, w, MENU_ITEM-2, 12, t->accent, alpha+20);
        fb_round_rect_aa(x+1, y+2, w-2, MENU_ITEM-4, 11, t->surface, 68);
        fb_round_rect_aa(x+10, y+2, w-20, 1, 0, 0xffffff, 98);
    } else {
        fb_round_rect_aa(x, y+1, w, MENU_ITEM-2, 8, t->accent, alpha);
    }
}

static void draw_menu(void) {
    if (!menu_open) return;
    const theme_t *t = theme();
    int h = menu_h();

    /* It comes up from below rather than appearing. Eight pixels is enough
       to be read as movement and short enough not to be waited for. */
    u32 p = phase_of(menu_since, MENU_MS);
    int rise = (int)(((ANIM_FULL - p) * 8) / ANIM_FULL);
    int mx = menu_x, my = menu_top() + rise;

    if (t->look != LOOK_BUILT) {
        /* A floating panel, so it gets the deepest shadow on the desktop:
           it is the one thing that is genuinely above everything else and
           it is gone again in a moment. */
        if (t->shadows) fb_shadow(mx, my, MENU_W, h, 16, 12);
        draw_panel(mx, my, MENU_W, h, 16, 250, true);
    } else {
        fb_rect((u32)mx, (u32)my, MENU_W, (u32)h, t->surface);
        raised(mx, my, MENU_W, h);
    }

    /* There was a strip of colour down the left of this with the letters
       Z E L R stacked in it, and a coloured tile beside every entry holding
       the first letter of the word next to it. Thirteen of those is not
       thirteen icons, it is the same word twice, and the strip was the one
       thing on the screen that was decoration rather than information.
     *
       What is down the left now is the only thing that earns that column:
       which kind of thing you are after. */

    /* --- what was typed, and what matches it ------------------------------- */
    if (menu_qn > 0) {
        int qx = mx + MENU_PAD, qw = MENU_W - MENU_PAD * 2;
        int qy = my + MENU_PAD;

        face_text(qx + 12, qy + (MENU_ITEM - face_height(FACE_BODY)) / 2,
                  menu_q, t->text, FACE_BODY);

        /* A caret, steady rather than blinking. Nothing on this desktop
           blinks and adding the one thing that does would need a timer
           whose whole job is to make a line disappear. */
        int cx = qx + 14 + face_width(menu_q, FACE_BODY);
        fb_rect((u32)cx, (u32)(qy + 7), 1, (u32)(MENU_ITEM - 14), t->accent);

        if (t->look != LOOK_BUILT)
            fb_round_rect_aa(qx + 8, qy + MENU_ITEM - 1, qw - 16, 1, 0,
                             t->stroke, 130);
        else
            fb_bevel_thin(qx, qy + MENU_ITEM - 1, qw, 1,
                          t->edge_shadow, t->edge_hi);

        const mitem_t *hit[MENU_HITS];
        int n = menu_hits(hit, MENU_HITS);

        if (n == 0) {
            face_text(qx + 12,
                      qy + MENU_ITEM
                      + (MENU_ITEM - face_height(FACE_BODY)) / 2,
                      "nothing by that name", t->text_mute, FACE_BODY);
            return;
        }

        for (int j = 0; j < n; j++) {
            int iy = qy + (j + 1) * MENU_ITEM;
            bool on = item_light(MENU_RIGHT + j) > ANIM_FULL / 2;

            if (t->look != LOOK_BUILT) {
                if (on) menu_highlight(qx, iy, qw, 42);
                face_text(qx + 12,
                          iy + (MENU_ITEM - face_height(FACE_BODY)) / 2,
                          hit[j]->label, t->text, FACE_BODY);
            } else {
                if (on) fb_rect((u32)qx, (u32)iy, (u32)qw, MENU_ITEM,
                                t->accent);
                face_text(qx + 8,
                          iy + (MENU_ITEM - face_height(FACE_BODY)) / 2,
                          hit[j]->label, on ? t->accent_text : t->text,
                          FACE_BODY);
            }
        }
        return;
    }

    /* --- the kinds, down the left ------------------------------------------ */
    int rx = mx + MENU_PAD;
    int rw = MENU_RAIL - 8;

    for (int i = 0; i < MCAT_N; i++) {
        int iy = my + MENU_PAD + i * MENU_ITEM;
        bool here = (i == menu_cat);
        bool lit  = item_light(i) > ANIM_FULL / 2;

        if (t->look != LOOK_BUILT) {
            if (here)     menu_highlight(rx, iy, rw, 58);
            else if (lit) fb_round_rect_aa(rx, iy + 1, rw, MENU_ITEM - 2, 8,
                                           t->text, 20);

            /* A short bar against the left edge of the one that is open,
               because a fill alone cannot be told apart from a hover and
               this column has one of each on it at once. */
            if (here)
                fb_round_rect_aa(rx + 2, iy + 9, 3, MENU_ITEM - 18, 1,
                                 t->accent, 255);

            face_text(rx + 14, iy + (MENU_ITEM - face_height(FACE_BODY)) / 2,
                      MCAT[i].name, here || t->look == LOOK_GLASS ? t->text : t->text_dim, FACE_BODY);

            /* How many are in it, set small and against the far edge. A
               category is worth choosing partly for how much is behind it,
               and that is one number the column has room for. */
            char n[4];
            kformat(n, sizeof(n), "%d", MCAT[i].n);
            face_text(rx + rw - 10 - face_width(n, FACE_SMALL),
                      iy + (MENU_ITEM - face_height(FACE_SMALL)) / 2,
                      n, t->text_mute, FACE_SMALL);
        } else {
            if (here || lit)
                fb_rect((u32)rx, (u32)iy, (u32)rw, MENU_ITEM,
                        here ? t->accent : t->edge_hi);
            face_text(rx + 8, iy + (MENU_ITEM - face_height(FACE_BODY)) / 2,
                      MCAT[i].name, here ? t->accent_text : t->text,
                      FACE_BODY);
        }
    }

    /* --- the rule between the columns -------------------------------------- */
    int sx = mx + MENU_PAD + MENU_RAIL - 4;
    if (t->look != LOOK_BUILT)
        fb_round_rect_aa(sx, my + MENU_PAD + 6, 1, h - MENU_PAD * 2 - 12, 0,
                         t->stroke, 110);
    else
        fb_bevel_thin(sx, my + MENU_PAD, 1, h - MENU_PAD * 2,
                      t->edge_shadow, t->edge_hi);

    /* --- the things of that kind, down the right --------------------------- */
    int ix = mx + MENU_PAD + MENU_RAIL + 4;
    int iw = MENU_PANE - MENU_PAD - 4;

    for (int j = 0; j < MCAT[menu_cat].n; j++) {
        int iy = my + MENU_PAD + j * MENU_ITEM;
        bool on = item_light(MENU_RIGHT + j) > ANIM_FULL / 2;

        if (t->look != LOOK_BUILT) {
            /* A rounded patch rather than a bar to the edges, so the panel
               keeps its margin and the highlight reads as a thing being
               pointed at rather than a row being filled in. */
            if (on)
                menu_highlight(ix, iy, iw, 42);

            /* Full strength, all of them: dimming the ones the kernel
               handles made four working commands look unavailable. */
            face_text(ix + 12,
                      iy + (MENU_ITEM - face_height(FACE_BODY)) / 2,
                      MCAT[menu_cat].items[j].label, t->text, FACE_BODY);
        } else {
            if (on) fb_rect((u32)ix, (u32)iy, (u32)iw, MENU_ITEM, t->accent);
            face_text(ix + 8, iy + (MENU_ITEM - face_height(FACE_BODY)) / 2,
                      MCAT[menu_cat].items[j].label,
                      on ? t->accent_text : t->text, FACE_BODY);
        }
    }
}

/* How strongly a row of the desktop menu should be lit. The same two
   variables and the same rise as the launcher, kept apart from it because
   the two can never be open at once but can both be halfway through
   fading when the other opens. */
static u32 ctx_light(int i) {
    u32 p = phase_of(ctx_hover_since, HOVER_MS);
    if (i == ctx_hover) return p;
    if (i == ctx_left)  return ANIM_FULL - p;
    return 0;
}

static void draw_ctx(void) {
    if (!ctx_open) return;
    const theme_t *t = theme();

    u32 p = phase_of(ctx_since, MENU_MS);
    int rise = (int)(((ANIM_FULL - p) * 6) / ANIM_FULL);
    int mx = ctx_x, my = ctx_y + rise;

    if (t->look != LOOK_BUILT) {
        if (t->shadows) fb_shadow(mx, my, CTX_W, CTX_H, 14, 12);
        draw_panel(mx, my, CTX_W, CTX_H, 14, 250, true);
    } else {
        fb_rect((u32)mx, (u32)my, CTX_W, CTX_H, t->surface);
        raised(mx, my, CTX_W, CTX_H);
    }

    int ix = mx + CTX_PAD;
    int iw = CTX_W - CTX_PAD * 2;

    for (int i = 0; i < CTX_N; i++) {
        int iy = my + CTX_PAD + i * CTX_ITEM;
        bool on = ctx_light(i) > ANIM_FULL / 2;

        if (t->look != LOOK_BUILT) {
            if (on) fb_round_rect_aa(ix, iy + 1, iw, CTX_ITEM - 2, 7,
                                     t->accent, 42);
            face_text(ix + 12, iy + (CTX_ITEM - face_height(FACE_BODY)) / 2,
                      CTX[i].label, t->text, FACE_BODY);
        } else {
            if (on) fb_rect((u32)ix, (u32)iy, (u32)iw, CTX_ITEM, t->accent);
            face_text(ix + 8, iy + (CTX_ITEM - face_height(FACE_BODY)) / 2,
                      CTX[i].label, on ? t->accent_text : t->text, FACE_BODY);
        }

        /* The rule between what opens something and what happens to what
           is already open. */
        if (i == 4 && t->look != LOOK_BUILT)
            fb_round_rect_aa(ix + 8, iy - 1, iw - 16, 1, 0, t->stroke, 120);
        else if (i == 4)
            fb_rect((u32)ix, (u32)iy, (u32)iw, 1, t->edge_shadow);
    }
}

/* The outline of where a dragged window would land. Drawn as a frame
   rather than a filled rectangle so what is underneath stays readable. */
static void draw_snap_preview(void) {
    if (snap_preview == SNAP_NONE) return;
    const theme_t *t = theme();

    int x, y, cw, ch;
    snap_rect(snap_preview, &x, &y, &cw, &ch);
    int ow = cw + WM_BORDER * 2, oh = ch + WM_TOP + WM_BORDER;

    if (t->look == LOOK_GLASS)
        fb_round_rect_aa(x, y, ow, oh, t->corner, t->accent, 42);
    for (int i = 0; i < 3; i++)
        fb_round_frame(x + i, y + i, ow - i * 2, oh - i * 2, t->corner, t->accent);
    fb_rect((u32)(x + 3), (u32)(y + 3), (u32)(ow - 6), WM_TITLE_H - 3,
            gfx_mix(t->desktop, t->accent, 90));
}

/* While a corner is being dragged, the frame stays where it is and this
   shows the size being asked for. The surface itself is swapped once, when
   the button comes up. */
static void draw_resize_preview(void) {
    if (!resizing) return;
    const theme_t *t = theme();
    int ow = resize_cw + WM_BORDER * 2, oh = resize_ch + WM_TOP + WM_BORDER;
    for (int i = 0; i < 2; i++)
        fb_round_frame(resize_x + i, resize_y + i,
                       ow - i * 2, oh - i * 2, t->corner, t->accent);
    char size[32];
    kformat(size, sizeof(size), "%d x %d", resize_cw, resize_ch);
    int width = face_width(size, FACE_BODY) + 24;
    int x = resize_x + (ow - width) / 2, y = resize_y + oh / 2 - 15;
    fb_round_rect_aa(x, y, width, 30, 12, t->surface, 244);
    face_text(x + 12, y + (30 - face_height(FACE_BODY))/2, size, t->text, FACE_BODY);
}

/* --- the apps on the panel -----------------------------------------------
 *
 * A pinned app is an icon in the panel whether it is running or not, and a
 * running one whose program is pinned is shown by that icon rather than
 * twice. So the panel reads left to right as: what you keep, then what you
 * happen to have open.
 */



/* Resolve saved names through the launcher before running anything. */
#define PIN_STEP 40
#define PIN_COUNT 10
static const mitem_t *pins[PIN_COUNT];
static int npins, dock_page, pin_held = -1;
static int pin_press_x, pin_press_y;
static bool pin_moved;

static const mitem_t *dock_app(const char *app) {
    if (!app || !*app) return 0;
    for (int c=0; c<MCAT_N; c++)
        for (int j=0; j<MCAT[c].n; j++) {
            const mitem_t *it = &MCAT[c].items[j];
            if (it->program && (!strcmp(app,it->program) || !strcmp(app,it->program+5))) return it;
        }
    return 0;
}

static int pin_index(const mitem_t *it) {
    for (int i=0; i<npins; i++) if (pins[i]==it) return i;
    return -1;
}

static void read_pins(void) {
    char names[PIN_COUNT][32];
    npins = dock_page = 0;
    pin_held = -1;
    int bytes = vfs_read("/cfg/dock.pins", (char *)names, sizeof(names));
    for (int i=0; i<bytes/32 && i<PIN_COUNT; i++) {
        names[i][31] = 0;
        const mitem_t *it = dock_app(names[i]);
        if (it && pin_index(it)<0) pins[npins++] = it;
    }
}

static void save_pins(void) {
    char names[PIN_COUNT][32] = {{0}};
    for (int i=0; i<npins; i++) strncpy(names[i],pins[i]->program,31);
    vfs_mkdir("/cfg");
    if (!vfs_write("/cfg/dock.pins", names, sizeof(names)))
        wm_notice("Dock changes could not be saved");
    need_frame();
}

static void toggle_pin(const mitem_t *it) {
    if (!it || !it->program) return;
    int slot = pin_index(it);
    if (slot >= 0) {
        for (int i=slot; i+1<npins; i++) pins[i] = pins[i+1];
        npins--;
    } else if (npins < PIN_COUNT) pins[npins++] = it;
    else { wm_notice("The dock holds up to ten pins"); return; }
    save_pins();
}

static void move_pin(int from, int to) {
    if (from == to || from < 0 || to < 0 || from >= npins || to >= npins) return;
    const mitem_t *item = pins[from];
    int step = from < to ? 1 : -1;
    for (int i = from; i != to; i += step) pins[i] = pins[i+step];
    pins[to] = item;
    save_pins();
}

static int pin_window(int slot) {
    for (int i=nwin-1; i>=0; i--) if (dock_app(stack[i]->app)==pins[slot]) return i;
    return -1;
}

/* One set of rectangles for drawing, dragging and clicks. Share the space
   left by short titles between longer ones. On a very narrow dock, reserve
   a final button for cycling through pages of compact icons. */
typedef struct { int pin, win, x, w; } dock_slot;
#define DOCK_SLOTS (PIN_COUNT + WM_MAX_WINDOWS)
typedef struct { dock_slot slots[DOCK_SLOTS]; int first, end, pages, more; } dock_row;

static void dock_layout(dock_row *row, int x, int right, int page) {
    int n = 0, room = right-x;
    bool represented[WM_MAX_WINDOWS] = {0};
    for (int i = 0; i < npins; i++) {
        int win = pin_window(i);
        row->slots[n++] = (dock_slot){i, win, 0, PIN_STEP-6};
        if (win >= 0) represented[win] = true;
    }
    for (int i = 0; i < nwin; i++)
        if (!represented[i]) row->slots[n++] = (dock_slot){-1, i, 0, chip_width(stack[i])};
    row->first = row->end = 0;
    row->pages = 1;
    row->more = -1;
    if (!n || room < 24 || (n > 1 && room < 56)) return;
    int per = n;
    if (room < n*32-6 && room >= 56) {
        per = (room-26)/32;
        if (per < 1) per = 1;
        room -= 32;
        row->more = x+room+6;
        row->pages = (n+per-1)/per;
    }
    row->first = (page % row->pages)*per;
    row->end = row->first+per;
    if (row->end > n) row->end = n;
    /* Find the largest common width limit that leaves room for every
       remaining gap. Natural widths never exceed 160 pixels. */
    int lo = 0, hi = 160;
    while (lo < hi) {
        int mid = (lo+hi+1)/2, used = -6;
        for (int i = row->first; i < row->end; i++) {
            int w = row->slots[i].w;
            used += (w < mid ? w : mid)+6;
        }
        if (used <= room) lo = mid;
        else hi = mid-1;
    }
    for (int i = row->first; i < row->end; i++) {
        dock_slot *slot = &row->slots[i];
        if (slot->w > lo) slot->w = lo;
        slot->x = x;
        x += slot->w+6;
    }
}

static void current_dock(dock_row *row) {
    dock_layout(row, taskbar_chips_x(), taskbar_chips_end(), dock_page);
    dock_page %= row->pages;
}

static void turn_dock(bool back) {
    dock_row row;
    current_dock(&row);
    dock_page = (dock_page + (back ? row.pages-1 : 1)) % row.pages;
    need_frame();
}

static void dock_symbol(const mitem_t *app, const char *title, int cx, int cy, u32 ink) {
    const char *program = app ? app->program : "";
    if (!strcmp(program, "/bin/browser")) {
        fb_round_frame(cx-9, cy-9, 18, 18, 9, ink);
        fb_round_frame(cx-4, cy-9, 8, 18, 4, ink);
        fb_rect(cx-8, cy, 16, 1, ink);
    } else if (!strcmp(program, "/bin/files")) {
        fb_round_rect_aa(cx-10, cy-8, 10, 6, 2, 0xcd922d, 255);
        fb_round_rect_aa(cx-10, cy-5, 20, 12, 3, 0xe6b445, 255);
    } else if (!strcmp(program, "/bin/term")) {
        fb_round_rect_aa(cx-10, cy-8, 20, 16, 4, 0x202b3a, 255);
        for (int i=0; i<4; i++) {
            fb_rect(cx-6+i, cy-4+i, 2, 1, 0x87efbb);
            fb_rect(cx-6+i, cy+2-i, 2, 1, 0x87efbb);
        }
        fb_rect(cx, cy+3, 6, 1, 0xffffff);
    } else if (!strcmp(program, "/bin/settings")) {
        for (int i=0; i<3; i++) {
            int y = cy-6+i*6;
            fb_rect(cx-9, y, 18, 2, ink);
            fb_round_rect_aa(cx+(i==1 ? 2 : -6), y-2, 6, 6, 3, ink, 255);
        }
    } else if (!strcmp(program, "/bin/notes")) {
        fb_round_rect_aa(cx-8, cy-9, 16, 18, 3, 0xf9d475, 255);
        for (int i=0; i<3; i++) fb_rect(cx-5, cy-4+i*4, i==2 ? 6 : 10, 1, 0x885728);
    } else if (!strcmp(program, "/bin/calc")) {
        fb_round_rect_aa(cx-8, cy-10, 16, 20, 4, 0x37445e, 255);
        fb_rect(cx-5, cy-7, 10, 4, 0xe2f0fa);
        for (int i=0; i<6; i++)
            fb_rect(cx-5+(i%3)*4, cy+(i/3)*4, 2, 2, i%3==2 ? 0xffb13c : 0xffffff);
    } else if (!strcmp(program, "/bin/calendar")) {
        fb_round_rect_aa(cx-9, cy-9, 18, 18, 4, 0xfff9f3, 255);
        fb_round_rect_aa(cx-9, cy-9, 18, 6, 3, 0xed5154, 255);
        for (int i=0; i<6; i++)
            fb_rect(cx-6+(i%3)*5, cy+(i/3)*4, 3, 2, i==1 ? 0xed5154 : 0x586580);
    } else if (!strcmp(program, "/bin/clock")) {
        fb_round_frame(cx-9, cy-9, 18, 18, 9, ink);
        fb_rect(cx-1, cy-6, 2, 7, ink);
        fb_rect(cx, cy-1, 5, 2, ink);
    } else if (!strcmp(program, "/bin/paint")) {
        fb_round_rect_aa(cx-10, cy-9, 20, 17, 8, 0xf2d5a5, 255);
        fb_round_rect_aa(cx-7, cy-4, 5, 5, 2, 0xe95457, 255);
        fb_round_rect_aa(cx-1, cy-7, 5, 5, 2, 0xe49817, 255);
        fb_round_rect_aa(cx+3, cy-1, 5, 5, 2, 0x357be2, 255);
        fb_round_rect_aa(cx-3, cy+2, 4, 4, 2, 0x299d6e, 255);
    } else if (!strcmp(program, "/bin/monitor")) {
        fb_round_frame(cx-10, cy-8, 20, 16, 4, ink);
        for (int i=0; i<4; i++) {
            int h = i==1 ? 9 : i==2 ? 6 : 3;
            fb_rect(cx-7+i*4, cy+4-h, 2, h, ink);
        }
    } else if (!strcmp(program, "/bin/music")) {
        fb_rect(cx-3, cy-7, 11, 3, ink);
        for (int i=0; i<2; i++) {
            fb_rect(cx-3+i*9, cy-6, 2, 12, ink);
            fb_round_rect_aa(cx-8+i*9, cy+3, 7, 5, 2, ink, 255);
        }
    } else {
        const char *name = app ? app->label : title;
        char mark[3] = {name[0] ? name[0] : '?', name[0] ? name[1] : 0, 0};
        if (face_width(mark, FACE_BODY_BOLD) > 24) mark[1] = 0;
        face_text(cx-face_width(mark, FACE_BODY_BOLD)/2, cy-face_height(FACE_BODY_BOLD)/2,
                  mark, ink, FACE_BODY_BOLD);
    }
}

static void dock_title(const window_t *win, int x, int y, int width, int height, u32 ink) {
    if (width < 58 && face_width(win->title, FACE_BODY) > width-20) {
        dock_symbol(dock_app(win->app), win->title, x+width/2, y+height/2, ink);
        return;
    }
    char text[sizeof(win->title)+4];
    strncpy(text, win->title, sizeof(win->title));
    text[sizeof(win->title)] = 0;
    int n = strlen(text);
    while (n && face_width(text, FACE_BODY) > width-20) {
        do { n--; } while (n && ((u8)text[n] & 0xc0) == 0x80);
        text[n] = text[n+1] = text[n+2] = '.';
        text[n+3] = 0;
    }
    face_text(x+10, y+(height-face_height(FACE_BODY))/2, text, ink, FACE_BODY);
}

/* The hour and minute where the machine is (zone.h): the clock read
   alone was UTC, the wrong hour for nearly everybody. */
static void clock_text_at(const zone_time_t *z, char *out, u32 cap) {
    kformat(out, cap, "%02d:%02d", z->local.hour, z->local.minute);

    /* Twelve hour is the same string with the hour folded and two letters
       after it, rather than a second formatter: the clock is the
       desktop's, and the only thing the desktop wants from the hardware is
       the hour it actually is. */
    if (!theme()->clock_24 && cap >= 9
        && out[0] >= '0' && out[0] <= '9' && out[2] == ':') {
        int hh = (out[0] - '0') * 10 + (out[1] - '0');
        bool pm = hh >= 12;
        int h12 = hh % 12;
        if (!h12) h12 = 12;
        out[0] = (char)('0' + h12 / 10);
        out[1] = (char)('0' + h12 % 10);
        out[5] = ' ';
        out[6] = pm ? 'p' : 'a';
        out[7] = 'm';
        out[8] = 0;
        /* A leading nought on a twelve hour clock is the one thing nobody
           writes. */
        if (out[0] == '0') {
            for (int i = 0; i < 8; i++) out[i] = out[i + 1];
        }
    }
}

void wm_test_clock_text(i64 utc, char *out, u32 cap) {
    zone_time_t z;
    zone_at(utc, &z);
    clock_text_at(&z, out, cap);
}

static void clock_text(char *out, u32 cap) {
    zone_time_t z;
    if (zone_now(&z)) {
        clock_text_at(&z, out, cap);
        return;
    }

    /* A machine with no usable CMOS clock counts from boot instead, which
       is what this had before there was a clock to read. */
    u32 secs = (u32)(timer_ticks() / timer_hz());
    kformat(out, cap, "up %d:%02d", secs / 60, secs % 60);
}

/* The right hand end of the panel: the clock against the edge, and the
   speaker to the left of it. Worked out in one place so that what is drawn
   and what a click lands on cannot drift apart. */
/* How much of the right hand end the clock takes, which is nothing at all
   when it is switched off: the tray then moves over into the room it was
   using rather than leaving a hole where it used to be. */
static int clock_slot_w(void) {
    if (!theme()->dock_clock) return 0;
    char clock[24];
    clock_text(clock, sizeof(clock));
    return face_width(clock, theme()->look != LOOK_BUILT ? FACE_HEAD
                                                          : FACE_BODY);
}

static int taskbar_volume_x(void) {
    /* Measured in from the dock's own right edge rather than the screen's,
       because the dock no longer reaches it. */
    return dock_x() + dock_w() - 20 - clock_slot_w() - 16 - VOL_W;
}

static bool on_volume_button(int mx, int my) {
    int y = taskbar_y();
    if (my < y + 5 || my >= y + TASKBAR_H - 5) return false;
    int x = taskbar_volume_x();
    return mx >= x && mx < x + VOL_W;
}

/* --- the glyphs in the tray ----------------------------------------------
 *
 * Placed pixel by pixel rather than assembled out of rectangles, which is
 * how the pointer a few hundred lines down has always been drawn and for
 * the same reason. Both of these were built out of shapes and both came
 * out wrong in the same way: the sound leaving a speaker was two straight
 * bars, which beside anything read as tally marks, and the network was a
 * rounded box with a nub above and another below, which at sixteen pixels
 * read as an insect. Arcs computed from a radius were no better -- at this
 * size the rounding decides the shape, and three concentric ones came out
 * as a lattice.
 *
 * Sixteen pixels is not a drawing of a thing. It is an arrangement of two
 * hundred and fifty six cells, and the only reliable way to arrange them
 * is to arrange them.
 *
 * The digit in a cell says which part of the glyph it belongs to, so one
 * bitmap serves the quiet speaker and the loud one, and one serves all
 * five strengths of a signal, instead of five bitmaps that could drift.
 */
#define GLYPH 16

/* Which parts to draw, as bits: part '1' is bit zero. */
static void glyph(int x, int y, const char *bits, const u32 *ink, int parts) {
    for (int j = 0; j < GLYPH; j++)
        for (int i = 0; i < GLYPH; i++) {
            char c = bits[j * GLYPH + i];
            if (c == ' ') continue;
            int k = c - '1';
            if (!((parts >> k) & 1)) continue;
            fb_put((u32)(x + i), (u32)(y + j), ink[k]);
        }
}

/* 1 the cone, 2 the near wave, 3 the far one. */
static const char G_SPEAKER[] =
    "                "
    "                "
    "       1        "
    "      11    3   "
    "     111     3  "
    "    1111 2    3 "
    "11111111  2   3 "
    "11111111  2   3 "
    "11111111  2   3 "
    "11111111  2   3 "
    "    1111 2    3 "
    "     111     3  "
    "      11    3   "
    "       1        "
    "                "
    "                ";

/* The same cone with a cross where the waves were, rather than the waves
   drawn faintly: silence is not a quiet sound. */
static const char G_MUTE[] =
    "                "
    "                "
    "       1        "
    "      11        "
    "     111        "
    "    1111 44  44 "
    "11111111  4444  "
    "11111111   44   "
    "11111111   44   "
    "11111111  4444  "
    "    1111 44  44 "
    "     111        "
    "      11        "
    "       1        "
    "                "
    "                ";

_Static_assert(sizeof(G_SPEAKER) == GLYPH * GLYPH + 1, "the speaker is not 16 by 16");
_Static_assert(sizeof(G_MUTE) == GLYPH * GLYPH + 1, "the mute speaker is not 16 by 16");

static void draw_speaker(int x, int y, u32 fg, int level) {
    const u32 ink[4] = { fg, fg, fg, fg };
    if (level <= 0) { glyph(x, y, G_MUTE, ink, 0x9); return; }
    glyph(x, y, G_SPEAKER, ink, level > 45 ? 0x7 : 0x3);
}

/* Where the slider's track is, which the drawing and the dragging both
   need and neither should work out for itself. */
/* Quick actions use the same rectangles for painting and input. */
typedef struct { int x, y, w, h; } tray_rect;

static bool tray_hit(tray_rect r, int x, int y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void tray_action(tray_rect r, const char *label, bool enabled) {
    const theme_t *t = theme();
    if (t->look != LOOK_BUILT)
        fb_round_rect_aa(r.x, r.y, r.w, r.h, 8, t->accent_soft, enabled ? 170 : 60);
    button_face(r.x, r.y, r.w, r.h, false, enabled && tray_hit(r, last_mx, last_my));
    face_text(r.x + (r.w - face_width(label, FACE_BODY)) / 2,
              r.y + (r.h - face_height(FACE_BODY)) / 2,
              label, enabled ? t->text : t->text_dim, FACE_BODY);
}

static tray_rect volume_panel(void) {
    int px = taskbar_volume_x() + VOL_W / 2 - VOLPOP_W / 2;
    if (px < TASKBAR_GAP) px = TASKBAR_GAP;
    if (px + VOLPOP_W > (int)fb_width() - TASKBAR_GAP)
        px = (int)fb_width() - TASKBAR_GAP - VOLPOP_W;

    return (tray_rect){px, taskbar_y() - VOLPOP_H - 8, VOLPOP_W, VOLPOP_H};
}

static tray_rect volume_action(bool settings) {
    tray_rect p = volume_panel();
    return (tray_rect){p.x + (settings ? 88 : 10), p.y + 10, settings ? 110 : 72, 28};
}

static void volume_track(int *x, int *y, int *w) {
    tray_rect p = volume_panel();
    *x = p.x + 16;
    *y = p.y + p.h - TRACK_ROW / 2 - 3;
    *w = VOLPOP_W - 32 - 40;
}

static void draw_volume_panel(void) {
    if (!volume_open) return;
    const theme_t *t = theme();

    int tx, ty, tw;
    volume_track(&tx, &ty, &tw);
    int px = tx - 16, py = taskbar_y() - VOLPOP_H - 8;

    if (t->look == LOOK_BUILT)
        fb_rect((u32)px, (u32)py, VOLPOP_W, VOLPOP_H, t->surface);
    if (t->look != LOOK_BUILT) {
        if (t->shadows) fb_shadow(px, py, VOLPOP_W, VOLPOP_H, 10, 7);
        draw_panel(px, py, VOLPOP_W, VOLPOP_H, 10, 248, true);
    } else {
        raised(px, py, VOLPOP_W, VOLPOP_H);
    }

    int level = t->volume;
    tray_action(volume_action(false), level ? "Mute" : "Unmute", true);
    tray_action(volume_action(true), "Sound settings", true);
    int on = tw * level / 100;

    if (t->look != LOOK_BUILT) {
        fb_round_rect_aa(tx, ty, tw, 6, 3, t->well, 255);
        if (on > 0) fb_round_rect_aa(tx, ty, on, 6, 3, t->accent, 255);
        /* A disc, and a ring of the surface around it, so the knob stays
           visible wherever along the track it happens to sit. */
        fb_round_rect_aa(tx + on - 8, ty - 5, 16, 16, 8, t->surface, 255);
        fb_round_rect_aa(tx + on - 6, ty - 3, 12, 12, 6, t->accent, 255);
    } else {
        fb_rect((u32)tx, (u32)ty, (u32)tw, 6, t->well);
        if (on > 0) fb_rect((u32)tx, (u32)ty, (u32)on, 6, t->accent);
        sunken(tx, ty, tw, 6);
        button_face(tx + on - 5, ty - 5, 11, 16, false, false);
    }

    char num[8];
    kformat(num, sizeof(num), "%d", level);
    face_text(tx + tw + 14, ty + 3 - face_height(FACE_BODY) / 2,
              num, t->text, FACE_BODY);
}

/* --- the find bar ----------------------------------------------------------
 *
 * Small, in the corner, above the button that opens it. Not in the middle
 * and not the width of the screen: it is a thing you type six letters into
 * and then stop looking at, and the screen behind it is the thing being
 * searched, so covering that screen is the one thing it must not do.
 *
 * The count on the right is the whole of the feedback. "3 of 12" says it
 * found something and where you are in it; "no matches" says it looked and
 * did not. Before anything is typed it says how many windows it can look
 * in, so a screen where nothing has published anything is told apart from
 * a word that is not there -- those are very different answers and one
 * number tells them apart.
 */
/* --- the lock --------------------------------------------------------------
 *
 * alt+L, or Lock the screen in the launcher, puts a screen over everything that takes
 * every key and the pointer until the password is typed and Return pressed.
 * The password is /cfg/lock, "SALT HEX": the hex of SHA-256 over the salt
 * and the password, which Settings' Lock page writes (userland/sha256.h)
 * and this checks with the kernel's own (sha256.c). With no file there is no
 * password, and Return opens it: a screen put away, not shut.
 *
 * Every key goes here while it is up, alt+Escape too, which would otherwise
 * leave the desktop for the kernel's shell and so get round it; serial
 * bytes arrive as keys and are taken the same way. What is typed is drawn
 * as dots and never kept past the Return that checks it. A file that cannot
 * be read as a salt and a hash opens to anything, so a damaged one does not
 * shut its owner out; the console says so. */
#define LOCK_FILE "/cfg/lock"
#define LOCK_BG   0x0E141C

static char lock_typed[64];
static int  lock_n;
static bool lock_wrong;
static bool lock_has_password;

static int lock_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool wm_lock_matches(const char *typed) {
    char buf[200];
    int n = vfs_read(LOCK_FILE, buf, sizeof(buf) - 1);
    if (n <= 0) return true;                    /* no password */
    buf[n] = 0;
    int sp = 0;
    while (buf[sp] && buf[sp] != ' ') sp++;
    int hx = sp + 1, ok = buf[sp] == ' ' && sp > 0 && sp <= 64;
    for (int i = 0; ok && i < 64; i++) ok = lock_hex(buf[hx + i]) >= 0;
    if (!ok) { kprintf("desktop: %s cannot be read, so the lock opens\n", LOCK_FILE); return true; }

    u8 msg[128], d[SHA256_SIZE];
    int m = 0;
    for (int i = 0; i < sp; i++) msg[m++] = (u8)buf[i];
    for (int i = 0; typed[i] && m < (int)sizeof(msg); i++) msg[m++] = (u8)typed[i];
    sha256(msg, (u32)m, d);
    int same = 1;
    for (int i = 0; i < SHA256_SIZE; i++)
        same &= (lock_hex(buf[hx + 2 * i]) << 4 | lock_hex(buf[hx + 2 * i + 1])) == d[i];
    for (int i = 0; i < m; i++) msg[i] = 0;
    return same;
}

bool wm_locked(void) { return locked; }

/* Whether the password has been given since the machine started (at the
   lock or at the console), or there is none to give. Until it has, the
   desktop opens locked and the console asks for it first: a lock that a
   restart got round would keep out only somebody who did not know how to
   restart a machine. */
static bool session_open;

bool wm_password_set(void) { return vfs_stat(LOCK_FILE, 0, 0); }
bool wm_session_open(void) { return session_open || !wm_password_set(); }
void wm_session_begin(void) { session_open = true; }

static void find_close(void);
static void cycle_end(void);

/* When somebody last pressed or moved anything (handle_mouse, wm_key, the
   wheel), or sound was last playing: lock_after counts from here. */
static u64 last_touch;

static void lock_screen(void) {
    if (locked) return;
    locked = true;
    desk_cancel();
    pin_held = -1;
    lock_n = 0;
    lock_typed[0] = 0;
    lock_wrong = false;
    lock_has_password = vfs_stat(LOCK_FILE, 0, 0);
    menu_open = false;
    ctx_open = false;
    volume_open = false;
    net_open = false;
    bt_hide();
    notices_open = false;
    find_close();
    cycle_end();
    kprintf("desktop: locked\n");
    need_frame();
}

static void lock_key(int c) {
    int k = KEY_CODE(c);
    if (k == '\n' || k == '\r') {
        if (wm_lock_matches(lock_typed)) {
            locked = false;
            session_open = true;
            kprintf("desktop: unlocked\n");
        } else {
            lock_wrong = true;
            kprintf("desktop: the password was wrong\n");
        }
        for (int i = 0; i < (int)sizeof(lock_typed); i++) lock_typed[i] = 0;
        lock_n = 0;
    } else if (k == '\b') {
        if (lock_n) lock_typed[--lock_n] = 0;
        lock_wrong = false;
    } else if (k == 27) {
        lock_n = 0;
        lock_typed[0] = 0;
    } else if (k >= ' ' && k < 127 && !(c & (KEY_MOD_ALT | KEY_MOD_CTRL))
               && lock_n < (int)sizeof(lock_typed) - 1) {
        lock_typed[lock_n++] = (char)k;
        lock_typed[lock_n] = 0;
        lock_wrong = false;
    }
    need_frame();
}

/* Over everything, the dock and its panels too: the time, "Locked", a dot
   for each letter typed and a line saying what to do. */
static void draw_lock(void) {
    if (!locked) return;
    u32 W = fb_width(), H = fb_height();
    fb_rect(0, 0, W, H, LOCK_BG);
    char clock[24];
    clock_text(clock, sizeof(clock));
    face_text(((int)W - face_width(clock, FACE_TITLE)) / 2, (int)H / 2 - 96, clock, 0xFFFFFF, FACE_TITLE);
    const char *head = "Locked";
    face_text(((int)W - face_width(head, FACE_HEAD_BOLD)) / 2, (int)H / 2 - 48, head, 0xE6EDF3, FACE_HEAD_BOLD);
    int bw = 280, bh = 36, bx = ((int)W - bw) / 2, by = (int)H / 2;
    fb_round_rect_aa(bx, by, bw, bh, 10, 0x1E2A36, 255);
    for (int i = 0; i < lock_n && i < 18; i++)
        fb_rect((u32)(bx + 18 + i * 14), (u32)(by + bh / 2 - 3), 7, 7, 0xE6EDF3);
    const char *hint = lock_wrong ? "That is not the password."
                     : lock_has_password ? "Type the password and press return."
                     : "No password is set: press return.";
    face_text(((int)W - face_width(hint, FACE_BODY)) / 2, by + bh + 16, hint,
              lock_wrong ? 0xF08A80 : 0xA0AEC0, FACE_BODY);
}

static void draw_find_bar(void) {
    if (!find_open) return;
    const theme_t *t = theme();

    int w = findbar_w();
    int x = (int)fb_width() - TASKBAR_GAP - w;
    if (x < TASKBAR_GAP) x = TASKBAR_GAP;
    int y = taskbar_y() - FINDBAR_H - 8;

    if (t->look != LOOK_BUILT) {
        if (t->shadows) fb_shadow(x, y, w, FINDBAR_H, 10, 7);
        draw_panel(x, y, w, FINDBAR_H, 10, 248, false);
    } else {
        fb_rect((u32)x, (u32)y, (u32)w, FINDBAR_H, t->surface);
        raised(x, y, w, FINDBAR_H);
    }

    int ty = y + (FINDBAR_H - face_height(FACE_BODY)) / 2;
    int tx = x + 14;

    char tail[56];
    if (find_qn == 0)
        kformat(tail, sizeof(tail), "%d to look in", find_windows);
    else if (find_total == 0)
        kformat(tail, sizeof(tail), "not on screen");
    else
        kformat(tail, sizeof(tail), "%d of %d", find_at + 1, find_total);

    int tw = face_width(tail, FACE_BODY);
    face_text(x + w - 14 - tw, ty, tail,
              (find_qn > 0 && find_total == 0) ? t->text_mute : t->text_dim,
              FACE_BODY);

    if (find_qn > 0) {
        face_text(tx, ty, find_q, t->text, FACE_BODY);
        fb_rect((u32)(tx + 2 + face_width(find_q, FACE_BODY)),
                (u32)(y + 9), 1, (u32)(FINDBAR_H - 18), t->accent);
    } else {
        fb_rect((u32)tx, (u32)(y + 9), 1, (u32)(FINDBAR_H - 18), t->accent);
        face_text(tx + 6, ty, "find on screen", t->text_mute, FACE_BODY);
    }
}

/* --- a notice ---------------------------------------------------------------
 *
 * A line in a pill above the middle of the dock for a few seconds, for
 * something the desktop did that shows nothing by itself: Print Screen
 * saving the screen said so on the console, which nobody at a desktop
 * reads. One at a time; a new one takes the last one's place. */
#define NOTICE_H   34
#define NOTICE_MS  4000
static char notice_text[112];
static u64  notice_until;                    /* in ticks; 0 when none is up */

static void notice_box(int *x, int *y, int *w, int *h) {
    *w = face_width(notice_text, FACE_BODY) + 32;
    *h = NOTICE_H;
    *x = ((int)fb_width() - *w) / 2;
    *y = taskbar_y() - NOTICE_H - 12;
}

/* Its place, shadow and all, to draw again. */
static void notice_damage(void) {
    int x, y, w, h;
    notice_box(&x, &y, &w, &h);
    need_frame_in(x - 14, y - 14, w + 28, h + 28);
}

/* The last notices given, with the time each came, for alt+N: a notice is
   up for four seconds, and one that came while nobody was looking was
   otherwise gone. */
#define NOTICES_MAX 12
static struct { char text[112]; char when[12]; } notices[NOTICES_MAX];
static int notices_n;

static void clock_text(char *out, u32 cap);

static void notice_keep(const char *text) {
    if (notices_n == NOTICES_MAX) {
        for (int i = 1; i < NOTICES_MAX; i++) notices[i - 1] = notices[i];
        notices_n--;
    }
    strncpy(notices[notices_n].text, text, sizeof(notices[0].text) - 1);
    notices[notices_n].text[sizeof(notices[0].text) - 1] = 0;
    clock_text(notices[notices_n].when, sizeof(notices[0].when));
    notices_n++;
}

#define NOTICES_W 420
static int notices_h(void) {
    int line = face_height(FACE_BODY) + 8;
    return 44 + (notices_n ? notices_n : 1) * line;
}

static void notices_rect(int *x, int *y) {
    *x = (int)fb_width() - NOTICES_W - 16;
    *y = taskbar_y() - notices_h() - 12;
}

static void draw_notices(void) {
    if (!notices_open) return;
    const theme_t *t = theme();
    int px, py, h = notices_h();
    notices_rect(&px, &py);
    if (t->look != LOOK_BUILT) {
        if (t->shadows) fb_shadow(px, py, NOTICES_W, h, 10, 7);
        draw_panel(px, py, NOTICES_W, h, 10, 248, true);
    } else {
        fb_rect((u32)px, (u32)py, NOTICES_W, (u32)h, t->surface);
        raised(px, py, NOTICES_W, h);
    }
    int line = face_height(FACE_BODY) + 8;
    face_text(px + 14, py + 12, "notices", t->text, FACE_BODY_BOLD);
    int ty = py + 12 + line + 6;
    if (!notices_n) face_text(px + 14, ty, "nothing yet", t->text_dim, FACE_BODY);
    for (int i = notices_n - 1; i >= 0; i--, ty += line) {
        face_text(px + 14, ty, notices[i].when, t->text_dim, FACE_BODY);
        face_text(px + 84, ty, notices[i].text, t->text, FACE_BODY);
    }
}

/* Opened or put away; what it holds is said on the console, newest first,
   as a harness cannot read the panel. */
static void notices_toggle(void) {
    notices_open = !notices_open;
    if (notices_open) {
        kprintf("desktop: notices: %d", notices_n);
        for (int i = notices_n - 1; i >= 0; i--) kprintf("%s%s", i == notices_n - 1 ? ": " : " | ", notices[i].text);
        kprintf("\n");
    } else {
        kprintf("desktop: notices put away\n");
    }
    need_frame();
}

static void notice(const char *text) {
    notice_keep(text);
    if (notices_open) need_frame();
    if (notice_until) notice_damage();
    strncpy(notice_text, text, sizeof(notice_text) - 1);
    notice_text[sizeof(notice_text) - 1] = 0;
    notice_until = timer_ticks() + (u64)NOTICE_MS * timer_hz() / 1000;
    notice_damage();
}

bool wm_notice(const char *text) {
    if (!running) return false;
    kprintf("notice: %s\n", text);
    notice(text);
    return true;
}

/* --- the day's note ------------------------------------------------------
 *
 * The calendar keeps a note a day in /home/calendar, a line each:
 * "2026-11-20<tab>the dentist at ten". It says a day's note only while it is
 * open; the desktop says today's as a notice when it opens and again when the
 * date turns over, looked at with the dock's clock once a second. */
#define DAY_FILE "/home/calendar"
static u32 day_looked;                         /* yyyymmdd last looked at, 0 none */

/* The note in buf for that date, as "today: NOTE", or false. */
static bool day_note_in(const char *buf, int n, u32 y, u32 m, u32 d, char *out, int cap) {
    char key[11];
    key[0] = (char)('0' + y / 1000 % 10); key[1] = (char)('0' + y / 100 % 10);
    key[2] = (char)('0' + y / 10 % 10);   key[3] = (char)('0' + y % 10);
    key[4] = '-';
    key[5] = (char)('0' + m / 10); key[6] = (char)('0' + m % 10);
    key[7] = '-';
    key[8] = (char)('0' + d / 10); key[9] = (char)('0' + d % 10);
    key[10] = '\t';
    for (int i = 0; i < n; ) {
        int e = i;
        while (e < n && buf[e] != '\n') e++;
        if (e - i > 11 && !memcmp(buf + i, key, 11)) {
            int k = 0;
            for (const char *p = "today: "; *p && k < cap - 1; p++) out[k++] = *p;
            for (int j = i + 11; j < e && buf[j] != '\r' && k < cap - 1; j++) out[k++] = buf[j];
            out[k] = 0;
            return true;
        }
        i = e + 1;
    }
    return false;
}

static void day_note(void) {
    zone_time_t z;
    if (!zone_now(&z)) return;
    u32 today = z.local.year * 10000 + z.local.month * 100u + z.local.day;
    if (today == day_looked) return;
    day_looked = today;
    static char buf[32768];
    int n = vfs_read(DAY_FILE, buf, sizeof(buf) - 1);
    if (n <= 0) return;
    char text[112];
    if (day_note_in(buf, n, z.local.year, z.local.month, z.local.day, text, sizeof(text))) wm_notice(text);
}

/* --- alarms -------------------------------------------------------------
 *
 * /home/alarms, a line each, "07:30 wake up" (the terminal's `alarm` writes
 * it). At that minute of local time the desktop says "alarm: wake up" as a
 * notice and rings a note, whatever is open or not. Looked at with the dock's
 * clock, once a second, and the file read once a minute at most. */
#define ALARM_FILE "/home/alarms"
static u64 alarm_minute;                     /* yyyymmddhhmm last looked at */

/* The text of the line in buf for hour:minute, as "alarm: TEXT", or false. */
static bool alarm_in(const char *buf, int n, int hour, int minute, int *at, char *out, int cap) {
    for (int i = *at; i < n; ) {
        int e = i;
        while (e < n && buf[e] != '\n') e++;
        const char *l = buf + i;
        bool timed = e - i >= 5 && l[0] >= '0' && l[0] <= '2' && l[1] >= '0' && l[1] <= '9' && l[2] == ':'
                     && l[3] >= '0' && l[3] <= '5' && l[4] >= '0' && l[4] <= '9';
        int next = e + 1;
        if (timed && (l[0] - '0') * 10 + (l[1] - '0') == hour && (l[3] - '0') * 10 + (l[4] - '0') == minute) {
            int k = 0;
            for (const char *p = "alarm: "; *p && k < cap - 1; p++) out[k++] = *p;
            int j = i + 5;
            while (j < e && buf[j] == ' ') j++;
            if (j >= e || buf[j] == '\r') for (const char *p = "it is time"; *p && k < cap - 1; p++) out[k++] = *p;
            for (; j < e && buf[j] != '\r' && k < cap - 1; j++) out[k++] = buf[j];
            out[k] = 0;
            *at = next;
            return true;
        }
        i = next;
    }
    return false;
}

/* --- the calendar's times ------------------------------------------------
 *
 * A part of a day's note that begins with a time ("14:30 the dentist", or
 * "lunch with Sam; 09:00 standup; 14:30 the dentist", parts parted by ';')
 * is said as a notice at that minute of that day, "calendar: 14:30 the
 * dentist", and rung, as an alarm is. A time inside a part ("call at 14:30")
 * is words, not an appointment. */
static bool calendar_due(const char *buf, int n, u32 y, u32 m, u32 d, int hour, int minute, int *at,
                         char *out, int cap) {
    char note[160];
    if (!day_note_in(buf, n, y, m, d, note, sizeof(note))) return false;
    const char *s = note + 7;                      /* past "today: " */
    int len = (int)strlen(s);
    for (int i = *at; i < len; ) {
        while (i < len && (s[i] == ' ' || s[i] == ';')) i++;
        int e = i;
        while (e < len && s[e] != ';') e++;
        const char *l = s + i;
        bool timed = e - i >= 5 && l[0] >= '0' && l[0] <= '2' && l[1] >= '0' && l[1] <= '9' && l[2] == ':'
                     && l[3] >= '0' && l[3] <= '5' && l[4] >= '0' && l[4] <= '9';
        if (timed && (l[0] - '0') * 10 + (l[1] - '0') == hour && (l[3] - '0') * 10 + (l[4] - '0') == minute) {
            int k = 0, last = e;
            while (last > i && s[last - 1] == ' ') last--;
            for (const char *p = "calendar: "; *p && k < cap - 1; p++) out[k++] = *p;
            for (int j = i; j < last && k < cap - 1; j++) out[k++] = s[j];
            out[k] = 0;
            *at = e;
            return true;
        }
        i = e + 1;
    }
    return false;
}

static void alarms_look(void) {
    zone_time_t z;
    if (!zone_now(&z)) return;
    u64 now = (u64)z.local.year * 100000000ull + (u64)z.local.month * 1000000ull + (u64)z.local.day * 10000ull
              + (u64)z.local.hour * 100ull + z.local.minute;
    if (now == alarm_minute) return;
    alarm_minute = now;
    static char buf[4096];
    char text[112];
    int at = 0, rang = 0;
    int n = vfs_read(ALARM_FILE, buf, sizeof(buf) - 1);
    while (n > 0 && alarm_in(buf, n, z.local.hour, z.local.minute, &at, text, sizeof(text))) {
        wm_notice(text);
        rang = 1;
    }
    /* The calendar's, looked at whether or not there are alarms. */
    static char cal[32768];
    int cn = vfs_read(DAY_FILE, cal, sizeof(cal) - 1);
    at = 0;
    while (cn > 0 && calendar_due(cal, cn, z.local.year, z.local.month, z.local.day, z.local.hour, z.local.minute,
                                  &at, text, sizeof(text))) {
        wm_notice(text);
        rang = 1;
    }
    if (rang) sound_tone(880, 600);
}

bool wm_test_calendar_due(const char *buf, u32 y, u32 m, u32 d, int hour, int minute, char *out, int cap) {
    int at = 0;
    return calendar_due(buf, (int)strlen(buf), y, m, d, hour, minute, &at, out, cap);
}

bool wm_test_alarm(const char *buf, int hour, int minute, char *out, int cap) {
    int at = 0;
    return alarm_in(buf, (int)strlen(buf), hour, minute, &at, out, cap);
}

bool wm_test_day_note(const char *buf, u32 y, u32 m, u32 d, char *out, int cap) {
    return day_note_in(buf, (int)strlen(buf), y, m, d, out, cap);
}

static void draw_notice(void) {
    if (!notice_until) return;
    const theme_t *t = theme();
    int x, y, w, h;
    notice_box(&x, &y, &w, &h);
    if (t->look != LOOK_BUILT) {
        if (t->shadows) fb_shadow(x, y, w, h, h / 2, 7);
        draw_panel(x, y, w, h, h / 2, 248, false);
    } else {
        fb_rect((u32)x, (u32)y, (u32)w, (u32)h, t->surface);
        raised(x, y, w, h);
    }
    face_text(x + 16, y + (h - face_height(FACE_BODY)) / 2, notice_text, t->text, FACE_BODY);
}

/* --- the network, left of the speaker -------------------------------------
 *
 * The icon says three things apart: no link, a link with no address, and a
 * link that can reach somewhere. The middle one is the state people actually
 * get stuck in and the one an icon with two states cannot show, which is why
 * a cable plugged into a router with no DHCP on it looks, on most machines,
 * exactly like no cable at all.
 */
static int taskbar_net_x(void) {
    return taskbar_volume_x() - NET_W - 6;
}

static bool on_net_button(int mx, int my) {
    int y = taskbar_y();
    if (my < y + 5 || my >= y + TASKBAR_H - 5) return false;
    int x = taskbar_net_x();
    return mx >= x && mx < x + NET_W;
}

static bool on_bt_button(int x,int y) {
    return tray_hit((tray_rect){taskbar_bt_x(),taskbar_y()+5,26,TASKBAR_H-10},x,y);
}
static void bt_icon(int x,int y,u32 fg) {
    fb_rect(x+7,y,2,16,fg);
    for (int i=0;i<5;i++) {
        fb_rect(x+7+i,y+i,2,1,fg);
        fb_rect(x+7+i,y+15-i,2,1,fg);
    }
    for (int i=0;i<9;i++) {
        fb_rect(x+3+i,y+4+i,2,1,fg);
        fb_rect(x+3+i,y+11-i,2,1,fg);
    }
}
static tray_rect bt_panel(void) {
    int x=taskbar_bt_x()-158;
    if (x+346>(int)fb_width()) x=(int)fb_width()-346;
    if (x<6) x=6;
    return (tray_rect){x,taskbar_y()-222,336,214};
}
static tray_rect bt_button(int id) {
    tray_rect p=bt_panel();
    if (id==4) return (tray_rect){p.x+222,p.y+10,102,28};
    if (id>=2) return (tray_rect){p.x+220+52*(id-2),p.y+79,46,28};
    return (tray_rect){p.x+12+160*id,p.y+171,152,31};
}
static void bt_line(tray_rect p,int y,const char *msg,int max,u32 col) {
    char copy[80]={0};
    strncpy(copy,msg,sizeof copy-1);
    int n=strlen(copy);
    while (n && face_width(copy,FACE_BODY)>max) copy[--n]=0;
    face_text(p.x+14,p.y+y,copy,col,FACE_BODY);
}
static void draw_bt_panel(void) {
    if (!bt_open) return;
    const theme_t *t=theme();
    tray_rect p=bt_panel();
    if (t->look!=LOOK_BUILT) {
        if (t->shadows) fb_shadow(p.x,p.y,p.w,p.h,10,7);
        draw_panel(p.x,p.y,p.w,p.h,10,248,true);
    } else {
        fb_rect(p.x,p.y,p.w,p.h,t->surface);
        raised(p.x,p.y,p.w,p.h);
    }
    bt_icon(p.x+14,p.y+16,t->accent);
    face_text(p.x+40,p.y+11,"Bluetooth",t->text,FACE_HEAD);
    bt_view *v=&bt_seen;
    if (!bt_snapshot(v,bt_index)) {
        memset(v,0,sizeof *v);
        bt_line(p,51,"Checking Bluetooth...",304,t->text_dim);
        return;
    }
    bt_index=v->index;
    bt_line(p,46,v->status,308,t->text);
    if (v->count) {
        char label[80];
        kformat(label,sizeof label,"%u/%u   %s",v->index+1,v->count,v->name[0] ? v->name : "Unnamed device");
        bt_line(p,83,label,v->ready ? 200 : 308,t->text);
        const u8 *a=v->address;
        kformat(label,sizeof label,"%02x:%02x:%02x:%02x:%02x:%02x",a[5],a[4],a[3],a[2],a[1],a[0]);
        bt_line(p,108,label,306,t->text_dim);
        if (v->ready && v->count>1) {
            tray_action(bt_button(2),"<",true);
            tray_action(bt_button(3),">",true);
        }
        if (v->passkey || v->check) {
            kformat(label,sizeof label,v->passkey ? "Type %06u and press Enter" :
                    v->audio_only ? "No code. Only trust known audio." :
                    "Check both screens for %06u",v->number);
            bt_line(p,136,label,308,t->text);
        }
    } else {
        bt_line(p,82,v->present ? "Put your device in pairing mode." :
                "Connect a supported USB adapter.",308,t->text);
        bt_line(p,108,"Classic keyboards and headphones",308,t->text_dim);
    }
    if (v->check) {
        tray_action(bt_button(0),"Cancel",true);
        tray_action(bt_button(1),v->audio_only ? "Trust audio" : "Codes match",true);
    } else if (v->ready && v->count) {
        tray_action(bt_button(0),"Pair keyboard",true);
        tray_action(bt_button(1),"Pair audio",true);
        tray_action(bt_button(4),"Rescan",v->scan);
    } else {
        tray_action(bt_button(0),v->connected ? "Disconnect" : "Scan",v->scan || v->connected);
        tray_action(bt_button(1),"Devices",true);
    }
}

/* Wireless status glyph. */
static const char G_SIGNAL[] =
    "                "
    "                "
    "   4444444444   "
    " 44          44 "
    "                "
    "     333333     "
    "   33      33   "
    "                "
    "      2222      "
    "    22    22    "
    "                "
    "       11       "
    "      1111      "
    "      1111      "
    "       11       "
    "                ";

/* A plug on the end of a lead, for a wired connection, because arcs would
   be a lie about something that has no signal strength. */
static const char G_PLUG[] =
    "                "
    "                "
    "       11       "
    "       11       "
    "  111111111111  "
    "  1          1  "
    "  1          1  "
    "  1          1  "
    "  1          1  "
    "  111111111111  "
    "    11 11 11    "
    "    11 11 11    "
    "    11 11 11    "
    "                "
    "                "
    "                ";

_Static_assert(sizeof(G_SIGNAL) == GLYPH * GLYPH + 1, "the signal is not 16 by 16");
_Static_assert(sizeof(G_PLUG) == GLYPH * GLYPH + 1, "the plug is not 16 by 16");

/* An attached radio reports its own units, so show connection state
   without presenting a made-up signal strength. */
static void draw_signal(int x, int y, u32 fg, bool joined) {
    const u32 ink[4] = { fg, fg, fg, fg };
    glyph(x, y, G_SIGNAL, ink, 0xF);
    if (!joined)
        for (int i = 0; i < 14; i++) fb_rect(x + 14 - i, y + 1 + i, 2, 1, fg);
}

static void draw_wired(int x, int y, u32 fg) {
    const u32 ink[4] = { fg, fg, fg, fg };
    glyph(x, y, G_PLUG, ink, 0x1);
}

static void net_panel_rect(int *px, int *py) {
    int x = taskbar_net_x() + NET_W / 2 - NETPOP_W / 2;
    if (x < TASKBAR_GAP) x = TASKBAR_GAP;
    if (x + NETPOP_W > (int)fb_width() - TASKBAR_GAP)
        x = (int)fb_width() - TASKBAR_GAP - NETPOP_W;
    *px = x;
    *py = taskbar_y() - NETPOP_H - 8;
}

enum net_action { NET_RENEW, NET_SETTINGS, NET_WIRELESS };

static tray_rect net_action_rect(enum net_action action) {
    int x, y;
    net_panel_rect(&x, &y);
    x += 14;
    y += NETPOP_H - 40;
    int width = NETPOP_W - 28;
    if (action == NET_RENEW) return (tray_rect){x, y, width, 26};
    int half = (width - 8) / 2;
    return (tray_rect){x + (action == NET_WIRELESS ? half + 8 : 0), y - 36, half, 28};
}

static void draw_net_panel(void) {
    if (!net_open) return;
    const theme_t *t = theme();

    int px, py;
    net_panel_rect(&px, &py);

    if (t->look == LOOK_BUILT)
        fb_rect((u32)px, (u32)py, NETPOP_W, NETPOP_H, t->surface);
    if (t->look != LOOK_BUILT) {
        if (t->shadows) fb_shadow(px, py, NETPOP_W, NETPOP_H, 10, 7);
        draw_panel(px, py, NETPOP_W, NETPOP_H, 10, 248, true);
    } else {
        raised(px, py, NETPOP_W, NETPOP_H);
    }

    int line = face_height(FACE_BODY) + 6;
    int ty = py + 12;
    int tx = px + 14;

    /* net_up means the card is up, which is not the same as being able to
       reach anything: that needs an address, and the whole point of this
       panel is telling those two apart. */
    bool card = netdev_name()[0] != 0 && netdev_up();
    bool radio = wlan_is_network();
    bool joined = radio && wlan_state() == WLAN_CONNECTED;
    bool addressed = net_ip() != 0 && (!radio || joined);
    char buf[64];

    if (radio) {
        face_text(tx, ty, joined ? "Wi-Fi connected" : "Wi-Fi disconnected", t->text, FACE_BODY);
    } else if (card) {
        kformat(buf, sizeof(buf), "%s", netdev_name());
        face_text(tx, ty, buf, t->text, FACE_BODY);
    } else {
        /* "No card" and "a card with no driver for it" look the same from
           here and are not the same problem, so say which it is. */
        u16 uv = 0, ud = 0;
        if (netdev_undriven(&uv, &ud)) {
            kformat(buf, sizeof(buf), "%04x:%04x, no driver", uv, ud);
            face_text(tx, ty, buf, t->text_dim, FACE_BODY);
        } else {
            face_text(tx, ty, "No wired adapter", t->text_dim, FACE_BODY);
        }
    }
    ty += line;

    /* And whether it has got anywhere. An address is the thing that decides
       whether anything works, so it is the line in the ordinary colour. */
    if (addressed) {
        char ip[20];
        net_format_ip(net_ip(), ip);
        kformat(buf, sizeof(buf), "address %s", ip);
        face_text(tx, ty, buf, t->text, FACE_BODY);
        ty += line;

        net_format_ip(net_gateway(), ip);
        kformat(buf, sizeof(buf), "router  %s", ip);
        face_text(tx, ty, buf, t->text_dim, FACE_BODY);
    } else {
        face_text(tx, ty, net_dhcp_busy() ? "asking for an address"
                                       : "no address", t->text_dim, FACE_BODY);
        ty += line;
        face_text(tx, ty, "Check the connection or choose Wi-Fi.",
                  t->text_dim, FACE_SMALL);
    }
    ty += line + 4;

    /* And the wireless situation, which on most machines is the reason
       somebody opened this panel. */
    if (radio) {
        kformat(buf, sizeof(buf), "%s", joined ? wlan_ssid() :
                wlan_state() == WLAN_SCANNING ? "Scanning..." :
                wlan_state() == WLAN_FAILED ? "Could not join network" :
                wlan_state() == WLAN_IDLE ? "Choose a network in Wi-Fi" : "Connecting...");
        int len = (int)strlen(buf);
        while (len && face_width(buf, FACE_SMALL) > NETPOP_W - 28) buf[--len] = 0;
        face_text(tx, ty, buf, t->text_dim, FACE_SMALL);
    } else {
        face_text(tx, ty, wifi_describe(), t->text_dim, FACE_SMALL);
        if (wifi_state() != WIFI_NONE) {
            kformat(buf, sizeof(buf), "%s %04x:%04x", wifi_maker(),
                    wifi_vendor(), wifi_device());
            face_text(tx, ty + face_height(FACE_SMALL) + 4, buf, t->text_dim, FACE_SMALL);
        }
    }

    bool renew = card && (!radio || joined);
    tray_action(net_action_rect(NET_SETTINGS), "Network", true);
    tray_action(net_action_rect(NET_WIRELESS), "Wi-Fi", true);
    tray_action(net_action_rect(NET_RENEW), net_dhcp_busy() ? "Requesting address..."
                : renew ? "Request IP address" : "No active connection",
                renew && !net_dhcp_busy());
}

/* Asking takes seconds and happens in a task of its own, because the
   compositor stopping for the length of a DHCP exchange is the desktop
   freezing every time somebody plugs a cable in. The task and the flag that
   says one is running belong to net.c, because the machine also asks once by
   itself at startup and the two must not overlap. */
static void start_dhcp(void) {
    net_dhcp_start();
    need_frame();
}

/* A note, so that how loud it is can be heard rather than only read.
 *
 * The level is applied to everything on its way into the sound buffer, so a
 * note at a fixed pitch played straight after the change is the change: it
 * comes out exactly as loud as the setting now is. At zero it is silence,
 * which is what mute sounds like and is the right answer rather than a
 * missing one.
 *
 * Rate limited, because a hand dragging a slider changes the level once for
 * every pixel it travels and sixty notes a second is not feedback, it is a
 * buzz. An eighth of a second apart is about as fast as a run of notes can
 * be heard as separate. */
static void volume_blip(void) {
    static u64 last;
    if (!sound_present()) return;

    u64 now = timer_ticks();
    if (last && now - last < timer_hz() / 8) return;
    last = now;

    /* Short, and it does not block: sound_tone writes into a buffer that is
       a third of a second long and only waits when there is no room in it. */
    sound_tone(880, 70);
}

static void volume_mute(void) {
    if (theme()->volume) {
        volume_before_mute = theme()->volume;
        theme_set_volume(0);
    } else {
        theme_set_volume(volume_before_mute);
    }
    need_frame();
}

static void volume_adjust(int steps) {
    theme_set_volume(theme()->volume + steps * 5);
    volume_blip();
    need_frame();
}

/* Whether the level has moved since the last time it was written down. */
static bool volume_unsaved;

static void volume_from_pointer(int mx) {
    int tx, ty, tw;
    volume_track(&tx, &ty, &tw);
    if (tw <= 0) return;

    int v = (mx - tx) * 100 / tw;
    if (v < 0) v = 0;
    if (v > 100) v = 100;

    /* Not written to the disk here. A drag is two hundred of these and the
       file is on a real disk; it goes down once, when the button comes up. */
    if (theme_set_volume_live(v)) {
        volume_unsaved = true;
        volume_blip();
    }
    need_frame();
}

static void draw_taskbar(void) {
    const theme_t *t = theme();
    int y = taskbar_y();
    int W = (int)fb_width();

    /* Everything below its shadow, which rises eight rows above it: a frame
       drawing only a window's contents higher up leaves all of this alone
       rather than walking every chip, button and clock to clip them away. */
    if (fb_clip_misses(0, y - 12, W, (int)fb_height() - (y - 12))) return;

    if (t->look != LOOK_BUILT) {
        int dx = dock_x(), dw = dock_w();

        /* A shadow first, so the bar sits above the wallpaper rather than
           being a hole cut in it. */
        if (t->shadows) fb_shadow(dx, y, dw, TASKBAR_H, DOCK_R, 10);

        if (t->look == LOOK_GLASS) {
            fb_glass(dx, y, dw, TASKBAR_H, DOCK_R, t->glass, 145, 0);
        } else {
            fb_round_rect_aa(dx, y, dw, TASKBAR_H, DOCK_R, t->glass, 208);
            fb_round_rect_aa(dx, y, dw, TASKBAR_H, DOCK_R, t->stroke, 70);
            fb_round_rect_aa(dx+1, y+1, dw-2, TASKBAR_H-2, DOCK_R-1, t->glass, 232);
            fb_sheen(dx, y, dw, TASKBAR_H, DOCK_R, 44);
        }
    } else {
        fb_rect(0, (u32)y, (u32)W, TASKBAR_H, t->surface);
        fb_bevel_thin(0, y, W, TASKBAR_H + 2, t->edge_hi, t->edge_hi);
        fb_rect(0, (u32)y, (u32)W, 1, t->edge_hi);
    }

    /* --- the launcher ----------------------------------------------------- */
    /* The same arithmetic the hit test uses, rather than a number that
       happens to look right: a badge drawn somewhere its own click handler
       does not expect is a button that works everywhere except where it
       is. */
    int inset = TASKBAR_H >= 34 ? 7 : (TASKBAR_H-20)/2;
    int bx = dock_x() + 16, bh = TASKBAR_H - 2*inset, by = y + inset;
    if (t->dock_brand) {
        bool badge_hot = menu_open || (last_my >= by && last_my < by + bh
                                       && last_mx >= bx
                                       && last_mx < bx + TASKBAR_BADGE_W);
        if (t->look == LOOK_GLASS) {
            fb_round_rect_aa(bx, by, TASKBAR_BADGE_W, bh, bh/2,
                             badge_hot ? t->accent : t->surface, badge_hot ? 235 : 152);
            u32 ink = badge_hot ? 0xffffff : t->text;
            int gy = by + bh/2 - 6;
            for (int i = 0; i < 4; i++)
                fb_round_rect_aa(bx+11+(i%2)*7, gy+(i/2)*7, 5, 5, 2, ink, 230);
            face_text(bx+30, by+(bh-face_height(FACE_BODY_BOLD))/2,
                      "zelr", ink, FACE_BODY_BOLD);
        } else {
            button_face(bx, by, TASKBAR_BADGE_W, bh, menu_open, badge_hot);
            face_text(bx+12+menu_open, by+(bh-face_height(FACE_HEAD_BOLD))/2+menu_open,
                      "zelr", t->accent, FACE_HEAD_BOLD);
        }
    }

    /* Pinned apps and one button for each remaining window. */
    dock_row row;
    current_dock(&row);
    int front = focus_index();
    for (int i = row.first; i < row.end; i++) {
        dock_slot slot = row.slots[i];
        int x = slot.x, tw = slot.w;
        bool focused = slot.win >= 0 && slot.win == front;
        bool over = last_mx >= x && last_mx < x + tw
                 && last_my >= by && last_my < by + bh;

        if (slot.pin >= 0) {
            int cx = x+tw/2;
            fb_round_rect_aa(x, by, tw, bh, 10, t->surface, over ? 245 : 165);
            if ((pin_held >= 0 && (over || pin_held == slot.pin)) || (desk_moving && over))
                fb_round_frame(x, by, tw, bh, 9, t->accent);
            dock_symbol(pins[slot.pin], "", cx, by+bh/2, t->accent);
            if (slot.win >= 0) fb_round_rect_aa(cx-6, by+bh-3, 12, 3, 1,
                                               focused ? t->accent : t->text_dim, 255);
            continue;
        }
        window_t *w = stack[slot.win];
        if (t->look != LOOK_BUILT) {
            /* A pill, filled in the accent for whichever window is in
               front and in nothing at all for the rest until the pointer
               arrives. The bar is quiet when nothing is happening on it,
               which is the whole difference between a dock and a toolbar. */
            if (focused)
                fb_round_rect_aa(x, by, tw, bh, bh / 2,
                                 t->look == LOOK_GLASS ? t->surface : t->accent,
                                 t->look == LOOK_GLASS ? 168 : 46);
            else if (over)
                fb_round_rect_aa(x, by, tw, bh, bh / 2, t->text, 22);

            /* And a short line under the one in front, which is how a dock
               says "this one" without a border. */
            if (focused)
                fb_round_rect_aa(x + tw / 2 - 7, by + bh - 3, 14, 3, 1,
                                 t->accent, 235);
        } else button_face(x, by, tw, bh, focused, over);
        dock_title(w, x, by, tw, bh, w->minimized ? t->text_dim : t->text);
    }
    if (row.more >= 0) {
        fb_round_rect_aa(row.more, by, 26, bh, 9, t->surface, 192);
        for (int k = 0; k < 3; k++)
            fb_round_rect_aa(row.more+5+k*6, by+bh/2-2, 4, 4, 2, t->text, 255);
    }

    /* --- the tray ----------------------------------------------------------
     *
     * Sunk, so the things in it read as indicators rather than as more
     * buttons: a clock is not something to press and should not look like
     * it. */
    /* --- find, beside the other tray icons ---------------------------------
     *
     * A ring and a handle, which is a magnifier at any size that has room
     * for both. The same glyph the bar down the middle carried, at the size
     * everything else in the tray is, which is the size it should always
     * have been. */
    if (t->dock_search) {
        int fx = taskbar_find_x();
        int fy = y;
        bool fhot = last_my >= fy + 5 && last_my < fy + TASKBAR_H - 5
                 && last_mx >= fx && last_mx < fx + FIND_W;
        if (fhot || find_open)
            fb_round_rect_aa(fx, fy + 6, FIND_W, TASKBAR_H - 12, 7,
                             find_open ? t->accent : t->text,
                             find_open ? 120 : 22);

        u32 ink = (t->look == LOOK_GLASS || fhot || find_open) ? t->text : t->text_dim;
        int gx = fx + FIND_W / 2 - 1, gy = fy + TASKBAR_H / 2 - 1;
        static const int RING[5][2] = { {5,0}, {4,2}, {4,3}, {3,4}, {0,5} };
        for (int k = 0; k < 5; k++) {
            int ra = RING[k][0], rb = RING[k][1];
            fb_put((u32)(gx + ra), (u32)(gy + rb), ink);
            fb_put((u32)(gx - ra), (u32)(gy + rb), ink);
            fb_put((u32)(gx + ra), (u32)(gy - rb), ink);
            fb_put((u32)(gx - ra), (u32)(gy - rb), ink);
            fb_put((u32)(gx + rb), (u32)(gy + ra), ink);
            fb_put((u32)(gx - rb), (u32)(gy + ra), ink);
            fb_put((u32)(gx + rb), (u32)(gy - ra), ink);
            fb_put((u32)(gx - rb), (u32)(gy - ra), ink);
        }
        for (int k = 0; k < 4; k++) {
            fb_put((u32)(gx + 4 + k), (u32)(gy + 4 + k), ink);
            fb_put((u32)(gx + 5 + k), (u32)(gy + 4 + k), ink);
        }
    }

    int tray_x = taskbar_bt_x() - 6;
    int tray_w = W - tray_x - 2;
    if (t->look == LOOK_BUILT) {
        fb_rect((u32)tray_x, (u32)by, (u32)tray_w, (u32)bh, t->surface);
        sunken(tray_x, by, tray_w, bh);
    }

    char clock[24];
    clock_text(clock, sizeof(clock));
    if (!t->dock_clock) {
        /* Nothing, and nothing in its place. */
    } else if (t->look != LOOK_BUILT) {
        /* Set larger than everything else on the bar, because it is the one
           thing on it that gets read rather than clicked. */
        face_text(dock_x() + dock_w() - 20 - face_width(clock, FACE_HEAD),
                  y + (TASKBAR_H - face_height(FACE_HEAD)) / 2, clock,
                  t->text, FACE_HEAD);
    } else {
        face_text(W - 8 - face_width(clock, FACE_BODY),
                  y + (TASKBAR_H - face_height(FACE_BODY)) / 2, clock, t->text,
                  FACE_BODY);
    }

    /* Both glyphs are sixteen pixels square and both are centred in the
       bar, rather than each carrying an offset that happened to look right
       at whatever height the bar was when it was written. */
    int gy = y + (TASKBAR_H - 16) / 2;

    {
        int vx = taskbar_volume_x();
        bool vhot = volume_open || on_volume_button(last_mx, last_my);
        if (vhot) {
            if (t->look != LOOK_BUILT)
                fb_round_rect_aa(vx - 3, by, VOL_W + 6, bh, bh / 2,
                                 t->text, volume_open ? 34 : 22);
            else
                fb_rect((u32)(vx - 1), (u32)(by + 2), VOL_W + 2,
                        (u32)(bh - 4), gfx_mix(t->surface, t->edge_hi, 70));
        }
        draw_speaker(vx + (VOL_W - 16) / 2, gy,
                     t->volume ? t->text : t->text_dim, t->volume);
    }

    {
        int bx=taskbar_bt_x();
        if (bt_open || on_bt_button(last_mx,last_my))
            fb_round_rect_aa(bx-3,by,32,bh,bh/2,t->text,bt_open ? 34 : 22);
        bt_icon(bx+5,gy,bt_open ? t->accent : t->text);
    }
    {
        int nx = taskbar_net_x();
        bool nhot = net_open || on_net_button(last_mx, last_my);
        if (nhot) {
            if (t->look != LOOK_BUILT)
                fb_round_rect_aa(nx - 3, by, NET_W + 6, bh, bh / 2,
                                 t->text, net_open ? 34 : 22);
            else
                fb_rect((u32)(nx - 1), (u32)(by + 2), NET_W + 2,
                        (u32)(bh - 4), gfx_mix(t->surface, t->edge_hi, 70));
        }

        /* Three states, not two. A link with no address is the one people
           get stuck in, and an icon that cannot show it sends them looking
           at the cable. */
        bool link = netdev_up();
        bool reachable = net_ip() != 0;
        bool wifi = wlan_is_network();
        if (link && !wifi) {
            draw_wired(nx + (NET_W - 16) / 2, gy, reachable ? t->text : t->text_dim);
        } else {
            bool joined = wifi && wlan_state() == WLAN_CONNECTED;
            draw_signal(nx + (NET_W - 16) / 2, gy,
                        joined && reachable ? t->text : t->text_dim, joined);
        }
    }

}

static const u8 CURSOR[19][12] = {
    {1,0,0,0,0,0,0,0,0,0,0,0}, {1,1,0,0,0,0,0,0,0,0,0,0},
    {1,2,1,0,0,0,0,0,0,0,0,0}, {1,2,2,1,0,0,0,0,0,0,0,0},
    {1,2,2,2,1,0,0,0,0,0,0,0}, {1,2,2,2,2,1,0,0,0,0,0,0},
    {1,2,2,2,2,2,1,0,0,0,0,0}, {1,2,2,2,2,2,2,1,0,0,0,0},
    {1,2,2,2,2,2,2,2,1,0,0,0}, {1,2,2,2,2,2,2,2,2,1,0,0},
    {1,2,2,2,2,2,2,2,2,2,1,0}, {1,2,2,2,2,2,2,1,1,1,1,1},
    {1,2,2,2,1,2,2,1,0,0,0,0}, {1,2,2,1,1,2,2,1,0,0,0,0},
    {1,2,1,0,0,1,2,2,1,0,0,0}, {1,1,0,0,0,1,2,2,1,0,0,0},
    {1,0,0,0,0,0,1,2,2,1,0,0}, {0,0,0,0,0,0,1,2,2,1,0,0},
    {0,0,0,0,0,0,0,1,1,0,0,0},
};

static void draw_cursor(int mx, int my) {
    for (int y = 0; y < 19; y++)
        for (int x = 0; x < 12; x++) {
            u8 v = CURSOR[y][x];
            if (!v) continue;
            fb_put((u32)(mx + x), (u32)(my + y),
                   v == 1 ? RGB(0x08, 0x0C, 0x10) : RGB(0xF4, 0xF7, 0xF9));
        }
}

/* What the pointer covers, kept each time a frame is drawn, so that a move
   that changes nothing else can put it back and draw the pointer again
   somewhere else instead of drawing the whole desktop (move_pointer_only). */
#define CUR_W 12
#define CUR_H 19
static u32  under[CUR_H][CUR_W];
static int  under_x, under_y;
static bool under_kept;
static u32  pointer_only_moves;           /* for /sys/screen */
static u32  hover_frames;                 /* and moves drawn as their hover zones */

u32 wm_pointer_only_moves(void) { return pointer_only_moves; }
u32 wm_hover_frames(void) { return hover_frames; }

static void keep_under(int mx, int my) {
    for (int y = 0; y < CUR_H; y++)
        for (int x = 0; x < CUR_W; x++)
            under[y][x] = fb_get((u32)(mx + x), (u32)(my + y));
    under_x = mx;
    under_y = my;
    under_kept = true;
}

static void put_back_under(void) {
    for (int y = 0; y < CUR_H; y++)
        for (int x = 0; x < CUR_W; x++)
            fb_put((u32)(under_x + x), (u32)(under_y + y), under[y][x]);
}

/* What drawing the frames has cost, for /sys/screen: the drawing only, from
   the wallpaper to the pointer, not the sending, which fb.c reckons itself.
   A measurement that makes the next optimisation arguable rather than
   hoped for. */
static u64 draw_cycles;
static u32 draws;

u32 wm_draws(void) { return draws; }
u32 wm_draw_mcycles(void) { return (u32)(draw_cycles / 1000000); }

/* The topmost window whose contents hold the whole of the clip, or -1.
 *
 * A surface is copied, not blended, so where it is nothing under it shows:
 * a frame drawing only the line a terminal's cursor is on started from the
 * wallpaper and the terminal's own frame, every pixel of which that line
 * then covered. The wallpaper, everything under the window and its frame
 * are left out, and the frame starts from the window. The whole screen
 * never fits inside one, so a whole frame is drawn as ever. */
static int contents_holding_clip(void) {
    int x0, y0, x1, y1;
    fb_clip_get(&x0, &y0, &x1, &y1);
    if (x1 <= x0 || y1 <= y0) return -1;
    for (int i = nwin - 1; i >= 0; i--) {
        window_t *w = stack[i];
        if (w->minimized) continue;
        int cx = w->x + WM_BORDER, cy = w->y + WM_TOP;
        if (x0 >= cx && y0 >= cy && x1 <= cx + w->cw && y1 <= cy + w->ch) return i;
    }
    return -1;
}

/* Blur reads neighbouring pixels. Redraw a whole intersecting pane,
   including panes underneath it, so clipped frames sample the same
   backdrop as full frames. Ordinary client updates stay local. */
static bool include_pane(int *l, int *top, int *right, int *bottom,
                         int x, int y, int w, int h) {
    int x1 = x+w, y1 = y+h;
    if (x >= *right || y >= *bottom || x1 <= *l || y1 <= *top) return false;
    bool grew = false;
    if (x < *l) { *l = x; grew = true; }
    if (y < *top) { *top = y; grew = true; }
    if (x1 > *right) { *right = x1; grew = true; }
    if (y1 > *bottom) { *bottom = y1; grew = true; }
    return grew;
}

static void glass_bounds(int *l, int *top, int *right, int *bottom) {
    if (theme()->look != LOOK_GLASS || *l >= *right || *top >= *bottom) return;
    int W = (int)fb_width(), H = (int)fb_height();
    if (menu_open || ctx_open || volume_open || bt_open || net_open || notices_open || find_open) {
        *l = *top = 0; *right = W; *bottom = H;
        return;
    }
    bool grew;
    do {
        grew = include_pane(l,top,right,bottom,dock_x(),taskbar_y(),dock_w(),TASKBAR_H);
        if (notice_until) {
            int x,y,w,h;
            notice_box(&x,&y,&w,&h);
            grew |= include_pane(l,top,right,bottom,x,y,w,h);
        }
        for (int i = nwin-1; i >= 0; i--) {
            window_t *win = stack[i];
            if (!win->minimized)
                grew |= include_pane(l,top,right,bottom,win->x,win->y,wm_outer_w(win),WM_TOP);
        }
    } while (grew);
    if (*l < 0) *l = 0;
    if (*top < 0) *top = 0;
    if (*right > W) *right = W;
    if (*bottom > H) *bottom = H;
}

/* Everything a frame shows but the pointer, drawn inside the clip: the whole
   screen, or only what changed (composite). */
static void draw_scene(void) {
    /* Surfaces replaced since the last frame go back now, before anything
       here takes a pointer into one. */
    winsrv_reap_retired();

    /* A window covering the screen means the wallpaper and everything
       under that window are drawn and then painted over. The screen is
       filled flat instead of skipped entirely, because chrome blends with
       what is beneath it and what is beneath it would otherwise be the
       last frame, blended again, every frame. */
    int cover = theme()->look == LOOK_GLASS ? -1 : covering_index();
    int held = contents_holding_clip();
    if (held >= 0) {
        /* Nothing under that window's contents: see above. */
    } else if (cover >= 0) {
        fb_rect(0, 0, fb_width(), fb_height(), theme()->desktop);
    } else {
        draw_wallpaper();
        draw_desk_icons();      /* on the wallpaper, under every window */
        draw_band();            /* and the band over the icons it catches */
    }

    int front = focus_index();
    int from = held >= 0 ? held : cover > 0 ? cover : 0;
    for (int i = from; i < nwin; i++) {
        window_t *w = stack[i];
        w->dirty = false; w->dirty_x0 = w->dirty_x1 = 0;
        if (w->minimized) continue;         /* still a window, just not here */
        /* The window and its shadow, which is at most seven wide and sits
           two low: outside the clip there is nothing of it to draw. */
        if (fb_clip_misses(w->x - 10, w->y - 10, wm_outer_w(w) + 20, wm_outer_h(w) + 20))
            continue;
        if (i != held) draw_chrome(w, i == front);   /* its contents cover all of it here */

        /* The surface and its dimensions are taken together. A program
           swapping its own surface changes all three at once, and reading
           them one at a time could pair a new, smaller buffer with the size
           of the old one and run off the end of it. */
        bool were_on = interrupts_enabled();
        cli();
        const u32 *px = w->canvas;
        int cw = w->cw, ch = w->ch;
        if (were_on) sti();

        blit_surface(px, cw, ch, w->x + WM_BORDER, w->y + WM_TOP);
    }

    for (int i = 0; i < from; i++) { stack[i]->dirty = false; stack[i]->dirty_x0 = stack[i]->dirty_x1 = 0; }

    draw_snap_preview();
    draw_resize_preview();
    draw_taskbar();
    if (desk_moving && desk_drag >= 0) {
        for (int i = 0; i < DESK_N; i++) if (desk_is_sel(i))
            draw_desk_icon(i, desk_x[i], desk_y[i], true);
        if (over_dock(last_mx, last_my) && !DESK[desk_drag].arg)
            fb_round_frame(dock_x(), taskbar_y(), dock_w(), TASKBAR_H, DOCK_R, theme()->accent);
    }
    draw_volume_panel();
    draw_find_bar();
    draw_notice();
    draw_net_panel();
    draw_bt_panel();
    draw_notices();
    draw_menu();
    draw_ctx();
    draw_lock();
}

/* Frames that drew only what changed, for /sys/screen. */
static u32 partial_draws;
u32 wm_partial_draws(void) { return partial_draws; }

/* Whether this frame can draw only its damage.
 *
 * Every frame drew the whole desktop, wallpaper to dock, and then sent only
 * the part that differed: a cursor blinking in one window cost everything
 * the screen shows, twice a second. A frame that knows what changed now
 * draws only that, inside a clip every drawer keeps to, and what is outside
 * it is left as the last frame drew it -- which is exactly what a whole
 * frame would have drawn there again.
 *
 * Not without a kept patch under the pointer, which the frame has to take
 * off first, and not when anything asked for the whole screen. A wallpaper
 * that moves is no reason any more: it is painted at the moment of the last
 * whole frame (wall_now), so a rectangle of it meets the rest without a
 * seam, where every frame under one used to be the whole desktop. */
static bool frame_is_partial(void) {
    return !frame_is_whole && dmg_x1 > dmg_x0 && under_kept;
}

/* For the self test: a request for another frame made part way through
   this one (wm_test_asked_mid_frame). */
static int mid_frame_probe;

static void composite(void) {
    u64 started = rdtsc();

    /* What this frame draws, taken and cleared before anything is drawn.
       The desktop's task can be preempted part way through a frame, and a
       program's commit in that time (a new size above all, which asks for
       the whole screen) asks for the next one. Cleared after the frame, as
       it was, that request went with this frame, which had already drawn
       the window where it was: a window snapped or shrunk left its old
       place on the screen until something else happened to cover it
       (deskcheck's snap and 800x600 checks, now and then, on any build). */
    bool part = frame_is_partial();
    int d0 = dmg_x0, d1 = dmg_y0, d2 = dmg_x1, d3 = dmg_y1;
    needs_composite = false;
    frame_is_whole = false;
    dmg_x0 = dmg_y0 = dmg_x1 = dmg_y1 = 0;

    /* The arrow comes off the last frame first, since the part of the
       screen left alone keeps whatever was drawn there; it goes back on at
       the end, wherever the pointer is now, outside the clip. */
    int ox = under_x, oy = under_y;
    if (part) {
        put_back_under();
        glass_bounds(&d0, &d1, &d2, &d3);
        fb_clip(d0, d1, d2 - d0, d3 - d1);
    } else {
        wall_now = timer_ticks();          /* a moving wallpaper moves on */
    }
    draw_scene();
    fb_unclip();

    if (mid_frame_probe == 1) need_frame();
    if (mid_frame_probe == 2) need_frame_in(10, 10, 20, 20);
    mid_frame_probe = 0;

    keep_under(last_mx, last_my);
    draw_cursor(last_mx, last_my);
    draw_cycles += rdtsc() - started;
    draws++;
    if (marked_at) {
        u64 lag = timer_ticks() - marked_at;
        if (lag > 5) late_commits++;
        lag_ticks += (u32)lag;
        lag_count++;
        marked_at = 0;
    }
    if (part) {
        partial_draws++;
        fb_flush_rect((u32)d0, (u32)d1, (u32)(d2 - d0), (u32)(d3 - d1));
        fb_flush_rect((u32)ox, (u32)oy, CUR_W, CUR_H);
        fb_flush_rect((u32)last_mx, (u32)last_my, CUR_W, CUR_H);
    } else {
        fb_flush();
    }
}

/* --- launching ---------------------------------------------------------- */

static void launch(const char *path) {
    u32 size = 0;
    u8 *img = vfs_slurp(path, &size);
    if (!img) return;
    user_spawn_elf(path, img, size);
    kfree(img);
}

/* A program started on one word, as a desktop icon may ask (the trash). */
static void launch_with(const char *path, const char *arg) {
    if (!arg) { launch(path); return; }
    u32 size = 0;
    u8 *img = vfs_slurp(path, &size);
    if (!img) return;
    const char *argv[2] = { path, arg };
    user_spawn_elf_argv(path, img, size, 2, argv);
    kfree(img);
}

static void menu_run(const mitem_t *it) {
    menu_open = false;
    menu_qn = 0;
    menu_q[0] = 0;
    need_frame();

    if (it->program) { launch(it->program); return; }

    if (!strcmp(it->label, "System info")) app_about();
    else if (!strcmp(it->label, "Lock the screen")) lock_screen();
    else if (!strcmp(it->label, "Close all")) { while (nwin > 0) wm_close(stack[nwin - 1]); }
    else if (!strcmp(it->label, "Leave desktop")) running = false;
    else if (!strcmp(it->label, "Shut down")) {
        /* Anything not yet on the disk goes first: a machine that is
           switched off does not come back to finish writing. */
        diskfs_flush();
        power_off();
        /* Only here when the firmware wanted something this kernel does
           not do. Leaving the desktop is then the useful thing, because
           the console says why. */
        running = false;
    }
}

/* An index from either column, or from the list of matches when something
   has been typed. One from the left opens that kind and leaves the panel
   up, which is the whole point of the left column; anything else does the
   thing and puts the panel away. */
static void menu_choose(int i) {
    if (menu_qn > 0) {
        const mitem_t *hit[MENU_HITS];
        int n = menu_hits(hit, MENU_HITS);
        int j = i - MENU_RIGHT;
        if (j >= 0 && j < n) menu_run(hit[j]);
        return;
    }

    if (i >= 0 && i < MCAT_N) {
        if (i != menu_cat) { menu_cat = i; need_frame(); }
        return;
    }

    int j = i - MENU_RIGHT;
    if (j < 0 || j >= MCAT[menu_cat].n) return;
    menu_run(&MCAT[menu_cat].items[j]);
}

/* A key, while the launcher is up. True when the launcher took it, which
   is what keeps it out of whatever window is behind. */
static bool menu_key(int key) {
    int c = KEY_CODE(key);

    if (c == '\n' || c == '\r') {
        /* Whatever is under the pointer, or the first match if it is
           nowhere near the panel, which is where a hand that has just
           finished typing usually leaves it. */
        int want = (menu_hover >= MENU_RIGHT) ? menu_hover : MENU_RIGHT;
        menu_choose(want);
        return true;
    }

    if (c == '\b' || c == 127) {
        if (menu_qn > 0) {
            menu_q[--menu_qn] = 0;
            menu_hover = menu_left = -1;
            need_frame();
        }
        return true;
    }

    if (c >= 32 && c < 127 && menu_qn < MENU_QMAX) {
        menu_q[menu_qn++] = (char)c;
        menu_q[menu_qn] = 0;
        menu_hover = menu_left = -1;
        need_frame();
        return true;
    }
    return false;
}


/* Which row of which column, or -1. The two columns are not the same
   length, so a row level with the fourth kind is nothing at all when the
   kind that is open has three things in it. */
static int menu_item_at(int mx, int my) {
    if (!menu_open) return -1;
    int h = menu_h(), top = menu_top();
    if (mx < menu_x || mx >= menu_x + MENU_W) return -1;
    if (my < top + MENU_PAD || my >= top + h - MENU_PAD) return -1;

    int row = (my - top - MENU_PAD) / MENU_ITEM;

    /* While something has been typed the panel is one column, and its top
       row is the query rather than a result. */
    if (menu_qn > 0) {
        const mitem_t *hit[MENU_HITS];
        int n = menu_hits(hit, MENU_HITS);
        if (row < 1 || row - 1 >= n) return -1;
        return MENU_RIGHT + row - 1;
    }

    int split = menu_x + MENU_PAD + MENU_RAIL - 4;

    if (mx < split)
        return (row >= 0 && row < MCAT_N) ? row : -1;
    return (row >= 0 && row < MCAT[menu_cat].n) ? MENU_RIGHT + row : -1;
}

static int ctx_item_at(int mx, int my) {
    if (!ctx_open) return -1;
    if (mx < ctx_x || mx >= ctx_x + CTX_W) return -1;
    if (my < ctx_y + CTX_PAD || my >= ctx_y + CTX_H - CTX_PAD) return -1;
    int i = (my - ctx_y - CTX_PAD) / CTX_ITEM;
    return (i >= 0 && i < CTX_N) ? i : -1;
}

static void open_ctx_at(int x, int y) {
    if (x + CTX_W > (int)fb_width()) x = (int)fb_width() - CTX_W - 4;
    if (y + CTX_H > panel_rest_y()) y = panel_rest_y() - CTX_H - 4;
    if (x < 4) x = 4;
    if (y < 4) y = 4;
    ctx_x = x; ctx_y = y;
    ctx_open = true;
    menu_open = false;
    ctx_hover = -1;
    ctx_left = -1;
    ctx_since = timer_ticks();
    ctx_hover_since = 0;
    need_frame();
}

static void ctx_choose(int i) {
    ctx_open = false;
    need_frame();
    if (i < 0 || i >= CTX_N) return;

    if (CTX[i].program) { launch(CTX[i].program); return; }

    if (!strcmp(CTX[i].label, "Select all")) {
        desk_sel = (DESK_N >= 32) ? 0xFFFFFFFFu : (1u << DESK_N) - 1u;
    } else if (!strcmp(CTX[i].label, "Close all windows")) {
        while (nwin > 0) wm_close(stack[nwin - 1]);
    } else if (!strcmp(CTX[i].label, "Arrange icons")) {
        memset(&desk_layout, 0, sizeof(desk_layout));
        desk_sel = 0;
        save_desktop_positions();
    } else if (!strcmp(CTX[i].label, "System info")) {
        app_about();
    }
}

static void open_menu_at(int x, int y) {
    int h = menu_full_h();
    if (x + MENU_W > (int)fb_width()) x = (int)fb_width() - MENU_W - 4;
    if (y + h > panel_rest_y()) y = panel_rest_y() - h - 4;
    if (x < 4) x = 4;
    if (y < 4) y = 4;
    menu_x = x; menu_y = y;
    menu_open = true;
    ctx_open = false;
    menu_cat = 0;
    menu_qn = 0;
    menu_q[0] = 0;
    menu_hover = -1;
    menu_left = -1;
    menu_since = timer_ticks();
    menu_hover_since = 0;
    need_frame();
}

/* --- the screen changing size -------------------------------------------
 *
 * Somebody picks a size in the settings window, which writes it into the
 * same file the colours live in, and this is what notices. Nothing else
 * about the desktop knows a resolution: everything is laid out from
 * fb_width and fb_height every frame, so the only work here is that the
 * windows do not know the ground moved under them.
 */
static void screen_changed(void) {
    /* A mode change can strand the pointer beyond the new right or
       bottom edge until the user moves it. Keep it reachable at once. */
    int dx = (int)fb_width() - 1 - mouse_x();
    int dy = mouse_y() - (int)fb_height() + 1;
    if (dx < 0 || dy > 0) mouse_inject(dx < 0 ? dx : 0, dy > 0 ? dy : 0, mouse_buttons());
    dragging = resizing = 0;
    snap_preview = SNAP_NONE;
    desk_cancel();
    pin_held = -1;
    band_on = false;

    for (int i = 0; i < nwin; i++) {
        window_t *w = stack[i];

        if (w->snap_zone != SNAP_NONE) {
            int x, y, cw, ch;
            snap_rect(w->snap_zone, &x, &y, &cw, &ch);
            if (place(w, x, y, cw, ch)) continue;
            w->snap_zone = SNAP_NONE;
        }
        /* Repeated resize events (including an intermediate VM size)
           must never replace the original geometry with a clamped one. */
        remember_place(w);
        w->x = w->restore_x;
        w->y = w->restore_y;
        if (w->resizable) {
            int cw = w->restore_cw;
            int ch = w->restore_ch;
            int limit_w = (int)fb_width() - WM_BORDER * 2;
            int limit_h = work_h() - WM_TOP - WM_BORDER;
            if (cw > limit_w) cw = limit_w;
            if (ch > limit_h) ch = limit_h;
            if (cw != w->cw || ch != w->ch || w->want_cw) wm_resize(w, cw, ch);
        }
        int ow = (w->want_cw ? w->want_cw : w->cw) + 2 * WM_BORDER;
        int oh = (w->want_ch ? w->want_ch : w->ch) + WM_TOP + WM_BORDER;
        if (w->x + ow > (int)fb_width()) w->x = (int)fb_width() - ow;
        if (w->y + oh > work_h()) w->y = work_h() - oh;
        if (w->x < 0) w->x = 0;
        if (w->y < 0) w->y = 0;
        w->constrained = w->x != w->restore_x || w->y != w->restore_y ||
                         ow != w->restore_cw + 2*WM_BORDER ||
                         oh != w->restore_ch + WM_TOP + WM_BORDER;
    }
    need_frame();
}

/* The size asked for, if it is not the size we have and the card will take
   it. A framebuffer the firmware set up cannot be changed at all, so this
   quietly does nothing there rather than pretending. */
/* What the machine started with. That is what no setting at all means,
   and what putting everything back goes to. */
static u32 boot_w, boot_h;

static bool fit_guest(u32 w, u32 h) {
    if (trial_owner || trial_restore || theme()->want_w || theme()->want_h) {
        /* Remember the latest host size for switching back to Auto fit. */
        boot_w = w; boot_h = h;
        return false;
    }
    if (w != fb_width() || h != fb_height()) {
        if (!fb_set_mode(w, h)) return false;
        fbcon_init();
        screen_changed();
        kprintf("vmfit: desktop %dx%d\n", w, h);
    }
    boot_w = w; boot_h = h;
    return true;
}

static bool apply_screen_size(void) {
    const theme_t *t = theme();
    u32 w = t->want_w ? (u32)t->want_w : boot_w;
    u32 h = t->want_h ? (u32)t->want_h : boot_h;

    if (!w || !h) return false;
    if (w == fb_width() && h == fb_height()) return true;
    if (!fb_mode_settable()) return false;
    if (!fb_set_mode(w, h)) return false;

    fbcon_init();          /* the console behind this is a different shape */
    screen_changed();
    return true;
}

/* The syscall queues work. Only the compositor may replace the framebuffer,
   and the rollback deadline must survive a hung or closed Settings window. */
int wm_display_trial(window_t *owner, int width, int height) {
    if (!owner || !running || !fb_mode_settable()) return -1;
    if (width == -1 && height == -1) {
        if (trial_owner != owner || locked || owner != focused_window()) return -1;
        if (!trial_until) return 0;
        u64 now = timer_ticks(), hz = timer_hz();
        return now >= trial_until ? -1 : (int)((trial_until-now+hz-1)/hz);
    }
    if (!width && !height) {
        if (trial_owner != owner) return -1;
        trial_owner = 0;
        trial_restore = true;
        return 0;
    }
    if (locked || owner != focused_window() || trial_owner || trial_restore ||
        width < 640 || height < 480 || width > 4096 || height > 4096 ||
        width*height > 3840*2160) return -1;
    trial_w = width;
    trial_h = height;
    trial_until = 0;
    trial_owner = owner;
    return 0;
}

static void trial_poll(bool changed) {
    if (trial_owner && (changed || locked || focused_window() != trial_owner ||
        (trial_until && timer_ticks() >= trial_until))) {
        trial_owner = 0;
        trial_restore = true;
    }
    if (trial_restore) {
        /* Prefer the latest saved mode or host request. If that is no
           longer possible, the last working mode is still a safe fallback. */
        if (!apply_screen_size() && trial_until && fb_set_mode(prior_w, prior_h)) {
            fbcon_init();
            screen_changed();
        }
        trial_restore = false;
        trial_until = 0;
    } else if (trial_owner && !trial_until) {
        prior_w = fb_width();
        prior_h = fb_height();
        if (!fb_set_mode(trial_w, trial_h)) { trial_owner = 0; return; }
        fbcon_init();
        screen_changed();
        trial_until = timer_ticks()+15*timer_hz();
    }
}

/* --- input -------------------------------------------------------------- */

static window_t *window_at(int mx, int my, bool *on_title, button_t *button) {
    /* A revealed dock is composited over maximised windows. Route the
       press there too, instead of leaking clicks into the program below. */
    if (mx >= dock_x() && mx < dock_x()+dock_w() &&
        my >= taskbar_y() && my < taskbar_y()+TASKBAR_H) {
        *on_title = false;
        *button = BTN_NONE;
        return 0;
    }
    for (int i = nwin - 1; i >= 0; i--) {
        window_t *w = stack[i];
        if (w->minimized) continue;         /* not on screen, not clickable */

        int ow = wm_outer_w(w), oh = wm_outer_h(w);
        if (mx < w->x || my < w->y || mx >= w->x + ow || my >= w->y + oh) continue;

        *button = button_at(w, mx, my);
        *on_title = (my >= w->y + WM_BORDER && my < w->y + WM_TOP);
        return w;
    }
    *on_title = false;
    *button = BTN_NONE;
    return 0;
}

static dock_slot dock_at(int mx, int my) {
    int inset = TASKBAR_H >= 34 ? 7 : (TASKBAR_H-20)/2;
    if (my >= taskbar_y()+inset && my < taskbar_y()+TASKBAR_H-inset) {
        dock_row row;
        current_dock(&row);
        if (row.more >= 0 && mx >= row.more && mx < row.more+26)
            return (dock_slot){-2, -1, row.more, 26};
        for (int i = row.first; i < row.end; i++) {
            dock_slot slot = row.slots[i];
            if (mx >= slot.x && mx < slot.x+slot.w) return slot;
        }
    }
    return (dock_slot){-1, -1, 0, 0};
}

/* Dropping a desktop app over a pin inserts it there. Dropping it
   elsewhere on the dock appends it once, never toggles an existing pin. */
static void desk_pin(int i, int mx, int my) {
    const mitem_t *app = dock_app(DESK[i].program);
    if (desk_sel != (1u << i)) {
        /* Existing pins stay where they are. Only append if the entire
           selection of new applications fits. The Trash is a folder. */
        const mitem_t *batch[DESK_N];
        int n = 0;
        for (int j = 0; j < DESK_N; j++) if (desk_is_sel(j) && !DESK[j].arg) {
            const mitem_t *item = dock_app(DESK[j].program);
            if (item && pin_index(item) < 0) batch[n++] = item;
        }
        if (!n) return;
        if (npins+n > PIN_COUNT) { wm_notice("Not enough space for those pins"); return; }
        for (int j = 0; j < n; j++) pins[npins++] = batch[j];
        save_pins();
        return;
    }
    if (!app || DESK[i].arg) { wm_notice("Only applications can be pinned"); return; }
    int at = dock_at(mx, my).pin;
    int from = pin_index(app);
    if (from >= 0) {
        if (at >= 0) move_pin(from, at);
        return;
    }
    if (npins >= PIN_COUNT) { wm_notice("The dock holds up to ten pins"); return; }
    if (at < 0) at = npins;
    for (int k = npins; k > at; k--) pins[k] = pins[k-1];
    pins[at] = app;
    npins++;
    save_pins();
}

static void dock_activate(int chip) {
    window_t *w = stack[chip];
    if (w->minimized) set_minimized(w, false);
    else if (chip == focus_index()) set_minimized(w, true);
    else wm_raise(w);
}

/* Where the badge is drawn, not near it. This measured from TASKBAR_GAP,
   which is the gap under the dock and had nothing to do with the left of
   it: the button worked over a stretch ten pixels left of where it was
   painted, which is the sort of thing that reads as a slow machine. */
static bool on_taskbar_badge(int mx, int my) {
    if (!theme()->dock_brand) return false;
    int y = taskbar_y();
    return my >= y + 7 && my < y + TASKBAR_H - 7
           && mx >= dock_x() + 16
           && mx < dock_x() + 16 + TASKBAR_BADGE_W;
}

/* --- looking for a word --------------------------------------------------
 *
 * A window is a rectangle of pixels, so the desktop cannot read what is on
 * one: there is no text in a picture of text. What there is instead is what
 * each program says it is showing, published through wm_set_text, and this
 * looks through that.
 *
 * Which means find answers about what is on the screen rather than about
 * what is on the disk, and that is the point of it. A program that has said
 * nothing is not searched and is not pretended to be: the bar says how many
 * windows it could look at, so "no matches" is told apart from "nothing to
 * look at".
 *
 * Case is ignored, because nobody looking for a word on a screen means the
 * capital one. */
static char find_fold(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int find_count_in(const window_t *w, const char *q, int qn) {
    if (qn <= 0 || w->textlen < qn) return 0;
    int n = 0;
    for (int i = 0; i + qn <= w->textlen; i++) {
        int k = 0;
        while (k < qn && find_fold(w->text[i + k]) == find_fold(q[k])) k++;
        if (k == qn) { n++; i += qn - 1; }
    }
    return n;
}

/* The order the matches are numbered in: the windows front to back as they
   were when the words were typed, kept while return walks them. Numbered by
   the stack as it stands, the window a match was taken to came to the front
   and was numbered first, so the next return skipped the rest of its
   matches and went back to ones already seen. A window that closes drops
   out and one that opens goes at the end; only the pointers are compared,
   so a closed window's record is never read. */
static window_t *find_order[WM_MAX_WINDOWS];
static int find_norder;

static void find_order_take(void) {
    find_norder = 0;
    for (int i = nwin - 1; i >= 0 && find_norder < WM_MAX_WINDOWS; i--) find_order[find_norder++] = stack[i];
}

static int stack_index_of(const window_t *w) {
    for (int i = 0; i < nwin; i++) if (stack[i] == w) return i;
    return -1;
}

static void find_order_tidy(void) {
    int k = 0;
    for (int j = 0; j < find_norder; j++)
        if (stack_index_of(find_order[j]) >= 0) find_order[k++] = find_order[j];
    find_norder = k;
    for (int i = nwin - 1; i >= 0; i--) {
        bool known = false;
        for (int j = 0; j < find_norder && !known; j++) known = find_order[j] == stack[i];
        if (!known && find_norder < WM_MAX_WINDOWS) find_order[find_norder++] = stack[i];
    }
}

/* Counted over the whole screen, and the window the current match is in,
   in the order above: the window somebody was looking at when they typed
   is the one they meant first. */
static void find_recount(void) {
    find_total = 0;
    find_windows = 0;
    find_win = -1;
    find_order_tidy();

    int seen = 0;
    for (int j = 0; j < find_norder; j++) {
        window_t *w = find_order[j];
        int i = stack_index_of(w);
        if (i < 0 || w->minimized) continue;
        if (w->textlen > 0) find_windows++;
        int n = find_count_in(w, find_q, find_qn);
        if (!n) continue;
        if (find_win < 0 || (find_at >= seen && find_at < seen + n))
            if (find_at >= seen && find_at < seen + n) find_win = i;
        if (find_win < 0 && seen == 0) find_win = i;
        seen += n;
        find_total += n;
    }
    if (find_total == 0) { find_at = 0; find_win = -1; return; }
    if (find_at >= find_total) find_at = 0;
    if (find_win < 0) {
        /* The count moved under it -- somebody typed another letter -- so
           start again at the first one. */
        find_at = 0;
        for (int j = 0; j < find_norder && find_win < 0; j++) {
            int i = stack_index_of(find_order[j]);
            if (i >= 0 && !stack[i]->minimized && find_count_in(stack[i], find_q, find_qn)) find_win = i;
        }
    }
}

static window_t *find_last_win;          /* where find_go last went, for the self test */
static int find_last_local;

/* Take the match to whoever is showing it: raise the window and tell it
   which one, so a program that can scroll to a word does. */
static void find_go(void) {
    if (find_win < 0 || find_win >= nwin) return;
    window_t *w = stack[find_win];

    int local = find_at;
    for (int j = 0; j < find_norder && find_order[j] != w; j++) {
        int i = stack_index_of(find_order[j]);
        if (i >= 0 && !stack[i]->minimized)
            local -= find_count_in(stack[i], find_q, find_qn);
    }
    if (local < 0) local = 0;

    find_last_win = w;
    find_last_local = local;
    wm_raise(w);
    wm_event_t ev = { WM_EV_FIND, 0, local, 0, 0 };
    wm_push_event(w, &ev);
    need_frame();
}

/* Nothing matches any more, which is as much an answer as a match is: a
   window that lit a word and is never told the word has changed goes on
   showing the last one that was found, and what that looks like is a find
   that got stuck. Told to everyone, because any of them may be holding a
   mark. */
static void find_clear_marks(void) {
    for (int i = 0; i < nwin; i++) {
        if (!stack[i]->owned_by_user) continue;
        wm_event_t ev = { WM_EV_FIND, 0, -1, 0, 0 };
        wm_push_event(stack[i], &ev);
    }
    need_frame();
}

void wm_set_text(window_t *w, const char *s, int len) {
    if (!w) return;
    if (len < 0) len = 0;
    if (len > WM_TEXT_MAX) len = WM_TEXT_MAX;
    for (int i = 0; i < len; i++) w->text[i] = s[i];
    w->textlen = len;
    /* What is on the screen changed, so what was counted about it did. */
    if (find_open && find_qn > 0) { find_recount(); need_frame(); }
}

int wm_find_query(char *out, int cap) {
    int n = find_qn;
    if (n > cap - 1) n = cap - 1;
    for (int i = 0; i < n; i++) out[i] = find_q[i];
    if (cap > 0) out[n] = 0;
    return n;
}

static void find_close(void) {
    if (!find_open) return;
    find_clear_marks();
    find_open = false;
    find_qn = 0;
    find_q[0] = 0;
    find_total = 0;
    find_win = -1;
    need_frame();
}

static void find_start(void) {
    if (find_open) return;
    find_open = true;
    menu_open = false;          /* one thing at a time on the dock */
    find_qn = 0;
    find_q[0] = 0;
    find_at = 0;
    find_order_take();
    find_recount();
    need_frame();
}

/* Returns true when the key was for the find bar. */
static bool find_key(int key) {
    if (!find_open) return false;
    int c = KEY_CODE(key);

    if (c == 27) { find_close(); return true; }
    if (c == '\n' || c == '\r') {
        if (find_total > 0) {
            find_at = (find_at + 1) % find_total;
            find_recount();
            find_go();
        }
        return true;
    }
    if (c == '\b') {
        if (find_qn > 0) {
            find_q[--find_qn] = 0;
            find_at = 0;
            find_order_take();
            find_recount();
            if (find_total > 0) find_go();
            else find_clear_marks();
        }
        need_frame();
        return true;
    }
    if (c >= ' ' && c < 127 && find_qn < (int)sizeof(find_q) - 1) {
        find_q[find_qn++] = (char)c;
        find_q[find_qn] = 0;
        find_at = 0;
        find_order_take();
        find_recount();
        /* Taken to straight away, the way a find field does: what is being
           looked for is usually on the screen already and waiting for
           return to prove it is a find that feels broken. */
        if (find_total > 0) find_go();
        else find_clear_marks();
        need_frame();
        return true;
    }
    /* Anything else -- an arrow, a function key -- is not for this, but the
       bar stays up: it is a small thing in the corner, not a modal. */
    return true;
}

static bool on_find_button(int mx, int my) {
    if (!theme()->dock_search) return false;
    int y = taskbar_y();
    if (my < y + 5 || my >= y + TASKBAR_H - 5) return false;
    int x = taskbar_find_x();
    return mx >= x && mx < x + FIND_W;
}

/* The modifiers held as a press begins, for the event a program is given:
   ctrl on a link opens it in a window of its own. */
static u32 held_mods(void) {
    return (kbd_ctrl() ? WM_BTN_CTRL : 0) | (kbd_shift() ? WM_BTN_SHIFT : 0);
}

static void handle_mouse(int mx, int my, u8 buttons) {
    last_touch = timer_ticks();
    /* Locked: the pointer moves and does nothing else. */
    if (locked) return;
    bool pressed_now = (buttons & 1) && !(last_buttons & 1);
    bool right_now   = (buttons & 2) && !(last_buttons & 2);
    bool middle_now  = (buttons & WM_BTN_MIDDLE) && !(last_buttons & WM_BTN_MIDDLE);

    /* The button that started the hold, or the left one when nothing is
       held, which is what a release meant before there was a choice. */
    u8 hold = held_button ? held_button : 1;
    bool released    = !(buttons & hold) && (last_buttons & hold);

    /* A drag must not also activate a pin. Dropping off the row cancels. */
    if (pin_held >= 0) {
        int dx = mx-pin_press_x, dy = my-pin_press_y;
        if (dx < -4 || dx > 4 || dy < -4 || dy > 4) pin_moved = true;
        if (!(buttons & 1)) {
            int from = pin_held;
            pin_held = -1;
            dock_slot to = dock_at(mx, my);
            if (pin_moved) move_pin(from, to.pin);
            else if (to.pin == from) {
                if (to.win >= 0) dock_activate(to.win);
                else launch(pins[from]->program);
            }
        }
        need_frame();
        return;
    }

    if (menu_open) {
        int over = menu_item_at(mx, my);
        if (over != menu_hover) {
            menu_left = menu_hover;
            menu_hover = over;
            menu_hover_since = timer_ticks();
            need_frame();
        }
        /* The pointer resting on a kind opens it. A click would work and
           would also mean two clicks to reach anything, which is one more
           than the list it replaced needed. */
        if (over >= 0 && over < MCAT_N && over != menu_cat) {
            menu_cat = over;
            need_frame();
        }

        if (right_now) {
            int j = over - MENU_RIGHT;
            if (j >= 0 && menu_qn) {
                const mitem_t *hits[MENU_HITS];
                if (j < menu_hits(hits, MENU_HITS)) toggle_pin(hits[j]);
            } else if (j >= 0 && j < MCAT[menu_cat].n) toggle_pin(&MCAT[menu_cat].items[j]);
            menu_open = false;
            need_frame();
            return;
        }

        if (pressed_now) {
            if (over >= 0) { menu_choose(over); return; }
            /* A click anywhere else dismisses it, and does nothing more. */
            menu_open = false;
            need_frame();
            return;
        }
    }

    if (ctx_open) {
        int over = ctx_item_at(mx, my);
        if (over != ctx_hover) {
            ctx_left = ctx_hover;
            ctx_hover = over;
            ctx_hover_since = timer_ticks();
            need_frame();
        }
        if (pressed_now || right_now) {
            if (over >= 0) { ctx_choose(over); return; }
            ctx_open = false;
            need_frame();
            return;
        }
    }

    if (volume_drag && (buttons & hold)) { volume_from_pointer(mx); return; }

    /* A press anywhere but on the notices puts them away. */
    if (notices_open && (pressed_now || right_now)) {
        int px, py;
        notices_rect(&px, &py);
        if (mx >= px && mx < px + NOTICES_W && my >= py && my < py + notices_h()) return;
        notices_toggle();
    }

    if (bt_open && (pressed_now || right_now)) {
        if (tray_hit(bt_panel(),mx,my)) {
            if (!pressed_now) return;
            bt_view *v=&bt_seen;
            bool first=tray_hit(bt_button(0),mx,my), second=tray_hit(bt_button(1),mx,my);
            if (v->check) {
                if (first || second) bt_action(first ? BT_CANCEL : BT_ACCEPT,v);
            } else if (v->ready && v->count) {
                if (first || second) bt_action(first ? BT_KEYS : BT_AUDIO,v);
                else if (tray_hit(bt_button(4),mx,my)) bt_action(BT_SCAN,v);
                else if (tray_hit(bt_button(2),mx,my)) bt_index=(v->index+v->count-1)%v->count;
                else if (tray_hit(bt_button(3),mx,my)) bt_index=(v->index+1)%v->count;
            } else if (second) {
                bt_hide();
                launch_with("/bin/settings","devices");
            } else if (first) bt_action(v->connected ? BT_DROP : BT_SCAN,v);
            need_frame();
            return;
        }
        if (!on_bt_button(mx,my)) {
            bt_hide();
            need_frame();
            if (!on_net_button(mx,my) && !on_volume_button(mx,my)) return;
        }
    }
    if (net_open && (pressed_now || right_now)) {
        int px, py;
        net_panel_rect(&px, &py);
        if (mx >= px && mx < px + NETPOP_W && my >= py && my < py + NETPOP_H) {
            bool wifi = tray_hit(net_action_rect(NET_WIRELESS), mx, my);
            if (pressed_now && (wifi || tray_hit(net_action_rect(NET_SETTINGS), mx, my))) {
                net_open = false;
                launch_with("/bin/settings", wifi ? "Wireless" : "Network");
                need_frame();
            } else if (pressed_now && tray_hit(net_action_rect(NET_RENEW), mx, my)
                       && netdev_up() && !net_dhcp_busy()
                       && (!wlan_is_network() || wlan_state() == WLAN_CONNECTED)) {
                start_dhcp();
            }
            return;
        }
        if (!on_net_button(mx, my)) {
            net_open = false;
            need_frame();
            if (!on_bt_button(mx,my)) return;
        }
    }

    if (volume_open && (pressed_now || right_now)) {
        tray_rect panel = volume_panel();
        if (tray_hit(panel, mx, my)) {
            if (!pressed_now) return;
            if (tray_hit(volume_action(true), mx, my)) {
                volume_open = false;
                launch_with("/bin/settings", "Sound");
                need_frame();
            } else if (tray_hit(volume_action(false), mx, my)) {
                volume_mute();
            } else if (my >= panel.y + panel.h - TRACK_ROW && mx < panel.x + panel.w - 32) {
                volume_drag = true;
                held_button = 1;
                volume_from_pointer(mx);
            }
            return;
        }
        if (!on_volume_button(mx, my)) {
            /* A click anywhere else puts it away and does nothing more,
               which is what the launcher does and what people expect of
               anything that opened over the top of something. */
            volume_open = false;
            need_frame();
            if (!on_bt_button(mx,my)) return;
        }
    }

    if (desk_drag >= 0) {
        desk_move(mx, my, buttons & 1);
        return;
    }

    /* A band being dragged out. Handled before anything that cares which
       button went down, because from here until it is let go the only
       thing that matters is where the pointer is. */
    if (band_on) {
        bool held = (band_button == 1) ? (buttons & 1) : (buttons & 2);
        if (held) {
            if (mx != band_bx || my != band_by) {
                band_bx = mx;
                band_by = my;
                band_select();
                need_frame();
            }
            return;
        }

        band_on = false;

        /* A press and a release in the same place is a click, and a click
           on the wallpaper is a menu: the left button asks what this
           machine can run and the right asks what can be done here. Four
           pixels of slack, because a hand on a real mouse moves one or two
           between pressing and letting go and a menu that fails to open
           for that is a menu that fails at random. */
        int dx = band_bx - band_ax, dy = band_by - band_ay;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx < 4 && dy < 4) {
            desk_sel = 0;
            if (band_button == 2) open_ctx_at(band_ax, band_ay);
            else                  open_menu_at(band_ax, band_ay);
        }
        need_frame();
        return;
    }

    if (released) {
        if (volume_drag) {
            volume_drag = false;
            if (volume_unsaved) { volume_unsaved = false; theme_save(); }
            /* And one at the level it was actually left at, which the rate
               limit above may well have swallowed. */
            if (sound_present()) sound_tone(880, 70);
        }

        /* Hand the release to whoever was being drawn in, before dropping
           the capture: a program needs to know a stroke ended. */
        if (mouse_capture && mouse_capture->owned_by_user) {
            window_t *w = mouse_capture;
            wm_event_t ev = { WM_EV_MOUSE,
                              mx - (w->x + WM_BORDER),
                              my - (w->y + WM_TOP), 0, 0 };
            wm_push_event(w, &ev);
        }

        /* Letting go over an edge is what commits a snap. Doing it on the
           press instead would snap a window somebody was only dragging
           past the edge on the way somewhere else. */
        if (dragging && snap_preview != SNAP_NONE) apply_snap(dragging, snap_preview);
        else if (dragging && dragging->constrained &&
                 (dragging->x != drag_start_x || dragging->y != drag_start_y)) {
            /* The new location is deliberate. Keep the preferred size. */
            dragging->restore_x = dragging->x;
            dragging->restore_y = dragging->y;
        }
        snap_preview = SNAP_NONE;

        /* A resize is one swap, on release. Following the pointer would
           reallocate the surface on every mouse packet, which is both waste
           and a great deal more chances to catch the program mid-draw. */
        if (resizing) {
            resize_from_pointer(mx, my, &resize_cw, &resize_ch);
            if ((resize_cw != resizing->cw || resize_ch != resizing->ch) &&
                place(resizing, resize_x, resize_y, resize_cw, resize_ch)) {
                resizing->snap_zone = SNAP_NONE;
                resizing->constrained = false;
            }
        }
        shake_reset();

        dragging = 0;
        resizing = 0;
        mouse_capture = 0;
        held_button = 0;
        need_frame();
    }

    if (resizing) {
        resize_from_pointer(mx, my, &resize_cw, &resize_ch);
        need_frame();
        return;
    }

    if (dragging) {
        /* Keep the same fraction of the title bar under the pointer
           when pulling a tile or maximised window out of its slot. */
        if (dragging->snap_zone != SNAP_NONE) {
            int old = wm_outer_w(dragging);
            if (!restore_place(dragging)) return;
            int width = dragging->want_cw ? dragging->want_cw : dragging->cw;
            drag_off_x = drag_off_x * (width + WM_BORDER * 2) / old;
            drag_start_x = dragging->x;
            drag_start_y = dragging->y;
        }

        dragging->x = mx - drag_off_x;
        dragging->y = my - drag_off_y;
        if (dragging->y < 0) dragging->y = 0;
        if (dragging->x < -(dragging->cw - 60)) dragging->x = -(dragging->cw - 60);
        if (dragging->x > (int)fb_width() - 60) dragging->x = (int)fb_width() - 60;
        if (dragging->y > work_h() - WM_TITLE_H)
            dragging->y = work_h() - WM_TITLE_H;

        snap_t zone = dragging->resizable ? snap_zone_at(mx, my) : SNAP_NONE;
        if (zone != snap_preview) { snap_preview = zone; need_frame(); }

        shake_note(mx);
        if (theme()->quirks && shake_detected()) {
            for (int i = 0; i < nwin; i++)
                if (stack[i] != dragging) set_minimized(stack[i], true);
            shake_reset();
        }

        need_frame();
        return;
    }


    /* Once a drag starts inside a window's content it keeps receiving
       movement, even if the pointer strays outside. */
    if (mouse_capture) {
        window_t *w = mouse_capture;
        int lx = mx - (w->x + WM_BORDER), ly = my - (w->y + WM_TOP);
        if (w->owned_by_user) {
            wm_event_t ev = { WM_EV_MOUSE, lx, ly, buttons, 0 };
            wm_push_event(w, &ev);
        } else if (w->on_mouse) {
            w->on_mouse(w, lx, ly, buttons, false);
        }
        return;
    }

    /* The middle button is a program's alone: a press on a window's
       contents raises it and is handed to it, held until it comes up, and
       anywhere else -- a title bar, the desktop, the dock -- it does
       nothing. It was dropped everywhere, so a program never saw it. */
    if (middle_now && !pressed_now && !right_now) {
        if (menu_open || ctx_open) return;
        bool title = false;
        button_t b = BTN_NONE;
        window_t *mw = window_at(mx, my, &title, &b);
        if (!mw || title || b != BTN_NONE || on_grip(mw, mx, my) || !mw->owned_by_user) return;
        wm_raise(mw);
        mouse_capture = mw;
        held_button = WM_BTN_MIDDLE;
        wm_event_t ev = { WM_EV_MOUSE, mx - (mw->x + WM_BORDER), my - (mw->y + WM_TOP),
                          buttons | WM_BTN_DOWN | held_mods(), 0 };
        wm_push_event(mw, &ev);
        return;
    }

    if (!pressed_now && !right_now) return;

    bool on_title = false;
    button_t button = BTN_NONE;
    window_t *w = window_at(mx, my, &on_title, &button);

    if (!w) {
        /* Nothing under the pointer: the taskbar, or the desktop itself. */
        if (on_taskbar_badge(mx, my)) {
            if (menu_open) { menu_open = false; need_frame(); }
            else open_menu_at(dock_x(), panel_rest_y() - menu_full_h() - 8);
            return;
        }

        if (on_find_button(mx, my)) {
            if (find_open) find_close();
            else find_start();
            return;
        }

        if (on_bt_button(mx,my)) {
            if (bt_open) bt_hide();
            else {
                bt_open=true;
                bt_index=0;
                volume_open=net_open=false;
            }
            need_frame();
            return;
        }
        if (on_net_button(mx, my)) {
            net_open = !net_open;
            volume_open = false;      /* one thing open over the panel */
            need_frame();
            return;
        }

        if (on_volume_button(mx, my)) {
            net_open = false;
            if (right_now) {
                volume_mute();
            } else {
                volume_open = !volume_open;
            }
            need_frame();
            return;
        }

        dock_slot slot = dock_at(mx, my);
        if (slot.pin == -2) {
            turn_dock(right_now);
            return;
        }
        if (slot.pin >= 0 || slot.win >= 0) {
            const mitem_t *item = slot.pin >= 0 ? pins[slot.pin] : dock_app(stack[slot.win]->app);
            if (right_now) toggle_pin(item);
            else if (kbd_ctrl() && item) launch(item->program);
            else if (slot.pin >= 0) {
                pin_held = slot.pin;
                pin_press_x = mx;
                pin_press_y = my;
                pin_moved = false;
            } else dock_activate(slot.win);
            return;
        }

        /* The panel itself, anywhere there is nothing on it. Worth saying
           out loud now that the work area can reach the bottom of the
           screen: without this, clicking an empty stretch of the panel
           opens the launcher underneath it. */
        int ty = taskbar_y();
        if (my >= ty && my < ty + TASKBAR_H) return;

        /* An icon first, then the desktop itself. A single click picks one
           out and a second within half a second opens it, which is the
           arrangement everything with icons has used since there were
           icons: dragging one has to begin by putting the pointer on it,
           so the first click cannot be the one that opens it. */
        int icon = desk_icon_at(mx, my);
        if (icon >= 0) {
            u64 now = timer_ticks();
            desk_keep_group = pressed_now && kbd_ctrl();
            if (desk_keep_group && desk_is_sel(icon)) {
                desk_sel &= ~(1u << icon);
                desk_last_click = -1;
                need_frame();
                return;
            }
            bool again = pressed_now && !desk_keep_group && (icon == desk_last_click)
                      && (now - desk_last_tick)
                         < timer_hz() * (u64)theme()->dblclick_ms / 1000;
            if (desk_keep_group) desk_sel |= 1u << icon;
            else if (!desk_is_sel(icon) || right_now) desk_sel = 1u << icon;
            desk_last_click = pressed_now && !desk_keep_group ? icon : -1;
            desk_last_tick = now;
            if (again) {
                launch_with(DESK[icon].program, DESK[icon].arg);
                desk_last_click = -1;
            }
            if (pressed_now && !again) {
                desk_drag = icon;
                desk_moving = false;
                desk_ax = mx;
                desk_ay = my;
            }
            /* The right button on an icon is the desktop's menu too, with
               the icon picked out behind it. */
            if (right_now) open_ctx_at(mx, my);
            need_frame();
            return;
        }

        /* The wallpaper. Nothing is decided here: a press starts a band,
           and whether it turns out to be a band or a click is not known
           until the button comes up. Opening a menu on the press instead
           is what made it impossible to drag one out at all -- the menu
           was already up and eating the movement. */
        if (my < work_h()) {
            band_on = true;
            band_button = pressed_now ? 1 : 2;
            band_ax = band_bx = mx;
            band_ay = band_by = my;
            desk_sel = 0;
            need_frame();
        }
        return;
    }

    wm_raise(w);

    if (button == BTN_CLOSE) { wm_close(w); return; }
    if (button == BTN_MAX)   { toggle_maximize(w); return; }
    if (button == BTN_MIN)   { set_minimized(w, true); return; }

    if (grip_axes(w, mx, my, &resize_dx, &resize_dy)) {
        resizing = w;
        held_button = pressed_now ? 1 : 2;
        resize_off_x = mx;
        resize_off_y = my;
        resize_x = w->x;
        resize_y = w->y;
        resize_cw = w->cw;
        resize_ch = w->ch;
        return;
    }

    if (on_title) {
        /* A second click on a title bar is the usual way to maximise. */
        if (right_now) { toggle_maximize(w); return; }

        dragging = w;
        drag_origin = w->snap_zone;
        drag_start_x = w->x;
        drag_start_y = w->y;
        held_button = 1;
        drag_off_x = mx - w->x;
        drag_off_y = my - w->y;
        shake_reset();
        return;
    }

    mouse_capture = w;
    held_button = pressed_now ? 1 : 2;
    {
        int lx = mx - (w->x + WM_BORDER), ly = my - (w->y + WM_TOP);
        if (w->owned_by_user) {
            wm_event_t ev = { WM_EV_MOUSE, lx, ly, buttons | WM_BTN_DOWN | held_mods(), 0 };
            wm_push_event(w, &ev);          /* DOWN marks the initial press */
        } else if (w->on_mouse) {
            w->on_mouse(w, lx, ly, buttons, true);
        }
    }
}

/* --- shortcuts ----------------------------------------------------------

   A chord is not a character, so none of these can arrive through the
   keyboard buffer; the modifier is read directly at the moment the key
   comes out. Anything not claimed here goes on to the focused window. */

/* alt+tab, walked.
 *
 * Each tab while alt is held brings the next window forward, in the order
 * the windows were in when the first tab was pressed; letting go of alt
 * leaves the one reached in front, with the one that was in front before
 * it straight behind. It used to raise the window behind the front one,
 * so a second tab raised the first again and with three windows the third
 * could never be reached.
 *
 * The order is taken once, because each step raises what it reaches and
 * the stack itself changes under the walk. A window put away is brought
 * back while it is being shown, and put away again if the walk goes on
 * past it. */
static window_t *cyc[WM_MAX_WINDOWS];
static bool cyc_was_min[WM_MAX_WINDOWS];
static int  ncyc, cyc_at = -1;

static void cycle_show(int k, bool yes) {
    window_t *w = cyc[k];
    if (!w) return;
    if (yes) {
        if (w->minimized) set_minimized(w, false);
        else wm_raise(w);
    } else if (cyc_was_min[k]) {
        set_minimized(w, true);
    }
    need_frame();
}

static void cycle_windows(bool reverse) {
    if (cyc_at < 0) {
        ncyc = 0;
        for (int i = nwin - 1; i >= 0; i--) {
            cyc[ncyc] = stack[i];
            cyc_was_min[ncyc] = stack[i]->minimized;
            ncyc++;
        }
        if (!ncyc) return;
        /* It starts from the window being used, which is not the top of
           the stack when the top is put away. With every window put away,
           the first tab brings back the one on top. */
        cyc_at = -1;
        for (int k = 0; k < ncyc && cyc_at < 0; k++)
            if (!cyc_was_min[k]) cyc_at = k;
        if (cyc_at < 0) {
            cyc_at = reverse ? ncyc-1 : 0;
            cycle_show(cyc_at, true);
            return;
        }
    }
    int next = cyc_at;
    do {
        next = (next + (reverse ? ncyc-1 : 1)) % ncyc;
    } while (!cyc[next] && next != cyc_at);
    if (next == cyc_at) return;
    cycle_show(cyc_at, false);
    cyc_at = next;
    cycle_show(cyc_at, true);
}

/* Alt let go: the window reached stays in front and the rest go back to the
   order they had, so the one that was in front is next behind it. */
static void cycle_end(void) {
    if (cyc_at < 0) return;
    window_t *chosen = cyc[cyc_at];
    for (int k = ncyc - 1; k >= 0; k--)
        if (cyc[k] && cyc[k] != chosen && !cyc[k]->minimized) wm_raise(cyc[k]);
    if (chosen) wm_raise(chosen);
    cyc_at = -1;
    ncyc = 0;
    need_frame();
}

/* A window closed in the middle of a walk is not walked to. */
static void cycle_forget(window_t *w) {
    for (int k = 0; k < ncyc; k++) if (cyc[k] == w) cyc[k] = 0;
    if (cyc_at >= 0 && !cyc[cyc_at]) cycle_end();
}

static void toggle_desktop(void) {
    /* The stack stays in order. Windows already put away by the user
       must not reappear, and closing a hidden window needs no cleanup. */
    bool hiding = focus_index() >= 0;
    for (int i = 0; i < nwin; i++) {
        window_t *w = stack[i];
        if (hiding) {
            w->hidden_by_desktop = !w->minimized;
            w->minimized = true;
        } else if (w->hidden_by_desktop) {
            w->minimized = w->hidden_by_desktop = false;
        }
    }
    need_frame();
}

/* True when the key was a shortcut and should not reach a window.
 *
 * The modifier comes off the key rather than out of kbd_alt(), because by
 * the time a key is read the chord that produced it has usually been let go
 * again. */
static bool handle_shortcut(int key) {
    /* ctrl+f, which is where a hand already goes to look for a word. Ahead
       of the alt test because it is the one chord here that is not one.
     *
     * The control bit is not required, because a bare six already means
     * this: ctrl and a letter is that letter's position in the alphabet,
     * and six is what a keyboard sends for ctrl+f whether or not anything
     * bothered to also say which modifier was down. A serial line sends
     * the byte and no modifiers at all, so requiring the bit would make
     * this work under a hand and not under a test. */
    if (KEY_CODE(key) == 6) {
        if (find_open) find_close();
        else find_start();
        return true;
    }
    if (!(key & KEY_MOD_ALT)) return false;
    int c = KEY_CODE(key);

    /* Anything but another tab ends a walk first, so the chord acts on the
       window the walk left in front. */
    if (c != '\t') cycle_end();

    /* The rest act on the window being used, not the top of the stack,
       which may be put away. */
    if ((key & KEY_MOD_CTRL) && c >= '0' && c <= '9') {
        int slot = c == '0' ? 9 : c-'1';
        if (slot < npins) {
            int win = pin_window(slot);
            if (win < 0) launch(pins[slot]->program);
            else dock_activate(win);
        }
        return true;
    }
    window_t *top = focused_window();
    switch (c) {
    case '\t': cycle_windows(key & KEY_MOD_SHIFT); return true;      /* alt+tab */
    case 'd': case 'D':                            /* alt+d, show the desktop */
        toggle_desktop();
        return true;
    case 'm': case 'M':
        if (top) set_minimized(top, true);
        return true;
    case 'f': case 'F':
        if (top) toggle_maximize(top);
        return true;
    case 'q': case 'Q':
        if (top) wm_close(top);
        return true;
    case 'l': case 'L':                            /* alt+l, lock the screen */
        lock_screen();
        return true;
    case 'n': case 'N':                            /* alt+n, the notices given */
        notices_toggle();
        return true;
    }

    /* Alt with an arrow snaps the front window to that side, which is the
       same thing dragging it there does. */
    if (top) {
        if (c >= '1' && c <= '4') {
            apply_snap(top, (snap_t)(SNAP_TOP_LEFT + c - '1'));
            return true;
        }
        if (c == KEY_LEFT)  { apply_snap(top, SNAP_LEFT);  return true; }
        if (c == KEY_RIGHT) { apply_snap(top, SNAP_RIGHT); return true; }
        if (c == KEY_UP)    { apply_snap(top, SNAP_FULL);  return true; }
        if (c == KEY_DOWN) {
            if (top->snap_zone != SNAP_NONE) restore_place(top);
            else                set_minimized(top, true);
            return true;
        }
    }
    return false;
}

/* Keep the key word compatible with programs comparing it directly
   to a character. Carry Shift separately, sampled when the key arrived. */
static void deliver_key(window_t *top, int c) {
    if (!top) return;
    u32 out = (u32)KEY_CODE(c) | (u32)(c & KEY_MOD_CTRL);
    if (top->owned_by_user) {
        wm_event_t ev = { WM_EV_KEY, 0, 0, (c & KEY_MOD_SHIFT) ? WM_BTN_SHIFT : 0, out };
        wm_push_event(top, &ev);
    } else if (top->on_key) {
        top->on_key(top, (char)KEY_CODE(c));
    }
}

/* One key, as the desktop takes it. False when it says to leave.
 *
 * Escape is taken in turn by whatever the desktop has open -- the find bar,
 * the launcher, a menu, the volume or network panel -- then by the window
 * being used if its program has said it has a use for it, and only then
 * leaves. It used to leave with a menu still open over the desktop, and it
 * never reached a program at all, so Escape in the browser's address bar or
 * the calculator did nothing but end the session. alt+Escape leaves from
 * anywhere, which is how a program that wants Escape cannot trap anybody. */
static bool wm_key(int c) {
    last_touch = timer_ticks();
    /* Locked, every key is the lock's, alt+Escape among them. */
    if (locked) { lock_key(c); return true; }
    if (KEY_CODE(c) == 27) {
        if (c & KEY_MOD_ALT) return false;
        cycle_end();
        if (desk_drag >= 0 || pin_held >= 0 || band_on) {
            band_on = false;
            desk_cancel();
            pin_held = -1;
            return true;
        }
        /* A cancelled resize has only drawn an outline. A title drag
           has already moved the window and may have detached a tile. */
        if (dragging || resizing) {
            if (dragging) {
                dragging->x = drag_start_x;
                dragging->y = drag_start_y;
                if (drag_origin != SNAP_NONE) apply_snap(dragging, drag_origin);
            }
            dragging = resizing = 0;
            held_button = 0;
            snap_preview = SNAP_NONE;
            shake_reset();
            need_frame();
            return true;
        }
        if (find_open)   { find_close(); return true; }
        if (menu_open)   { menu_open = false; need_frame(); return true; }
        if (ctx_open)    { ctx_open = false; need_frame(); return true; }
        if (bt_open) { bt_hide(); need_frame(); return true; }
        if (volume_open) { volume_open = false; volume_drag = false; need_frame(); return true; }
        if (net_open)    { net_open = false; need_frame(); return true; }
        if (notices_open) { notices_toggle(); return true; }
        window_t *top = focused_window();
        if (top && top->wants_escape) { deliver_key(top, c); return true; }
        return false;
    }
    if (volume_open && !volume_drag) {
        if (c == KEY_UP || c == KEY_RIGHT) { volume_adjust(1); return true; }
        if (c == KEY_DOWN || c == KEY_LEFT) { volume_adjust(-1); return true; }
        if (c == 'm' || c == ' ') { volume_mute(); return true; }
    }
    if (handle_shortcut(c)) return true;          /* claimed by the desktop */

    /* Print Screen saves what the screen shows, as it was drawn last: the
       frame is the back buffer. Said on the console (and so the serial
       line), which is where a harness reads it. */
    if (KEY_CODE(c) == KEY_PRINT && (c & KEY_MOD_ALT)) {
        /* With Alt, the front window alone, frame and all. */
        window_t *w = focused_window();
        const char *why = "there is no window in front";
        const char *path = w ? shot_save_rect(w->x, w->y, wm_outer_w(w), wm_outer_h(w), &why) : 0;
        char line[112];
        if (path) {
            kprintf("desktop: the window is saved in %s\n", path);
            const char *name = path;
            for (const char *p = path; *p; p++) if (*p == '/') name = p + 1;
            kformat(line, sizeof(line), "saved %s in pictures", name);
        } else {
            kprintf("desktop: the window was not saved: %s\n", why);
            kformat(line, sizeof(line), "the window was not saved: %s", why);
        }
        notice(line);
        return true;
    }
    if (KEY_CODE(c) == KEY_PRINT) {
        const char *why = "";
        const char *path = shot_save(&why);
        char line[112];
        if (path) {
            kprintf("desktop: the screen is saved in %s\n", path);
            const char *name = path;
            for (const char *p = path; *p; p++) if (*p == '/') name = p + 1;
            kformat(line, sizeof(line), "saved %s in pictures", name);
        } else {
            kprintf("desktop: the screen was not saved: %s\n", why);
            kformat(line, sizeof(line), "the screen was not saved: %s", why);
        }
        notice(line);
        return true;
    }

    /* The find bar has the keyboard while it is up. It is one line in the
       corner rather than a window, so nothing else would give it back. */
    if (find_key(c)) return true;

    /* Typed into the field on the dock. Tried after the chords, so alt and
       tab still walks the stack with the launcher up, and before the
       windows, so a letter does not arrive in the terminal behind it. */
    if (menu_open && menu_key(c)) return true;

    cycle_end();
    deliver_key(focused_window(), c);
    return true;
}

void wm_quit(void) { running = false; input_wake(); }

/* For the self test, which has no mouse: whether anything the pointer can
   hold still names this window, the pointer handler fed by hand, and a
   corner drag started on a window without finding its grip. */
bool wm_test_holds(const window_t *w) {
    return dragging == w || resizing == w || mouse_capture == w;
}

/* Focus, overlays and geometry can change under a stationary pointer.
   Only the focused client gets coordinates. A previous owner gets one
   leave, even when its window was minimised without a mouse move. */
static void update_hover(int mx, int my, u8 buttons) {
    if (buttons || mouse_capture || dragging || resizing) return;
    window_t *target = focused_window();
    if (locked || menu_open || ctx_open || bt_open || net_open || volume_open ||
        notices_open || session_open || find_open || ncyc || !target ||
        !target->owned_by_user || !target->wants_hover) target = 0;
    int lx = -1, ly = -1;
    if (target) {
        bool title;
        button_t b;
        lx = mx - target->x - WM_BORDER;
        ly = my - target->y - WM_TOP;
        if (lx < 0 || ly < 0 || lx >= target->cw || ly >= target->ch ||
            window_at(mx, my, &title, &b) != target || on_grip(target, mx, my))
            target = 0;
    }
    for (int i = 0; i < nwin; i++) {
        window_t *w = stack[i];
        if (!w->wants_hover || !w->owned_by_user) continue;
        bool inside = target == w;
        if (inside == w->hover_inside &&
            (!inside || (lx == w->hover_x && ly == w->hover_y))) continue;
        /* Retry after the owner drains the queue. Leave room for clicks. */
        if ((w->q_head + WM_EVENT_QUEUE - w->q_tail) % WM_EVENT_QUEUE >= WM_EVENT_QUEUE - 3)
            continue;
        w->hover_inside = inside;
        w->hover_x = inside ? lx : -1;
        w->hover_y = inside ? ly : -1;
        wm_event_t ev = { WM_EV_HOVER, w->hover_x, w->hover_y, 0, 0 };
        wm_push_event(w, &ev);
    }
}

void wm_test_pointer(int mx, int my, u8 buttons) {
    handle_mouse(mx, my, buttons);
    last_buttons = buttons;
    update_hover(mx, my, buttons);
}

void wm_test_begin_resize(window_t *w) {
    resizing = w;
    resize_x = w->x; resize_y = w->y;
    resize_dx = resize_dy = 1;
    held_button = 1;
    resize_cw = w->cw;
    resize_ch = w->ch;
}

bool wm_test_maximize(window_t *w) {
    toggle_maximize(w);
    return w->snap_zone == SNAP_FULL;
}

bool wm_test_key(int key) { return wm_key(key); }

void wm_test_poll(void) {
    if (cyc_at >= 0 && (!kbd_alt() || last_buttons)) cycle_end();
}

window_t *wm_test_nth(int n) {
    return n >= 0 && n < nwin ? stack[nwin - 1 - n] : 0;
}

/* The wallpaper as a frame would start from it, into `out`: the copy when
   there is one, drawn when there is not. `fresh` draws it regardless, for the
   self test to compare the two. */
bool wm_test_wallpaper(u32 *out, bool fresh) {
    bool from_copy = false;
    if (fresh) {
        paint_wallpaper();
    } else {
        from_copy = wall_cache && wall_valid;
        draw_wallpaper();
        from_copy = from_copy && wall_valid;
    }
    fb_back_save(out);
    return from_copy;
}

void wm_test_draw_scene(int x, int y, int w, int h, bool clip) {
    /* The test caller asks for an exact crop. Exercise the compositor's
       expanded damage, then put back only the additional scratch pixels. */
    int l = 0, t = 0, r = 0, b = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    u32 *saved = 0;
    if (clip) {
        fb_clip(x, y, w, h);
        fb_clip_get(&x0, &y0, &x1, &y1);
        l = x0; t = y0; r = x1; b = y1;
        glass_bounds(&l, &t, &r, &b);
        if (l != x0 || t != y0 || r != x1 || b != y1) {
            saved = kmalloc((r-l)*(b-t)*sizeof(u32));
            if (saved) {
                fb_clip(l, t, r-l, b-t);
                for (int j=t; j<b; j++) memcpy(saved+(j-t)*(r-l), fb_row(j)+l, (r-l)*4);
            }
        }
    }
    draw_scene();
    fb_unclip();
    if (saved) {
        for (int j=t; j<b; j++) {
            u32 *src = saved+(j-t)*(r-l), *row = fb_row(j);
            if (j < y0 || j >= y1) memcpy(row+l, src, (r-l)*4);
            else {
                memcpy(row+l, src, (x0-l)*4);
                memcpy(row+x1, src+x1-l, (r-x1)*4);
            }
        }
        kfree(saved);
    }
}

bool wm_test_forget_wallpaper(void) {
    bool had = wall_cache && wall_valid;
    wall_valid = false;
    return had;
}

void wm_test_dock(int out[4]) {
    out[0] = dock_x(); out[1] = taskbar_y(); out[2] = dock_w(); out[3] = TASKBAR_H;
}

bool wm_test_asked_mid_frame(int how) {
    int k0 = dmg_x0, k1 = dmg_y0, k2 = dmg_x1, k3 = dmg_y1;
    needs_composite = true;
    frame_is_whole = true;
    mid_frame_probe = how;
    composite();
    bool kept = needs_composite && (how == 1 ? frame_is_whole : dmg_x1 > dmg_x0);
    /* Left as a frame that has yet to be drawn, whole: nothing is lost. */
    needs_composite = true;
    frame_is_whole = true;
    dmg_x0 = k0; dmg_y0 = k1; dmg_x1 = k2; dmg_y1 = k3;
    return kept;
}

bool wm_test_damage(int x, int y, int w, int h, int out[4]) {
    int k0 = dmg_x0, k1 = dmg_y0, k2 = dmg_x1, k3 = dmg_y1;
    dmg_x0 = dmg_y0 = dmg_x1 = dmg_y1 = 0;
    damage(x, y, w, h);
    out[0] = dmg_x0; out[1] = dmg_y0; out[2] = dmg_x1; out[3] = dmg_y1;
    bool kept = dmg_x1 > dmg_x0;
    dmg_x0 = k0; dmg_y0 = k1; dmg_x1 = k2; dmg_y1 = k3;
    return kept;
}

int wm_test_chip_at(int x) { return dock_at(x, taskbar_y() + TASKBAR_H / 2).win; }
/* Exercise compact pages without changing the user's resolution. */
bool wm_test_dock_pages(int width) {
    dock_row row;
    int seen = 0;
    for (int p = 0; p < DOCK_SLOTS; p++) {
        dock_layout(&row, 0, width, p);
        int right = 0;
        for (int i = row.first; i < row.end; i++) {
            dock_slot slot = row.slots[i];
            if (slot.x < right || slot.w < 24 || slot.x+slot.w > width) return false;
            right = slot.x+slot.w;
            if (slot.win >= 0) seen |= 1 << slot.win;
        }
        if (row.more >= 0 && (right > row.more || row.more+26 > width)) return false;
        if (p+1 == row.pages) break;
    }
    return seen == (1 << nwin)-1;
}
int wm_test_chips_x(void) { return taskbar_chips_x(); }
bool wm_test_find_open(void) { return find_open; }
window_t *wm_test_find_last(int *local) { if (local) *local = find_last_local; return find_last_win; }

/* --- the pointer on its own ------------------------------------------------
 *
 * Every move of the mouse drew the whole desktop -- wallpaper, every window,
 * the dock -- to put a twelve pixel arrow somewhere else, and sent the whole
 * screen to be compared. Most moves change nothing but the arrow: over a
 * window's contents the program hears the move and draws its own hover, and
 * over bare desktop nothing is hovering. Those put back what the arrow
 * covered, keep what it now covers, draw it and send the two patches.
 *
 * Anywhere the desktop itself draws something for the pointer -- a title
 * bar's buttons, a window's border, the icons, the dock, a menu, a panel --
 * and during anything the pointer is doing -- a drag, a resize, a capture,
 * the selection band, alt+tab -- the move goes the whole way as before. So
 * does any move while a frame is already wanted. The zones are wider than
 * the things in them on purpose: a patch left drawn for a hover that ended
 * would be wrong until the next frame, and a whole frame is only slower. */
/* The top of the band the dock's hover is drawn in: its shadow, or where it
   rises from when it is away. Below this, whatever is under the pointer, the
   dock is on top of it -- a maximised window is under the dock when it comes
   back, and the point on the dock is inside that window's contents. */
static int dock_zone_top(void) {
    int a = taskbar_y() - 12, b = panel_rest_y() - SHADOW - 40;
    return a < b ? a : b;
}

static bool pointer_is_quiet_at(int mx, int my) {
    /* First, before any window: a window under the dock is not what the
       pointer is over. Tested after the windows, a move along the dock over
       a maximised window counted as quiet and its hover was never drawn. */
    if (my >= dock_zone_top()) return false;
    bool on_title;
    button_t btn;
    window_t *w = window_at(mx, my, &on_title, &btn);
    if (w) {
        int cx = w->x + WM_BORDER, cy = w->y + WM_TOP;
        return !on_title && btn == BTN_NONE &&
               mx >= cx && mx < cx + w->cw && my >= cy && my < cy + w->ch;
    }
    if (desk_icon_at(mx, my) >= 0 || mx < wm_icons_right() + 16) return false;          /* the icons */
    if (my >= panel_rest_y() - SHADOW - 40) return false;   /* the dock, and where it rises from */
    return true;
}

static bool desktop_is_still(void) {
    return under_kept && desk_drag < 0 && !needs_composite && !dragging && !resizing && !mouse_capture
        && !band_on && !menu_open && !ctx_open && !volume_open && !bt_open && !net_open
        && !notices_open && !find_open && cyc_at < 0;
}

/* The same, but with a menu allowed open: a move over one is drawn as that
   menu (hover_zone_at). The panels with a hover of their own still are not. */
static bool desktop_is_steady(void) {
    return under_kept && desk_drag < 0 && !needs_composite && !dragging && !resizing && !mouse_capture
        && !band_on && !volume_open && !bt_open && !net_open && !notices_open && !find_open && cyc_at < 0;
}

/* What a pointer at mx, my draws for being there, as a rectangle holding all
 * of it, into z[4] as x, y, w, h: empty where nothing is drawn for it.
 *
 * A move that was not quiet drew the whole desktop, and most such moves are
 * across a title bar's buttons, along the dock or down the icons, each of
 * which draws its hover inside itself. Such a move draws where the pointer
 * was and where it is -- the title bar, the icon column, the dock, the open
 * menu -- and nothing else; anything drawn for the pointer outside these
 * would go stale, and a place not listed here is false, which is a whole
 * frame as before. The menus' own hover animations damage their menus
 * already. */
static bool hover_zone_at(int mx, int my, int z[4]) {
    z[0] = z[1] = z[2] = z[3] = 0;
    if (ctx_open && mx >= ctx_x - 14 && mx < ctx_x + CTX_W + 14
                 && my >= ctx_y - 14 && my < ctx_y + CTX_H + 14) {
        z[0] = ctx_x - 14; z[1] = ctx_y - 14; z[2] = CTX_W + 28; z[3] = CTX_H + 28;
        return true;
    }
    if (menu_open && mx >= menu_x - 14 && mx < menu_x + MENU_W + 14
                  && my >= menu_y - 14 && my < menu_y + menu_full_h() + 14) {
        z[0] = menu_x - 14; z[1] = menu_y - 14; z[2] = MENU_W + 28; z[3] = menu_full_h() + 28;
        return true;
    }
    int top = dock_zone_top();
    if (my >= top) {                        /* the dock, over whatever is under it */
        z[0] = 0; z[1] = top; z[2] = (int)fb_width(); z[3] = (int)fb_height() - top;
        return true;
    }
    if (pointer_is_quiet_at(mx, my)) return true;
    bool on_title;
    button_t btn;
    window_t *w = window_at(mx, my, &on_title, &btn);
    if (w) {
        /* The title bar, where the buttons are; a border draws nothing. */
        if (on_title || btn != BTN_NONE) {
            z[0] = w->x; z[1] = w->y; z[2] = wm_outer_w(w); z[3] = WM_TOP;
        }
        return true;
    }
    int icon = desk_icon_at(mx, my);
    if (icon >= 0) {
        desk_icon_rect(icon, z, z+1, z+2, z+3);
        z[0] -= 16; z[1] -= 12; z[2] += 32; z[3] += 24;
        return true;
    }
    if (mx < wm_icons_right() + 16) {       /* the icons, from the top down */
        z[0] = 0; z[1] = 0; z[2] = ICON_LEFT + ICON_CELL_W + 16;
        z[3] = ICON_TOP + DESK_N * ICON_CELL_H + 16;
        return true;
    }
    return false;
}

/* What the dock shows that nothing announces: the clock, and whether there is
   a link and an address. Kept from the last look, so the once a second pass
   draws a frame only when one of them has changed. */
static bool dock_changed(void) {
    static char seen_clock[24];
    static int seen_net = -1;
    char clock[24];
    clock_text(clock, sizeof(clock));
    int net = (netdev_up() ? 1 : 0) | (net_ip() != 0 ? 2 : 0);
    if (net == seen_net && strcmp(clock, seen_clock) == 0) return false;
    seen_net = net;
    memcpy(seen_clock, clock, sizeof(clock));
    return true;
}

static void move_pointer_only(void) {
    int ox = under_x, oy = under_y;
    put_back_under();
    keep_under(last_mx, last_my);
    draw_cursor(last_mx, last_my);
    fb_flush_rect((u32)ox, (u32)oy, CUR_W, CUR_H);
    fb_flush_rect((u32)last_mx, (u32)last_my, CUR_W, CUR_H);
    pointer_only_moves++;
}

/* How long the loop may sleep with nothing to draw.
 *
 * It looked every tick, a hundred passes a second of a desktop nobody was
 * touching, for the few things it reads by the clock: the theme file four
 * times a second and the dock's clock and network once. It sleeps until the
 * next of those now, woken sooner by a key, the pointer (input_wake) or a
 * program asking for a frame (need_frame, wm_mark_dirty). Anything moving
 * -- an animation, a drag, alt+tab waiting for alt to come up, a moving
 * wallpaper, an open menu or panel -- still takes a tick. */
static u32 idle_ms(void) {
    bool moving = wallpaper_moves(theme()->wallpaper) && covering_index() < 0;
    if (moving || still_moving(panel_since, PANEL_MS) || menu_open || ctx_open
        || volume_open || bt_open || net_open || notices_open || find_open || cyc_at >= 0 || dragging
        || resizing || mouse_capture || band_on || volume_drag || held_button)
        return 1;
    u64 hz = timer_hz(), now = timer_ticks();
    u64 next = last_theme_check + hz / 4 + 1;
    if (vmfit_ready() && last_host_check + hz / 20 < next)
        next = last_host_check + hz / 20;
    if (last_dock_look + hz < next) next = last_dock_look + hz;
    if (notice_until && notice_until < next) next = notice_until;   /* when it goes */
    u64 left = next > now ? next - now : 1;
    return (u32)(left * 1000 / hz);
}

void wm_run(void) {
    if (!fb_active()) { kprintf("the desktop needs a framebuffer\n"); return; }

    theme_init();
    read_pins();
    desk_cancel();
    if (vfs_read("/cfg/desktop.pos", (char *)&desk_layout, sizeof(desk_layout)) != (int)sizeof(desk_layout))
        desk_layout.moved = 0;

    /* Before anything is applied, so there is something to go back to. */
    sound_set_volume((u32)theme()->volume);
    if (!boot_w) { boot_w = fb_width(); boot_h = fb_height(); }
    apply_screen_size();

    fbcon_hold(true);           /* the screen is the desktop's now (fbcon.h) */

    /* Started with a password nobody has given yet: it opens locked. */
    if (!wm_session_open()) lock_screen();
    running = true;
    menu_open = false;
    mouse_set_autodraw(false);          /* the manager draws the pointer */
    last_mx = mouse_x();
    last_my = mouse_y();
    last_buttons = mouse_buttons();
    last_touch = timer_ticks();
    need_frame();
    last_theme_check = timer_ticks();
    theme_t applied = *theme();

    while (running) {
        passes++;

        /* Every change of the buttons first, in the order they happened and
           at the position each happened at.
         *
         * Reading the state below is not enough on its own. One pass of this
           loop ends in compositing the whole screen, and a press and a
           release that both happen inside one of them read as no change at
           all: the buttons were up before and they are up now. That is a
           click on a busy desktop doing nothing, with nothing to say why,
           and it is what a swatch clicked three times running with no effect
           turned out to be. */
        mouse_edge_t edge;
        while (mouse_take_edge(&edge)) {
            last_mx = edge.x; last_my = edge.y;
            handle_mouse(edge.x, edge.y, edge.buttons);
            last_buttons = edge.buttons;
            need_frame();
        }

        int mx = mouse_x(), my = mouse_y();
        u8 buttons = mouse_buttons();

        if (mx != last_mx || my != last_my || buttons != last_buttons) {
            int ox = last_mx, oy = last_my;
            bool same_buttons = buttons == last_buttons;
            last_mx = mx; last_my = my;
            handle_mouse(mx, my, buttons);
            last_buttons = buttons;
            /* After handle_mouse, which may itself have asked for a frame. */
            int za[4], zb[4];
            if (same_buttons && desktop_is_still() &&
                pointer_is_quiet_at(ox, oy) && pointer_is_quiet_at(mx, my)) {
                move_pointer_only();
            } else if (same_buttons && desktop_is_steady() &&
                       hover_zone_at(ox, oy, za) && hover_zone_at(mx, my, zb)) {
                /* What draws something for the pointer where it was and
                   where it is, and nothing else; the frame puts the pointer
                   back on by itself. Neither of them drawing anything is a
                   move of the pointer alone. */
                if (za[2] > 0) need_frame_in(za[0], za[1], za[2], za[3]);
                if (zb[2] > 0) need_frame_in(zb[0], zb[1], zb[2], zb[3]);
                if (!needs_composite) move_pointer_only();
                else hover_frames++;
            } else {
                need_frame();
            }
        }

        /* Asked every pass rather than only when the mouse moves: what the
           panel should be doing also changes when a window is maximised,
           closed or put away, and none of those touch the pointer. */
        panel_update(last_my);
        update_hover(mx, my, buttons);

        /* The wheel goes to whatever is under the pointer rather than to
           whatever has focus. Pointing at a list and turning the wheel is
           one gesture, and every desktop that makes you click first is
           wrong about it. */
        i32 wheel = mouse_take_scroll();
        if (wheel) last_touch = timer_ticks();
        /* Consume wheel events on the lock screen and over tray panels
           before they can scroll an application behind the overlay. */
        if (locked) wheel = 0;
        if (wheel && bt_open && tray_hit(bt_panel(),last_mx,last_my)) wheel=0;
        if (wheel && net_open) {
            int x, y;
            net_panel_rect(&x, &y);
            if (tray_hit((tray_rect){x, y, NETPOP_W, NETPOP_H}, last_mx, last_my)) wheel = 0;
        }
        if (wheel && !menu_open && !ctx_open &&
            last_my >= taskbar_y() && last_my < taskbar_y()+TASKBAR_H &&
            last_mx >= taskbar_chips_x() && last_mx < taskbar_chips_end()) {
            turn_dock(wheel < 0);
            if (pin_held >= 0) pin_moved = true;
        } else if (wheel && (on_volume_button(last_mx, last_my)
                   || (volume_open && tray_hit(volume_panel(), last_mx, last_my)))) {
            if (!volume_drag) volume_adjust(-wheel);
        } else if (wheel) {
            bool on_title = false;
            button_t btn = BTN_NONE;
            window_t *over = window_at(last_mx, last_my, &on_title, &btn);
            if (over && over->owned_by_user) {
                wm_event_t ev = { WM_EV_SCROLL,
                                  last_mx - (over->x + WM_BORDER),
                                  wheel, 0, 0 };
                wm_push_event(over, &ev);
            }
        }

        /* An alt+tab walk ends when alt is let go -- or when a button goes
           down, which is somebody choosing a window another way. */
        if (cyc_at >= 0 && (!kbd_alt() || last_buttons)) cycle_end();

        /* Every key that is waiting, not one a pass. One pass ends in a
           whole composite, so taking one key each time handed typing to a
           program no faster than the desktop drew frames: a name typed into
           a field arrived over a second or two, a letter at a time. */
        bool leave = false;
        for (int c; !leave && (c = kbd_trygetchar()) >= 0; )
            leave = !wm_key(c);
        if (leave) break;

        /* The settings window writes a file; this is what notices. Four
           times a second is well under what a person can perceive as lag
           and is a 512 byte read. */
        if (timer_ticks() - last_theme_check > timer_hz() / 4) {
            last_theme_check = timer_ticks();
            /* Reading /sys/time can load the new theme first. Compare
               with the state this compositor has actually applied. */
            theme_reload();
            const theme_t *t = theme();
            bool size_changed = applied.want_w != t->want_w || applied.want_h != t->want_h;
            if (trial_owner || trial_restore) trial_poll(size_changed);
            else if (size_changed) apply_screen_size();
            if (memcmp(&applied, t, sizeof(applied))) {
                if (applied.title_h != t->title_h || applied.border != t->border ||
                    applied.dock_h != t->dock_h || applied.dock_gap != t->dock_gap ||
                    applied.dock_hide != t->dock_hide) screen_changed();
                applied = *t;
                need_frame();
            }
            wall_pic_look();
        }
        /* Resize events should not wait on the settings file poll. */
        if (timer_ticks() - last_host_check >= timer_hz() / (vmfit_ready() ? 20 : 4)) {
            last_host_check = timer_ticks();
            vmfit_poll(fit_guest);
        }

        /* Locked by itself after the knob's minutes with nobody there.
           Sound playing counts as somebody there: a film or an album runs
           for an hour without a key, and nothing else here can say that a
           person is watching. The loop wakes at least once a second (the
           dock's clock, idle_ms), which is as near as this needs to be. */
        if (sound_queued()) last_touch = timer_ticks();
        if (theme()->lock_after > 0 && !locked
            && timer_ticks() - last_touch >= (u64)theme()->lock_after * 60 * timer_hz())
            lock_screen();

        /* A window that has redrawn needs its contents drawn again, not the
           desktop: what a program commits is its surface, and its frame,
           shadow and title are the desktop's and have not changed. A
           program's commit used to ask for the whole screen instead
           (winsrv_commit), so this was never the frame anyone saw. */
        for (int i = 0; i < nwin; i++) {
            window_t *w = stack[i];
            if (!w->dirty) continue;
            /* Not on the screen, so there is nothing to draw: it is drawn as
               it is when it comes back. This asked for a whole frame, and a
               terminal put away went on blinking its cursor into one twice a
               second. */
            if (w->minimized) { w->dirty = false; w->dirty_x0 = w->dirty_x1 = 0; continue; }
            if (w->dirty_x1 > w->dirty_x0)           /* only part of it (win_commit_rect) */
                need_frame_in(w->x + WM_BORDER + w->dirty_x0, w->y + WM_TOP + w->dirty_y0,
                              w->dirty_x1 - w->dirty_x0, w->dirty_y1 - w->dirty_y0);
            else
                need_frame_in(w->x + WM_BORDER, w->y + WM_TOP, w->cw, w->ch);
        }

        /* The dock's clock and network icon change without anything saying
           so, and the network panel shows more of the same, so they are
           looked at once a second. This drew the whole desktop every second,
           to show a clock that moves once a minute -- and that frame also
           tidied away, within the second, anything a quicker path had drawn
           wrong. A wallpaper that moves needs a frame far more often, but
           only while it is the one on. */
        bool moving = wallpaper_moves(theme()->wallpaper) && covering_index() < 0;
        u64 every = moving ? timer_hz() / 12 : timer_hz();
        if (!every) every = 1;
        if (timer_ticks() - last_dock_look >= every) {
            last_dock_look = timer_ticks();
            bt_view current;
            bool changed=bt_open && bt_snapshot(&current,bt_index) && memcmp(&current,&bt_seen,sizeof current);
            if (moving || changed || net_open || dock_changed()) need_frame();
            day_note();
            alarms_look();
        }

        if (still_moving(panel_since, PANEL_MS)) panel_frame();

        if (notice_until && timer_ticks() >= notice_until) {
            notice_damage();
            notice_until = 0;
        }

        /* Anything mid transition wants the next frame. This is the only
           thing driving an animation: no timer of its own, no frame count,
           and nothing to switch off when it finishes. */
        if (ctx_open && (still_moving(ctx_since, MENU_MS)
                         || still_moving(ctx_hover_since, HOVER_MS))) {
            need_frame_in(ctx_x - 14, ctx_y - 14, CTX_W + 28, CTX_H + 28);
        }

        /* The pointer is not in these any more: a frame that draws only
           its damage puts the pointer back on and sends it by itself. */
        if (menu_open && (still_moving(menu_since, MENU_MS)
                          || still_moving(menu_hover_since, HOVER_MS))) {
            need_frame_in(menu_x - 14, menu_y - 14,
                          MENU_W + 28, menu_full_h() + 28);
        }

        if (needs_composite) {
            composite();                    /* which takes the request first */
        } else {
            /* Nothing to draw and nothing moved, so stop asking. This loop
               used to poll the mouse as fast as the processor would go,
               which on a laptop is a warm one for a desktop sitting still.
               Every reason to do another pass is the next tick, a key or
               the mouse, and this waits for the first of them -- blocked
               rather than halted, since a halt kept the kernel lock and no
               program on another processor could reach the window server
               until the desktop's own processor was interrupted. */
            input_wait(idle_ms());
        }
    }

    vmfit_close();
    while (nwin > 0) wm_close(stack[nwin - 1]);
    if (trial_restore) trial_poll(false);
    running = false;
    menu_open = false;
    ctx_open = false;
    /* The find bar and the network panel as well: left open, they were
       back on the next `desktop` as if nothing had happened. */
    if (find_open) find_close();
    net_open = false;
    bt_hide();
    notices_open = false;
    cyc_at = -1;
    ncyc = 0;
    band_on = false;
    desk_sel = 0;
    dragging = resizing = mouse_capture = 0;
    held_button = 0;
    volume_open = false;
    volume_drag = false;
    panel_shown = true;
    panel_since = 0;
    snap_preview = SNAP_NONE;
    shake_reset();
    mouse_set_autodraw(true);
    fbcon_hold(false);
}
