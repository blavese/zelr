"""Silent checks of opt-in browser defaults and the private cookie switch."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from historycheck import box_of
from readfat import Fat16

PROTECTED, SHARED = (35, 96, 83), (160, 75, 41)
SAVING, PAUSED = (53, 97, 174), (163, 68, 96)
LARGER, TABS, WINDOWS = (44, 96, 147), (84, 92, 164), (20, 115, 98)
SAVE, RESET, SAVED = (69, 56, 168), (117, 97, 68), (19, 113, 78)
AREA = (170, 180, 998, 657)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        disk = os.path.join(folder, "prefs.img")
        page = Path(folder, "size.htm")
        page.write_text("<title>measure</title><style>div{width:10rem;height:60px;"
                        "background:#df3210}</style><div></div>", encoding="ascii")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768", str(page)+":home/size.htm"], check=True,
                       stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=512, keep=True, reuse=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)

            def key(name):
                mon.send("sendkey "+name, settle=0.8)

            def find(label, color, click=False):
                mon.move_to(905, 425)
                for _ in range(8):
                    time.sleep(0.23)
                    w, _, px, path = mon.screen("prefs-"+label)
                    if count_in(px, w, AREA, color) >= 8:
                        left, top, right, bottom = box_of(px, w, AREA, color)
                        if click:
                            mon.click((left+right)//2, (top+bottom)//2)
                            time.sleep(0.6)
                        print("PASS", label, flush=True)
                        return right-left+1
                    mon.send("mouse_move 0 0 1", settle=0.2)
                raise SystemExit("FAIL "+label+" "+path)

            vm.type("browser\n")
            time.sleep(3)
            w, _, px, shot = mon.screen("prefs-start")
            for color in [(177, 46, 69), (104, 67, 180), (36, 104, 106), (156, 77, 33)]:
                if count_in(px, w, AREA, color) < 8:
                    raise SystemExit("FAIL missing quick link "+shot)
            find("new-private", (85, 66, 148), True)
            find("private-start", (69, 51, 130))
            key("ctrl-w")
            key("ctrl-comma")
            find("pause", SAVING, True)
            find("paused", PAUSED)
            find("share", PROTECTED, True)
            find("larger", LARGER, True)
            find("tabs", TABS, True)
            find("save", SAVE, True)
            find("saved", SAVED)
            key("alt-q")
            time.sleep(1)
            vm.type("browser /home/size.htm\n")
            time.sleep(3)
            measure = (223, 50, 16)
            if find("default-18px", measure) != 180:
                raise SystemExit("FAIL unexpected new window size")
            key("ctrl-minus")
            if find("zoom-out", measure) != 160:
                raise SystemExit("FAIL zoom")
            key("ctrl-0")
            if find("zoom-reset", measure) != 180:
                raise SystemExit("FAIL default reset")
            key("ctrl-comma")
            find("shared-restored", SHARED)
            find("paused-restored", PAUSED)
            find("windows-restored", WINDOWS)
            key("ctrl-shift-p")
            key("ctrl-comma")
            find("protected-in-private", PROTECTED, True)
            find("private-switch", SHARED)
            key("ctrl-w")
            key("ctrl-shift-p")
            key("ctrl-comma")
            find("private-reset", PROTECTED)
            key("ctrl-w")
            key("home")
            find("regular-unchanged", SHARED)
            find("reset", RESET, True)
            key("home")
            find("reset-protected", PROTECTED)
            find("reset-history", SAVING)
            find("reset-tabs", TABS)
            key("alt-q")
        finally:
            vm.stop()
        vol = Fat16(disk)
        try:
            prefs = vol.read_file("/home/webprefs.cfg")
            visits = vol.read_file("/home/history") or b""
        finally:
            vol.f.close()
        if prefs != b"history 0\npartition 0\ntabs 0\ntext 18\n":
            raise SystemExit("FAIL unexpected saved preferences")
        if b"size.htm" in visits.lower():
            raise SystemExit("FAIL paused visit persisted")
        print("PASS no saved visits or private overrides")


if __name__ == "__main__":
    main()
