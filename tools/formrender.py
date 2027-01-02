"""Check field hints, long input scrolling and the caret without networking."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from historycheck import box_of

INK, PAPER, HINT = (58, 214, 152), (16, 32, 64), (37, 123, 108)
AREA = (170, 155, 990, 650)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        disk = os.path.join(folder, "fields.img")
        page = Path(folder, "input.htm")
        page.write_text("<title>fields</title><style>input{width:220px;height:44px;"
                        "background:#102040;color:#3ad698}</style>"
                        "<input maxlength=3 placeholder='Find a word'><p><input type=password "
                        "placeholder='Enter a password'></p>"
                        "<p><input readonly value='mmmm'></p>"
                        "<p><input disabled value='mm'></p><input value='m&Omega;&eacute;"+"i"*240+"MMMMMMMM'>",
                        encoding="ascii")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768", str(page)+":home/input.htm"], check=True,
                       stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=512, reuse=True, extra=["-audio", "none", "-nic", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            vm.type("browser /home/input.htm\n")
            mon.move_to(750, 535)
            w, _, px, shot, ok = mon.wait_screen("fields-start", lambda w, h, px:
                count_in(px, w, AREA, PAPER) > 20000, timeout=12)
            if not ok:
                raise SystemExit("FAIL missing fields "+shot)
            x, y, right, bottom = box_of(px, w, AREA, PAPER)
            first = (x, y, right, y+40)
            last = (x, bottom-40, right, bottom)
            if count_in(px, w, first, HINT) < 10:
                raise SystemExit("FAIL missing hint "+shot)
            print("PASS placeholder on dark field")
            mon.click(x+35, y+18)
            mon.move_to(750, 535)

            def send(key):
                mon.send("sendkey "+key, settle=0.35)

            def sample(key):
                send(key)
                time.sleep(0.3)
                return mon.screen("fields-"+key)[2]

            px = sample("m")
            if count_in(px, w, first, INK) < 10 or count_in(px, w, first, HINT):
                raise SystemExit("FAIL entered value and hint")
            px = sample("backspace")
            if count_in(px, w, first, HINT) < 10:
                raise SystemExit("FAIL hint after erasing")
            print("PASS typing hides the hint and erasing restores it")

            def pixels(data, area=first):
                x0, y0, x1, y1 = area
                return b"".join(data[(row*w+x0)*3:(row*w+x1)*3] for row in range(y0, y1))

            one = sample("m")
            mon.click(x+5, y+18)
            mon.move_to(750, 535)
            left = sample("i")
            send("home")
            if pixels(left) != pixels(sample("right")):
                raise SystemExit("FAIL placing caret")
            send("home")
            if pixels(sample("delete")) != pixels(sample("home")):
                raise SystemExit("FAIL delete")
            if pixels(sample("end")) != pixels(one):
                raise SystemExit("FAIL click did not insert before the m")
            send("shift-left")
            if pixels(sample("i")) == pixels(one):
                raise SystemExit("FAIL same-length replacement")
            send("ctrl-a")
            if pixels(sample("m")) != pixels(one):
                raise SystemExit("FAIL select all and replace")
            print("PASS mouse caret and keyboard selection with same-length replacement")

            send("ctrl-a")
            send("ctrl-c")
            send("tab")
            send("i")
            send("ctrl-a")
            send("ctrl-c")
            send("shift-tab")
            send("ctrl-a")
            if pixels(sample("ctrl-v")) != pixels(one):
                raise SystemExit("FAIL reverse Tab or password copied")
            send("tab")
            send("tab")
            send("ctrl-a")
            send("ctrl-c")
            send("i")
            send("ctrl-a")
            send("ctrl-c")
            send("shift-tab")
            send("shift-tab")
            send("ctrl-a")
            three = sample("ctrl-v")
            if pixels(three) == pixels(one) or pixels(three) != pixels(sample("i")):
                raise SystemExit("FAIL read-only value or maxlength")
            send("ctrl-a")
            send("m")
            send("m")
            if pixels(sample("m")) != pixels(three):
                raise SystemExit("FAIL clipped paste differs from typing")
            print("PASS read-only, secret clipboard protection, typing and paste limits")
            send("shift-tab")
            send("shift-tab")
            send("ctrl-a")
            send("ctrl-c")
            send("tab")
            send("tab")
            send("ctrl-a")
            if pixels(sample("ctrl-v")) != pixels(three):
                raise SystemExit("FAIL disabled field in Tab order")
            print("PASS Tab wraps and skips disabled controls in both directions")
            mon.drag((x+5, y+18), (x+90, y+18))
            mon.move_to(750, 535)
            if pixels(sample("m")) != pixels(one):
                raise SystemExit("FAIL drag replacement")
            send("i")
            send("i")
            send("shift-left")
            send("shift-left")
            send("ctrl-x")
            if pixels(sample("end")) != pixels(one):
                raise SystemExit("FAIL cutting just the selection")
            print("PASS pointer drag replacement and cutting only the selected text")
            mon.click(x+35, bottom-18)
            mon.move_to(750, 535)
            start = sample("home")
            end = sample("end")
            # A caret occupies a continuous column at the left edge only
            # at Home. The wide M suffix is beyond the old 191-byte limit.
            col = (x+4, last[1], x+5, bottom)
            if count_in(start, w, col, INK) < 12 or count_in(end, w, col, INK) >= 12:
                raise SystemExit("FAIL caret movement")
            if count_in(end, w, last, INK) <= count_in(start, w, last, INK):
                raise SystemExit("FAIL field did not scroll to the wide suffix")
            print("PASS Home and End position the caret and scroll across a long value")
            # Copy the m, Greek omega and accented e from the long value.
            send("home")
            for _ in range(3):
                send("shift-right")
            send("ctrl-c")
            send("ctrl-a")
            mixed = pixels(sample("ctrl-v"), last)
            send("backspace")
            erased = pixels(sample("backspace"), last)
            send("ctrl-a")
            just_m = pixels(sample("m"), last)
            if erased != just_m or mixed == just_m:
                raise SystemExit("FAIL Unicode selection or backspace")
            send("ctrl-a")
            send("ctrl-v")
            send("home")
            send("right")
            send("delete")
            if pixels(sample("delete"), last) != just_m:
                raise SystemExit("FAIL Unicode delete")
            print("PASS multibyte caret, selection, clipboard, Backspace and Delete")
            # The same three letters occupy five UTF-8 bytes. All three
            # must fit the first field, and its fourth letter must not.
            send("tab")
            send("ctrl-a")
            triple = pixels(sample("ctrl-v"))
            if triple != pixels(sample("i")):
                raise SystemExit("FAIL Unicode maxlength did not stop at three")
            pair = pixels(sample("backspace"))
            if pair == triple or pair == pixels(one) or pixels(sample("backspace")) != pixels(one):
                raise SystemExit("FAIL Unicode maxlength counted bytes instead of units")
            print("PASS three multibyte letters fit maxlength=3")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
