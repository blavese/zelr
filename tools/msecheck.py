"""A page that plays a film the way the players on the web do, by Media
Source Extensions, listened to and looked at.

The page is served here, with its segments: fragmented MP4 holding the two
seconds of flat colours in userland/h264data.h (red beside blue, then green
beside yellow, ten pictures a second) and twice the second of tone in
userland/aacdata.h (440 Hz on the left, 660 Hz on the right), cut into the
initialisation segments and media segments a page appends. Its script does
what a player's does: a MediaSource given to a <video> by its blob: address,
a SourceBuffer for each stream, each segment fetched and appended in turn,
the end of the stream said, then play(). When the element says it has ended
the page goes to /mse-done with every event the element told, in order, and
what it says of itself then; that request is what this reads, so a browser
that never got there fails here rather than passing by saying nothing wrong.

Then on to a page that names a file for its <video> to play, as most pages
do: the colours and the tone in one MP4, not fragmented, its moov after its
media, served by ranges. It plays muted (so the recording is the first
page's alone), on its own once it can, and reports its events to /file-done.

jsmedia.h's events and buffers are checked in pagetest, and the pictures
against Windows' decoding there and in mediatest. This is the rest of the
road, which only a running machine has: the frames drawn in the element's
box on the screen, at the time the sound reaches them, and the sound itself
at the card.

What going wrong would look or sound like:
  no MediaSource, or no SourceBuffer    the page reports an error, or nothing
  the element's events wrong            the report differs
  frames not drawn                      the colours not seen
  frames drawn as decoded, not timed    the first pair hardly seen
  no sound, or the wrong rate           silence, or the wrong pitch

  python tools/msecheck.py [--keep]
  python tools/msecheck.py --late-seek   seek into a gap, feed sound first, then video
  python tools/msecheck.py --jump --percent [--script-load]   seek by percentage and relative time
  python tools/msecheck.py --jump [--speed]   seek with Ctrl+J and check resumed stereo output
  python tools/msecheck.py --long [--speed | --slow]   90 seconds of pictures and stereo tone
  python tools/msecheck.py --sequence [--jump]   join 45 timestamp resets in separate MSE tracks
  python tools/msecheck.py --serve PORT     (the page and segments, for the host browser)
"""
import http.server
import os
import re
import struct
import sys
import threading
import time
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import Guest, Checks, build_once, ROOT                         # noqa: E402
from soundcheck import close_to                                             # noqa: E402
from genmedia import header_array, video_units, sps_size, box, full, init_segment, fragment, muxed_file   # noqa: E402
from playcheck import ts_payloads, adts_frames, read_stereo, pitch_of, stretches, colours_seen  # noqa: E402

DISK = os.path.join(ROOT, "msecheck.%d.img" % os.getpid())
WAV = os.path.join(ROOT, "msecheck.%d.wav" % os.getpid())
AUDIO = ["-audiodev", "wav,id=a0,path=" + WAV.replace("\\", "/"),
         "-device", "intel-hda",
         "-device", "hda-output,audiodev=a0"]

# What the element tells, in order, for a page that appends everything, ends
# the stream and then plays (timeupdates folded into one).
EVENTS = ("loadstart,loadedmetadata,resize,loadeddata,canplay,canplaythrough,durationchange,"
          "play,playing,resolved,timeupdate,pause,ended")


def colour_film():
    """The colours as fragmented MP4: an initialisation segment and a media
    segment for each group of pictures (each starts with one that needs no
    other, as a player's segments do)."""
    sps, pps, units = video_units(header_array("H264D_COLOURS", "h264data.h"))
    w, h = sps_size(sps)
    avcc = bytes([1, sps[1], sps[2], sps[3], 0xFF, 0xE1]) + struct.pack(">H", len(sps)) + sps + \
        bytes([1]) + struct.pack(">H", len(pps)) + pps
    entry = box(b"avc1", b"\0" * 6, struct.pack(">H", 1), b"\0" * 16, struct.pack(">HH", w, h),
                struct.pack(">II", 0x480000, 0x480000), struct.pack(">I", 0), struct.pack(">H", 1), b"\0" * 32,
                struct.pack(">Hh", 0x18, -1), box(b"avcC", avcc))
    timescale, dur = 90000, 9000
    init = init_segment(1, timescale, b"vide", entry, w, h)
    starts = [i for i, (idr, _, _) in enumerate(units) if idr] + [len(units)]
    segs = []
    for n in range(len(starts) - 1):
        samples = []
        for i in range(starts[n], starts[n + 1]):
            idr, idx, au = units[i]
            samples.append((dur, len(au), 0x02000000 if idr else 0x01010000, (idx - i) * dur, au))
        segs.append(fragment(n + 1, 1, starts[n] * dur, samples))
    return init, segs, len(units), w, h


def tone_film():
    """Twice the second of tone, as one initialisation and two media segments."""
    frames = adts_frames(b"".join(ts_payloads(header_array("AACD_TS", "aacdata.h"))[0x0F]))
    h = frames[0]
    sfi = (h[2] >> 2) & 15
    chans = ((h[2] & 1) << 2) | (h[3] >> 6)
    rate = [96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000][sfi]
    asc = struct.pack(">H", (2 << 11) | (sfi << 7) | (chans << 3))
    dec_specific = bytes([5, len(asc)]) + asc
    dec_config = bytes([4, 13 + len(dec_specific), 0x40, 0x15, 0, 0, 0]) + struct.pack(">II", 128000, 128000) + dec_specific
    es = bytes([3, 3 + len(dec_config) + 3]) + struct.pack(">HB", 0, 0) + dec_config + bytes([6, 1, 2])
    entry = box(b"mp4a", b"\0" * 6, struct.pack(">H", 1), b"\0" * 8, struct.pack(">HHHH", chans, 16, 0, 0),
                struct.pack(">I", rate << 16), full(b"esds", 0, 0, es))
    init = init_segment(2, rate, b"soun", entry)
    raw = [f[7:] for f in frames]
    segs = []
    for n in range(2):
        samples = [(1024, len(a), 0x02000000, 0, a) for a in raw]
        segs.append(fragment(n + 1, 2, n * len(raw) * 1024, samples))
    return init, segs, 2 * len(raw) * 1024 / float(rate)


PAGE = """<!doctype html><html><head><title>film</title><style>
body{margin:0;background:#101010}
video{display:block;width:640px;height:352px;margin:8px}
#over{position:absolute;left:40px;top:40px;width:96px;height:48px;background:#ff00ff}
</style></head><body><video id=v></video><div id=over></div><script>
var v = document.getElementById('v'), log = [], ms = new MediaSource();
['loadstart','durationchange','loadedmetadata','loadeddata','canplay','canplaythrough','play','playing',
 'waiting','seeking','seeked','timeupdate','pause','ended','resize','error','emptied','abort'].forEach(function (e) {
  v.addEventListener(e, function () { if (e !== 'timeupdate' || log[log.length - 1] !== 'timeupdate') log.push(e); });
});
function get(u) { return fetch(u).then(function (r) { return r.arrayBuffer(); }); }
function append(sb, u) {
  return get(u).then(function (b) { return new Promise(function (ok) {
    sb.addEventListener('updateend', function f() { sb.removeEventListener('updateend', f); ok(); });
    sb.appendBuffer(b);
  }); });
}
function report(what) { location.href = '/mse-done?' + encodeURIComponent(what); }
ms.addEventListener('sourceopen', function () {
  var vb = ms.addSourceBuffer('video/mp4; codecs="%(VCODEC)s"');
  var ab = ms.addSourceBuffer('audio/mp4; codecs="mp4a.40.2"');
  var chain = append(vb, '/film/v-init').then(function () { return append(ab, '/film/a-init'); });
  %(VSEGS)s.forEach(function (u) { chain = chain.then(function () { return append(vb, u); }); });
  %(ASEGS)s.forEach(function (u) { chain = chain.then(function () { return append(ab, u); }); });
  chain.then(function () {
    ms.endOfStream();
    return v.play();
  }).then(function () { log.push('resolved'); fetch('/mse-note?playing'); },
          function (e) { report('error ' + e.name + ' ' + e.message); });
});
v.addEventListener('ended', function () {
  var q = v.getVideoPlaybackQuality();
  report([log.join(','), v.currentTime.toFixed(2), v.duration.toFixed(2), v.videoWidth, v.videoHeight,
          q.totalVideoFrames, q.droppedVideoFrames].join(' '));
});
v.addEventListener('error', function () { report('element error ' + (v.error && v.error.code)); });
v.src = URL.createObjectURL(ms);
</script></body></html>"""

# Require the entire query to arrive, including the suffix beyond the
# old 639-byte path limit. A truncated request gets a 404.
MOVED = "/film/moved.mp4?sequence=" + "0123456789" * 200 + "&end=1"
FILE_PAGE = """<!doctype html><html><head><title>file</title><style>
body{margin:0;background:#101010}
video{display:block;width:640px;height:352px;margin:8px}
</style></head><body><video id=v autoplay muted></video><script>
var v = document.getElementById('v'), log = [];
['loadstart','durationchange','loadedmetadata','loadeddata','canplay','canplaythrough','play','playing',
 'waiting','timeupdate','pause','ended','resize','error'].forEach(function (e) {
  v.addEventListener(e, function () { if (e !== 'timeupdate' || log[log.length - 1] !== 'timeupdate') log.push(e); });
});
v.addEventListener('playing', function () { fetch('/mse-note?file-playing'); });
// A timer every twentieth of a second, and the longest it went without
// running: while a fetch() the server answers four seconds late is under
// way, and in all, while the file's stretches come late too. Both are
// begun from the timer, once it is going: a browser that stops for an
// answer stops its timers with it, and before they had started that was
// not seen.
var last = 0, beats = 0, fworst = 0, rworst = 0, fetching = 0, slow = '';
setInterval(function () {
  var now = performance.now();
  if (last) {
    var g = now - last;
    if (fetching && g > fworst) fworst = g;
    if (g > rworst) rworst = g;
  }
  last = now;
  if (++beats === 3) {
    fetching = 1;
    fetch('/slow').then(function (r) { return r.text(); }).then(function (t) {
      // Measured here too: answered inside the pass that stopped for it,
      // it would be over before the timer next ran.
      var g = performance.now() - last;
      if (g > fworst) fworst = g;
      slow = t;
      fetching = 0;
    });
    v.src = '""" + MOVED + """';
  }
}, 50);
v.addEventListener('ended', function () {
  location.href = '/file-done?' + encodeURIComponent([log.join(','), v.currentTime.toFixed(2), v.muted, v.videoWidth,
    Math.round(fworst), Math.round(rworst), slow].join(' '));
});
v.addEventListener('error', function () { location.href = '/file-done?' + encodeURIComponent('error ' + (v.error && v.error.code)); });
</script></body></html>"""

# Last, the colours again with five seconds of the tone under them, so
# there is always more sound than the card holds: played from the start,
# sent on to 0.9 s at 0.3 s in, paused at 1.2, played again a second and a
# half later, and left a quarter of a second of it after that. What is heard must stop when
# the element does, each time: the card holds over a second of sound ahead,
# and left to play out it went on being heard after a seek, a pause and the
# page itself (media.h, media_drop_sound; SYS_SOUND_STOP).
PAUSE_PAGE = """<!doctype html><html><head><title>pause</title><style>
body{margin:0;background:#101010}
video{display:block;width:640px;height:352px;margin:8px}
</style></head><body><video id=v autoplay>
<source src="/film/missing.mp4" type="video/mp4">
<source src="/film/long.mp4" type="video/mp4"></video><script>
var v = document.getElementById('v'), at = [], step = 0, held = '';
v.addEventListener('playing', function () { if (!step) fetch('/mse-note?pause-playing'); });
v.addEventListener('timeupdate', function () {
  if (step === 0 && v.currentTime >= 0.3) { step = 1; at.push(v.currentTime.toFixed(2)); v.currentTime = 0.9; }
  else if (step === 1 && v.currentTime >= 1.2) {
    step = 2; at.push(v.currentTime.toFixed(2)); v.pause();
    setTimeout(function () { held = v.currentTime.toFixed(2) + ' ' + v.paused; step = 3; v.play(); }, 1500);
  } else if (step === 3 && v.currentTime >= parseFloat(at[1]) + 0.25) {
    step = 4; at.push(v.currentTime.toFixed(2));
    location.href = '/pause-done?' + encodeURIComponent(at.join(' ') + ' ' + held);
  }
});
v.addEventListener('error', function () { location.href = '/pause-done?' + encodeURIComponent('error ' + (v.error && v.error.code)); });
</script></body></html>"""

REPORTS = []
NOTES = []
FILE_REPORTS = []
PAGE_PORTS = {}                     # a page's address: the client port it came on
PAUSE_REPORTS = []
RANGES = []
ASKED = {}


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    files = {}

    def log_message(self, *a):
        pass

    def do_GET(self):
        ASKED[self.path.split("?")[0]] = ASKED.get(self.path.split("?")[0], 0) + 1
        if self.path in ("/mse.html", "/file.html"):
            PAGE_PORTS.setdefault(self.path, self.client_address[1])
        if self.path.startswith("/mse-note?"):
            NOTES.append(self.path[len("/mse-note?"):])
            body, ctype = b"noted", "text/plain"
        elif self.path.startswith("/mse-done?"):
            REPORTS.append(urllib.parse.unquote(self.path[len("/mse-done?"):]))
            # On to the page with a file, as the page's own redirect.
            body, ctype = b"<title>done</title><meta http-equiv=refresh content=\"0; url=/file.html\"><p>done</p>", "text/html"
        elif self.path.startswith("/file-done?"):
            FILE_REPORTS.append(urllib.parse.unquote(self.path[len("/file-done?"):]))
            body, ctype = b"<title>file done</title><meta http-equiv=refresh content=\"0; url=/pause.html\"><p>done</p>", "text/html"
        elif self.path == "/slow":
            time.sleep(4.0)
            body, ctype = b"slow", "text/plain"
        elif self.path.startswith("/pause-done?"):
            PAUSE_REPORTS.append(urllib.parse.unquote(self.path[len("/pause-done?"):]))
            body, ctype = b"<title>pause done</title><p>done</p>", "text/html"
        elif self.path == MOVED:
            # Somewhere else, as archive.org sends a film on to the server
            # that holds it: asked here once, and then there.
            self.send_response(302)
            self.send_header("Location", "/film/file.mp4")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        elif self.path in ("/film/file.mp4", "/film/long.mp4") and self.headers.get("Range", "").startswith("bytes="):
            data = Handler.files[self.path][0]
            a, _, b = self.headers["Range"][6:].partition("-")
            a = int(a)
            b = min(int(b) if b else len(data) - 1, len(data) - 1)
            if self.path == "/film/file.mp4":
                RANGES.append((a, b))
                time.sleep(3.0)             # late, as a far server's are
            part = data[a:b + 1]
            self.send_response(206)
            self.send_header("Content-Type", "video/mp4")
            self.send_header("Content-Range", "bytes %d-%d/%d" % (a, b, len(data)))
            self.send_header("Content-Length", str(len(part)))
            self.end_headers()
            self.wfile.write(part)
            return
        elif self.path in Handler.files:
            body, ctype = Handler.files[self.path]
        else:
            body = b"no"
            self.send_response(404)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


class QuietServer(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        pass                # a browser dropping a kept connection is not a fault


def runs(samples, rate, floor=2000, quiet=1.0):
    """Each stretch of sound as (start, end) in samples, a new one wherever
    it is quiet for `quiet` seconds, in five millisecond blocks."""
    block = max(1, rate // 200)
    out = []
    start = last = None
    for i in range(0, len(samples) - block, block):
        if max(abs(v) for v in samples[i:i + block]) < floor:
            continue
        if start is None:
            start = i
        elif i - last > quiet * rate:
            out.append((start, last + block))
            start = i
        last = i
    if start is not None:
        out.append((start, last + block))
    return out


def magenta_in(w, h, px):
    """How many of every fourth pixel each way are the box laid over the
    video."""
    n = 0
    for y in range(0, h, 4):
        row = y * w * 3
        for x in range(0, w, 4):
            i = row + x * 3
            if px[i] > 220 and px[i + 1] < 40 and px[i + 2] > 220:
                n += 1
    return n


def serve(port=0):
    vinit, vsegs, frames, w, h = colour_film()
    ainit, asegs, seconds = tone_film()
    files = {"/film/v-init": (vinit, "video/mp4"), "/film/a-init": (ainit, "audio/mp4")}
    vnames = ["/film/v%d" % i for i in range(len(vsegs))]
    anames = ["/film/a%d" % i for i in range(len(asegs))]
    for n, s in zip(vnames, vsegs):
        files[n] = (s, "video/mp4")
    for n, s in zip(anames, asegs):
        files[n] = (s, "audio/mp4")
    page = PAGE % {"VCODEC": "avc1.%02x%02x%02x" % tuple(vinit[vinit.index(b"avcC") + 5:vinit.index(b"avcC") + 8]),
                   "VSEGS": "[" + ",".join("'%s'" % n for n in vnames) + "]",
                   "ASEGS": "[" + ",".join("'%s'" % n for n in anames) + "]"}
    files["/mse.html"] = (page.encode(), "text/html")
    files["/file.html"] = (FILE_PAGE.encode(), "text/html")
    files["/pause.html"] = (PAUSE_PAGE.encode(), "text/html")
    files["/film/file.mp4"] = (muxed_file("H264D_COLOURS", 10, 2)[0], "video/mp4")
    files["/film/long.mp4"] = (muxed_file("H264D_COLOURS", 10, 5)[0], "video/mp4")
    Handler.files = files
    httpd = QuietServer(("127.0.0.1", port), Handler)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    return httpd, frames, w, h, seconds


def long_playback(jump=False, speed=False, slow=False, sequence=False, percent=False, late=False, script_load=False):
    """Separate sustained playback from external service availability."""
    build_once()
    film, frames, samples, rate, _ = muxed_file("H264D_COLOURS", 10, 90, repeats=45)
    httpd, *_ = serve()
    source = b"v.src = '/film/long.mp4'; v.play();"
    if sequence or late:
        # Each two-second group starts its decode clock at zero again. Cut
        # both streams inside boxes, independently of the group boundaries.
        for track, parts, mime in [("v", colour_film()[1], "video/mp4"),
                                   ("a", tone_film()[1], "audio/mp4")]:
            data = b"".join(parts)*45
            for i in range(5):
                Handler.files["/seq-%s%d" % (track, i)] = (
                    data[len(data)*i//5:len(data)*(i+1)//5], mime)
        source = b"""
var ms = new MediaSource();
function feed(sb, url) {
  return fetch(url).then(function(r){return r.arrayBuffer()}).then(function(b){
    return new Promise(function(done) {
      sb.onupdateend=function(){sb.onupdateend=null;done()};
      sb.appendBuffer(b);
    });
  });
}
"""
        if late:
            # The requested time is outside both tracks. Deliver one track
            # while the other is still empty, as on a slow connection.
            source += b"""
ms.onsourceopen=function(){
  var vb=ms.addSourceBuffer('video/mp4'), ab=ms.addSourceBuffer('audio/mp4');
  vb.mode=ab.mode='sequence';
  ms.duration=96;
  var filling=false, audioReady=false, videoSent=false;
  v.onseeked=function(){
    if (!audioReady || !videoSent) fetch('/mse-note?premature');
  };
  v.onseeking=function(){
    if(filling) return;
    filling=true;
    vb.timestampOffset=ab.timestampOffset=72;
    feed(ab,'/seq-a4').then(function(){
      audioReady=true;
      setTimeout(function(){
        if (!v.seeking || v.currentTime!==72) fetch('/mse-note?premature');
        else fetch('/mse-note?waiting-for-video');
        videoSent=true;
        feed(vb,'/seq-v4');
      },600);
    });
  };
  feed(vb,'/film/v-init').then(function(){return feed(ab,'/film/a-init')})
    .then(function(){return feed(vb,'/seq-v0')})
    .then(function(){return feed(ab,'/seq-a0')})
    .then(function(){v.play()});
};
v.src=URL.createObjectURL(ms);
"""
        else:
            source += b"""
ms.onsourceopen=function(){
  var vb=ms.addSourceBuffer('video/mp4'), ab=ms.addSourceBuffer('audio/mp4');
  vb.mode=ab.mode='sequence';
  var chain=feed(vb,'/film/v-init').then(function(){return feed(ab,'/film/a-init')});
  [0,1,2,3,4].forEach(function(i){
    chain=chain.then(function(){return feed(vb,'/seq-v'+i)})
               .then(function(){return feed(ab,'/seq-a'+i)});
  });
  chain.then(function(){
    if(vb.buffered.length!==1 || ab.buffered.length!==1 ||
       Math.abs(vb.buffered.end(0)-90)>.01 || Math.abs(ab.buffered.end(0)-91.95)>.01){
      fetch('/mse-note?bad-sequence-ranges');return;
    }
    ms.endOfStream();v.play();
  });
};
v.src=URL.createObjectURL(ms);
"""
    else:
        Handler.files["/film/long.mp4"] = (film, "video/mp4")
    events = b"""
v.addEventListener('playing', function () { fetch('/mse-note?started'); });
v.addEventListener('seeked', function () { fetch('/mse-note?at-' + Math.floor(v.currentTime)); });
var checkedRanges = false;
v.addEventListener('timeupdate', function () {
  if (checkedRanges || v.seeking || v.currentTime < 72.5) return;
  checkedRanges = true;
  var r = v.played;
  var valid = r.length === 2 && r.start(0) === 0 && r.end(0) < 60 &&
              Math.abs(r.start(1)-72) < .01 && r.end(1) >= 72.5;
  fetch('/mse-note?' + (valid ? 'ranges-ok' : 'ranges-failed-' + r.length));
});
""" if jump else b""
    if percent:
        # Use the duration reported by the guest. The video and audio
        # tracks end at slightly different times.
        events = events.replace(b"72.5", b"(v.duration * .8 + .5)").replace(
            b"r.start(1)-72", b"r.start(1)-v.duration*.8")
    if script_load:
        # Exercise the same long sequence of small string appends on each
        # seek. Also keep a copy midway to verify that it stays immutable.
        events += b"""
v.addEventListener('seeked', function () {
  var text = '', kept;
  for (var i = 0; i < 32768; ++i) {
    text += 'x';
    if (i === 16383) kept = text;
  }
  var ok = text === 'x'.repeat(32768) && kept === 'x'.repeat(16384);
  fetch('/mse-note?' + (ok ? 'script-ok' : 'script-error'));
});
"""
    playback_rate = 0.75 if slow else 1.5 if speed else 1
    if playback_rate != 1:
        events += ("v.playbackRate = %s;\n" % playback_rate).encode("ascii")
        if jump:
            events += b"v.onratechange = function () { fetch('/mse-note?speed-' + v.playbackRate); };\n"
    Handler.files["/play.html"] = (b"""<title>long film</title><video controls id=v width=640 height=352></video>
<script>
var v = document.getElementById('v'), waits = 0;
var callbacks = 0, errors = 0, lastTime = -1;
function onPicture(now, meta) {
  callbacks++;
  if (meta.presentedFrames !== callbacks || !(meta.mediaTime > lastTime) ||
      meta.width !== v.videoWidth || meta.height !== v.videoHeight ||
      !(meta.presentationTime <= now) || !(meta.expectedDisplayTime >= meta.presentationTime)) errors++;
  lastTime = meta.mediaTime;
  v.requestVideoFrameCallback(onPicture);
}
v.requestVideoFrameCallback(onPicture);
""" + events + b"""
v.addEventListener('waiting', function () { if (v.currentTime > 0) waits++; });
v.addEventListener('ended', function () {
  var q = v.getVideoPlaybackQuality();
  fetch('/mse-note?' + [q.totalVideoFrames, q.droppedVideoFrames, waits, callbacks, errors].join('_'));
});
""" + source + b"""</script>""", "text/html")
    try:
        vm = Guest(DISK, memory=1024, machine="q35", extra=AUDIO + ["-nic", "user,model=e1000"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            time.sleep(7)
            vm.type("browser http://10.0.2.2:%d/play.html\n" % httpd.server_address[1])
            deadline = time.monotonic() + (30 if jump else 150)
            while (("started" not in NOTES) if jump else not NOTES) and time.monotonic() < deadline:
                time.sleep(0.25)
            if jump:
                if "started" not in NOTES:
                    raise SystemExit("FAIL video did not start")
                if speed:
                    vm.monitor().send("sendkey ctrl-bracket_right", settle=0.6)
                    deadline = time.monotonic() + 6
                    while "speed-1.75" not in NOTES and time.monotonic() < deadline:
                        time.sleep(0.2)
                    if "speed-1.75" not in NOTES:
                        raise SystemExit("FAIL speed shortcut " + repr(NOTES))
                if percent:
                    from browsercheck import INNER_X, INNER_Y, WIN_CW, WIN_CH, UI_ROW
                    mon = vm.monitor()
                    x = INNER_X + WIN_CW - 60
                    y = INNER_Y + WIN_CH - UI_ROW // 2
                    mon.move_to(x, y)
                    time.sleep(0.8)
                    w, _, pixels, _ = mon.screen("media-hover")
                    # The top of the preview tick is above the pointer
                    # and the playhead, inside the light toolbar.
                    def dark(col, row):
                        at = (row * w + col) * 3
                        return max(pixels[at:at+3]) < 120
                    if not any(all(dark(col, row) for row in range(y-8, y-4))
                               for col in range(x-4, x+5)):
                        raise SystemExit("FAIL no timeline hover marker")
                    mon.move_to(450, 350)
                vm.monitor().send("sendkey ctrl-j", settle=0.4)
                if percent:
                    vm.type("101%\n")
                    time.sleep(0.55)
                    if any(note.startswith("at-") for note in NOTES):
                        raise SystemExit("FAIL invalid percentage caused a seek")
                    vm.type("\b\b\b\b80%\n", gap=0.14)
                else:
                    vm.type("1:12\n")
                deadline = time.monotonic() + 15
                while "ranges-ok" not in NOTES and time.monotonic() < deadline:
                    time.sleep(0.2)
                if "ranges-ok" not in NOTES or (not percent and "at-72" not in NOTES):
                    raise SystemExit("FAIL seek or played ranges %r" % NOTES)
                if late and ("premature" in NOTES or "waiting-for-video" not in NOTES):
                    raise SystemExit("FAIL seek did not wait for both tracks %r" % NOTES)
                if percent:
                    for delta, low, high in [("-1:00", 10, 28), ("+45", 55, 78)]:
                        mark = len(NOTES)
                        vm.monitor().send("sendkey ctrl-j", settle=0.4)
                        vm.type(delta + "\n")
                        deadline = time.monotonic() + 12
                        while time.monotonic() < deadline:
                            if any(note.startswith("at-") and low <= int(note[3:]) <= high
                                   for note in NOTES[mark:]):
                                break
                            time.sleep(0.2)
                        else:
                            raise SystemExit("FAIL relative seek %s %r" % (delta, NOTES))
                time.sleep(4)
                if script_load and ("script-error" in NOTES or NOTES.count("script-ok") < (3 if percent else 1)):
                    raise SystemExit("FAIL missing or corrupt script result after seek " + repr(NOTES))
        finally:
            vm.stop()
        if jump:
            hz, left, right = read_stereo(WAV)
            for channel, tone in [(left, 440), (right, 660)]:
                if speed and not close_to(pitch_of(channel[-3*hz:], hz), tone * 1.75, 0.03):
                    raise SystemExit("FAIL stereo pitch after rate change and seek")
                if not any(b - a >= 2 * hz for a, b in runs(channel[-3*hz:], hz, floor=500, quiet=0.1)):
                    raise SystemExit("FAIL missing stereo audio after seek")
            print("PASS Ctrl+J with distinct played ranges and both audio channels", NOTES)
            return
        if NOTES != ["%d_0_0_%d_0" % (frames, frames)]:
            raise SystemExit("FAIL expected %d frames and callbacks, zero drops, waits and metadata errors, got %r"
                             % (frames, NOTES))
        hz, left, right = read_stereo(WAV)
        expected = samples * 1024 / rate / playback_rate
        for channel, tone in [(left, 440), (right, 660)]:
            if playback_rate != 1 and not close_to(pitch_of(channel, hz), tone * playback_rate, 0.03):
                raise SystemExit("FAIL pitch at %sx" % playback_rate)
            spans = runs(channel, hz, floor=500, quiet=0.1)
            if len(spans) != 1 or abs((spans[0][1] - spans[0][0]) / hz - expected) > 0.3:
                raise SystemExit("FAIL expected %.2fs continuous audio, got %r" % (expected, spans[:10]))
        print("PASS %d frames and callbacks, zero drops or waits, %.2fs stereo audio" % (frames, expected))
    finally:
        httpd.shutdown()
        httpd.server_close()
        for path in (DISK, WAV):
            if os.path.exists(path):
                os.remove(path)


def main():
    if "--script-load" in sys.argv and ("--jump" not in sys.argv or "--late-seek" in sys.argv):
        raise SystemExit("--script-load requires --jump and cannot be used with --late-seek")
    if "--late-seek" in sys.argv:
        return long_playback(jump=True, late=True)
    if "--long" in sys.argv or "--jump" in sys.argv or "--sequence" in sys.argv:
        if "--slow" in sys.argv and ("--jump" in sys.argv or "--speed" in sys.argv):
            raise SystemExit("--slow is for the long test alone")
        return long_playback(jump="--jump" in sys.argv, speed="--speed" in sys.argv,
                             slow="--slow" in sys.argv, sequence="--sequence" in sys.argv,
                             percent="--percent" in sys.argv and "--jump" in sys.argv,
                             script_load="--script-load" in sys.argv)
    if "--serve" in sys.argv:
        httpd, frames, w, h, seconds = serve(int(sys.argv[sys.argv.index("--serve") + 1]))
        print("http://127.0.0.1:%d/mse.html (%d pictures %dx%d, %.2fs of sound)"
              % (httpd.server_address[1], frames, w, h, seconds), flush=True)
        while True:
            time.sleep(1)
            while REPORTS:
                print("report:", REPORTS.pop(0), flush=True)
            while FILE_REPORTS:
                print("file report:", FILE_REPORTS.pop(0), flush=True)
            while NOTES:
                print("note:", NOTES.pop(0), flush=True)
    keep = "--keep" in sys.argv
    build_once()
    c = Checks("a page's film, by Media Source Extensions")
    for stale in (WAV, DISK):
        if os.path.exists(stale):
            os.remove(stale)
    httpd, frames, fw, fh, seconds = serve()
    page = "http://10.0.2.2:%d/mse.html" % httpd.server_address[1]
    vm = Guest(DISK, memory=256, machine="q35", extra=AUDIO + ["-nic", "user,model=e1000"])
    shown = False
    said = ""
    pairs = {"red and blue": 0, "green and yellow": 0}
    looks = 0
    over_seen = film_looks = 0
    file_pairs = {"red and blue": 0, "green and yellow": 0}
    file_looks = 0
    try:
        vm.wait_boot()
        vm.run("dhcp", timeout=25)
        mark = len(vm.serial())
        vm.type("desktop\n")
        mon = vm.monitor()
        mon.move_to(1000, 740)
        for _ in range(4):
            vm.type("browser %s\n" % page)
            if vm.wait_serial("browser: %s -- film" % page, timeout=45):
                shown = True
                break
        if shown:
            # Looking at the screen while it plays, until the page reports:
            # a wait for what it says, not for a time.
            end = time.time() + 180
            while time.time() < end and not REPORTS:
                if "playing" in NOTES:
                    w, h, px, _ = mon.screen("mse-look")
                    n = colours_seen(w, h, px)
                    looks += 1
                    # Only while the film is on the screen: the last look
                    # may land as the page goes on to the next.
                    if (n["red"] > 2000 and n["blue"] > 2000) or (n["green"] > 2000 and n["yellow"] > 2000):
                        film_looks += 1
                        if magenta_in(w, h, px) > 150:
                            over_seen += 1
                    if n["red"] > 2000 and n["blue"] > 2000:
                        pairs["red and blue"] += 1
                    if n["green"] > 2000 and n["yellow"] > 2000:
                        pairs["green and yellow"] += 1
                else:
                    time.sleep(0.2)
            # Then the page with a file, which the first sends the browser on to.
            end = time.time() + 180
            while time.time() < end and not FILE_REPORTS:
                if "file-playing" in NOTES:
                    w, h, px, _ = mon.screen("mse-file-look")
                    n = colours_seen(w, h, px)
                    file_looks += 1
                    if n["red"] > 2000 and n["blue"] > 2000:
                        file_pairs["red and blue"] += 1
                    if n["green"] > 2000 and n["yellow"] > 2000:
                        file_pairs["green and yellow"] += 1
                else:
                    time.sleep(0.2)
            # And the one that seeks, pauses, plays and leaves, which says
            # so as it leaves.
            end = time.time() + 120
            while time.time() < end and not PAUSE_REPORTS:
                time.sleep(0.2)
        said = vm.serial()[mark:]
        time.sleep(2.0)
    finally:
        try:
            vm.monitor().send("quit", settle=0.5)
        except Exception:
            pass
        time.sleep(1.0)
        vm.stop()
        httpd.shutdown()
        if not keep:
            try:
                os.remove(DISK)
            except OSError:
                pass

    c.add("the browser shows the page", shown)
    c.add("its script appends every segment and the element plays", "playing" in NOTES)
    got = REPORTS[0] if REPORTS else ""
    print("      the page said: %s" % got)
    parts = got.split(" ")
    c.add("the element tells what the standard has it tell, in order", parts[:1] == [EVENTS])
    c.add("and at the end it is at the end, with the picture's size",
          len(parts) >= 5 and parts[1] == parts[2] and parts[3:5] == [str(fw), str(fh)])
    shown_frames = int(parts[5]) - int(parts[6]) if len(parts) >= 7 else 0
    print("      %d of %d frames shown; %d looks at the screen: %s" % (shown_frames, frames, looks, pairs))
    c.add("most of the pictures are shown (%d of %d)" % (shown_frames, frames), shown_frames >= frames // 2)
    c.add("red beside blue is seen in the element's box", pairs["red and blue"] > 0)
    c.add("and green beside yellow", pairs["green and yellow"] > 0)
    # Each pair is half the film. Shown as decoded rather than as the sound
    # reaches them, the first would hardly be seen.
    c.add("each for about as long as the other (%d and %d of %d looks)"
          % (pairs["red and blue"], pairs["green and yellow"], looks),
          looks > 0 and min(pairs.values()) * 4 >= looks)
    # A frame is drawn on its own when nothing else changed (browser.c,
    # draw_video_frames), and what lies over the video is drawn again over
    # it: the box stays in every look, and the browser says how many frames
    # it drew alone.
    c.add("the box laid over the video stays over it while it plays (%d of %d looks at the film)" % (over_seen, film_looks),
          film_looks > 0 and over_seen == film_looks)
    m = re.search(r"video frames drawn alone (\d+), with the page (\d+)", said)
    alone, whole = (int(m.group(1)), int(m.group(2))) if m else (0, 0)
    c.add("and most frames are drawn on their own (%d alone, %d with the page)" % (alone, whole),
          alone >= frames // 2 and alone > whole)
    # The first page's connection is kept for the next page: the page's
    # scripts' requests have connections of their own (browser.c, asks), and
    # nothing hangs up the one the page came on. The WebSockets' reset at the
    # first page's build did (jsws.h), and the number was then handed to the
    # next connection made while fetch.h still used it as its own.
    c.add("the next page comes on the connection the first one did (%s)" % PAGE_PORTS,
          len(PAGE_PORTS) == 2 and PAGE_PORTS["/mse.html"] == PAGE_PORTS["/file.html"])
    c.add("every segment was fetched once",
          all(v == 1 for k, v in ASKED.items() if k.startswith("/film/") and k not in ("/film/file.mp4", "/film/long.mp4")))

    fgot = FILE_REPORTS[0] if FILE_REPORTS else ""
    print("      the page with a file said: %s; %d ranges asked for; %d looks: %s" % (fgot, len(RANGES), file_looks, file_pairs))
    c.add("a page with a file for its <video> is gone on to, and the file plays on its own, muted, to its end",
          fgot.startswith("loadstart,durationchange,loadedmetadata,resize,") and "playing" in fgot and
          fgot.split(" ")[0].endswith("ended") and fgot.split(" ")[2:4] == ["true", str(fw)])
    # Its timers, while answers came late (jsnet.h and jsmedia.h through
    # browser.c's asks, on fetch.h's jobs).
    fp = fgot.split(" ")
    fworst, rworst = (int(fp[4]), int(fp[5])) if len(fp) >= 7 else (-1, -1)
    c.add("the page's timers go on while its fetch() is answered four seconds late (longest wait %d ms)" % fworst,
          len(fp) >= 7 and fp[6] == "slow" and 0 <= fworst < 1000)
    c.add("and while the file's stretches come late (longest wait %d ms, %d ranges)" % (rworst, len(RANGES)),
          len(RANGES) >= 2 and 0 <= rworst < 1000)
    c.add("the file is asked for by ranges, its moov found after its media", len(RANGES) >= 2)
    c.add("a 404 on the first source falls through to the playable file",
          ASKED.get("/film/missing.mp4", 0) == 1 and ASKED.get("/film/long.mp4", 0) > 0 and
          "pause-playing" in NOTES)
    c.add("a long media query arrives intact and the redirect is reused (asked where it was %d times, %d ranges)"
          % (ASKED.get("/film/moved.mp4", 0), len(RANGES)),
          ASKED.get("/film/moved.mp4", 0) == 1 and len(RANGES) >= 2)
    c.add("its colours are seen in the element's box too",
          file_pairs["red and blue"] > 0 and file_pairs["green and yellow"] > 0)

    if not os.path.exists(WAV):
        c.add("something was recorded", False)
        return c.report(keep=keep)
    rate, left, right = read_stereo(WAV)
    c.add("something was recorded", rate > 0 and len(left) > rate)
    # The first page's sound, then (the file page is muted) the last page's.
    heard = runs(left, rate) if rate else []
    print("      sound heard at %s" % ", ".join("%.2f-%.2fs" % (a / float(rate), b / float(rate)) for a, b in heard))
    first = heard[0] if heard else (0, 0)
    found = stretches(left[first[0]:first[1]], rate) if heard else None
    if found:
        found = (found[0] + first[0], found[1] + first[0], found[2])
    if found is None:
        c.add("and it is not silence", False)
    else:
        start, end, gap = found
        secs = (end - start) / float(rate)
        print("      heard %.2fs of sound from %.2fs, the longest quiet in it %d ms"
              % (secs, start / float(rate), gap * 1000 // rate))
        c.add("the whole of the sound is heard (%.2fs of %.2fs)" % (secs, seconds), seconds - 0.4 <= secs <= seconds + 0.4)
        c.add("with no gap in it (%d ms)" % (gap * 1000 // rate), gap * 1000 // rate <= 80)
        low, high = pitch_of(left[start:end], rate), pitch_of(right[start:end], rate)
        c.add("the left is the pitch encoded (440 Hz, heard %d)" % low, close_to(low, 440, 0.03))
        c.add("and the right the other (660 Hz, heard %d)" % high, close_to(high, 660, 0.03))
    pgot = PAUSE_REPORTS[0] if PAUSE_REPORTS else ""
    print("      the page that seeks, pauses and leaves said: %s" % pgot)
    pp = pgot.split(" ")
    ok = len(pp) == 5 and pp[4] == "true" and pp[1] == pp[3]
    c.add("a page sends its film on, pauses it where it was, plays it again and leaves", ok)
    if ok and len(heard) >= 3:
        t1, t2, t3 = float(pp[0]), float(pp[1]), float(pp[2])
        # Up to the pause, then (after a second and a half of quiet) from
        # there to the page left. Each heard for as long as it played, give
        # or take the pass the element waits for, the sound found again
        # after the seek and the page going: the card's second and more left
        # to play out is well past that.
        want_a, want_b = t1 + (t2 - 0.9), t3 - t2
        got_a = (heard[-2][1] - heard[-2][0]) / float(rate)
        got_b = (heard[-1][1] - heard[-1][0]) / float(rate)
        c.add("and the sound stops when it seeks and when it pauses (heard %.2fs of the %.2fs played)" % (got_a, want_a),
              want_a - 0.3 <= got_a <= want_a + 0.6)
        c.add("and when the page is left (heard %.2fs of the %.2fs played)" % (got_b, want_b),
              got_b <= want_b + 0.8)
    else:
        c.add("and the sound stops when it seeks and when it pauses", False)
        c.add("and when the page is left", False)
    if not keep:
        try:
            os.remove(WAV)
        except OSError:
            pass
    return c.report(keep=keep)


if __name__ == "__main__":
    sys.exit(main())
