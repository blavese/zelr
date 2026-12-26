"""Exercise the browser's tab strip and inspect the guest disk for private visits."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from historycheck import FILES, SCREEN
from browsercheck import INNER_X, INNER_Y, WIN_CW, UI_GAP, UI_ROW
from readfat import Fat16


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        disk = os.path.join(folder, "tabs.img")
        inputs = []
        for name, html in FILES.items():
            path = Path(folder, name)
            path.write_text(html, encoding="ascii")
            inputs.append(str(path) + ":home/open/" + name)
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768"] + inputs, check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=512, reuse=True, keep=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(5)

            def wait_page(name, color):
                _, _, _, shot, ok = mon.wait_screen("tab-" + name,
                    lambda w, h, px: count_in(px, w, SCREEN, color) > 30000, timeout=15)
                if not ok:
                    raise SystemExit("FAIL " + name + " " + shot)
                print("PASS", name, flush=True)

            def go(name):
                mon.send("sendkey ctrl-l", settle=0.35)
                vm.type("/home/open/" + name + ".htm\n")

            def action(tab, row):
                x = INNER_X + (WIN_CW-231 if tab is None else 65+220*tab)
                y = INNER_Y + (23 if tab is None else 60)
                mon.click(x, y, button=2)
                mon.click(x+44, y+UI_GAP+row*UI_ROW+UI_ROW//2)
                time.sleep(0.6)

            vm.type("browser /home/open/a.htm\n")
            wait_page("regular", (224, 48, 64))
            action(None, 1)
            go("b")
            wait_page("private", (48, 80, 224))
            mon.send("sendkey ctrl-tab", settle=0.5)
            wait_page("switch-back", (224, 48, 64))
            mon.send("sendkey ctrl-tab", settle=0.5)
            wait_page("return-private", (48, 80, 224))
            mon.send("sendkey ctrl-shift-k", settle=0.8)
            wait_page("duplicate-private", (48, 80, 224))
            mon.send("sendkey ctrl-w", settle=0.5)
            wait_page("private-original", (48, 80, 224))
            mon.send("sendkey ctrl-w", settle=0.5)
            wait_page("close-private", (224, 48, 64))
            mon.send("sendkey ctrl-shift-t", settle=1.2)
            wait_page("private-cannot-reopen", (224, 48, 64))
            mon.send("sendkey ctrl-t", settle=1.2)
            go("c")
            wait_page("new-tab", (224, 192, 32))
            mon.send("sendkey ctrl-w", settle=0.5)
            wait_page("close-regular", (224, 48, 64))
            mon.send("sendkey ctrl-shift-t", settle=0.5)
            wait_page("reopen-regular", (224, 192, 32))
            mon.send("sendkey ctrl-1", settle=0.5)
            wait_page("first-tab", (224, 48, 64))
            mon.send("sendkey ctrl-9", settle=0.5)
            wait_page("last-tab", (224, 192, 32))
            # Build a Forward branch, duplicate it, and move independently.
            go("a")
            wait_page("new-branch", (224, 48, 64))
            mon.send("sendkey left", settle=0.5)
            wait_page("back", (224, 192, 32))
            mon.send("sendkey ctrl-shift-k", settle=0.8)
            wait_page("duplicate-regular", (224, 192, 32))
            mon.send("sendkey right", settle=0.5)
            wait_page("duplicate-forward", (224, 48, 64))
            mon.send("sendkey ctrl-w", settle=0.5)
            wait_page("original-unmoved", (224, 192, 32))
            mon.send("sendkey ctrl-w", settle=0.5)
            wait_page("first-remains", (224, 48, 64))
            mon.send("sendkey ctrl-shift-t", settle=0.5)
            wait_page("restore-latest", (224, 192, 32))
            mon.send("sendkey right", settle=0.5)
            wait_page("restore-forward", (224, 48, 64))
            mon.send("sendkey left", settle=0.5)
            wait_page("restore-back", (224, 192, 32))
            mon.send("sendkey ctrl-shift-t", settle=0.5)
            wait_page("restore-older", (224, 48, 64))
            mon.send("sendkey left", settle=0.5)
            wait_page("older-back", (224, 192, 32))
            action(0, 0)
            wait_page("menu-switch", (224, 48, 64))
            action(1, 1)
            mon.send("sendkey ctrl-9", settle=0.5)
            wait_page("menu-close-neighbour", (224, 192, 32))
            action(1, 2)
            mon.send("sendkey right", settle=0.5)
            wait_page("menu-duplicate", (224, 48, 64))
            mon.send("sendkey ctrl-w", settle=0.6)
            wait_page("menu-original-unchanged", (224, 192, 32))
            action(1, 3)
            wait_page("menu-reopen", (224, 48, 64))
            mon.send("sendkey alt-q", settle=1)
            serial = vm.serial().lower()
        finally:
            vm.stop()
        log = Fat16(disk).read_file("/home/history").lower()
        if b"a.htm" not in log or b"c.htm" not in log or b"b.htm" in log or "page beta" in serial:
            raise SystemExit("FAIL regular/private history separation")
        print("PASS private visits absent from disk history and console titles")


if __name__ == "__main__":
    main()
