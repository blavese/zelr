"""Offline device inventory and USB attachment lifetime checks."""
from pathlib import Path
import tempfile
import time
from harness import Guest, BUILD, build_once


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as temp:
        path = Path(temp)
        disk = path / "stick.img"
        with disk.open("wb") as f:
            f.truncate(16*1024*1024)
        vm = Guest(str(path/"boot.img"), memory=384, machine="q35", extra=[
            "-smp", "4", "-nic", "none", "-audiodev", "none,id=silent",
            "-device", "qemu-xhci,id=usb",
            "-drive", "if=none,id=drive,file="+str(disk)+",format=raw",
            "-device", "usb-storage,id=stick,drive=drive,bus=usb.0",
            "-device", "usb-mouse,id=mouse,bus=usb.0",
            "-device", "usb-audio,id=speaker,audiodev=silent,bus=usb.0"])
        try:
            vm.wait_boot()
            mon = vm.monitor()
            def check(*words):
                out = vm.fresh("cat /sys/hardware")
                for word in words:
                    assert word in out, (word, out)
                print("PASS", *words, flush=True)

            check("1 mice, 1 disks", "USB audio  48 kHz", "Graphics")
            mon.send("device_del mouse", settle=2)
            check("0 mice, 1 disks")
            assert "usbdisk" in vm.fresh("cat /sys/devices")
            mon.send("device_del speaker", settle=2)
            check("USB audio  Not detected", "1 disks")
            mon.send("device_del stick", settle=2)
            check("0 disks")
            assert "usbdisk" not in vm.fresh("cat /sys/devices")
            stats = vm.fresh("cat /sys/memory")
            assert "filled on demand" in stats and "copied on write" in stats, stats
            out = vm.fresh("exec /bin/maptest", timeout=60)
            assert "MAPTEST_PASS" in out, out
            print("PASS",out.count("  ok   "),"mapping checks",flush=True)
            vm.type("desktop\n")
            time.sleep(4)
            vm.type("settings devices\n")
            time.sleep(4)
            mon.screen("hardware-devices")
            mon.click(590,130)
            time.sleep(1)
            mon.screen("hardware-performance")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
