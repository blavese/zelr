"""Exercise large WebAssembly table growth in a silent guest."""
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
const W=WebAssembly, tables=[], start=performance.now();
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
                count_in(p, w, PAGE, SUCCESS)>24000, timeout=24)
            print([line for line in vm.serial().splitlines() if "table.htm" in line][-1:])
            if not ok:
                raise SystemExit("FAIL WebAssembly table growth " + shot)
            print("PASS WebAssembly large tables, references and size limits")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
