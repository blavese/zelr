"""Exercise RTL8852B station selection with synthetic files and no physical radio."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from harness import BUILD, ROOT, Guest, build_once
from rtl8852check import fixture


def package(*entries):
    header = bytearray(16 + len(entries)*16)
    header[:2] = bytes([255, len(entries)])
    payload = bytearray()
    for i, (cut, role, image) in enumerate(entries):
        struct.pack_into('<BB2xII', header, 16+i*16, cut, role,
                         len(header)+len(payload), len(image))
        payload.extend(image)
    return header + payload


def main():
    build_once()
    buf, _, starts = fixture()
    raw = buf[starts[0]:starts[1]]
    nic = (2, 1, raw)
    ce = (2, 5, raw)
    other = (2, 3, raw)
    broken = (2, 1, bytes(len(raw)))
    manufacturing = package(ce)
    manufacturing[18] = 1
    power = package(ce)
    power.extend(bytes(-len(power)%16))
    rows = b''.join(bytes([0,0,rate,0,0,ch,32]) for ch in range(11) for rate in range(3))
    power.extend(struct.pack('<II18xBBI',10,len(rows),5,7,33)+rows)
    cases = {
        'power': (power, '20 MHz power coverage 11/11'),
        'partial': (power[:-1], 'Invalid or unsupported power table'),
        'raw': (raw, 'cut 2 NIC image staged in RAM'),
        'mixed': (package(other, nic), 'cut 2 NIC image staged in RAM'),
        'ce': (package(ce), 'cut 2 NIC image staged in RAM'),
        'first': (package(ce, broken), 'cut 2 NIC image staged in RAM'),
        'last': (package(broken, ce), 'cut 2 NIC image staged in RAM'),
        'dupce': (package(ce, nic, ce), 'cut 2 ambiguous NIC images'),
        'none': (package((2, 0, raw)), 'cut 2 no matching NIC image'),
        'mp': (manufacturing, 'cut 2 no matching NIC image'),
        'wake': (package(other), 'cut 2 no matching NIC image'),
        'double': (package(nic, nic), 'cut 2 ambiguous NIC images'),
        'badcut': (package((3, 1, raw)), 'cut 3 unsupported NIC image'),
        'short': (package(nic)[:-1], 'cut 2 bad firmware table'),
    }
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        disk = Path(tmp)/'stick.img'
        args = [sys.executable, str(Path(ROOT)/'tools/mkfat.py'), str(disk), '8192']
        for name, (blob, _) in cases.items():
            path = Path(tmp)/(name+'.bin')
            path.write_bytes(blob)
            args.append(str(path)+':'+path.name.upper())
        subprocess.run(args, check=True)
        guest = Guest(str(Path(tmp)/'boot.img'), memory=256, args='console', extra=[
            '-nic', 'none', '-audio', 'none', '-device', 'qemu-xhci,id=xhci',
            '-drive', 'if=none,id=stick,format=raw,file='+disk.as_posix(),
            '-device', 'usb-storage,bus=xhci.0,drive=stick'])
        try:
            assert guest.wait_boot()
            assert 'No RTL8852BE' in guest.fresh('wifi rf-trim')
            for command in ('wifi board', 'wifi crystal'):
                assert 'No RTL8852BE on PCI' in guest.fresh(command)
            assert 'Expected RTL8852B ECO 2 DAT' in guest.fresh('bt inspect /usb/raw.bin')
            for attempt in range(2):
                output = guest.fresh('wifi listen start')
                assert 'starting' in output, output
                for _ in range(10):
                    output = guest.fresh('wifi listen status')
                    if 'no RTL8852BE' in output:
                        break
                assert 'no RTL8852BE' in output and '0 beacons' in output, output
                assert 'Offline.' in guest.fresh('wifi listen list')
                assert 'Offline.' in guest.fresh('wifi listen stop')
                print('PASS no-radio receiver cleanup', attempt+1)
            for name, (_, expected) in cases.items():
                output = guest.fresh('wifi inspect /usb/'+name+'.bin')
                assert expected in output, output
                assert output.count('NIC image staged') == int('staged in RAM' in expected or name in ('power','partial')), output
                print('PASS', name)
        finally:
            guest.stop()


if __name__ == '__main__':
    main()
