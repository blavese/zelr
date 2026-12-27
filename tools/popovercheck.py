"""Check live computed style and native popover interaction in an offline guest."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import Guest, ROOT, build_once, count_in
from browsercheck import PAGE
from opencheck import box_of


HTML = """<!doctype html><meta charset=utf-8><title>Menus and typography</title>
<style>
body{font-size:20px;margin:24px;color:#202946}
#readout{padding:12px;background:#efcdce;width:480px;opacity:.5}
#readout.ready{opacity:1;transform:translateX(6px)}
button{background:#2c658a;color:white;width:180px;height:46px;border:0}
#more{display:flex;background:#bf4089;color:white;top:45px;left:290px;width:218px;height:78px}
#more:popover-open{background:#327062}
label{display:block;width:160px;height:34px;background:#904ea4;color:white}
nav div{display:none;background:#edb960;width:200px;height:34px}
nav:has(#toggle:checked) div{display:flex}
pre{font-size:25px;line-height:1.15;margin:14px 0}
</style>
<body><button type=button popovertarget=more><b>Page actions</b></button>
<div id=more popover>Menu opened</div>
<p id=readout>Waiting for style changes</p>
<h2>Pronunciation</h2>
<p>/ˈdiːnoʊ/ &nbsp; ɑ ɒ ɔ ə ɛ ɜ ɡ ɪ ɹ ʃ ʊ ʌ ʒ ˈ ˌ ː ˑ</p>
<pre>┌──────┬──────┐   ▁▂▃▄▅▆▇█   ░▒▓█
│      │      │   ⠵⠑⠇⠗ ⠃⠗⠕⠺⠎⠑⠗
└──────┴──────┘   ⣀⣤⣶⣿⡿⠟⠋</pre>
<nav><input type=checkbox id=toggle style="display:none">
<label for=toggle><b>Toggle menu</b></label><div>Menu visible</div></nav>
<script>
var el=document.getElementById('readout'), s=getComputedStyle(el);
if(s.opacity==='0.5' && s.transform==='none' && s.getPropertyValue('--unknown')===''){
  el.className='ready';
  if(s.opacity==='1' && s.transform.indexOf('matrix')===0){
    el.style.backgroundColor='#a3edd8';
    el.textContent='Computed style updated after the class changed';
  }
}
</script>"""
BUTTON, READY, OPEN = (44, 101, 138), (163, 237, 216), (50, 112, 98)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "build")) as folder:
        disk = os.path.join(folder, "menus.img")
        path = Path(folder, "menus.htm")
        path.write_text(HTML, encoding="utf8")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768", str(path)+":home/menus.htm"], check=True,
                       stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=1152, reuse=True, keep=True, extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(5)

            mon.move_to(15, 15)
            vm.type("browser /home/menus.htm\n")

            def expect(name, opened):
                def state(w, h, px):
                    return (count_in(px, w, PAGE, READY) > 5000 and
                            count_in(px, w, PAGE, BUTTON) > 2500 and
                            (count_in(px, w, PAGE, OPEN) > 4000 if opened
                             else count_in(px, w, PAGE, OPEN) < 5))
                w, h, px, shot, ok = mon.wait_screen("menus-" + name, state, timeout=20)
                if not ok:
                    raise SystemExit("FAIL " + name + " " + shot)
                print("PASS", name, flush=True)
                return w, h, px

            def click(screen, color):
                x, y, right, bottom = box_of(*screen, color)
                mon.click((x + right) // 2, (y + bottom) // 2)

            screen = expect("ready", False)
            click(screen, BUTTON)
            expect("open", True)
            mon.send("sendkey esc", settle=0.3)
            screen = expect("escape", False)
            click(screen, BUTTON)
            screen = expect("reopened", True)
            click(screen, READY)
            screen = expect("dismissed", False)
            # An icon in a label can point at a checkbox without a layout box.
            # Check both directions using the same hit point.
            click(screen, (144, 78, 164))
            for name, shown in [("expanded", True), ("collapsed", False)]:
                def visible(w, h, px):
                    count = count_in(px, w, PAGE, (237, 185, 96))
                    return count > 3000 if shown else count == 0

                w, h, px, shot, ok = mon.wait_screen("menus-" + name, visible, timeout=12)
                if not ok:
                    raise SystemExit("FAIL " + name + " " + shot)
                print("PASS", name, flush=True)
                if shown:
                    click((w, h, px), (144, 78, 164))
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
