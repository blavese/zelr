/* Settings, running in ring 3.
 *
 * This program cannot reach into the window manager and has no way to ask
 * it for anything. What it can do is write a file. The window manager
 * re-reads that file four times a second, and every program built on ui.h
 * reads it at startup, so a choice made here shows up on the desktop behind
 * this window almost immediately without either side knowing anything about
 * the other beyond the format.
 *
 * The file is plain "key value" text on purpose: everything this window does
 * can also be done with the shell's write command, and a settings program
 * that is the only way to change a setting is a settings program you cannot
 * fix when it breaks.
 *
 * --- and it no longer knows what the settings are -------------------------
 *
 * It used to. There was a variable here per setting, a default here per
 * setting, a line in save() per setting and a control per setting, and the
 * comments this file grew are the record of what that cost: a default
 * written twice where the second copy was the one that ran; a key the
 * kernel knew about and this did not, which this deleted from the machine
 * every time it saved; a control that wrote a key nothing parsed.
 *
 * The list lives in kernel/theme.c now and arrives through /sys/settings
 * with a range and a default for each entry. The pages below arrange them
 * and give some of them a better control than a slider, and the Everything
 * page offers all of them whether anybody has arranged them or not. A
 * setting added to the kernel appears in this window without this file
 * being touched.
 */
#include "zelr.h"
#include "ui.h"
#include "zones.h"
#include "sha256.h"

#define CFG "/zelr.cfg"
#define SIDEBAR_W 160

/* --- the list of settings, as the kernel describes it --------------------- */

#define MAX_KNOBS 48

typedef struct {
    char key[20];
    char label[26];
    int  value, lo, hi, def;
} knob;

static knob knobs[MAX_KNOBS];
static int  nknobs;

/* The palette, which is not a list of numbers with ranges and so is not in
   that list. `custom` says how much of it this window is responsible for:
   nothing, the accent alone, or the whole thing. */
static u32 accent, ground, surface_c, ink;
static int light = 1, look = 2, preset = 1, custom = 0;

static int saved_at, save_failed;
static int reset_at;
static int dirty, last_write;

static const char *const PRESET_NAMES[UI_PRESETS] = {
    "Teal", "Indigo", "Amber", "Rose", "Slate", "Lime"
};

#define N_WALLPAPERS 13
#define WALLPAPER_COLS 4
static const char *const WALLPAPERS[N_WALLPAPERS] = {
    "Plain", "Grid", "Dots", "Gradient", "Stars", "Waves", "Weave",
    "Aurora", "Rain", "Orbs", "Pulse", "Bloom", "Lake"
};

static const char *const HIDE_NAMES[3] = {
    "Never", "When a window needs the room", "Always"
};

/* The sizes offered. Every one is only offered where the mode is this
   kernel's to set, and the card is asked rather than assumed: one it will
   not take leaves the screen exactly as it was. */
static const struct { int w, h; const char *name; } MODES[] = {
    {0, 0, "Auto fit"},
    {  800,  600, "800x600" },
    { 1024,  768, "1024x768" },
    { 1280,  720, "1280x720" },
    { 1280, 1024, "1280x1024" },
    { 1440,  900, "1440x900" },
    { 1600,  900, "1600x900" },
    { 1920, 1080, "1920x1080" },
    { 1920, 1200, "1920x1200" },
    { 2560, 1440, "2560x1440" },
    { 2560, 1080, "2560x1080" },
    { 1080, 1920, "1080x1920" },
};
#define N_MODES ((int)(sizeof(MODES) / sizeof(MODES[0])))
#define MODE_COLS 3

static const char *const PAGES[] = {
    "Colours", "Dock", "Windows", "Desktop", "Behaviour",
    "Screen", "Time", "Wireless", "Everything", "The file", "System", "Storage",
    "Lock", "Sound", "Network", "About"
};
#define N_PAGES 16
static int page = 0;
static int scroll;              /* the Everything page, which is long */

/* The zone the clock is shown in, as the file says ("zone Europe/Paris"),
   or empty when the file names none and the machine is in UTC. Read from
   the file this window writes rather than from /sys/time, so a choice made
   here is not taken back by a look at the kernel before it has read it. */
static char zone_in_use[40];

/* --- reading and writing -------------------------------------------------- */

static void copy_into(char *dst, int cap, const char *src, int n) {
    int i = 0;
    for (; i < n && i < cap - 1 && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
}

static int word(const char *b, int i, int n, char *out, int cap) {
    while (i < n && (b[i] == ' ' || b[i] == '\t')) i++;
    int s = i;
    while (i < n && b[i] != ' ' && b[i] != '\n' && b[i] != '\r' && b[i] != '\t') i++;
    copy_into(out, cap, b + s, i - s);
    return i;
}

static int num(const char *s) {
    int v = 0, neg = 0, i = 0;
    if (s[0] == '-') { neg = 1; i = 1; }
    for (; s[i] >= '0' && s[i] <= '9'; i++) v = v * 10 + (s[i] - '0');
    return neg ? -v : v;
}

/* key value low high default label, a line each. The label is the rest of
   the line, because it has spaces in it and nothing after it does. */
static void knobs_load(void) {
    char buf[2048];
    int n = slurp("/sys/settings", buf, sizeof(buf) - 1);
    if (n <= 0) { nknobs = 0; return; }
    buf[n] = 0;

    nknobs = 0;
    int i = 0;
    while (i < n && nknobs < MAX_KNOBS) {
        while (i < n && (buf[i] == '\n' || buf[i] == '\r')) i++;
        if (i >= n) break;
        if (buf[i] == '#') { while (i < n && buf[i] != '\n') i++; continue; }

        knob k;
        char v[12];
        i = word(buf, i, n, k.key, sizeof(k.key));
        i = word(buf, i, n, v, sizeof(v));  k.value = num(v);
        i = word(buf, i, n, v, sizeof(v));  k.lo    = num(v);
        i = word(buf, i, n, v, sizeof(v));  k.hi    = num(v);
        i = word(buf, i, n, v, sizeof(v));  k.def   = num(v);

        while (i < n && (buf[i] == ' ' || buf[i] == '\t')) i++;
        int s = i;
        while (i < n && buf[i] != '\n' && buf[i] != '\r') i++;
        copy_into(k.label, sizeof(k.label), buf + s, i - s);

        if (k.key[0]) knobs[nknobs++] = k;
    }
}

static knob *K(const char *key) {
    for (int i = 0; i < nknobs; i++)
        if (!strcmp(knobs[i].key, key)) return &knobs[i];
    return 0;
}

static int put_num(char *out, int at, int v) {
    if (v < 0) { out[at++] = '-'; v = -v; }
    return at + utoa((u32)v, out + at);
}

static int put_hex6(char *out, int at, u32 v) {
    const char *hex = "0123456789abcdef";
    for (int i = 5; i >= 0; i--) out[at++] = hex[(v >> (i * 4)) & 0xF];
    return at;
}

static int line_num(char *out, int at, const char *key, int v) {
    for (int i = 0; key[i]; i++) out[at++] = key[i];
    out[at++] = ' ';
    at = put_num(out, at, v);
    out[at++] = '\n';
    return at;
}

/* With the prefix, so the readers on both sides know it is hex without
   being told. See the note in kernel/theme.c. */
static int line_text(char *out, int at, const char *key, const char *v) {
    for (int i = 0; key[i]; i++) out[at++] = key[i];
    out[at++] = ' ';
    for (int i = 0; v[i]; i++) out[at++] = v[i];
    out[at++] = '\n';
    return at;
}

static int line_hex(char *out, int at, const char *key, u32 v) {
    for (int i = 0; key[i]; i++) out[at++] = key[i];
    out[at++] = ' ';
    out[at++] = '0';
    out[at++] = 'x';
    at = put_hex6(out, at, v);
    out[at++] = '\n';
    return at;
}

/* Whether this window writes the key itself, which makes its line in the old
   file one to replace rather than one to keep. */
static int manages(const char *key, int len) {
    static const char *const OWN[] = {
        "look", "light", "preset", "accent", "desktop", "surface", "text", "zone",
    };
    for (u32 i = 0; i < sizeof(OWN) / sizeof(OWN[0]); i++) {
        int k = 0;
        while (k < len && OWN[i][k] == key[k]) k++;
        if (k == len && OWN[i][k] == 0) return 1;
    }
    for (int i = 0; i < nknobs; i++) {
        int k = 0;
        while (k < len && knobs[i].key[k] == key[k]) k++;
        if (k == len && knobs[i].key[k] == 0) return 1;
    }
    return 0;
}

/* Every line of the file as it stands whose key this window does not write,
   after everything it does. The file is written whole, so a key the kernel
   reads and this window has no control for used to be deleted by the first
   save: text_dim, set by hand, was. Last, because the look, light and
   preset lines rebuild the palette when the kernel reads them, and a colour
   said before them would be overwritten. */
static int keep_unmanaged(char *out, int n, int cap) {
    static char old[2048];
    int len = slurp(CFG, old, (int)sizeof(old) - 1);
    if (len <= 0) return n;
    int i = 0;
    while (i < len) {
        int s = i;
        while (i < len && old[i] != '\n') i++;
        int e = i;
        if (i < len) i++;
        if (e > s && old[e - 1] == '\r') e--;

        int k = s;
        while (k < e && (old[k] == ' ' || old[k] == '\t')) k++;
        if (k >= e || old[k] == '#') continue;
        int ke = k;
        while (ke < e && old[ke] != ' ' && old[ke] != '\t') ke++;
        if (manages(old + k, ke - k)) continue;

        if (n + (e - s) + 1 > cap) break;
        for (int j = s; j < e; j++) out[n++] = old[j];
        out[n++] = '\n';
    }
    return n;
}

/* Written whole every time rather than edited in place. The file is a
   kilobyte and a partial rewrite is a way to end up with two values for one
   key.
 *
 * The order matters exactly once: look and light rebuild the palette when
 * the kernel reads them, so anything said about a colour has to come after
 * them or it would be overwritten by the rebuild. */
static void save(void) {
    char out[2048];
    int n = 0;

    const char *header = "# zelr desktop settings\n";
    for (const char *p = header; *p; p++) out[n++] = *p;

    n = line_num(out, n, "look", look);
    n = line_num(out, n, "light", light);

    if (custom == 0) {
        n = line_num(out, n, "preset", preset);
    } else {
        n = line_hex(out, n, "accent", accent);
        if (custom == 2) {
            n = line_hex(out, n, "desktop", ground);
            n = line_hex(out, n, "surface", surface_c);
            n = line_hex(out, n, "text", ink);
        }
    }

    for (int i = 0; i < nknobs; i++)
        n = line_num(out, n, knobs[i].key, knobs[i].value);
    if (zone_in_use[0]) n = line_text(out, n, "zone", zone_in_use);

    n = keep_unmanaged(out, n, (int)sizeof(out) - 1);

    out[n] = 0;
    save_failed = spit(CFG, out, n) != n;
    saved_at = save_failed ? 0 : ticks();
    last_write = ticks();
}

/* A slider dragged across its range is sixty frames, and sixty writes of a
   file is sixty trips to the disk for fifty nine answers nobody sees. So
   the write is held back a few hundredths and then made: fast enough that
   the desktop behind this window follows the slider, slow enough that it is
   not one write a frame. */
static void touch(void) { dirty = 1; }

static void flush(int held) {
    if (!dirty) return;
    if (held && ticks() - last_write < 8) return;
    save();
    dirty = 0;
}

/* The zone line of the file, if it has one. */
static void zone_load(void) {
    char cfg[2048];
    int c = slurp(CFG, cfg, sizeof(cfg) - 1);
    zone_in_use[0] = 0;
    if (c <= 0) return;
    cfg[c] = 0;
    for (const char *p = cfg; *p; ) {
        if (!strncmp(p, "zone ", 5)) {
            p += 5;
            while (*p == ' ') p++;
            int i = 0;
            while (*p && *p != '\n' && *p != '\r' && *p != ' ' && i < (int)sizeof(zone_in_use) - 1)
                zone_in_use[i++] = *p++;
            zone_in_use[i] = 0;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}

/* The palette as the kernel has it now, rather than as this program would
   work it out: with a colour set by hand the two are different, and the one
   that is right is the kernel's. */
static void colours_load(void) {
    char buf[256];
    int n = slurp("/sys/theme", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = 0;
        accent    = (u32)ui_cfg_int(buf, "accent", (int)UI_ACCENTS[1]);
        ground    = (u32)ui_cfg_int(buf, "desktop", 0x102542);
        surface_c = (u32)ui_cfg_int(buf, "surface", 0xf4f4f7);
        ink       = (u32)ui_cfg_int(buf, "text", 0x17181c);
        light     = ui_cfg_int(buf, "light", 1);
        look      = ui_cfg_int(buf, "look", 2);
        preset    = ui_cfg_int(buf, "preset", 1);
    }

    /* What this window is responsible for is decided by what is in the
       file, not kept in a variable of its own: a machine rebooted into a
       hand written palette has to come back to this window with the
       palette still in it. */
    char cfg[2048];
    int c = slurp(CFG, cfg, sizeof(cfg) - 1);
    custom = 0;
    if (c > 0) {
        cfg[c] = 0;
        if (ui_cfg_int(cfg, "accent", -1) >= 0)  custom = 1;
        if (ui_cfg_int(cfg, "surface", -1) >= 0) custom = 2;
    }
    if (preset < 0 || preset >= UI_PRESETS) preset = 1;
}

/* Everything back to how a machine that has never been touched arrives.
   The defaults come out of the same table the settings themselves do, so
   there is no second copy of them here to drift from the first. */
static void reset_everything(void) {
    for (int i = 0; i < nknobs; i++) knobs[i].value = knobs[i].def;
    preset = 1;
    light = 1;
    look = 2;
    custom = 0;
    save();
    colours_load();
}

/* --- the two widgets only this program needs ------------------------------ */

static int swatch(surface *s, ui_input *in, int x, int y, u32 colour, int chosen) {
    int d = 34;
    int over = ui_hit(in, x, y, d, d);

    if (chosen || over)
        round_rect(s, x - 3, y - 3, d + 6, d + 6, UI_RADIUS + 2,
                   chosen ? colour : mix(colour, 0, 140));
    round_rect(s, x, y, d, d, UI_RADIUS, colour);

    if (over && in->released) { in->released = 0; return 1; }
    return 0;
}

#define ROW_H  30
#define NAME_W 172

/* A colour, as three sliders and the number they add up to. Not a wheel:
   a wheel needs a saturation and a value beside it and three numbers people
   can already read is the same information in less room. */
static int colour_row(surface *s, ui_input *in, ui_theme *t,
                      int x, int y, int w, const char *label, u32 *c) {
    ui_label(s, t, x, y + 6, label);
    round_rect(s, x + NAME_W - 46, y + 1, 30, 22, UI_RADIUS, *c);

    int part[3] = { (int)((*c >> 16) & 0xFF), (int)((*c >> 8) & 0xFF),
                    (int)(*c & 0xFF) };

    int sw = (w - NAME_W - 76) / 3;
    if (sw > 104) sw = 104;
    if (sw < 40) sw = 40;
    for (int i = 0; i < 3; i++)
        part[i] = ui_slider(s, in, t, x + NAME_W + i * (sw + 8), y + 3, sw,
                            part[i], 0, 255);

    char hex[10];
    hex[0] = '#';
    put_hex6(hex, 1, (u32)((part[0] << 16) | (part[1] << 8) | part[2]));
    hex[7] = 0;
    ui_dim_label(s, t, x + NAME_W + 3 * (sw + 8) + 4, y + 6, hex);

    u32 now = RGB(part[0], part[1], part[2]);
    if (now != *c) { *c = now; return 1; }
    return 0;
}

/* One setting from the list, with the control its range asks for: two
   values is a switch and anything else is a slider. The number is shown
   beside it because a slider with no number is a control you cannot set to
   the same place twice. */
static int knob_row(surface *s, ui_input *in, ui_theme *t,
                    int x, int y, int w, knob *k) {
    if (!k) return y;

    ui_label(s, t, x, y + (ROW_H - FONT_H) / 2, k->label);

    if (k->lo == 0 && k->hi == 1) {
        int v = ui_toggle(s, in, t, x + NAME_W, y + (ROW_H - 20) / 2, 0,
                          k->value);
        if (v != k->value) { k->value = v; touch(); }
        return y + ROW_H;
    }

    char n[12];
    n[put_num(n, 0, k->value)] = 0;
    ui_dim_label(s, t, x + NAME_W, y + (ROW_H - FONT_H) / 2, n);

    int sx = x + NAME_W + 42;
    int sw = w - (NAME_W + 42);
    if (sw > 280) sw = 280;
    if (sw < 60) sw = 60;

    int v = ui_slider(s, in, t, sx, y + (ROW_H - 18) / 2, sw, k->value,
                      k->lo, k->hi);
    if (v != k->value) { k->value = v; touch(); }
    return y + ROW_H;
}

static int row(surface *s, ui_input *in, ui_theme *t,
               int x, int y, int w, const char *key) {
    return knob_row(s, in, t, x, y, w, K(key));
}

/* --- pages ---------------------------------------------------------------- */

static int page_colours(surface *s, ui_input *in, ui_theme *t,
                        int x, int y, int w) {
    y = ui_section(s, t, x, y, w, "Accent");
    for (int i = 0; i < UI_PRESETS; i++) {
        if (swatch(s, in, x + i * 46, y, UI_ACCENTS[i], !custom && i == preset)) {
            preset = i;
            custom = 0;
            accent = UI_ACCENTS[i];
            save();
        }
    }
    ui_dim_label(s, t, x + UI_PRESETS * 46 + UI_GAP, y + 10,
                 custom ? "set by hand" : PRESET_NAMES[preset]);
    y += 34 + UI_GAP;

    if (colour_row(s, in, t, x, y, w, "Any colour at all", &accent)) {
        if (!custom) custom = 1;
        touch();
    }
    y += 30 + UI_PAD;

    y = ui_section(s, t, x, y, w, "Ground");
    {
        int was = light;
        light = ui_toggle(s, in, t, x, y, light ? "Light" : "Dark", light);
        if (light != was) save();
        y += 26;

        static const char *const LOOKS[3] = { "Modern", "Built", "Glass" };
        for (int i = 0; i < 3; i++) {
            if (ui_button(s, in, t, x + i * 108, y, 102, LOOKS[i])) {
                look = i;
                knob *c = K("corner");
                knob *sh = K("shadows");
                if (c) c->value = i == 1 ? 0 : 12;
                if (sh) sh->value = i == 1 ? 0 : 1;
                save();
            }
            if (i == look) rect(s, x + i * 108, y + UI_BTN_H - 2, 102, 2,
                                t->accent);
        }
        y += UI_BTN_H + UI_PAD;
    }

    y = ui_section(s, t, x, y, w, "The rest of the palette");
    if (custom < 2) {
        ui_dim_label(s, t, x, y + 4,
                     "Worked out from the accent and the ground above.");
        y += 24;
        if (ui_button(s, in, t, x, y, 190, "Set them by hand")) {
            custom = 2;
            save();
        }
        y += UI_BTN_H + UI_GAP;
        return y;
    }

    int moved = 0;
    moved |= colour_row(s, in, t, x, y, w, "Behind everything", &ground);
    y += 30;
    moved |= colour_row(s, in, t, x, y, w, "Window and dock", &surface_c);
    y += 30;
    moved |= colour_row(s, in, t, x, y, w, "Text", &ink);
    y += 30 + UI_GAP;
    if (moved) touch();

    if (ui_button(s, in, t, x, y, 190, "Work them out again")) {
        custom = accent == UI_ACCENTS[preset] ? 0 : 1;
        save();
        colours_load();
    }
    y += UI_BTN_H + UI_GAP;
    ui_dim_label(s, t, x, y,
                 "These reach the desktop. A window's own colours follow the");
    y += 20;
    ui_dim_label(s, t, x, y, "accent and the ground, not these.");
    return y + 24;
}

static int page_dock(surface *s, ui_input *in, ui_theme *t,
                     int x, int y, int w) {
    y = ui_section(s, t, x, y, w, "Size and place");
    y = row(s, in, t, x, y, w, "dock_h");
    y = row(s, in, t, x, y, w, "dock_gap");
    y = row(s, in, t, x, y, w, "dock_side");
    y = row(s, in, t, x, y, w, "dock_radius");
    ui_dim_label(s, t, x, y + 2,
                 "A gap of nothing welds it to the bottom of the screen.");
    y += 22 + UI_GAP;

    y = ui_section(s, t, x, y, w, "What is on it");
    y = row(s, in, t, x, y, w, "dock_brand");
    y = row(s, in, t, x, y, w, "dock_search");
    y = row(s, in, t, x, y, w, "dock_search_w");
    y = row(s, in, t, x, y, w, "dock_clock");
    y = row(s, in, t, x, y, w, "clock_24");
    y += UI_GAP;

    y = ui_section(s, t, x, y, w, "Getting out of the way");
    {
        knob *k = K("dock_hide");
        int at = k ? k->value : 1;
        for (int i = 0; i < 3; i++) {
            int bw = (w > 520 ? 160 : 132);
            if (ui_button(s, in, t, x + i * (bw + UI_GAP), y, bw,
                          i == 0 ? "Never" : i == 1 ? "When needed" : "Always")
                && k) {
                k->value = i;
                save();
            }
            if (i == at) rect(s, x + i * (bw + UI_GAP), y + UI_BTN_H - 2, bw, 2,
                              t->accent);
        }
        y += UI_BTN_H + UI_GAP;
        ui_dim_label(s, t, x, y, HIDE_NAMES[at < 0 || at > 2 ? 1 : at]);
        y += 24;
    }
    return y;
}

static int page_windows(surface *s, ui_input *in, ui_theme *t,
                        int x, int y, int w) {
    y = ui_section(s, t, x, y, w, "Window appearance");
    y = row(s, in, t, x, y, w, "title_h");
    y = row(s, in, t, x, y, w, "border");
    y = row(s, in, t, x, y, w, "corner");
    y = row(s, in, t, x, y, w, "button_w");
    y = row(s, in, t, x, y, w, "button_h");
    y += UI_GAP;

    y = ui_section(s, t, x, y, w, "Behaviour");
    y = row(s, in, t, x, y, w, "shadows");
    y = row(s, in, t, x, y, w, "snap");
    y += UI_GAP;

    y = ui_section(s, t, x, y, w, "Window shortcuts");
    ui_dim_label(s, t, x, y, "Alt + Left or Right fills half the screen.");
    ui_dim_label(s, t, x, y + 22, "Alt + 1 or 2 places a window in a top corner.");
    ui_dim_label(s, t, x, y + 44, "Alt + 3 or 4 places it in a bottom corner.");
    ui_dim_label(s, t, x, y + 66, "Alt + Up maximizes. Alt + Down restores or minimizes.");
    ui_dim_label(s, t, x, y + 88, "Alt + Tab switches windows. Alt + D shows the desktop.");
    y += 88;
    return y + 24;
}

static int page_desktop(surface *s, ui_input *in, ui_theme *t,
                        int x, int y, int w) {
    y = ui_section(s, t, x, y, w, "Wallpaper");
    {
        knob *k = K("wallpaper");
        int at = k ? k->value : 12;
        for (int i = 0; i < N_WALLPAPERS; i++) {
            int col = i % WALLPAPER_COLS, r = i / WALLPAPER_COLS;
            int bx = x + col * 96, by = y + r * (UI_BTN_H + UI_GAP);
            if (ui_button(s, in, t, bx, by, 90, WALLPAPERS[i]) && k) {
                k->value = i;
                unlink("/cfg/wallpaper.raw");       /* one chosen here is the wallpaper */
                save();
            }
            if (i == at) rect(s, bx, by + UI_BTN_H - 2, 90, 2, t->accent);
        }
        y += (UI_BTN_H + UI_GAP)
             * ((N_WALLPAPERS + WALLPAPER_COLS - 1) / WALLPAPER_COLS) + UI_GAP;
    }
    {
        /* A picture set as the wallpaper in Pictures, and the way back. */
        zelr_stat st;
        if (stat("/cfg/wallpaper.raw", &st) == 0) {
            ui_dim_label(s, t, x, y + (UI_BTN_H - FONT_H) / 2, "A picture is the wallpaper (W in Pictures).");
            if (ui_button(s, in, t, x + 340, y, 120, "take it away")) {
                unlink("/cfg/wallpaper.raw");
                puts("settings: the wallpaper picture was taken away\n");
            }
            y += UI_BTN_H + UI_GAP;
        }
    }

    y = row(s, in, t, x, y, w, "vignette");
    y = row(s, in, t, x, y, w, "glows");
    y += UI_GAP;

    y = ui_section(s, t, x, y, w, "Icons");
    y = row(s, in, t, x, y, w, "desk_icons");
    y = row(s, in, t, x, y, w, "icon_size");
    y = row(s, in, t, x, y, w, "icon_gap");
    return y + UI_GAP;
}

static int page_behaviour(surface *s, ui_input *in, ui_theme *t,
                          int x, int y, int w) {
    y = ui_section(s, t, x, y, w, "Movement");
    y = row(s, in, t, x, y, w, "animate");
    y = row(s, in, t, x, y, w, "anim_ms");
    y = row(s, in, t, x, y, w, "dblclick_ms");
    y += UI_GAP;

    y = ui_section(s, t, x, y, w, "The machine");
    y = row(s, in, t, x, y, w, "volume");
    y = row(s, in, t, x, y, w, "quirks");
    y = row(s, in, t, x, y, w, "autodesktop");
    y += UI_GAP;

    ui_dim_label(s, t, x, y,
                 "Use Ctrl+G to find a setting. Escape clears the search.");
    return y + 26;
}

static char mode_w[6], mode_h[6];
static ui_field width_field = {mode_w, sizeof(mode_w), 0, 0, 0, 0};
static ui_field height_field = {mode_h, sizeof(mode_h), 0, 0, 0, 0};

static int settings_win, trial_width, trial_height, trial_failed;

static void request_size(int width, int height, int current_w, int current_h) {
    trial_failed = 0;
    if (!width || (width == current_w && height == current_h)) {
        K("width")->value = width;
        K("height")->value = height;
        save();
    } else if (display_trial(settings_win, width, height) < 0) trial_failed = 1;
    else { trial_width = width; trial_height = height; }
}

static void confirm_size(surface *s, ui_input *in, ui_theme *t) {
    int seconds = display_trial(settings_win, -1, -1);
    int keep = 0, cancel = seconds < 0;
    int x = (s->w - 286)/2, y = (s->h - 126)/2;
    if (x < 8) x = 8;
    if (y < 4) y = 4;
    fill(s, t->bg);
    /* A visible frame makes cropping and scaling errors easier to spot. */
    ui_round_outline(s, 8, 8, s->w-16, s->h-16, 12, t->bg, t->stroke);
    ui_round_outline(s, x-6, y, 298, 126, 10, t->panel, t->stroke);
    char label[64] = "Keep ";
    int k = 5;
    k += utoa(trial_width, label+k);
    label[k++] = 'x';
    k += utoa(trial_height, label+k);
    label[k++] = '?'; label[k] = 0;
    ui_label(s, t, x+8, y+12, label);
    char count[48] = "Reverting in ";
    k = 13 + utoa(seconds > 0 ? seconds : 0, count+13);
    const char *suffix = seconds == 1 ? " second" : " seconds";
    while (*suffix) count[k++] = *suffix++;
    count[k] = 0;
    ui_dim_label(s, t, x+8, y+40, seconds > 0 ? count : "Checking the display...");
    if (seconds > 0) {
        rect(s, x+8, y+65, 269, 3, t->stroke);
        rect(s, x+8, y+65, 269*seconds/15, 3, t->accent);
        keep = ui_button_primary(s, in, t, x+8, y+80, 126, "Keep (Enter)");
    }
    if (ui_button(s, in, t, x+144, y+80, 133, "Revert (Esc)")) cancel = 1;
    for (int i = 0; i < in->nkeys; i++) {
        if (in->keys[i] == 27) cancel = 1;
        if (in->keys[i] == '\n' && seconds > 0) keep = 1;
    }
    if (keep || cancel) {
        if (keep && !cancel && display_trial(settings_win, -1, -1) > 0) {
            knobs_load();
            zone_load();
            colours_load();
            knob *kw = K("width"), *kh = K("height");
            if (kw && kh) {
                kw->value = trial_width;
                kh->value = trial_height;
                save();
            }
        }
        display_trial(settings_win, 0, 0);
        trial_width = 0;
        trial_failed = seconds < 0;
    }
    ui_due(ticks() + (trial_width ? 10 : 1));
}

static int mode_number(const char *s) {
    for (int i = 0; s[i]; i++) if (s[i] < '0' || s[i] > '9') return 0;
    return num(s);
}

static int page_screen(surface *s, ui_input *in, ui_theme *t,
                       int x, int y, int w) {
    y = ui_section(s, t, x, y, w, "Screen");
    {
        char screen[192];
        int n = slurp("/sys/screen", screen, (int)sizeof(screen) - 1);
        if (n < 0) n = 0;
        screen[n] = 0;

        int now_w = ui_cfg_int(screen, "width", 0);
        int now_h = ui_cfg_int(screen, "height", 0);
        int settable = ui_cfg_int(screen, "settable", 0);

        char label[48];
        int k = utoa((u32)now_w, label);
        label[k++] = ' '; label[k++] = 'b'; label[k++] = 'y'; label[k++] = ' ';
        k += utoa((u32)now_h, label + k);
        label[k] = 0;
        ui_label(s, t, x, y + 4, label);
        y += 24;

        if (!settable) {
            ui_dim_label(s, t, x, y + 4,
                         "Automatic at startup. This mode is fixed until reboot.");
            y += 26;
        } else {
            knob *kw = K("width"), *kh = K("height");
            static int invalid;
            int host = ui_cfg_int(screen, "hostfit", 0);
            int manual = kw && kh && (kw->value || kh->value);
            ui_dim_label(s, t, x, y + 3, manual ? "Manual size. Select Auto fit to resume detection." :
                         host ? "Auto fit follows your VMware window." : "Auto fit uses the size detected at startup.");
            y += 28;
            int cols = w < 312 ? (w < 206 ? 1 : 2) : MODE_COLS;
            for (int i = 0; i < N_MODES; i++) {
                int col = i % cols, r = i / cols;
                int bx = x + col * 106, by = y + r * (UI_BTN_H + UI_GAP);
                if (ui_button(s, in, t, bx, by, 100, MODES[i].name)
                    && kw && kh) {
                    invalid = width_field.focused = height_field.focused = 0;
                    request_size(MODES[i].w, MODES[i].h, now_w, now_h);
                }
                if (kw && kh && MODES[i].w == kw->value && MODES[i].h == kh->value)
                    rect(s, bx, by + UI_BTN_H - 2, 100, 2, t->accent);
            }
            y += (UI_BTN_H + UI_GAP)
                 * ((N_MODES + cols - 1) / cols) + UI_GAP;
            y = ui_section(s, t, x, y, w, "Custom size in pixels");
            int submit = 0;
            for (int i = 0; i < in->nkeys; i++) {
                u32 key = in->keys[i];
                if (key == '\t') {
                    height_field.focused = width_field.focused;
                    width_field.focused = !height_field.focused;
                } else if (key == '\n' && (width_field.focused || height_field.focused)) {
                    submit = 1;
                } else {
                    ui_field_key(&width_field, key);
                    ui_field_key(&height_field, key);
                    invalid = 0;
                }
            }
            if (ui_field_draw(s, in, t, x, y, 92, &width_field, "Width")) height_field.focused = 0;
            ui_label(s, t, x + 100, y + 6, "x");
            if (ui_field_draw(s, in, t, x + 116, y, 92, &height_field, "Height")) width_field.focused = 0;
            int narrow = w < 308;
            if (narrow) y += UI_BTN_H + UI_GAP;
            if (ui_button_primary(s, in, t, narrow ? x : x + 216, y, 92, "Apply")) submit = 1;
            if (submit && kw && kh) {
                int mw = mode_number(mode_w), mh = mode_number(mode_h);
                invalid = mw < 640 || mh < 480 || mw > 4096 || mh > 4096 || mw*mh > 3840*2160;
                if (!invalid) {
                    width_field.focused = height_field.focused = 0;
                    request_size(mw, mh, now_w, now_h);
                }
            }
            y += UI_BTN_H + UI_GAP;
            int mismatch = kw && kh && kw->value && kh->value &&
                (kw->value != now_w || kh->value != now_h) && ticks() - last_write > 100;
            ui_dim_label(s, t, x, y + 4, invalid ? "Use 640 x 480 or larger, up to 8.29 million pixels." :
                         trial_failed ? "Size reverted or unavailable. Try a smaller size." :
                         mismatch ? "Size unavailable. Choose Auto fit or a smaller size." :
                         "The adapter may limit available sizes.");
            y += 30;
        }
    }

    y = ui_section(s, t, x, y, w, "Start again");
    {
        /* Two presses, because one press that throws away every choice
           somebody has made is a button they will hit once by accident and
           never trust again. */
        int armed = reset_at && ticks() - reset_at < 300;
        if (armed) ui_due(reset_at + 300);     /* when it goes back to asking once */
        if (ui_button(s, in, t, x, y, 210,
                      armed ? "Yes, put it all back" : "Reset everything")) {
            if (armed) { reset_everything(); reset_at = 0; }
            else       { reset_at = ticks(); }
        }
        y += UI_BTN_H + UI_GAP;
        ui_dim_label(s, t, x, y,
                     armed ? "every setting, the colours and the screen"
                           : "every setting back to how the machine arrived");
        y += 26;
    }
    return y;
}

static char query[48];
static ui_field search = { query, sizeof(query), 0, 0, 0, 0 };

static int matches_setting(const char *text) {
    if (!query[0]) return 1;
    for (; *text; text++) {
        int i = 0;
        while (text[i] && query[i]) {
            int a = text[i], b = query[i];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            i++;
        }
        if (!query[i]) return 1;
    }
    return 0;
}

static void clear_search(void) {
    query[0] = 0;
    search.len = search.cursor = scroll = 0;
}

static int page_everything(surface *s, ui_input *in, ui_theme *t,
                           int x, int y, int w, int h) {
    int width = w - 72;
    if (width < 60) width = 60;
    ui_field_draw(s, in, t, x, y, width, &search,
                  width >= 255 ? "Search settings by name or key" : "Find");
    if (ui_button(s, in, t, x + width + UI_GAP, y, 66, "Clear")) {
        clear_search();
        search.focused = 1;
    }
    y += UI_BTN_H + UI_GAP;
    int ids[MAX_KNOBS], total = 0;
    for (int i = 0; i < nknobs; i++)
        if (matches_setting(knobs[i].label) || matches_setting(knobs[i].key))
            ids[total++] = i;
    if (!total) {
        ui_dim_label(s, t, x, y + UI_PAD, "No matching settings. Try a shorter name.");
        return y + ROW_H;
    }
    int shown = (h - y - UI_ROW - UI_PAD) / ROW_H;
    if (shown < 1) shown = 1;
    if (shown > total) shown = total;
    if (scroll > total - shown) scroll = total - shown;
    if (scroll < 0) scroll = 0;
    int top = y;
    for (int i = 0; i < shown; i++)
        y = knob_row(s, in, t, x, y, w - UI_SCROLL_W - UI_GAP,
                     &knobs[ids[scroll + i]]);
    ui_scrollbar(s, t, x + w - UI_SCROLL_W, top, shown * ROW_H, scroll, shown, total);
    return y;
}

/* Reads the live tree rather than keeping its own numbers, so what is shown
   is what the kernel says now. */
static int show_file(surface *s, ui_theme *t, int x, int y, int w,
                     const char *path, int bottom) {
    char buf[2048];
    int n = slurp(path, buf, sizeof(buf) - 1);
    if (n <= 0) {
        ui_dim_label(s, t, x, y, "(nothing there)");
        return y + FONT_H + UI_GAP;
    }
    buf[n] = 0;

    int line_start = 0;
    for (int i = 0; i <= n; i++) {
        if (buf[i] != '\n' && buf[i] != 0) continue;
        int cols = w / FONT_W;
        if (cols < 1) cols = 1;
        while (line_start < i) {
            int end = i;
            if (end-line_start > cols) {
                end = line_start+cols;
                while (end > line_start && buf[end] != ' ') end--;
                if (end == line_start) end += cols;
            }
            char was = buf[end];
            buf[end] = 0;
            if (y <= bottom + 60) text(s, x, y, buf + line_start, t->fg);
            buf[end] = was;
            y += FONT_H + 2;
            line_start = end;
            while (line_start < i && buf[line_start] == ' ') line_start++;
        }
        line_start = i + 1;

    }
    return y + UI_GAP;
}

/* The file itself, in two columns because it is longer than the window.
 * Shown because this is a machine whose settings are a text file, and a
 * settings window that hides the file is a settings window pretending the
 * file is not the real thing. */
static int page_file(surface *s, ui_input *in, ui_theme *t,
                     int x, int y, int w, int h) {
    (void)in;
    y = ui_section(s, t, x, y, w, CFG);

    char buf[2048];
    int n = slurp(CFG, buf, sizeof(buf) - 1);
    if (n <= 0) {
        ui_dim_label(s, t, x, y, "Not written yet: this machine is as it came.");
        return y + 26;
    }
    buf[n] = 0;

    int cx = x, cy = y;
    int lines = 1;
    for (int i = 0; i < n; i++) if (buf[i] == '\n') lines++;
    int rows = w >= 450 ? (lines + 1) / 2 : lines;
    int bottom = y + rows * (FONT_H + 2);
    int line_start = 0;
    for (int i = 0; i <= n; i++) {
        if (buf[i] != '\n' && buf[i] != 0) continue;
        char was = buf[i];
        buf[i] = 0;
        if (buf[line_start]) {
            text(s, cx, cy, buf + line_start,
                 buf[line_start] == '#' ? t->dim : t->fg);
            cy += FONT_H + 2;
            if (cy >= bottom) { cy = y; cx += (w / 2); }
        }
        buf[i] = was;
        line_start = i + 1;
    }
    (void)h;
    return bottom;
}

/* --- wireless --------------------------------------------------------------
 *
 * The shell's wifi command, for somebody who does not use the shell: the
 * networks heard, one chosen, its password, joined. The kernel does the
 * work (SYS_WIFI) and says how it is going in /sys/wifi, read every time
 * the page is drawn, which is four times a second while it is open. The
 * address comes by itself once joined (net.c), and is read from /sys/net.
 *
 * The test harness reads state changes and completed scan counts only. */

#define WIFI_ROWS 6

typedef struct {
    int  channel, signal;
    char prot[8];
    char name[WIFI_NAME_MAX];
} wifi_net;

static int wifi_short, wifi_checked, wifi_refused;
static char wifi_security[8];
static char wifi_pick[WIFI_NAME_MAX];      /* the network chosen from the list */
static char wifi_pass[WIFI_PASS_MAX];
static ui_field wifi_field = { wifi_pass, WIFI_PASS_MAX, 0, 0, 0, 1 };
static char wifi_said[160];
static int wifi_count_said;

/* The rest of the line a /sys file starts with this word. */
static void sys_value(const char *buf, const char *key, char *out, int cap) {
    int kl = (int)strlen(key);
    out[0] = 0;
    for (const char *p = buf; *p; ) {
        if (!strncmp(p, key, kl) && (p[kl] == ' ' || p[kl] == '\n')) {
            p += kl;
            while (*p == ' ') p++;
            int i = 0;
            while (*p && *p != '\n' && i < cap - 1) out[i++] = *p++;
            out[i] = 0;
            return;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}

/* "network CHANNEL SIGNAL PROTECTION NAME" lines, in the order heard. */
static int wifi_heard(const char *buf, wifi_net *out, int max) {
    int n = 0;
    for (const char *p = buf; *p && n < max; ) {
        if (!strncmp(p, "network ", 8)) {
            char line[96];
            int i = 0;
            for (p += 8; *p == ' '; p++) {}
            while (*p && *p != '\n' && i < (int)sizeof(line) - 1) line[i++] = *p++;
            line[i] = 0;
            char sig[12];
            int at = word(line, 0, i, sig, sizeof(sig));
            out[n].channel = num(sig);
            at = word(line, at, i, sig, sizeof(sig));
            out[n].signal = num(sig);
            at = word(line, at, i, out[n].prot, sizeof(out[n].prot));
            if (at < i && line[at] == ' ') at++;    /* preserve leading spaces in names */
            copy_into(out[n].name, WIFI_NAME_MAX, line + at, i - at);
            if (out[n].name[0]) n++;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    /* A mesh can advertise the same name on several channels. Show the
       strongest one, matching wlan_join. Never hide a security mismatch. */
    int unique = 0;
    for (int i = 0; i < n; i++) {
        int j = 0;
        while (j < unique && strcmp(out[j].name, out[i].name)) j++;
        if (j == unique) out[unique++] = out[i];
        else {
            int mixed = strcmp(out[j].prot, out[i].prot);
            if (out[i].signal > out[j].signal) out[j] = out[i];
            if (mixed) strcpy(out[j].prot, "mixed");
        }
    }
    for (int i = 1; i < unique; i++) {
        wifi_net next = out[i];
        int j = i;
        while (j && out[j-1].signal < next.signal) {
            out[j] = out[j-1];
            j--;
        }
        out[j] = next;
    }
    return unique;
}

static void wifi_say(const char *line) {
    if (!strcmp(line, wifi_said)) return;
    strcpy(wifi_said, line);
    puts("settings: wireless ");
    puts(line);
    puts("\n");
}

static void wifi_clear_password(void) {
    wifi_short = wifi_refused = 0;
    memset(wifi_pass, 0, sizeof(wifi_pass));
    wifi_field.len = wifi_field.cursor = wifi_field.focused = 0;
}

static void wifi_choose(const wifi_net *net) {
    wifi_clear_password();
    strcpy(wifi_pick, net->name);
    strcpy(wifi_security, net->prot);
    wifi_field.focused = !strcmp(net->prot, "wpa2");
}

static void wifi_join_picked(int open) {
    if (!wifi_pick[0]) return;
    if (!open && wifi_field.len < 8) {
        if (!wifi_short) puts("settings: wireless short password\n");
        wifi_field.focused = wifi_short = 1;
        return;
    }
    int rc = wifi_join(wifi_pick, wifi_pass);
    wifi_clear_password();
    if (rc < 0) wifi_refused = 1;
}

static void password_field(surface *s, ui_input *in, ui_theme *t, int x, int y, int w,
                           ui_field *field, const char *hint) {
    char stars[WIFI_PASS_MAX + 48];
    ui_field shown = *field;
    if (shown.len >= (int)sizeof(stars)) return;
    memset(stars, '*', shown.len);
    stars[shown.len] = 0;
    shown.buf = stars;
    ui_field_draw(s, in, t, x, y, w, &shown, hint);
    field->focused = shown.focused;
}

static int page_wireless(surface *s, ui_input *in, ui_theme *t,
                         int x, int y, int w) {
    char buf[2048];
    int n = slurp("/sys/wifi", buf, sizeof(buf) - 1);
    buf[n > 0 ? n : 0] = 0;
    char state[24], joined[WIFI_NAME_MAX], why[72], card[72], addr[24];
    sys_value(buf, "state", state, sizeof(state));
    sys_value(buf, "joined", joined, sizeof(joined));
    sys_value(buf, "why", why, sizeof(why));
    sys_value(buf, "card", card, sizeof(card));
    char net[1024];
    n = slurp("/sys/net", net, sizeof(net) - 1);
    net[n > 0 ? n : 0] = 0;
    sys_value(net, "address", addr, sizeof(addr));
    if (!strcmp(addr, "0.0.0.0")) addr[0] = 0;
    wifi_net nets[16]; /* WLAN_BSS_MAX */
    int nn = wifi_heard(buf, nets, 16);
    static int first;
    if (first >= nn) first = 0;

    int is_joined = !strcmp(state, "joined"), looking = !strcmp(state, "looking");
    int joining = !strcmp(state, "joining"), failed = !strcmp(state, "failed");
    int radio = is_joined || looking || joining || failed || !strcmp(state, "idle");

    y = ui_section(s, t, x, y, w, "Wireless");
    char line[160];
    line[0] = 0;
    if (!radio) {
        wifi_say(state);
        copy_into(line, sizeof(line), card, sizeof(line));
        ui_label(s, t, x, y, line);
        ui_dim_label(s, t, x, y + 22, state);
        ui_dim_label(s, t, x, y + 62, "In a VM, connect the host to Wi-Fi and use NAT.");
        if (ui_button(s, in, t, x, y + 94, 164, "Network settings")) page = 14;
        return y + 140;
    }
    /* What the window shows in its first line, and the console too. */
    const char *head = is_joined ? "Joined " : looking ? "Looking for networks" : joining ? "Joining "
                     : failed ? "Not joined: " : "Not joined";
    const char *rest = is_joined ? joined : joining ? wifi_pick : failed ? why : "";
    int at = 0;
    for (const char *p = head; *p && at < (int)sizeof(line) - 1; p++) line[at++] = *p;
    for (const char *p = rest; *p && at < (int)sizeof(line) - 1; p++) line[at++] = *p;
    const char *tail = is_joined ? (addr[0] ? ", address " : ", asking for an address") : "";
    for (const char *p = tail; *p && at < (int)sizeof(line) - 1; p++) line[at++] = *p;
    if (is_joined) for (const char *p = addr; *p && at < (int)sizeof(line) - 1; p++) line[at++] = *p;
    line[at] = 0;
    /* Never echo nearby or joined SSIDs to the serial console. */
    wifi_say(is_joined ? "Joined" : joining ? "Joining" : line);
    ui_label(s, t, x, y, line);
    int card_w = face_w(card, UI_FACE_BODY);
    if (face_w(line, UI_FACE_BODY) + card_w + 12 < w)
        ui_dim_label(s, t, x + w - card_w, y, card);
    if (!wifi_checked && !nn && !strcmp(state, "idle")) wifi_scan();
    wifi_checked = 1;
    y += 24;

    if (is_joined || joining) {
        if (ui_button(s, in, t, x, y, 120, "leave")) wifi_leave();
    } else if (ui_button(s, in, t, x, y, 170, looking ? "Scanning..." : "Scan again") && !looking) {
        wifi_clear_password();
        wifi_pick[0] = 0;
        first = 0;
        wifi_scan();
    }
    y += UI_BTN_H + UI_GAP * 2;

    if (nn > WIFI_ROWS) {
        int by = y - UI_BTN_H - UI_GAP * 2;
        if (first && ui_button(s, in, t, x + 180, by, 94, "Previous")) first -= WIFI_ROWS;
        if (first + WIFI_ROWS < nn && ui_button(s, in, t, x + 280, by, 70, "Next")) first += WIFI_ROWS;
    }
    if (w >= 490 && ui_button(s, in, t, x+w-124, y-UI_BTN_H-UI_GAP*2, 124, "Network")) page = 14;
    y = ui_section(s, t, x, y, w, "Nearby networks");
    int top = y;
    /* Process the remaining keys only for the final selection. Never
       carry a password or queued Enter across a change of network. */
    int start = 0;
    for (int k = 0; k < in->nkeys && !joining && !looking && !is_joined; k++) {
        if (in->keys[k] == 27) {
            wifi_clear_password();
            wifi_pick[0] = 0;
            start = k + 1;
        } else if (in->keys[k] == '\t' && nn) {
            int i = 0;
            while (i < nn && strcmp(nets[i].name, wifi_pick)) i++;
            int back = in->key_shift[k];
            if (i == nn) i = back ? nn - 1 : 0;
            else i = (i + (back ? nn - 1 : 1)) % nn;
            first = i / WIFI_ROWS * WIFI_ROWS;
            wifi_choose(&nets[i]);
            start = k + 1;
        }
    }
    if (looking) wifi_count_said = 0;
    else if (nn != wifi_count_said) {
        wifi_count_said = nn;
        if (nn) {
            char count[12];
            count[put_num(count, 0, nn)] = 0;
            puts("settings: wireless networks ");
            puts(count);
            puts("\n");
        }
    }
    for (int i = first; i < nn && i < first + WIFI_ROWS; i++) {
        char right[40];
        int r = 0;
        const char *pr = !strcmp(nets[i].prot, "wpa2") ? "wpa2" : !strcmp(nets[i].prot, "open") ? "open" : "not supported";
        for (const char *p = pr; *p; p++) right[r++] = *p;
        for (const char *p = ", channel "; *p; p++) right[r++] = *p;
        r = put_num(right, r, nets[i].channel);
        right[r] = 0;
        int picked = !strcmp(nets[i].name, wifi_pick);
        char label[WIFI_NAME_MAX+4];
        strcpy(label, nets[i].name);
        int room = w - 26 - face_w(right, UI_FACE_BODY);
        if (face_w(label, UI_FACE_BODY) > room) {
            int cut = strlen(label);
            while (cut && face_w(label, UI_FACE_BODY)+18 > room) {
                do { cut--; } while (cut && (label[cut] & 0xc0) == 0x80);
                label[cut] = 0;
            }
            strcpy(label+cut, "...");
        }
        if (ui_row(s, in, t, x, y, w, label, right, picked) == 1 && !picked && !looking && !joining && !is_joined) {
            wifi_choose(&nets[i]);
            start = in->nkeys;
        }
        y += UI_ROW + 2;
    }
    if (!nn) ui_dim_label(s, t, x + UI_PAD, y + 4, looking ? "Listening on every channel in turn." : "None heard yet.");
    y = top + WIFI_ROWS * (UI_ROW + 2) + UI_GAP;

    y = ui_section(s, t, x, y, w, "Join");
    if (!wifi_pick[0]) {
        ui_dim_label(s, t, x, y, is_joined ? "Leave to switch networks." :
                     looking ? "Wait for the scan to finish." : nn ? "Click a network or use Tab and Shift+Tab." : "Scan to find a network.");
        return y + 30;
    }
    const char *security = 0;
    for (int i = 0; i < nn; i++)
        if (!strcmp(nets[i].name, wifi_pick)) security = nets[i].prot;
    int open = security && !strcmp(security, "open");
    if (!security || strcmp(security, wifi_security) ||
        (!open && strcmp(security, "wpa2")) || joining || is_joined || looking) {
        wifi_clear_password();
        ui_dim_label(s, t, x, y, joining ? "Connecting..." : is_joined ? "Leave to switch networks."
                     : looking ? "Scanning..." : !security ? "Scan again to find this network."
                     : strcmp(security, wifi_security) ? "Security changed. Scan again before joining."
                     : "Unsupported or mixed network security.");
        return y + 30;
    }
    if (open) wifi_clear_password();
    char ask[80];
    at = 0;
    for (const char *p = open ? "No password: " : "Password for "; *p; p++) ask[at++] = *p;
    for (const char *p = wifi_pick; *p && at < (int)sizeof(ask) - 1; p++) ask[at++] = *p;
    ask[at] = 0;
    ui_dim_label(s, t, x, y, ask);
    y += 22;
    int fx = x;
    if (!open) {
        /* Typed into the real buffer, shown as stars, and never copied
           (the field is secret). */
        for (int k = start; k < in->nkeys; k++) {
            if (in->keys[k] == '\n' && wifi_field.focused) { wifi_join_picked(0); break; }
            ui_field_key(&wifi_field, in->keys[k]);
            if (wifi_field.len >= 8) wifi_short = 0;
        }
        int fw = w >= 370 ? 260 : w >= 220 ? w-110 : w;
        password_field(s, in, t, x, y, fw, &wifi_field, "Password");
        if (w < 220) y += UI_BTN_H + UI_GAP;
        else fx = x + fw + 10;
    }
    int confirm = open && !start && in->nkeys == 1 && in->keys[0] == '\n';
    if (ui_button_primary(s, in, t, fx, y, 100, "Join") || confirm) wifi_join_picked(open);
    if (fx+202 <= x+w && ui_button(s, in, t, fx+110, y, 92, "Cancel")) {
        wifi_clear_password();
        wifi_pick[0] = 0;
    }
    y += UI_BTN_H + UI_GAP;
    if (wifi_refused) ui_label(s, t, x, y+4, "Unable to join. Scan again and check network security.");
    else if (wifi_short) ui_label(s, t, x, y+4, "Enter 8 to 63 characters for WPA2.");
    else ui_dim_label(s, t, x, y+4, open ? "Open network. Traffic may be visible to others." :
                      "Press Enter to join or Escape to clear the password.");
    return y+30;
}

/* Test one output at a time. Never stop another application's stream. */
static const char *speaker_test(zelr_sound *dev, int channel) {
    if (dev->queued) return "Pause playback before testing.";
    if (dev->rate < 8000 || dev->rate > 192000 || dev->channels > 2 ||
        (u32)channel >= dev->channels) return "Unsupported output format.";
    short frames[512 * 2];
    int count = dev->rate / 5, ramp = dev->rate / 100;
    int phase = 0;
    for (int i = 0; i < count; ) {
        int n = count - i;
        if (n > 512) n = 512;
        memset(frames, 0, n * dev->channels * sizeof(short));
        for (int j = 0; j < n; j++) {
            int gain = i + j;
            if (gain > count - 1 - i - j) gain = count - 1 - i - j;
            if (gain > ramp) gain = ramp;
            int sample = (phase < 32768 ? phase : 65535 - phase) - 16384;
            frames[j * dev->channels + channel] = sample * gain / (ramp * 3);
            phase = (phase + 65536 * 480 / dev->rate) & 65535;
        }
        if (sound_write(frames, n) != n) return "Audio output stopped responding.";
        i += n;
    }
    return "Test sent to the output device.";
}

/* A short peak hold keeps test tones visible after the click. Idle
   output needs no extra wakeups beyond the Settings refresh. */
static void output_meter(surface *s, ui_theme *t, int x, int y, int w,
                         const char *devices, int active, int muted) {
    static int held[2], until[2];
    char pair[32], level[12];
    sys_value(devices, "peaks", pair, sizeof(pair));
    int pos = 0, n = strlen(pair), now = ticks();
    if (w < 90) return;
    for (int i = 0; i < 2; i++) {
        pos = word(pair, pos, n, level, sizeof(level));
        int peak = num(level);
        if (peak > 32768) peak = 32768;
        if (muted) held[i] = 0;
        else if (peak >= held[i] || now >= until[i]) {
            held[i] = peak;
            until[i] = now + 40;
        }
        ui_dim_label(s, t, x, y-5, i ? "R" : "L");
        round_rect(s, x+20, y, w-20, 8, 4, t->line);
        int fill = (w-20)*held[i]/32768;
        if (fill > 0) round_rect(s, x+20, y, fill, 8, fill < 8 ? fill/2 : 4,
                                 held[i] > 32000 ? 0xd57723 : 0x1da77a);
        if (held[i]) ui_due(until[i]);
        y += 21;
    }
    if (active && !muted) ui_due(now+8);
}

static int page_sound(surface *s, ui_input *in, ui_theme *t, int x, int y, int w) {
    static int saved;
    static const char *result;
    knob *k = K("volume");
    y = ui_section(s, t, x, y, w, "Output volume");
    if (k) {
        y = row(s, in, t, x, y, w, "volume");
        int v = k->value;
        int mute = ui_button(s, in, t, x, y, 110, v ? "Mute" : "Unmute");
        int down = ui_button(s, in, t, x + 120, y, 70, "-5");
        int up = ui_button(s, in, t, x + 200, y, 70, "+5");
        if (w >= 490) ui_dim_label(s, t, x+284, y+6, "Left / Right   M to mute");
        for (int i = -1; i < in->nkeys; i++) {
            u32 key = i >= 0 ? in->keys[i] : mute ? 'm' : down ? KEY_LEFT : up ? KEY_RIGHT : 0;
            if (key == 'm' || key == 'M') {
                if (v) { saved = v; v = 0; }
                else v = saved ? saved : k->def;
            } else if (key == KEY_LEFT) v -= 5;
            else if (key == KEY_RIGHT) v += 5;
            if (v < k->lo) v = k->lo;
            if (v > k->hi) v = k->hi;
        }
        if (v != k->value) { k->value = v; touch(); result = 0; }
        y += UI_BTN_H + 18;
    }
    y = ui_section(s, t, x, y, w, "Speakers");
    zelr_sound dev = {0};
    sound_info(&dev);
    if (!dev.present) {
        ui_label(s, t, x, y, "No supported audio output found.");
        ui_dim_label(s, t, x, y + 26, "In a VM, enable the sound card before starting Zelr.");
        return y + 60;
    }
    char buf[2048], name[96], format[60];
    int n = slurp("/sys/devices", buf, sizeof(buf)-1);
    buf[n > 0 ? n : 0] = 0;
    sys_value(buf, "sound", name, sizeof(name));
    for (int i = 0; name[i]; i++) if (name[i] == ',') name[i] = 0;
    ui_label(s, t, x, y, name);
    if (dev.channels == 2) output_meter(s, t, x+286, y+4, w-286, buf, dev.queued, k && !k->value);
    int at = put_num(format, 0, dev.rate);
    strcpy(format + at, dev.channels == 2 ? " Hz, stereo" : " Hz, mono");
    ui_dim_label(s, t, x, y + 24, format);
    y += 60;
    int ch = -1;
    if (ui_button(s, in, t, x, y, 128, dev.channels == 2 ? "Test left" : "Test output")) ch = 0;
    if (dev.channels == 2 && ui_button(s, in, t, x + 138, y, 128, "Test right")) ch = 1;
    knob *pan = K("balance"), *mono = K("mono"), *swap = K("swap_audio");
    if (ch >= 0) {
        int side = ch ^ (swap && swap->value);
        if (k && !k->value) result = "Unmute before testing.";
        else if (pan && !(mono && mono->value) && pan->value == (side ? 0 : 100))
            result = "Balance silences that speaker. Centre it to test.";
        else result = speaker_test(&dev, ch);
    }
    ui_dim_label(s, t, x, y + 46, result ? result : "Test tones follow the output settings below.");
    y += 74;
    if (dev.channels != 2 || !pan || !mono || !swap) return y;
    y = ui_section(s, t, x, y, w, "Channel controls");
    int old_pan = pan->value, old_mono = mono->value, old_swap = swap->value;
    y = row(s, in, t, x, y, w, "balance");
    ui_dim_label(s, t, x, y+4, "0 is left, 50 is centred, 100 is right.");
    y += 30;
    y = row(s, in, t, x, y, w, "mono");
    y = row(s, in, t, x, y, w, "swap_audio");
    ui_dim_label(s, t, x, y+4, mono->value ?
        "Mono sends the same mix to both sides." : "Swap if your speakers are wired in reverse.");
    y += 32;
    if (ui_button(s, in, t, x, y, 118, "Centre")) pan->value = 50;
    if (ui_button(s, in, t, x+128, y, 140, "Reset stereo")) {
        pan->value = 50;
        mono->value = swap->value = 0;
    }
    if (old_pan != pan->value || old_mono != mono->value || old_swap != swap->value) {
        touch();
        result = 0;
    }
    return y + UI_BTN_H + 8;
}

static int page_network(surface *s, ui_input *in, ui_theme *t, int x, int y, int w) {
    char buf[2048], adapter[96], addr[32], val[96];
    static int copied, details_copied, rejected, requested;
    int n = slurp("/sys/devices", buf, sizeof(buf)-1);
    buf[n > 0 ? n : 0] = 0;
    sys_value(buf, "network", adapter, sizeof(adapter));
    n = slurp("/sys/net", buf, sizeof(buf)-1);
    buf[n > 0 ? n : 0] = 0;
    sys_value(buf, "address", addr, sizeof(addr));
    int ready = addr[0] && strcmp(addr, "0.0.0.0");
    char state[24], wifi[256], radio[32];
    sys_value(buf, "dhcp", state, sizeof(state));
    int busy = !strcmp(state, "requesting"), failed = !strcmp(state, "failed");
    n = slurp("/sys/wifi", wifi, sizeof(wifi)-1);
    wifi[n > 0 ? n : 0] = 0;
    sys_value(wifi, "state", radio, sizeof(radio));
    int offline = !strcmp(radio, "idle") || !strcmp(radio, "looking") ||
                  !strcmp(radio, "joining") || !strcmp(radio, "failed");
    y = ui_section(s, t, x, y, w, "Network");
    ui_label(s, t, x, y, offline ? "Join a wireless network first" :
             busy ? "Requesting an address..." : ready ? "Local address configured" :
             addr[0] ? "Waiting for an address" : "No active network adapter");
    ui_dim_label(s, t, x, y + 24, adapter);
    y += 56;
    if (ui_button_primary(s, in, t, x, y, 120, "Wireless")) page = 7;
    if (ready && ui_button(s, in, t, x + 130, y, 156,
                          ticks() < copied ? "Copied" : "Copy IP address"))
        if (clip_set(addr, strlen(addr)) >= 0) copied = ticks() + 150;
    if (addr[0]) {
        int dx = ready ? 296 : 130;
        if (w < dx + 140) { dx = 0; y += UI_BTN_H + 6; }
        if (ui_button(s, in, t, x + dx, y, 140,
                      ticks() < details_copied ? "Details copied" : "Copy details")
            && clip_set(buf, strlen(buf)) >= 0) details_copied = ticks() + 150;
    }
    y += UI_BTN_H + 16;
    if (!addr[0]) {
        ui_dim_label(s, t, x, y, "Connect a supported adapter or enable networking in your VM.");
        return y + 36;
    }
    y = ui_section(s, t, x, y, w, "IPv4");
    static const char *keys[] = {"address", "netmask", "gateway", "dns", "packets", "queue", "tcp"};
    static const char *labels[] = {"IP address", "Subnet mask", "Router", "DNS server", "Packets", "Receive queue", "TCP"};
    for (int i = 0; i < 7; i++) {
        if (i == 4) y = ui_section(s, t, x, y + 10, w, "Traffic");
        sys_value(buf, keys[i], val, sizeof(val));
        ui_label(s, t, x, y, labels[i]);
        ui_dim_label(s, t, x + 135, y, val);
        y += UI_ROW;
    }
    if (offline) return y+16;
    y = ui_section(s, t, x, y+8, w, "Automatic address (DHCP)");
    if (busy) ui_label(s, t, x, y+6, "Waiting for the router...");
    else if (ui_button(s, in, t, x, y, 170, ready ? "Refresh address" : "Request address")) {
        rejected = dhcp_start() < 0;
        if (!rejected) { busy = 1; failed = 0; }
        requested = ticks() + 400;
        puts(rejected ? "settings: address request unavailable\n" : "settings: address requested\n");
    }
    const char *hint = busy ? (ready ? "Keeping your current address." : "This can take a few seconds.") :
        failed ? (ready ? "No reply. Kept your current address." : "No reply. Check the network and retry.") :
        ticks() < requested && rejected ? "Could not start. Try again." :
        ticks() < requested && ready && !busy ? "Address refreshed." :
        ready ? "Your router supplies these settings." : "Ask your router for an IP address.";
    if (w < 190 + face_w(hint, UI_FACE_BODY)) {
        y += UI_BTN_H + 6;
        ui_dim_label(s, t, x, y+5, hint);
    } else ui_dim_label(s, t, x+182, y+5, hint);
    return y + UI_BTN_H + 8;
}

/* --- time ------------------------------------------------------------------
 *
 * The zone the machine's clock is shown in: the dock, /sys/time's local time
 * and the shell's date. The names are zones.h's, the table the kernel reads
 * the file's line against, so a zone chosen here is always one it knows.
 * The time itself is the kernel's (/sys/time), so what this shows is what
 * the dock shows. What the page says it also puts on the console, as the
 * Wireless page does, for timecheck.py. */

static int zone_top = -1;          /* the first zone listed; -1 until the page is first drawn */
static char zone_said[96];

/* "UTC", "UTC+9", "UTC-3:30". */
static void offset_text(int off, char *out) {
    int a = off < 0 ? -off : off, at = 0;
    out[at++] = 'U'; out[at++] = 'T'; out[at++] = 'C';
    if (off) {
        out[at++] = off < 0 ? '-' : '+';
        at += utoa((u32)(a / 60), out + at);
        if (a % 60) {
            out[at++] = ':';
            out[at++] = (char)('0' + a % 60 / 10);
            out[at++] = (char)('0' + a % 10);
        }
    }
    out[at] = 0;
}

static void add_text(char *out, int *at, int cap, const char *s) {
    while (*s && *at < cap - 1) out[(*at)++] = *s++;
    out[*at] = 0;
}

static void add_num(char *out, int *at, int cap, int v) {
    char d[12];
    d[utoa((u32)v, d)] = 0;
    add_text(out, at, cap, d);
}

static int page_time(surface *s, ui_input *in, ui_theme *t,
                     int x, int y, int w, int h) {
    static const char *const MONTHS[12] = { "January", "February", "March", "April", "May", "June", "July",
                                            "August", "September", "October", "November", "December" };
    static const char *const DAYS[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    char buf[512];
    int n = slurp("/sys/time", buf, sizeof(buf) - 1);
    buf[n > 0 ? n : 0] = 0;
    char local[24], zone[40], off[12], summer[4];
    sys_value(buf, "local", local, sizeof(local));
    sys_value(buf, "zone", zone, sizeof(zone));
    sys_value(buf, "offset", off, sizeof(off));
    sys_value(buf, "summer", summer, sizeof(summer));
    int offset = num(off);
    char utc[12];
    offset_text(offset, utc);

    y = ui_section(s, t, x, y, w, "Where this machine is");
    char line[96];
    int at = 0;
    line[0] = 0;
    /* "2026-10-17 22:41:07" */
    if (strlen(local) >= 16) {
        int yy = num(local), mm = num(local + 5), dd = num(local + 8);
        int hh = num(local + 11), mi = num(local + 14);
        if (mm < 1 || mm > 12) mm = 1;
        add_text(line, &at, sizeof(line), DAYS[zone_weekday(zone_days_from_civil(yy, mm, dd))]);
        add_text(line, &at, sizeof(line), " ");
        add_num(line, &at, sizeof(line), dd);
        add_text(line, &at, sizeof(line), " ");
        add_text(line, &at, sizeof(line), MONTHS[mm - 1]);
        add_text(line, &at, sizeof(line), ", ");
        knob *k24 = K("clock_24");
        if (k24 && !k24->value) {
            add_num(line, &at, sizeof(line), hh % 12 ? hh % 12 : 12);
            add_text(line, &at, sizeof(line), ":");
            line[at++] = (char)('0' + mi / 10); line[at++] = (char)('0' + mi % 10); line[at] = 0;
            add_text(line, &at, sizeof(line), hh >= 12 ? " pm" : " am");
        } else {
            line[at++] = (char)('0' + hh / 10); line[at++] = (char)('0' + hh % 10);
            line[at++] = ':';
            line[at++] = (char)('0' + mi / 10); line[at++] = (char)('0' + mi % 10); line[at] = 0;
        }
    } else {
        add_text(line, &at, sizeof(line), "This machine has no clock to read.");
    }
    ui_label(s, t, x, y, line);
    y += 22;

    char where[96];
    at = 0;
    where[0] = 0;
    add_text(where, &at, sizeof(where), zone[0] ? zone : "UTC");
    add_text(where, &at, sizeof(where), ", ");
    if (!offset) add_text(where, &at, sizeof(where), "the same as UTC");
    else {
        int a = offset < 0 ? -offset : offset;
        if (a >= 60) {
            add_num(where, &at, sizeof(where), a / 60);
            add_text(where, &at, sizeof(where), a < 120 ? " hour" : " hours");
        }
        if (a % 60) {
            add_text(where, &at, sizeof(where), a >= 60 ? " " : "");
            add_num(where, &at, sizeof(where), a % 60);
            add_text(where, &at, sizeof(where), " minutes");
        }
        add_text(where, &at, sizeof(where), offset > 0 ? " ahead of UTC" : " behind UTC");
    }
    if (num(summer)) add_text(where, &at, sizeof(where), ", in summer time");
    ui_dim_label(s, t, x, y, where);
    y += 24 + UI_GAP;

    /* Said when the kernel has taken a zone, which is when /sys/time says
       so: a choice below is a write to the file, read by the kernel within
       a quarter of a second. */
    char said[96];
    at = 0;
    said[0] = 0;
    add_text(said, &at, sizeof(said), zone[0] ? zone : "UTC");
    add_text(said, &at, sizeof(said), ", ");
    add_text(said, &at, sizeof(said), utc);
    if (strcmp(said, zone_said)) {
        strcpy(zone_said, said);
        puts("settings: time zone ");
        puts(said);
        puts("\n");
    }
    /* A clock another system keeps in local time: read as UTC, it is the
       offset out, and the zone's offset added to it again. */
    y = row(s, in, t, x, y, w, "clock_local");
    y = row(s, in, t, x, y, w, "clock_net");
    char net_said[96];
    sys_value(buf, "network", net_said, sizeof(net_said));
    ui_dim_label(s, t, x, y, net_said[0] ? net_said : "not asked yet");
    y += 22 + UI_GAP;

    y = ui_section(s, t, x, y, w, "Time zone");
    int automatic = !zone_in_use[0] || zone_same(zone_in_use, "auto");
    char source[32];
    sys_value(buf, "zonefrom", source, sizeof(source));
    if (ui_button(s, in, t, x, y, 152, automatic ? "Use fixed zone" : "Use automatic")) {
        copy_into(zone_in_use, sizeof(zone_in_use), automatic ? zone : "auto", sizeof(zone_in_use));
        save();
        zone_top = -1;
    }
    const char *hint = !automatic ? "Manual selection" : !strcmp(source, "DHCP")
        ? "Automatic from the router" : !strcmp(source, "local clock")
        ? "Local clock needs a fixed zone" : "Automatic, using UTC until detected";
    ui_dim_label(s, t, x + 164, y + 6, hint);
    y += UI_BTN_H + UI_GAP;
    int total = zone_count();
    int top = y;
    int shown = (h - top - 60) / (UI_ROW + 2);
    if (shown < 1) shown = 1;
    if (shown > total) shown = total;
    /* The list opens at the zone in use, so the one chosen is in view. */
    if (zone_top < 0) {
        int in_use = zone_find(automatic ? zone : zone_in_use);
        zone_top = in_use > 0 ? in_use : 0;
    }
    if (zone_top > total - shown) zone_top = total - shown;
    if (zone_top < 0) zone_top = 0;
    int lw = w - UI_SCROLL_W - UI_GAP;
    int picked = zone_find(automatic ? zone : zone_in_use);
    for (int i = 0; i < shown; i++) {
        int z = zone_top + i;
        /* The offset outside summer: the one a zone is known by. */
        char right[12];
        offset_text(ZONES[z].offset, right);
        if (ui_row(s, in, t, x, y, lw, ZONES[z].name, right, z == picked) == 1 && (automatic || z != picked)) {
            copy_into(zone_in_use, sizeof(zone_in_use), ZONES[z].name, sizeof(zone_in_use));
            save();
        }
        y += UI_ROW + 2;
    }
    ui_scrollbar(s, t, x + w - UI_SCROLL_W, top, shown * (UI_ROW + 2), zone_top, shown, total);
    y += UI_GAP;
    ui_dim_label(s, t, x, y, "The dock's clock and the shell's date follow it.");
    return y + 24;
}

static int system_view;

static int page_system(surface *s, ui_input *in, ui_theme *t,
                       int x, int y, int w, int h) {
    static const char *const names[] = {"Devices","Performance","Details"};
    int bw = (w-2*UI_GAP)/3;
    for (int i = 0; i < 3; i++) {
        int bx = x+i*(bw+UI_GAP);
        if (i == system_view) ui_button_primary(s,in,t,bx,y,bw,names[i]);
        else if (ui_button(s,in,t,bx,y,bw,names[i])) system_view = i;
    }
    y += UI_BTN_H+UI_GAP;
    if (!system_view) {
        static const struct { const char *name; int target; } rows[] = {
            {"Network",14},{"Traffic",14},{"Wireless",7},{"Sound",13},
            {"USB audio",13},{"Bluetooth",-1},{"USB input",-1},{"Touchpad",-1},
            {"Display",5},{"Graphics",5},{"Disk",11},{"Files",11}
        };
        char data[2048], note[160];
        int n = slurp("/sys/hardware",data,sizeof(data)-1);
        data[n > 0 ? n : 0] = 0;
        y = ui_section(s,t,x,y,w,"Device Manager");
        if (n <= 0) { ui_dim_label(s,t,x,y,"Hardware report unavailable"); return y+24; }
        for (int i = 0; i < (int)(sizeof(rows)/sizeof(rows[0])); i++) {
            sys_value(data,rows[i].name,note,sizeof(note));
            if (!note[0]) continue;
            int detail = w < 430;
            int xb = detail ? x+6 : x+114;
            int rh = detail ? 48 : 34;
            int active = rows[i].target >= 0;
            if (active && ui_hit(in,x,y,w,rh)) {
                round_rect(s,x,y,w,rh,6,t->soft);
                if (in->released) { in->released = 0; page = rows[i].target; }
            }
            ui_label(s,t,x+6,y+6,rows[i].name);
            face_draw_clip(s,xb,y+(detail?26:6),xb,x+w-16,note,t->fg,UI_FACE_BODY);
            if (active) ui_dim_label(s,t,x+w-14,y+6,">");
            y += rh;
        }
        ui_dim_label(s,t,x,y+6,"Select a marked row to open its settings.");
        return y+36;
    }
    if (system_view == 1) {
        y = ui_section(s, t, x, y, w, "Memory");
        y = show_file(s, t, x, y, w, "/sys/memory", h - 60);
        y = ui_section(s, t, x, y, w, "Uptime and scheduling");
        y = show_file(s, t, x, y, w, "/sys/uptime", h - 60);
        y = ui_section(s, t, x, y, w, "Processors");
        y = show_file(s, t, x, y, w, "/sys/cpu", h - 60);
        y = ui_section(s, t, x, y, w, "Tasks");
        return show_file(s, t, x, y, w, "/sys/tasks", h - 60);
    }
    y = ui_section(s, t, x, y, w, "Driver details");
    y = show_file(s, t, x, y, w, "/sys/devices", h - 60);
    y = ui_section(s, t, x, y, w, "Screen");
    return show_file(s, t, x, y, w, "/sys/screen", h - 60);
}

/* --- storage ---------------------------------------------------------------
 *
 * How full the disk and a stick are, as the kernel counts them
 * (/sys/storage), and what the trash is holding: room the disk does not
 * have back until the trash is emptied, which nothing said anywhere before.
 * Emptying it is Files' to do (ctrl+delete twice in the trash), so this page
 * opens Files there rather than being a second way to throw things away.
 *
 * Each part takes the same height whatever it has to say, so the button is
 * where trashcheck.py works out it is. What the page shows it also says on
 * the console when that changes ("settings: storage ..."), which is what
 * the harness reads. */

#define TRASH "/home/trash"
#define VOLUME_H (22 + 18 + 22 + UI_GAP)        /* words, a bar, what is free */

static char storage_said[200];
static int  trash_counted_at = -1000;
static int  trash_things;
static u64  trash_bytes;

/* "512 bytes", "1.7 KB", "31.9 MB", "250 MB": a tenth only where it
   says something. */
static void size_text(char *out, int *at, int cap, u64 bytes) {
    static const char *const UNIT[] = { "bytes", "KB", "MB", "GB", "TB" };
    int u = 0;
    u64 scale = 1;
    while (u < 4 && bytes >= scale * 1024) { scale *= 1024; u++; }
    u64 whole = bytes / scale, tenths = (bytes % scale) * 10 / scale;
    add_num(out, at, cap, (int)whole);
    if (u >= 1 && whole < 100 && tenths) {
        add_text(out, at, cap, ".");
        add_num(out, at, cap, (int)tenths);
    }
    add_text(out, at, cap, " ");
    add_text(out, at, cap, UNIT[u]);
}

/* "N KiB, M KiB free", a /sys/storage line; 0 for "none". */
static int storage_line(const char *buf, const char *key, u64 *total, u64 *free_b) {
    char v[64];
    sys_value(buf, key, v, sizeof(v));
    const char *p = v;
    if (*p < '0' || *p > '9') return 0;
    u64 a = 0, b = 0;
    while (*p >= '0' && *p <= '9') a = a * 10 + (u64)(*p++ - '0');
    while (*p && (*p < '0' || *p > '9')) p++;
    while (*p >= '0' && *p <= '9') b = b * 10 + (u64)(*p++ - '0');
    *total = a * 1024;
    *free_b = b * 1024;
    return a > 0;
}

/* What is used of a volume, in words and as a bar, and what is free. */
static int space_line(surface *s, ui_theme *t, int x, int y, int w,
                      u64 total, u64 free_b, char *said, int *sat, int scap) {
    u64 used = total > free_b ? total - free_b : 0;
    char line[96];
    int at = 0;
    line[0] = 0;
    size_text(line, &at, sizeof(line), used);
    add_text(line, &at, sizeof(line), " used of ");
    size_text(line, &at, sizeof(line), total);
    ui_label(s, t, x, y, line);
    add_text(said, sat, scap, line);

    int bw = w < 420 ? w : 420;
    int fill_w = total ? (int)(used * (u64)bw / total) : 0;
    if (used && fill_w < 3) fill_w = 3;      /* a little used is not nothing */
    round_rect(s, x, y + 22, bw, 10, 5, mix(t->panel, t->fg, 20));
    round_rect(s, x, y + 22, fill_w, 10, fill_w < 10 ? fill_w / 2 : 5, t->accent);

    char fr[48];
    at = 0;
    fr[0] = 0;
    size_text(fr, &at, sizeof(fr), free_b);
    add_text(fr, &at, sizeof(fr), " free");
    ui_dim_label(s, t, x, y + 40, fr);
    return y + VOLUME_H;
}

/* Everything under the trash: the things in it, as Files lists them (no
   names with a dot first, which is where its .where note is), and the bytes
   of all they hold. A folder put in the trash is walked to a depth no
   folder on this machine reaches, to keep a loop of any kind finite. */
static void trash_walk(const char *path, int depth, int *things, u64 *bytes) {
    zelr_stat st;
    char child[256];
    for (int i = 0; readdir(path, i, &st) == 1; i++) {
        if (depth == 0 && st.name[0] == '.') continue;
        if (depth == 0) (*things)++;
        if (!st.is_dir) { *bytes += st.size; continue; }
        if (depth >= 8) continue;
        int at = 0;
        child[0] = 0;
        add_text(child, &at, sizeof(child), path);
        add_text(child, &at, sizeof(child), "/");
        add_text(child, &at, sizeof(child), st.name);
        if (at < (int)sizeof(child) - 1) trash_walk(child, depth + 1, things, bytes);
    }
}

static int page_storage(surface *s, ui_input *in, ui_theme *t,
                        int x, int y, int w) {
    char buf[256];
    int n = slurp("/sys/storage", buf, sizeof(buf) - 1);
    buf[n > 0 ? n : 0] = 0;

    char said[200];
    int sat = 0;
    said[0] = 0;
    u64 total, free_b;

    y = ui_section(s, t, x, y, w, "This disk");
    add_text(said, &sat, sizeof(said), "disk ");
    if (storage_line(buf, "disk", &total, &free_b)) {
        y = space_line(s, t, x, y, w, total, free_b, said, &sat, sizeof(said));
    } else {
        ui_dim_label(s, t, x, y, "No disk: files are kept in memory until the machine stops.");
        add_text(said, &sat, sizeof(said), "none");
        y += VOLUME_H;
    }

    y = ui_section(s, t, x, y, w, "Stick");
    add_text(said, &sat, sizeof(said), "; stick ");
    if (storage_line(buf, "stick", &total, &free_b)) {
        y = space_line(s, t, x, y, w, total, free_b, said, &sat, sizeof(said));
    } else {
        ui_dim_label(s, t, x, y, "No stick in.");
        add_text(said, &sat, sizeof(said), "none");
        y += VOLUME_H;
    }

    /* Counted again once a second while the page is open: Files may be
       putting things in it beside this window. */
    if (ticks() - trash_counted_at >= 100) {
        trash_things = 0;
        trash_bytes = 0;
        trash_walk(TRASH, 0, &trash_things, &trash_bytes);
        trash_counted_at = ticks();
    }
    ui_due(trash_counted_at + 100);

    y = ui_section(s, t, x, y, w, "Trash");
    char line[96];
    int at = 0;
    line[0] = 0;
    if (trash_things) {
        add_num(line, &at, sizeof(line), trash_things);
        add_text(line, &at, sizeof(line), trash_things == 1 ? " thing, " : " things, ");
        size_text(line, &at, sizeof(line), trash_bytes);
    } else {
        add_text(line, &at, sizeof(line), "empty");
    }
    ui_label(s, t, x, y, trash_things ? line : "Empty.");
    add_text(said, &sat, sizeof(said), "; the trash ");
    add_text(said, &sat, sizeof(said), line);
    y += 22;
    ui_dim_label(s, t, x, y, "Kept until it is emptied: ctrl+delete twice in it.");
    y += 22 + UI_GAP;
    if (ui_button(s, in, t, x, y, 170, "open the trash"))
        spawn_arg("/bin/files", TRASH);
    y += UI_BTN_H + UI_GAP;

    if (strcmp(said, storage_said)) {
        strcpy(storage_said, said);
        puts("settings: storage ");
        puts(said);
        puts("\n");
    }
    return y;
}

/* --- the lock --------------------------------------------------------------
 *
 * The screen lock's password (the desktop's alt+L, wm.c lock_screen). Kept as
 * /cfg/lock, "SALT HEX": a salt of sixteen hex digits from the kernel's
 * random numbers and the hex of SHA-256 over the salt and the password
 * (sha256.h), which the kernel checks with its own. The password itself is
 * never written, and the field is a secret one (never copied). Its layout
 * is lockcheck.py's to click: the field and its buttons on one row under
 * the heading and a line. */
#define LOCK_FILE "/cfg/lock"

static char lock_pass[48];
static ui_field lock_field = { lock_pass, sizeof(lock_pass), 0, 0, 0, 1 };
static char lock_said[24];

static int lock_is_set(void) {
    zelr_stat st;
    return stat(LOCK_FILE, &st) == 0 && !st.is_dir && st.size > 0;
}

static void lock_set(void) {
    if (!lock_pass[0]) { puts("settings: lock needs a password to set\n"); return; }
    u8 raw[8];
    if (random_bytes(raw, sizeof(raw)) != (long)sizeof(raw))
        for (int i = 0; i < 8; i++) raw[i] = (u8)(ticks() >> (i * 3));
    static const char HEX[] = "0123456789abcdef";
    char line[100];
    int n = 0;
    for (int i = 0; i < 8; i++) { line[n++] = HEX[raw[i] >> 4]; line[n++] = HEX[raw[i] & 15]; }
    u8 msg[16 + sizeof(lock_pass)], d[32];
    int m = 0;
    for (int i = 0; i < 16; i++) msg[m++] = (u8)line[i];
    for (int i = 0; lock_pass[i]; i++) msg[m++] = (u8)lock_pass[i];
    jc_sha256(msg, (u32)m, d);
    line[n++] = ' ';
    for (int i = 0; i < 32; i++) { line[n++] = HEX[d[i] >> 4]; line[n++] = HEX[d[i] & 15]; }
    line[n++] = '\n';
    memset(msg, 0, sizeof(msg));
    memset(lock_pass, 0, sizeof(lock_pass));
    lock_field.len = lock_field.cursor = 0;
    lock_field.focused = 0;
    mkdir("/cfg");
    if (spit(LOCK_FILE, line, n) == n) puts("settings: lock password set\n");
    else puts("settings: lock password could not be written\n");
}

static void lock_clear(void) {
    unlink(LOCK_FILE);
    puts("settings: lock password taken away\n");
}

static int page_lock(surface *s, ui_input *in, ui_theme *t, int x, int y, int w) {
    y = ui_section(s, t, x, y, w, "Lock the screen");
    ui_dim_label(s, t, x, y, "alt+L locks it, as does Lock the screen in the launcher.");
    y += 22 + UI_GAP;
    for (int ki = 0; ki < in->nkeys && lock_field.focused; ki++) {
        if (in->keys[ki] == '\n') lock_set();
        else ui_field_key(&lock_field, in->keys[ki]);
    }
    password_field(s, in, t, x, y, 240, &lock_field, "New password");
    if (ui_button_primary(s, in, t, x + 240 + UI_GAP, y, 90, "set")) lock_set();
    if (ui_button(s, in, t, x + 240 + UI_GAP + 90 + UI_GAP, y, 110, "Remove")) lock_clear();
    y += UI_BTN_H + UI_GAP * 2;
    int set = lock_is_set();
    ui_label(s, t, x, y, set ? "A password is set." : "No password: the lock opens with return.");
    y += 24 + UI_GAP;
    y = row(s, in, t, x, y, w, "lock_after");
    ui_dim_label(s, t, x, y, "Set to 0 to disable automatic locking. Audio keeps the screen awake.");
    const char *state = set ? "a password is set" : "no password";
    if (strcmp(state, lock_said)) {
        strcpy(lock_said, state);
        puts("settings: lock ");
        puts(state);
        puts("\n");
    }
    return y + 24;
}

static int page_about(surface *s, ui_input *in, ui_theme *t,
                      int x, int y, int w, int h) {
    (void)in;
    y = ui_section(s, t, x, y, w, "This system");
    y = show_file(s, t, x, y, w, "/sys/version", h - 60);
    y = ui_section(s, t, x, y, w, "Uptime");
    y = show_file(s, t, x, y, w, "/sys/uptime", h - 60);
    y = ui_section(s, t, x, y, w, "Network");
    y = show_file(s, t, x, y, w, "/sys/net", h - 60);
    return y;
}

/* --- the window ----------------------------------------------------------- */

int main(int argc, char **argv) {
    /* "settings storage" opens on that page, for the shell, a harness, or
       anything else that wants to send somebody to one. */
    for (int i = 0; argc > 1 && i < N_PAGES; i++) {
        const char *a = argv[1], *b = PAGES[i];
        while (*a && *b && (*a | 32) == (*b | 32)) { a++; b++; }
        if (!*a && !*b) page = i;
    }

    if (argc > 1 && !strcmp(argv[1],"devices")) page = 10;
    if (argc > 1 && !strcmp(argv[1],"performance")) { page = 10; system_view = 1; }
    int win = win_create("Settings", 700, 580);
    settings_win = win;
    if (win < 0) exit(1);
    win_allow_resize(win);
    win_want_escape(win);

    knobs_load();
    colours_load();
    zone_load();

    ui_input in;
    memset(&in, 0, sizeof(in));
    int since_reload = 0, side = 0, offset = 0, max_offset = 0, last_visible = 0;

    for (;;) {
        int w = win_width(win), h = win_height(win);
        u32 *px = win_surface(win);
        if (!px || w <= 0 || h <= 0) break;
        surface s = { px, w, h };

        /* Re-read every frame, so the window recolours itself the moment a
           choice is made rather than on the next launch. */
        ui_theme t = ui_load_theme();

        ui_begin(&in);
        win_event ev;
        int closing = 0;
        while (win_poll(win, &ev)) {
            if (ev.type == WIN_EV_CLOSE) { closing = 1; break; }
            ui_feed(&in, &ev);
        }
        if (closing) { flush(0); break; }
        if (trial_width) {
            confirm_size(&s, &in, &t);
            win_commit(win);
            ui_wait(win);
            continue;
        }
        int old_page = page;
        int visible = (h - UI_ROW - UI_PAD) / (UI_ROW + 2);
        if (visible < 1) visible = 1;
        if (visible > N_PAGES) visible = N_PAGES;
        for (int ki = 0; ki < in.nkeys; ki++) {
            u32 k = in.keys[ki];
            if (KEY_CTRL(k) && key_ctrl_letter(k) == 'g') {
                page = 8;
                clear_search();
                search.focused = 1;
            } else if (k == KEY_PAGE_UP || k == KEY_PAGE_DOWN) {
                int step = k == KEY_PAGE_UP ? -1 : 1;
                if (page == 8) scroll += step * (h > 120 ? (h - 90) / ROW_H : 1);
                else if (page == 6) zone_top += step * 5;
                else offset += step * (h > 100 ? h - 80 : ROW_H);
            } else if (page == 8 && (search.focused || k == 27)) {
                if (k == 27) { clear_search(); search.focused = 0; }
                else if (k == '\n') search.focused = 0;
                else if (k == KEY_UP || k == KEY_DOWN) scroll += k == KEY_UP ? -1 : 1;
                else { ui_field_key(&search, k); scroll = 0; }
            } else if (k == KEY_UP && page > 0) page--;
            else if (k == KEY_DOWN && page < N_PAGES - 1) page++;
        }
        if (page != old_page || visible != last_visible) {
            last_visible = visible;
            if (page < side) side = page;
            if (page >= side + visible) side = page - visible + 1;
        }
        if (in.scroll) {
            if (in.mx < SIDEBAR_W && visible < N_PAGES) side += in.scroll;
            else if (page == 6 && zone_top >= 0) zone_top += in.scroll;
            else if (page == 8) scroll += in.scroll;
            else offset += in.scroll * ROW_H;
        }
        if (side > N_PAGES - visible) side = N_PAGES - visible;
        if (side < 0) side = 0;

        /* The volume can change from the dock while this window is open,
           and a knob table read once at startup would then be showing a
           number the machine has moved on from. Four times a second, which
           is what the window manager gives the file -- by the clock now that
           the loop only goes round when something happens, and the wait
           below is told when the next one is due. */
        if (ticks() - since_reload >= 25 && !dirty && !in.down) {
            since_reload = ticks();
            knobs_load();
            zone_load();
        }
        ui_due(since_reload + 25);

        fill(&s, t.bg);

        /* The sidebar, which is what makes this a settings application
           rather than one long column of controls. */
        rect(&s, 0, 0, SIDEBAR_W, h, t.panel);
        rect(&s, SIDEBAR_W - 1, 0, 1, h, t.line);
        for (int i = side; i < side + visible; i++) {
            int iy = UI_PAD + (i - side) * (UI_ROW + 2);
            if (ui_row(&s, &in, &t, 0, iy, SIDEBAR_W - 1, PAGES[i], 0,
                       i == page) == 1)
                page = i;
        }

        int x = SIDEBAR_W + UI_PAD * 2;
        int cw = w - x - UI_PAD * 2;
        if (old_page != page) {
            offset = max_offset = 0;
            if (page != 8) search.focused = 0;
            if (page != 5) width_field.focused = height_field.focused = 0;
            if (page != 7) { wifi_clear_password(); wifi_pick[0] = 0; wifi_checked = wifi_count_said = 0; }
            if (old_page == 12) {
                memset(lock_pass, 0, sizeof(lock_pass));
                lock_field.len = lock_field.cursor = lock_field.focused = 0;
            }
            in.nkeys = 0;
        }
        if (in.my >= h - UI_ROW) in.released = in.pressed = 0;
        if (offset > max_offset) offset = max_offset;
        if (offset < 0) offset = 0;
        int y = UI_PAD - offset;

        int painted_page = page;
        switch (page) {
        case 0: y = page_colours(&s, &in, &t, x, y, cw); break;
        case 1: y = page_dock(&s, &in, &t, x, y, cw); break;
        case 2: y = page_windows(&s, &in, &t, x, y, cw); break;
        case 3: y = page_desktop(&s, &in, &t, x, y, cw); break;
        case 4: y = page_behaviour(&s, &in, &t, x, y, cw); break;
        case 5: y = page_screen(&s, &in, &t, x, y, cw); break;
        case 6: y = page_time(&s, &in, &t, x, y, cw, h); break;
        case 7: y = page_wireless(&s, &in, &t, x, y, cw); break;
        case 8: y = page_everything(&s, &in, &t, x, y, cw, h); break;
        case 9: y = page_file(&s, &in, &t, x, y, cw, h); break;
        case 10: y = page_system(&s, &in, &t, x, y, cw, h); break;
        case 11: y = page_storage(&s, &in, &t, x, y, cw); break;
        case 12: y = page_lock(&s, &in, &t, x, y, cw); break;
        case 13: y = page_sound(&s, &in, &t, x, y, cw); break;
        case 14:
            y = page_network(&s, &in, &t, x, y, cw);
            break;
        default: y = page_about(&s, &in, &t, x, y, cw, h); break;
        }

        /* Links between Network and Wireless navigate during painting.
           Recompute the scroll range using the destination on the next frame. */
        if (page != painted_page) {
            if (painted_page == 7) { wifi_clear_password(); wifi_pick[0] = 0; wifi_checked = wifi_count_said = 0; }
            offset = max_offset = last_visible = 0;
            ui_due(ticks() + 1);
        } else max_offset = page == 6 || page == 8 ? 0 : y + offset + UI_ROW + UI_PAD - h;
        if (offset && offset > max_offset) ui_due(ticks() + 1);
        if (trial_width) ui_due(ticks()+1);
        flush(in.down);

        const char *msg = save_failed ? "Could not save /zelr.cfg" : "Changes apply immediately. Ctrl+G to find settings.";
        if (saved_at && ticks() - saved_at < 90) { msg = "saved to /zelr.cfg"; ui_due(saved_at + 90); }
        ui_statusbar(&s, &t, w, h, msg, PAGES[page]);

        win_commit(win);
        ui_wait(win);          /* until something happens or is due to */
    }

    win_close(win);
    exit(0);
}
