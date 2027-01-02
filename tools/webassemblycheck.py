"""Run a binary module and check the rendered result and colour glyphs in Zelr."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from browsercheck import PAGE


HTML = """<!doctype html><meta charset="utf-8"><title>Browser checks</title>
<style>
body{background:#f6f8fc;color:#182846;margin:28px}
h1{font-size:30px;margin:0 0 14px}
p{font-size:23px;margin:10px 0}
#result{padding:15px;background:#efcdce;border-radius:12px;width:490px}
.icons{font-size:34px;line-height:48px}
</style>
<body><h1>WebAssembly</h1>
<p id="result">Waiting for the module</p>
<p class="icons">&#x1f600; &#x1f602; &#x1f609; &#x1f60d; &#x1f60e; &#x2764;&#xfe0f; &#x1f499; &#x2705;</p>
<p class="icons">&#x1f680; &#x1f30d; &#x1f525; &#x2728; &#x2615; &#x1f44d; &#x1f389; &#x1f4bb;</p>
<p class="icons">&#x1f914; &#x1f60c; &#x1f929; &#x1f431; &#x1f436; &#x1f43b; &#x1f43c; &#x1f308;</p>
<p class="icons">&#x1f338; &#x1f332; &#x1f355; &#x1f354; &#x1f3c6; &#x1f3ae; &#x1f4f1; &#x26bd;</p>
<p class="icons">&#x1f438; &#x1f430; &#x1f41d; &#x1f98b; &#x1f352; &#x1f369; &#x1f3a7; &#x1f48e;</p>
<p>&#x65e5;&#x672c;&#x8a9e; &middot; &#x3053;&#x3093;&#x306b;&#x3061;&#x306f; &middot; &#x30d6;&#x30e9;&#x30a6;&#x30b6;</p>
<p>&#xc548;&#xb155;&#xd558;&#xc138;&#xc694; &middot; &#xd55c;&#xad6d;&#xc5b4; &middot; &#xd55c;&#xae00;</p>
<p>Ti&#x1ebf;ng Vi&#x1ec7;t &middot; &#x110;&#x1b0;&#x1edd;ng ph&#x1ed1; H&#xe0; N&#x1ed9;i</p>
<script>
// (func (export "f") (param i64 i64) (result i64) local.get 0 local.get 1 i64.add)
var code=new Uint8Array([0,97,115,109,1,0,0,0,1,7,1,96,2,126,126,1,126,
    3,2,1,0,7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,124,11]);
WebAssembly.instantiate(code).then(function(pair){
  var result=pair.instance.exports.f(9007199254740992n,1n);
  var label=document.getElementById("result");
  label.textContent="64-bit result = "+result;
  if(result===9007199254740993n) label.style.backgroundColor="#a3edd8";
});
</script>"""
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
        vm = Guest(disk, memory=512, reuse=True, keep=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(5)

            vm.type("browser /home/module.htm\n")
            # A screen grab may catch the first paint partway down the
            # window. Wait for the module and the last row of icons before
            # counting individual colors on the same frame.
            colors = [("smile", (255, 223, 73)), ("heart", (250, 48, 74)),
                      ("blue heart", (39, 135, 255)), ("check", (25, 180, 92)),
                      ("frog", (116, 217, 79)), ("doughnut", (255, 117, 168)),
                      ("flower", (255, 158, 201)), ("cat", (246, 160, 61))]

            def painted(w, h, px):
                return (count_in(px, w, PAGE, SUCCESS) > 8000 and
                        count_in(px, w, PAGE, (255, 117, 168)) >= 25)

            w, _, px, shot, ok = mon.wait_screen("webassembly", painted, timeout=20)
            if not ok and count_in(px, w, PAGE, SUCCESS) <= 8000:
                raise SystemExit("FAIL missing module result " + shot)
            print("PASS WebAssembly promise, 64-bit addition and DOM update")
            for name, colour in colors:
                pixels = count_in(px, w, PAGE, colour)
                if pixels < 25:
                    raise SystemExit(f"FAIL {name} {pixels} pixels in {shot}")
                print("PASS", name, pixels)
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
