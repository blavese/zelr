"""Silent QEMU test for browser site-data controls in both tab groups."""
import os
import tempfile
import time

from harness import Guest, BUILD, build_once, count_in
from historycheck import box_of

CLEAR = (0x53, 0x41, 0xb3)
CONFIRM = (0xba, 0x31, 0x45)
CANCEL = (0x42, 0x6a, 0xb2)
DONE = (0x16, 0x78, 0x56)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        vm = Guest(os.path.join(folder, "privacy.img"), memory=512,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            vm.type("browser\n")
            time.sleep(3)

            def check(label, color, click=True):
                # Hover changes the text colour. Restrict the sample to the
                # first card, and distinguish its actions by the Cancel link.
                area = (176, 255, 900, 400)
                hover = (8, 66, 160)

                def ready(width, height, data):
                    if count_in(data, width, area, color) >= 8:
                        return True
                    if color not in (CLEAR, CONFIRM):
                        return False
                    return (count_in(data, width, area, hover) > 40 and
                            (count_in(data, width, area, CANCEL) > 10) == (color == CONFIRM))

                # Move off links after navigation, once the page accepts input.
                mon.move_to(755 if click else 800, 222)
                w, _, px, shot, ok = mon.wait_screen("privacy-" + label,
                    ready,
                    timeout=12)
                if not ok:
                    raise SystemExit("FAIL " + label + " " + shot)
                if click:
                    x0, y0, x1, y1 = box_of(px, w, area, color) or box_of(px, w, area, hover)
                    mon.click((x0 + x1)//2, (y0 + y1)//2)
                    time.sleep(0.7)
                print("PASS", label, flush=True)

            mon.send("sendkey ctrl-comma", settle=0.8)
            check("settings", CLEAR)
            check("cancel", CANCEL)
            check("try-again", CLEAR)
            check("confirm", CONFIRM)
            check("cleared", DONE, False)
            mon.send("sendkey ctrl-shift-p", settle=1.3)
            mon.send("sendkey ctrl-comma", settle=0.8)
            check("private", CLEAR)
            check("pending", CONFIRM, False)
            mon.send("sendkey ctrl-tab", settle=1.1)
            check("no-shared-confirmation", CLEAR, False)
            mon.send("sendkey ctrl-tab", settle=1.1)
            check("confirmation-expired", CLEAR)
            check("private-confirm", CONFIRM)
            check("private-cleared", DONE, False)
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
