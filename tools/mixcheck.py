"""Drive Settings in a guest and measure the two outputs without host playback."""
import os
import sys
import tempfile
import time

from harness import Guest, BUILD, build_once, count_in
from playcheck import read_stereo
from soundcheck import loud_runs


def main():
    build_once()
    device = "ac97" if "--ac97" in sys.argv else "ens" if "--ens" in sys.argv else "hda"
    args = {"hda": ["-device", "intel-hda", "-device", "hda-output,audiodev=a0"],
            "ac97": ["-device", "AC97,audiodev=a0"],
            "ens": ["-device", "ES1370,audiodev=a0"]}[device]
    with tempfile.TemporaryDirectory(dir=BUILD) as temp:
        wav = os.path.join(temp, "mix.wav")
        vm = Guest(os.path.join(temp, "guest.img"), memory=512, args="console",
                   extra=["-nic", "none", "-audiodev", "wav,id=a0,path=" + wav.replace(os.sep, "/")] + args)
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            time.sleep(4)
            vm.type("settings\n")
            time.sleep(4)
            mon = vm.monitor()

            def click(x, y):
                mon.click(x, y)
                time.sleep(0.75)

            def left(name, expect):
                mon.move_to(411, 336)
                mon.send("mouse_button 1", settle=0.4)
                mon.send("mouse_button 0", settle=0.15)
                w, _, px, path = mon.screen("meter-" + device + "-" + name)
                bars = tuple(count_in(px, w, (635, y, 845, y+18), (29, 167, 122)) > 12
                             for y in (260, 281))
                if bars != expect:
                    raise SystemExit(f"FAIL {name} meters {bars} expected {expect} {path}")
                time.sleep(0.7)

            click(253, 492)     # Sound
            left("left", (1, 0))
            click(539, 535)     # swap
            left("swap", (0, 1))
            click(539, 505)     # mono
            left("mono", (1, 1))
            click(838, 445)     # right only
            left("right", (0, 1))
            mon.screen("mix-" + device)
            click(400, 597)     # centre
            left("centre", (1, 1))
            click(553, 597)     # reset stereo
            left("reset", (1, 0))
            click(636, 445)     # 25 per cent
            click(550, 336)     # right test
            mon.screen("balance-" + device)
        finally:
            vm.stop()

        rate, left_pcm, right_pcm = read_stereo(wav)
        if not rate or not left_pcm or not right_pcm:
            raise SystemExit("FAIL no stereo capture from " + device)
        runs = loud_runs([max(abs(l), abs(r)) for l, r in zip(left_pcm, right_pcm)], rate, floor=300)
        levels = [(max(map(abs, left_pcm[a:b])), max(map(abs, right_pcm[a:b]))) for a, b in runs]
        print(device, levels)
        expected = [(1, 0), (0, 1), (.5, .5), (0, .5), (.5, .5), (1, 0), (0, .5)]
        if len(levels) != len(expected):
            raise SystemExit("FAIL expected seven distinct speaker tests")
        peak = levels[0][0]
        for i, (pair, want) in enumerate(zip(levels, expected)):
            if any(abs(v - target*peak) > peak*.07 for v, target in zip(pair, want)):
                raise SystemExit("FAIL output routing on tone " + str(i+1))
        print("PASS stereo, swap, mono, hard right, centre, reset and partial attenuation")


if __name__ == "__main__":
    main()
