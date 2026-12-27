"""Check both speaker buttons with the VM output redirected to a file."""
import os
import sys
import tempfile
import time

from harness import Guest, BUILD, build_once
from playcheck import read_stereo


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as temp:
        wav = os.path.join(temp, "speaker.wav")
        # Give the emulated USB sink 128 ms of stereo PCM for host scheduling jitter.
        card = (["-device", "qemu-xhci,id=usb", "-device", "usb-audio,bus=usb.0,audiodev=a0,buffer=24576"]
                if "--usb" in sys.argv else
                ["-device", "intel-hda", "-device", "hda-output,audiodev=a0"])
        vm = Guest(os.path.join(temp, "guest.img"), memory=512, args="console wlansim",
                   extra=["-nic", "none", "-audiodev", "wav,id=a0,path=" + wav.replace(os.sep, "/")] + card)
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            time.sleep(4)
            vm.type("settings\n")
            time.sleep(4)
            mon = vm.monitor()
            # The terminal occupies the first window slot.
            def click(x, y):
                mon.click(x + 48, y + 38)

            click(205, 454)
            time.sleep(1)
            def volume(name):
                width, _, pixels, _ = mon.screen("speaker-" + name)
                return b"".join(pixels[(width*y+503)*3:(width*y+844)*3]
                                for y in range(150, 177))

            original = volume("output")
            click(364, 298)
            time.sleep(1)
            click(502, 298)
            time.sleep(2.5)
            mon.send("sendkey m", settle=1)
            click(364, 298)
            time.sleep(1)
            assert volume("muted") != original
            click(354, 156)
            time.sleep(1)
            mon.send("sendkey left", settle=0.6)
            assert volume("lower") != original
            mon.send("sendkey right", settle=0.6)
            # A slow guest may still show the previous frame at 600 ms.
            deadline = time.monotonic() + 5
            while volume("restored") != original:
                assert time.monotonic() < deadline, "volume did not return"
                time.sleep(.2)
            click(205, 482)
            time.sleep(1)
            mon.screen("speaker-network")
            click(360, 182)
            time.sleep(1)
            assert "settings: wireless Not joined" in vm.serial(), "Wireless shortcut failed"
        finally:
            vm.stop()
        rate, left, right = read_stereo(wav)
        assert rate and left and right
        spans = []
        for channel in (left, right):
            active = [i for i, sample in enumerate(channel) if abs(sample) > 300]
            assert active, "silent channel"
            span = (active[-1] - active[0]) / rate
            print("Channel duration", span)
            assert .15 < span < .26, "unexpected tone length or mute failed"
            spans.append((active[0], active[-1]))
        assert spans[0][1] < spans[1][0], "channels reversed or overlapping"
        print("PASS left, right, mute and Network to Wireless")


if __name__ == "__main__":
    main()
