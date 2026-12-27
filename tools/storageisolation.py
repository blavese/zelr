"""Storage isolation on disposable boot and USB media."""
from pathlib import Path
import tempfile
from blankcheck import digest
from harness import BUILD, Guest, build_once


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        system, stick = [Path(folder, n+".img") for n in ("boot", "usb")]
        for path in (system, stick):
            with path.open("wb") as f:
                f.truncate(32*1024*1024)
        before = [digest(system), digest(stick)]
        vm = Guest(str(system), reuse=True, keep=True, memory=384,
                   args="console live noselftest", machine="q35",
                   extra=["-nic", "none", "-audio", "none",
                          "-device", "qemu-xhci,id=usb",
                          "-drive", "if=none,id=d,file="+str(stick)+",format=raw",
                          "-device", "usb-storage,drive=d,bus=usb.0",
                          "-device", "usb-mouse,bus=usb.0"])
        try:
            vm.wait_boot()
            report = vm.fresh("cat /sys/hardware")
            for text in ("Live mode", "Memory only", "1 mice, 0 disks"):
                assert text in report, report
            assert "No compatible USB radio" in vm.fresh("bt scan")
            assert "no wireless card" in vm.fresh("wifi")
        finally:
            vm.stop()
        assert before == [digest(system), digest(stick)]
        print("PASS live mode, both disk hashes unchanged, mouse available, absent radios")


if __name__ == "__main__":
    main()
