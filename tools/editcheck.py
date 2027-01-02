"""Exercise a real editing host with the guest's keyboard and pointer."""
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in
from opencheck import box_of


HTML = """<!doctype html><title>Editing test</title>
<style>
body{background:#f0f4fa;margin:28px;color:#1b314f;font-size:18px}
h1{font-size:28px}#note{background:#f8fdff;padding:20px;height:58px;
white-space:pre-wrap;border:2px solid #4675cc;font-size:22px}
#state{padding:18px;background:#fee7ac;margin-top:22px}
#log{padding:12px;color:#31527c}b{color:#184986}
</style><body>
<h1>Editing a note</h1><p>Type directly in the page. The bold word should stay bold.</p>
<div id="note" contenteditable><b>Blue</b> sky</div>
<div id="state">Waiting for a keyboard edit</div><div id="log"></div>
<script>
let box=document.getElementById('note'),state=document.getElementById('state');
let text=box.lastChild, events=[], blocked=false, mouse=[];
box.addEventListener('mousedown',e=>mouse.push(e.buttons));
box.addEventListener('mouseup',e=>mouse.push(e.buttons));
box.addEventListener('beforeinput',function(e){
    if(e.data==='q'){
        e.preventDefault();
        const box=getSelection().getRangeAt(0).getBoundingClientRect();
        const cx=box.left,cy=box.top+box.height/2;
        const position=document.caretPositionFromPoint(cx,cy);
        const range=document.caretRangeFromPoint(cx,cy);
        blocked=mouse.join()==='1,0' && box.width===0 && box.height>8 && position && range &&
            position.offsetNode===text && position.offset===4 &&
            range.startContainer===text && range.startOffset===4;
    }
});
box.addEventListener('input',function(e){
    events.push(e.inputType);
    document.getElementById('log').textContent=events.join(' / ');
    if(box.textContent==='Blue skyz' && text===box.lastChild && blocked &&
       e instanceof InputEvent && e.data==='z' && events.length===1 &&
       getSelection().focusNode===text && getSelection().focusOffset===5){
        state.textContent='Kept the original text node and cancelled the first key';
        state.style.background='#aad9fa';
    }
    if(box.textContent==='Blue sk!' && text===box.lastChild &&
       box.firstChild.tagName==='B' && events.join(',')==='insertText,deleteContentBackward,insertText'){
        state.textContent='Typed, moved left, erased and replaced text inside the note';
        state.style.background='#ace5cc';
    }
    if(events.length===5 && events[3]==='deleteByCut' && e.inputType==='insertFromPaste' &&
       e.data==='Blue sk!' && box.textContent===e.data && getSelection().focusOffset===8){
        state.textContent='Cut the note and pasted it back as plain text';
        state.style.background='#c6e9f5';
    }
});
</script>"""


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "edit.img"))
        page = Path(folder, "note.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/note.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/note.htm\n")

            def wait(label, color):
                w, h, pixels, shot, ok = mon.wait_screen("edit-"+label,
                    lambda w, h, p: count_in(p, w, PAGE, color) > 14000, timeout=10)
                if not ok:
                    raise SystemExit("FAIL " + label + " " + shot)
                return w, h, pixels

            w, h, pixels = wait("ready", (254, 231, 172))
            x, y, right, bottom = box_of(w, h, pixels, (248, 253, 255))
            assert right-x > 260 and bottom-y > 48
            mon.click(right - 28, bottom - 36)
            mon.move_to(15, 15)
            for key in ("q", "z"):
                mon.send("sendkey " + key, settle=0.25)
            wait("typed", (170, 217, 250))
            for key in ("left", "backspace", "shift-right", "shift-1"):
                mon.send("sendkey " + key, settle=0.25)
            wait("finished", (172, 229, 204))
            for key in ("ctrl-a", "ctrl-x", "ctrl-v"):
                mon.send("sendkey " + key, settle=0.25)
            wait("paste", (198, 233, 245))
            print("PASS pointer events, caret coordinates, beforeinput, typing, Shift selection, cut and paste")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
