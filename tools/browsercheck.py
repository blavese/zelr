"""The browser, driven the way a person drives one.

None of this reads text off the screen. What it does instead is compare one
render against another, which turns out to be a stronger question than "is
the right word there":

  the same page sent two different ways has to come out identical, so the
  chunked decoder is checked against the plain one rather than against an
  idea of what chunked decoding looks like

  going somewhere and coming back has to land on the same pixels, so the
  history, the second fetch and the whole layout are checked at once

  a link has to be findable by its colour and clickable where it is drawn,
  so the hit testing is checked against the drawing rather than against the
  layout that produced both

  python tools/browsercheck.py [--keep]
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import (Guest, Checks, build_once, centre_of,      # noqa: E402
                     count_in, count_near, ROOT)
from webserver import Server                                    # noqa: E402
import webserver                                                # noqa: E402

DISK = os.path.join(ROOT, "browsercheck.%d.img" % os.getpid())

SCREEN_W, SCREEN_H = 1024, 768

# Where the window lands, worked out the way winsrv.c works it out: past the
# desktop's icon column, one cascade step in because the terminal took the
# first, and pulled back on to the screen if it would not fit.
WM_BORDER, WM_TITLE_H = 1, 32
WM_TOP = WM_BORDER + WM_TITLE_H
#
# The icon column is where wm_icons_right() says it is, and it moved: the
# cells went from 78 wide to 92 and their left inset from 14 to 18, which
# put every control in this window eighteen pixels right of where the clicks
# below were aimed. The window opened, drew, and did nothing when pressed,
# and what that reported was a browser that would not follow a link.
ICON_LEFT, ICON_CELL_W = 18, 92
CASCADE_X = ICON_LEFT + ICON_CELL_W + 14

# The dock, because the work area is what the vertical clamp is measured
# against.
DOCK_H, DOCK_GAP = 44, 14
WORK_H = SCREEN_H - DOCK_H - DOCK_GAP

WIN_CW, WIN_CH = 860, 620
WIN_X = CASCADE_X + 48
WIN_Y = 36 + 38

# Pulled back on to the screen, both ways, the way winsrv.c does it. The
# horizontal clamp was here and the vertical one was not, which was fine
# while it never fired: a twenty pixel title bar and a work area reaching to
# thirty four from the bottom left a six hundred and twenty pixel window at
# seventy four still fitting. A thirty two pixel title bar and a dock that
# floats clear of the edge take thirty two pixels out of that between them,
# so the window is lifted eighteen pixels and everything in its toolbar went
# with it.
if WIN_X > SCREEN_W - (WIN_CW + WM_BORDER * 2):
    WIN_X = SCREEN_W - (WIN_CW + WM_BORDER * 2)
if WIN_Y > WORK_H - (WIN_CH + WM_TOP + WM_BORDER):
    WIN_Y = WORK_H - (WIN_CH + WM_TOP + WM_BORDER)
if WIN_X < 0:
    WIN_X = 0
if WIN_Y < 0:
    WIN_Y = 0

INNER_X = WIN_X + WM_BORDER
INNER_Y = WIN_Y + WM_TOP

# And the pieces of it, the way browser.c lays them out.
UI_PAD, UI_GAP, UI_BTN_H, UI_ROW, UI_SCROLL_W = 8, 6, 30, 26, 10
TOOLBAR_H = UI_PAD + UI_BTN_H + UI_PAD

BACK = (INNER_X + UI_PAD + 17, INNER_Y + UI_PAD + UI_BTN_H // 2)
BAR_X = INNER_X + UI_PAD + 34 + 4 + 34 + UI_GAP + 62 + UI_GAP
BAR = (BAR_X + 200, INNER_Y + UI_PAD + UI_BTN_H // 2)

VIEW_X = INNER_X + 3
VIEW_Y = INNER_Y + TOOLBAR_H + 3
VIEW_W = WIN_CW - 6 - UI_SCROLL_W
VIEW_H = WIN_CH - (TOOLBAR_H + 3) - UI_ROW - 3
PAGE = (VIEW_X + 2, VIEW_Y + 2, VIEW_X + VIEW_W - 2, VIEW_Y + VIEW_H - 2)

# The toolbar, down to the top of the page: nothing the page draws belongs in it.
TOOLBAR = (INNER_X, INNER_Y, INNER_X + WIN_CW, VIEW_Y + 2)

# Where the pointer goes to be out of the way.
#
# Two checks here compare one rendering of a page against another and want
# them identical, and the pointer is drawn by the window manager like
# everything else: a picture with it inside the rectangle being compared
# cannot match one without it.
#
# It used to park at the right hand edge of the screen, a few pixels clear
# of the page. Then the icon column grew, the window cascaded further right,
# and those few pixels became none: the pointer sat in the page, and "going
# back" compared a page with a pointer on it against the same page without
# one. What it reported was a browser that would not go back. It had gone
# back.
#
# Left of the window and below the page, which is wallpaper, and worked out
# from PAGE rather than from the screen so it cannot drift back in.
PARK = (PAGE[0] - 60, PAGE[3] + 8)
assert 0 < PARK[0] < PAGE[0], "the pointer is parked inside the page"

# The accent, which is what a link is drawn in. The second preset is what a
# machine nobody has touched starts with.
LINK = (0x6E, 0x8A, 0xE8)
PAPER = (0xFF, 0xFF, 0xFF)

# The colour of the picture the server serves, and of the drawing. Nothing
# else on the screen is this, so counting it asks whether the thing arrived,
# decoded and reached the glass -- three separate things, one number.
LOGO = (0xE1, 0x1D, 0x48)
CANVAS_FILL = (0x1E, 0x90, 0xA0)      # /canvas: what the script fills it with
CANVAS_DISC = (0xA0, 0x50, 0x1E)      # and the circle drawn on it later
PSEUDO_GREEN = (0x20, 0xB0, 0x60)     # /pseudo: the block its ::before makes
WENT_ON = (0x60, 0x40, 0xC0)          # /inserted: its timers went on while its script came
TOGETHER = (0x1E, 0x90, 0x80)         # /together: its six files ran in the order written
SHEET_LAST = (0xB0, 0x70, 0x10)       # /sheets: the last of its four sheets won
BASED_SHEET = (0x2A, 0x8A, 0x9A)      # /based/: its sheet, found through its <base href>
BASED_SCRIPT = (0x7A, 0x2A, 0x9A)     # and its script
DYN_OK = (0x2A, 0x5A, 0x9A)           # /dyn: an import() made while the page's requests hold every way out
EMPTY_OK = (0x2A, 0x9A, 0x5A)         # /empty: its empty sheet told load, its empty module's importer run
SPRITE_INK = (0x7B, 0x2D, 0xB5)       # /sprite: the icon drawn from /sprite.svg#mark
BGJS_INK = (0x1C, 0x8C, 0x8C)         # /bgjs: a background picture a script set once the page was up
KEYS_INK = (0x8C, 0x28, 0x5A)         # /keys: its box once it heard "/", "go" and Return
MANY_INK = (0x50, 0x78, 0x28)         # /many: each of its sixty pictures
PASTE_INK = (0x5A, 0x8C, 0x28)        # /paste: its box once its field holds the address pasted
TAB_INK = (0x28, 0x78, 0x5A)          # /tab: its box once each field holds what was typed into it
BIG_INK = (0x28, 0x50, 0x78)          # /bigpic: the picture far wider than it is drawn
BIG_TOLD = (0x78, 0x28, 0x5A)         # and the box its script colours when the natural size is right
RR_INK = (0x28, 0x78, 0x50)           # /rerender: its 100 pictures, in elements its script made again
FILL_INK = (0x1E, 0x5A, 0x8C)         # /svgfill: a drawing painted by its style sheet, not its attribute
SEEN_INK = (0x0A, 0x7A, 0x3C)         # /cut: the line a max-height box shows
CUT_INK = (0xB4, 0x14, 0x8C)          # and the lines it cuts off, never on the screen
SHEET_THIRD = (0x50, 0xD0, 0x50)      # and the one before it, which must not have
STOOD = (0xC0, 0x30, 0x30)            # and the block it draws when they did not

# The colour /styled asks for its band to be. Nothing else on the screen is
# this colour, so counting it is the same question as "was the sheet read".
BAND = (0x1D, 0x4E, 0xD8)

# The colour a page's script turns a band that starts as BAND (/restyled,
# /big-script): the script ran, all of it, and what it wrote was drawn.
GREEN = (0x00, 0xB0, 0x50)


def region(px, w, rect):
    x0, y0, x1, y1 = rect
    out = bytearray()
    for y in range(y0, y1):
        out += px[(y * w + x0) * 3:(y * w + x1) * 3]
    return bytes(out)


def page_now(mon, name):
    """One picture, taken now. Only page_settled should want this.

    Everything else here either compares two renderings byte for byte or
    counts a colour in one, and both of those are questions about a page
    that finished drawing. Taking the picture immediately answers a
    different question -- what was on the screen at that instant -- and the
    difference shows up as a browser that cannot follow a redirect, or a
    style sheet that was not applied, on a host busy enough that the draw
    had not caught up. Four of the checks below used to do that, and failed
    in a different combination every run."""
    w, h, px, ppm = mon.screen(name)
    return region(px, w, PAGE), px, w, ppm


def page_settled(mon, name, steady=3, gap=0.4, tries=40):
    """The page once it has stopped changing, and stayed stopped.

    Two checks here compare one rendering against another and want them to
    be identical, which means the picture has to be of a page that finished
    drawing. A fixed sleep cannot promise that: a page delivered in chunks
    takes as long as it takes, and a picture taken in the middle of it
    differs from the same page delivered whole -- which reads as the chunked
    decoder being wrong when what happened was that nobody waited.

    Two identical frames four tenths of a second apart is not that either.
    It is "nothing changed in four hundred milliseconds", which happens in
    the middle of a draw often enough that the chunked check failed about
    one run in three. Measured on a run where both pages did finish, the two
    renders came out identical to the byte, so the decoder was never what
    was wrong.

    Three frames, spanning about a second, is a pause a draw does not
    survive. It costs one more screenshot on a page that had already
    stopped.
    """
    same = 0
    last = None
    got = None
    for _ in range(tries):
        now, px, w, ppm = page_now(mon, name)
        got = (now, px, w, ppm)
        if last is not None and now == last:
            same += 1
            if same >= steady - 1:
                return got
        else:
            same = 0
        last = now
        time.sleep(gap)
    return got if got else page_now(mon, name)


def go(vm, mon, url, settle=9.0, was=None, name="br-going"):
    """Type an address into the bar, the way a person would, and wait for the
    page to change.

    Waiting for the page rather than sleeping at it. This used to sleep a
    fixed nine seconds and then take its picture, which is too long for a
    page that arrived at once and not long enough for one that did not: on a
    host running a dozen machines, five checks in a row reported that the
    browser had not navigated when what had happened was that nobody waited.

    `was` is the page as it looked before, so there is something to compare
    against. Without it this falls back to the old sleep, which is right for
    the first page — there is nothing on screen yet for it to differ from.
    """
    mon.click(*BAR)
    time.sleep(1.0)
    vm.type(url + "\n")

    if was is None:
        time.sleep(settle)
    else:
        # A generous ceiling, because reaching it is a real failure and not
        # a slow machine. One connection at a time is all this kernel's TCP
        # does, so an address asked for straight after a redirect waits for
        # the last one to finish with the socket before it can start.
        mon.wait_screen(name,
                        lambda w, h, px: region(px, w, PAGE) != was,
                        timeout=settle + 30)

    mon.move_to(*PARK)                      # the pointer off the page
    time.sleep(0.8)


def main():
    keep = "--keep" in sys.argv
    build_once()
    c = Checks("the browser")

    with Server() as srv:
        vm = Guest(DISK, memory=256, extra=srv.qemu_args())
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            time.sleep(6)
            mon = vm.monitor()

            vm.type("browser http://%s/\n" % srv.host)
            time.sleep(14)
            mon.move_to(*PARK)
            time.sleep(1.0)

            first, px, w, shot = page_settled(mon, "br-first")
            c.add("a page off a real server is drawn in the window",
                  len(set(first)) > 8, shot)
            c.add("and it is on paper rather than on the desktop",
                  count_in(px, w, PAGE, PAPER) > 200000, shot)

            # The page's own find, independent of desktop search.
            mon.send("sendkey ctrl-g", settle=0.4)
            vm.type("ITEM")
            selected = (0xAC, 0xCE, 0xF7)
            w1, h1, p1, shot1, matched = mon.wait_screen(
                "br-find", lambda w, h, p: count_in(p, w, PAGE, selected) > 80, timeout=12)
            c.add("find on page highlights a word regardless of case", matched, shot1)
            mon.send("sendkey ret", settle=0.5)
            w2, h2, p2, shot2, advanced = mon.wait_screen(
                "br-next", lambda w, h, p: count_in(p, w, PAGE, selected) > 80
                and region(p, w, PAGE) != region(p1, w1, PAGE), timeout=12)
            c.add("Enter moves to the next match", advanced, shot2)
            mon.send("sendkey up", settle=0.4)
            _, _, _, shot3, prev = mon.wait_screen(
                "br-prev", lambda w, h, p: region(p, w, PAGE) == region(p1, w1, PAGE), timeout=12)
            c.add("Up returns to the previous match", prev, shot3)
            mon.send("sendkey ctrl-g", settle=0.4)
            _, _, _, shot, again = mon.wait_screen(
                "br-repeat", lambda w, h, p: region(p, w, PAGE) == region(p2, w2, PAGE), timeout=6)
            c.add("Ctrl+G repeats the current search", again, shot)
            mon.send("sendkey ctrl-shift-g", settle=0.4)
            _, _, _, shot, back = mon.wait_screen(
                "br-reverse", lambda w, h, p: region(p, w, PAGE) == region(p1, w1, PAGE), timeout=6)
            c.add("Ctrl+Shift+G goes to the previous match", back, shot)
            mon.send("sendkey esc", settle=0.3)
            mon.send("sendkey ctrl-g", settle=0.4)
            vm.type("to another")
            _, _, _, shot4, phrase = mon.wait_screen(
                "br-phrase", lambda w, h, p: count_in(p, w, PAGE, selected) > 350, timeout=12)
            c.add("a phrase finds both words", phrase, shot4)
            mon.send("sendkey esc", settle=0.4)
            _, _, _, shot5, cleared = mon.wait_screen(
                "br-escape", lambda w, h, p: region(p, w, PAGE) == first, timeout=12)
            c.add("Escape leaves the page as it was", cleared, shot5)
            mon.send("sendkey ctrl-l", settle=0.3)
            vm.type("about:history")
            mon.send("sendkey f5", settle=0.5)
            reloaded, _, _, shot = page_settled(mon, "br-reload")
            c.add("F5 reloads the committed page despite an unfinished address", reloaded == first, shot)
            mon.send("sendkey ctrl-equal", settle=0.6)
            _, _, _, shot, zoom = mon.wait_screen(
                "br-zoom", lambda w, h, p: region(p, w, PAGE) != first, timeout=6)
            c.add("Ctrl+= enlarges the page", zoom, shot)
            mon.send("sendkey ctrl-0", settle=0.6)
            _, _, _, shot, normal = mon.wait_screen(
                "br-reset", lambda w, h, p: region(p, w, PAGE) == first, timeout=6)
            c.add("Ctrl+0 restores the original layout", normal, shot)
            if "--find-only" in sys.argv:
                # Exercise both right-hand toolbar buttons without public network access.
                right = INNER_X + WIN_CW - UI_PAD
                mon.click(right - 40 - UI_GAP - 35, BAR[1])
                _, _, _, shot, changed = mon.wait_screen(
                    "br-history", lambda w, h, p: region(p, w, PAGE) != first, timeout=8)
                c.add("History opens from the toolbar", changed, shot)
                mon.send("sendkey ctrl-l", settle=0.3)
                vm.type("http://%s/" % srv.host)
                mon.click(right - 20, BAR[1])
                _, _, _, shot, returned = mon.wait_screen(
                    "br-go", lambda w, h, p: region(p, w, PAGE) == first, timeout=15)
                c.add("Go loads the typed URL", returned, shot)
                return c.report(keep=keep)

            # --- a link, found where it is drawn ---------------------------
            spot = centre_of(px, w, SCREEN_H, LINK, within=PAGE)
            c.add("the one link on it is drawn in the accent",
                  spot is not None, shot)

            if spot is None:
                return c.report(keep=keep)

            w2, h2, px2, shot2, moved = mon.click_for(
                spot[0], spot[1], "br-second",
                lambda w, h, px: region(px, w, PAGE) != first, timeout=30)
            c.add("clicking it goes to the page it points at", moved, shot2)
            mon.move_to(*PARK)
            time.sleep(0.8)
            second, px2, w2, shot2 = page_settled(mon, "br-second-still")
            c.add("which is a different page from the one before it",
                  second != first, shot2)

            # --- and back --------------------------------------------------
            w3, h3, px3, shot3, back = mon.click_for(
                BACK[0], BACK[1], "br-back",
                lambda w, h, px: region(px, w, PAGE) == first, timeout=30)
            c.add("going back lands on the first page again, pixel for pixel",
                  back, shot3)

            # --- the same page, framed two ways ----------------------------
            #
            # One with a length on it and one in chunks. If the chunked
            # decoder loses a byte or keeps a size line, the two renders are
            # not the same, and nothing else here would notice.
            # They are meant to come out identical, which is what makes
            # them awkward to arrive at: a page that renders the same as the
            # one before it cannot be told from never having left. Each is
            # reached from a page that looks like neither, so the journey
            # visibly changes something and the settle below has a finished
            # page to settle on.
            go(vm, mon, "http://%s/bare" % srv.host, settle=6.0)
            go(vm, mon, "http://%s/measured" % srv.host, settle=8.0)
            measured, _, _, shotm = page_settled(mon, "br-measured")
            c.add("a page with every shape in it renders",
                  len(set(measured)) > 8, shotm)

            go(vm, mon, "http://%s/bare" % srv.host, settle=6.0)
            go(vm, mon, "http://%s/framed" % srv.host, settle=8.0)
            framed, _, _, shotf = page_settled(mon, "br-framed")
            c.add("and the same page sent in chunks renders identically",
                  framed == measured, shotf)

            # Escaping the first line used to overwrite the following text
            # in the response buffer. Compare against already escaped HTML.
            go(vm, mon, "http://%s/escaped" % srv.host, was=framed)
            reference_loaded = vm.wait_serial("/escaped -- ", timeout=30)
            reference, _, _, shot = page_settled(mon, "br-reference")
            c.add("the reference text is visible", reference_loaded and len(set(reference)) > 8, shot)
            go(vm, mon, "http://%s/bare" % srv.host, was=reference)
            bare, _, _, _ = page_settled(mon, "br-between")
            go(vm, mon, "http://%s/literal" % srv.host, was=bare)
            literal_loaded = vm.wait_serial("/literal -- ", timeout=30)
            literal, _, _, shot = page_settled(mon, "br-literal")
            c.add("plain text survives expanding ampersands and angle brackets",
                  literal_loaded and literal == reference and literal != bare, shot)

            # --- style sheets ----------------------------------------------
            #
            # The strong form of this question is not "did the page render",
            # which it does with no sheets at all. It is whether the same
            # markup looks different with its sheets and without them, which
            # fails both when the sheets are ignored and when they are
            # applied to the wrong elements.
            go(vm, mon, "http://%s/styled" % srv.host, settle=12.0,
               was=literal, name="br-going-styled")
            styled, pxs, ws, shots = page_settled(mon, "br-styled")
            c.add("a page with style sheets renders",
                  len(set(styled)) > 8, shots)
            c.add("and the band the sheet asks for is painted across it",
                  count_in(pxs, ws, PAGE, BAND) > 3000, shots)

            go(vm, mon, "http://%s/bare" % srv.host, settle=10.0,
               was=styled, name="br-going-bare")
            bare, pxb, wb, shotb = page_settled(mon, "br-bare")
            c.add("the same markup with no sheets does not look the same",
                  bare != styled, shotb)
            c.add("and has no band on it at all",
                  count_in(pxb, wb, PAGE, BAND) < 200, shotb)

            # --- sixty style sheets ----------------------------------------
            #
            # A site made of many pieces links a sheet per piece, and the
            # rule that mattered was in one the browser never read.
            go(vm, mon, "http://%s/many-sheets" % srv.host, settle=15.0,
               was=bare, name="br-going-many")
            many, pxm, wm, shotm = page_settled(mon, "br-many-sheets")
            c.add("a rule in the sixtieth style sheet a page links applies",
                  count_in(pxm, wm, PAGE, BAND) > 3000, shotm)

            # --- a picture -------------------------------------------------
            #
            # The whole way through: fetched over http as a second request,
            # inflated, unfiltered, turned into pixels and drawn at the size
            # the layout left for it.
            go(vm, mon, "http://%s/picture" % srv.host, settle=12.0,
               was=many, name="br-going-picture")
            withpic, pxp, wp, shotp = page_settled(mon, "br-picture")
            c.add("a picture on a page is fetched, decoded and drawn",
                  count_in(pxp, wp, PAGE, LOGO) > 10000, shotp)

            # And one that is not there falls back to the words it carries,
            # which is what alt text is for. A browser that drew nothing at
            # all would look the same as one that drew the picture wrongly,
            # so this asks that the page differs from the one with it.
            go(vm, mon, "http://%s/missing-picture" % srv.host, settle=10.0,
               was=withpic, name="br-going-nopic")
            nopic, pxn, wn, shotn = page_settled(mon, "br-missing-picture")
            c.add("and one that is not there does not draw anything",
                  count_in(pxn, wn, PAGE, LOGO) < 100, shotn)
            c.add("so the two pages do not look the same",
                  nopic != withpic, shotn)

            # --- a drawing -------------------------------------------------
            #
            # An SVG is not a picture, it is instructions for making one, so
            # this asks a different question: not whether the bytes decoded
            # but whether the shapes were drawn, at the size the page asked
            # for rather than the size they describe. It catches a viewBox
            # read under the wrong name, which draws at the ratio of the
            # height asked for to a square the drawing never had.
            go(vm, mon, "http://%s/drawn" % srv.host, settle=12.0,
               was=nopic, name="br-going-drawn")
            drawn, pxd, wd, shotd = page_settled(mon, "br-drawn")
            c.add("a drawing on a page is rendered and drawn",
                  count_in(pxd, wd, PAGE, LOGO) > 10000, shotd)

            # --- a drawing written into the page ---------------------------
            #
            # Not fetched at all: the <svg> is in the markup, drawn from the
            # page's own tree at the size it says, in the colour of the link
            # it is in (fill="currentColor"). The browser's own sheet hid
            # every one of these, and a page that showed one laid its shapes
            # out as though they were the page.
            go(vm, mon, "http://%s/inline-drawing" % srv.host, settle=12.0,
               was=drawn, name="br-going-inline")
            inlined, pxi, wi, shoti = page_settled(mon, "br-inline")
            c.add("a drawing written into a page is drawn, in its link's colour",
                  count_in(pxi, wi, PAGE, LOGO) > 15000, shoti)

            # --- a webp picture --------------------------------------------
            #
            # Asked for as image/webp first, sent as one, and decoded: the
            # 160 by 90 of rose the PNG is, as a lossless WebP.
            go(vm, mon, "http://%s/webp-picture" % srv.host, settle=12.0,
               was=inlined, name="br-going-webp")
            webpd, pxw, ww, shotw = page_settled(mon, "br-webp")
            c.add("a webp picture on a page is fetched, decoded and drawn",
                  count_in(pxw, ww, PAGE, LOGO) > 10000, shotw)

            # --- a page that runs its own script ---------------------------
            #
            # The band is the whole check, and it asks a lot at once: nothing
            # in the markup has the class that paints it, so for it to be on
            # the screen the engine had to run, getElementById had to find the
            # element in the real document, the assignment had to reach that
            # document rather than a copy of it, and the cascade had to match
            # a class that was not there when the sheet was indexed.
            # --- a page shown before its picture comes --------------------
            #
            # The server holds the picture back. The page must be drawn
            # meanwhile -- its band on the screen, the picture not -- and the
            # console not told the page is there; once the picture is let go
            # it must be drawn, and the console told. A browser that fetched
            # its pictures before showing the page showed nothing at all
            # until the server answered.
            srv.hold()
            try:
                mark = len(vm.serial())
                go(vm, mon, "http://%s/held-picture" % srv.host, settle=12.0,
                   was=webpd, name="br-going-held")
                _, _, _, shoth, early = mon.wait_screen(
                    "br-held-early",
                    lambda w, h, px: count_in(px, w, PAGE, BAND) > 3000 and count_in(px, w, PAGE, LOGO) < 100,
                    timeout=30)
                c.add("a page is shown before its picture comes", early, shoth)
                c.add("and the console is not told it is there until it has",
                      "held-picture -- " not in vm.serial()[mark:])
            finally:
                srv.release()
            held, pxh, wh, shoth = page_settled(mon, "br-held-late")
            c.add("and the picture is drawn when it comes",
                  count_in(pxh, wh, PAGE, LOGO) > 10000, shoth)
            c.add("and then the console is told, with the picture counted",
                  vm.wait_serial("held-picture -- a held picture -- ", timeout=30)
                  and " 1 picture" in vm.serial()[mark:])

            # --- pictures a script gives a source, or adds, later ----------
            #
            # One element with only data-src until a script copies it across
            # after the page is shown, and one the script makes and adds: the
            # two of them, both the rose of the PNG, are twice the picture. A
            # browser that fetched only what the markup had at first drew
            # neither.
            go(vm, mon, "http://%s/late-picture" % srv.host, settle=12.0,
               was=held, name="br-going-late")
            _, _, _, shotl, both = mon.wait_screen(
                "br-late", lambda w, h, px: count_in(px, w, PAGE, LOGO) > 20000, timeout=30)
            late, pxl, wl, shotl = page_settled(mon, "br-late-settled")
            c.add("pictures a script gives a source, and adds, after the page is shown are drawn (%d)"
                  % count_in(pxl, wl, PAGE, LOGO), both and count_in(pxl, wl, PAGE, LOGO) > 20000, shotl)

            # --- a canvas a script draws on ----------------------------------
            #
            # Filled teal as the page loads, then an orange circle drawn on it
            # after it is shown: both on the screen, the circle about the
            # area it should be. getContext gave null, and the page showed
            # the canvas's fallback words.
            go(vm, mon, "http://%s/canvas" % srv.host, settle=12.0,
               was=late, name="br-going-canvas")
            _, _, _, _, drew = mon.wait_screen(
                "br-canvas", lambda w, h, px: count_in(px, w, PAGE, CANVAS_FILL) > 30000
                and count_in(px, w, PAGE, CANVAS_DISC) > 9000, timeout=30)
            canv, pxv, wv, shotv = page_settled(mon, "br-canvas-settled")
            teal, orange = count_in(pxv, wv, PAGE, CANVAS_FILL), count_in(pxv, wv, PAGE, CANVAS_DISC)
            c.add("a canvas a script fills is drawn on the page (%d)" % teal, drew and teal > 30000, shotv)
            c.add("and what it draws after the page is shown is drawn too (%d)" % orange,
                  drew and 9000 < orange < 13000, shotv)

            # --- ::before and ::after ----------------------------------------
            #
            # The ::before is a green block 300 by 80, which must be on the
            # screen; the ::after says 'wide', which the page's script reads
            # with getComputedStyle into its title, and the console must say.
            mark = len(vm.serial())
            go(vm, mon, "http://%s/pseudo" % srv.host, settle=12.0,
               was=canv, name="br-going-pseudo")
            _, _, _, _, made = mon.wait_screen(
                "br-pseudo", lambda w, h, px: count_in(px, w, PAGE, PSEUDO_GREEN) > 20000, timeout=30)
            pse, pxp, wp, shotp = page_settled(mon, "br-pseudo-settled")
            green = count_in(pxp, wp, PAGE, PSEUDO_GREEN)
            c.add("a ::before a rule makes is drawn (%d)" % green, made and 20000 < green < 26000, shotp)
            said = vm.wait_serial('-- pseudo "wide" --', timeout=30)
            c.add("and an ::after's content is read back by the page's script", said, shotp)

            # --- a script a page puts in, fetched while it goes on ----------
            #
            # The server answers /late.js two seconds late; the page's timer
            # counts tenths meanwhile, and once the script has loaded the page
            # draws a purple block if it had counted five, a red one if not.
            go(vm, mon, "http://%s/inserted" % srv.host, settle=10.0,
               was=pse, name="br-going-inserted")
            _, _, _, _, done = mon.wait_screen(
                "br-inserted", lambda w, h, px: count_in(px, w, PAGE, WENT_ON) > 20000
                or count_in(px, w, PAGE, STOOD) > 20000, timeout=40)
            ins, pxi, wi, shoti = page_settled(mon, "br-inserted-settled")
            purple, red = count_in(pxi, wi, PAGE, WENT_ON), count_in(pxi, wi, PAGE, STOOD)
            c.add("a script a page puts in is fetched while the page's timers go on (%d, %d)" % (purple, red),
                  done and purple > 20000 and red < 100, shoti)

            # --- a page's script files, asked for together ------------------
            #
            # Six files the server answers a second late each: asked for one
            # after another that is six seconds and one at a time; together,
            # several at once. They must still run in the order written.
            webserver.DELAY_MOST = 0
            go(vm, mon, "http://%s/together" % srv.host, settle=12.0,
               was=ins, name="br-going-together")
            _, _, _, _, ran6 = mon.wait_screen(
                "br-together", lambda w, h, px: count_in(px, w, PAGE, TOGETHER) > 20000, timeout=40)
            tog, pxt, wt_, shott = page_settled(mon, "br-together-settled")
            teal = count_in(pxt, wt_, PAGE, TOGETHER)
            c.add("a page's six script files run in the order written (%d)" % teal,
                  ran6 and teal > 20000, shott)
            c.add("and were asked for together, %d at once" % webserver.DELAY_MOST,
                  webserver.DELAY_MOST >= 2, shott)

            # --- and its style sheets ---------------------------------------
            #
            # Four sheets the server answers a second late each, all colouring
            # one block: asked for together, and applied in the order written,
            # so the last one's brown is what shows.
            webserver.DELAY_MOST = 0
            go(vm, mon, "http://%s/sheets" % srv.host, settle=12.0,
               was=tog, name="br-going-sheets")
            _, _, _, _, coloured = mon.wait_screen(
                "br-sheets", lambda w, h, px: count_in(px, w, PAGE, SHEET_LAST) > 20000
                or count_in(px, w, PAGE, SHEET_THIRD) > 20000, timeout=40)
            shs, pxs, ws_, shots = page_settled(mon, "br-sheets-settled")
            brown, green3 = count_in(pxs, ws_, PAGE, SHEET_LAST), count_in(pxs, ws_, PAGE, SHEET_THIRD)
            c.add("a page's four style sheets apply in the order written (%d, %d)" % (brown, green3),
                  coloured and brown > 20000 and green3 < 100, shots)
            c.add("and were asked for together, %d at once" % webserver.DELAY_MOST,
                  webserver.DELAY_MOST >= 2, shots)

            # --- a script's title, as the face can draw it -------------------
            go(vm, mon, "http://%s/folded" % srv.host, settle=10.0,
               was=shs, name="br-going-folded")
            told = vm.wait_serial('-- Cafe -- scripted "news" --', timeout=30)
            fld, _, _, shotf = page_settled(mon, "br-folded")
            c.add("a title a script writes with an accent, a dash and curly quotes is told as the face draws it",
                  told, shotf)

            # --- a page's <base href> ----------------------------------------
            go(vm, mon, "http://%s/based/" % srv.host, settle=10.0,
               was=fld, name="br-going-based")
            _, _, _, _, based = mon.wait_screen(
                "br-based", lambda w, h, px: count_in(px, w, PAGE, BASED_SHEET) > 10000
                and count_in(px, w, PAGE, BASED_SCRIPT) > 10000, timeout=30)
            bas, pxb, wb, shotb = page_settled(mon, "br-based-settled")
            c.add("a page's sheet and script are found through its <base href> (%d, %d)"
                  % (count_in(pxb, wb, PAGE, BASED_SHEET), count_in(pxb, wb, PAGE, BASED_SCRIPT)),
                  based, shotb)

            # --- custom properties a script asks for ------------------------
            go(vm, mon, "http://%s/vars" % srv.host, settle=10.0,
               was=bas, name="br-going-vars")
            told_vars = vm.wait_serial("-- vars 12px 12px solid #2a8a9a 12px [] --", timeout=30)
            vrs, _, _, shotv = page_settled(mon, "br-vars")
            c.add("a script reads a page's custom properties through getComputedStyle", told_vars, shotv)

            # --- a module a busy server refuses once ---------------------------
            go(vm, mon, "http://%s/flaky" % srv.host, settle=10.0,
               was=vrs, name="br-going-modflaky")
            told_flaky = vm.wait_serial("-- flaky came --", timeout=40)
            flk, _, _, shotk = page_settled(mon, "br-modflaky")
            c.add("a module a busy server refuses once is asked for again after the pause it names (%d asks)"
                  % len(webserver.MODFLAKY_REFUSED), told_flaky and len(webserver.MODFLAKY_REFUSED) == 2, shotk)

            # --- an empty sheet and an empty module ----------------------------
            go(vm, mon, "http://%s/empty" % srv.host, settle=10.0,
               was=flk, name="br-going-empty")
            _, _, _, _, told_empty = mon.wait_screen(
                "br-empty", lambda w, h, px: count_in(px, w, PAGE, EMPTY_OK) > 10000, timeout=40)
            emp, pxe, we, shote = page_settled(mon, "br-empty-settled")
            c.add("an empty style sheet is told load and an empty module still lets its importer run (%d)"
                  % count_in(pxe, we, PAGE, EMPTY_OK), told_empty, shote)

            # --- a module's imports, asked for together -----------------------
            go(vm, mon, "http://%s/mods" % srv.host, settle=10.0,
               was=emp, name="br-going-mods")
            told_mods = vm.wait_serial("-- mods 123 --", timeout=40)
            mds, _, _, shotm = page_settled(mon, "br-mods")
            c.add("a module's three imports run in order and were asked for together, %d at once"
                  % webserver.MDELAY_MOST, told_mods and webserver.MDELAY_MOST >= 2, shotm)

            # --- an import() while the page's own requests hold every way out --
            go(vm, mon, "http://%s/dyn" % srv.host, settle=10.0,
               was=mds, name="br-going-dyn")
            _, _, _, _, told_dyn = mon.wait_screen(
                "br-dyn", lambda w, h, px: count_in(px, w, PAGE, DYN_OK) > 10000, timeout=40)
            dyn, pxy, wy, shoty = page_settled(mon, "br-dyn-settled")
            c.add("an import() made while the page's requests hold every way out still comes (%d)"
                  % count_in(pxy, wy, PAGE, DYN_OK), told_dyn, shoty)

            # --- an icon from a sprite in another file ---------------------------
            go(vm, mon, "http://%s/sprite" % srv.host, settle=10.0,
               was=dyn, name="br-going-sprite")
            _, _, _, _, drew_sprite = mon.wait_screen(
                "br-sprite", lambda w, h, px: count_in(px, w, PAGE, SPRITE_INK) > 30000, timeout=40)
            spr, pxs, ws, shots = page_settled(mon, "br-sprite-settled")
            c.add("an icon drawn from a sprite in another file is drawn (%d)"
                  % count_in(pxs, ws, PAGE, SPRITE_INK), drew_sprite, shots)

            # A picture that was discarded cannot take room away from the next.
            small_ink = (42, 117, 136)
            go(vm, mon, "http://%s/bg-budget" % srv.host,
               was=spr, name="br-going-budget")
            _, _, _, _, small = mon.wait_screen(
                "br-budget", lambda w, h, px: count_in(px, w, PAGE, small_ink) > 30000, timeout=40)
            budget, px, w, shot = page_settled(mon, "br-budget-settled")
            requests = [k for k, _ in srv.received() if k in ("bg-large", "bg-small")]
            c.add("a background too large to keep is left out",
                  requests == ["bg-large", "bg-small"] and count_in(px, w, PAGE, (129, 63, 150)) == 0, shot)
            c.add("a smaller background still fits afterwards",
                  small and count_in(px, w, PAGE, small_ink) > 30000, shot)

            # --- a background picture a script sets later -------------------------
            go(vm, mon, "http://%s/bgjs" % srv.host, settle=10.0,
               was=budget, name="br-going-bgjs")
            _, _, _, _, drew_bgjs = mon.wait_screen(
                "br-bgjs", lambda w, h, px: count_in(px, w, PAGE, BGJS_INK) > 30000, timeout=40)
            bgj, pxb, wb, shotb = page_settled(mon, "br-bgjs-settled")
            c.add("a background picture a script sets once the page is up is fetched and drawn (%d)"
                  % count_in(pxb, wb, PAGE, BGJS_INK), drew_bgjs, shotb)

            # --- keys the page hears, and a field it gives the keyboard to -----
            go(vm, mon, "http://%s/keys" % srv.host, settle=10.0,
               was=bgj, name="br-going-keys")
            page_settled(mon, "br-keys-up")
            vm.type("/go\n")
            _, _, _, _, heard_keys = mon.wait_screen(
                "br-keys", lambda w, h, px: count_in(px, w, PAGE, KEYS_INK) > 30000, timeout=30)
            bgj, pxk, wk, shotk = page_settled(mon, "br-keys-settled")
            c.add("keys reach the page, which can give its search box the keyboard and hear Return in it (%d)"
                  % count_in(pxk, wk, PAGE, KEYS_INK), heard_keys, shotk)

            # --- the address copied from the bar and pasted into a field ------
            go(vm, mon, "http://%s/paste" % srv.host, settle=10.0,
               was=bgj, name="br-going-paste")
            page_settled(mon, "br-paste-up")
            mon.click(*BAR)
            time.sleep(0.5)
            mon.send("sendkey ctrl-c", settle=0.6)
            mon.click(PAGE[0] + 100, PAGE[1] + 30)
            time.sleep(0.5)
            mon.send("sendkey ctrl-v", settle=0.6)
            mon.move_to(*PARK)
            _, _, _, _, pasted = mon.wait_screen(
                "br-paste", lambda w, h, px: count_in(px, w, PAGE, PASTE_INK) > 30000, timeout=30)
            bgj, pxp, wp, shotp = page_settled(mon, "br-paste-settled")
            c.add("the address copied from the bar pastes into a page's field (%d)"
                  % count_in(pxp, wp, PAGE, PASTE_INK), pasted, shotp)

            # --- Tab from one field to the next ---------------------------------
            go(vm, mon, "http://%s/tab" % srv.host, settle=10.0,
               was=bgj, name="br-going-tab")
            page_settled(mon, "br-tab-up")
            mon.click(PAGE[0] + 100, PAGE[1] + 20)
            time.sleep(0.5)
            mon.move_to(*PARK)
            vm.type("ab\tcd")
            _, _, _, _, tabbed = mon.wait_screen(
                "br-tab", lambda w, h, px: count_in(px, w, PAGE, TAB_INK) > 30000, timeout=30)
            bgj, pxt, wt_, shott = page_settled(mon, "br-tab-settled")
            c.add("Tab takes the keyboard from one field to the next (%d)"
                  % count_in(pxt, wt_, PAGE, TAB_INK), tabbed, shott)

            # --- a page kept in the bookmarks, and the start page listing it -----
            go(vm, mon, "http://%s/tab" % srv.host, settle=10.0,
               was=bgj, name="br-going-bm")
            bgj, _, _, _ = page_settled(mon, "br-bm-up")
            mon.send("sendkey ctrl-d", settle=0.6)
            kept = vm.wait_serial("-- kept in the bookmarks: tab", timeout=30)
            go(vm, mon, "about:start", settle=10.0, was=bgj, name="br-going-start")
            listed = vm.wait_serial("needs no network: ", timeout=30) and \
                vm.wait_serial(" links, 1 bookmark", timeout=30)
            bgj, _, _, shotb = page_settled(mon, "br-start-settled")
            c.add("ctrl+D keeps a page in /home/bookmarks, and the start page lists it", kept and listed, shotb)

            # --- a file saved, and a picture's own address shown ----------------
            go(vm, mon, "http://%s/dl/report.bin" % srv.host, settle=10.0,
               was=bgj, name="br-going-dl")
            saved = vm.wait_serial("saved /home/downloads/report.bin, 12345 bytes, read back the same",
                                   timeout=40)
            bgj, _, _, shotd = page_settled(mon, "br-dl-settled")
            c.add("a file the server says to keep is saved in /home/downloads and read back", saved, shotd)
            go(vm, mon, "http://%s/logo.png" % srv.host, settle=10.0,
               was=bgj, name="br-going-logo")
            _, _, _, _, shown_logo = mon.wait_screen(
                "br-logo", lambda w, h, px: count_in(px, w, PAGE, LOGO) > 12000, timeout=40)
            bgj, pxl, wl, shotl = page_settled(mon, "br-logo-settled")
            c.add("a picture's own address shows the picture (%d)" % count_in(pxl, wl, PAGE, LOGO),
                  shown_logo, shotl)

            # --- more pictures than there was room for, and one kept smaller ---
            go(vm, mon, "http://%s/many" % srv.host, settle=10.0,
               was=bgj, name="br-going-many")
            _, _, _, _, drew_many = mon.wait_screen(
                "br-many", lambda w, h, px: count_in(px, w, PAGE, MANY_INK) > 32000, timeout=60)
            bgj, pxn, wn, shotn = page_settled(mon, "br-many-settled")
            c.add("a page's sixty pictures are all drawn (%d)" % count_in(pxn, wn, PAGE, MANY_INK),
                  drew_many, shotn)
            go(vm, mon, "http://%s/bigpic" % srv.host, settle=10.0,
               was=bgj, name="br-going-bigpic")
            _, _, _, _, told_big = mon.wait_screen(
                "br-bigpic", lambda w, h, px: count_in(px, w, PAGE, BIG_INK) > 40000
                and count_in(px, w, PAGE, BIG_TOLD) > 20000, timeout=40)
            bgj, pxg, wg, shotg = page_settled(mon, "br-bigpic-settled")
            c.add("a picture far wider than it is drawn is drawn, its natural size what its file says (%d, %d)"
                  % (count_in(pxg, wg, PAGE, BIG_INK), count_in(pxg, wg, PAGE, BIG_TOLD)), told_big, shotg)
            # All hundred: 88 fetched before, handed to the new elements, and
            # 12 fetched once the places of the ones taken out are free.
            go(vm, mon, "http://%s/rerender" % srv.host, settle=10.0,
               was=bgj, name="br-going-rerender")
            _, _, _, _, drew_rr = mon.wait_screen(
                "br-rerender", lambda w, h, px: count_in(px, w, PAGE, RR_INK) > 57300, timeout=60)
            bgj, pxr, wr, shotr = page_settled(mon, "br-rerender-settled")
            c.add("a page its script makes again draws all 100 pictures in the new elements (%d)"
                  % count_in(pxr, wr, PAGE, RR_INK), drew_rr, shotr)
            go(vm, mon, "http://%s/svgfill" % srv.host, settle=10.0,
               was=bgj, name="br-going-svgfill")
            _, _, _, _, drew_fill = mon.wait_screen(
                "br-svgfill", lambda w, h, px: count_in(px, w, PAGE, FILL_INK) > 25000, timeout=40)
            bgj, pxf, wf, shotf = page_settled(mon, "br-svgfill-settled")
            c.add("a drawing is painted as its style sheet says, not white as its attribute does (%d)"
                  % count_in(pxf, wf, PAGE, FILL_INK), drew_fill, shotf)
            go(vm, mon, "http://%s/cut" % srv.host, settle=10.0,
               was=bgj, name="br-going-cut")
            _, _, _, _, drew_seen = mon.wait_screen(
                "br-cut", lambda w, h, px: count_in(px, w, PAGE, SEEN_INK) > 50, timeout=40)
            bgj, pxk, wk, shotk = page_settled(mon, "br-cut-settled")
            c.add("a box that hides its overflow shows its first line and not the lines it cuts off (%d, %d)"
                  % (count_in(pxk, wk, PAGE, SEEN_INK), count_in(pxk, wk, PAGE, CUT_INK)),
                  drew_seen and count_in(pxk, wk, PAGE, CUT_INK) == 0, shotk)

            go(vm, mon, "http://%s/scripted" % srv.host, settle=12.0,
               was=bgj, name="br-going-scripted")
            scripted, pxc, wc, shotc = page_settled(mon, "br-scripted")
            c.add("a page's own script runs, and changes the page",
                  count_in(pxc, wc, PAGE, BAND) > 3000, shotc)

            go(vm, mon, "http://%s/unscripted" % srv.host, settle=10.0,
               was=scripted, name="br-going-unscripted")
            unscripted, pxu, wu, shotu = page_settled(mon, "br-unscripted")
            c.add("and the same page without the script does not",
                  count_in(pxu, wu, PAGE, BAND) < 200, shotu)
            c.add("so the two do not look the same",
                  unscripted != scripted, shotu)

            # --- a redirect ------------------------------------------------
            go(vm, mon, "http://%s/redirect" % srv.host,
               was=unscripted, name="br-going-redirect")
            moved_to, _, _, shotr = page_settled(mon, "br-redirect")
            c.add("a redirect is followed to the page it points at",
                  moved_to == second, shotr)

            # --- and something that is not there ---------------------------
            go(vm, mon, "http://%s/nothing-here" % srv.host,
               was=moved_to, name="br-going-404")
            missing, pxm, wm_, shotn = page_settled(mon, "br-404")
            c.add("a page that is not there says so rather than showing the "
                  "last one", missing != moved_to, shotn)

            # --- a page that asks to be somewhere else ---------------------
            go(vm, mon, "http://%s/meta-refresh" % srv.host,
               was=missing, name="br-going-refresh")
            refreshed, _, _, shotf = page_settled(mon, "br-refresh")
            c.add("a page's own refresh is followed to where it points",
                  refreshed == second, shotf)

            # And one that asks only inside <noscript>: a browser that runs
            # scripts stays. Looked at twice, three seconds apart, so a
            # refresh that was only slow to happen is still caught.
            go(vm, mon, "http://%s/noscript-refresh" % srv.host,
               was=refreshed, name="br-going-noscript")
            stayed, pxs2, ws2, shotq = page_settled(mon, "br-noscript")
            time.sleep(3.0)
            still, pxs3, ws3, shotq2 = page_settled(mon, "br-noscript-later")
            c.add("and a refresh inside <noscript> is not, since scripts run here",
                  count_in(pxs2, ws2, PAGE, BAND) > 3000
                  and count_in(pxs3, ws3, PAGE, BAND) > 3000 and still != second, shotq2)

            # --- and an address it cannot speak ----------------------------
            # --- a template ----------------------------------------------
            #
            # Neither its style element nor its markup is the page's.
            go(vm, mon, "http://%s/templated" % srv.host,
               was=still, name="br-going-template")
            templ, pxt, wt, shott = page_settled(mon, "br-template")
            c.add("what is in a template is neither drawn nor applied",
                  count_in(pxt, wt, PAGE, BAND) < 200 and templ != still, shott)

            # --- a page past three megabytes -------------------------------
            go(vm, mon, "http://%s/long-page" % srv.host, settle=60.0,
               was=templ, name="br-going-long-page")
            longp, pxl, wl, shotl = page_settled(mon, "br-long-page")
            c.add("a page past three megabytes is read to its end",
                  count_in(pxl, wl, PAGE, BAND) > 3000, shotl)

            # --- a script of four megabytes written into its page -----------
            go(vm, mon, "http://%s/big-inline" % srv.host, settle=60.0,
               was=longp, name="br-going-big-inline")
            bigi, pxi, wi, shoti = page_settled(mon, "br-big-inline")
            c.add("a script of four megabytes written into its page is read whole and runs",
                  count_in(pxi, wi, PAGE, GREEN) > 3000 and count_in(pxi, wi, PAGE, BAND) < 200, shoti)

            # --- a shadow tree --------------------------------------------
            #
            # One band's worth, from the tree's sheet on the tree's
            # paragraph; a sheet let loose on the page would band the other
            # paragraph too.
            go(vm, mon, "http://%s/shadowed" % srv.host,
               was=bigi, name="br-going-shadow")
            shadow, pxh, wh, shoth = page_settled(mon, "br-shadow")
            banded = count_in(pxh, wh, PAGE, BAND)
            c.add("a shadow tree written into a page is drawn, its sheet on it alone",
                  3000 < banded < 3000 + (PAGE[2] - PAGE[0]) * 90, shoth)

            # --- a component a script makes ----------------------------------
            #
            # Two green bands of 60 across the panel, from the tree's sheet and
            # from the component inside the tree; a sheet let loose on the page
            # would make a third of the paragraph outside, and a tree not drawn
            # none. The border and the slotted element are blue: 6 all round a
            # panel some 700 across, and a line of words.
            go(vm, mon, "http://%s/component" % srv.host,
               was=shadow, name="br-going-component")
            comp, pxc, wc, shotc = page_settled(mon, "br-component")
            across = PAGE[2] - PAGE[0]
            green = count_in(pxc, wc, PAGE, GREEN)
            blue = count_in(pxc, wc, PAGE, BAND)
            print("      green %d, blue %d, %d across" % (green, blue, across))
            c.add("a component a script makes is drawn from its shadow tree, with the one inside it, its sheet on them alone",
                  100 * (across - 120) < green < 130 * across, shotc)
            c.add("and its :host border and ::slotted rule have the colour they name",
                  blue > 12 * (across - 120), shotc)
            c.add("and a script reads a tree's styles, and a component's box as its tree drew it",
                  count_in(pxc, wc, PAGE, (0x00, 0xB0, 0xB0)) > 1200, shotc)

            # --- the last of eleven hundred shadow trees -----------------------
            #
            # A green band of 60 across the page from the last tree's sheet.
            # With room for 1024 trees it was not drawn: Rotten Tomatoes'
            # header, attached after a thousand components, lost its red bar.
            go(vm, mon, "http://%s/many-trees" % srv.host,
               was=comp, name="br-going-trees")
            trees, pxt, wt, shott = page_settled(mon, "br-trees")
            treeg = count_in(pxt, wt, PAGE, GREEN)
            print("      green %d" % treeg)
            c.add("the last of eleven hundred shadow trees is drawn from its sheet",
                  treeg > 50 * (PAGE[2] - PAGE[0] - 120), shott)

            # --- background pictures -----------------------------------------
            #
            # 160 by 90 of rose from a sheet that names it relative to itself,
            # and the 40 by 40 rose half of a half-clear picture twice, as a
            # background and as an <img>: 17600. The clear halves show the
            # blue and the green boxes behind them, 1600 each, and a mask
            # paints teal in a disc of radius 30: about 2830, where a square
            # would be 3600 and no mask at all nothing.
            # --- a picture element's sources --------------------------------
            #
            # 160 by 90 of teal from the third source; the img's own purple,
            # or the first source's, or the second's olive, would be wrong.
            go(vm, mon, "http://%s/sources" % srv.host,
               was=trees, name="br-going-sources")
            srcs, pxs, ws, shots = page_settled(mon, "br-sources")
            steal = count_in(pxs, ws, PAGE, (0x1C, 0x8C, 0x8C))
            spurple = count_in(pxs, ws, PAGE, (0x70, 0x30, 0xA0))
            solive = count_in(pxs, ws, PAGE, (0x80, 0x80, 0x00))
            print("      teal %d, purple %d, olive %d" % (steal, spurple, solive))
            c.add("a picture element draws the source its media and type choose, at one pixel a pixel",
                  steal > 12000 and spurple < 200 and solive < 200, shots)

            # --- a sheet past a megabyte -------------------------------------
            #
            # A band 60 high across the page from the last rule of a sheet of
            # 1.2 MB. With sheets cut at a megabyte it was not read.
            go(vm, mon, "http://%s/bigsheet" % srv.host,
               was=srcs, name="br-going-bigsheet")
            bigs, pxg, wg, shotg = page_settled(mon, "br-bigsheet")
            bband = count_in(pxg, wg, PAGE, (0xB0, 0x40, 0x70))
            print("      band %d" % bband)
            c.add("the last rule of a sheet past a megabyte is read",
                  bband > 50 * (PAGE[2] - PAGE[0] - 120), shotg)

            # --- a background partly see-through --------------------------------
            #
            # Half-clear blue, 300 by 80, half over a red band and half over
            # the page: purple over the red, lavender over the white. Mixed
            # with its parent's red when styled, it was purple all over.
            go(vm, mon, "http://%s/glass" % srv.host,
               was=bigs, name="br-going-glass")
            gls, pxl, wl, shotl = page_settled(mon, "br-glass")
            gpurple = count_near(pxl, wl, PAGE, (0x70, 0x10, 0x8F), tol=4)
            glav = count_near(pxl, wl, PAGE, (0x80, 0x80, 0xFF), tol=4)
            print("      purple %d, lavender %d" % (gpurple, glav))
            c.add("a half-clear background is drawn over what is under it, not over its parent's colour",
                  gpurple > 10000 and glav > 10000, shotl)

            go(vm, mon, "http://%s/bg/page" % srv.host,
               was=gls, name="br-going-bg")
            bgd, pxb, wb, shotb = page_settled(mon, "br-bg")
            rose = count_in(pxb, wb, PAGE, LOGO)
            teal = count_in(pxb, wb, PAGE, (0x00, 0xB0, 0xB0))
            blue = count_in(pxb, wb, PAGE, (0x20, 0x60, 0xC0))
            green = count_in(pxb, wb, PAGE, (0x20, 0xA0, 0x40))
            print("      rose %d, teal %d, blue %d, green %d" % (rose, teal, blue, green))
            c.add("background pictures are drawn, named relative to their sheet",
                  16500 < rose < 18700, shotb)
            c.add("a mask paints its colour in the shape of its picture",
                  2300 < teal < 3300, shotb)
            c.add("and a clear part of a background picture shows the box behind it",
                  1300 < blue < 1900, shotb)
            c.add("as a clear part of a picture on the page does",
                  1300 < green < 1900, shotb)
            # a gradient from orange to azure with no blend between: half each
            orange = count_in(pxb, wb, PAGE, (0xFF, 0x80, 0x00))
            azure = count_in(pxb, wb, PAGE, (0x00, 0x80, 0xFF))
            print("      orange %d, azure %d" % (orange, azure))
            c.add("a linear gradient is drawn across its box",
                  2600 < orange < 3200 and 2600 < azure < 3200, shotb)
            # 160 by 90 of purple fitted whole into 90 by 90 is 90 by 50,
            # where stretched it would fill all 8100; 60 by 60 of olive with
            # corners of 30 is a disc of about 2830, where square is 3600.
            purple = count_in(pxb, wb, PAGE, (0x70, 0x30, 0xA0))
            olive = count_in(pxb, wb, PAGE, (0x80, 0x80, 0x00))
            print("      purple %d, olive %d" % (purple, olive))
            c.add("a picture fitted into its box keeps its shape", 4000 < purple < 5000, shotb)
            c.add("and one with round corners is round", 2400 < olive < 3200, shotb)

            # --- a page's own background --------------------------------------
            #
            # A body coloured and three lines of words: the window behind
            # them is the body's colour all the way down, where it was that
            # colour for the height of the words and white under them.
            go(vm, mon, "http://%s/dark-page" % srv.host,
               was=bgd, name="br-going-dark")
            dark, pxd, wd, shotd = page_settled(mon, "br-dark")
            area = (PAGE[2] - PAGE[0]) * (PAGE[3] - PAGE[1])
            ground = count_in(pxd, wd, PAGE, BAND)
            print("      the ground is %d of %d pixels" % (ground, area))
            c.add("a page's background fills the window behind it", ground > area * 8 // 10, shotd)

            # --- a sheet that fails once ---------------------------------------
            go(vm, mon, "http://%s/flaky-sheet" % srv.host,
               was=dark, name="br-going-flaky")
            flaky, pxf, wf, shotf = page_settled(mon, "br-flaky")
            c.add("a sheet the server was too busy for is asked for again",
                  count_in(pxf, wf, PAGE, BAND) > 3000, shotf)


            # --- a style a script writes ------------------------------------
            #
            # The style attributes were read once, before any script ran, so
            # a script's el.style.background changed the attribute and not
            # the screen. The band starts blue and the script makes it green.
            go(vm, mon, "http://%s/restyled" % srv.host, settle=12.0,
               was=flaky, name="br-going-restyled")
            restyled, pxy, wy, shoty = page_settled(mon, "br-restyled")
            c.add("a style a page's script writes is drawn",
                  count_in(pxy, wy, PAGE, GREEN) > 3000 and count_in(pxy, wy, PAGE, BAND) < 200, shoty)

            # --- styles a script makes --------------------------------------
            #
            # The page's sheets were read once, before any script ran, so a
            # style element a script added, a rule it put in through the
            # CSSOM, and a sheet it linked, adopted or took out changed
            # nothing on the screen; nor did a preloaded sheet or one linked
            # for print, whose onload makes them the page's. Seven bands
            # start blue and each way turns one green. The late sheets come
            # after the page's load events, so this waits for the last blue
            # to go, and says so if it never does.
            said_before = len([l for l in vm.serial().splitlines() if l.startswith("browser: ")])
            go(vm, mon, "http://%s/scripted-sheets" % srv.host, settle=12.0,
               was=restyled, name="br-going-sheets")
            wq, hq, pxq, shotq, _ = mon.wait_screen(
                "br-sheets", lambda w, h, px: count_in(px, w, PAGE, BAND) < 200, timeout=40)
            sheets = region(pxq, wq, PAGE)
            c.add("every style a page's script makes is drawn, all seven ways pages make them",
                  count_in(pxq, wq, PAGE, GREEN) > 7 * 3000 and count_in(pxq, wq, PAGE, BAND) < 200, shotq)
            lines = [l for l in vm.serial().splitlines() if l.startswith("browser: ")][said_before:]
            said = next((l for l in lines if "/scripted-sheets" in l), "")
            green = "rgb(0, 176, 80)"
            c.add("and a style the script has just made is the element's when the script asks",
                  ("sheets %s %s %s" % (green, green, green)) in said, shotq)

            # --- a script file past the old limit ---------------------------
            #
            # 600 kilobytes, where a file was cut off at 128 and run anyway;
            # the last line of it turns the band green.
            go(vm, mon, "http://%s/big-script/600" % srv.host, settle=60.0,
               was=sheets, name="br-going-big-script")
            bigs, pxz, wz, shotz = page_settled(mon, "br-big-script")
            c.add("a script file of 600 kilobytes is fetched and run to its end",
                  count_in(pxz, wz, PAGE, GREEN) > 3000, shotz)

            go(vm, mon, "https://%s/" % srv.host, settle=5.0,
               was=bigs, name="br-going-https")
            secure, _, _, shots = page_settled(mon, "br-https")
            c.add("https says it cannot do that rather than failing quietly",
                  secure != missing, shots)

            # --- a page scrolled up under the toolbar ------------------------
            #
            # A line half off the top of the page was drawn whole, over the
            # bottom of the toolbar, because the page was drawn into a surface
            # that started at the top of the window. The toolbar has to come
            # out the same whatever the page under it is scrolled to.
            go(vm, mon, "http://%s/size/40000" % srv.host, was=secure,
               name="br-going-long")
            _, pxa, wa, shota = page_settled(mon, "br-long-top")
            above = region(pxa, wa, TOOLBAR)
            same = True
            for step in range(6):
                mon.send("sendkey down", settle=0.4)
                _, pxb, wb, shotb = page_settled(mon, "br-long-%d" % step)
                if region(pxb, wb, TOOLBAR) != above:
                    same = False
                    shota = shotb
                    break
            c.add("a page scrolled up under the toolbar stays under it", same, shota)
        finally:
            vm.stop()
            try:
                os.remove(DISK)
            except OSError:
                pass

    return c.report(keep=keep)


if __name__ == "__main__":
    sys.exit(main())
