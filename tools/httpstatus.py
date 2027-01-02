"""Navigate real HTTP responses without contacting a public verification service."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import tempfile
from threading import Thread
import time

from harness import BUILD, Guest, build_once, count_in
from browsercheck import PAGE


CASES = {
    "/check": (403, "This site requires browser verification"),
    "/login": (401, "HTTP 401 - Sign in"),
    "/denied": (403, "HTTP 403 - Access denied"),
    "/missing": (404, "HTTP 404 - Page not found"),
    "/gone": (410, "HTTP 410 - This page has been removed"),
    "/limit": (429, "HTTP 429 - Too many requests"),
    "/later": (503, "HTTP 503 - Server error"),
    "/ok": (200, "0 links on this page"),
}


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path not in CASES:
            self.send_error(404)
            return
        script = "document.getElementById('marker').style.background='#388871'"
        if self.path == "/check":
            # Only the page's own error handler can turn the marker green.
            # The original 403 and its status line must both survive.
            script = ("var expected = new TypeError('timer');"
                      "window.onerror = function(message, file, line, column, error) {"
                      "if (error === expected) {" + script + "} return true };"
                      "setTimeout(function(){'use strict';if (this === window) throw expected}, 0)")
        body = ("<!doctype html><title>Response %s</title>"
                "<body style='margin:0'><div id=marker style='height:96px'></div>"
                "<script>%s</script>" % (self.path, script)).encode()
        self.send_response(CASES[self.path][0])
        if self.path == "/check":
            self.send_header("cF-MiTiGaTeD", "challenge")
        elif self.path == "/denied":
            self.send_header("cf-mitigated", "other")
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def main():
    build_once()
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server, tempfile.TemporaryDirectory(dir=BUILD) as folder:
        Thread(target=server.serve_forever, daemon=True).start()
        vm = Guest(str(Path(folder, "http.img")), memory=512,
                   extra=["-nic", "user,model=e1000", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            for path, (_, status) in CASES.items():
                if path == "/check":
                    vm.type("browser ")
                else:
                    mon.send("sendkey ctrl-l", settle=0.3)
                url = "http://10.0.2.2:%d%s" % (server.server_port, path)
                mark = len(vm.serial())
                vm.type(url + "\n")
                if not vm.wait_serial("Response %s -- %s" % (path, status), timeout=15):
                    raise SystemExit("FAIL " + path + " " + vm.serial()[mark:][-350:])
                print("PASS", path, status, flush=True)
                if path == "/check":
                    *_, shot, ok = mon.wait_screen("challenge-script", lambda w, h, px:
                        count_in(px, w, PAGE, (56, 136, 113)) > 10000, timeout=12)
                    if not ok:
                        raise SystemExit("FAIL verification page did not receive its timer error " + shot)
        finally:
            vm.stop()
            server.shutdown()


if __name__ == "__main__":
    main()
