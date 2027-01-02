"""Check image origin boundaries, layout, drawing and events in a headless guest."""
import base64
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import struct
import tempfile
from threading import Thread
import time
import zlib

from browsercheck import PAGE
from harness import BUILD, Guest, build_once, count_in
from opencheck import box_of


def landscape():
    """Small original PNG with a clear sky and two bands of hills."""
    def chunk(name, data):
        return (struct.pack(">I", len(data)) + name + data +
                struct.pack(">I", zlib.crc32(name + data)))

    rows = bytearray()
    for y in range(90):
        rows.append(0)
        for x in range(180):
            if y >= 42 + abs(x - 129) // 3:
                color = (18, 98, 107, 255)
            elif y >= 23 + abs(x - 40) // 2:
                color = (69, 148, 158, 255)
            elif (x - 117)**2 + (y - 28)**2 <= 16**2:
                color = (255, 191, 77, 255)
            else:
                color = (0, 0, 0, 0)
            rows.extend(color)
    header = struct.pack(">IIBBBBB", 180, 90, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


PARENT = """<!doctype html><title>Photo journal</title>
<style>body{margin:26px;background:#eef3fa;color:#203853;font-size:18px}
h1{font-size:58px;line-height:1.1;margin:0 0 18px;font-weight:bold}
iframe{display:block;width:640px;height:270px}
#result{margin-top:15px;border-radius:8px;padding:14px;background:#dddff6}
</style><body>
<h1>Field notes</h1>
<iframe id=viewer src="REMOTE/album"></iframe>
<div id=result>Opening the album</div>
<script>
const viewer=document.getElementById('viewer'), result=document.getElementById('result');
window.addEventListener('message',function(e){
    if(e.origin!=='REMOTE' || e.source!==viewer.contentWindow || viewer.contentDocument!==null) return;
    if(e.data==='ready'){
        result.textContent='Five images checked. Select the landscape to turn the page.';
        result.style.backgroundColor='#bbe8e0';
    }else if(e.data==='clicked'){
        result.textContent='The album handled the click and scrolled to the next page.';
        result.style.backgroundColor='#d8ccff';
    }else result.textContent=String(e.data);
});
</script>"""

ALBUM = """<!doctype html><title>Two views</title><style>
body{margin:0;background:#173751;color:#fff;font-size:17px}
section{height:240px;padding:15px}h2{margin:0 0 12px;font-size:22px}
#photo{display:block;width:360px;height:180px;background:#bbe0fd;border-radius:12px}
#other{background:#254863}#icon{width:168px;height:118px}
.fail{display:none}
</style><body>
<section><h2>01 &nbsp; The valley</h2><img id=photo alt="Valley" src="/photo.png"></section>
<section id=other><h2>02 &nbsp; Evening sky</h2>
<img id=icon src="data:image/svg+xml;base64,ICON" alt="Sun">
<svg width="168" height="118" viewBox="0 0 168 118">
<rect x="0" y="0" width="168" height="118" fill="#994d76"/>
<circle cx="83" cy="60" r="39" fill="#ffa364"/></svg></section>
<img class=fail id=foreign src="PARENT/foreign.png">
<img class=fail id=redirect src="/bounce">
<img class=fail id=wrong src="/wrong">
<template><img src="/ignored.png"></template>
<script>
let results=[], a=document.getElementById('photo'), b=document.getElementById('icon');
for(const name of ['photo','icon','foreign','redirect','wrong']){
    const img=document.getElementById(name);
    img.addEventListener('load',function(){if(img.complete)results.push(name)});
    img.addEventListener('error',function(){if(img.complete && img.naturalWidth===0)results.push('blocked')});
}
document.addEventListener('DOMContentLoaded',function(){results.push('dom')});
addEventListener('load',function(){
    if(results.join()==='dom,photo,icon,blocked,blocked,blocked' &&
       a.naturalWidth===180 && a.naturalHeight===90 && b.naturalWidth===168 &&
       a.src==='REMOTE/photo.png' && a.alt==='Valley')parent.postMessage('ready','*');
    else parent.postMessage([results.join(),a.naturalWidth,b.naturalWidth,a.src].join(' / '),'*');
});
a.addEventListener('click',function(e){
    const r=a.getBoundingClientRect();
    if(e.target!==a || r.width!==360 || r.height!==180)return;
    document.getElementById('other').scrollIntoView();
    a.addEventListener('load',function(){
        if(a.complete && a.naturalWidth===168 && a.naturalHeight===118 &&
           a.src==='REMOTE/new.svg' && document.readyState==='complete')
            parent.postMessage('clicked','*');
    });
    a.src='/skip.svg';
    a.src='/new.svg';
});
</script>"""

ICON = b"""<svg xmlns="http://www.w3.org/2000/svg" width="168" height="118">
<rect width="168" height="118" fill="#704b9e"/><circle cx="84" cy="59" r="37" fill="#ffe6b8"/></svg>"""


def main():
    build_once()
    seen = []
    headers = {}
    png = landscape()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            seen.append(self.path)
            headers[self.path] = self.headers
            code, kind = 200, "text/html"
            if self.path == "/":
                data = PARENT.replace("REMOTE", remote).encode()
            elif self.path == "/album":
                data = (ALBUM.replace("PARENT", parent).replace("REMOTE", remote)
                        .replace("ICON", base64.b64encode(ICON).decode()).encode())
            elif self.path == "/photo.png":
                data, kind = png, "image/png"
            elif self.path == "/bounce":
                data, code = b"", 302
            elif self.path == "/new.svg":
                data, kind = ICON, "image/svg+xml"
            elif self.path == "/wrong":
                data = png  # Valid bytes, wrong MIME type.
            else:
                data, code = b"", 404
            self.send_response(code)
            if code == 302:
                self.send_header("Location", parent + "/outside.png")
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def log_message(self, *args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server, \
            ThreadingHTTPServer(("127.0.0.1", 0), Handler) as child, \
            tempfile.TemporaryDirectory(dir=BUILD) as folder:
        parent = "http://10.0.2.2:%d" % server.server_port
        remote = "http://10.0.2.2:%d" % child.server_port
        for listener in (server, child):
            Thread(target=listener.serve_forever, daemon=True).start()
        vm = Guest(str(Path(folder, "album.img")), memory=768,
                   extra=["-audio", "none", "-nic", "user,model=e1000"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser " + parent + "/\n")

            def check(name, colors):
                w, h, pixels, shot, ok = mon.wait_screen(name, lambda w, h, p:
                    all(count_in(p, w, PAGE, color) > n for color, n in colors), timeout=14)
                if not ok:
                    raise SystemExit("FAIL %s %s %s" % (shot, seen, vm.serial()[-280:]))
                return w, h, pixels

            first = check("album-first", [((187, 232, 224), 10000), ((187, 224, 253), 8000),
                                         ((18, 98, 107), 9000), ((255, 191, 77), 1800)])
            if any(path in seen for path in ["/foreign.png", "/outside.png", "/ignored.png"]):
                raise SystemExit("FAIL out-of-scope request %s" % seen)
            if any(seen.count(path) != 1 for path in ["/photo.png", "/bounce", "/wrong"]):
                raise SystemExit("FAIL duplicate or missing request %s" % seen)
            photo = headers["/photo.png"]
            if (photo.get("Referer") != remote + "/album" or photo.get("Origin") or
                    "image/png" not in photo.get("Accept", "")):
                raise SystemExit("FAIL image request context")
            print("PASS child PNG, alpha, intrinsic size, load order, MIME and origin restrictions")
            left, top, right, bottom = box_of(*first, (255, 191, 77))
            mon.click((left + right)//2, (top + bottom)//2)
            check("album-second", [((216, 204, 255), 10000), ((112, 75, 158), 8000),
                                   ((153, 77, 118), 8000), ((255, 163, 100), 1800)])
            if seen.count("/new.svg") != 1 or "/skip.svg" in seen:
                raise SystemExit("FAIL coalescing replacement sources %s" % seen)
            print("PASS image hit testing, source replacement, scroll, SVG data URL and inline SVG")
        finally:
            vm.stop()
            server.shutdown()
            child.shutdown()


if __name__ == "__main__":
    main()
