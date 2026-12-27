"""Test rtl8852inspect with synthetic data only. Pass the built executable."""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


def fixture():
    buf = bytearray(272)
    buf[:2] = b'MZ'
    struct.pack_into('<I', buf, 60, 64)
    struct.pack_into('<IHH', buf, 64, 0x4550, 0x8664, 1)
    buf[88:93] = b'.data'
    fields = [256, 260, 264, 268]
    starts = []
    for j in range(8):
        start = len(buf)
        starts.append(start)
        buf.extend(bytes(144 + 16 + 3072))
        struct.pack_into('<4I', buf, start, 0x88520102 + j//4, 1, 0, 0x901020)
        buf[start+25] = 3
        buf[start+26] = 0x50
        buf[start+30] = 1
        buf[start+80] = 64
        destinations = [0xb8970000, 0xb8e12400, 0xb8e11928 if j<4 else 0xb8e11920]
        for k, desc in enumerate([0x42000008, 0x41000008, 0x09000800]):
            struct.pack_into('<III', buf, start+32+16*k, destinations[k], desc, 2 if k==2 else 0)
        struct.pack_into('<I', buf, fields[j], len(buf)-start)
        if j in (1, 2):
            fields.extend([len(buf), len(buf)+4])
            buf.extend(bytes(16))
    struct.pack_into('<II', buf, 104, len(buf)-256, 256)
    return buf, fields, starts


def main(exe):
    buf, fields, starts = fixture()
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder)/'synthetic.bin'

        def run(data, valid=False):
            path.write_bytes(data)
            r = subprocess.run([exe, str(path)], capture_output=True)
            assert r.returncode == (0 if valid else 1), r
            assert r.stdout.count(b'offset ') == (8 if valid else 0), r

            return r.stdout

        assert b'wake-on-wireless' not in run(buf, True)
        marked = buf.copy()
        for at in (starts[3]+144, starts[4]+144, starts[5]+144+2064):
            marked[at:at+12] = b'WoWLAN_RAM.c'
        assert run(marked, True).count(b'wake-on-wireless') == 2
        for end in (63, 87, 127, 256, len(buf)-1):
            run(buf[:end])
        for offset in [0, 60, 64, 68, 88, 104, 108] + fields + starts + [
                starts[0]+i for i in (1, 4, 14, 25, 26, 32, 36, 48, 64, 72, 80)]:
            buf[offset] ^= 0xff
            run(buf)
            buf[offset] ^= 0xff
    print('PASS synthetic package, truncations, size tables, revisions and sections')


if __name__ == '__main__':
    main(sys.argv[1])
