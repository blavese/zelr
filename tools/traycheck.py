"""Exercise tray controls offline, then copy the isolated DHCP configuration."""
import os
import tempfile

import netcheck as net
import volcheck as vol
from harness import Guest, BUILD, build_once, count_in
from deskcheck import PAGE


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        vm = Guest(os.path.join(folder, "tray.img"), memory=256,
                   extra=vol.RTC + ["-audio", "none", "-nic", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()

            def check(name, want):
                _, _, _, shot, ok = mon.wait_screen("tray-" + name, want, timeout=15)
                if not ok:
                    raise SystemExit("FAIL " + name + " " + shot)
                print("PASS", name, flush=True)

            def level(name, low, high):
                check(name, lambda w, h, px:
                      low <= count_in(px, w, vol.TRACK_RECT, vol.ACCENT) <= high)

            def selected(name, x, y):
                # Each additional Settings window cascades until it reaches the dock.
                rect = (x, y, x + 156, y + 26)
                check(name, lambda w, h, px: count_in(px, w, rect, (223, 228, 245)) > 3200)

            check("desktop", lambda w, h, px: count_in(px, w, (130, 80, 890, 540), PAGE) > 300000)
            mon.click(*vol.VOL_ICON)
            level("volume", 600, 620)
            mon.click(vol.POP_X + 45, vol.POP_Y + 22)
            level("mute", 80, 110)
            mon.send("sendkey m", settle=0.5)
            level("restore", 600, 620)
            mon.send("sendkey up", settle=0.5)
            level("raise", 640, 660)
            mon.send("sendkey down", settle=0.5)
            level("lower", 600, 620)
            mon.click(vol.POP_X + 135, vol.POP_Y + 22)
            selected("Sound", 176, 479)
            for x, name, sx, sy in [(65, "Network", 224, 529), (190, "Wireless", 272, 333)]:
                mon.click(*net.NET_ICON)
                mon.click(net.POP_X + x, net.POP_Y + net.NETPOP_H - 62)
                selected(name, sx, sy)
            mon.click(510, 286)
            selected("return-to-network", 272, 529)
        finally:
            vm.stop()

        vm = Guest(os.path.join(folder, "copy.img"), memory=256,
                   extra=vol.RTC + ["-audio", "none", "-nic", "user,restrict=on"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            check("wired", lambda w, h, px: count_in(px, w, (130, 80, 890, 540), PAGE) > 300000)
            mon.click(*net.NET_ICON)
            mon.click(net.POP_X + 65, net.POP_Y + net.NETPOP_H - 62)
            selected("Network-wired", 176, 507)
            mon.click(717, 220)
            mon.screen("tray-copied")
            mon.send("sendkey alt-q", settle=1)
            mon.send("sendkey esc")
            if not vm.wait_serial("back at the shell", timeout=20):
                raise SystemExit("FAIL return to shell")
            details = vm.fresh("cat /sys/clipboard")
            if not all(word in details for word in ("10.0.2.15", "netmask", "gateway", "dns", "packets")):
                raise SystemExit("FAIL Copy details " + details)
            print("PASS isolated network details", flush=True)
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
