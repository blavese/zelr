"""Compile a WebAssembly module with many UTF-8 export names in a silent guest."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in


HTML = """<!doctype html><title>Module names</title>
<style>body{margin:38px;background:#f4f8fb;color:#243d5a}h1{font-size:26px}
div{padding:15px;margin:12px 0;background:#ffdccb}p{font-size:19px}</style>
<body><h1>WebAssembly exports</h1>
<p>One module with 384 distinct export names, each containing accented letters and emoji.</p>
<div id=state>Building the module</div>
<script>
function leb(n) {
    let bytes=[];
    do { let low=n&127; n>>>=7; bytes.push(low+(n?128:0)); } while(n);
    return bytes;
}
const W=WebAssembly, encoder=new TextEncoder(), names=[];
const prefix='shared.'.repeat(24)+'caf\\u00e9.\\ud83d\\ude03.';
const parts=[];
let size=0;
for (let i=0;i<384;i++) {
    const name=prefix+i, bytes=encoder.encode(name);
    names.push(name);
    const entry=new Uint8Array([...leb(bytes.length), ...bytes, 0, 0]);
    size+=entry.length;
    parts.push(entry);
}
const count=leb(names.length);
const head=[0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,3,2,1,0,7,...leb(size+count.length),...count];
const tail=[10,6,1,4,0,65,42,11];
const bytes=new Uint8Array(head.length+size+tail.length);
bytes.set(head);
let at=head.length;
for(const p of parts){bytes.set(p,at);at+=p.length}
bytes.set(tail,at);
const start=performance.now(), m=new W.Module(bytes), elapsed=performance.now()-start;
const exports=W.Module.exports(m), instance=new W.Instance(m);
if(exports.length===names.length && exports.every(function(e,i){
    return e.name===names[i] && e.kind==='function' && instance.exports[e.name]()===42;
})) {
    const out=document.getElementById('state');
    out.textContent='All 384 names and functions matched. Compilation took '+elapsed+' ms.';
    out.style.backgroundColor='#cbefdb';
    document.title='384 exports verified in '+elapsed+' ms';
}
</script>"""

SUCCESS = (203, 239, 219)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "names.img"))
        page = Path(folder, "names.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/names.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/names.htm\n")

            w, h, pixels, shot, ok = mon.wait_screen("wasm-names", lambda w, h, p:
                count_in(p, w, PAGE, SUCCESS)>24000, timeout=24)
            print([line for line in vm.serial().splitlines() if "names.htm" in line][-1:])
            if not ok:
                raise SystemExit("FAIL WebAssembly export names " + shot)
            print("PASS 384 named WebAssembly exports and function calls")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
