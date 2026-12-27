"""Exercise responsive layout inside the real browser on a small offline VM."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import BUILD, Guest, ROOT, build_once, count_in

# Each colour names a particular branch. No scripts, network or timers
# are needed to switch between the layouts.
PAGE = """<!doctype html><title>Resize test</title><style>
body { margin: 0; }
main { background: #b45309; width: 100%; height: 112px }
@supports (display: grid) {
  @media (min-height: 620px) {
    main { background: #167a60 }
    @media (orientation: portrait) { main { background: #572b91 } }
  }
}
#grid { display:grid; grid-template-columns:1fr 1fr }
article { container:card / inline-size }
#indicator { height:54px; background:#cf4567 }
@container card (min-width:355px) { #indicator { background:#226bba } }
@container card (width >= 500px) { #indicator { background:#11705b } }
</style><main>Resize test</main>
<div id="grid"><article><div id="indicator"></div></article><article>Second column</article></div>"""
COMPACT, WIDE, TALL = (180,83,9), (22,122,96), (87,43,145)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = os.path.join(folder, "responsive.img")
        file = Path(folder, "size.htm")
        file.write_text(PAGE, encoding="ascii")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768", str(file)+":home/size.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=128, reuse=True, keep=True,
                   extra=["-nic","none","-audio","none","-vga","none",
                          "-device","VGA,xres=1280,yres=800"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mark = len(vm.serial())
            vm.type("browser /home/size.htm\n")

            def check(label, colour, chord=None):
                if chord:
                    mon.send("sendkey "+chord, settle=0.45)
                card = {COMPACT: (34,107,186), WIDE: (17,112,91), TALL: (207,69,103)}[colour]

                def matches(w, h, pixels):
                    if (w,h)!=(1280,800):
                        return False
                    return (count_in(pixels,w,(0,40,w,400),colour)>36000
                            and count_in(pixels,w,(0,40,w,540),card)>9500)
                _, _, _, shot, ok = mon.wait_screen("responsive-"+label, matches, timeout=16)
                if not ok:
                    print(vm.serial()[mark:][-800:])
                    raise SystemExit("FAIL "+label+" "+shot)
                print("PASS", label, flush=True)

            check("compact", COMPACT)
            check("maximized", WIDE, "alt-f")
            check("restored", COMPACT, "alt-f")
            check("half", TALL, "alt-left")
            check("normal", COMPACT, "alt-down")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
