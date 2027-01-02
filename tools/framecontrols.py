"""Test local controls, focus and isolated child events in a silent guest."""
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
body{margin:0;padding:20px;background:#f3f6fb;font-size:18px;color:#173752}
h2{margin:0 0 16px;font-size:23px}div{margin:0 0 14px}
label{display:inline-block;background:#f7d695;padding:8px;width:245px;border-radius:7px}
#sound:checked + label{background:#86d8c1}
#night + label{background:#cfc5fa}#night:checked + label{background:#b2d3fa}
button{font-size:18px;color:#ffffff;background:#194781;border-radius:8px;width:180px;height:40px}
button:focus{background:#663fb7}
</style><body>
<h2>Reading preferences</h2>
<div><input type=checkbox id=sound><label for=sound>Play page sounds</label></div>
<div><input type=radio id=day name=mode checked> Day mode</div>
<div><input type=radio id=night name=mode><label for=night>Night mode</label></div>
<input type=button disabled value="Reset"><button type=button id=save>Apply changes</button>
<script>
const by=id=>document.getElementById(id), box=by('sound'), day=by('day'), night=by('night');
let events=[];
for(const type of ['input','change'])document.addEventListener(type,function(e){
    events.push(e.target.id+'-'+type);
});
by('save').onclick=function(){
    const ok=document.activeElement===this && !box.checked && !box.defaultChecked &&
        !day.checked && day.defaultChecked && night.checked && !night.defaultChecked &&
        events.join()==='sound-input,sound-change,sound-input,sound-change,night-input,night-change';
    parent.postMessage(ok?'saved':events.join(),'*');
};
</script>"""

HTML = """<!doctype html><title>Preferences</title>
<style>body{margin:24px;background:#fff;color:#142e48;font-size:18px}
h1{font-size:32px;margin:0 0 16px}iframe{display:block;width:620px;height:295px}
#result{padding:14px;background:#e0edf8;margin:16px 0}</style><body>
<h1>Embedded controls</h1><div id=mount></div><div id=result>Choose your preferences.</div>
<script>
const f=document.createElement('iframe'), r=document.getElementById('result');
f.setAttribute('sandbox','allow-scripts');
f.srcdoc=CHILD_PAGE;
window.addEventListener('message',function(e){
    if(e.source!==f.contentWindow || f.contentDocument!==null || e.origin!=='null')return;
    if(e.data==='saved'){
        r.textContent='Night mode selected. Page sounds off.';
        r.style.backgroundColor='#9de8b5';
    }else r.textContent=String(e.data);
});
document.getElementById('mount').appendChild(f);
const plain=document.createElement('iframe');
plain.setAttribute('sandbox','');
plain.style.height='54px';
plain.srcdoc='<style>body{margin:0;color:#183454;font-size:17px}'+
    'label{display:inline-block;padding:8px;width:310px;background:#f3c9b9}'+
    'input:checked + label{background:#ade2f1}</style><body>'+
    '<input id=box type=checkbox><label for=box>Show notes (scripts off)</label>';
document.body.appendChild(plain);
</script>""".replace("CHILD_PAGE", json.dumps(CHILD).replace("</script>", "<\\/script>"))

OFF, ON = (247, 214, 149), (134, 216, 193)
DAY, NIGHT = (207, 197, 250), (178, 211, 250)
SAVE, FOCUS, DONE = (25, 71, 129), (102, 63, 183), (157, 232, 181)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "prefs.img"))
        page = Path(folder, "prefs.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/prefs.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/prefs.htm\n")

            def wait(name, *colors):
                w, h, pixels, shot, ok = mon.wait_screen("prefs-"+name, lambda w, h, p:
                    all(count_in(p, w, PAGE, c) > 2400 for c in colors), timeout=15)
                if not ok:
                    raise SystemExit("FAIL "+shot+" "+vm.serial()[-250:])
                return w, h, pixels

            def click(view, color):
                left, top, right, bottom = box_of(*view, color)
                mon.click(left+46, (top+bottom)//2)

            first = wait("start", OFF, DAY, SAVE)
            click(first, OFF)
            wait("checked", ON, DAY)
            mon.send("sendkey spc", settle=0.3)
            second = wait("off", OFF, DAY)
            click(second, DAY)
            wait("night", OFF, NIGHT, SAVE)
            mon.send("sendkey tab", settle=0.3)
            wait("focus", OFF, NIGHT, FOCUS)
            mon.send("sendkey ret", settle=0.3)
            saved = wait("saved", DONE, NIGHT, (243, 201, 185))
            print("PASS frame labels, checkbox, radio, focus, disabled skip, Space, Tab, Enter and isolated events")
            click(saved, (243, 201, 185))
            wait("static", DONE, NIGHT, (173, 226, 241))
            print("PASS script-free label activation and scoped :checked styling")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
