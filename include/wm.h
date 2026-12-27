#pragma once
#include "types.h"

#define WM_MAX_WINDOWS 8

/* How tall the title bar is, and how wide the frame around a window.
 *
 * Both were constants. Twenty pixels was what a bar is when the buttons in
 * it are sixteen, and four pixels of frame was a band of window colour all
 * the way round whatever the program had drawn -- which is why every
 * window looked like a picture in a mount. The current answers are
 * thirty two and one, and the point is that they are answers rather than
 * facts: somebody may want a bar with more room in it or a hairline of a
 * different weight, and there is no reason a desktop should have one
 * person's taste compiled into it.
 *
 * They stay macros so the forty places that use them do not each have to
 * change, and so that none of them can hold a copy of a number the
 * settings window is about to move. */
int wm_title_h(void);
int wm_border(void);

#define WM_TITLE_H     wm_title_h()
#define WM_BORDER      wm_border()

/* How far the client area sits below the top of the window: the frame's
   edge and then the title bar. Named, because a dozen places need it and
   every one of them used to add the two up for itself, which is fine until
   the frame stops being one pixel. */
#define WM_TOP         (WM_BORDER + WM_TITLE_H)

typedef struct window window_t;

/* Keep placement independent of surface dimensions. A user program can
   still be drawing at its previous size when the display changes again. */
typedef enum {
    SNAP_NONE = 0, SNAP_LEFT, SNAP_RIGHT, SNAP_FULL,
    SNAP_TOP_LEFT, SNAP_TOP_RIGHT, SNAP_BOTTOM_LEFT, SNAP_BOTTOM_RIGHT
} snap_t;

/* What a window hands to whoever owns it. Fixed layout: a ring 3 program
   reads these straight out of a buffer the kernel filled in. */
#define WM_EV_NONE   0
#define WM_EV_MOUSE  1
#define WM_EV_KEY    2
#define WM_EV_CLOSE  3
/* The window is a different size now. x and y carry the new content size,
   and whatever the program had drawn is gone. */
#define WM_EV_RESIZE 4
/* The wheel turned over this window. y carries the steps, positive
   downward; x and buttons are where the pointer was. */
#define WM_EV_SCROLL 5
/* Somebody is looking for something. What they are looking for does not fit
   in an event -- it is a word, and this carries four numbers -- so the
   window asks for it with wm_find_query when this arrives. `y` is which
   match to go to, counting from nought, so pressing return again walks
   through them. */
#define WM_EV_FIND   6
#define WM_EV_HOVER  7

typedef struct {
    u32 type;
    i32 x, y;
    u32 buttons;
    u32 key;
} wm_event_t;

/* What `buttons` holds, the bits a program knows as WIN_BTN_* (abicheck
   compares them): the mouse's three buttons, and on the event that starts a
   press, DOWN with the modifiers held as it began. */
#define WM_BTN_LEFT   0x01
#define WM_BTN_RIGHT  0x02
#define WM_BTN_MIDDLE 0x04
#define WM_BTN_CTRL   0x10
#define WM_BTN_SHIFT  0x20
#define WM_BTN_DOWN   0x80

#define WM_EVENT_QUEUE 32

/* Buttons are the raw PS/2 bitmask: bit 0 left, bit 1 right. */
typedef void (*wm_mouse_fn)(window_t *w, int x, int y, u8 buttons, bool just_pressed);
typedef void (*wm_key_fn)(window_t *w, char c);

/* What a window is showing, as words.
 *
 * A window is a rectangle of pixels and nothing else, so the desktop cannot
 * read what is on one: there is no text in a picture of text. A program
 * that wants to be searchable therefore says what it is showing, and this
 * is where that is kept.
 *
 * Four kilobytes of it, which is a screenful of a terminal or the visible
 * part of a page rather than the whole of either. A find that looked
 * through everything a program holds would answer about things nobody can
 * see, and the question being asked is about what is on the screen. */
#define WM_TEXT_MAX 4096

struct window {
    int   x, y;               /* outer top-left, including the title bar */
    int   cw, ch;             /* content size */
    char  title[32];
    /* The program that opened it, so the taskbar can tell that the window
       in front is the app whose icon is pinned two inches to the left. A
       window the kernel opened for itself has none. */
    char  app[32];
    u32  *canvas;             /* cw * ch pixels, owned by the window */
    bool  open;
    bool  dirty;              /* content changed since the last composite */
    /* Which part of the content, in the surface's own pixels, x0 to x1 and
       y0 to y1; empty means all of it (wm_mark_dirty). */
    int   dirty_x0, dirty_y0, dirty_x1, dirty_y1;
    wm_mouse_fn on_mouse;
    wm_key_fn   on_key;
    void (*on_close)(window_t *w);   /* lets an app drop its handle */
    void *data;

    /* Events waiting for the program that owns this window. Only used when
       the owner is outside the kernel; in-kernel windows use the callbacks. */
    wm_event_t queue[WM_EVENT_QUEUE];
    u32  q_head, q_tail;

    /* The buttons carried by the last two mouse events pushed, which is how
       a pointer that only moved is told apart from one that also did
       something. See wm_push_event. */
    u32  q_last_buttons, q_prev_buttons;
    bool owned_by_user;

    /* Set by the owner. A window nobody has said can be resized is left
       alone by the edges, the corner grip and the maximise button. */
    bool resizable;

    /* Set by the owner too: this program has a use for Escape (cancelling
       an edit, clearing a field), so a plain Escape goes to it rather than
       out of the desktop. alt+Escape leaves either way. */
    bool wants_escape;
    bool wants_hover, hover_inside;
    int hover_x, hover_y;

    /* A size the desktop has asked for but the program has not taken up.
       The swap cannot happen when the desktop decides it, because the
       program may be part way through drawing into the surface at that
       moment; it happens instead the next time the program calls in, when
       by definition it is not. Zero when there is nothing pending. */
    int  want_cw, want_ch;

    /* What this window is showing, as the program describes it. Empty for
       a window whose program has never said, which is most of them and is
       why find says which windows it looked at. */
    char text[WM_TEXT_MAX];
    int  textlen;

    /* Where it was before it was maximised or snapped, so it has somewhere
       to go back to. */
    bool minimized, hidden_by_desktop;
    bool constrained;   /* restore_* holds a free window before a temporary display shrink */
    snap_t snap_zone;
    int  restore_x, restore_y, restore_cw, restore_ch;
};

/* What a program says it is showing, for find to look through. */
void wm_set_text(window_t *w, const char *s, int len);

/* And what is being looked for, for a program that has just been told. */
int  wm_find_query(char *out, int cap);

window_t *wm_create_on(const char *title, int x, int y, int cw, int ch, u32 *canvas);
window_t *wm_create(const char *title, int x, int y, int cw, int ch);
void wm_close(window_t *w);
int wm_display_trial(window_t *owner, int width, int height);
void wm_invalidate(window_t *w);
/* Part of a window's content changed: x, y, w, h in its surface. The
   desktop's next pass draws that much of the screen and nothing more. */
void wm_mark_dirty(window_t *w, int x, int y, int cw, int ch);
void wm_raise(window_t *w);

/* Changes a window's size. Works for both kinds: the kernel's own windows
   own their pixels, and a program's are the window server's to replace. */
bool wm_resize(window_t *w, int cw, int ch);

/* For the self test only, which has no mouse. wm_test_holds: whether a drag,
   resize or capture still names this window. wm_test_pointer: one pointer
   event, as the desktop loop would hand it over. wm_test_begin_resize: a
   corner drag under way on this window. wm_test_maximize: the maximise
   button, answering whether the window says it is now maximised. */
bool wm_test_holds(const window_t *w);
/* The dock's clock as it would read at a moment (seconds since 1970). */
void wm_test_clock_text(i64 utc, char *out, u32 cap);
void wm_test_pointer(int mx, int my, u8 buttons);
void wm_test_begin_resize(window_t *w);
bool wm_test_maximize(window_t *w);

/* wm_test_key: one key as the desktop takes it, answering false when the
   key says to leave the desktop. wm_test_poll: what the desktop does on
   every pass whatever the input (an alt+tab walk ends when alt is let go).
   wm_test_nth: the window n from the front of the stack. wm_test_chip_at:
   which dock button is at x, or -1; wm_test_chips_x: where the first one
   starts. wm_test_find_open: whether the find bar is up. */
/* What drawing the desktop's frames has cost, for /sys/screen. */
u32  wm_draws(void);
u32  wm_draw_mcycles(void);
u32  wm_pointer_only_moves(void);   /* moves that redrew only the pointer */
u32  wm_partial_draws(void);        /* frames that drew only what changed */
u32  wm_hover_frames(void);         /* pointer moves drawn as their hover zones only */

/* For the self test. wm_test_draw_scene draws a frame's scene without the
   pointer, the whole of it or only inside x, y, w, h, as a frame drawing only
   its damage does; wm_test_damage says what damage() keeps of a rectangle,
   into out[4] as x0, y0, x1, y1, and false when it keeps nothing. */
void wm_test_draw_scene(int x, int y, int w, int h, bool clip);
/* Drops the kept wallpaper, so the next frame paints it; says whether there
   was one. And where the dock is, as x, y, w, h. */
bool wm_test_forget_wallpaper(void);
void wm_test_dock(int out[4]);
bool wm_test_damage(int x, int y, int w, int h, int out[4]);
/* A frame drawn with a request for the next made part way through it, as a
   program's commit can when a tick hands it the processor mid-frame: the
   whole screen (how 1) or a rectangle (2). Says whether the request was
   still waiting when the frame ended. */
bool wm_test_asked_mid_frame(int how);

/* wm_test_wallpaper: the wallpaper a frame starts from (the cached copy when
   there is one), or drawn afresh, saved into a width * height buffer; true
   when it came from a copy that was already there. */
bool wm_test_wallpaper(u32 *out, bool fresh);
bool wm_test_key(int key);
void wm_test_poll(void);
window_t *wm_test_nth(int n);
int  wm_test_chip_at(int x);
int  wm_test_chips_x(void);
bool wm_test_dock_pages(int width);
bool wm_test_find_open(void);
/* Where the find bar last took a match: the window, and which of its
   matches (*local). */
window_t *wm_test_find_last(int *local);

/* Runs the desktop until the user leaves it. */
void wm_run(void);
void wm_quit(void);
bool wm_active(void);

/* A line shown above the dock for a few seconds, and on the console: false
   when the desktop is not running. */
bool wm_notice(const char *text);

/* The screen lock (wm.c): whether a password opens it, as /cfg/lock has it
   ("SALT HEX", SHA-256 over the salt and the password; true for any with no
   file), and whether it is up. */
bool wm_lock_matches(const char *typed);
bool wm_locked(void);
/* Whether a password is set; whether it has been given since the machine
   started (or there is none), which the desktop opens locked without and
   the console asks for; and that it has been, from the console. */
bool wm_password_set(void);
bool wm_session_open(void);
void wm_session_begin(void);
/* For the self test: the calendar's note in buf for a date, as the desktop
   says it ("today: NOTE"), or false. */
bool wm_test_day_note(const char *buf, u32 y, u32 m, u32 d, char *out, int cap);
/* And the alarm in buf for hour:minute ("alarm: TEXT"), or false. */
bool wm_test_alarm(const char *buf, int hour, int minute, char *out, int cap);
/* The calendar's note for that date: the part that begins with that time, as
   "calendar: HH:MM WORDS", or false. */
bool wm_test_calendar_due(const char *buf, u32 y, u32 m, u32 d, int hour, int minute, char *out, int cap);

void wm_push_event(window_t *w, const wm_event_t *ev);
bool wm_pop_event(window_t *w, wm_event_t *out);

/* Whether anything is queued for a window. A program waiting for its window
   sleeps on the window record itself, and pushing an event wakes it. */
bool wm_has_event(const window_t *w);

int  wm_outer_w(const window_t *w);
int  wm_outer_h(const window_t *w);

/* Where the desktop's icon column ends, so a window opening for the first
   time does not land on top of it. The icons are the one thing on the
   desktop that is there to be looked at when nothing is running, and every
   window used to open over them. */
int  wm_icons_right(void);

/* The height a window has to live in: the screen, less the panel when the
   panel is resting on the bottom of it. */
int  wm_work_height(void);

/* Whether a window on the screen already has its corner within a few pixels
   of (x, y), so a new one would open exactly over it. */
bool wm_corner_taken(int x, int y);
