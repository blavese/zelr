"""Exercise real keystrokes in isolated iframe editors with guest audio off."""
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
body{margin:0;background:#eef4fa;padding:18px;font-size:17px;color:#172d48}
input{width:250px;height:38px;font-size:18px;border:1px solid #7991a9;border-radius:6px}
#q{background:#fff1bf}#pin{background:#e6d8fa}#copy{background:#def1ff}
#note{background:#e9d9cc;padding:12px;margin-top:14px;border-radius:6px}
div{margin:0 0 10px}label{display:inline-block;width:150px}
</style><body><div><label for=q>Find a book</label><input id=q type=search value=sun maxlength=5></div>
<div><label for=pin>Library PIN</label><input id=pin type=password placeholder="Type a test PIN"></div>
<div><label for=copy>Reading list</label><input id=copy placeholder="Paste the title"></div>
<div id=note>Edit the title before adding it to the reading list.</div>
<script>
let by=id=>document.getElementById(id),q=by('q'),pin=by('pin'),copy=by('copy'),note=by('note');
let stopped=0,changes=[],inputs=0;
document.addEventListener('keydown',e=>{
    if(e.target===q && e.key==='x' && e.code==='KeyX'){stopped++;e.preventDefault()}
});
document.addEventListener('beforeinput',e=>{
    if(e.target===q && e.data==='q'){stopped++;e.preventDefault()}
});
document.addEventListener('change',e=>{
    changes.push(e.target.id);
    if(e.target===copy && copy.value==='stars' && changes.join()==='q,pin,copy')
        parent.postMessage('saved','*');
});
document.addEventListener('input',e=>{
    if(e.target===q){
        inputs++;
        if(q.value==='star' && stopped===2 && inputs===4 && e.data==='r' &&
           q.selectionStart===4 && q.selectionEnd===4 && q.defaultValue==='sun'){
            note.textContent='Title found. Two unwanted keys were filtered.';
            note.style.backgroundColor='#a9d9fb';
        }
    }
    if(e.target===pin && pin.value==='852' && q.value==='stars' && changes.join()==='q'){
        note.textContent='Test PIN entered. The title is on the clipboard.';
        note.style.backgroundColor='#f8d49e';
    }
    if(e.target===copy && copy.value==='stars' && e.inputType==='insertFromPaste' &&
       pin.value==='852' && changes.join()==='q,pin' && inputs===7){
        note.textContent='Pasted stars. The masked PIN stayed out of the clipboard.';
        note.style.backgroundColor='#a5e1c8';
    }
});
</script>"""

HTML = """<!doctype html><title>Reading list</title>
<style>body{margin:24px;background:white;color:#102d44;font-size:18px}
iframe{display:block;width:610px;height:260px}h1{font-size:30px;margin:0 0 14px}
#result{padding:12px;background:#e0edf8;margin:16px 0}</style><body>
<h1>Library search</h1><div id=mount></div><div id=result>Reading list not yet saved.</div>
<script>
let f=document.createElement('iframe'), result=document.getElementById('result'), leaked=0;
for(const k of ['keydown','keyup','beforeinput','input','change'])
    document.addEventListener(k,()=>leaked++);
f.sandbox='allow-scripts';f.srcdoc=CHILD_PAGE;
window.onmessage=e=>{
    if(e.source===f.contentWindow && e.origin==='null' && !f.contentDocument &&
       e.data==='saved' && !leaked){
        result.style.backgroundColor='#9fe0ea';
        result.textContent='Saved. The outer page received no keys or field events.';
    }
};
document.getElementById('mount').appendChild(f);
let p=document.createElement('iframe');p.sandbox='';p.style.height='85px';
p.srcdoc='<style>body{margin:0;padding:10px;background:#f7f4f1;font-size:17px}'+
    'input{margin-left:10px;width:170px;height:36px;font-size:17px;background:#f9dfed}</style><body>'+
    'Notes without scripts <input value=book> <input readonly value=locked style="background:#e2e5ed">';
document.body.appendChild(p);
</script>""".replace("CHILD_PAGE", json.dumps(CHILD).replace("</script>", "<\\/script>"))


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "book.img"))
        page = Path(folder, "book.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/book.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/book.htm\n")

            def wait(name, *colors):
                w, h, pixels, shot, ok = mon.wait_screen("book-"+name, lambda w, h, p:
                    all(count_in(p, w, PAGE, c) > 2400 for c in colors), timeout=15)
                if not ok:
                    raise SystemExit("FAIL "+shot+" "+vm.serial()[-250:])
                return w, h, pixels

            def click(view, color):
                left, top, right, bottom = box_of(*view, color)
                mon.click(left+46, (top+bottom)//2)

            def keys(*names):
                for name in names:
                    mon.send("sendkey "+name, settle=0.16)

            ready = wait("start", (255, 241, 191), (230, 216, 250), (249, 223, 237))
            click(ready, (255, 241, 191))
            mon.move_to(15, 15)
            keys("ctrl-a", "s", "x", "t", "q", "a", "r")
            wait("typed", (169, 217, 251))
            keys("s", "y", "shift-left", "z", "shift-left", "s")
            keys("ctrl-a", "ctrl-c", "tab", "8", "5", "2")
            wait("pin", (248, 212, 158))
            keys("ctrl-a", "ctrl-c", "ctrl-x", "tab", "ctrl-v")
            saved = wait("paste", (165, 225, 200))
            print("PASS isolated typing, selection, canceled keys, length limit and password clipboard protection")
            click(saved, (249, 223, 237))
            mon.move_to(15, 15)
            wait("saved", (159, 224, 234))
            print("PASS focus change across frames and no parent keyboard events")

            def region(view, color):
                w, h, pixels = view
                x, y, r, b = box_of(w, h, pixels, color)
                return pixels, w, x+12, y+7, r-10, b-7

            def compare(view, color, changed):
                p, w, x, y, r, b = region(view, color)
                def area(buf):
                    return b"".join(buf[(j*w+x)*3:(j*w+r)*3] for j in range(y, b))
                return (area(p) != area(changed[2]))

            keys("end", "s", "tab")
            updated = wait("static", (159, 224, 234))
            assert compare(ready, (249, 223, 237), updated), "no change to script-free text"
            keys("end", "s", "left", "backspace", "end")
            locked = wait("locked", (159, 224, 234))
            assert not compare(updated, (226, 229, 237), locked), "read-only value changed"
            print("PASS script-free text entry and read-only protection")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
