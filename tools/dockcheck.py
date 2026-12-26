"""Drive dock pins, reordering and reveal over a maximised application."""
import os
import tempfile
import time

from deskcheck import BTN_MAX, DOCK_BADGE, PAGE, pane_row
from harness import Guest, BUILD, build_once, count_in
from readfat import Fat16


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = os.path.join(folder, "dock.img")
        vm = Guest(disk, memory=256, keep=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()

            def check(name, want):
                _, _, _, shot, ok = mon.wait_screen("dock-" + name, want, timeout=14)
                if not ok:
                    raise SystemExit("FAIL " + name + " " + shot)
                print("PASS", name, flush=True)

            def terminal(px, w):
                return count_in(px, w, (130, 80, 890, 540), PAGE)

            def icon(px, w, slot, rgb):
                x = 126 + slot*40
                return count_in(px, w, (x, 717, x+34, 747), rgb) > 55

            folder_color = (0xe6, 0xb4, 0x45)
            notes_color = (0xf9, 0xd4, 0x75)
            term_color = (0x20, 0x2b, 0x3a)
            check("desktop", lambda w, h, px: terminal(px, w) > 300000)
            mon.click(150, 731, button=2)
            mon.move_to(550, 340)
            check("pin-running", lambda w, h, px: icon(px, w, 0, term_color))
            for j, color in [(1, folder_color), (2, notes_color)]:
                mon.click(*DOCK_BADGE)
                time.sleep(0.6)
                mon.click(*pane_row(j), button=2)
                check("pin-" + str(j), lambda w, h, px: icon(px, w, j, color))

            mon.drag((143, 732), (223, 732))
            mon.move_to(540, 340)

            def reordered(w, h, px):
                return (icon(px, w, 0, folder_color) and icon(px, w, 1, notes_color)
                        and icon(px, w, 2, term_color) and terminal(px, w) > 300000)

            check("reorder-without-minimising", reordered)
            mon.drag((143, 732), (350, 640))
            check("drop-outside-cancels", reordered)
            mon.click(*BTN_MAX)
            check("maximise", lambda w, h, px: count_in(px, w, (0, 0, w, h), PAGE) > 730000)
            mon.move_to(223, 767)
            time.sleep(1.0)
            mon.send("mouse_move 0 -35", settle=0.5)
            check("revealed", lambda w, h, px: icon(px, w, 0, folder_color))
            mon.send("mouse_button 1", settle=0.25)
            mon.send("mouse_button 0", settle=0.6)
            check("minimise-through-dock", lambda w, h, px: terminal(px, w) < 500)
            mon.send("mouse_button 1", settle=0.25)
            mon.send("mouse_button 0", settle=0.6)
            check("restore", lambda w, h, px: terminal(px, w) > 300000)
            mon.move_to(223, 767)
            time.sleep(1)
            mon.send("mouse_move -40 -35", settle=0.4)
            mon.send("mouse_button 2", settle=0.25)
            mon.send("mouse_button 0", settle=0.5)
            mon.move_to(540, 340)
            time.sleep(1)
        finally:
            vm.stop()
        data = Fat16(disk).read_file("/cfg/dock.pins")
        if not data or len(data) != 320:
            raise SystemExit("FAIL missing saved pins")
        pins = [data[i:i+32].split(bytes(1))[0] for i in range(0, len(data), 32)]
        if [p for p in pins if p] != [b"/bin/files", b"/bin/term"]:
            raise SystemExit("FAIL saved order " + repr(pins))
        print("PASS saved order and unpin")


if __name__ == "__main__":
    main()
