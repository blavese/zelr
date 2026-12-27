"""Measure module construction and linking in a silent, offline guest.

Build the byte stream in the page before starting the timer. Repeating short
records keeps the fixture small without depending on a WebAssembly compiler.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from browsercheck import PAGE


HTML = """<!doctype html><meta charset="utf-8"><title>Startup</title>
<body><h1>WebAssembly startup</h1>
<p id=result style="padding:20px;background:#efcdce;width:570px">Preparing</p>
<script>
// Six thousand functions, each returning i32. The last body fills
// most of the code section. Every table entry names this last body.
var b=new Uint8Array(800000),p=0;
function push(a){b.set(a,p);p+=a.length}
function u(x){while(x>=128){b[p++]=128|(x&127);x>>>=7} b[p++]=x}
function repeat(a,n){
  var start=p;
  push(a);
  for(var i=1;i<n;i+=i){
    var k=Math.min(i,n-i)*a.length;
    b.copyWithin(p,start,start+k);p+=k;
  }
}
push([0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3]);u(6002);u(6000);p+=6000;
push([4,5,1,112,0]);u(6000);
push([5,4,1,0]);u(262);
push([7,14,3,1,102,0]);u(5999);push([1,116,1,0,1,109,2,0]);
push([9]);u(12007);push([1,0,65,0,11]);u(6000);repeat([239,46],6000);
push([10]);u(330004);u(6000);repeat([4,0,65,1,11],5999);
u(300004);push([0]);b.fill(1,p,p+300000);p+=300000;push([65,42,11]);
// Overlap the segments so that record order affects the result.
push([11]);u(406002);u(1000);
push([0,65,0,11,144,3]);p+=400;
var start=p-406;
for(var i=1;i<1000;i+=i){
  var n=Math.min(i,1000-i)*406;
  b.copyWithin(p,start,start+n);p+=n;
}
b[p-1]=91;
var code=b.subarray(0,p),t=performance.now(),m=new WebAssembly.Module(code);
var mid=performance.now(),e=new WebAssembly.Instance(m).exports,done=performance.now();
var out=document.getElementById('result');
if(e.t.get(5999)===e.f && e.f()===42 && new Uint8Array(e.m.buffer)[399]===91){
  out.style.backgroundColor='#a3edd8';
  document.title='WASM ms '+(mid-t)+' + '+(done-mid)+' = '+(done-t);
  out.textContent=document.title+' / '+code.length+' bytes';
}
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
        vm = Guest(disk, memory=1152, reuse=True, keep=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(5)

            vm.type("browser /home/module.htm\n")
            w, _, px, shot, ok = mon.wait_screen("wasm-startup",
                lambda w, h, px: count_in(px, w, PAGE, SUCCESS) > 8000, timeout=55)
            if not ok:
                raise SystemExit("FAIL missing module result " + shot)
            print("PASS 6000 functions, 6000 table entries and 1000 data segments")
            print([line for line in vm.serial().splitlines() if "WASM ms" in line][-1:])
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
