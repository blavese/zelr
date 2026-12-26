"""Exercise full-page phrase search in a disconnected browser."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from historycheck import PAGE, SCREEN, box_of
from findcheck import region
from browsercheck import INNER_X, INNER_Y, WIN_CW, WIN_CH, UI_ROW



def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        disk = os.path.join(folder, "search.img")
        inputs = []
        html = PAGE % ("Find", "#e03040", "<p>Alpine <b>lake</b></p>"
                       "<p>Middle alpine lake</p><p>Far away ALPINE lake</p>")
        path = Path(folder, "a.htm")
        path.write_text(html, encoding="ascii")
        inputs.append(str(path) + ":home/open/a.htm")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768"] + inputs, check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=512, reuse=True, keep=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(5)

            def wait_page(name, color):
                _, _, _, shot, ok = mon.wait_screen("find-" + name,
                    lambda w, h, px: count_in(px, w, SCREEN, color) > 30000, timeout=15)
                if not ok:
                    raise SystemExit("FAIL " + name + " " + shot)
                print("PASS", name, flush=True)

            def key(chord):
                mon.send("sendkey " + chord, settle=0.55)

            def sample(name):
                time.sleep(0.55)
                w, _, px, _ = mon.screen("pagefind-" + name)
                hit = box_of(px, w, (INNER_X, INNER_Y+49, INNER_X+450, INNER_Y+330),
                             (172, 206, 247))
                count = region(px, w, (INNER_X+4, INNER_Y+WIN_CH-UI_ROW,
                                       INNER_X+133, INNER_Y+WIN_CH-1))
                return hit, count

            vm.type("browser /home/open/a.htm\n")
            wait_page("ready", (224, 48, 64))
            key("ctrl-g")
            vm.type("alpine lake", gap=0.14)
            a = sample("first")
            assert a[0] and a[0][2] - a[0][0] > 58, "phrase across styled text"
            key("ret")
            b = sample("second")
            assert b[0] and b[0][1] > a[0][1] and a[1] != b[1], "next and count"
            key("left")
            assert sample("caret") == b, "caret movement reset search"
            right = INNER_X + WIN_CW
            mon.click(right-141, INNER_Y+23)
            assert sample("prev") == a, "previous button"
            key("up")
            c = sample("last")
            assert c[0] and c[0][1] > b[0][1] and c[1] != b[1], "wrap to last"
            mon.click(right-77, INNER_Y+23)
            assert sample("next") == a, "next button wrap to first"
            mon.click(right-25, INNER_Y+23)
            assert not sample("close")[0], "close clears selection"
            key("ctrl-g")
            vm.type("neverhere")
            assert not sample("absent")[0]
            key("esc")
            assert "neverhere" not in vm.serial().lower()
            print("PASS phrase, count, caret, previous, wrap both ways, close, absent")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
