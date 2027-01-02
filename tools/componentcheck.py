"""Verify an embedded application and scrolling headers in a silent guest."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in
from opencheck import box_of


CHILD = """<!doctype html><style>
body{margin:0;padding:18px;background:#dfecfa;color:#124569}
section{padding:12px;background:#a6e8dc;font-size:21px;height:34px}
</style><body><div id="answer">Loading module</div>
<script>
const data=new Uint8Array([0,97,115,109,1,0,0,0,1,7,1,96,2,127,127,1,127,3,2,1,0,
    7,5,1,1,102,0,0,10,9,1,7,0,32,0,32,1,106,11]);
WebAssembly.instantiate(data).then(function(result){
    const sum=result.instance.exports.f(17,25);
    const out=document.getElementById('answer');
    out.innerHTML='<section><b>WebAssembly</b></section>';
    out.firstChild.insertAdjacentHTML('beforeend',' calculated 17 + 25 = '+sum);
    if (out.querySelector('b').outerHTML!=='<b>WebAssembly</b>' || sum!==42) return;
    const panel=out.firstChild;
    let deliveries=0;
    const observer=new ResizeObserver(function(entries,source){
        const entry=entries[0], box=panel.getBoundingClientRect();
        if (entries.length!==1 || source!==observer || entry.target!==panel ||
            box.width<300 || box.width>innerWidth || innerHeight<90 ||
            entry.contentRect.width+24!==panel.clientWidth ||
            entry.contentRect.height+24!==box.height || box.height!==panel.offsetHeight) return;
        deliveries++;
        if (deliveries===1 && entry.contentRect.height===34) panel.style.height='42px';
        else if (deliveries===2 && entry.contentRect.height===42) {
            observer.disconnect();
            parent.postMessage('ready','*');
        }
    });
    observer.observe(panel);
});
</script>"""

HTML = """<!doctype html><title>Embedded application</title>
<style>
:root{--sky:light-dark(#206979,#182b47);--ink:light-dark(#fcffff,#efd294)}
body{margin:0;font-size:18px;background:#f8fafc;color:#18314c}
nav{position:sticky;top:0;z-index:4;padding:16px 28px;background:var(--sky);color:var(--ink)}
h1{font-size:28px}main{margin:22px 28px}
.dark{color-scheme:only dark;background:var(--sky);color:var(--ink);padding:14px}
#state{background:#fed7b1;padding:12px;margin:16px 0}
article{height:870px;line-height:1.8;margin-top:22px}
</style><body>
<nav>Browser tests &nbsp; / &nbsp; Embedded application</nav>
<main>
<h1>A page inside a component</h1>
<div id="host"></div>
<div id="state">Waiting for a message from the embedded page</div>
<div class="dark">The same two color variables in a dark section</div>
<article id="body"></article></main>
<script>
const host=document.getElementById('host'), root=host.attachShadow({mode:'open'});
const child=document.createElement('iframe');
child.setAttribute('sandbox','allow-scripts');
child.style.cssText='display:block;width:580px;height:112px';
child.srcdoc=CHILD_PAGE;
addEventListener('message',function(e){
    if(e.source!==child.contentWindow || e.data!=='ready' || child.contentDocument!==null) return;
    const out=document.getElementById('state');
    out.textContent='Two size changes reported. The embedded document remains private.';
    out.style.backgroundColor='#caefd4';
});
root.appendChild(child);
document.getElementById('body').textContent=('Long text scrolls behind the navigation bar. ').repeat(55);
</script>""".replace("CHILD_PAGE", json.dumps(CHILD).replace("</script>", "<\\/script>"))

BAR, DARK, READY, CHILD_RESULT = (32, 105, 121), (24, 43, 71), (202, 239, 212), (166, 232, 220)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "frames.img"))
        page = Path(folder, "frames.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/frames.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/frames.htm\n")

            def visible(w, h, pixels):
                return all(count_in(pixels, w, PAGE, c) > 12000 for c in (BAR, DARK, READY, CHILD_RESULT))

            w, h, pixels, shot, ok = mon.wait_screen("component-ready", visible, timeout=16)
            print([line for line in vm.serial().splitlines() if "frames.htm" in line][-1:])
            print("Bar, dark panel, message, child", [count_in(pixels, w, PAGE, c)
                                                     for c in (BAR, DARK, READY, CHILD_RESULT)])
            if not ok:
                raise SystemExit("FAIL embedded application " + shot)
            bounds = box_of(w, h, pixels, BAR)
            mon.send("sendkey pgdn", settle=0.3)
            w, h, pixels, shot, ok = mon.wait_screen("component-scroll", lambda w, h, p:
                count_in(p, w, PAGE, CHILD_RESULT) == 0 and count_in(p, w, PAGE, BAR) > 12000)
            if not ok or box_of(w, h, pixels, BAR) != bounds:
                raise SystemExit("FAIL pinned header " + shot)
            print("PASS shadow frame, isolated Wasm, markup edits, two measured sizes, colors and scrolling")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
