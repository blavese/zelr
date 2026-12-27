"""Exercise gallery rendering, image events and reading view in a silent guest.

All content comes from a loopback server. Test the actual browser's network,
decoder, page scripts and screen together, including a failed image.
"""
from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
import struct
import tempfile
from threading import Thread
import time
import zlib

from harness import Guest, ROOT, build_once, count_in
from opencheck import box_of


def solid(rgb):
    """A tiny RGB PNG generated from test colors without image dependencies."""
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))

    header = struct.pack(">IIBBBBB", 200, 80, 8, 2, 0, 0, 0)
    rows = (b"\0" + bytes(rgb) * 200) * 80
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


PHOTO = (40, 171, 185)
PREVIEW = (178, 93, 221)
DONE = (43, 182, 106)
SCROLLED = (178, 86, 45)
PAPER = (252, 251, 248)
PAGE = b"""<!doctype html><title>Gallery</title>
<style>body{margin:0;background:#14283c}
#stage{position:relative;width:200px}#ghost{position:absolute;left:0;top:0}
#events{height:40px;background:#cc3344}
.tile{background-image:url(/tile.png);padding:10px 110px}
#gap{height:650px}#end{height:500px;background:#b2562d}</style>
<main><h1><a href="/story" onclick="return false">Open story</a></h1><div id=stage><img id=ghost src=/placeholder.png><img id=hero src=/hero.png></div>
<p><span class=tile>Preview</span></p><div id=events>Image events</div>
<img id=broken src=/absent.png><div id=gallery></div>
<div id=gap></div><div id=end>End of story</div></main>
<script>
var hero=document.getElementById('hero'), broken=document.getElementById('broken');
var seen=0;
function record(n) {
  seen |= n;
  if (seen===127) document.getElementById('events').style.background='#2bb66a';
}
if (!hero.complete && !broken.complete) record(1);
hero.onload=function(){if(this.complete && this.naturalWidth===200)record(2)};
hero.decode().then(function(){record(4)});
broken.onerror=function(){if(this.complete)record(8)};
broken.decode().catch(function(e){if(e.name==='EncodingError')record(16)});
// Canvas loaders commonly construct an Image without inserting it.
var url=URL.createObjectURL(new Blob([new Uint8Array([PNG_BYTES])],{type:'image/png'}));
var texture=new Image();
texture.onload=function(){
  if (texture.width===200 && texture.height===80) record(32);
  URL.revokeObjectURL(url);
};
texture.src=url;
texture.decode().then(function(){if(texture.naturalWidth===200)record(64)});
var gallery=document.getElementById('gallery');
for (var j=0;j<24;j++) {
  var item=document.createElement('img');
  item.src='/hero.png'; item.width=32; item.height=12; gallery.appendChild(item);
}
</script>"""


def main():
    build_once()
    requests = Counter()
    story = b"<body style='background:#c84196'><p>Next story</p></body>"
    content = PAGE.replace(b"PNG_BYTES", b",".join(str(v).encode() for v in solid(PHOTO)))
    files = {"/": content, "/story": story, "/hero.png": solid(PHOTO), "/tile.png": solid(PREVIEW),
             "/placeholder.png": solid((112, 120, 124))}

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            requests[self.path] += 1
            if self.path == "/story" and "visit=yes" not in self.headers.get("Cookie", ""):
                self.send_response(302)
                self.send_header("Location", "/story")
                self.send_header("Set-Cookie", "visit=yes; HttpOnly; Path=/story")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            data = files.get(self.path, b"")
            self.send_response(200 if data else 404)
            self.send_header("Content-Type", "text/html" if self.path in ("/", "/story") else "image/png")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def log_message(self, *args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server, tempfile.TemporaryDirectory(
            dir=os.path.join(ROOT, "build")) as folder:
        Thread(target=server.serve_forever, daemon=True).start()
        vm = Guest(os.path.join(folder, "images.img"), memory=512,
                   extra=["-nic", "user,model=e1000", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            vm.type("browser http://10.0.2.2:%d/\n" % server.server_port)

            def expect(name, checks):
                def visible(w, h, pixels):
                    return all(count_in(pixels, w, (0, 0, w, h), color) >= number
                               for color, number in checks)

                w, h, pixels, shot, ok = mon.wait_screen("images-" + name, visible, timeout=15)
                if not ok:
                    raise SystemExit("FAIL %s %s %r" % (name, shot, requests))
                print("PASS", name, flush=True)
                return w, h, pixels

            expect("photos-and-events", [(PHOTO, 14500), (DONE, 12000), (PREVIEW, 2500)])
            mon.send("sendkey pgdn", settle=0.4)
            expect("scroll", [(SCROLLED, 50000)])
            mon.send("sendkey f9", settle=0.4)
            expect("reading", [(PAPER, 150000), (PHOTO, 14500)])
            mon.send("sendkey f9", settle=0.4)
            expect("return", [(SCROLLED, 50000)])
            if requests["/"] != 1 or not 0 < requests["/hero.png"] < 25:
                raise SystemExit("FAIL repeated requests " + repr(requests))
            print("PASS reused page and repeated photo", requests)
            mon.send("sendkey f9", settle=0.4)
            screen = expect("read-again", [(PAPER, 150000), (PHOTO, 14500)])
            # The heading is directly above the first photo. Using the
            # photo avoids confusing a link with the toolbar accent color.
            left, top, _, _ = box_of(*screen, PHOTO)
            mon.click(left + 38, top - 36)
            expect("reading-link-destination", [((200, 65, 150), 120000)])
            if requests["/story"] != 2:
                raise SystemExit("FAIL expected one session redirect " + repr(requests))
            print("PASS same-address redirect after cookie setup")
        finally:
            vm.stop()
            server.shutdown()


if __name__ == "__main__":
    main()
