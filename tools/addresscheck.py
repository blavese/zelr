"""Exercise DHCP refresh and recovery on an isolated QEMU network."""
import os
import tempfile
import time

from harness import Guest, BUILD, build_once


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        vm = Guest(os.path.join(tmp, "refresh.img"), memory=256,
                   extra=["-audio", "none", "-netdev", "user,id=isolated,restrict=on",
                          "-device", "e1000,id=wired,netdev=isolated"])
        try:
            vm.wait_boot()
            time.sleep(2)
            mon = vm.monitor()

            def check(result):
                state = vm.fresh("cat /sys/net", timeout=12)
                print(state[:205], flush=True)
                for part in ("address   10.0.2.15", "state     configured", "dhcp      "+result):
                    if part not in state:
                        raise SystemExit("FAIL missing "+part)

            check("configured")
            vm.type("desktop\n")
            time.sleep(4)
            vm.type("settings Network\n")
            time.sleep(4)
            mon.screen("dhcp-before")
            mon.send("set_link wired off", settle=0.5)
            mark = len(vm.serial())
            mon.click(410, 568)
            time.sleep(1)
            mon.screen("dhcp-working")
            if "settings: address requested" not in vm.serial()[mark:]:
                raise SystemExit("FAIL Settings did not request an address")
            time.sleep(7)
            mon.screen("dhcp-timeout")
            mon.send("sendkey alt-esc", settle=1)
            vm.wait_prompt()
            check("failed")
            mon.send("set_link wired on", settle=1)
            if "got 10.0.2.15" not in vm.fresh("dhcp", timeout=15):
                raise SystemExit("FAIL renewal after link restoration")
            check("configured")
            print("PASS Settings refresh, lease retained on timeout, successful retry")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
