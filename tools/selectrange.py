"""Verify the JS selection API against actual key input in Zelr."""
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in
from opencheck import box_of


HTML = r"""<!doctype html><title>Editing colour names</title><style>
body{padding:24px;font-size:18px;color:#182e48}
input,textarea{display:block;width:290px;font-size:19px;margin:10px 0 18px;border:1px solid #7792ac;border-radius:8px}
input{background:#f8dda1;height:42px}textarea{background:#dceaff;height:112px}
#note{padding:16px;background:#f0f5fb;border-radius:6px}
</style><body>Single line<input id=q value=salmon>Multiple lines<textarea id=t>red
tan
grey</textarea><div id=note>Type k and e, then move to the second field.</div>
<script>
var q=document.getElementById('q'),t=document.getElementById('t'),note=document.getElementById('note');
q.addEventListener('keydown',e=>{
    if(e.key==='k')q.setSelectionRange(1,5,'backward');
});
q.addEventListener('input',()=>{
    if(q.value==='skn' && q.selectionStart===2 && q.selectionEnd===2){
        q.setSelectionRange(1,2);
        note.style.backgroundColor='#99d9c8';
        note.textContent='The script selected the replacement letter.';
    }
    if(q.value==='sen' && q.selectionStart===2 && q.selectionEnd===2){
        note.style.backgroundColor='#f1c7e6';note.textContent='Same-length replacement worked.';
    }
});
t.addEventListener('focus',()=>t.setSelectionRange(4,7));
t.addEventListener('input',()=>{
    if(t.value==='red\nbc\ngrey' && t.selectionStart===6 && q.selectionEnd===2){
        note.style.backgroundColor='#f6cfaf';note.textContent='The second row received the edit.';
    }
    if(t.value==='red\ny\ngrey' && t.selectionEnd===5 && t.selectionStart===5){
        note.style.backgroundColor='#bce6d1';note.textContent='Keyboard and script selections agree.';
    }
});
</script>"""


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "range.img"))
        page = Path(folder, "range.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/range.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/range.htm\n")

            def wait(name, color):
                w, h, pixels, shot, ok = mon.wait_screen("range-"+name, lambda w, h, p:
                    count_in(p, w, PAGE, color) > 2300, timeout=15)
                if not ok:
                    raise SystemExit("FAIL "+shot+" "+vm.serial()[-250:])
                return w, h, pixels

            def keys(*names):
                for name in names:
                    mon.send("sendkey "+name, settle=0.18)

            yellow = (248, 221, 161)
            x, y, _, _ = box_of(*wait("ready", yellow), yellow)
            mon.click(x+24, y+12)
            mon.move_to(15, 15)
            keys("k")
            wait("selected", (153, 217, 200))
            keys("e")
            wait("changed", (241, 199, 230))
            print("PASS keydown selects a backward range and input selects the next edit")
            keys("tab", "b", "c")
            wait("multiline", (246, 207, 175))
            keys("home", "shift-end", "y")
            wait("saved", (188, 230, 209))
            print("PASS focus selects a line and subsequent keyboard changes reach script")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
