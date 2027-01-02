"""Exercise textarea rows, guest input events and cross-frame clipboard use."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in
from opencheck import box_of


CHILD = r"""<!doctype html><style>
body{margin:0;padding:16px;background:#ecf3fc;color:#162b4a;font-size:17px}
textarea{display:block;width:265px;height:108px;font-size:17px;border:1px solid #667f9b;border-radius:6px}
section{display:flex;gap:14px}
#draft{background:#fff1bf}#copy{background:#e1d7f6}
#note{background:#d4e2f2;margin-top:12px;padding:12px;border-radius:6px}
</style><body><section><div>Draft<textarea id=draft maxlength=13>
red
gold</textarea></div><div>Copy<textarea id=copy placeholder="Paste the three lines"></textarea></div></section>
<div id=note>Pick a new colour for the middle row.</div>
<script>
let by=id=>document.getElementById(id),draft=by('draft'),copy=by('copy'),note=by('note');
let changes=0,breaks=0,inputs=0,valid=false;
copy.defaultValue='a\nb';
copy.value='x\r\ny\rz';
valid=copy.value==='x\ny\nz' && copy.textLength===5 && copy.defaultValue==='a\nb' &&
    draft.type==='textarea' && draft.value==='red\ngold';
copy.value='';
draft.addEventListener('beforeinput',e=>{
    if(e.inputType==='insertLineBreak' && ++breaks===1)e.preventDefault();
});
draft.addEventListener('input',e=>{
    if(e.inputType==='insertLineBreak' && e.data===null)inputs++;
    if(valid && !changes && inputs===1 && breaks===2 && draft.value==='red\nblue\ngold' &&
       draft.selectionStart===8 && draft.selectionEnd===8 && draft.defaultValue==='red\ngold'){
        note.style.backgroundColor='#9adacf';
        note.textContent='Three lines. Only the second Return was accepted.';
    }
});
draft.addEventListener('change',()=>changes++);
copy.addEventListener('input',e=>{
    if(changes===1 && e.inputType==='insertFromPaste' && copy.value==='tan\nblue\ngold' &&
       copy.value===draft.value && copy.defaultValue==='a\nb'){
        note.style.backgroundColor='#f7cca1';
        note.textContent='Copied all three lines. The draft was committed on Tab.';
    }
    if(copy.value==='tan\nsky\ngold' && copy.selectionStart===7){
        copy.readOnly=true;
        note.style.backgroundColor='#afd9fd';
        note.textContent='Middle row replaced. This copy is now read only.';
    }
});
copy.addEventListener('change',()=>{
    if(copy.readOnly && copy.value==='tan\nsky\ngold')parent.postMessage('ready','*');
});
</script>"""

WRAPPING = r"""<!doctype html><style>body{padding:14px;color:#294969;font-size:18px}
textarea{width:196px;height:58px;font-size:18px;background:#fff1bf}
#note{background:#cdf1f5;padding:12px;margin-top:8px}</style>
<body><textarea id=draft>Alpha and bravo and charlie and delta and echo and foxtrot and golf and hotel</textarea>
<div id=note>Choose a word on the second row.</div>
<script>
let draft=document.getElementById('draft'),note=document.getElementById('note');
let initial=draft.value, clicks=0;
draft.onclick=function(){
    if(draft.value===initial && draft.selectionStart>10 && draft.selectionStart<55){
        clicks++;note.style.backgroundColor='#9adacf';
        note.textContent='The click reached the second row.';
    }
};
draft.addEventListener('input',e=>{
    if(clicks && draft.value===initial+'\nend' && draft.selectionStart===initial.length+4){
        note.style.backgroundColor='#f7cca1';
        note.textContent='All text preserved after wrapping and scrolling.';
    }
    if(draft.value==='hello\nworld\nx'){
        note.style.backgroundColor='#afd9fd';note.textContent='Three lines. Remove the middle one.';
    }
    if(draft.value==='hello\nx' && draft.selectionStart===6) {
        note.style.backgroundColor='#d7e6b6';note.textContent='Middle line removed.';
    }
});
</script>"""

HTML = r"""<!doctype html><title>Colour notes</title>
<style>body{margin:22px;color:#182c44;font-size:18px}
h1{font-size:26px;margin:0 0 12px}iframe{width:620px;height:238px;display:block}
textarea{display:block;width:300px;height:98px;background:#fae5ef;font-size:17px}
#result{padding:10px;background:#eff2f7;margin:12px 0;width:580px}</style>
<body><h1>Colour notes</h1><div id=mount></div><div id=result>Waiting for the editor.</div>
<textarea id=page placeholder="Paste your colours here"></textarea>
<script>
let f=document.createElement('iframe'),result=document.getElementById('result'),ready=false;
f.sandbox='allow-scripts';f.srcdoc=CHILD_PAGE;
window.onmessage=e=>{
    if(e.source===f.contentWindow && e.origin==='null' && e.data==='ready'){
        ready=true;result.style.backgroundColor='#d7e6b6';result.textContent='The copy is locked.';
    }
};
document.getElementById('mount').appendChild(f);
let page=document.getElementById('page');
page.addEventListener('input',()=>{
    if(ready && page.value==='tan\nsky\ngold\nok'){
        result.style.backgroundColor='#a4eef7';result.textContent='The notes are ready.';
    }
});
</script>"""


def example(child):
    return HTML.replace("CHILD_PAGE", json.dumps(child).replace("</script>", "<\\/script>"))


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "area.img"))
        page = Path(folder, "area.htm")
        page.write_text(example(CHILD), encoding="ascii")
        wrapped = Path(folder, "wrap.htm")
        wrapped.write_text(example(WRAPPING), encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/area.htm", str(wrapped)+":home/wrap.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/area.htm\n")

            def wait(name, *colors):
                w, h, pixels, shot, ok = mon.wait_screen("area-"+name, lambda w, h, p:
                    all(count_in(p, w, PAGE, c) > 2400 for c in colors), timeout=15)
                if not ok:
                    raise SystemExit("FAIL "+shot+" "+vm.serial()[-250:])
                return w, h, pixels

            def keys(*names):
                for name in names:
                    mon.send("sendkey "+name, settle=0.16)

            yellow, purple, pink = (255, 241, 191), (225, 215, 246), (250, 229, 239)

            def row(view, color, index):
                left, top, right, bottom = box_of(*view, color)
                mon.click(left+14, top+13+index*24)
                mon.move_to(15, 15)

            ready = wait("start", yellow, purple, pink)
            row(ready, yellow, 0)
            keys("end", "ret", "ret", "b", "l", "u", "e", "x")
            wait("insert", (154, 218, 207))
            print("PASS normalized textarea defaults, canceled line break, selection and maxlength")
            keys("up", "home", "shift-end", "t", "a", "n", "ctrl-a", "ctrl-c", "tab", "ctrl-v")
            copied = wait("copy", (247, 204, 161))
            print("PASS line navigation, one commit on blur and multiline paste")
            row(copied, purple, 1)
            keys("home", "shift-end", "s", "k", "y")
            locked = wait("edit", (175, 217, 253))
            keys("ret", "x", "ctrl-a", "ctrl-c")
            row(locked, pink, 0)
            wait("locked", (215, 230, 182))
            keys("ctrl-v", "ret", "o", "k")
            wait("saved", (164, 238, 247))
            print("PASS click a second row, protect read-only text and edit the outer textarea")

            keys("ctrl-l")
            vm.type("/home/wrap.htm\n")
            ready = wait("wrap", (205, 241, 245), yellow)
            row(ready, yellow, 1)
            wait("row", (154, 218, 207))
            keys("end", "ret", "e", "n", "d")
            wait("wrapped", (247, 204, 161))
            keys("ctrl-a", "h", "e", "l", "l", "o", "ret", "w", "o", "r", "l", "d", "ret", "x")
            wait("lines", (175, 217, 253))
            keys("home", "shift-up", "shift-home", "delete")
            wait("removed", (215, 230, 182))
            print("PASS wrapped-row caret, scrolling, hard line and keyboard selection")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
