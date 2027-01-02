"""Drive nested, same-origin HTML previews and navigation using two loopback origins."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Thread
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, Guest, build_once, count_in
from opencheck import box_of


TOP = """<!doctype html><title>Reading cards</title><style>
body{margin:16px;color:#15345a;background:white;font-size:16px}
h1{font-size:23px;margin:0 0 12px}
iframe{display:block;width:645px;height:234px;border:0;margin-bottom:12px}
</style><h1>Reading cards</h1>
<iframe src="/desk/index.htm"></iframe>
<iframe src="/shelf/index.htm"></iframe>"""

CSS = """<!doctype html><style>
body{margin:0;padding:10px;color:#15345a;background:#e0ecfa;font-size:16px}
iframe{display:block;width:840px;max-width:590px;height:26px;min-height:58px;border:0;margin:4px 0}
</style>"""

DESK = CSS + """<body>Chapter one, chapter two and a protected card
<iframe srcdoc="<body style='background:#e2c8f6;padding:10px'>Chapter one. Inline text</body>"></iframe>
<iframe referrerpolicy="no-referrer" src="note.htm"></iframe>
<iframe src="locked.htm"></iframe>
<iframe hidden srcdoc="" src="fallback.htm"></iframe>
<iframe hidden sandbox src="sandbox.htm"></iframe>
<iframe hidden src="REMOTE/remote.htm"></iframe></body>"""

SHELF = CSS + """<body>Chapter three, a restricted card and a download
<iframe src="note.htm"></iframe>
<iframe src="policy.htm"></iframe>
<iframe src="file.htm"></iframe></body>"""

NOTE = """<!doctype html><style>body{margin:0;padding:0}section{height:58px;padding:10px;background:#a7e8c2}
aside{height:64px;padding:10px;background:#f8c691}</style>
<body><section>Chapter two. Text from another page</section>
<aside>End of chapter two</aside>
<script src='/never.js'></script><iframe src='/never.htm'></iframe></body>"""
NEXT = """<!doctype html><body style="background:#a1dcfc;padding:10px">Chapter three. A second document</body>"""
LOCKED = """<!doctype html><body style="background:#e65d40">Unavailable</body>"""


EDIT = """<!doctype html><title>Reading by chapter</title><style>
body{margin:22px;color:#15345a;background:white;font-size:18px}
iframe{width:620px;height:260px;border:none}div{padding:14px;background:#f8ddb4}
</style><div id=report>Waiting for the reader</div><iframe src="/edit/index.htm"></iframe>
<script>
window.addEventListener('message',function(e){
    if(e.origin!==location.origin)return;
    var status=document.getElementById('report');
    if(e.data==='one'){status.textContent='Chapter one loaded';status.style.background='#bfe0b0'}
    if(e.data==='two'){status.textContent='Chapter two loaded';status.style.background='#a8d3f9'}
});
</script>"""

READER = CSS + """<body><div id=change style="background:#ffc7a0;padding:10px">Next chapter</div>
<iframe id=page src="one.htm"></iframe>
<script>
var count=0, page=document.getElementById('page');
page.addEventListener('load',function(){
    count++;
    parent.postMessage(count===1?'one':'two','*');
});
document.getElementById('change').onclick=function(){
    page.src='two.htm';
    page.src='two.htm';
};
</script>"""


INLINE = """<!doctype html><title>Inline readers</title>
<style>body{margin:22px;color:#19314c;font-size:18px}iframe{display:block;width:590px;height:96px;margin:10px 0 20px;border:none}</style>
<body>Reader from an inline document
<iframe srcdoc="<iframe width=550 height=84 src='note.htm'></iframe>"></iframe>
Reader created by a script
<iframe id=written></iframe>
<iframe hidden sandbox srcdoc="<iframe src='opaque.htm'></iframe>"></iframe>
<iframe hidden srcdoc="<base href='/jump/'><iframe src='other.htm'></iframe>"></iframe>
<iframe hidden srcdoc="<iframe src='REMOTE/elsewhere.htm'></iframe>"></iframe>
<script>
var d=document.getElementById('written').contentWindow.document;
d.open();
d.write('<iframe width=550 height=84 src="again.htm"></iframe>');
d.close();
</script>"""


POLICY = "frame-ancestors 'self'; object-src 'none'; base-uri 'self'"
PANELS = {
    "block": ("frame-ancestors 'none'; object-src 'none'", ""),
    "other": ("frame-ancestors 'self'; object-src 'self'", ""),
    "extra": (POLICY, ""),
    "twice": (POLICY + "; base-uri 'self'", ""),
    "base": (POLICY, "<base href='/different/'>"),
    "embed": (POLICY, "<embed src='/never.htm'>"),
    "obj": (POLICY, "<object data='/never.htm'></object>"),
    "allow": (POLICY, ""),
}


def main():
    build_once()
    data = {"/": TOP, "/desk/index.htm": DESK, "/shelf/index.htm": SHELF,
            "/desk/note.htm": NOTE, "/shelf/note.htm": NEXT,
            "/desk/locked.htm": LOCKED, "/shelf/policy.htm": LOCKED,
            "/shelf/file.htm": LOCKED}
    data.update({"/edit.htm": EDIT, "/edit/index.htm": READER,
                 "/edit/one.htm": NEXT.replace("Chapter three. A second document", "Chapter one. Welcome"),
                 "/edit/two.htm": NOTE})
    initial = {p for p in data if not p.startswith("/edit")}
    seen = []
    headers = {}

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            seen.append(self.path)
            headers[self.path] = self.headers
            body = data.get(self.path, "").replace("REMOTE", remote).encode()
            self.send_response(200 if self.path in data else 404)
            if self.path.endswith("/locked.htm"):
                self.send_header("X-Frame-Options", "DENY")
            if self.path.endswith("/policy.htm"):
                self.send_header("Content-Security-Policy", "frame-ancestors 'none'")
            if self.path == "/local/index.htm":
                self.send_header("Content-Security-Policy", "frame-ancestors 'none'")
            if self.path == "/local/again.htm":
                self.send_header("Content-Security-Policy", "frame-ancestors 'self'")
            if self.path.endswith("/file.htm"):
                self.send_header("Content-Disposition", "attachment")
            if self.path.endswith("/two.htm"):
                self.send_header("X-Frame-Options", "SAMEORIGIN")
            if self.path.startswith("/test/"):
                self.send_header("Content-Security-Policy", PANELS[self.path[6:]][0])
                if self.path == "/test/allow":
                    self.send_header("Content-Security-Policy", "object-src 'none'; base-uri 'self'")
                if self.path == "/test/extra":
                    self.send_header("Content-Security-Policy", "frame-ancestors 'none'")
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server, \
            ThreadingHTTPServer(("127.0.0.1", 0), Handler) as other, \
            tempfile.TemporaryDirectory(dir=BUILD) as folder:
        parent = "http://10.0.2.2:%d" % server.server_port
        remote = "http://10.0.2.2:%d" % other.server_port
        for listener in (server, other):
            Thread(target=listener.serve_forever, daemon=True).start()
        vm = Guest(str(Path(folder, "story.img")), memory=768,
                   extra=["-audio", "none", "-nic", "user,model=e1000"])
        try:
            vm.wait_boot(timeout=24)
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            time.sleep(4)
            mon = vm.monitor()
            mon.move_to(15, 15)
            vm.type("browser " + parent + "/\n")
            lilac, mint, sky = (226, 200, 246), (167, 232, 194), (161, 220, 252)
            red, gold = (230, 93, 64), (248, 198, 145)

            def ready(w, h, pixels):
                return (initial.issubset(seen) and
                        all(count_in(pixels, w, PAGE, color) > 6000 for color in (lilac, mint, sky)))

            mon.wait_screen("shelf-ready", ready, timeout=16)
            time.sleep(.7)
            w, h, pixels, path = mon.screen("shelf-ready")
            # Each unavailable page has its own notice. At the declared
            # height of 26 pixels these panels would be too short to draw.
            assert count_in(pixels, w, PAGE, (242, 245, 249)) > 68000, path
            assert ready(w, h, pixels) and count_in(pixels, w, PAGE, red) == 0, path
            assert sorted(seen) == sorted(initial)
            print("PASS two relative paths, one inline card, blocked embeds, no further resource requests")
            assert not headers["/desk/note.htm"].get("Referer")
            assert headers["/shelf/note.htm"].get("Referer") == parent + "/shelf/index.htm"
            assert headers["/shelf/note.htm"].get("Accept", "").startswith("text/html")
            print("PASS nested navigation requests use the containing document and referrer policy")
            x, y, _, _ = box_of(w, h, pixels, mint)
            mon.move_to(x+100, y+15)
            mon.send("mouse_move 0 0 1", settle=.35)
            w, h, p, path, ok = mon.wait_screen("shelf-next", lambda w,h,p:
                count_in(p, w, PAGE, gold) > 6000, timeout=6)
            assert ok and count_in(p, w, PAGE, sky) > 6000 and sorted(seen) == sorted(initial), path
            print("PASS scrolling one card preserves the next and makes no more requests")

            mon.send("sendkey ctrl-l", settle=.3)
            vm.type(parent + "/edit.htm\n")
            w, h, p, path, ok = mon.wait_screen("reader-one", lambda w,h,p:
                count_in(p, w, PAGE, (191, 224, 176)) > 5000 and
                count_in(p, w, PAGE, sky) > 5000, timeout=14)
            assert ok, (path, seen)
            x, y, _, _ = box_of(w, h, p, (255, 199, 160))
            mon.click(x+25, y+14)
            mon.move_to(15, 15)
            w, h, p, path, ok = mon.wait_screen("reader-two", lambda w,h,p:
                count_in(p, w, PAGE, (168, 211, 249)) > 5000 and
                count_in(p, w, PAGE, mint) > 5000, timeout=12)
            assert ok and count_in(p, w, PAGE, sky) == 0, (path, seen)
            assert sorted(seen) == sorted(data), seen
            print("PASS changing src replaces the child once and signals each navigation")

            data.update({"/local/index.htm": INLINE, "/local/note.htm": NOTE,
                         "/local/again.htm": NEXT})
            mon.send("sendkey ctrl-l", settle=.3)
            vm.type(parent + "/local/index.htm\n")
            w, h, p, path, ok = mon.wait_screen("inline-readers", lambda w,h,p:
                count_in(p, w, PAGE, mint) > 5000 and count_in(p, w, PAGE, sky) > 5000, timeout=12)
            assert ok and sorted(seen) == sorted(data), (path, seen)
            assert not headers["/local/note.htm"].get("Referer")
            assert not headers["/local/again.htm"].get("Referer")
            print("PASS written and srcdoc readers inherit a safe base without sending a referrer")
            # Exercise both header and markup checks. Only the last
            # response is both permitted and free of disabled elements.
            data["/restricted.htm"] = ("<!doctype html><title>Policy</title><body>"
                "<iframe width=680 height=438 srcdoc=\"<style>body{margin:0}"
                "iframe{height:47px;width:480px;display:block;border:0}</style>"
                + "".join("<iframe src='/test/" + k + "'></iframe>" for k in PANELS)
                + "\"></iframe>")
            for key, (_, tag) in PANELS.items():
                data["/test/" + key] = NEXT if key == "allow" else LOCKED + tag
            mon.send("sendkey ctrl-l", settle=.3)
            vm.type(parent + "/restricted.htm\n")
            w, h, p, path, ok = mon.wait_screen("policy-panels", lambda w,h,p:
                "/test/allow" in seen and count_in(p, w, PAGE, sky) > 2000, timeout=16)
            assert ok and sorted(seen) == sorted(data), (path, seen)
            assert count_in(p, w, PAGE, red) == 0, path
            print("PASS passive preview policy, blocked elements and no object requests")
        finally:
            vm.stop()
            server.shutdown()
            other.shutdown()


if __name__ == "__main__":
    main()
