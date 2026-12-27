"""Drive native disclosures, focus styles and scripts in a silent Zelr guest."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
import tempfile
from threading import Thread
import time

from harness import Guest, ROOT, build_once, count_in
from opencheck import box_of


PAGE = b"""<!doctype html><style>
body{margin:15px;background:white}summary,article,section{padding:10px;width:360px}
summary{background:#2c658a}details:open summary{background:#da834a}
article{background:#efa735;height:40px}section{background:#a461a8}
@supports selector(:has(*)){body:has(input:focus) section:focus-within{background:#21a073}}input{width:230px;height:36px}
#status{width:280px;height:40px}#status.ready{background:#477f37}
</style><body>
<details id=panel><summary><b>Read more</b></summary>
<article><a href="/next">Follow this article</a></article></details>
<section id=search><input id=term required placeholder="Search"></section>
<div id=status></div><svg id=badge width="16" height="16"></svg>
<script>
panel.addEventListener('toggle',function(){
 var cls=document.getElementById('badge').className;
 cls.baseVal='expanded';
 if(cls instanceof SVGAnimatedString && cls.animVal==='expanded' &&
    document.body.matches(':has(> details > article a)') &&
    panel.open && search.matches(':has(> input:required)') &&
    search.querySelector(':scope > input:required')===term)
   document.getElementById('status').className='ready';
});
</script>"""
CLOSED, OPEN, ARTICLE = (44, 101, 138), (218, 131, 74), (239, 167, 53)
SEARCH, FOCUS, READY = (164, 97, 168), (33, 160, 115), (71, 127, 55)


def main():
    build_once()
    requests = []

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            requests.append(self.path)
            data = {"/": PAGE, "/next": b"<body style='background:#c84196'>Next article</body>"}.get(self.path, b"")
            self.send_response(200 if data else 404)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def log_message(self, *args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server, tempfile.TemporaryDirectory(
            dir=os.path.join(ROOT, "build")) as folder:
        Thread(target=server.serve_forever, daemon=True).start()
        vm = Guest(os.path.join(folder, "controls.img"), memory=512,
                   extra=["-nic", "user,model=e1000", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            vm.type("browser http://10.0.2.2:%d/\n" % server.server_port)

            def expect(name, colors, absent=()):
                def visible(w, h, pixels):
                    def count(color):
                        return count_in(pixels, w, (0, 0, w, h), color)
                    return all(count(c) > 2500 for c in colors) and all(count(c) < 10 for c in absent)

                w, h, pixels, shot, ok = mon.wait_screen("controls-" + name, visible, timeout=10)
                if not ok:
                    raise SystemExit("FAIL %s %s %r" % (name, shot, requests))
                print("PASS", name, flush=True)
                return w, h, pixels

            def click(screen, color, x, y):
                left, top, _, _ = box_of(*screen, color)
                mon.click(left + x, top + y)

            screen = expect("closed", [CLOSED, SEARCH], [ARTICLE, READY])
            click(screen, SEARCH, 64, 22)
            screen = expect("focus", [FOCUS, CLOSED], [ARTICLE])
            click(screen, CLOSED, 46, 16)
            screen = expect("opened", [OPEN, ARTICLE, READY], [CLOSED])
            click(screen, OPEN, 15, 16)
            screen = expect("collapsed", [CLOSED, READY], [ARTICLE, OPEN])
            click(screen, CLOSED, 46, 16)
            screen = expect("reopened", [OPEN, ARTICLE])
            click(screen, ARTICLE, 40, 18)
            expect("follow-link", [(200, 65, 150)])
            if requests.count("/") != 1 or requests.count("/next") != 1:
                raise SystemExit("FAIL navigation " + repr(requests))
            print("PASS toggles and focus did not reload the document")
        finally:
            vm.stop()
            server.shutdown()


if __name__ == "__main__":
    main()
