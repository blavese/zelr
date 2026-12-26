"""Drive desktop shortcut selection, cancellation, pinning and persistence."""
import os
import tempfile
import time

from deskcheck import PAGE, alt
from harness import BUILD, Guest, build_once, count_in
from readfat import Fat16


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = os.path.join(folder, "personal.img")

        def check(name, predicate):
            _, _, _, shot, ok = mon.wait_screen("personal-"+name, predicate, timeout=10)
            if not ok:
                raise SystemExit("FAIL "+name+" "+shot)
            print("PASS", name, flush=True)

        def term(w, h, px):
            return count_in(px, w, (130, 80, 890, 540), PAGE) > 300000

        def icons(x, y):
            return lambda w, h, px: (
                count_in(px, w, (x-28, y-24, x+28, y+26), (226, 184, 78)) > 75 and
                count_in(px, w, (x-28, y+64, x+28, y+112), (252, 252, 255)) > 150)

        def pins(*colors):
            def matches(w, h, px):
                for i, color in enumerate(colors):
                    x = 126+i*40
                    if count_in(px, w, (x, 717, x+34, 747), color) < 55:
                        return False
                return True
            return matches

        def cancel(start, dx, dy):
            mon.move_to(*start)
            mon.send("mouse_button 1", settle=0.3)
            mon.send("mouse_move %d %d" % (dx, dy), settle=0.4)
            mon.send("sendkey esc", settle=0.4)
            mon.send("mouse_button 0", settle=0.4)

        files, notes, terminal = (230, 180, 69), (249, 212, 117), (32, 43, 58)
        original = (64, 124)
        moved = (370, 278)
        for boot in range(2):
            vm = Guest(disk, memory=256, keep=True, reuse=bool(boot),
                       extra=["-audio", "none", "-nic", "none"])
            try:
                vm.wait_boot()
                vm.type("desktop\n")
                mon = vm.monitor()
                check("desktop-"+str(boot), term)
                alt(mon, "d")
                check("hidden-"+str(boot), lambda w, h, px: not term(w, h, px))
                if boot:
                    check("positions-after-reboot", icons(*moved))
                    check("pins-after-reboot", pins(terminal, files, notes))
                    mon.click(580, 295, button=2)
                    time.sleep(0.6)
                    mon.click(640, 295+8+6*30+15)
                    check("arrange", icons(*original))
                    continue

                alt(mon, "d")
                check("restore", term)
                alt(mon, "d")
                cancel(original, 95, 68)
                check("escape-drag", icons(*original))
                mon.drag((135, 114), (31, 230))
                mon.drag(original, moved)
                check("selection-moved", icons(*moved))
                mon.drag(moved, (64, 299))
                check("collision-cancels-group", icons(*moved))
                mon.drag(moved, (340, 731))
                mon.move_to(720, 420)
                check("pin-selection", pins(files, notes))
                check("pin-preserves-position", icons(*moved))
                mon.drag((64, 36), (143, 732), steps=14)
                mon.move_to(720, 420)
                order = pins(terminal, files, notes)
                check("insert-at-first-pin", order)
                cancel((143, 732), 80, 0)
                check("escape-pin-reorder", order)
                mon.drag((64, 36), (418, 731), steps=14)
                check("repeat-drop-keeps-order", order)
                mon.send("sendkey ctrl-alt-1", settle=0.5)
                check("keyboard-activate-pin", term)
                mon.send("sendkey ctrl-alt-1", settle=0.5)
                check("keyboard-minimize-pin", lambda w, h, px: not term(w, h, px))
            finally:
                vm.stop()
        vol = Fat16(disk)
        try:
            if vol.read_file("/cfg/desktop.pos") != bytes(28):
                raise SystemExit("FAIL saved reset")
            data = vol.read_file("/cfg/dock.pins")
            names = [data[at:at+32].rstrip(b"\0") for at in range(0, len(data), 32)]
            if [name for name in names if name] != [b"/bin/term", b"/bin/files", b"/bin/notes"]:
                raise SystemExit("FAIL saved pin order")
        finally:
            vol.f.close()
        print("PASS saved arrangement and unique pins")


if __name__ == "__main__":
    main()
