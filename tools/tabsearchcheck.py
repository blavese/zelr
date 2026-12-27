"""Check tab search, private results, keyboard reordering and address drafts."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from historycheck import FILES, SCREEN
from browsercheck import INNER_X, INNER_Y, UI_GAP, UI_ROW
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

            def key(chord, delay=0.45):
                mon.send("sendkey "+chord, settle=delay)

            def search(words):
                key("ctrl-shift-a")
                vm.type(words)
                time.sleep(0.55)

            def match_color(name):
                w, _, px, _ = mon.screen("tabswitch-"+name)
                # Selected row fills the centre of the popup. Exclude
                # both the search field and the normal toolbar.
                return count_in(px, w, (INNER_X+210, INNER_Y+88,
                                        INNER_X+640, INNER_Y+122), (110, 138, 232))

            red, blue, yellow = (224, 48, 64), (48, 80, 224), (224, 192, 32)
            vm.type("browser /home/open/a.htm\n")
            wait_page("switch-alpha", red)
            key("ctrl-l")
            vm.type("/home/open/c.hm")
            key("left")
            key("ctrl-t", 1)
            go("b")
            wait_page("switch-beta", blue)
            search("alpha home")
            if match_color("alpha") < 4000:
                raise SystemExit("FAIL expected matching title and URL")
            key("ret")
            wait_page("switch-matched", red)
            vm.type("t\n")
            wait_page("switch-restored-cursor", yellow)
            key("ctrl-l")
            vm.type("beta")
            key("tab")
            key("ret")
            wait_page("address-switch", blue)
            key("ctrl-1")
            wait_page("address-back", yellow)
            key("ctrl-shift-pgdn")
            key("ctrl-1")
            wait_page("switch-reordered", blue)
            search("gamma")
            mon.click(INNER_X+320, INNER_Y+105)
            wait_page("switch-click", yellow)
            key("ctrl-shift-p", 1)
            go("a")
            wait_page("switch-private", red)
            # The active private tab menu always has six actions with
            # three tabs open and no regular recovery entry.
            x, y = INNER_X+490, INNER_Y+60
            mon.click(x, y, button=2)
            mon.click(x+44, y+UI_GAP+5*UI_ROW+UI_ROW//2)
            time.sleep(0.6)
            if match_color("private-menu") < 4000:
                raise SystemExit("FAIL tab search via right-click")
            vm.type("beta")
            time.sleep(0.55)
            if match_color("no-regular") > 2000:
                raise SystemExit("FAIL private tab listed regular address")
            key("ret")
            wait_page("switch-no-match", red)
            key("esc")
            key("ctrl-1")
            wait_page("switch-regular", blue)
            search("alpha")
            if match_color("no-private") > 2000:
                raise SystemExit("FAIL private address disclosed in regular tab")
            key("esc")
            key("ctrl-shift-a")
            key("down")
            key("up")
            key("ret")
            wait_page("switch-keys", yellow)
            key("ctrl-l")
            vm.type("unfinished-query")
            key("ctrl-w", 0.8)
            wait_page("switch-regular-neighbour", blue)
            key("ctrl-shift-t", 0.8)
            wait_page("switch-restored-tab", yellow)
            key("alt-q", 1)
            serial = vm.serial().lower()
        finally:
            vm.stop()
        log = Fat16(disk).read_file("/home/history").lower()
        for draft in ("unfinished-query", "c.hm", "alpha home"):
            if draft in serial or draft.encode() in log:
                raise SystemExit("FAIL draft logged")
        print("PASS search and drafts absent from history and serial")


if __name__ == "__main__":
    main()
