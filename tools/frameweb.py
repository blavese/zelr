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
#blocked{height:2px}#refused{height:70px}h2{font-size:24px}</style>
<h2>Independent frames</h2>
<iframe src="/inline"></iframe>
<iframe id=remote referrerpolicy="no-referrer" src="REMOTE/widget"></iframe>
<iframe id=blocked src="REMOTE/blocked"></iframe>
<div id=status>Waiting for the child documents</div>
<iframe id=refused src="REMOTE/refused"></iframe>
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

INLINE = """<!doctype html>
<style>body{margin:0;background:#d4e9fc;color:#183860;padding:12px}</style>
<link rel="stylesheet" href="/never.css">
<h2 id=label>Waiting</h2>
<script src="/never.js"></script>
<script>document.querySelector('#label').textContent='Inline document';
parent.postMessage('inline','*')</script>"""

WIDGET = """<!doctype html>
<link rel="stylesheet" href="/child.css">
<link rel="stylesheet" href="PARENT/foreign.css">
<style>
body{color:#4a2d14}
h2{margin:0;padding:12px;background:#ffebb9}</style><h2 id=reply>Waiting</h2>
<script id=first defer src="/first.js"></script>
<script defer src="PARENT/foreign.js"></script>
<script id=second defer src="/second.js"></script>
<script id=blocking src='/child.js'></script>
<script id=setup>
var fromChild=increment(0);
var sequence=[document.readyState,document.currentScript.id];
var first=document.getElementById('first');
first.addEventListener('load',function(e){
    if(e.target===first && first.defer && !first.async && first.src==='REMOTE/first.js' &&
       document.currentScript===null) sequence.push('loaded');
});
document.addEventListener('readystatechange',function(){sequence.push(document.readyState)});
document.addEventListener('DOMContentLoaded',function(){sequence.push('dom')});
var reply=document.querySelectorAll('body > h2[id=reply], .no-such-child')[0];
if (!reply || !reply.matches('h2#reply') || reply.matches('aside') ||
    reply.closest('body')!==document.body || reply.closest('#status')!==null ||
    reply!==document.getElementById('reply')) throw new Error('child query');
if (reply.parentElement!==document.body) throw new Error('missing parent');
reply.addEventListener('click',function(e){
    if(e.target===reply && e.clientX>0 && e.clientY>0){
        var attrs=reply.dataset;
        reply.setAttribute('data-click-count','0');
        if (attrs.clickCount!=='0' || Object.keys(attrs).indexOf('clickCount')===-1) return;
        attrs.clickCount=Number(attrs.clickCount)+1;
        if (reply.getAttribute('data-click-count')!=='1') return;
        delete attrs.clickCount;
        if (reply.hasAttribute('data-click-count')) return;
        reply.classList.add('ready','engaged');
        reply.classList.toggle('ready',false);
        if(!reply.classList.contains('engaged') || reply.className!=='engaged') return;
        reply.style.setProperty('color','#144133');
        reply.style.setProperty('padding','3px');
        if(reply.style.removeProperty('padding')!=='3px' ||
           reply.style.getPropertyValue('color')!=='#144133' ||
           reply.style.getPropertyValue('background-color')!=='') return;
        var children=reply.children, nodes=reply.childNodes, old=reply.firstChild;
        var label=document.createElement('span');
        label.append('Remote document',document.createTextNode(' clicked'));
        reply.insertBefore(label,old);
        reply.insertBefore(label,label);
        if (nodes.length!==2 || label.nextSibling!==old || children[0]!==label) return;
        reply.removeChild(old);
        if (old.isConnected || nodes.length!==1 || !document.contains(label) ||
            reply.textContent!=='Remote document clicked') return;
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
window.addEventListener('load',function(){
    var expected='loading,setup,interactive,first,interactive,loaded,second,dom,complete';
    if(document.currentScript!==null || sequence.join()!==expected || !blockOK)
        parent.postMessage('bad','PARENT');
    else parent.postMessage('ready','PARENT');
});
</script>"""


def main():
    build_once()
    seen = []
    headers = {}

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            seen.append(self.path)
            headers[self.path] = self.headers
            if self.path not in ("/", "/inline", "/widget", "/blocked", "/refused", "/child.js", "/child.css",
                                  "/first.js", "/second.js"):
                self.send_error(404)
                return
            if self.path == "/":
                html = PARENT.replace("REMOTE", remote)
            elif self.path == "/inline":
                html = INLINE
            elif self.path == "/child.css":
                html = ("body{margin:0;background:#f2debc;padding:12px}h2{background:#000}"
                        "h2.engaged{background:#d3f1dd}")
            elif self.path == "/child.js":
                html = ("var blockOK=document.readyState==='loading' && document.currentScript.id==='blocking';"
                        "function increment(n){return n+1}")
            elif self.path == "/first.js":
                html = "sequence.push(document.currentScript.id,document.readyState)"
            elif self.path == "/second.js":
                html = "sequence.push(document.currentScript.id)"
            elif self.path == "/widget":
                html = WIDGET.replace("PARENT", parent).replace("REMOTE", remote)
            else:
                html = "<script>parent.postMessage('bad','*')</script>"
            data = html.encode()
            self.send_response(403 if self.path == "/refused" else 200)
            if self.path == "/inline":
                self.send_header("Content-Security-Policy",
                                 "default-src 'self'; script-src 'unsafe-inline' 'unsafe-eval'; "
                                 "style-src 'unsafe-inline'; object-src 'none'")
            if self.path == "/widget":
                self.send_header("Content-Security-Policy", "frame-ancestors *")
            if self.path == "/blocked":
                self.send_header("X-Frame-Options", "DENY")
            mime = {"/child.css": "text/css", "/child.js": "text/javascript",
                    "/first.js": "text/javascript", "/second.js": "text/javascript"}
            self.send_header("Content-Type", mime.get(self.path, "text/html"))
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
                        count_in(px, w, PAGE, (242, 222, 188)) > 26000 and
                        count_in(px, w, PAGE, (242, 245, 249)) > 11000 and
                        count_in(px, w, PAGE, (87, 107, 134)) > 20 and
                        seen.count("/inline") == 1 and "/never.css" not in seen and "/never.js" not in seen and
                        seen.count("/blocked") == 1 and seen.count("/refused") == 1 and
                        seen.count("/child.js") == 1 and
                        seen.count("/child.css") == 1 and "/foreign.css" not in seen and
                        "/foreign.js" not in seen and seen.count("/first.js") == 1 and
                        seen.count("/second.js") == 1 and
                        seen.index("/child.css") < seen.index("/child.js"))

            *_, shot, ready = mon.wait_screen("frame-documents", check, timeout=20)
            time.sleep(.7)
            w, h, px, shot = mon.screen("frame-documents")
            if not ready or not check(w, h, px):
                raise SystemExit("FAIL frame paint or messaging %s %s %s" %
                                 (seen, shot, vm.serial()[-480:]))
            if (headers["/widget"].get("Referer") or headers["/widget"].get("Origin") or
                    not headers["/widget"].get("Accept", "").startswith("text/html") or
                    headers["/child.css"].get("Referer") != remote + "/widget" or
                    headers["/child.js"].get("Referer") != remote + "/widget" or
                    headers["/child.js"].get("Origin") or
                    headers["/blocked"].get("Referer") != parent + "/"):
                raise SystemExit("FAIL navigation or child resource request context")
            print("PASS four network frames, isolated inline policy and blocked external files")
            print("PASS navigation referrer policy, child resource context and HTTP failure panel")
            hit = box_of(w, h, px, (255, 235, 185))
            if not hit:
                raise SystemExit("FAIL missing frame target")
            mon.click(hit[0]+20, hit[1]+20)
            *_, shot, ready = mon.wait_screen("frame-click", lambda w, h, p:
                count_in(p, w, PAGE, (36, 86, 143)) > 9000 and
                count_in(p, w, PAGE, (211, 241, 221)) > 9000, timeout=6)
            if not ready:
                raise SystemExit("FAIL child click %s" % shot)
            print("PASS iframe isolation, deferred scripts, ready events, stylesheet order, live dataset and child changes on click")
        finally:
            vm.stop()
            server.shutdown()
            child.shutdown()


if __name__ == "__main__":
    main()
