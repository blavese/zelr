"""Check DOM geometry after page startup inside a silent, offline Zelr guest."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import BUILD, Guest, ROOT, build_once, count_in

PAGE = """<!doctype html><title>Page geometry</title>
<style>
body { margin:0 }
header { position:relative; height:54px; background:#112637; color:white }
aside { position:absolute; top:0; left:-250px; width:200px; height:560px }
main { display:grid; grid-template-columns:1fr; grid-auto-rows:invalid; row-gap:24px }
article { height:118px; background:#983c4b; color:white }
nav { position:sticky; top:12px; height:380px }
nav div { height:44px; background:#f4bd66; padding:8px }
section { height:1200px; background:#d7ebfc; padding:12px }
</style>
<header id="bar">Menu<aside>Off-screen drawer</aside></header>
<main><article id="first">Checking header size</article>
<article id="second">Checking grid height</article></main>
<nav><div>In this article</div>Introduction<br>Example<br>Reference</nav>
<section>The contents list should scroll away as the article enters the viewport.</section>
<script>
setTimeout(function() {
    var bar = document.getElementById("bar").getBoundingClientRect();
    var one = document.getElementById("first"), two = document.getElementById("second");
    var a = one.getBoundingClientRect(), b = two.getBoundingClientRect();
    if (bar.height === 54 && a.top === bar.bottom) {
        one.style.backgroundColor = "#1e746a";
        one.textContent = "The drawer leaves the heading in view.";
    }
    if (b.top === a.bottom + 24 && b.height === 118 && a.height === 118) {
        two.style.backgroundColor = "#285ca0";
        two.textContent = "The cards have room for their content.";
    }
}, 150);
</script>"""


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = os.path.join(folder, "geometry.img")
        page = Path(folder, "geometry.htm")
        page.write_text(PAGE, encoding="ascii")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768", str(page)+":home/geometry.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=512, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            vm.type("browser /home/geometry.htm\n")

            def matches(w, h, pixels):
                area = (0, 40, w, h - 40)
                return (count_in(pixels, w, area, (30, 116, 106)) > 29000 and
                        count_in(pixels, w, area, (40, 92, 160)) > 29000 and
                        count_in(pixels, w, area, (244, 189, 102)) > 10000)

            _, _, _, shot, ok = mon.wait_screen("page-geometry", matches, timeout=18)
            if not ok:
                raise SystemExit("FAIL browser geometry " + shot)
            print("PASS header bounds and separate grid rows after JavaScript startup")

            def scrolled(w, h, pixels):
                area = (0, 40, w, h - 40)
                return (count_in(pixels, w, area, (215, 235, 252)) > 60000 and
                        count_in(pixels, w, area, (244, 189, 102)) < 150)

            mon.send("sendkey pgdn", settle=0.35)
            _, _, _, shot, ok = mon.wait_screen("page-contents", scrolled, timeout=12)
            if not ok:
                raise SystemExit("FAIL contents covering article " + shot)
            print("PASS transparent contents panel scrolls away from article")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
