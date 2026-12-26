"""Check glyph shadows and translucent ink over a real painted backdrop."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from browsercheck import PAGE
from historycheck import box_of

HTML = """<!doctype html><style>
body{margin:0;background:#000}
header{width:300px;height:10px;background:#1abf7c}
div{width:320px;height:70px;font-size:32px;font-weight:bold;line-height:1.1;color:white}
#a{text-shadow:50px 0 red,100px 0 #00ff00}
#b{color:transparent;text-shadow:50px 0 6px blue}
#c{background:linear-gradient(to right,red 50%,blue 50%);color:rgba(255,255,255,.5)}
#d{text-shadow:50px 0 rgba(255,0,0,.5),50px 0 blue}
#e{text-shadow:50px 0 red}
#e span{text-shadow:none}
</style><body><header></header><div id=a><span>M</span></div><div id=b>M</div>
<div id=c>M</div><div id=d>M</div><div id=e><span>M</span></div></body>"""
MARKER = (26, 191, 124)



def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        disk = os.path.join(folder, "paint.img")
        path = Path(folder, "paint.htm")
        path.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768", str(path)+":home/paint.htm"], check=True,
                       stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=512, reuse=True, keep=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(5)

            vm.type("browser /home/paint.htm\n")
            w, _, px, shot, ok = mon.wait_screen("textpaint",
                lambda w, h, px: count_in(px, w, PAGE, MARKER) > 2000, timeout=15)
            if not ok:
                raise SystemExit("FAIL missing marker " + shot)
            left, _, _, bottom = box_of(px, w, PAGE, MARKER)

            def region(row, offset):
                return [(x, y, tuple(px[i:i+3]))
                        for y in range(62) for x in range(45)
                        for i in [((bottom+1+70*row+y)*w+left+x+offset)*3]]

            def check(label, condition):
                if not condition:
                    raise SystemExit("FAIL "+label+" "+shot)
                print("PASS", label, flush=True)

            def solid(row, offset, color):
                return {(x, y) for x, y, rgb in region(row, offset)
                        if max(abs(a-b) for a, b in zip(rgb, color)) <= 2}

            glyph = solid(0, 0, (255, 255, 255))
            check("foreground glyph", len(glyph) > 20)
            check("first inherited layer", glyph == solid(0, 50, (255, 0, 0)))
            check("second inherited layer", glyph == solid(0, 100, (0, 255, 0)))
            check("transparent text keeps its shadow only",
                  all(rgb == (0, 0, 0) for _, _, rgb in region(1, 0)))
            halo = {(x, y) for x, y, (_, _, b) in region(1, 50) if b > 4}
            check("soft edge extends beyond glyph", len(halo) > len(glyph)*1.5)
            check("translucent ink blends with the red gradient",
                  len(solid(2, 0, (255, 128, 128))) > 20)
            check("first shadow painted over second", len(solid(3, 50, (128, 0, 127))) > 20)
            check("none suppresses inherited shadow",
                  all(rgb == (0, 0, 0) for _, _, rgb in region(4, 50)))
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
