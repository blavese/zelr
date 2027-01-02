"""Exercise live document collections inside a sandboxed embedded reading list."""
from html import escape
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in
from opencheck import box_of


PANEL = """<!doctype html><html lang=en><body>
<style>
body{background:white;margin:16px;color:#192d49;font-size:17px}
button{width:182px;height:42px;background:#afd8ff}
a{display:block;padding:9px;color:#1c4471}
#count{margin:15px 0;background:#edf3fc;padding:12px}
</style>
<button id=add>Add a chapter</button>
<div id=count>Reading list</div>
<div id=chapters>
<a id=sky class="chapter saved" href="#sky">The night sky</a>
<a id=sea class="chapter saved" href="#sea">Life in the ocean</a>
</div>
<script>
var box=document.getElementById('chapters'), count=document.getElementById('count');
var links=document.links, saved=box.getElementsByClassName('chapter saved');
var rows=box.getElementsByTagName('a'), original=box.querySelectorAll('a');
var button=document.getElementById('add');
function show(n,color) {
 if (links.length!==n || saved.length!==n || rows.length!==n ||
     original.length!==2 || original.item(0)!==links.namedItem('sky') ||
     links[n-1]!==saved.item(n-1) || document.scripts.length!==1) return;
 count.textContent=n+' chapters saved';
 count.style.backgroundColor=color;
}
show(2,'#ffdfaa');
button.onclick=function(){
 if (saved.length===2) {
   box.insertAdjacentHTML('beforeend','<a id=earth class="saved chapter" href="#earth">Inside a volcano</a>');
   if (links.earth===rows[2]) show(3,'#a8e6cf');
   button.textContent='Remove chapter';
 } else {
   rows[2].remove();
   if (!links.earth && !rows.item(2)) show(2,'#cdc3fa');
   button.textContent='Add a chapter';
 }
};
</script></body></html>"""

HTML = f"""<!doctype html><title>Reading list</title>
<style>
body{{margin:28px;background:#f2f6fb;color:#192d49;font-size:17px}}
iframe{{display:block;width:560px;height:300px;border:0}}
h1{{font-size:28px}}p{{margin-bottom:18px}}
</style>
<body><h1>Science library</h1>
<p><a href="#home">Home</a> &nbsp; / &nbsp; My reading list</p>
<iframe sandbox="allow-scripts" srcdoc="{escape(PANEL)}"></iframe>"""

BUTTON = (175, 216, 255)
STATES = [('ready', (255, 223, 170)), ('added', (168, 230, 207)), ('removed', (205, 195, 250))]


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, 'library.img'))
        page = Path(folder, 'books.htm')
        page.write_text(HTML, encoding='ascii')
        subprocess.run([sys.executable, str(Path(ROOT, 'tools', 'mkfat.py')),
                        disk, '32768', str(page)+':home/books.htm'],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=['-audio', 'none', '-nic', 'none'])
        try:
            vm.wait_boot()
            vm.type('desktop\n')
            time.sleep(4)
            mon = vm.monitor()
            mon.move_to(15, 15)
            vm.type('browser /home/books.htm\n')
            for step, (name, color) in enumerate(STATES):
                w, h, p, shot, ok = mon.wait_screen('library-'+name, lambda w, h, p:
                    count_in(p, w, PAGE, color) > 4500 and count_in(p, w, PAGE, BUTTON) > 2300,
                    timeout=18)
                assert ok, (name, shot)
                assert all(count_in(p, w, PAGE, prev) == 0 for _, prev in STATES[:step]), shot
                if step < len(STATES)-1:
                    x, y, right, bottom = box_of(w, h, p, BUTTON)
                    mon.click((x+right)//2, (y+bottom)//2)
            print('PASS child links exclude the parent and follow a chapter inserted and removed by clicks')
            print('PASS live tag and class lists update while the original selector snapshot stays fixed')
        finally:
            vm.stop()


if __name__ == '__main__':
    main()
