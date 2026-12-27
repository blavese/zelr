"""Scroll through a sticky section and follow its link in a silent guest."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
import tempfile
from threading import Thread
import time

from harness import Guest, ROOT, build_once, count_in
from opencheck import box_of


PAGE = b"""<!doctype html><style>
body{margin:0;color:#133254;background:white}
main{background:#eff6ff;height:1600px}
header{height:140px;background:#226884}
nav{position:sticky;top:24px;background:#f5ba41;height:50px;z-index:2}
a{display:block;padding:12px;font-size:20px}
footer{height:900px;background:#a34d84}
</style><body>
<main><header></header><nav><a href="/next">Next article</a></nav></main>
<footer></footer></body>"""
HEADER, NAV, FOOTER = (34, 104, 132), (245, 186, 65), (163, 77, 132)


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
        vm = Guest(os.path.join(folder, "sticky.img"), memory=512,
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

                w, h, pixels, shot, ok = mon.wait_screen("sticky-" + name, visible, timeout=10)
                if not ok:
                    raise SystemExit("FAIL %s %s %r" % (name, shot, requests))
                print("PASS", name, flush=True)
                return w, h, pixels

            def click(screen, color, x, y):
                left, top, _, _ = box_of(*screen, color)
                mon.click(left + x, top + y)

            screen = expect("normal", [HEADER, NAV], [FOOTER])
            start = box_of(*screen, HEADER)[1]
            if box_of(*screen, NAV)[1] != start + 140:
                raise SystemExit("FAIL sticky inset moved a bar in normal flow")
            mon.send("sendkey end", settle=0.3)
            expect("past-section", [FOOTER], [HEADER, NAV])
            mon.send("sendkey home", settle=0.3)
            expect("back-at-top", [HEADER, NAV], [FOOTER])
            mon.send("sendkey pgdn", settle=0.3)
            screen = expect("pinned", [NAV], [HEADER, FOOTER])
            if box_of(*screen, NAV)[1] != start + 24:
                raise SystemExit("FAIL sticky inset at page down")
            click(screen, NAV, 38, 20)
            expect("follow-link", [(200, 65, 150)])
            if requests.count("/") != 1 or requests.count("/next") != 1:
                raise SystemExit("FAIL navigation " + repr(requests))
            print("PASS hit area tracks the sticky link without reloading")
        finally:
            vm.stop()
            server.shutdown()


if __name__ == "__main__":
    main()
