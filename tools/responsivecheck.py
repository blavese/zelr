"""Verify responsive image choices in a live guest without a network."""
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import BUILD, Guest, ROOT, build_once, count_in
from menucheck import png

SMALL = (24, 108, 224)
LARGE = (236, 80, 60)
FALLBACK = (160, 80, 192)
KEEP = (64, 176, 108)
SCREEN = (0, 0, 1024, 768)
PAGE = b"""<!doctype html><title>Responsive gallery</title>
<style>body{margin:0}img{display:block;width:280px;height:100px}</style>
<img src="base.png" srcset="large.png 960w, small.png 400w"
     sizes="(max-width:600px) 280px, 800px">
<picture><source media="(min-width:601px)" srcset="large.png 1.5x, base.png 1x">
<img src="small.png"></picture>
<img src="base.png" srcset="broken.png 300w, keep.png 900w"
     sizes="(max-width:600px) 260px, 760px">"""


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "responsive.img"))
        files = {"test.htm": PAGE, "broken.png": b"invalid image"}
        for name, rgb in [("small", SMALL), ("large", LARGE), ("base", FALLBACK), ("keep", KEEP)]:
            files[name + ".png"] = png(280, 100, rgb)
        args = []
        for name, data in files.items():
            path = Path(folder, name)
            path.write_bytes(data)
            args.append(str(path) + ":home/cards/" + name)
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")), disk, "32768"] + args,
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=512, reuse=True, keep=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            time.sleep(4)
            mon = vm.monitor()

            def expect(name, wide):
                def matches(w, h, px):
                    if count_in(px, w, SCREEN, KEEP) < 26000:
                        return False
                    if wide:
                        return all(count_in(px, w, SCREEN, rgb) > 26000 for rgb in (LARGE, FALLBACK))
                    return count_in(px, w, SCREEN, SMALL) > 52000

                _, _, _, shot, ok = mon.wait_screen("responsive-" + name, matches, timeout=18)
                if not ok:
                    print(vm.tail()[-480:])
                    raise SystemExit("FAIL " + shot)
                print("PASS", name, flush=True)

            vm.type("browser /home/cards/test.htm\n")
            expect("wide", True)
            mon.send("sendkey alt-left", settle=2)
            expect("narrow", False)
            mon.send("sendkey alt-up", settle=2)
            expect("wide-again", True)
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
