"""A page should become readable before a slow external script returns."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
import tempfile
from threading import Event, Thread
import time

from harness import Guest, ROOT, build_once, count_in
from browsercheck import PAGE


def main():
    build_once()
    waiting, release = Event(), Event()
    html = (b"<title>First paint</title><body style='background:#6f91ce'>"
            b"<h1>Testing a delayed script</h1>" + b"<p>Readable before scripts finish.</p>"*65
            + b"<script></script>"*3 + b"<script src='/late.js'></script>")

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == "/":
                self.send_response(302)
                self.send_header("Location", "/article")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            if self.path == "/late.js":
                waiting.set()
                release.wait(18)
                data = b"document.body.style.backgroundColor='#58cca4';"
                mime = "application/javascript"
            elif self.path == "/article":
                data, mime = html, "text/html"
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", mime)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def log_message(self, *args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server, tempfile.TemporaryDirectory(
            dir=os.path.join(ROOT, "build")) as folder:
        Thread(target=server.serve_forever, daemon=True).start()
        vm = Guest(os.path.join(folder, "first.img"), memory=512,
                   extra=["-nic", "user,model=e1000", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            vm.type("browser http://10.0.2.2:%d/\n" % server.server_port)
            if not waiting.wait(20):
                raise SystemExit("FAIL external script was never requested")
            for name, color in [("styled", (111, 145, 206)), ("interactive", (88, 204, 164))]:
                _, _, _, shot, ok = mon.wait_screen("firstpaint-" + name,
                    lambda w, h, px: count_in(px, w, PAGE, color) > 60000, timeout=12)
                if not ok:
                    raise SystemExit("FAIL " + name + " " + shot)
                print("PASS", name, shot, flush=True)
                release.set()
        finally:
            release.set()
            vm.stop()
            server.shutdown()


if __name__ == "__main__":
    main()
