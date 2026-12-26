"""Drive native select controls against a local form and check the actual submission."""
import os
import tempfile
import time
from urllib.parse import parse_qs

from formcheck import PAGE, PARK, UI_GAP, UI_ROW
from harness import Guest, ROOT, build_once, count_in
from historycheck import box_of
from webserver import Server


def main():
    build_once()
    with Server() as srv, tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        vm = Guest(os.path.join(folder, "choice.img"), memory=512,
                   extra=srv.qemu_args() + ["-audio", "none"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            time.sleep(5)
            mon = vm.monitor()
            srv.forget()
            vm.type("browser http://%s/choices\n" % srv.host)
            mon.move_to(*PARK)
            paper = (16, 32, 64)
            w, _, px, shot, ok = mon.wait_screen("choice", lambda w, h, px:
                count_in(px, w, PAGE, paper) > 4000, timeout=24)
            if not ok:
                raise SystemExit("FAIL missing dropdown " + shot)
            x, y, right, bottom = box_of(px, w, PAGE, paper)
            mon.click(x+30, y+16)
            mon.click(x+40, bottom+UI_GAP+UI_ROW+UI_ROW//2)
            mon.move_to(*PARK)

            def keys(*sequence):
                for key in sequence:
                    mon.send("sendkey " + key, settle=0.48)

            keys("spc", "down", "esc")  # abandoning France must preserve Canada
            keys("tab", "down", "ret")  # Monday past disabled Tuesday
            keys("tab", "spc", "end", "up", "ret")
            keys("tab", "b", "ret")  # match the displayed option label
            keys("tab", "spc", "spc", "down", "spc", "down", "spc", "ret")
            keys("tab", "a", "ret")
            for _ in range(60):
                if srv.received():
                    break
                time.sleep(0.25)
            if not srv.received():
                mon.screen("choice-failure")
                raise SystemExit("FAIL no form request")
            sent = parse_qs(srv.received()[0][1], keep_blank_values=True)
            print("Received", sent)
            if sent.get("days") != ["Tue", "Thu"]:
                raise SystemExit("FAIL toggling multiple choices or omitting disabled values")
            print("PASS multiple selection and repeated form keys")
            for field, expected in dict(place="ca", events="ica", day="Wednesday",
                                        number="28", fruit="blue", finish="a").items():
                if sent.get(field) != [expected]:
                    raise SystemExit("FAIL " + field)
                print("PASS", field)
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
