"""Silent desktop test with a local HLS fixture longer than 64 segments."""
import http.server
import os
import re
import sys
import tempfile
import threading
import time

from harness import BUILD, Guest, build_once
from genmedia import hls_fragments
import playcheck as pc


MOVING = "--moving" in sys.argv


class Recording(pc.Handler):
    """Non-zero media sequence and a new initialization file after segment 64."""
    edge = 4

    def do_GET(self):
        if MOVING and self.path == "/live/index.m3u8":
            # A redirected address may expire. Each refresh must use the
            # original playlist and resolve segments at the new location.
            pc.ASKED[self.path] = pc.ASKED.get(self.path, 0)+1
            self.send_response(302)
            self.send_header("Location", "/window/%d/index.m3u8" % self.edge)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if MOVING and self.path.startswith("/window/%d/" % self.edge) and not self.path.endswith(".m3u8"):
            self.path = "/live/" + self.path.rsplit("/", 1)[1]
        if self.path == ("/window/%d/index.m3u8" % self.edge if MOVING else "/live/index.m3u8"):
            body = pc.playlist(self.seconds).replace(b"MEDIA-SEQUENCE:0", b"MEDIA-SEQUENCE:500")
            body = body.replace(b"seg63.m4s\n", b'seg63.m4s\n#EXT-X-MAP:URI="second.mp4"\n')
            if MOVING:
                # Slide while paused. A plain resume would request the
                # oldest available segment, Go live must take the last two.
                header = body.split(b"#EXTINF:", 1)[0]
                parts = body.split(b"#EXTINF:")[1:]
                edge = self.edge
                body = header.replace(b"SEQUENCE:500", b"SEQUENCE:%d" % (500+edge-4))
                body += b"".join(b"#EXTINF:"+part for part in parts[edge-4:edge])
                body = body.replace(b"#EXT-X-ENDLIST\n", b"")
            kind = "application/vnd.apple.mpegurl"
        elif self.path == "/live/second.mp4":
            body, kind = self.init, "video/mp4"
        else:
            return super().do_GET()
        pc.ASKED[self.path] = pc.ASKED.get(self.path, 0)+1
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def main():
    build_once()
    pc.SEGMENTS = 72
    pc.FMP4 = True
    pc.Handler.init, pc.Handler.segs, pc.Handler.seconds, _ = hls_fragments(segments=pc.SEGMENTS)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Recording)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    page = "http://10.0.2.2:%d/watch.html" % server.server_address[1]
    try:
        with tempfile.TemporaryDirectory(dir=BUILD) as folder:
            wav = os.path.join(folder, "controls.wav")
            vm = Guest(os.path.join(folder, "controls.img"), memory=256, machine="q35",
                       extra=["-audiodev", "wav,id=a0,path="+wav.replace("\\", "/"),
                              "-device", "intel-hda", "-device", "hda-output,audiodev=a0",
                              "-nic", "user,model=e1000"])
            try:
                vm.wait_boot()
                vm.run("dhcp", timeout=25)
                vm.type("desktop\n")
                mon = vm.monitor()
                time.sleep(3)
                vm.type("browser "+page+"\n")
                if not vm.wait_serial("browser: "+page+" -- watch", timeout=35):
                    raise SystemExit("FAIL local page")
                mon.click((pc.PAGE[0]+pc.PAGE[2])//2, (pc.PAGE[1]+pc.PAGE[3])//2)

                def expect(label, condition, timeout=14):
                    end = time.time()+timeout
                    while time.time() < end:
                        if condition():
                            print("PASS", label, flush=True)
                            return
                        time.sleep(0.15)
                    mon.screen("playcontrols-failed")
                    raise SystemExit("FAIL "+label+"\n"+vm.serial()[-600:])

                def seek(key, index):
                    mark = len(vm.serial())
                    mon.send("sendkey "+key, settle=0.35)
                    expect("seek "+key, lambda: "play: seek to segment %d" % index in vm.serial()[mark:])

                expect("first segments", lambda: "/live/seg2.m4s" in pc.ASKED)
                if MOVING:
                    time.sleep(0.8)
                mon.send("sendkey spc", settle=0.4)
                expect("pause", lambda: "play: paused" in vm.serial())
                before = pc.ASKED.copy()
                time.sleep(1.2)
                if before != pc.ASKED:
                    raise SystemExit("FAIL paused stream kept fetching")
                mon.click(330, 524)
                expect("mute button", lambda: "play: muted" in vm.serial())
                if MOVING:
                    time.sleep(1.3)  # leave a measurable pause after the first tone
                    Recording.edge = 18
                    mon.click(490, 524)
                    expect("Go live from pause", lambda: "/live/seg16.m4s" in pc.ASKED)
                    mon.send("sendkey m", settle=1)
                    mon.send("sendkey spc", settle=0.5)
                    expect("second pause", lambda: vm.serial().count("play: paused") == 2)
                    Recording.edge = 50
                    mon.send("sendkey end", settle=0.5)
                    expect("End joins the new live edge", lambda: "/live/seg48.m4s" in pc.ASKED)
                    if any("/live/seg%d.m4s" % i in pc.ASKED for i in (0, 1, 14, 15, 46, 47)):
                        raise SystemExit("FAIL old segments fetched")
                    expect("playlist redirects refreshed", lambda: all(
                        "/window/%d/index.m3u8" % edge in pc.ASKED for edge in (4, 18, 50)))
                    expect("live playback resumed twice",
                           lambda: vm.serial().count("play: returning to live") == 2)
                    seek("home", 0)
                    expect("rewind in moving window", lambda: "/live/seg46.m4s" in pc.ASKED)
                else:
                    mon.send("sendkey spc", settle=0.8)
                    expect("resume", lambda: vm.serial().count("play: playing") >= 2)
                    time.sleep(1.2)
                    mon.send("sendkey m", settle=1)
                    expect("unmute", lambda: "play: unmuted" in vm.serial())
                    seek("5", 36)
                    expect("midpoint fetched", lambda: "/live/seg36.m4s" in pc.ASKED)
                    mark = len(vm.serial())
                    mon.click(836, 538)
                    expect("timeline beyond segment 64",
                           lambda: re.search(r"play: seek to segment (6[5-9]|7[01])\b", vm.serial()[mark:]))
                    expect("new initialization file", lambda: pc.ASKED.get("/live/second.mp4") == 1)
                    seek("home", 0)
                    expect("rewind", lambda: pc.ASKED.get("/live/seg0.m4s", 0) == 2)
                    expect("original initialization restored", lambda: pc.ASKED.get("/live/init.mp4") == 2)
                    seek("end", 71)
                    expect("last segment", lambda: "/live/seg71.m4s" in pc.ASKED)
                    expect("finished", lambda: "play: the stream has ended" in vm.serial())
                    mon.send("sendkey spc", settle=0.5)
                    expect("replay", lambda: pc.ASKED.get("/live/seg0.m4s", 0) == 3)
                    if pc.ASKED.get("/live/index.m3u8") != 1:
                        raise SystemExit("FAIL redundant manifest fetch")
                time.sleep(1.2)
                try:
                    mon.send("quit", settle=0.5)
                except (ConnectionError, EOFError):
                    pass  # QEMU closes its monitor as it exits.
                time.sleep(0.6)
            finally:
                vm.stop()
            rate, left, right = pc.read_stereo(wav)
            for channel, tone in [(left, 440), (right, 660)]:
                found = pc.stretches(channel, rate)
                if not found or found[2] < rate or not pc.close_to(pc.pitch_of(channel, rate), tone, 0.03):
                    raise SystemExit("FAIL expected stereo tone and deliberate silence")
            print("PASS stereo and quiet interval")
    finally:
        server.shutdown()
        server.server_close()


if __name__ == "__main__":
    main()
