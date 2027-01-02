"""Check immediate reads after DOM edits during initial script execution."""
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in


HTML = """<!doctype html><title>Reading dimensions</title>
<style>
body{margin:24px;background:#f3f5fc;color:#19314c;font-size:17px}
h1{font-size:24px}
#dock{width:560px;background:#e4eaf6;padding:12px}
.pane{width:50%;height:90px;background:#2e517e;color:white}
.pane div{height:30px;padding-left:10px}
#notice{background:#ffd9d4;padding:15px;margin-top:16px}
#sub{display:block;width:50%;height:76px;border:none;margin-top:10px}
</style>
<body><h1>Measuring an editor before its first paint</h1>
<section id=dock><iframe id=sub sandbox="allow-same-origin" srcdoc="<style>body{color:#165065;background:#dbf2ff;font-size:16px}</style><body>Preview below the editor"></iframe></section>
<div id=notice>Waiting for layout</div>
<script>
var dock=document.getElementById('dock'),sub=document.getElementById('sub');
var pane=document.createElement('div');
pane.className='pane';dock.insertBefore(pane,sub);
var a=pane.getBoundingClientRect(),b=sub.getBoundingClientRect();
var first=[a.width,a.height,b.width,b.height].join();
dock.style.width='480px';
var next=[pane.offsetWidth,sub.offsetWidth].join();
pane.style.display='none';
var hidden=pane.getClientRects().length;
pane.style.display='block';
var rows=Math.floor(pane.clientHeight/30),r;
for(var i=0;i<rows;i++){
 r=document.createElement('div');r.textContent='Line '+(i+1);pane.appendChild(r)
}
var correct=first==='280,90,280,76' && next==='240,240' && hidden===0 && rows===3;
var report=document.getElementById('notice');
report.textContent='Initial sizes '+first+'. After resize '+next+'. Hidden boxes '+hidden+'. Visible rows '+rows+'.';
var view=sub.contentWindow,child=sub.contentDocument;
var current=view.innerWidth===240 && view.innerHeight===76 && child.defaultView===view && view.document===child;
window.addEventListener('load',function(){
  dock.style.width='520px';sub.style.height='82px';
  var live=view.innerWidth===260 && view.innerHeight===82 && getComputedStyle(sub).height==='82px';
  sub.srcdoc='<body>Replacement preview';
  var stale=child.defaultView===null && typeof view.innerWidth==='undefined';
  var fresh=sub.contentDocument.defaultView===sub.contentWindow;
  report.textContent+=' Live view '+[current,live,stale,fresh].join()+'.';
  if(correct && current && live && stale && fresh)report.style.backgroundColor='#b0e3cc';
  document.title='Measured '+first+' '+next+' '+hidden+' '+rows;
});
</script>"""

SUCCESS = (176, 227, 204)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "measures.img"))
        page = Path(folder, "measures.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/measures.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/measures.htm\n")

            _, _, _, shot, ok = mon.wait_screen("startup-boxes", lambda w, h, p:
                count_in(p, w, PAGE, SUCCESS) > 18000, timeout=25)
            if not ok or not vm.wait_serial("Measured 280,90,280,76 240,240 0 3", timeout=5):
                raise SystemExit("FAIL editor layout or iframe dimensions " + shot)
            print("PASS editor and iframe measure their resized parent during loading")
            print("PASS display changes remove and restore boxes before first paint")
            print("PASS the embedded view follows load-time edits and stops at navigation")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
