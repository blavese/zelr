"""Exercise generated content and nested srcdoc examples in isolated frames with guest audio off."""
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
body{margin:0;padding:16px;background:#eef4fa;color:#12334b;font-size:17px}
#badge:before{display:block;width:216px;height:26px;border-radius:8px;
    content:attr(data-label);padding:10px 16px;background:#ffe4a3;font-weight:bold}
#badge.done:before{background:#a5e1c8}
iframe{display:block;width:482px;height:88px;border:none;margin-top:12px}
</style><body>
<div id=badge data-label="Show the next example"></div>
<iframe id=sample></iframe>
<script>
let b=document.getElementById('badge'), sample=document.getElementById('sample'), leaks=0;
function example(title,color){
    return '<style>body{margin:0;background:'+color+';padding:15px;color:#183052;font-size:17px}'+
      'h2{font-size:20px;margin:0}h2:after{content:" example"}</style><body>'+
      '<h2>'+title+'</h2>Rendered inside a second frame.'+
      '<scr'+'ipt>document.body.style.backgroundColor="#fe1234";</scr'+'ipt>';
}
sample.srcdoc=example('First','#cdb9fb');
sample.onclick=()=>leaks++;
b.onclick=e=>{
    if(e.target!==b || b.children.length || b.textContent || leaks ||
       sample.srcdoc.indexOf('First')<0)return;
    b.setAttribute('data-label','Example updated');
    b.className='done';
    sample.srcdoc=example('Second','#a9d9fb');
    parent.postMessage('updated','*');
};
</script>"""

HTML = """<!doctype html><title>Embedded examples</title>
<style>body{margin:26px;background:white;color:#102d44;font-size:18px}
iframe{display:block;width:610px;height:182px}h1{font-size:30px;margin:0 0 14px}
#result{padding:12px;background:#e0edf8;margin:16px 0}</style><body>
<h1>Embedded examples</h1><div id=mount></div>
<div id=result>Click the gold label to change the example.</div>
<script>
let f=document.createElement('iframe'),result=document.getElementById('result');
f.sandbox='allow-scripts';f.srcdoc=CHILD_PAGE;
window.onmessage=e=>{
    if(e.source===f.contentWindow && e.origin==='null' && e.data==='updated' && !f.contentDocument){
        result.style.backgroundColor='#9fe0ea';
        result.textContent='The embedded page handled the click and replaced the example.';
    }
};
document.getElementById('mount').appendChild(f);
let p=document.createElement('iframe');p.sandbox='';p.style.height='100px';
p.srcdoc='<style>body{margin:0;background:#f4f5f7;padding:15px;color:#28354b;font-size:17px}'+
    'div:after{display:block;padding:10px;background:#f9dfed;content:"No scripts are needed for this caption."}'+
    '</style><body><div>Generated text</div>';
document.body.appendChild(p);
</script>""".replace("CHILD_PAGE", json.dumps(CHILD).replace("</script>", "<\\/script>"))


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "badge.img"))
        page = Path(folder, "badge.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/badge.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/badge.htm\n")

            def wait(name, *colors):
                w, h, pixels, shot, ok = mon.wait_screen("badge-"+name, lambda w, h, p:
                    all(count_in(p, w, PAGE, c) > 2400 for c in colors), timeout=15)
                if not ok:
                    raise SystemExit("FAIL "+shot+" "+vm.serial()[-250:])
                return w, h, pixels

            def click(view, color):
                left, top, right, bottom = box_of(*view, color)
                mon.click(left+46, (top+bottom)//2)

            gold, violet, pink = (255, 228, 163), (205, 185, 251), (249, 223, 237)
            start = wait("start", gold, violet, pink)
            print("PASS generated boxes in both frames and an inert nested example")
            click(start, violet)
            time.sleep(0.35)
            click(start, gold)
            mon.move_to(15, 15)
            w, _, pixels = wait("updated", (165, 225, 200), (169, 217, 251), (159, 224, 234), pink)
            for color in (gold, violet, (254, 18, 52)):
                assert count_in(pixels, w, PAGE, color) < 25, "stale content or script escaped"
            print("PASS clicks target the host, pseudo-elements stay out of the DOM and srcdoc repaints")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
