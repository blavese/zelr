"""Check passive CSS hover, overlays and focus changes without a click."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from historycheck import PAGE
from browsercheck import INNER_X, INNER_Y



def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        disk = os.path.join(folder, "hover.img")
        html = PAGE % ("Hover", "#e03040",
                       "<style>a:hover { background: #3050e0 }</style>"
                       "<a href='b.htm'>Next page</a>")
        inputs = []
        dest = Path(folder, "b.htm")
        dest.write_text(PAGE % ("Done", "#e0c020", "Destination"), encoding="ascii")
        inputs.append(str(dest) + ":home/open/b.htm")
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

            area = (INNER_X+30, INNER_Y+50, INNER_X+800, INNER_Y+210)

            def wait_page(name, color):
                _, _, _, shot, ok = mon.wait_screen("hover-" + name,
                    lambda w, h, px: count_in(px, w, area, color) > 3800, timeout=8)
                if not ok:
                    raise SystemExit("FAIL " + name + " " + shot)
                print("PASS", name, flush=True)

            def key(chord):
                mon.send("sendkey " + chord, settle=0.55)

            vm.type("browser /home/open/a.htm\n")
            idle, over = (144, 64, 192), (48, 80, 224)
            wait_page("idle", idle)
            x, y = INNER_X+100, INNER_Y+105
            mon.move_to(x, y)
            wait_page("enter", over)
            key("alt-n")
            wait_page("notices", idle)
            key("alt-n")
            wait_page("uncovered", over)
            mon.move_to(55, 510)
            wait_page("leave", idle)
            mon.move_to(x, y)
            wait_page("return", over)
            # Only the right-hand strip remains visible behind the terminal.
            area = (INNER_X+740, INNER_Y+55, INNER_X+820, INNER_Y+195)
            key("alt-tab")
            wait_page("background", idle)
            key("alt-tab")
            wait_page("foreground", over)
            mon.click(x, y)
            wait_page("click", (224, 192, 32))
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
