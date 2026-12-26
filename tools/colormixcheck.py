"""Check the rendered browser framebuffer with a local CSS colour fixture."""
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import BUILD, ROOT, Guest, build_once, count_in

PAGE = """<!doctype html><html><head><title>Colour interpolation</title><style>
:root { --brand: #ff0000 }
body { margin: 0; background: #000000; color: white }
div { height: 78px; padding: 6px; font-size: 30px }
.a { background: #ff0000 }
@supports (color: color-mix(in srgb, red, blue)) {
    .a { background: color-mix(in srgb, var(--brand), blue) }
}
.b { background: color-mix(in oklab, red, blue) }
.c { background: color-mix(in srgb-linear, black, white); color: black }
.d { color: color-mix(in srgb, white 40%, transparent) }
</style></head><body>
<div class="a">sRGB</div>
<div class="b">OKLab</div>
<div class="c">Linear light</div>
<div class="d">Translucent text on black</div>
</body></html>"""


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = Path(folder, "color.img")
        page = Path(folder, "color.htm")
        page.write_text(PAGE, encoding="ascii")
        subprocess.run([sys.executable, Path(ROOT, "tools", "mkfat.py"), disk,
                        "32768", str(page) + ":home/color.htm"], check=True,
                       stdout=subprocess.DEVNULL)
        vm = Guest(str(disk), memory=512, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            vm.type("browser /home/color.htm\n")
            expected = {(128, 0, 128): 25000, (140, 83, 162): 25000,
                        (188, 188, 188): 25000, (102, 102, 102): 100}
            counts = {}

            def rendered(w, h, px):
                for rgb in expected:
                    counts[rgb] = count_in(px, w, (180, 140, 1000, 550), rgb)
                return all(counts[rgb] >= expected[rgb] for rgb in expected)

            _, _, _, shot, passed = mon.wait_screen("colormix", rendered, timeout=15)
            print("Pixels by colour", counts)
            if not passed:
                raise SystemExit("FAIL " + shot)
            print("PASS rendered colour mixes and translucent ink")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
