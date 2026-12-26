"""Play a stereo PCM file over HTTP with the browser's own controls.

The two test frequencies, a mute and a change of gain are measured at
the emulated sound card. The page reports the corresponding DOM events.
"""
import io
import math
import os
import struct
import sys
import time
import wave

from browsercheck import INNER_X, INNER_Y, WIN_CH, WIN_CW
from harness import Guest, Checks, build_once
from msecheck import AUDIO, DISK, WAV, Handler, NOTES, serve, runs
from playcheck import read_stereo, pitch_of


def stereo():
    buf = io.BytesIO()
    with wave.open(buf, 'wb') as f:
        f.setparams((2, 2, 12000, 0, 'NONE', ''))
        period = b''.join(struct.pack('<hh', *(round(24000 * math.sin(2 * math.pi * i * hz / 12000))
                                              for hz in (400, 600))) for i in range(60))
        f.writeframes(period * 2100)
    return buf.getvalue()


PAGE = b"""<title>stereo</title><audio id=a controls><source src="/test.wav" type="audio/wav"></audio>
<script>
var a = document.getElementById('a');
function note(s) { fetch('/mse-note?' + s); }
a.addEventListener('canplay', function(){ note('ready'); });
a.addEventListener('playing', function(){ note('playing'); });
a.addEventListener('pause', function(){ note('pause'); });
a.addEventListener('seeked', function(){ if (a.paused && a.currentTime > 7) note('seek'); });
a.addEventListener('ratechange', function(){ note('speed' + Math.round(100*a.playbackRate)); });
a.addEventListener('volumechange', function(){ note(a.muted ? 'quiet' : 'gain' + Math.round(100*a.volume)); });
</script>"""


def heard(event, timeout=10):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        if event in NOTES:
            return True
        time.sleep(0.1)
    return False


def main():
    build_once()
    checks = Checks("the browser's sound controls")
    server = serve()[0]
    Handler.files['/audio'] = (PAGE, 'text/html')
    Handler.files['/test.wav'] = (stereo(), 'audio/wav')
    vm = Guest(DISK, memory=512, machine='q35', extra=AUDIO + ['-nic', 'user,model=e1000'])
    try:
        vm.wait_boot()
        vm.run("dhcp", timeout=25)
        vm.type("desktop\n")
        time.sleep(6)
        mon = vm.monitor()
        vm.type("browser http://10.0.2.2:%d/audio\n" % server.server_address[1])
        ready = heard('ready', 50)
        checks.add("an audio source in a child element loads", ready)
        if ready:
            y = INNER_Y + WIN_CH - 13
            mon.click(INNER_X + 32, y)
            checks.add("Play starts the file", heard('playing'))
            time.sleep(1.2)
            mon.send('sendkey ctrl-m', settle=0.4)
            checks.add("Ctrl+M mutes", heard('quiet'))
            for _ in range(5):
                mon.send('sendkey ctrl-down', settle=0.25)
            time.sleep(0.9)
            mon.click(INNER_X + 107, y)
            checks.add("unmuting keeps the new volume", heard('gain50'))
            time.sleep(1.2)
            mon.send('sendkey ctrl-k', settle=0.4)
            checks.add("Ctrl+K pauses", heard('pause'))
            mon.click(INNER_X + WIN_CW - 48, y)
            checks.add("clicking the timeline seeks while paused", heard('seek'))
            # The speed control follows six buttons in the single player.
            mon.click(INNER_X + 374, y)
            checks.add("the speed button selects 1.25x while paused", heard('speed125'))
            mon.send('sendkey ctrl-bracket_left', settle=0.4)
            checks.add("Ctrl+[ restores normal speed", heard('speed100'))
            time.sleep(0.5)
    finally:
        try:
            vm.monitor().send('quit', settle=0.5)
        except (ConnectionError, EOFError):
            pass  # QEMU may close the monitor before the next prompt.
        finally:
            vm.stop()
            server.shutdown()
            if os.path.exists(DISK):
                os.remove(DISK)
    print("events:", NOTES)
    rate, left, right = read_stereo(WAV)
    spans = runs(left, rate, floor=800, quiet=0.6) if rate else []
    checks.add("two stretches of sound separated by silence", len(spans) == 2)
    if len(spans) == 2:
        (a, b), (c, d) = spans
        low, high = pitch_of(left[a:b], rate), pitch_of(right[a:b], rate)
        ratio = max(map(abs, left[c:d])) / max(map(abs, left[a:b]))
        checks.add("stereo at the requested pitches (%d and %d Hz)" % (low, high),
                   abs(low - 400) < 12 and abs(high - 600) < 18)
        checks.add("half volume reaches the card (%.2f)" % ratio, 0.46 < ratio < 0.54)
    if '--keep' not in sys.argv:
        os.remove(WAV)
    return checks.report()


if __name__ == '__main__':
    sys.exit(main())
