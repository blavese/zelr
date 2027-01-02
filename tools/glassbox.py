"""Check CSS backdrop filtering, rounded edges and masks in two isolated viewports."""
from html import escape
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in


CSS = """<style>
body{padding:0;margin:0;color:#162648;font-size:18px}
h1{font-size:22px;margin:14px 0 8px}
section{position:relative;display:block;width:520px;height:120px;background:#1040d0;overflow:hidden}
section div{position:absolute;width:6px;top:0;height:120px;background:#f04030}
.glass{position:absolute;left:120px;top:12px;width:280px;height:96px;border-radius:20px;
       backdrop-filter:blur(12px);mask-image:linear-gradient(#000 0% 50%,#0000 50% 100%)}
label{display:block;color:white;font-size:18px;padding:10px 24px}
iframe{display:block;width:540px;height:130px;border:none}
.fade{height:34px;width:520px;background:#00ac80;mask:linear-gradient(to right,#000,transparent)}
</style>"""
STRIPES = ("<section>" +
           "".join('<div style="left:%dpx"></div>' % i for i in range(0, 515, 12)) +
           '<aside class=glass><label>Glass</label></aside></section>')
CHILD = ("<!doctype html>" + CSS.replace("backdrop-filter", "-webkit-backdrop-filter")
         .replace("mask-image", "-webkit-mask-image")
         .replace("gradient(#000", "gradient(to right,#000") + "<body>" + STRIPES)
HTML = ('<!doctype html><title>Glass geometry</title>' + CSS +
        '<body style="padding:16px;background:white"><h1>Top half</h1>' + STRIPES +
        '<h1>Left half inside an iframe</h1><iframe sandbox srcdoc="' + escape(CHILD, quote=True) +
        '"></iframe><h1>Alpha gradient</h1><div class=fade></div>')


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "glassbox.img"))
        page = Path(folder, "panel.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/panel.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            time.sleep(4)
            mon = vm.monitor()
            mon.move_to(15, 15)
            vm.type("browser /home/panel.htm\n")
            assert vm.wait_serial("Glass geometry", timeout=30)
            blue = (16, 64, 208)
            red = (240, 64, 48)
            w, h, pixels, path, ok = mon.wait_screen("glassbox", lambda w,h,p:
                count_in(p, w, PAGE, blue) > 39000, timeout=18)
            assert ok, path

            def pixel(x, y):
                off = (y*w+x)*3
                return tuple(pixels[off:off+3])

            def blended(p):
                r,g,b = p
                return 98 < r < 160 and g == 64 and 98 < b < 160

            # Locate the first stripe on both panels without assuming a
            # particular title-bar height or screen position.
            starts = []
            for y in range(1,h-120):
                x = pixels.find(bytes(red)*6, y*w*3, (y+1)*w*3)
                if x < 0:
                    continue
                x = (x//3) % w
                if x+520 <= w and pixel(x+6,y) == blue and pixel(x,y-1) != red:
                    if not starts or y >= starts[-1][1]+120:
                        starts.append((x,y))
            print("Stripe origins", starts)
            assert len(starts)==2, path
            for i,(x,y) in enumerate(starts):
                assert pixel(x+120,y+12) == red, "rounded corner changed"
                assert pixel(x+372,y+87) == red, "mask leaked"
                assert blended(pixel(x+235,y+36)), "blur missing"
                assert blended(pixel(x+235,y+88)) == bool(i), "lower left"
                assert blended(pixel(x+346,y+36)) != bool(i), "upper right"
                assert pixel(x+84,y+50) == red, "outside the overlay"
            print("PASS rounded backdrop and two independent hard masks")
            x,y = starts[1]
            found = False
            for j in range(y+120,min(h,y+240)):
                left,mid,right = pixel(x+10,j),pixel(x+260,j),pixel(x+509,j)
                if left[0]<20 and 170<=left[1]<190 and 120<=left[2]<150:
                    print("Gradient samples",left,mid,right)
                    assert 118<mid[0]<138 and 200<mid[1]<225 and right[0]>240
                    found = True
                    break
            assert found, "missing gradient mask"
            print("PASS a box colour fades through a continuous mask")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
