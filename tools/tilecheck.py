"""Drive window placement in the desktop with no sound or external network."""
import os
import tempfile

from deskcheck import PAGE, WIN_X, WIN_Y, alt
from harness import BUILD, Guest, build_once, count_in


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        vm = Guest(os.path.join(folder, "tiles.img"), memory=256,
                   extra=["-audio", "none", "-nic", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()

            def verify(name, condition):
                _, _, _, path, passed = mon.wait_screen("tiles-" + name, condition, timeout=12)
                if not passed:
                    raise SystemExit("FAIL " + name + " " + path)
                print("PASS", name, flush=True)

            def original(w, h, px):
                return (count_in(px, w, (WIN_X, WIN_Y, WIN_X+762, WIN_Y+514), PAGE) > 340000
                        and count_in(px, w, (0, 555, 1024, 705), PAGE) < 500)

            def tile(index, bottom=710):
                def check(w, h, px):
                    for i in range(4):
                        x, y = i%2 * (w//2), i//2 * (bottom//2)
                        rect = (x+10, y+42, x+w//2-10, y+bottom//2-8)
                        area = (rect[2]-rect[0]) * (rect[3]-rect[1])
                        hits = count_in(px, w, rect, PAGE)
                        if (i == index and hits < area * 0.90) or (i != index and hits > 500):
                            return False
                    return True
                return check

            def cancel(x, y):
                mon.move_to(x, y)
                mon.send("mouse_button 1", settle=0.3)
                mon.send("mouse_move 95 60", settle=0.4)
                mon.send("sendkey esc", settle=0.4)
                mon.send("mouse_button 0", settle=0.4)

            def mode(width, height):
                vm.type("write /zelr.cfg width %d\n" % width)
                vm.type("append /zelr.cfg height %d\n" % height)
                verify("mode-%dx%d" % (width, height), lambda w, h, px: (w, h) == (width, height))

            verify("original", original)
            mode(640, 480)
            verify("smaller-workspace", lambda w, h, px:
                   count_in(px, w, (5, 40, 635, 405), PAGE) > 216000)
            mode(800, 600)
            mode(1024, 768)
            verify("size-and-position-restored", original)
            mode(640, 480)
            alt(mon, "left")
            mode(1024, 768)
            alt(mon, "down")
            verify("snap-retains-unconstrained-geometry", original)
            cancel(WIN_X+170, WIN_Y+17)
            verify("cancel-move", original)
            for i in range(4):
                alt(mon, str(i+1))
                verify("corner-" + str(i+1), tile(i))
            alt(mon, "up")
            verify("max", lambda w, h, px: count_in(px, w, (0, 40, w, h), PAGE) > 680000)
            alt(mon, "left")
            verify("half", lambda w, h, px: count_in(px, w, (0, 34, 512, 710), PAGE) > 310000
                   and count_in(px, w, (0, 715, 512, 760), PAGE) < 500)
            alt(mon, "down")
            verify("restore", original)

            mon.drag((WIN_X+180, WIN_Y+17), (4, 5))
            verify("drag-top-left", tile(0))
            cancel(180, 17)
            verify("cancel-detach", tile(0))
            cancel(509, 150)
            verify("cancel-resize", tile(0))
            mon.drag((160, 17), (1019, 762), steps=16)
            verify("drag-bottom-right", tile(3))
            alt(mon, "down")
            verify("restore-after-drag", original)
            alt(mon, "4")
            verify("before-dock-change", tile(3))
            vm.type("write /zelr.cfg dock_h 100\n")
            verify("after-dock-change", tile(3, 654))
            mon.drag((515, 440), (420, 440))
            # The mode commands leave several rows of text in the terminal.
            # Measure both sides of the new boundary, allowing for that ink.
            verify("resize-detaches", lambda w, h, px:
                   count_in(px, w, (425, 380, 504, 636), PAGE) > 14500 and
                   count_in(px, w, (390, 380, 414, 636), PAGE) < 50)
            alt(mon, "down")
            verify("minimize", lambda w, h, px: count_in(px, w, (420, 380, 1000, 636), PAGE) < 1000)
            alt(mon, "tab")
            mode(640, 480)
            # The taller dock is still in effect. Use the last visible
            # terminal row to find the grip independent of dock height.
            w, h, px, _ = mon.screen("tiles-grip")
            bottom = max(y for y in range(h) if count_in(px, w, (420, y, 630, y+1), PAGE) > 150)
            mon.drag((637, bottom-2), (540, bottom-22))
            verify("manual-shrink", lambda w, h, px:
                   count_in(px, w, (70, 142, 530, 337), PAGE) > 66000 and
                   count_in(px, w, (560, 40, 625, 337), PAGE) < 50)
            mode(1024, 768)
            verify("manual-size-wins", lambda w, h, px:
                   count_in(px, w, (70, 142, 530, 337), PAGE) > 66000 and
                   count_in(px, w, (560, 40, 930, 530), PAGE) < 50)
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
