"""Exercise frame navigation and rendering using two loopback origins."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import tempfile
from threading import Thread
import time

from harness import Guest, BUILD, build_once, count_in
from browsercheck import PAGE
from opencheck import box_of


PARENT = """<!doctype html><title>Embedded documents</title>
<style>body{margin:18px;background:#f4f6fa;color:#25344e}
iframe{display:block;width:540px;height:116px;margin-bottom:14px}
#status{padding:14px;background:#b3465b;color:white}
#blocked{height:2px}h2{font-size:24px}</style>
<h2>Independent frames</h2>
<iframe srcdoc="&lt;style>body{margin:0;background:#d4e9fc;color:#183860;padding:12px}&lt;/style>&lt;h2 id='label'>Pending&lt;/h2>&lt;script>document.querySelector('#label').textContent='Inline document';parent.postMessage('inline','*')&lt;/script>"></iframe>
<iframe id=remote src="REMOTE/widget"></iframe>
<iframe id=blocked src="REMOTE/blocked"></iframe>
<div id=status>Waiting for the child documents</div>
<script>
var remote=document.getElementById('remote'), a=false, b=false, bad=false, clicked=false;
remote.onclick=function(){bad=true};
window.addEventListener('message',function(e){
    if(e.data==='bad') bad=true;
    if(e.data==='inline' && e.origin===location.origin) a=true;
    if(e.origin==='REMOTE' && e.source===remote.contentWindow) {
        if(e.data==='clicked') clicked=true;
        if(e.data==='ready'){
            e.source.postMessage('wrong','https://wrong.test');
            e.source.postMessage({number:41}, e.origin);
        }
        if(e.data.answer===42 && remote.contentDocument===null && typeof fromChild==='undefined') b=true;
    }
    var panel=document.getElementById('status');
    if(a && b && !bad){
        panel.style.background='#287362';
        panel.textContent='Messages exchanged across two origins';
    }
    if(clicked && a && b) {
        panel.style.background='#24568f';
        panel.textContent='The embedded page handled the click';
    }
    if(bad) panel.style.background='#ba2d44';
});
</script>"""

WIDGET = """<!doctype html><style>
body{margin:0;background:#f2debc;color:#4a2d14;padding:12px}
h2{margin:0;padding:12px;background:#ffebb9}</style><h2 id=reply>Waiting</h2>
<script src='/child.js'></script>
<script>
var fromChild=increment(0);
var reply=document.getElementById('reply');
reply.addEventListener('click',function(e){
    if(e.target===reply && e.clientX>0 && e.clientY>0){
        reply.textContent='Remote document clicked';
        parent.postMessage('clicked','PARENT');
    }
});
addEventListener('message',function(e){
    if(e.data==='wrong') parent.postMessage('bad','*');
    if(e.origin==='PARENT' && e.source===parent && e.data.number===41){
        document.getElementById('reply').textContent='Remote document';
        parent.postMessage({answer:increment(e.data.number)},e.origin);
    }
});
parent.postMessage('ready','PARENT');
</script>"""


def main():
    build_once()
    seen = []

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            seen.append(self.path)
            if self.path not in ("/", "/widget", "/blocked", "/child.js"):
                self.send_error(404)
                return
            if self.path == "/":
                html = PARENT.replace("REMOTE", remote)
            elif self.path == "/child.js":
                html = "function increment(n){return n+1}"
            elif self.path == "/widget":
                html = WIDGET.replace("PARENT", parent)
            else:
                html = "<script>parent.postMessage('bad','*')</script>"
            data = html.encode()
            self.send_response(200)
            if self.path == "/blocked":
                self.send_header("X-Frame-Options", "DENY")
            self.send_header("Content-Type", "text/javascript" if self.path == "/child.js" else "text/html")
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
        vm = Guest(str(Path(folder, "frames.img")), memory=768,
                   extra=["-audio", "none", "-nic", "user,model=e1000"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            time.sleep(4)
            mon = vm.monitor()
            mon.move_to(15, 15)
            vm.type("browser " + parent + "/\n")

            def check(w, h, px):
                return (count_in(px, w, PAGE, (40, 115, 98)) > 9000 and
                        count_in(px, w, PAGE, (212, 233, 252)) > 26000 and
                        count_in(px, w, PAGE, (242, 222, 188)) > 26000 and "/blocked" in seen and seen.count("/child.js") == 1)

            *_, shot, ready = mon.wait_screen("frame-documents", check, timeout=20)
            time.sleep(.7)
            w, h, px, shot = mon.screen("frame-documents")
            if not ready or not check(w, h, px):
                raise SystemExit("FAIL frame paint or messaging %s %s %s" %
                                 (seen, shot, vm.serial()[-480:]))
            hit = box_of(w, h, px, (255, 235, 185))
            if not hit:
                raise SystemExit("FAIL missing frame target")
            mon.click(hit[0]+20, hit[1]+20)
            *_, shot, ready = mon.wait_screen("frame-click", lambda w, h, p:
                count_in(p, w, PAGE, (36, 86, 143)) > 9000, timeout=6)
            if not ready:
                raise SystemExit("FAIL child click %s" % shot)
            print("PASS separate frames, origin checks, blocked response, painting and child click")
        finally:
            vm.stop()
            server.shutdown()
            child.shutdown()


if __name__ == "__main__":
    main()
