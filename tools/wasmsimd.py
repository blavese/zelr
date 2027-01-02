"""Exercise SIMD in a silent guest, including unaligned widening loads.

No assembler is needed. One function stores each result in a separate
16-byte slot. The reference bytes came from executing the same module
in V8. Check every byte, including unused high lanes and signed zeros.
"""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from browsercheck import PAGE


def leb(n):
    if n < 128:
        return bytes([n])
    return bytes([128 | (n & 127)]) + leb(n >> 7)


def section(kind, data):
    return bytes([kind]) + leb(len(data)) + data


def simd(op):
    return b'\xfd' + leb(op)


def operations():
    yield from range(1, 7)
    yield 14
    yield from range(35, 65)
    holes = {154, 162, 165, 166, 175, 176, 178, 179, 180, 187,
             194, 197, 198, 207, 208, 210, 211, 212}
    for op in range(94, 224):
        if op not in holes:
            yield op
    yield from range(252, 256)
    yield from range(256, 276)


def module():
    addr = b'\x41\x00'
    a = bytes.fromhex('0080ff7f fe0380c0 1100fefd ff7f0000')
    b = bytes.fromhex('00808103 0f10070a 11017f05 ffff8002')
    doubles = struct.pack('<dd', -3.125, 4294967395.5)
    floats = struct.pack('<ffff', -7.75, 2.5, -0.5, 3.5)
    body = bytearray(b'\x00')
    body += addr + simd(12) + a + simd(11) + b'\x00\x01'
    reductions = {99, 100, 131, 132, 163, 164, 195, 196}
    unary = {94, 95, 96, 97, 98, 103, 104, 105, 106, 116, 117, 122,
             124, 125, 126, 127, 128, 129, 135, 136, 137, 138, 148,
             160, 161, 167, 168, 169, 170, 192, 193, 199, 200, 201,
             202, 252, 253, 254, 255}
    for j, op in enumerate(operations()):
        body += addr
        if op >= 256:
            # Keep the inputs within each operation's portable subset so
            # the result agrees even across hosts with different rounding.
            x, y, z = a, bytes(range(15, -1, -1)), bytes(16)
            if op in (257, 258, 261, 262, 269, 270):
                x = struct.pack('<ffff', 7.75, 2.5, 0.5, 3.5)
                y = struct.pack('<ffff', 4, -5, 2, 6)
                z = struct.pack('<ffff', -2, 7.5, 6, 0.25)
            elif op in (259, 260, 263, 264, 271, 272):
                x, y, z = struct.pack('<dd', 2.5, 6.125), doubles, struct.pack('<dd', -7, 3.25)
            elif 265 <= op <= 268:
                y = b
                z = bytes([255])*8 + bytes(8)
            elif op == 273:
                y = struct.pack('<8h', 32, 15000, -3, 9400, 9, 800, -2, 30000)
            elif op >= 274:
                z = struct.pack('<IIII', 7, 500, 0xfffffffe, 0x80000000)
            body += simd(12) + x
            if op not in (257, 258, 259, 260):
                body += simd(12) + y
            if 261 <= op <= 268 or op == 275:
                body += simd(12) + z
            body += simd(op)
        elif op <= 6:
            body += addr + simd(op) + b'\x00\x01'
        else:
            x = a
            if op in (94, 116, 117, 122, 148, 252, 253):
                x = doubles
            if op in (95, 103, 104, 105, 106):
                x = floats
            body += simd(12) + x
            if op >= 96 and op % 32 in (11, 12, 13):
                body += b'\x41\x23'
            elif op not in unary and op not in reductions:
                body += simd(12) + b
            body += simd(op)
            if op in reductions:
                body += simd(17)
        body += simd(11) + b'\x04' + leb(32 + 16*j)
    body.append(11)
    return (b'\x00asm\x01\x00\x00\x00' +
            section(1, b'\x01\x60\x00\x00') +
            section(3, b'\x01\x00') +
            section(5, b'\x01\x00\x01') +
            section(7, b'\x02\x01f\x00\x00\x01m\x02\x00') +
            section(10, b'\x01' + leb(len(body)) + body))


EXPECTED = (
    '000080ffffff7f00feff030080ffc0ff'  # 1
    '00008000ff007f00fe0003008000c000'  # 2
    '0080ffffff7f0000fe03000080c0ffff'  # 3
    '00800000ff7f0000fe03000080c00000'  # 4
    '0080ff7f00000000fe0380c0ffffffff'  # 5
    '0080ff7f00000000fe0380c000000000'  # 6
    '0000007f0000c0fe00800003000000ff'  # 14
    'ffff000000000000ff000000ff000000'  # 35
    '0000ffffffffffff00ffffff00ffffff'  # 36
    '00000000ffffffff00ffffff000000ff'  # 37
    '0000000000ff000000ff000000ffffff'  # 38
    '0000ffff000000000000000000ffff00'  # 39
    '0000ffffff00ffff0000ffff00000000'  # 40
    'ffff0000ffffffffffffffffff0000ff'  # 41
    'ffff000000ff0000ffff0000ffffffff'  # 42
    'ffffffff00000000ff000000ffffff00'  # 43
    'ffffffffff00ffffff00ffffff000000'  # 44
    'ffff0000000000000000000000000000'  # 45
    '0000ffffffffffffffffffffffffffff'  # 46
    '00000000ffffffffffffffff0000ffff'  # 47
    '00000000ffff0000ffff0000ffffffff'  # 48
    '0000ffff0000000000000000ffff0000'  # 49
    '0000ffff0000ffff0000ffff00000000'  # 50
    'ffff0000ffffffffffffffff0000ffff'  # 51
    'ffff0000ffff0000ffff0000ffffffff'  # 52
    'ffffffff0000000000000000ffff0000'  # 53
    'ffffffff0000ffff0000ffff00000000'  # 54
    '00000000000000000000000000000000'  # 55
    'ffffffffffffffffffffffffffffffff'  # 56
    '00000000ffffffffffffffffffffffff'  # 57
    '000000000000000000000000ffffffff'  # 58
    'ffffffff000000000000000000000000'  # 59
    'ffffffffffffffffffffffff00000000'  # 60
    '00000000ffffffffffffffffffffffff'  # 61
    '000000000000000000000000ffffffff'  # 62
    'ffffffff000000000000000000000000'  # 63
    'ffffffffffffffffffffffff00000000'  # 64
    '000048c00000804f0000000000000000'  # 94
    '0000000000001fc00000000000000440'  # 95
    '0080017f0203804011000203017f0000'  # 96
    '0080018102fd8040ef00020301810000'  # 97
    '00010807070201020200070708070000'  # 98
    '00000000000000000000000000000000'  # 99
    'd61c0000d61c0000d61c0000d61c0000'  # 100
    '807f7f8011807f00807f7f7f7f7fff7f'  # 101
    '00ffff001100ff0000ffffffffff00ff'  # 102
    '0000e0c0000040400000008000008040'  # 103
    '000000c100000040000080bf00004040'  # 104
    '0000e0c0000000400000008000004040'  # 105
    '000000c1000000400000008000008040'  # 106
    '0000f8f8f01800008800f0e8f8f80000'  # 107
    '00f0ff0fff00f0f80200ffffff0f0000'  # 108
    '00101f0f1f00101802001f1f1f0f0000'  # 109
    '000080820d1387ca22017d02fe7e8002'  # 110
    '0080807f0d1387ca22017d02fe7e8002'  # 111
    '00ffff82ff1387ca2201ffffffff8002'  # 112
    '00007e7ceff379b600ff7ff8008080fe'  # 113
    '00007e7ceff380b600ff80f8007f7ffe'  # 114
    '00007e7cef0079b600007ff800000000'  # 115
    '00000000000008c0000040060000f041'  # 116
    '00000000000010c0000030060000f041'  # 117
    '00808103fe0380c01100fefdffff8000'  # 118
    '008081030f03070a11007f05ff7f0000'  # 119
    '0080ff7f0f10070a11017f05ff7f0002'  # 120
    '0080ff7ffe1080c01101fefdffff8002'  # 121
    '00000000000008c0000030060000f041'  # 122
    '0080c041870a44651101bf81ffbf4001'  # 123
    '80ff7e00010040ff1100fbff7e000000'  # 124
    '80007e01010140011100fb017e010000'  # 125
    'ffffffff7ec4ffff0ffeffffff7f0000'  # 126
    'ffff00007ec400000ffe0000ff7f0000'  # 127
    '0080ff7ffe03803f11000202ff7f0000'  # 128
    '0080018002fc803fefff020201800000'  # 129
    'ff7f8103800007fb0000eaffffff0000'  # 130
    '00000000000000000000000000000000'  # 131
    '29000000290000002900000029000000'  # 132
    'ff7f00800080ff7fff7fff7fff7fff7f'  # 133
    'ffff00000000ff7fffffffffffffffff'  # 134
    '000080ffffff7f00feff030080ffc0ff'  # 135
    '11000000fefffdffffff7f0000000000'  # 136
    '00008000ff007f00fe0003008000c000'  # 137
    '11000000fe00fd00ff007f0000000000'  # 138
    '0000f8fff01f00048800f0eff8ff0000'  # 139
    '00f0ff0f7f0010f80200bfffff0f0000'  # 140
    '0010ff0f7f0010180200bf1fff0f0000'  # 141
    '000080830d1487ca22017d03fe7f8002'  # 142
    '0080ff7f0d1487ca22017d03fe7f8002'  # 143
    'ffff80830d1487ca2201ffffffff8002'  # 144
    '00007e7ceff379b600ff7ff8008080fd'  # 145
    '00007e7ceff379b600ff7ff8ff7f80fd'  # 146
    '00007e7c000079b600007ff800000000'  # 147
    '00000000000008c0000040060000f041'  # 148
    '00007f7ce21b8043211202f701800000'  # 149
    '00808103fe0380c01100fefdffff0000'  # 150
    '00808103fe03070a11007f05ff7f0000'  # 151
    '0080ff7f0f10070a11017f05ff7f8002'  # 152
    '0080ff7f0f1080c01101fefdffff8002'  # 153
    '0080c041070a44659100bf81ffbf4001'  # 155
    '000000407f007d01e2ff300080fc80fd'  # 156
    '2101000002fff1ff010081ff00000000'  # 157
    '000000407f807d01e20e300080038007'  # 158
    '21010000027ef10401fe817e00000000'  # 159
    '0080ff7f02fc7f3fefff0102ff7f0000'  # 160
    '0080008002fc7f3fefff01020180ffff'  # 161
    '01000000010000000100000001000000'  # 163
    '06000000060000000600000006000000'  # 164
    '0080ffffff7f0000fe03000080c0ffff'  # 167
    '11000000fefdffffff7f000000000000'  # 168
    '00800000ff7f0000fe03000080c00000'  # 169
    '11000000fefd0000ff7f000000000000'  # 170
    '0000fcfff01f00048800f0eff8ff0300'  # 171
    '00f0ff0f7f0010f802c0bfffff0f0000'  # 172
    '00f0ff0f7f00101802c0bf1fff0f0000'  # 173
    '000081830d1487ca22017d03fe7f8102'  # 174
    '00007e7ceff378b600ff7ef800807ffd'  # 177
    '00000040e21bb24f21124d3901807e7d'  # 181
    '00808103fe0380c01100fefdff7f0000'  # 182
    '008081030f10070a11017f05ff7f0000'  # 183
    '0080ff7f0f10070a11017f05ffff8002'  # 184
    '0080ff7ffe0380c01100fefdffff8002'  # 185
    '7f7cc041625fc3fd2309f5ff0180ffff'  # 186
    '000000407f7cc001e21b4000804383fd'  # 188
    '2112000002f7f4ff0180ffff00000000'  # 189
    '000000407f7cc001e21b400080438a07'  # 190
    '2112000002f773050180fe7f00000000'  # 191
    '0080008001fc7f3f1100fefdff7f0000'  # 192
    '0080008001fc7f3fefff01020080ffff'  # 193
    '01000000010000000100000001000000'  # 195
    '01000000010000000100000001000000'  # 196
    '0080ff7f00000000fe0380c0ffffffff'  # 199
    '1100fefdffffffffff7f000000000000'  # 200
    '0080ff7f00000000fe0380c000000000'  # 201
    '1100fefd00000000ff7f000000000000'  # 202
    '000000000000fcff000000008800f0ef'  # 203
    '7f0010f8ffffffffff0f000000000000'  # 204
    '7f00101800000000ff0f000000000000'  # 205
    '000081830d1487ca22017d03ff7f8102'  # 206
    '00007e7ceff378b600ff7ef800807ffd'  # 209
    '000000403f3eb6f821124d39ef7610ad'  # 213
    '00000000000000000000000000000000'  # 214
    'ffffffffffffffffffffffffffffffff'  # 215
    'ffffffffffffffffffffffffffffffff'  # 216
    '00000000000000000000000000000000'  # 217
    'ffffffffffffffffffffffffffffffff'  # 218
    '00000000000000000000000000000000'  # 219
    '000000403fbec001e21bb24fac3f83fd'  # 220
    '21124d3900f7f4ff01807e7d40010000'  # 221
    '000000403fbec001e21bb24fbb4f8a07'  # 222
    '21124d3911f8730501807e7d40010000'  # 223
    'fdffffffffffff7f0000000000000000'  # 252
    '00000000ffffffff0000000000000000'  # 253
    '00000000e0ffdf4100000001febfcfc1'  # 254
    '00000000e0ffdf410000c07f0010e841'  # 255
    '00007ffffdfe0011c08003fe7fff8000'  # 256
    '07000000020000000000000003000000'  # 257
    '07000000020000000000000003000000'  # 258
    '02000000060000000000000000000000'  # 259
    '02000000060000000000000000000000'  # 260
    '0000e8410000a0c00000e0400000aa41'  # 261
    '000004c20000a0410000a0400000a6c1'  # 262
    '0000000000a02dc000c0920900801842'  # 263
    '000000000000ea3f00c07809008018c2'  # 264
    '0080ff7ffe0380c011017f05ffff8002'  # 265
    '0080ff7ffe0380c011017f05ffff8002'  # 266
    '0080ff7ffe0380c011017f05ffff8002'  # 267
    '0080ff7ffe0380c011017f05ffff8002'  # 268
    '000080400000a0c00000003f00006040'  # 269
    '0000f84000002040000000400000c040'  # 270
    '00000000000009c00000000000801840'  # 271
    '0000000000000440000038060000f041'  # 272
    'e0ff983a0000c9ed0000f3fffeff0000'  # 273
    '00f9e705080080f97700eafffb000000'  # 274
    'eefeffff7cfbffff5f000000fb000080'  # 275
)
HTML = """<!doctype html><title>SIMD</title>
<body><h1>WebAssembly SIMD</h1>
<p id=result style="padding:20px;background:#efcdce;width:570px">Preparing</p>
<script>
var m=new WebAssembly.Module(new Uint8Array([CODE]));
var e=new WebAssembly.Instance(m).exports;
e.f();
var v=new Uint8Array(e.m.buffer,32,COUNT*16),ref='EXPECTED',digits='0123456789abcdef';
var out=document.getElementById('result'),i=0;
for(;i<v.length;i++){
  if(digits[v[i]>>4]!==ref[2*i] || digits[v[i]&15]!==ref[2*i+1])break;
}
if(i===v.length){
  out.style.backgroundColor='#a3edd8';
  out.textContent='COUNT instructions matched across '+i+' bytes';
} else out.textContent='Mismatch at byte '+i+' (opcode '+[OPS][i>>4]+')';
document.title=out.textContent;
</script>""".replace('CODE', ','.join(map(str, module()))).replace(
    'COUNT', str(len(list(operations())))).replace('EXPECTED', EXPECTED).replace(
    'OPS', ','.join(map(str, operations())))
SUCCESS = (163, 237, 216)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        disk = os.path.join(folder, "module.img")
        path = Path(folder, "module.htm")
        path.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768", str(path)+":home/module.htm"], check=True,
                       stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=1152, reuse=True, keep=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(5)

            vm.type("browser /home/module.htm\n")
            w, _, px, shot, ok = mon.wait_screen("wasm-simd",
                lambda w, h, px: count_in(px, w, PAGE, SUCCESS) > 8000, timeout=55)
            if not ok:
                raise SystemExit("FAIL missing module result " + shot)
            print("PASS 173 SIMD operations, 2768 result bytes")
            print([line for line in vm.serial().splitlines() if "instructions matched" in line][-1:])
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
