"""Exercise large table growth and reference expressions in a silent guest."""
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in


HTML = """<!doctype html><title>Growing tables</title>
<style>body{margin:38px;background:#f4f8fb;color:#243d5a}h1{font-size:26px}
div{padding:15px;margin:12px 0;background:#ffdccb}p{font-size:19px}</style>
<body><h1>WebAssembly tables</h1>
<p>Growing four tables to 16,384 slots each and checking reference identity.</p>
<div id=state>Expanding the tables</div>
<script>
const W=WebAssembly, tables=[];
// Even the largest explicit maximum requires a bounded import. Keep
// the distinction when a module creates a memory and exports it again.
const header=[0,97,115,109,1,0,0,0];
function moduleOf(body){return new W.Module(new Uint8Array(header.concat(body)))}
const needPages=moduleOf([2,11,1,1,109,1,120,2,1,0,128,128,4]);
const needSlots=moduleOf([2,14,1,1,109,1,120,1,111,1,0,255,255,255,255,15]);
const openPages=moduleOf([2,8,1,1,109,1,120,2,0,0]);
const source=moduleOf([5,3,1,0,0,7,5,1,1,120,2,0]);
const unbounded=new W.Instance(source).exports.x;
function link(mod,x,ok){
    try {new W.Instance(mod,{m:{x:x}})}
    catch(e){if(!ok && e instanceof W.LinkError)return;throw e}
    if(!ok)throw Error('Unbounded import matched a required maximum');
}
let reads=0;
link(needPages,new W.Memory({initial:0,get maximum(){reads++;return 65536}}),true);
link(needSlots,new W.Table({element:'externref',initial:0,get maximum(){reads++;return 4294967295}}),true);
if(reads!==2)throw Error('Repeated limit getter');
link(openPages,unbounded,true);
link(needPages,unbounded,false);
link(needSlots,new W.Table({element:'externref',initial:0}),false);
// Calling a borrowed method on the wrong receiver must not execute
// user conversion hooks. The wasm32 API also rejects BigInt indices.
let coerced=0;
const arg={valueOf(){coerced++;return 0}};
function refuses(fn){
    try{fn()}catch(e){if(e instanceof TypeError)return;throw e}
    throw Error('Expected a TypeError')
}
refuses(()=>W.Memory.prototype.grow.call({},arg));
refuses(()=>W.Table.prototype.get.call({},arg));
refuses(()=>W.Table.prototype.set.call({},arg,1));
const small=new W.Table({element:'externref',initial:1});
refuses(()=>small.grow(1n));
refuses(()=>small.get({valueOf(){return 0n}}));
refuses(()=>unbounded.grow(1n));
small.set(-0.75,'zero');
if(coerced || small.get(0.9)!=='zero' || small.length!==1 || unbounded.buffer.byteLength)
    throw Error('Incorrect index conversion');
const start=performance.now();
for(let i=0;i<4;i++) {
    const table=new W.Table({element:'externref',initial:1,maximum:16384});
    table.set(0,i);
    tables.push(table);
    if(table.grow(16383,tables)!==1) throw Error('Wrong old size');
}
const elapsed=performance.now()-start;
if(tables.every(function(t,i){
    let blocked=false;
    try {t.grow(1)} catch(e) {blocked=e instanceof RangeError}
    return blocked && t.length===16384 && t.get(0)===i && t.get(1)===tables &&
        t.get(8192)===tables && t.get(16383)===tables;
})) {
    const out=document.getElementById('state');
    out.textContent='Four tables expanded in '+elapsed+' ms. References and size limits checked.';
    out.style.backgroundColor='#cbefdb';
    document.title='Table growth took '+elapsed+' ms';
}
</script>
<p>Two instances of one module with different imported objects.</p>
<div id=refs>Checking reference tables</div>
<script>
// A four-slot externref table. An active segment initializes slots
// 0 and 1. f copies the passive segment to 2 and 3 and drops it.
try {
    const mod=new WebAssembly.Module(new Uint8Array([
        0,97,115,109,1,0,0,0,1,5,1,96,0,1,127,2,8,1,1,109,1,103,
        3,111,0,3,2,1,0,4,5,1,111,1,4,4,7,9,2,1,102,0,0,1,
        116,1,0,9,23,2,6,0,65,0,11,111,2,35,0,11,208,111,11,5,111,2,
        208,111,11,35,0,11,10,22,1,20,0,65,2,65,0,65,2,252,12,1,0,252,
        13,1,65,3,37,0,209,11
    ]));
    const token={}, first=new WebAssembly.Instance(mod,{m:{g:token}}).exports;
    const second=new WebAssembly.Instance(mod,{m:{g:null}}).exports;
    if(first.t.get(0)!==token || first.t.get(1)!==null || first.f()!==0)throw Error('active');
    let dropped=false;
    try {first.f()} catch(e) {dropped=e instanceof WebAssembly.RuntimeError}
    if(!dropped || second.f()!==1 || second.t.get(3)!==null ||
       first.t.get(2)!==null || first.t.get(3)!==token)throw Error('passive');
    const result=document.getElementById('refs');
    result.textContent='Objects kept their identity. Only the first instance dropped its segment on the first call.';
    result.style.backgroundColor='#bce0fa';
} catch(e) {
    document.getElementById('refs').textContent='Reference segment test failed. '+e.name;
}
</script>
<p>Move the same table entry to different positions at startup.</p>
<div id=shift>Resolving the imported base</div>
<script>
// The offset is (imported base + 1) * 2 - 1, computed at instantiation.
try {
    const code=new WebAssembly.Module(new Uint8Array([
        0,97,115,109,1,0,0,0,2,15,2,1,109,1,98,3,127,0,1,109,1,103,3,111,0,
        4,4,1,111,0,8,7,5,1,1,116,1,0,
        9,20,1,6,0,35,0,65,1,106,65,2,108,65,1,107,11,111,1,35,1,11
    ]));
    const marker={};
    function at(b) {return new WebAssembly.Instance(code,{m:{b:b,g:marker}}).exports.t}
    const a=at(0), b=at(3);
    let refused=false;
    try {at(4)} catch(e) {refused=e instanceof WebAssembly.RuntimeError}
    if(!refused || a.get(1)!==marker || b.get(7)!==marker || a.get(7)===marker ||
       b.get(1)===marker) throw Error('Incorrect table offset');
    const shift=document.getElementById('shift');
    shift.textContent='The marker landed in slots 1 and 7. Slot 9 was out of range and was rejected.';
    shift.style.backgroundColor='#ded7fa';
} catch(e) {
    document.getElementById('shift').textContent='Computed offset failed. '+e.name;
}
</script>"""

SUCCESS = (203, 239, 219)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "table.img"))
        page = Path(folder, "table.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/table.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/table.htm\n")

            w, h, pixels, shot, ok = mon.wait_screen("wasm-table", lambda w, h, p:
                count_in(p, w, PAGE, SUCCESS)>24000 and
                count_in(p, w, PAGE, (188, 224, 250))>20000 and
                count_in(p, w, PAGE, (222, 215, 250))>16000, timeout=24)
            print([line for line in vm.serial().splitlines() if "table.htm" in line][-1:])
            if not ok:
                raise SystemExit("FAIL WebAssembly table growth " + shot)
            print("PASS wasm32 index conversion and receiver checks before user callbacks")
            print("PASS memory and table imports distinguish missing and explicit maximum sizes")
            print("PASS WebAssembly large tables, references and size limits")
            print("PASS computed element offsets and out-of-range trap")
            print("PASS immutable reference imports, table.init and per-instance elem.drop")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
