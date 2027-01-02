"""Check independent iframe scrolling, geometry and hit testing in a silent guest."""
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
body{margin:0;font-size:18px;color:#18314c}
section{padding:14px;height:134px;border-radius:10px}
#scale{height:20px;margin-top:20px;border-radius:8px;
background:linear-gradient(to right,#3856af 15%,#b34063 85%)}
#one{background:#b4dafa}#two{background:#ffdfad}#three{background:#bbefde}
</style><body><section id=one>1 &nbsp; Introduction. Click to jump to the next section.</section>
<section id=two>2 &nbsp; Example. The parent page has stayed in place.<div id=scale></div></section>
<section id=three>3 &nbsp; Conclusion. Click here to confirm the last section.</section>
<script>
const one=document.getElementById('one'), two=document.getElementById('two');
const three=document.getElementById('three');
let target=0, count=0;
one.addEventListener('click',function(){
    target=two.getBoundingClientRect().top;
    scrollTo({top:7});
    scrollBy(0,11);
    if(scrollY!==18) return;
    document.scrollingElement.scrollTop+=9;
    scrollBy({top:-17});
    if(scrollY!==10 || one.getBoundingClientRect().top!==-10) return;
    scrollTo(0,0);
    if(scrollY!==0) return;
    two.scrollIntoView({block:'start'});
});
document.addEventListener('scroll',function(){
    count++;
    if(count===1 && target>0 && scrollY===target && pageYOffset===scrollY &&
       document.scrollingElement.scrollTop===target &&
       document.documentElement.scrollHeight>=3*target &&
       two.getBoundingClientRect().top===0)
        parent.postMessage('moved','*');
});
three.addEventListener('click',function(e){
    if(count>=3 && e.clientY<innerHeight && e.pageY===e.clientY+scrollY &&
       three.getBoundingClientRect().bottom<=innerHeight+1)
        parent.postMessage('hit','*');
});
</script>"""

HTML = """<!doctype html><title>Embedded reader</title>
<style>
body{background:#f0f4fa;color:#142c4c;margin:30px;font-size:18px}
h1{font-size:27px}header{background:#203c69;color:white;padding:16px}
iframe{display:block;width:620px;height:162px}
#result{margin-top:20px;padding:18px;background:#eee1ff}
#spacer{height:560px}footer{height:200px;background:#f4bcce}
</style><body>
<header>Browser tests &nbsp; / &nbsp; Scrolling</header>
<h1>Read inside a page</h1>
<div id=mount></div><div id=result>Waiting for an interaction inside the frame</div>
<div id=spacer></div><footer>End of the parent page</footer>
<script>
const f=document.createElement('iframe'),r=document.getElementById('result');
f.setAttribute('sandbox','allow-scripts');
f.srcdoc=CHILD_PAGE;
window.addEventListener('message',function(e){
    if(e.source!==f.contentWindow || f.contentDocument!==null) return;
    if(e.data==='moved'){
        r.textContent='Scroll position and viewport coordinates agree.';
        r.style.backgroundColor='#b9e1ff';
    }
    if(e.data==='hit'){
        r.textContent='The click reached the last section. The frame is still isolated.';
        r.style.backgroundColor='#8bdec6';
    }
});
document.getElementById('mount').appendChild(f);
</script>""".replace("CHILD_PAGE", json.dumps(CHILD).replace("</script>", "<\\/script>"))

TOP, MIDDLE, END = (180, 218, 250), (255, 223, 173), (187, 239, 222)
BAR, MOVED, HIT, FOOT = (32, 60, 105), (185, 225, 255), (139, 222, 198), (244, 188, 206)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "reader.img"))
        page = Path(folder, "reader.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/reader.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/reader.htm\n")

            def wait(label, *colors):
                w, h, pixels, shot, ok = mon.wait_screen("reader-"+label,
                    lambda w, h, p: all(count_in(p, w, PAGE, c)>14000 for c in colors), timeout=9)
                if not ok:
                    raise SystemExit("FAIL " + label + " " + shot)
                return w, h, pixels

            start = wait("start", BAR, TOP)
            bounds = box_of(*start, BAR)
            left, top, right, bottom = box_of(*start, TOP)
            x, y = left+75, top+68
            mon.click(x, y)
            second = wait("second", BAR, MIDDLE, MOVED)
            if any(count_in(second[2], second[0], PAGE, c) < 500
                   for c in ((56, 86, 175), (179, 64, 99))):
                raise SystemExit("FAIL child gradient lost after scrolling")
            if box_of(*second, BAR) != bounds:
                raise SystemExit("FAIL parent moved on scrollIntoView")
            mon.send("sendkey home", settle=0.3)
            wait("home", BAR, TOP)
            mon.send("mouse_move 0 0 1", settle=0.4)
            wheel = wait("wheel", BAR, TOP, MIDDLE)
            if box_of(*wheel, BAR) != bounds:
                raise SystemExit("FAIL wheel escaped to parent")
            mon.send("sendkey end", settle=0.3)
            wait("end", BAR, END)
            mon.click(x, y)
            wait("hit", BAR, END, HIT)
            mon.send("sendkey pgdn", settle=0.3)
            wait("parent", FOOT)
            print("PASS child geometry, scroll APIs, script jump, gradient, Home, wheel, End, click after scrolling and edge handoff")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
