"""Check tab-local zoom, recovery and clearing history on an offline guest."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from historycheck import FILES, SCREEN, FORGET, box_of
from readfat import Fat16


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        disk = os.path.join(folder, "tabs.img")
        inputs = []
        test = "<body><div style='background:#169989;height:10rem;width:100px'></div></body>"
        for name, html in (("a.htm", FILES["a.htm"]), ("test.htm", test)):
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

            def key(k):
                mon.send("sendkey "+k, settle=0.65)

            def check(name, condition):
                _, _, _, path, ok = mon.wait_screen("recover-"+name, condition, timeout=10)
                if not ok:
                    raise SystemExit("FAIL "+name+" "+path)
                print("PASS", name, flush=True)

            def zoom(label, size):
                def measured(w, h, px):
                    box = box_of(px, w, SCREEN, (22, 153, 137))
                    return box and abs((box[3]-box[1]+1) - size*10) < 2
                check(label, measured)

            def red(w, h, px):
                return count_in(px, w, SCREEN, (224, 48, 64)) > 60000

            vm.type("browser /home/open/a.htm\n")
            check("original", red)
            key("ctrl-t")
            vm.type("/home/open/test.htm\n")
            zoom("default", 16)
            key("ctrl-equal")
            key("ctrl-equal")
            zoom("larger", 20)
            key("ctrl-shift-k")
            zoom("duplicate", 20)
            key("ctrl-0")
            zoom("reset", 16)
            key("ctrl-w")
            zoom("independent", 20)
            key("ctrl-w")
            check("only-original", red)
            key("ctrl-shift-t")
            zoom("restored", 20)

            # One tab remains in undo, another still open. Forget must
            # disqualify both, even if we close the open one afterwards.
            key("ctrl-1")
            check("regular", red)
            key("ctrl-l")
            vm.type("about:history\n")
            w, _, px, _, ok = mon.wait_screen("recover-forget",
                lambda w, h, px: bool(box_of(px, w, SCREEN, FORGET)), timeout=12)
            if not ok:
                raise SystemExit("FAIL no history button")
            l, t, r, b = box_of(px, w, SCREEN, FORGET)
            mon.click((l+r)//2, (t+b)//2)
            time.sleep(1)
            if "history, kept on this machine: 0 pages" not in vm.serial():
                raise SystemExit("FAIL history not cleared")
            key("ctrl-9")
            zoom("still-open", 20)
            key("ctrl-w")
            key("ctrl-shift-t")
            key("ctrl-shift-t")
            time.sleep(1)
            w, _, px, _ = mon.screen("recover-empty")
            if box_of(px, w, SCREEN, (22, 153, 137)):
                raise SystemExit("FAIL forgotten tab recovered")
            print("PASS cleared recovery list")
        finally:
            vm.stop()
        if Fat16(disk).read_file("/home/history"):
            raise SystemExit("FAIL history repopulated")
        print("PASS history remains empty on disk")


if __name__ == "__main__":
    main()
