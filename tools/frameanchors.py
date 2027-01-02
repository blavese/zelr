"""Exercise fragment navigation and :target styles in isolated frames with guest audio off."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in
from opencheck import box_of


STYLE = """<!doctype html><style>
body{margin:0;background:#edf3fb;padding:14px;color:#24384d;font-size:17px}
a{display:block;padding:10px 16px;border-radius:6px;color:#17324a;margin:0 0 8px}
#jump{background:#ffe4a3}#static{background:#cdb9fb}
#cancel{background:#ffd1c0}#end{background:#ffeedb}
.space{height:215px}.answer{display:none}.answer:target{display:block;background:#a5e1c8}
#end:target{background:#a9d9fb}
</style><body>"""

CHILD = STYLE + """<a id=jump href="#item%20A+B"><span>Go to the answer</span></a>
<a id=cancel href="#item%20A+B">Cancel this jump</a><div class=space></div>
<a class=answer id="item A+B" href="#top">Answer found. Back to the top</a>
<div class=space></div>
<script>
document.getElementById('cancel').onclick=e=>{
    e.preventDefault();parent.postMessage('stayed','*');
};
addEventListener('hashchange',e=>{
    if(e.oldURL!==e.newURL && e.newURL===document.URL && location.hash==='#item%20A+B' &&
       document.querySelector(':target')===document.getElementById('item A+B'))
        parent.postMessage('found','*');
});
</script>"""

STATIC = STYLE + """<a id=static href="#notes">Open the notes without scripts</a>
<div class=space></div><a name=notes id=end href="#">Notes. Return to the start</a>
<div class=space></div>"""

HTML = """<!doctype html><title>Reading list</title>
<style>body{margin:18px 28px;color:#23384d;font-size:17px}
h1{font-size:26px;margin:0 0 10px}iframe{display:block;width:540px;height:138px;margin-bottom:8px}
#message{background:#e2ecf4;padding:8px 12px;margin-bottom:8px}
#jump{display:block;background:#e5beec;padding:10px 12px}
#more{display:none}#more:target{display:block;background:#bee3f2;padding:20px}</style>
<body><h1>Reading list</h1><div id=message>Two embedded documents</div>
<div id=frames></div><a id=jump href="#more">Show the last section of this page</a>
<div style="height:540px"></div><div id=more>Last section of the outer page.</div>
<div style="height:540px"></div>
<script>
let a=document.createElement('iframe'),b=document.createElement('iframe');
a.sandbox='allow-scripts';b.sandbox='';
a.srcdoc=SCRIPTED;b.srcdoc=STATIC_PAGE;
const note=document.getElementById('message');
window.onmessage=e=>{
    if(e.source!==a.contentWindow || location.hash)return;
    if(e.data==='stayed'){note.style.backgroundColor='#f9dfed';note.textContent='The jump was canceled.'}
    if(e.data==='found'){note.style.backgroundColor='#9fe0ea';note.textContent='Only the embedded document moved.'}
};
document.getElementById('frames').appendChild(a);
document.getElementById('frames').appendChild(b);
</script>""".replace("SCRIPTED", json.dumps(CHILD).replace("</script>", "<\\/script>")).replace(
    "STATIC_PAGE", json.dumps(STATIC))


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "anchor.img"))
        page = Path(folder, "anchor.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/anchor.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/anchor.htm\n")

            def wait(name, *colors):
                w, h, pixels, shot, ok = mon.wait_screen("anchor-"+name, lambda w, h, p:
                    all(count_in(p, w, PAGE, c) > 2400 for c in colors), timeout=15)
                if not ok:
                    raise SystemExit("FAIL "+shot+" "+vm.serial()[-250:])
                return w, h, pixels

            def click(view, color):
                left, top, right, bottom = box_of(*view, color)
                mon.click(left+46, (top+bottom)//2)

            gold, coral, purple = (255, 228, 163), (255, 209, 192), (205, 185, 251)
            green, blue, outer = (165, 225, 200), (169, 217, 251), (229, 190, 236)
            ready = wait("start", gold, coral, purple, outer)
            click(ready, coral)
            stayed = wait("canceled", gold, purple, (249, 223, 237))
            click(stayed, gold)
            first = wait("child", green, purple, (159, 224, 234))
            print("PASS canceled jump, encoded id, hashchange and child :target")
            click(first, purple)
            both = wait("both", green, blue, outer)
            click(both, blue)
            back = wait("returned", green, purple, outer)
            click(back, green)
            home = wait("home", gold, purple, outer)
            print("PASS script-free named anchor and independent returns to top")
            click(home, outer)
            wait("outer", (190, 227, 242))
            print("PASS outer :target reveals its box before scrolling")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
