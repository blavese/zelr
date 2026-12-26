"""Offline tab interactions in a single browser on a fresh volume."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import INNER_X, INNER_Y
from harness import Guest, ROOT, build_once, count_in
from opencheck import PAGE_A, PAGE_B, PAGE_C, RED, BLUE, YELLOW, TO_B, TO_C, SCREEN, box_of
from readfat import Fat16


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        disk = os.path.join(folder, "links.img")
        sources = []
        for name, html in zip(["a.htm", "b.htm", "c.htm"], [PAGE_A, PAGE_B, PAGE_C]):
            path = Path(folder, name)
            path.write_bytes(html)
            sources.append(str(path)+":home/open/"+name)
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768"]+sources, check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=512, reuse=True, keep=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)

            def visible(name, color):
                w, h, px, shot, ok = mon.wait_screen("tablinks-"+name,
                    lambda w, h, px: count_in(px, w, SCREEN, color) > 55000, timeout=15)
                if not ok:
                    print(vm.tail()[-600:])
                    raise SystemExit("FAIL " + shot)
                print("PASS", name, flush=True)
                return w, h, px

            def add_link(name, color, ctrl=False):
                w, h, px = visible(name, color)
                l, t, r, b = box_of(w, h, px, color)
                mon.move_to((l+r)//2, (t+b)//2)
                if ctrl:
                    mon.send("sendkey ctrl 1100", settle=0.25)
                mon.send("mouse_button "+("1" if ctrl else "4"), settle=0.25)
                mon.send("mouse_button 0", settle=0.9)

            def key(k):
                mon.send("sendkey "+k, settle=0.8)

            def tab(i):
                return INNER_X+5+i*220+60, INNER_Y+46+14

            vm.type("browser /home/open/a.htm\n")
            add_link("middle-link", TO_B)
            add_link("ctrl-link", TO_C, True)
            visible("source-still-visible", RED)
            log = vm.serial().lower()
            if ("browser window: a new one" in log or " -- page b" in log or " -- page c" in log or
                    log.count("browser: file:///home/open/a.htm --") != 1):
                raise SystemExit("FAIL a deferred link caused a load or window creation")
            mon.drag(tab(2), tab(0))
            visible("reorder-inactive", RED)
            key("ctrl-1")
            visible("router-target-first", YELLOW)
            mon.drag(tab(0), tab(2))
            visible("reorder-active", YELLOW)
            key("ctrl-pgup")
            visible("previous-tab", BLUE)
            key("ctrl-pgdn")
            visible("next-tab", YELLOW)
            mark = len(vm.serial())
            mon.click(*tab(0), button=4)
            visible("middle-close-inactive", YELLOW)
            mon.click(INNER_X+5+220-17, INNER_Y+46+14)
            visible("close-other-by-cross", YELLOW)
            time.sleep(0.6)
            if "browser: file:" in vm.serial()[mark:].lower():
                raise SystemExit("FAIL inactive close reloaded the active page")
            key("ctrl-shift-t")
            visible("reopen-neighbour", BLUE)
            key("ctrl-w")
            visible("return-to-active", YELLOW)
            key("ctrl-shift-p")
            vm.type("/home/open/a.htm\n")
            add_link("private-address-focus", TO_B)
            mon.click(*tab(2))
            visible("private-destination", BLUE)
            mon.drag(tab(2), tab(0))
            key("ctrl-2")
            visible("regular-after-private-move", YELLOW)
            mon.click(*tab(0), button=4)
            mon.click(*tab(1), button=4)
            key("ctrl-shift-t")
            visible("private-neighbours-not-reopened", BLUE)
            key("alt-q")
        finally:
            vm.stop()
        history = Fat16(disk).read_file("/home/history").lower()
        if history.count(b"a.htm") != 1 or history.count(b"c.htm") != 1 or history.count(b"b.htm") != 3:
            raise SystemExit("FAIL duplicate or private history " + repr(history))
        print("PASS only new regular visits and explicit reopen recorded")


if __name__ == "__main__":
    main()
