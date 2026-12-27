"""Optional live smoke test for the Vite homepage in a silent Zelr guest.

This needs network access. The canvas rectangle and palette depend on the
current website and the default 1024 by 768 desktop. A redesign may need
a new sample area. This is a motion check, not a frame rate benchmark.
"""
import os
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, Guest, build_once


def scene(width, height, rgb):
    left, top = PAGE[:2]
    if (width, height) != (1024, 768):
        raise ValueError("Expected a 1024 by 768 guest")
    # Exclude the title, sponsor strip, toolbar, clock and pointer.
    return b"".join(rgb[(y*width+left+480)*3:(y*width+left+750)*3]
                    for y in range(top+120, top+408))


def visible(pixels):
    purple = dark = 0
    for r, g, b in zip(pixels[::3], pixels[1::3], pixels[2::3]):
        if b > 90 and b > g+38 and r > g+14:
            purple += 1
        elif max(r, g, b) < 52:
            dark += 1
    return purple >= 150 and dark > 30000


def changes(a, b):
    return sum(max(abs(a[i+j]-b[i+j]) for j in range(3)) > 22
               for i in range(0, len(a), 3))


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        vm = Guest(os.path.join(folder, "vite.img"), memory=1152, machine="q35",
                   extra=["-audio", "none", "-nic", "user,model=e1000"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            time.sleep(3)
            mon = vm.monitor()
            mon.move_to(15, 15)
            vm.type("browser https://vite.dev/\n")
            started = time.monotonic()
            first = None
            while time.monotonic() - started < 145:
                time.sleep(2)
                tag = "vite-first" if first is None else "vite-next"
                w, h, rgb, path = mon.screen(tag)
                pixels = scene(w, h, rgb)
                if not visible(pixels):
                    continue
                if first is None:
                    first = pixels
                    print("PASS visible Rive artwork", path, flush=True)
                    continue
                changed = changes(first, pixels)
                if changed >= 450:
                    print("PASS distinct animation frames", changed, "changed pixels", path)
                    return
            raise SystemExit("FAIL no motion detected in Vite's hero canvas")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
