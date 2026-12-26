"""Boot the desktop against different EDIDs with QEMU standard VGA."""
import os
import sys

from deskcheck import panel_showing
from harness import BUILD, Checks, Guest, build_once


def main():
    build_once()
    checks = Checks("display fitting")
    for name, spec, expected in (
        ("wide", "xres=1440,yres=900", [(1440, 900)]),
        ("portrait", "xres=900,yres=1440", [(900, 1440), (896, 1440)]),
        ("ultrawide", "xres=2560,yres=1080", [(2560, 1080)]),
        ("superwide", "xres=5120,yres=1440,vgamem_mb=16", [(3840, 1080)]),
        ("native-4k", "xres=3840,yres=2160,vgamem_mb=32", [(3840, 2160)]),
        ("scaled-4k", "xres=3840,yres=2160,vgamem_mb=16", [(2560, 1440)]),
        ("rotated-4k", "xres=2160,yres=3840,vgamem_mb=8", [(1080, 1920)]),
        ("no-edid", "edid=off", [(1024, 768)]),
        ("limited-vram", "xres=3840,yres=2160,vgamem_mb=8", [(1920, 1080)]),
    ):
        disk = os.path.join(BUILD, "display-%s-%d.img" % (name, os.getpid()))
        vm = Guest(disk, memory=512, args="", extra=[
            "-vga", "none", "-device", "VGA," + spec, "-nic", "none"])
        try:
            mon = vm.monitor()
            w, h, _, shot, ready = mon.wait_screen(
                "display-" + name, lambda w, h, px: panel_showing(px, w, h), timeout=40)
            checks.add("%s desktop at %dx%d" % (name, w, h),
                       ready and (w, h) in expected, shot)
        finally:
            vm.stop()
    return checks.report(keep="--keep" in sys.argv)


if __name__ == "__main__":
    sys.exit(main())
