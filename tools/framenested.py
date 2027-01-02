"""Exercise wheel handoff through two nested srcdoc examples in isolated frames with guest audio off."""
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
body{margin:0;padding:14px;background:#eaf3fa;color:#143551;font-size:16px}
iframe{display:block;width:480px;height:96px;border:none;margin:10px 0}
header{background:#f6cd88;padding:12px}footer{background:#acf2e0;height:180px}
</style><body>
<header>Embedded reader</header>
<iframe id=one></iframe><iframe id=two scrolling=no></iframe>
<footer>Bottom of the containing frame</footer>
<script>
let example='<style>body{margin:0;font-size:17px;color:#142742}div{height:96px}</style>'+
    '<body><div style="background:#bbdffa">First chapter</div>'+
    '<div style="background:#e4c4ff">Second chapter</div>'+
    '<scr'+'ipt>document.body.style.backgroundColor="#fe1234";</scr'+'ipt>';
document.getElementById("one").srcdoc=example;
document.getElementById("two").srcdoc=example.replace("#bbdffa","#ffb5c3");
</script>"""

HTML = """<!doctype html><title>Reading embedded examples</title>
<style>body{background:white;margin:28px;color:#142742;font-size:18px}
h1{font-size:26px}iframe{display:block;width:580px;height:296px;border:0}
header{padding:14px;background:#97dbc3}footer{height:750px}</style>
<body><header>The main page stays put until both frames reach an edge.</header>
<h1>Reading embedded examples</h1><div id=mount></div><footer>End of examples</footer>
<script>
let f=document.createElement("iframe");
f.sandbox="allow-scripts";
f.srcdoc=CHILD_PAGE;
document.getElementById("mount").appendChild(f);
</script>""".replace("CHILD_PAGE", json.dumps(CHILD).replace("</script>", "<\\/script>"))


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "chapters.img"))
        page = Path(folder, "chapters.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/chapters.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/chapters.htm\n")

            def wait(name, *colors):
                w, h, pixels, shot, ok = mon.wait_screen("chapters-"+name, lambda w, h, p:
                    all(count_in(p, w, PAGE, c) > 2400 for c in colors), timeout=15)
                if not ok:
                    raise SystemExit("FAIL "+shot+" "+vm.serial()[-250:])
                return w, h, pixels

            bar = (151, 219, 195)
            top, bottom = (187, 223, 250), (228, 196, 255)
            fixed, gold = (255, 181, 195), (246, 205, 136)
            start = wait("start", bar, top, fixed, gold)
            outer, panel = box_of(*start, bar), box_of(*start, gold)

            def wheel(view, color, step):
                left, up, right, down = box_of(*view, color)
                mon.move_to(left+70, (up+down)//2)
                mon.send("mouse_move 0 0 "+str(step), settle=0.35)

            wheel(start, top, 1)
            half = wait("half", top, bottom, fixed, gold)
            assert box_of(*half, gold)==panel and box_of(*half, bar)==outer
            wheel(half, bottom, 1)
            end = wait("end", bottom, fixed, gold)
            assert count_in(end[2], end[0], PAGE, top)<200
            assert box_of(*end, gold)==panel and box_of(*end, bar)==outer
            print("PASS second-level srcdoc viewport scrolls independently and clips its content")
            wheel(end, bottom, 1)
            moved = wait("edge", bar, bottom, fixed, (172, 242, 224))
            assert box_of(*moved, bar)==outer and box_of(*moved, fixed)[1]<box_of(*end, fixed)[1]
            assert count_in(moved[2], moved[0], PAGE, top)<200
            wheel(moved, fixed, -1)
            back = wait("back", bar, gold, fixed, bottom)
            assert box_of(*back, gold)==panel and box_of(*back, bar)==outer
            assert box_of(*back, fixed)==box_of(*start, fixed)
            assert count_in(back[2], back[0], PAGE, top)<200
            wheel(back, bottom, -1)
            half = wait("reverse", bar, top, bottom, fixed)
            wheel(half, top, -1)
            home = wait("home", bar, top, fixed)
            assert box_of(*home, top)==box_of(*start, top)
            assert count_in(home[2], home[0], PAGE, bottom)<200
            wheel(home, fixed, 1)
            locked = wait("locked", bar, top, fixed, (172, 242, 224))
            assert box_of(*locked, fixed)[1]<box_of(*home, fixed)[1]
            assert count_in(locked[2], locked[0], PAGE, bottom)<200
            assert box_of(*locked, bar)==outer
            print("PASS wheel at the edge and scrolling=no hand off to the containing frame")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
