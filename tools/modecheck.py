"""Switch live modes through Settings with the guest screen captured silently."""
import os
import sys
import tempfile
import time

from harness import BUILD, Guest, build_once
from deskcheck import panel_showing


def exercise(adapter):
    with tempfile.TemporaryDirectory(dir=BUILD) as temp:
        video = ["-vga", "none", "-device", "VGA,xres=1024,yres=768"] if adapter == "std" else ["-vga", adapter]
        vm = Guest(os.path.join(temp, "desktop.img"), memory=512,
                   extra=["-nic", "none", "-audio", "none"] + video)
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()

            def expect(name, width, height):
                w, h, _, shot, ok = mon.wait_screen(
                    "mode-" + adapter + "-" + name,
                    lambda w, h, px: (w, h) == (width, height) and panel_showing(px, w, h),
                    timeout=18)
                print(adapter, name, w, h, ok, flush=True)
                if not ok:
                    print(vm.tail()[-640:])
                    raise SystemExit("FAIL " + shot)

            expect("initial", 1024, 768)
            vm.type("settings\n")
            time.sleep(4)
            # Settings opens after the terminal at client origin (173, 107).
            mon.click(250, 268)
            time.sleep(1)
            expect("settings", 1024, 768)
            mon.click(395, 400)
            vm.type("1280")
            mon.send("sendkey tab", settle=0.3)
            vm.type("800")
            mon.send("sendkey ret", settle=1.0)
            expect("custom", 1280, 800)
            mon.send("sendkey ret", settle=1.0)
            expect("confirmed", 1280, 800)
            # A second trial must restore the saved custom size on Escape
            # and after the compositor deadline, even without any input.
            mon.click(394, 252)
            expect("trial", 1280, 720)
            mon.send("sendkey esc", settle=1.0)
            expect("reverted", 1280, 800)
            mon.click(394, 252)
            expect("trial-again", 1280, 720)
            expect("timeout", 1280, 800)
            mon.click(394, 216)
            time.sleep(1)
            expect("automatic", 1024, 768)
            # The right half must stay attached to the right edge when the
            # display grows. Clicking Auto in its new position verifies it.
            mon.send("sendkey alt-right", settle=1.0)
            expect("snap", 1024, 768)
            mon.click(739, 178)
            time.sleep(1)
            expect("snap-wide", 1280, 720)
            mon.send("sendkey ret", settle=1.0)
            mon.click(866, 142)
            time.sleep(1)
            expect("snap-back", 1024, 768)
            # Anchor both axes this time. The dock reserves 58 pixels.
            mon.send("sendkey alt-4", settle=1.0)
            mon.click(739, 178 + (768 - 58)//2)
            expect("corner-wide", 1280, 720)
            mon.send("sendkey ret", settle=1.0)
            mon.click(866, 142 + (720 - 58)//2)
            expect("corner-back", 1024, 768)
            mon.click(739, 178 + (768 - 58)//2)
            expect("trial-close", 1280, 720)
            mon.send("sendkey alt-q", settle=1.0)
            expect("owner-closed", 1024, 768)
        finally:
            vm.stop()


if __name__ == "__main__":
    build_once()
    for adapter in sys.argv[1:] or ["std", "vmware"]:
        exercise(adapter)
