"""Verify live browser tabs and same-document history in a silent guest.

The HTTP server is loopback-only. A second request cannot masquerade as a
successful restore, even if it would draw the same pixels.
"""
from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
import sys
import tempfile
from threading import Thread
import time

from harness import Guest, ROOT, build_once, count_in
from opencheck import SCREEN, box_of


MAIN = b"""<!doctype html><title>live tab</title>
<style>body{margin:0;background:#182430}
a,input,div{display:block;margin:20px;height:74px;width:380px}
#more{background:#30c070}#go{background:#c070c0}#check{background:#4080c0}
#gap{height:1100px}#part{background:#e0c020;height:440px}</style>
<input id="entry"><a id="more" href="/other">Other tab</a>
<a id="go" href="#part">Jump within page</a>
<div id="check">Change route</div><div id="gap"></div><div id="part">Section</div>
<script>
var hits = 0, field = document.getElementById('entry');
document.getElementById('check').addEventListener('click',function(){
  if(field.value !== 'kept' || ++hits !== 1) return;
  history.pushState({n:hits},'', '/view');
  document.body.style.background='#0099bb';
});
window.addEventListener('popstate',function(e){
  document.body.style.background=e.state && e.state.n===1 ? '#9060e0' : '#d07040';
});
window.addEventListener('hashchange',function(){
  if(location.hash==='#part') document.getElementById('part').style.background='#70b040';
});
</script>"""
OTHER = b"""<!doctype html><title>second tab</title>
<body style="background:#3050e0;min-height:800px">Other tab</body>"""


def main():
    build_once()
    requests = Counter()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            requests[self.path] += 1
            body = {"/first": MAIN, "/other": OTHER}.get(self.path, b"")
            self.send_response(200 if body else 404)
            self.send_header("Content-Type", "text/html")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server, tempfile.TemporaryDirectory(
            dir=os.path.join(ROOT, "build")) as folder:
        Thread(target=server.serve_forever, daemon=True).start()
        vm = Guest(os.path.join(folder, "tabs.img"), memory=384,
                   extra=["-nic", "user,model=e1000", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            vm.type("browser http://10.0.2.2:%d/first\n" % server.server_port)

            def box(label, rgb):
                w, h, px, shot, ok = mon.wait_screen("live-" + label,
                    lambda w, h, px: count_in(px, w, SCREEN, rgb) > 11000, timeout=12)
                if not ok:
                    print(vm.tail()[-450:], requests)
                    raise SystemExit("FAIL " + label + " " + shot)
                print("PASS", label, flush=True)
                return box_of(w, h, px, rgb)

            def key(k):
                mon.send("sendkey " + k, settle=0.55)

            def click(b, button=1):
                x, y, right, bottom = b
                mon.click((x+right)//2, (y+bottom)//2, button=button)

            other = box("first", (48, 192, 112))
            mon.click(other[0]+60, other[1]-55)
            vm.type("kept")
            click(other, button=4)
            time.sleep(0.5)
            key("ctrl-2")
            box("second", (48, 80, 224))
            key("ctrl-1")
            click(box("resume", (64, 128, 192)))
            box("preserved-input-and-pushState", (0, 153, 187))
            key("left")
            box("local-back", (208, 112, 64))
            key("right")
            box("local-forward-and-state", (144, 96, 224))
            click(box("anchor", (192, 112, 192)))
            box("scroll-and-hashchange", (112, 176, 64))
            key("ctrl-tab")
            box("return-second", (48, 80, 224))
            key("ctrl-w")
            box("preserved-scroll", (112, 176, 64))
            key("left")
            box("anchor-back", (192, 112, 192))
            if requests["/first"] != 1 or requests["/other"] != 1 or requests["/view"]:
                raise SystemExit("FAIL unexpected navigation " + repr(requests))
            print("PASS one request per document", requests)
            if "--stress" in sys.argv:
                for i in range(2, 9):
                    key("ctrl-t")
                    key("ctrl-l")
                    vm.type("http://10.0.2.2:%d/other\n" % server.server_port)
                    box("loaded-%d" % i, (48, 80, 224))
                key("ctrl-1")
                box("first-of-eight", (192, 112, 192))
                key("ctrl-9")
                for _ in range(7):
                    key("ctrl-w")
                box("first-after-close", (192, 112, 192))
                if requests["/first"] != 1 or requests["/other"] != 8 or requests["/view"]:
                    raise SystemExit("FAIL reloaded a tab " + repr(requests))
                print("PASS eight live tabs and close", requests)
        finally:
            vm.stop()
            server.shutdown()


if __name__ == "__main__":
    main()
