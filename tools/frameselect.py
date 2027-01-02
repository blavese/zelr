"""Exercise selection menus in isolated frames with guest audio off."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from formcheck import UI_GAP, UI_ROW
from harness import BUILD, ROOT, Guest, build_once, count_in
from opencheck import box_of


CHILD = """<!doctype html><style>
body{margin:0;background:#eef4fa;padding:18px;font-size:17px;color:#172d48}
select{width:250px;height:38px;font-size:18px;border:1px solid #7991a9;border-radius:6px}
#sky{background:#ffe4a3}#hours{background:#cdb9fb}
#note{background:#e9d9cc;padding:12px;margin-top:14px;border-radius:6px}
div{margin:0 0 10px}label{display:inline-block;width:150px}
</style><body><div><label for=sky>Weather</label><select id=sky>
<option value=snow selected>Snow<option value=storm disabled>Storm
<optgroup label=Unavailable disabled><option value=fog>Fog</optgroup>
<option value=sun>Sun</select></div>
<div><label for=hours>Send forecast</label><select id=hours multiple>
<option selected>Morning<option>Evening<option>Night</select></div>
<div id=note>Choose a forecast and when to send it.</div>
<script>
let sky=document.getElementById('sky'),hours=document.getElementById('hours'),
    note=document.getElementById('note'),events='';
let clicks=0;
sky.addEventListener('click',e=>{
    clicks++;
    if(clicks===2){
        e.preventDefault();
        note.textContent='Opening this menu was canceled by the embedded page.';
        note.style.backgroundColor='#bee3f2';
    }
    if(clicks===3)parent.postMessage('replace','*');
});
document.addEventListener('input',e=>events+='i'+e.target.id);
document.addEventListener('change',e=>{
    events+='c'+e.target.id;
    if(e.target===sky && events==='iskycsky' && sky.value==='sun' &&
       sky.selectedIndex===3 && !sky.options[0].selected && sky.options[0].defaultSelected &&
       sky.selectedOptions[0]===sky.options[3]){
        note.textContent='Sun selected. Add a second delivery time.';
        note.style.backgroundColor='#a9d9fb';
    }
    if(e.target===hours && events==='iskycskyihourschours' && sky.value==='sun' &&
       hours.selectedOptions.length===2 && hours.selectedOptions.item(1).value==='Evening'){
        note.textContent='Sunny forecast every morning and evening.';
        note.style.backgroundColor='#a5e1c8';
        parent.postMessage('saved','*');
    }
});
</script>"""

HTML = """<!doctype html><title>Forecast settings</title>
<style>body{margin:24px;background:white;color:#102d44;font-size:18px}
iframe{display:block;width:610px;height:250px}h1{font-size:30px;margin:0 0 14px}
#result{padding:12px;background:#e0edf8;margin:16px 0}</style><body>
<h1>Forecast settings</h1><div id=mount></div><div id=result>Waiting for your choices.</div>
<script>
let f=document.createElement('iframe'), result=document.getElementById('result'), leaked=0;
for(const k of ['input','change','keydown','keyup']) document.addEventListener(k,()=>leaked++);
f.sandbox='allow-scripts';f.srcdoc=CHILD_PAGE;
window.onmessage=e=>{
    if(e.source===f.contentWindow && e.origin==='null' && e.data==='replace'){
        setTimeout(()=>{
            f.srcdoc='<style>body{background:#cfe8cd;margin:0;padding:18px;font-size:17px}</style>'+
                '<body>Another page replaced the forecast. The previous menu should be gone.';
        },1300);
        return;
    }
    if(e.source===f.contentWindow && e.origin==='null' && !f.contentDocument &&
       e.data==='saved' && !leaked){
        result.style.backgroundColor='#9fe0ea';
        result.textContent='Saved. The outer page received no keys or field events.';
    }
};
document.getElementById('mount').appendChild(f);
let p=document.createElement('iframe');p.sandbox='';p.style.height='135px';
p.srcdoc='<style>body{margin:0;padding:10px;background:#f7f4f1;font-size:17px}'+
    'select{margin-left:10px;width:180px;height:36px;font-size:17px;background:#f9dfed}</style><body>'+
    'Units without scripts <select><option>Celsius<option>Fahrenheit</select>';
document.body.appendChild(p);
</script>""".replace("CHILD_PAGE", json.dumps(CHILD).replace("</script>", "<\\/script>"))


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "menu.img"))
        page = Path(folder, "menu.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/menu.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/menu.htm\n")

            def wait(name, *colors):
                w, h, pixels, shot, ok = mon.wait_screen("menu-"+name, lambda w, h, p:
                    all(count_in(p, w, PAGE, c) > 2400 for c in colors), timeout=15)
                if not ok:
                    raise SystemExit("FAIL "+shot+" "+vm.serial()[-250:])
                return w, h, pixels

            def click(view, color):
                left, top, right, bottom = box_of(*view, color)
                mon.click(left+46, (top+bottom)//2)

            def keys(*names):
                for name in names:
                    mon.send("sendkey "+name, settle=0.28)

            sky, hours, units = (255, 228, 163), (205, 185, 251), (249, 223, 237)
            ready = wait("start", sky, hours, units)
            x, _, _, bottom = box_of(*ready, sky)
            click(ready, sky)
            time.sleep(0.45)
            mon.screen("menu-open")
            for index in (1, 2, 3):
                mon.click(x+44, bottom+UI_GAP+UI_ROW*index+UI_ROW//2)
            mon.move_to(15, 15)
            wait("selected", (169, 217, 251))
            print("PASS pointer ignores disabled option and disabled group, then fires input and change")
            keys("spc", "home", "esc", "tab", "spc", "down", "spc")
            wait("multiple", (159, 224, 234))
            keys("ret")
            saved = wait("saved", (165, 225, 200), (159, 224, 234))
            print("PASS Escape, multiple selection and event isolation")
            click(saved, units)
            mon.move_to(15, 15)
            keys("esc")
            before = wait("units", units)
            keys("spc", "end", "ret")
            after = wait("static", units)
            left, top, right, bottom = box_of(*before, units)

            def text(view):
                w, _, pixels = view
                return b"".join(pixels[(j*w+left+8)*3:(j*w+right-22)*3]
                                for j in range(top+6, bottom-6))

            assert text(before) != text(after), "script-free choice did not change"
            keys("spc", "home", "ret")
            assert text(before) == text(wait("restored", units)), "first option was not restored"
            print("PASS script-free selection and return to first value")

            # The second click is canceled. A menu would cover the second field.
            click(saved, sky)
            mon.move_to(15, 15)
            canceled = wait("canceled", (190, 227, 242), hours)
            click(canceled, sky)
            mon.move_to(15, 15)
            replaced = wait("replaced", (207, 232, 205))
            w, _, pixels = replaced
            x, y, r, b = box_of(*saved, hours)
            for row in range(y+4, b-4):
                assert pixels[(row*w+x+5)*3:(row*w+r-5)*3] == bytes((207, 232, 205))*(r-x-10), \
                    "a stale popup covered the replacement frame"
            print("PASS canceled activation and closing the popup after iframe navigation")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
