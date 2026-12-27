"""Silent play checks for Klondike and the single-zero wheel at 1024x768."""
import os
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from historycheck import box_of


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as tmp:
        vm = Guest(os.path.join(tmp, "tables.img"), memory=512,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("cardtest\n")
            if not vm.wait_serial("CARDTEST_PASS", timeout=30):
                raise SystemExit(vm.serial()[-1200:])
            print("PASS cardtest", flush=True)
            mon = vm.monitor()

            def check(name, test):
                w, _, pixels, shot, ok = mon.wait_screen(name, test, timeout=25)
                if not ok:
                    raise SystemExit("FAIL " + name + " " + shot)
                print("PASS", name, flush=True)
                return w, pixels

            def launch(name):
                vm.type("desktop\n")
                time.sleep(5)
                vm.type(name + "\n")
                mon.move_to(20, 20)

            launch("solitaire")
            check("klondike", lambda w, h, p:
                  count_in(p, w, (170, 230, 980, 640), (16, 89, 79)) > 30000)
            waste = (300, 165, 383, 265)

            def paper(p, w):
                return count_in(p, w, waste, (255, 255, 255)) > 2300

            mon.send("sendkey spc")
            check("klondike-draw", lambda w, h, p: paper(p, w))
            mon.send("sendkey u")
            check("klondike-undo", lambda w, h, p: not paper(p, w))
            before = vm.prompts()
            mon.send("sendkey alt-esc")
            if not vm.wait_prompt(before + 1, timeout=30):
                raise SystemExit("Desktop did not close")
            launch("roulette")
            green = (22, 129, 103)
            gold = (245, 206, 131)
            area = (400, 120, 850, 580)
            w, p = check("roulette", lambda w, h, p: count_in(p, w, area, green) > 8000)
            x, y, right, bottom = box_of(p, w, area, green)
            pocket = (x, y, right+1, bottom+1)
            mon.click((x+right)//2, (y+bottom)//2)
            check("roulette-chip", lambda w, h, p: count_in(p, w, pocket, gold) > 300)
            mon.send("sendkey spc")
            check("roulette-settled", lambda w, h, p:
                  count_in(p, w, pocket, gold) < 30 and
                  count_in(p, w, (890, 590, 1024, 667), gold) > 1000)
            mon.click(840, 623)
            check("roulette-rebet", lambda w, h, p: count_in(p, w, pocket, gold) > 300)
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
