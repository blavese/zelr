"""Optional silent SBC interop test using an existing local ffmpeg executable."""
import array
import cmath
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def magnitude(samples, period):
    return abs(sum(x*cmath.exp(2j*math.pi*i/period)
                   for i, x in enumerate(samples))) / len(samples)


def check(generator, decoder, frame, pool, mode):
    subprocess.run([generator, str(pool), str(mode), frame], check=True)
    assert frame.read_bytes()[1] >> 6 == (2 if mode & 2 else 3)
    pcm = subprocess.check_output([
        decoder, '-nostdin', '-loglevel', 'error', '-xerror', '-f', 'sbc',
        '-i', frame, '-f', 's16le', 'pipe:1'])
    samples = array.array('h', pcm)
    if sys.byteorder == 'big':
        samples.byteswap()
    assert len(samples) == 160*128, (pool, mode, len(samples))
    for channel, period in enumerate((96, 64)):
        signal = samples[256+channel::2]
        wanted = magnitude(signal, period)
        leakage = magnitude(signal, 160-period)
        assert wanted > max(1500, 10*leakage), (pool, mode, channel, wanted, leakage)


def main():
    root = Path(__file__).resolve().parents[1]
    decoder = sys.argv[1] if len(sys.argv) > 1 else 'ffmpeg'
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        generator = Path(tmp)/('vector.exe' if os.name == 'nt' else 'vector')
        subprocess.run(['zig', 'cc', '-O2', '-Iinclude', 'tools/sbcvector.c',
                        'kernel/sbc.c', '-o', generator], cwd=root, check=True)
        for pool in range(12, 33):
            for mode in range(4):
                check(generator, decoder, Path(tmp)/'sample.sbc', pool, mode)
    print('PASS 84 stereo SBC configurations, 160 frames each')


if __name__ == '__main__':
    main()
