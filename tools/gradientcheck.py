"""Sample browser-painted gradients on an offline guest."""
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
body{background:#211b30;margin:0}
div{width:300px;height:110px;border-radius:24px}
header{width:300px;height:10px;background:#1abf7c}
#a{background:radial-gradient(circle 50px at 25% 50%,red 0% 40%,blue 40% 100%)}
#b{background:radial-gradient(ellipse closest-side,white,black)}
#c{background:radial-gradient(circle at left top,white,transparent)}
#d{--end:blue;background:radial-gradient(circle 12px at 32% 50%,yellow 0% 80%,transparent 90%),
  linear-gradient(1.571rad,red,var(--end))}
#line{position:absolute;left:340px;top:10px;width:150px;height:70px;
 background:linear-gradient(to right,red 0% 60%,blue 60% 100%) no-repeat;
 background-size:calc(100% - 30px) 3px;background-position:left 100% top 100%}
strong{font-size:36px;background:linear-gradient(90deg,red 0% 50%,blue 50% 100%);background-clip:text;color:transparent}
</style><body><header></header><section id=line></section><div id=a></div><div id=b></div><div id=c></div><div id=d><svg width="300" height="90" viewBox="0 0 300 90">
<rect x="130" y="10" width="40" height="70" fill="#00ff00"/></svg></div>\n<strong>MMMMMM</strong>"""
MARKER = (26, 191, 124)
BASE = (33, 27, 48)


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
            w, _, px, shot, ok = mon.wait_screen("gradients",
                lambda w, h, px: count_in(px, w, PAGE, MARKER) > 2000, timeout=15)
            if not ok:
                raise SystemExit("FAIL missing marker " + shot)
            left, _, _, bottom = box_of(px, w, PAGE, MARKER)

            def check(label, x, y, expected, tolerance=3):
                offset = ((bottom+1+y)*w + left+x)*3
                actual = tuple(px[offset:offset+3])
                if max(abs(a-b) for a, b in zip(actual, expected)) > tolerance:
                    raise SystemExit(f"FAIL {label} {actual} expected {expected} {shot}")
                print("PASS", label, actual, flush=True)

            check("underline leaves its label clear", 393, 32, BASE)
            check("calculated width leaves a gap", 355, 68, BASE)
            check("positioned gradient underline", 372, 68, (255, 0, 0))
            check("second colour at the right edge", 485, 68, (0, 0, 255))
            check("round corner", 2, 2, BASE)
            check("circle core", 93, 55, (255, 0, 0))
            check("circle hard edge", 96, 55, (0, 0, 255))
            check("ellipse centre", 150, 165, (253, 253, 253))
            check("ellipse x", 225, 165, (127, 127, 127))
            check("ellipse y", 150, 192, (127, 127, 127))
            check("alpha over body", 150, 275, (144, 141, 151))
            check("linear rounded corner", 2, 332, BASE)
            check("radians left", 30, 385, (229, 0, 26))
            check("radial highlight on linear gradient", 96, 385, (255, 255, 0))
            check("inline SVG over gradient", 150, 385, (0, 255, 0))
            check("radians right", 270, 385, (25, 0, 230))
            # Both stops must reach the glyphs while the gaps between
            # strokes keep the body colour. A filled rectangle fails.
            top = bottom + 441
            area = (left, top, left + 220, top + 52)
            red = count_in(px, w, area, (255, 0, 0))
            blue = count_in(px, w, area, (0, 0, 255))
            paper = count_in(px, w, area, BASE)
            if min(red, blue) < 60 or paper < 7400:
                raise SystemExit(f"FAIL gradient lettering {red} {blue} {paper} {shot}")
            print("PASS gradient lettering", red, blue, paper)
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
