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
                        "<input placeholder='Find a word'><p><input type=password "
                        "placeholder='Enter a password'></p><input value='"+"i"*240+"MMMMMMMM'>",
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

            def sample(key):
                mon.send("sendkey "+key, settle=0.65)
                return mon.screen("fields-"+key)[2]

            px = sample("m")
            if count_in(px, w, first, INK) < 10 or count_in(px, w, first, HINT):
                raise SystemExit("FAIL entered value and hint")
            px = sample("backspace")
            if count_in(px, w, first, HINT) < 10:
                raise SystemExit("FAIL hint after erasing")
            print("PASS typing hides the hint and erasing restores it")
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
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
