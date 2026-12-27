"""A web server on the host, for the guest to fetch pages from.

Written here rather than pointed at a site on the internet, because a check
that depends on somebody else's server tells you about their uptime as well
as your own code, and it cannot serve the awkward cases on purpose: a body
with no length on it, a chunked one, a redirect that loops.

It is a server and not a recording. The bytes on the wire are produced by
Python's own HTTP implementation, so a request this project got wrong is
answered the way a real server would answer it rather than the way this
project expected.

QEMU's user networking carries the guest to it, so nothing in the guest
knows it is talking to the machine it is running on.
"""
import base64
import hashlib
import http.server
import re
import socket
import struct
import threading

# Where the guest reaches the host. QEMU's user networking puts the machine
# it is running on at this address, and a connection to any port on it is
# carried to the same port on the host's loopback.
#
# Not guestfwd, which looks like the tidier way to do this and carries one
# connection and then stops answering. The first fetch worked and every one
# after it timed out, which reads exactly like a bug in the guest.
HOST_IP = "10.0.2.2"

# And where the same server sits when it is reached the other way, through a
# forward inside qemu rather than out through its NAT. See instant_args.
INSTANT_IP = "10.0.2.100"


# A page with a heading, paragraphs, a list and links, which is the shape of
# thing the browser has to get right.
PAGE = b"""<!doctype html>
<html><head><title>zelr test page</title></head>
<body>
<h1>Hello from the host</h1>
<p>This page came off a real web server over a real TCP connection.
It is here so the browser can be checked against something that is not
part of this project.</p>
<h2>A list</h2>
<ul>
<li>first item</li>
<li>second item</li>
<li>third item</li>
</ul>
<p>And a <a href="/second">link to another page</a>.</p>
</body></html>
"""

# A page with some of everything in it and no link, so that what is on the
# screen is decided entirely by the markup and the layout.
SAMPLE = b"""<!doctype html>
<html><head><title>every shape</title></head><body>
<h1>A heading</h1>
<p>A paragraph with <b>bold</b> in it and a word in <code>code</code>.
It is long enough to need wrapping at any sensible window width, which is
the point of it.</p>
<h2>A smaller heading</h2>
<ul><li>one</li><li>two</li><li>three</li></ul>
<ol><li>first</li><li>second</li></ol>
<hr>
<blockquote>Something set in from the margin.</blockquote>
<pre>  preformatted
  two   spaces   kept</pre>
<p>Entities: &amp; &lt; &gt; &quot; &mdash; &hellip; &copy;</p>
</body></html>
"""

SECOND = b"""<!doctype html>
<html><head><title>the second page</title></head>
<body><h1>Second</h1><p>You followed a link to get here.</p>
<p><a href="/">back to the first</a></p></body></html>
"""


# --- a page whose appearance is entirely in its style sheets --------------
#
# The markup below says nothing about how it looks. Everything that decides
# that is in three places, on purpose, because they are three different
# paths through the cascade and a browser can get any one of them right and
# the others wrong: a sheet fetched over its own connection, a sheet written
# into the page, and an attribute on one element.
#
# BARE is the same markup with none of them. The check is that the two do not
# look alike, which is a question the browser cannot pass by accident: it
# fails both if the sheets are ignored and if they are applied to everything.

STYLED = b"""<!doctype html>
<html><head><title>styled</title>
<link rel="stylesheet" href="/style.css">
<style>
  .band { background: #1d4ed8; color: #ffffff; padding: 22px 26px; }
  .band h1 { font-size: 30px; margin: 0; color: #ffffff; }
  #note { border-left: 4px solid #f59e0b; padding-left: 14px; color: #92400e; }
</style>
</head>
<body>
<div class="band"><h1>A band across the top</h1></div>
<div class="wrap">
<p class="lead">This paragraph is set wider and larger than the rest by a
sheet that arrived over its own connection.</p>
<p id="note">And this one is called out by an id, which beats the class
rules above it however many of them there are.</p>
<p style="text-align:center;color:#15803d">This one says so itself, which
beats every sheet there is.</p>
<ul class="plain"><li>no bullet</li><li>on these</li></ul>
</div>
</body></html>
"""

SHEET = b"""
body { margin: 0; font-size: 16px; color: #333; }
.wrap { max-width: 520px; margin: 0 auto; padding: 18px 0; }
.wrap p { line-height: 1.6; margin: 14px 0; }
p.lead { font-size: 20px; color: #111; }
ul.plain { list-style-type: none; padding-left: 0; }
ul.plain li { background: #f1f5f9; padding: 6px 10px; margin: 4px 0;
              border-radius: 6px; }
"""

# A page that looks one way if its script ran and another if it did not.
#
# The band is the check. Nothing in the markup has the class that paints it:
# the script puts that class on, so the band exists only if getElementById
# found the element, the assignment reached the document, and the cascade
# then matched the class that was not there when the sheet was indexed.
# Counting one colour asks all of that at once.
#
# The sum is there so the answer cannot come from anywhere but running the
# language: 1 through 10 is 55, and it is written into the page as text.
SCRIPTED = b"""<!doctype html>
<html><head><title>before the script</title>
<style>
  body { font-family: sans-serif; padding: 24px }
  .lit { background: #1d4ed8; color: #ffffff; padding: 22px 26px }
</style></head>
<body>
<h1 id="head">before the script</h1>
<div id="box">a band, if the script switched it on</div>
<p id="sum">nothing yet</p>
<script>
  var total = 0;
  for (var i = 1; i <= 10; i++) total = total + i;

  document.getElementById("head").textContent = "the script ran";
  document.getElementById("sum").textContent = "sum " + total;
  document.getElementById("box").className = "lit";
  document.title = "after the script";
</script>
</body></html>
"""

# A page that does its work after it has been read: on a click, on a timer,
# and out of a file of its own. Everything the old readme said this browser
# could not do, in one page, with a colour for each so the answer is a count
# of pixels rather than the browser's opinion of itself.
#
# The three colours are nothing else on the screen: a click turns the button
# green, a timer turns the second band orange, and the external script turns
# the third violet. A page that never ran any of them is entirely blue.
LIVE = b"""<!doctype html>
<html><head><title>a page that does things</title>
<style>
  body { font-family: sans-serif; padding: 20px }
  div  { padding: 20px 26px; margin-bottom: 14px; color: #ffffff;
         background: #1d4ed8 }
  .hit   { background: #00b050 }
  .late  { background: #ff8000 }
  .outer { background: #8000ff }
  .asked { background: #00a0a0 }
</style></head>
<body>
<div id="btn">press me</div>
<div id="tick">waiting for a timer</div>
<div id="ext">waiting for a file</div>
<div id="net">waiting for an answer</div>
<script>
  document.getElementById("btn").addEventListener("click", function () {
    document.getElementById("btn").className = "hit";
    document.getElementById("btn").textContent = "pressed";
  });
  setTimeout(function () {
    document.getElementById("tick").className = "late";
    document.getElementById("tick").textContent = "the timer went off";
  }, 900);

  // Asked for after the page was read, and the handler set after send().
  // That only works if the request is really made later: a send() that
  // fetched and called back before it returned would find no handler here.
  var x = new XMLHttpRequest();
  x.open("GET", "/live.txt");
  x.send();
  x.onload = function () {
    if (x.status === 200 && x.responseText.indexOf("teal") >= 0) {
      document.getElementById("net").className = "asked";
      document.getElementById("net").textContent = "the answer came back";
    }
  };
</script>
<script src="/live.js"></script>
</body></html>
"""

# The same page with every script taken out, so a check can show that the
# colours come from running them rather than from the markup. Without this,
# four counts of coloured pixels prove only that a page was drawn.
LIVE_QUIET = (LIVE[:LIVE.index(b"<script>")]
              + b"</body></html>" + chr(10).encode())

# Somebody else's file, which is the part a page cannot do for itself.
LIVE_JS = b"""
document.getElementById("ext").className = "outer";
document.getElementById("ext").textContent = "the file ran";
"""

# The same page with the script taken out, so the check can show that the
# band and the words come from running it rather than from the markup.
UNSCRIPTED = SCRIPTED[:SCRIPTED.index(b"<script>")] + b"</body></html>" + chr(10).encode()

# A picture, built here rather than kept as a file, so the test data is in
# the same place as everything else it is testing with. Solid rose, which is
# a colour nothing else on the screen is, so counting it answers "did the
# picture arrive, decode and get drawn" in one number.
def _logo(w, h, rgb):
    import struct
    import zlib

    def chunk(name, body):
        return (struct.pack(">I", len(body)) + name + body
                + struct.pack(">I", zlib.crc32(name + body) & 0xFFFFFFFF))

    raw = bytearray()
    for _ in range(h):
        raw.append(0)                       # no filter on this row
        raw += bytes(rgb) * w

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
            + chunk(b"IEND", b""))


LOGO = _logo(160, 90, (225, 29, 72))


# A picture with an alpha channel: its left half clear, its right half rose.
# Laid over a blue box, the left half has to show the blue: flattened onto
# white when decoded, as pictures were, it showed white.
def _half(w, h, rgb):
    import struct
    import zlib

    def chunk(name, body):
        return (struct.pack(">I", len(body)) + name + body
                + struct.pack(">I", zlib.crc32(name + body) & 0xFFFFFFFF))

    raw = bytearray()
    for _ in range(h):
        raw.append(0)
        raw += bytes((0, 0, 0, 0)) * (w // 2)
        raw += bytes(tuple(rgb) + (255,)) * (w - w // 2)
    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
            + chunk(b"IEND", b""))


HALF = _half(80, 40, (225, 29, 72))
PURPLE = _logo(160, 90, (0x70, 0x30, 0xA0))
OLIVE = _logo(160, 90, (0x80, 0x80, 0x00))
TEAL = _logo(160, 90, (0x1C, 0x8C, 0x8C))

# A picture element whose sources say which file suits the window: the
# first is for windows of 300 or less, the second a type nothing here draws,
# the third the one to show, teal, whose 1x candidate is first. The img's own
# src, purple, is for a browser that reads no sources; it was what was drawn.
# A sheet of 1.2 megabytes whose one rule comes last: Ubuntu's styles.css
# is 1.1 MB, and with sheets cut at a megabyte the rule that hides its
# notices was never read, so all six were drawn at the top of the page.
BIGSHEET_PAGE = b"""<!doctype html>
<html><head><title>big sheet</title>
<link rel="stylesheet" href="/bigsheet.css">
<style>body { padding: 24px; background: #ffffff }</style></head>
<body><div class="band"></div><p>a band from the end of a big sheet</p></body></html>
"""
BIGSHEET_CSS = (b"/* " + b"filler " * 175000 + b"*/\n"
                b".band { height: 60px; background: #b04070 }\n")

# A pane of half-clear blue, absolutely placed half over a red band and half
# over the white page. Drawn in a colour mixed with its parent's (the band's
# red) it was one purple from top to bottom, and over the white it should be
# lavender: a fixed bar of 80% white hid Engadget's headline, and a caption's
# dark band hid the picture it lay on.
# A page off the network that tries to read a file on the machine (localcheck):
# its script's fetch() of one, and a picture of one. Refused, the page turns
# blue; read, red; and the picture, if it were drawn, would be green.
PEEK_PAGE = b"""<!doctype html>
<html><head><title>a page that peeks</title></head>
<body style="margin:0;height:600px">
<img src="file:///home/site/pic.png" width="40" height="30">
<script>
fetch("file:///home/site/index.htm").then(function (r) { return r.text(); })
  .then(function (t) { document.body.style.background = t.length ? "#e03040" : "#3050e0"; },
        function () { document.body.style.background = "#3050e0"; });
</script>
</body></html>
"""

GLASS_PAGE = b"""<!doctype html>
<html><head><title>see through</title>
<style>body { padding: 24px; background: #ffffff }
.band { height: 80px; background: #e02020; position: relative }
.glass { position: absolute; left: 0; top: 40px; width: 300px; height: 80px; background: rgba(0, 0, 255, 0.5) }
</style></head>
<body><p>a pane of blue glass half over a red band</p><div class="band"><div class="glass"></div></div></body></html>
"""

SOURCES_PAGE = b"""<!doctype html>
<html><head><title>sources</title>
<style>body { padding: 24px; background: #ffffff } img { width: 160px; height: 90px }</style></head>
<body><picture>
<source media="(max-width: 300px)" srcset="/bg/img/purple.png">
<source type="image/avif" srcset="/bg/img/olive.png">
<source srcset="/bgjs/teal.png 1x, /bg/img/olive.png 2x">
<img src="/bg/img/purple.png" alt="">
</picture></body></html>
"""

# A background picture a script sets once the page is up, as an app sets a
# slide's: backgrounds were gathered once, after the first layout, and one
# set later was never fetched.
BGJS_PAGE = b"""<!doctype html>
<html><head><title>bgjs</title>
<style>body { font-family: sans-serif; padding: 24px; font-size: 32px; background: #ffffff }
#box { width: 400px; height: 200px; background-size: cover }</style></head>
<body><p>bgjs</p><div id="box"></div>
<script>setTimeout(function () { document.getElementById('box').style.backgroundImage = 'url(/bgjs/teal.png)'; }, 300);</script>
</body></html>
"""

# Sixty pictures, each at an address of its own: a page had room for
# forty-eight, and the rest were never fetched.
MANY_PNG = _logo(24, 24, (0x50, 0x78, 0x28))
MANY_PAGE = (b"""<!doctype html>
<html><head><title>many</title>
<style>body { padding: 24px; background: #ffffff; font-size: 0 } img { width: 24px; height: 24px }</style></head>
<body>""" + b"".join(b'<img src="/many/%d.png" alt="">' % k for k in range(60)) + b"""</body></html>
""")

# A page its script draws again over the server's copy, as a framework that
# renders on top of what the server sent does: once the pictures have come,
# all 140 img elements are taken out and 100 new ones put in, 88 at
# addresses already fetched and 12 at ones there was no room for. The
# pictures fetched for the elements taken out kept every place, and the new
# ones were drawn as nothing (bbc.com).
RR_PNG = _logo(24, 24, (0x28, 0x78, 0x50))
RERENDER_PAGE = (b"""<!doctype html>
<html><head><title>rerender</title>
<style>body { padding: 24px; background: #ffffff; font-size: 0 } img { width: 24px; height: 24px }</style></head>
<body><div id="app">""" + b"".join(b'<img src="/rr/%d.png" alt="">' % k for k in range(140)) + b"""</div>
<script>
(function again() {
  var im = document.images;
  if (im.length < 128 || im[127].naturalWidth !== 24) { setTimeout(again, 200); return; }
  var html = '';
  for (var k = 40; k < 140; k++) html += '<img src="/rr/' + k + '.png" alt="">';
  document.getElementById('app').innerHTML = html;
  document.title = 'rerendered';
})();
</script>
</body></html>
""")

# A drawing written into the page whose own attribute says white and whose
# style sheet gives it a colour through a custom property, as The Verge's
# wordmark is written: drawn white on white, it was not there.
SVGFILL_PAGE = b"""<!doctype html>
<html><head><title>svgfill</title>
<style>:root { --ink: #1e5a8c } body { background: #ffffff; padding: 24px }
.logo { width: 300px; height: 100px; fill: var(--ink) }</style></head>
<body><svg class="logo" viewBox="0 0 30 10" fill="white"><rect width="30" height="10"/></svg>
</body></html>
"""

# A box that hides its overflow at a max-height of one line: its first line
# in one colour, the two lines it cuts off in another, which must not be on
# the screen. The layout put them away, and the browser drew them anyway.
CUT_PAGE = b"""<!doctype html>
<html><head><title>cut</title><style>body { background: #ffffff; padding: 24px }
.box { max-height: 30px; overflow: hidden; font-size: 20px; line-height: 30px; width: 400px }
.a { color: #0a7a3c } .b { color: #b4148c }</style></head>
<body><div class="box"><span class="a">the first line, seen</span><br><span class="b">the second line, cut</span><br>
<span class="b">the third line, cut</span></div>
</body></html>
"""

# A picture far wider than it is drawn, which the browser keeps smaller
# than it is: drawn, and its natural width still what its file says, which
# the page checks and shows as the colour of a box.
BIG_PNG = _logo(2000, 400, (0x28, 0x50, 0x78))
BIGPIC_PAGE = b"""<!doctype html>
<html><head><title>bigpic</title>
<style>body { padding: 24px; background: #ffffff } #pic { width: 500px; height: 100px; display: block }
#told { width: 300px; height: 100px }</style></head>
<body><img id="pic" src="/big.png" alt=""><div id="told"></div>
<script>
(function look() {
  var p = document.getElementById('pic');
  if (p.complete && p.naturalWidth === 2000 && p.naturalHeight === 400)
    document.getElementById('told').style.background = '#78285a';
  else setTimeout(look, 200);
})();
</script>
</body></html>
"""

# Tab from one field to the next, as a form is filled in: Tab was given
# to the field as nothing, and what came after went into the first field.
TAB_PAGE = b"""<!doctype html>
<html><head><title>tab</title>
<style>body { margin: 0; background: #ffffff }
input { position: absolute; left: 0; width: 300px; height: 40px; font-size: 24px }
#a { top: 0 } #b { top: 60px }
#box { position: absolute; left: 0; top: 140px; width: 400px; height: 200px }</style></head>
<body><input id="a"><input id="b"><div id="box"></div>
<script>
var a = document.getElementById('a'), b = document.getElementById('b');
function look() {
  if (a.value === 'ab' && b.value === 'cd') document.getElementById('box').style.background = '#28785a';
}
a.addEventListener('input', look);
b.addEventListener('input', look);
</script>
</body></html>
"""

# A file and not a page, which the server says to keep: twelve thousand
# bytes nothing would mistake for text, saved by the browser and read back.
# Read as a page it was a screen of garbage.
def _report_bytes():
    out, x = bytearray(), 12345
    for _ in range(12345):
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        out.append(x >> 16 & 0xFF)
    return bytes(out)


REPORT_BIN = _report_bytes()


def _big_bytes(size=12 * 1024 * 1024):
    """Twelve megabytes, more than the browser holds at once (8): blocks of
    1024 each starting with its own number, so a stretch in the wrong place
    or missing is seen as surely as a short end."""
    filler = bytes(range(32, 127)) * 11
    return b"".join(b"%08d" % i + filler[:1016] for i in range(size // 1024))


BIG_BIN = _big_bytes()

# Copy and paste: the address copied from the bar and pasted into the
# page's field, which the page checks and shows as the colour of a box.
# A chord used to be typed into a field as a control character.
PASTE_PAGE = b"""<!doctype html>
<html><head><title>paste</title>
<style>body { margin: 0; background: #ffffff }
#f { position: absolute; left: 0; top: 0; width: 600px; height: 60px; font-size: 24px }
#box { position: absolute; left: 0; top: 100px; width: 400px; height: 200px }</style></head>
<body><input id="f"><div id="box"></div>
<script>
var f = document.getElementById('f');
f.addEventListener('input', function () {
  if (f.value === location.href) document.getElementById('box').style.background = '#5a8c28';
});
</script>
</body></html>
"""

# The keyboard told to the page: "/" on the body gives the page's search box
# the keyboard, as GitHub's does, and Return in it, outside any form, is
# heard by the box itself. Nothing reached the page but "input" before.
KEYS_PAGE = b"""<!doctype html>
<html><head><title>keys</title>
<style>body { font-family: sans-serif; padding: 24px; font-size: 32px; background: #ffffff }
#box { width: 400px; height: 200px } input { font-size: 32px }</style></head>
<body><p>keys</p><input id="q"><div id="box"></div>
<script>
var q = document.getElementById('q');
document.addEventListener('keydown', function (e) {
  if (e.target === document.body && e.key === '/' && e.keyCode === 191) { q.focus(); e.preventDefault(); }
});
q.addEventListener('keydown', function (e) {
  if (e.key === 'Enter' && e.keyCode === 13 && q.value === 'go') document.getElementById('box').style.background = '#8c285a';
});
</script>
</body></html>
"""

# Background pictures, from a sheet in a directory of its own that names them
# relative to itself (../img/, which from the page would be the wrong place),
# a mask that paints teal in the shape of a disc, the half-clear picture as a
# background over blue, and as an <img> over green.
BG_PAGE = b"""<html><head><title>backgrounds</title>
<link rel="stylesheet" href="/bg/css/bg.css"></head><body>
<div class="hero"></div>
<div class="shelf"><span class="icon"></span></div>
<div class="half"></div>
<div class="imgbox"><img src="/bg/img/half.png"></div>
<div class="stripes"></div>
<img class="fit" src="/bg/img/purple.png"><img class="round" src="/bg/img/olive.png">
</body></html>"""
BG_SHEET = (b".hero{width:320px;height:90px;background:#ffffff url(../img/rose.png) no-repeat 0 0 / 160px 90px}"
            b".shelf{padding:10px}"
            b".icon{display:block;width:60px;height:60px;background-color:#00b0b0;"
            b"mask:url(../img/disc.svg) no-repeat center / contain}"
            b".half{width:80px;height:40px;background:#2060c0 url('../img/half.png') no-repeat}"
            b".imgbox{width:80px;background:#20a040}.imgbox img{display:block}"
            b".stripes{width:200px;height:30px;background:linear-gradient(to right,#ff8000 50%,#0080ff 50%)}"
            b".fit{display:block;width:90px;height:90px;object-fit:contain}"
            b".round{display:block;width:60px;height:60px;border-radius:30px}")
DISC = (b'<svg xmlns="http://www.w3.org/2000/svg" width="60" height="60" viewBox="0 0 60 60">'
        b'<circle cx="30" cy="30" r="30" fill="#000"/></svg>')


# The same picture as a WebP, which is what image servers send a browser that
# says it takes one. Written bit by bit as RFC 9649 lays out a lossless one:
# the header, no transforms, no colour cache, one group of codes, and five
# prefix codes of a single symbol each, which cost no bits per pixel -- so
# every pixel is that colour and the stream ends there. Windows' own WebP
# decoder reads it as 160 by 90 of the colour, as zelr's does.
def _webp_logo(w, h, rgb):
    import struct

    bits = []

    def put(v, n):
        for i in range(n):
            bits.append((v >> i) & 1)

    put(w - 1, 14)
    put(h - 1, 14)
    put(0, 1)                   # alpha is not used
    put(0, 3)                   # version 0
    put(0, 1)                   # no transform
    put(0, 1)                   # no colour cache
    put(0, 1)                   # one group of codes for the whole picture
    r, g, b = rgb
    for sym in (g, r, b, 255, 0):
        put(1, 1)               # a simple code
        put(0, 1)               # of one symbol
        put(1, 1)               # eight bits wide
        put(sym, 8)
    data = bytearray()
    for i in range(0, len(bits), 8):
        byte = 0
        for j, bit in enumerate(bits[i:i + 8]):
            byte |= bit << j
        data.append(byte)
    vp8l = b"\x2f" + bytes(data)
    chunk = b"VP8L" + struct.pack("<I", len(vp8l)) + vp8l + (b"\0" if len(vp8l) & 1 else b"")
    return b"RIFF" + struct.pack("<I", 4 + len(chunk)) + b"WEBP" + chunk


LOGO_WEBP = _webp_logo(160, 90, (225, 29, 72))

# A drawing rather than a picture: the same colour, described as shapes. This
# is what a logo on a real page is now, and it is why the browser could show
# the word Google and no Google.
DRAWING = b"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 60">
  <rect x="0" y="0" width="100" height="60" fill="#e11d48"/>
</svg>
"""

DRAWN = b"""<!doctype html>
<html><head><title>a drawing</title>
<style>body { font-family: sans-serif; padding: 24px }</style></head>
<body>
<h1>a drawing</h1>
<p>below this line there should be one</p>
<img src="/logo.svg" width="200" height="120" alt="a drawing that did not draw">
</body></html>
"""

PICTURE = b"""<!doctype html>
<html><head><title>a picture</title>
<style>body { font-family: sans-serif; padding: 24px }</style></head>
<body>
<h1>a picture</h1>
<p>below this line there should be one</p>
<img src="/logo.png" alt="this is what it says when it cannot be shown">
</body></html>
"""

WEBP_PICTURE = PICTURE.replace(b"/logo.png", b"/logo.webp").replace(
    b"<h1>a picture</h1>", b"<h1>a webp picture</h1>")

# A drawing written into the page rather than fetched: drawn from the page's
# own tree, in the colour of the link around it (currentColor), which is the
# rose nothing else on the screen is.
INLINE_DRAWING = b"""<!doctype html>
<html><head><title>a drawing in the page</title>
<style>body { font-family: sans-serif; padding: 24px } a.logo { color: #e11d48 }</style></head>
<body>
<h1>a drawing written into the page</h1>
<p>below this line there should be one</p>
<a class="logo" href="/"><svg width="240" height="100" viewBox="0 0 120 50"><title>a logo</title>
<rect x="0" y="0" width="120" height="50" fill="currentColor"/></svg></a>
</body></html>
"""

# A page built from sixty style sheets, as sites made of many pieces are, with
# the band's colour only in the last: the browser read forty and stopped, so
# a rule past the fortieth never applied.
MANY_SHEETS = (b"<!doctype html><html><head><title>many sheets</title>"
               + b"".join(b'<link rel="stylesheet" href="/sheet/%d.css">' % i for i in range(1, 61))
               + b"</head><body><h1>sixty style sheets</h1>"
               + b'<div class="many">a band, if the sixtieth sheet was read</div></body></html>\n')


def _sheet(n):
    if n == 60:
        return b".many { background: #1d4ed8; color: #ffffff; padding: 30px; }\n"
    return b".unused%d { color: #000000; }\n" % n


# A page that asks to be somewhere else, the old way, in its own markup.
META_REFRESH = b"""<!doctype html>
<html><head><title>moving on</title>
<meta http-equiv="refresh" content="0;url=/second"></head>
<body><p>this page moves on at once</p></body></html>
"""

# And one that asks only inside <noscript>, which is for a browser that does
# not run scripts. Google's search page says there to go to a page asking for
# scripts to be turned on; a browser that runs them stays, and so the band.
NOSCRIPT_REFRESH = b"""<!doctype html>
<html><head><title>scripts run here</title>
<style>body { font-family: sans-serif; padding: 24px }
.band { background: #1d4ed8; color: #ffffff; padding: 30px }</style></head>
<body><noscript><meta http-equiv="refresh" content="0;url=/second"></noscript>
<div class="band">a browser that runs scripts stays on this page</div></body></html>
"""

# A page with a <template>, which is markup for a script to stamp out and not
# part of the page. The band's colour is only inside it -- a style element in
# the template, and a band element in the template that an outside rule
# colours -- so a browser that takes neither draws no band.
TEMPLATED = b"""<!doctype html>
<html><head><title>a template</title>
<style>body { font-family: sans-serif; padding: 24px } .inside { background: #1d4ed8; padding: 30px }</style>
</head><body>
<h1>a page with a template in it</h1>
<div class="outside">no band should be drawn on this page</div>
<template><style>.outside { background: #1d4ed8; padding: 30px }</style>
<div class="inside">a band that belongs to a template</div></template>
</body></html>
"""

# A page longer than three megabytes, most of it a comment (which the
# document keeps nothing of), with the band after it: a browser that read
# only its first three megabytes never reached the band.
LONG_PAGE = (b"<!doctype html><html><head><title>a long page</title><style>"
             b"body { font-family: sans-serif; padding: 24px } "
             b".band { background: #1d4ed8; color: #ffffff; padding: 30px }</style></head>"
             b"<body><h1>the end of a long page</h1><!--" + b"x" * (3300 * 1024) +
             b"--><div class=\"band\">past three megabytes</div></body></html>\n")

# A page whose one script is four megabytes, nearly all of it a string, with
# a last line that turns the band green. Every string a page holds goes in its
# document's arena, which was 3 MB for every document, and the script was cut
# off in the middle of its string and never ran: Netflix's page is built so.
BIG_INLINE = (b"<!doctype html><html><head><title>a big inline script</title></head><body>"
              b"<div id=band style=\"background:#1D4ED8;height:200px\">a big inline script</div>"
              b"<script>var s = '" + b"x" * (4 * 1024 * 1024) + b"';"
              b"if (s.length > 4000000) document.getElementById('band').style.background = '#00B050';"
              b"</script></body></html>\n")

# A page whose band is inside a shadow tree written into it, its colour in
# the tree's own sheet: drawn only by a browser that puts the tree in the
# page, and only on the tree's paragraph, not the one outside it.
# A sheet that fails the first time it is asked for, as a busy server does,
# and is there the second time: the band is drawn only if it was asked for
# again.
FLAKY_PAGE = b"""<html><head><title>a sheet asked for twice</title>
<link rel="stylesheet" href="/flaky.css"></head><body>
<p class="band">the band comes from a sheet that failed once</p>
</body></html>"""
FLAKY_SHEET = b".band{background:#1d4ed8;color:#ffffff;padding:30px}"
FLAKY_ASKED = {"n": 0}

# A page whose only colour is its body's, and a few words: the window behind
# it has to be that colour all the way down, as it is in other browsers.
DARK_PAGE = b"""<html><head><title>a dark page</title>
<style>body{background:#1d4ed8;color:#ffffff}</style></head>
<body><p>a short page on a dark ground</p></body></html>"""

SHADOWED = b"""<!doctype html>
<html><head><title>a shadow tree</title>
<style>body { font-family: sans-serif; padding: 24px }</style></head>
<body><h1>a shadow tree written into the page</h1>
<div><template shadowrootmode="open"><style>p { background: #1d4ed8; color: #ffffff; padding: 30px }</style>
<p>inside the tree</p><slot></slot></template><span>put into its slot</span></div>
<p>outside it, and plain</p>
</body></html>
"""

# A component a script defines, drawn from the shadow tree it attaches: a
# green band from the tree's adopted sheet, the page's element put into its
# slot on a blue ground by ::slotted, a blue border from :host, and a second
# green band from a component inside the tree. The paragraph outside has the
# band's class, and stays plain unless the tree's sheet gets loose. Once the
# page is drawn a script reads the band's style and the box of a component
# with no box of its own, all of whose drawing is in its tree, and turns a
# square teal if the one is the tree's green and the other holds the tree.
# Eleven hundred shadow trees; the last one's sheet bands the page green.
# The browser drew only the first 1024 (browser.c, TREES_MAX).
MANY_TREES = b"""<!doctype html>
<html><head><title>many trees</title>
<style>body { font-family: sans-serif; padding: 24px }</style></head>
<body><h1>the last of eleven hundred shadow trees</h1>
<div id="trees"></div>
<script>
var box = document.getElementById('trees');
for (var i = 0; i < 1100; i++) {
  var h = document.createElement('x-tree');
  box.appendChild(h);
  h.attachShadow({ mode: 'open' }).innerHTML = i < 1099 ? '<i></i>'
    : '<style>b { display: block; height: 60px; background: #00b050 }</style><b></b>';
}
</script></body></html>
"""

COMPONENT = b"""<!doctype html>
<html><head><title>a component</title>
<style>body { font-family: sans-serif; padding: 24px } .band { height: 10px }</style></head>
<body><h1>a component drawn from its shadow tree</h1>
<x-panel><span class="tag">put into its slot</span></x-panel>
<p class="band">outside it, and plain</p>
<x-plain></x-plain>
<div id="ok" style="width: 40px; height: 40px"></div>
<script>
setTimeout(function () {
  var band = document.querySelector('x-panel').shadowRoot.querySelector('.band');
  var plain = document.querySelector('x-plain').getBoundingClientRect();
  if (getComputedStyle(band).backgroundColor === 'rgb(0, 176, 80)' && plain.height >= 50)
    document.getElementById('ok').style.background = '#00b0b0';
}, 300);
var sheet = new CSSStyleSheet();
sheet.replaceSync(':host { display: block; border: 6px solid #1d4ed8 } .band { background: #00b050; height: 60px }'
  + ' ::slotted(.tag) { background: #1d4ed8; color: #ffffff }');
customElements.define('x-part', class extends HTMLElement {
  connectedCallback() {
    this.attachShadow({ mode: 'open' }).innerHTML = '<style>b { display: block; height: 60px; background: #00b050 }</style><b></b>';
  }
});
customElements.define('x-plain', class extends HTMLElement {
  constructor() {
    super();
    this.attachShadow({ mode: 'open' }).innerHTML = '<style>div { height: 50px; background: #f0f0f0 }</style><div>drawn from its tree alone</div>';
  }
});
customElements.define('x-panel', class extends HTMLElement {
  constructor() {
    super();
    var r = this.attachShadow({ mode: 'open' });
    r.adoptedStyleSheets = [sheet];
    r.innerHTML = '<div class="band"></div><slot></slot><x-part></x-part>';
  }
});
</script></body></html>
"""

# The same page pointing at something that is not there, so the words it
# carries are what shows instead. That is what alt text is for, and a
# browser that drew nothing at all would look identical to one that drew
# the picture wrongly.
MISSING = PICTURE.replace(b"/logo.png", b"/no-such-picture.png")

# A page whose picture the server holds back until the harness lets it go
# (Server.hold, Server.release): the page has to be shown, its band drawn,
# before the picture comes, and the picture drawn once it does. The picture
# says no size, so its coming lays the page out again.
HELD_PAGE = b"""<!doctype html>
<html><head><title>a held picture</title>
<style>body { font-family: sans-serif; padding: 24px }
.band { background: #1d4ed8; height: 60px }</style></head>
<body>
<div class="band"></div>
<p>the picture below comes when it is let go</p>
<img src="/held/logo.png" alt="">
</body></html>
"""
HELD = threading.Event()
HELD.set()

# A picture loaded the way a page loads one as it comes into view: no source
# in the markup, only data-src, and a script that gives it its source a
# moment after the page is shown. A second element a script makes and adds.
LATE_PAGE = b"""<!doctype html>
<html><head><title>a picture given its source late</title>
<style>body { font-family: sans-serif; padding: 24px }</style></head>
<body>
<h1>a picture given its source late</h1>
<img id="late" data-src="/logo.png" alt="">
<div id="more"></div>
<script>
setTimeout(function () {
  var p = document.getElementById('late');
  p.src = p.getAttribute('data-src');
  var q = document.createElement('img');
  q.src = '/logo.webp';
  document.getElementById('more').appendChild(q);
}, 300);
</script>
</body></html>
"""

# A ::before that is a green block, and an ::after whose content the page's
# script reads back into its title: both are what a browser makes of rules
# naming them, and this one threw every such rule away.
PSEUDO_PAGE = b"""<!doctype html>
<html><head><title>pseudo</title>
<style>body { font-family: sans-serif; padding: 24px }
#m::before { content: ""; display: block; width: 300px; height: 80px; background: #20b060 }
#m::after { content: 'wide' }</style></head>
<body>
<h1>before and after</h1>
<div id="m">words</div>
<script>
document.title = 'pseudo ' + getComputedStyle(document.getElementById('m'), '::after').content;
</script>
</body></html>
"""

# A script the page puts in, which the server answers two seconds late, and
# a timer counting tenths while it waits: a browser that fetches it without
# waiting has counted many by the time it runs, and one that waits has
# counted none. Once the script has loaded the page draws a purple block for
# the first and a red one for the second (the browser tells the console of
# a page once, before this, so the screen is where it shows).
INSERTED_PAGE = b"""<!doctype html>
<html><head><title>inserted</title>
<style>body { font-family: sans-serif; padding: 24px }</style></head>
<body>
<h1>a script put in</h1>
<script>
var ticks = 0, iv = setInterval(function () { ticks++; }, 100);
window.ranAt = -1;
var s = document.createElement('script');
s.src = '/late.js';
s.onload = function () {
  clearInterval(iv);
  var b = document.createElement('div');
  b.style.cssText = 'width: 300px; height: 80px; background: ' + (window.ranAt >= 5 ? '#6040c0' : '#c03030');
  document.body.appendChild(b);
  document.title = 'inserted ' + (window.ranAt >= 5 ? 'went on' : 'stood still') + ' then loaded';
};
document.head.appendChild(s);
</script>
</body></html>
"""

# Six script files the server answers a second late each, and how many of
# them it was asked for at once (DELAY_MOST): a browser that asks for a
# page's files together has several under way, one that asks for each in
# its turn one. Each adds its number; the page draws a teal block once all
# six have run in the order written.
TOGETHER_PAGE = b"""<!doctype html>
<html><head><title>together</title>
<style>body { font-family: sans-serif; padding: 24px }</style>
<script src="/delay/1.js"></script>
<script src="/delay/2.js"></script>
<script src="/delay/3.js"></script>
<script src="/delay/4.js"></script>
<script src="/delay/5.js"></script>
<script src="/delay/6.js"></script>
</head>
<body>
<h1>six files</h1>
<script>
if (window.order === '123456') {
  var b = document.createElement('div');
  b.style.cssText = 'width: 300px; height: 80px; background: #1e9080';
  document.body.appendChild(b);
}
document.title = 'together ' + window.order;
</script>
</body></html>
"""

# Four style sheets the server answers a second late each, every one
# colouring the same block, so that the last written wins whatever order
# they come in: a browser that reads a page's sheets in the order written
# draws it brown.
SHEETS_PAGE = b"""<!doctype html>
<html><head><title>sheets</title>
<link rel="stylesheet" href="/delay/1.css">
<link rel="stylesheet" href="/delay/2.css">
<link rel="stylesheet" href="/delay/3.css">
<link rel="stylesheet" href="/delay/4.css">
<style>body { font-family: sans-serif; padding: 24px } #b { width: 300px; height: 80px }</style>
</head>
<body>
<h1>four sheets</h1>
<div id="b"></div>
</body></html>
"""

SHEET_COLOURS = {"1": "#5050d0", "2": "#d05050", "3": "#50d050", "4": "#b07010"}

# A title a script writes with an accent, a dash and curly quotes, and the
# same words in the page: the browser shows and tells the console the title
# folded to what its face can draw, "Cafe -- scripted "news"".
FOLDED_PAGE = b"""<!doctype html>
<html><head><title>folded</title>
<style>body { font-family: sans-serif; padding: 24px; font-size: 32px }</style></head>
<body>
<p id="p">x</p>
<script>
document.title = 'Caf\\u00e9 \\u2014 scripted \\u201cnews\\u201d';
document.getElementById('p').textContent = 'you\\u2019ll';
</script>
</body></html>
"""

# A page whose script reads its custom properties through getComputedStyle
# and writes them into its title: inherited, with var() in them put in, kept
# to where they are set, told apart by case.
VARS_PAGE = b"""<!doctype html>
<html><head><title>vars</title>
<style>:root { --gap: 12px; --line: var(--gap) solid } .x { --tone: #2a8a9a }
body { font-family: sans-serif; padding: 24px; font-size: 32px }</style></head>
<body><div class="x" id="d">vars</div>
<script>
var r = getComputedStyle(document.documentElement), d = getComputedStyle(document.getElementById('d'));
document.title = 'vars ' + r.getPropertyValue('--gap') + ' ' + r.getPropertyValue('--line') + ' '
    + d.getPropertyValue('--tone') + ' ' + d.getPropertyValue('--gap') + ' ['
    + r.getPropertyValue('--tone') + d.getPropertyValue('--Tone') + ']';
</script>
</body></html>
"""

# A page whose script and sheet are written relative to its <base href>,
# and are only there: a browser that starts from the page's own address asks
# for /based/b.js and gets the 404 page. Each draws a block.
BASED_PAGE = b"""<!doctype html>
<html><head><title>based</title><base href="/basetarget/">
<link rel="stylesheet" href="b.css">
<style>body { font-family: sans-serif; padding: 24px } #s, #j { width: 300px; height: 60px; margin: 8px 0 }</style>
<script src="b.js"></script>
</head>
<body><h1>a base</h1><div id="s"></div><div id="j"></div>
<script>if (window.based) document.getElementById('j').style.background = '#7a2a9a';</script>
</body></html>
"""

DELAY_LOCK = threading.Lock()

# A module page whose one import the server refuses the first time it is
# asked for -- 503, with a Retry-After of a second, as a busy server does --
# and gives the second: a browser that asks once draws nothing, one that
# asks again after the pause writes "flaky came" into the title.
MODFLAKY_PAGE = b"""<!doctype html>
<html><head><title>flaky</title>
<style>body { font-family: sans-serif; padding: 24px; font-size: 32px }</style></head>
<body><p>flaky</p>
<script type="module" src="/flaky/main.js"></script>
</body></html>
"""
MODFLAKY_MAIN = b"import { v } from './dep.js';\ndocument.title = 'flaky ' + v;\n"
MODFLAKY_DEP = b"export const v = 'came';\n"
MODFLAKY_REFUSED = []

# A module importing three modules the server takes a second each to give,
# counting how many it is giving at once: a browser that asks for a module's
# imports one after another never gives it more than one.
MODS_PAGE = b"""<!doctype html>
<html><head><title>mods</title>
<style>body { font-family: sans-serif; padding: 24px; font-size: 32px }</style></head>
<body><p>mods</p>
<script type="module" src="/mods/top.js"></script>
</body></html>
"""
MODS_TOP = (b"import '/mdelay/1.js'; import '/mdelay/2.js'; import '/mdelay/3.js';\n"
            b"document.title = 'mods ' + window.order;\n")
MDELAY_NOW = 0
MDELAY_MOST = 0

# A page whose three requests to a slow address hold every way out the
# browser has, and which then imports a module that imports another: the
# second waited for a way out that only comes free between passes, from
# inside the import, and the browser stopped for ever. Done, it is blue.
DYN_PAGE = b"""<!doctype html>
<html><head><title>dyn</title>
<style>body { font-family: sans-serif; padding: 24px; font-size: 32px }</style></head>
<body><p>dyn</p>
<script>
for (var i = 0; i < 3; i++) fetch('/dyn/slow?' + i);
setTimeout(function () {
  import('/dyn/top.js').then(function (m) {
    document.title = 'dyn ' + m.v;
    document.body.style.background = m.v === 'dep' ? '#2a5a9a' : '#c0392b';
  }, function (e) { document.title = 'dyn error'; document.body.style.background = '#c0392b'; });
}, 400);
</script>
</body></html>
"""

# An icon drawn from a sprite in a file of its own, as GitLab draws every
# icon: <use href="/sprite.svg#mark">. Only an element of the page could be
# named, and the icon was an empty box. No script: the drawing is the test.
SPRITE_PAGE = b"""<!doctype html>
<html><head><title>sprite</title>
<style>body { font-family: sans-serif; padding: 24px; font-size: 32px; background: #ffffff }</style></head>
<body><p>sprite</p>
<svg width="320" height="200"><use href="/sprite.svg#mark"/></svg>
</body></html>
"""
SPRITE_SVG = b"""<?xml version="1.0" encoding="utf-8"?>
<svg xmlns="http://www.w3.org/2000/svg"><symbol id="mark" viewBox="0 0 32 20"><rect width="32" height="20" fill="#7b2db5"/></symbol></svg>
"""

# A page with an empty style sheet and a module that imports an empty
# module: the sheet's link is told load, not error, and the module runs.
# Each was taken for a file that would not come.
EMPTY_PAGE = b"""<!doctype html>
<html><head><title>empty</title>
<link rel="stylesheet" href="/empty.css" onload="window.sheetsaid = 'load'" onerror="window.sheetsaid = 'error'">
<script type="module">import '/emptymod.js'; window.modran = 1;</script>
<style>body { font-family: sans-serif; padding: 24px; font-size: 32px }</style></head>
<body><p>empty</p>
<script>
var t0 = Date.now();
(function check() {
  if ((window.sheetsaid && window.modran) || Date.now() - t0 > 8000) {
    document.title = 'empty ' + (window.sheetsaid || 'none') + ' ' + (window.modran ? 'ran' : 'not');
    document.body.style.background = window.sheetsaid === 'load' && window.modran ? '#2a9a5a' : '#c0392b';
  } else setTimeout(check, 100);
})();
</script>
</body></html>
"""
DELAY_NOW = 0
DELAY_MOST = 0

# A canvas a script draws on: filled as the page loads, and a circle drawn
# on it a moment after it is shown, which only a browser that draws a canvas
# again when it changes shows.
CANVAS_PAGE = b"""<!doctype html>
<html><head><title>a canvas</title>
<style>body { font-family: sans-serif; padding: 24px }</style></head>
<body>
<h1>a canvas</h1>
<canvas id="c" width="300" height="150">a browser that cannot draw one</canvas>
<script>
var x = document.getElementById('c').getContext('2d');
x.fillStyle = '#1e90a0';
x.fillRect(0, 0, 300, 150);
setTimeout(function () {
  x.fillStyle = '#a0501e';
  x.beginPath();
  x.arc(150, 75, 60, 0, Math.PI * 2);
  x.fill();
}, 800);
</script>
</body></html>
"""

BARE = STYLED.replace(b'<link rel="stylesheet" href="/style.css">', b"")
BARE = BARE[:BARE.index(b"<style>")] + BARE[BARE.index(b"</style>") + 8:]
BARE = BARE.replace(b' style="text-align:center;color:#15803d"', b"")


def filler(n):
    """A body of a known length whose every byte can be checked.

    Sixteen bytes to a line, numbered, so a body that came back doubled or
    short says where it went wrong rather than only that it did."""
    out = bytearray()
    i = 0
    while len(out) < n:
        out += b"%06d abcdefgh\n" % i
        i += 1
    return bytes(out[:n])


BIG = filler(200000)


# A script file of about `kb` kilobytes, written the way a bundle is: one
# object and a great many small functions on it, each with a little of
# everything in it, so the engine's cost of reading it is a bundle's and not
# a comment's. The last line turns the band green, so a browser that did not
# run all of it -- cut it off at a limit, or ran out of room reading it --
# leaves the band blue.
def bundle(kb):
    out = [b"var M = {};\n"]
    size, i = 12, 0
    while size < kb * 1024:
        line = (b"M.f%d = function (a, b) { var c = a + b * %d; if (c > 10) { return [c, 'k%d',"
                b" { x: a, y: b }]; } for (var i = 0; i < 3; i++) c += i; return c; };\n" % (i, i % 97, i))
        out.append(line)
        size += len(line)
        i += 1
    out.append(b"document.getElementById('band').style.background = '#00B050';\n")
    return b"".join(out)


def big_script_page(kb):
    return (b"<!doctype html><html><head><title>a big script</title></head><body>"
            b"<div id=band style=\"background:#1D4ED8;height:200px\">a big script</div>"
            b"<script src=\"/bundle/%d.js\"></script></body></html>" % kb)


# A page whose script writes a style, which the browser read once, before any
# script ran, and so drew as written: the band stays blue on a browser that
# does not read a style attribute again when a script changes it.
RESTYLED = b"""<!doctype html><html><head><title>restyled</title></head><body>
<div id=band style="background:#1D4ED8;height:200px">restyled</div>
<script>
var b = document.getElementById('band');
b.style.background = '#00B050';
</script></body></html>"""


# A page whose styles come from its script, in each way pages make them now:
# a style element added, a rule put in through the CSSOM, a preloaded sheet
# its onload makes a stylesheet, a sheet linked for print until its onload
# says all, an adopted sheet, a link added the way webpack adds a chunk's,
# and a style element taken out. Every band starts blue and its way turns it
# green. The page's sheets were read once, before any script ran, and all of
# them stayed blue.
SCRIPTED_SHEETS = b"""<!doctype html><html><head><title>scripted sheets</title>
<style>div{height:24px;margin:4px 0;background:#1D4ED8}.b7{background:#00B050}</style>
<link rel=preload href=/late-sheet/3 as=style onload="this.onload=null;this.rel='stylesheet'">
<link rel=stylesheet href=/late-sheet/4 media=print onload="this.media='all'">
<style id=speedy></style>
<style id=gone>.b7{background:#1D4ED8}</style>
</head><body>
<div class=b1></div><div class=b2></div><div class=b3></div><div class=b4></div>
<div class=b5></div><div class=b6></div><div class=b7></div>
<script>
var st = document.createElement('style');
st.textContent = '.b1{background:#00B050}';
document.head.appendChild(st);
document.getElementById('speedy').sheet.insertRule('.b2{background:#00B050}', 0);
var m = new CSSStyleSheet();
m.replaceSync('.b5{background:#00B050}');
document.adoptedStyleSheets = [m];
document.getElementById('gone').remove();
var l = document.createElement('link');
l.rel = 'stylesheet';
l.href = '/late-sheet/6';
document.head.appendChild(l);
var q = function (c) { return getComputedStyle(document.querySelector(c)).backgroundColor; };
document.title = 'sheets ' + q('.b1') + ' ' + q('.b2') + ' ' + q('.b7');
</script></body></html>"""

# A form, and a page that says back exactly what arrived. The value of this
# one is that it is the server deciding what was received rather than the
# browser reporting what it thinks it sent: a client that escapes a space
# wrongly, or sends a box that was never ticked, looks correct from inside
# itself and wrong here.
# Every control is given a colour of its own, because the check that drives
# this has to find them on the screen, and a field is otherwise the same
# white as the page behind it. The unnamed box is there to be left out: a
# control with no name sends nothing, and a client that sent it anyway would
# look perfectly correct from inside itself.
FORM = b"""<html><head><title>a form</title></head><body>
<style>
#q{background:#00A000}
#deep{background:#C000C0}
#go{background:#E08000}
#spare{background:#00C0C0}
#off{background:#808000}
/* Ticking the box restyles what follows it: rules are kept from one layout
   to the next while nothing they match against changes, and a box the
   reader ticks is the browser's change, not the page's script's. */
#deep:checked + #off{background:#6020A0}
/* A rounded field, because every search box written this decade is one
   and a browser that draws them square does not look slightly wrong,
   it looks like a different era. The corners are what the check counts:
   a square box of this colour fills its corner pixels and a rounded one
   leaves them to the page behind it. */
#round{background:#00A0FF;border-radius:14px;width:260px}
</style>
<h1>Ask something</h1>
<form action="/said?old=discard" method="get">
<input id="q" name="q" size="24" value="">
<input id="spare" size="6" value="ignored">
<input id="deep" type="checkbox" name="deep" value="yes">
<input id="off" type="checkbox" name="off" value="no">
<input type="hidden" name="from" value="zelr">
<input id="go" type="submit" value="Search">
</form>
<p><input type=text id=round name=round value=""></p>
</body></html>"""

POSTED = b"""<html><head><title>a form that posts</title></head><body>
<style>#q{background:#00A000}#go{background:#E08000}</style>
<h1>Say something</h1>
<form action="/said?route=save&amp;step=2#done" method="post">
<input id="q" name="q" size="24" value="">
<input id="go" type="submit" value="Send">
</form>
</body></html>"""

# A search bar as sites write one: a flex row with a field that is 100% of it
# and a button that is only a magnifying glass. The field was laid out as an
# empty box, so what was typed into it was never drawn, and a click on the
# glass was a click on the glass, not on the button, and sent nothing. The
# clear button is type="button", which sent the form.
SEARCH_BAR = b"""<html><head><title>a search bar</title></head><body>
<style>
.bar{display:flex;width:420px;background:#EEEEEE}
.bar input{width:100%;border:0;background:#00A000;height:36px}
.bar button{background:#E08000;border:0;padding:6px}
.bar .glass{display:block;width:24px;height:24px;background:#6000C0}
.bar .clear{background:#006060;border:0;width:30px}
</style>
<h1>Find something</h1>
<form class="bar" action="/said" method="get"><input name="find"><button type="button" class="clear"></button><button type="submit"><span class="glass"></span></button></form>
</body></html>"""

# What the server was actually sent, which is the only account of a form that
# is not the client marking its own work.
RECEIVED = []

# How many connections were opened, and how many requests came down them.
# The second divided by the first is the whole question about keep alive, and
# it is a question only the server can answer: a client that opened one
# connection per request looks identical from inside itself.
COUNTS = {"connections": 0, "requests": 0}

# And what a Cookie header said, per request, so a session can be checked
# from the side that would actually act on it.
COOKIES = []

# What a client did with an answer that stopped short (/stalls): how long it
# waited, and whether it closed the connection or asked again down it.
STALLS = []

# The stretches of /dl/big.bin asked for with Range, (first, last), in order.
RANGES_ASKED = []

GZIPPED = b"""<html><head><title>compressed</title></head><body>
<h1>Sent compressed</h1>
<p>This page went over the wire deflated, with a gzip wrapper round it, and
had to be put back together at the other end before any of these words
existed.</p>
</body></html>"""


# --- WebSocket (RFC 6455), the server's side --------------------------------
#
# Written from the RFC with the standard library, for the same reason as the
# rest of this file: a check against a server in this project's own image
# would only check that the two ends agree with each other. Each path does
# one thing the client has to get right, and WS_LOG keeps what the client did
# -- whether it masked, answered a ping, answered a close -- because a page
# saying it passed is the client marking its own work.

WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
WS_LOG = []


def ws_accept(key):
    return base64.b64encode(hashlib.sha1((key + WS_GUID).encode()).digest()).decode()


def ws_read(rfile):
    """One frame: (fin, opcode, masked, payload), or None at the end."""
    h = rfile.read(2)
    if len(h) < 2:
        return None
    fin, op, masked, n = h[0] & 0x80, h[0] & 15, h[1] & 0x80, h[1] & 127
    if n == 126:
        n = struct.unpack(">H", rfile.read(2))[0]
    elif n == 127:
        n = struct.unpack(">Q", rfile.read(8))[0]
    mask = rfile.read(4) if masked else b"\0\0\0\0"
    data = bytearray(rfile.read(n))
    for i in range(n):
        data[i] ^= mask[i & 3]
    return bool(fin), op, bool(masked), bytes(data)


def ws_write(wfile, op, data, fin=True):
    n = len(data)
    b0 = (0x80 if fin else 0) | op
    if n < 126:
        head = bytes([b0, n])
    elif n < 65536:
        head = bytes([b0, 126]) + struct.pack(">H", n)
    else:
        head = bytes([b0, 127]) + struct.pack(">Q", n)
    wfile.write(head + data)
    wfile.flush()


# The page that drives them, one after another, and goes to /ws-done with
# what it saw when it has finished: the browser says on its console where it
# landed, and this server keeps the address.
WS_PAGE = """<!doctype html>
<html><head><title>websocket</title></head><body><h1>websocket</h1><pre id=out></pre>
<script>
var out = [], base = 'ws://' + location.host;
function log(s) { out.push(s); document.getElementById('out').textContent = out.join('\\n'); }
function done() { log('done'); location.href = '/ws-done?' + encodeURIComponent(out.join(';')); }
function echo(next) {
  var ws = new WebSocket(base + '/ws/echo'), got = [];
  log('made ' + ws.readyState + ' ' + WebSocket.CONNECTING + ' ' + (ws.url === base + '/ws/echo'));
  try { ws.send('early'); log('sent early'); } catch (e) { log('early ' + e.name); }
  ws.binaryType = 'arraybuffer';
  ws.onopen = function () {
    log('open ' + ws.readyState + ' [' + ws.protocol + ']');
    ws.send('caf\\u00e9 \\u{1F600}');
    ws.send(new Uint8Array([1, 2, 250]).buffer);
    ws.send(new Uint8Array(70000).fill(7));
  };
  ws.onmessage = function (e) {
    got.push(typeof e.data === 'string' ? 's:' + e.data
             : e.data.byteLength > 100 ? 'b:' + e.data.byteLength + 'x' + new Uint8Array(e.data)[69999]
             : 'b:' + Array.from(new Uint8Array(e.data)).join('.'));
    if (got.length === 5) { log('echo ' + got.join('|')); ws.close(1000, 'done'); log('closing ' + ws.readyState); }
  };
  ws.onerror = function () { log('error echo'); };
  ws.onclose = function (e) { log('close ' + e.code + ' ' + e.wasClean + ' ' + e.reason + ' ' + ws.readyState); next(); };
}
function serverclose(next) {
  var ws = new WebSocket(base + '/ws/close');
  ws.onclose = function (e) { log('server close ' + e.code + ' ' + e.wasClean + ' ' + e.reason); next(); };
}
function badaccept(next) {
  var ws = new WebSocket(base + '/ws/bad-accept'), seen = '';
  ws.onopen = function () { seen += 'open '; };
  ws.onerror = function () { seen += 'error '; };
  ws.onclose = function (e) { log('bad accept ' + seen + e.code + ' ' + e.wasClean); next(); };
}
function proto(next) {
  var ws = new WebSocket(base + '/ws/proto', ['chat.v1', 'chat.v2']);
  ws.onopen = function () { log('protocol ' + ws.protocol); ws.close(); };
  ws.onclose = function (e) { log('proto close ' + e.code); next(); };
}
function blob(next) {
  var ws = new WebSocket(base + '/ws/binary');
  ws.onmessage = function (e) {
    var isblob = e.data instanceof Blob, size = e.data.size;
    e.data.arrayBuffer().then(function (b) {
      log('blob ' + isblob + ' ' + size + ' ' + Array.from(new Uint8Array(b)).join('.'));
      ws.close(4000, 'thanks');
    });
  };
  ws.onclose = function (e) { log('blob close ' + e.code + ' ' + e.reason); next(); };
}
function refused() {
  var r = [];
  try { new WebSocket('ftp://example.com/'); r.push('none'); } catch (e) { r.push(e.name); }
  try { new WebSocket(base + '/ws/echo', ['a', 'a']); r.push('none'); } catch (e) { r.push(e.name); }
  var ws = new WebSocket(base + '/ws/echo');
  try { ws.close(1001); r.push('none'); } catch (e) { r.push(e.name); }
  ws.close();
  log('refused ' + r.join(' '));
}
// Each step has twenty seconds, so one that hangs is reported as that and
// the rest still run.
function step(fn, name, next) {
  var moved = false;
  var t = setTimeout(function () { if (!moved) { moved = true; log('timeout ' + name); next(); } }, 20000);
  fn(function () { if (!moved) { moved = true; clearTimeout(t); next(); } });
}
refused();
step(echo, 'echo', function () { step(serverclose, 'server close', function () { step(badaccept, 'bad accept', function () {
  step(proto, 'proto', function () { step(blob, 'blob', done); }); }); }); });
</script></body></html>
""".encode()


class Handler(http.server.BaseHTTPRequestHandler):
    def setup(self):
        COUNTS["connections"] += 1
        http.server.BaseHTTPRequestHandler.setup(self)

    def handle(self):
        # A client that drops a connection it had no more use for is not a
        # fault, and a traceback for it in the middle of a check's output
        # reads like one.
        try:
            http.server.BaseHTTPRequestHandler.handle(self)
        except (ConnectionResetError, BrokenPipeError, ConnectionAbortedError):
            pass

    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def _send(self, body, ctype="text/html", status=200, extra=None):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in (extra or []):
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def _said(self, how, text):
        RECEIVED.append((how, text))
        """What arrived, as a page, with the pairs one to a line."""
        out = [b"<html><head><title>said</title></head><body><h1>said</h1>"]
        out.append(b"<p id=how>" + how.encode() + b"</p><ul>")
        for pair in text.split("&"):
            if not pair:
                continue
            out.append(b"<li>" + pair.encode() + b"</li>")
        # A way on to the form that posts, and from there to the search bar,
        # so a check does not have to type an address: typing one goes
        # through the serial port a character at a time and the guest drops
        # what it cannot drain in time.
        if how == "post":
            # A menu of links laid out as a flex row, which is how sites
            # write one: a link that was a flex item was not a link.
            out.append(b"</ul><nav style=\"display:flex;gap:12px\">"
                       b"<a href=\"/search-bar\" style=\"padding:4px\">search bar</a>"
                       b"<span>here</span></nav></body></html>")
        else:
            out.append(b"</ul><p><a href=\"/posts\">post one</a></p>"
                       b"</body></html>")
        self._send(b"".join(out))

    def do_POST(self):
        path = self.path.split("?")[0]
        n = int(self.headers.get("Content-Length") or 0)
        if path == "/asked":
            self._asked(self.rfile.read(n))
            return
        body = self.rfile.read(n).decode("latin-1")
        if path == "/said":
            self.server.post_target = self.path
            self._said("post", body)
        else:
            self._send(b"<html><body><h1>404</h1></body></html>", status=404)

    def _asked(self, body):
        """What a request was, as the server saw it: its method, its body's
        bytes as numbers, its type and the headers a page may set."""
        heads = ";".join("%s=%s" % (k.lower(), v) for k, v in self.headers.items()
                         if k.lower().startswith("x-") or k.lower() in ("origin", "accept"))
        text = "method=%s bytes=%s type=%s heads=%s" % (self.command, ",".join(str(b) for b in body),
                                                      self.headers.get("Content-Type") or "none", heads)
        self._send(("<html><body><p id=asked>" + text + "</p></body></html>").encode(),
                   extra=[("X-Answer", "plain"), ("Set-Cookie", "asked=1; Path=/")])

    def do_PUT(self):
        n = int(self.headers.get("Content-Length") or 0)
        self._asked(self.rfile.read(n))

    def do_DELETE(self):
        self._asked(b"")

    def do_HEAD(self):
        # The length of a body that is not sent: a client that waits for it
        # waits for nothing.
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", "5000")
        self.send_header("X-Answer", "head")
        self.end_headers()

    def _gzip(self, body):
        """Compressed, but only for a client that said it could cope.

        Sending it to one that did not ask is how a check passes against a
        browser that never learned to undo it."""
        import gzip as gz
        if "gzip" not in (self.headers.get("Accept-Encoding") or ""):
            self._send(body)
            return
        packed = gz.compress(body)
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Encoding", "gzip")
        self.send_header("Content-Length", str(len(packed)))
        self.end_headers()
        self.wfile.write(packed)

    def _websocket(self, path):
        """An upgrade, then whatever the path is for. Each socket's doings
        go in WS_LOG as (path, what) pairs."""
        key = self.headers.get("Sec-WebSocket-Key") or ""
        offered = [p.strip() for p in (self.headers.get("Sec-WebSocket-Protocol") or "").split(",") if p.strip()]
        WS_LOG.append((path, "open cookie=%s origin=%s version=%s" % (
            self.headers.get("Cookie") or "", self.headers.get("Origin") or "",
            self.headers.get("Sec-WebSocket-Version") or "")))
        accept = ws_accept(key)
        if path == "/ws/bad-accept":
            accept = ("A" if accept[0] != "A" else "B") + accept[1:]
        self.send_response(101)
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        self.send_header("Sec-WebSocket-Accept", accept)
        if path == "/ws/proto" and "chat.v2" in offered:
            self.send_header("Sec-WebSocket-Protocol", "chat.v2")
        self.end_headers()
        self.wfile.flush()
        self.close_connection = True
        r, w = self.rfile, self.wfile
        if path == "/ws/bad-accept":
            ws_read(r)
            return
        if path == "/ws/echo":
            ws_write(w, 1, "hello \u00e9".encode())
            ws_write(w, 1, b"frag", fin=False)
            ws_write(w, 0, b"ment", fin=False)
            ws_write(w, 0, b"ed")
            ws_write(w, 9, b"are you there")
        if path == "/ws/binary":
            ws_write(w, 2, b"\x00\x01\xfe\xff")
        if path == "/ws/close":
            ws_write(w, 8, struct.pack(">H", 4001) + b"bye")
        while True:
            f = ws_read(r)
            if f is None:
                WS_LOG.append((path, "ended"))
                return
            fin, op, masked, data = f
            if not masked:
                WS_LOG.append((path, "unmasked"))
            if op == 8:
                code = struct.unpack(">H", data[:2])[0] if len(data) >= 2 else 0
                WS_LOG.append((path, "close %d %s" % (code, data[2:].decode("utf-8", "replace"))))
                if path != "/ws/close":
                    ws_write(w, 8, data)
                return
            if op == 10:
                WS_LOG.append((path, "pong " + data.decode("utf-8", "replace")))
            elif op in (1, 2):
                WS_LOG.append((path, "%s %d" % ("text" if op == 1 else "binary", len(data))))
                ws_write(w, op, data)

    def do_GET(self):
        COUNTS["requests"] += 1
        COOKIES.append(self.headers.get("Cookie") or "")
        path = self.path.split("?")[0]
        query = self.path.split("?", 1)[1] if "?" in self.path else ""

        if (self.headers.get("Upgrade") or "").lower() == "websocket":
            self._websocket(path)
            return
        if path == "/ws-test":
            self._send(WS_PAGE, extra=[("Set-Cookie", "wsjar=kept; Path=/")])
            return
        if path == "/ws-done":
            import urllib.parse
            RECEIVED.append(("ws-done", urllib.parse.unquote(query)))
            self._send(b"<html><head><title>ws done</title></head><body><p>done</p></body></html>")
            return

        if path == "/" or path == "/index.html":
            self._send(PAGE)
        elif path == "/gz":
            self._gzip(GZIPPED)
        # Two pages whose only job is to be told apart. wiretest opens three
        # connections at once and has to know which answer came back on
        # which socket, so the marker has to be a word nothing else on this
        # server or in an http header can produce.
        elif path == "/one":
            self._send(b"<html><body><p>marker-alpha</p></body></html>")
        elif path == "/two":
            self._send(b"<html><body><p>marker-beta</p></body></html>")
        elif path == "/setcookie":
            self._send(b"<html><body><h1>set</h1>"
                       b"<p><a href=\"/whoami\">who am i</a></p></body></html>",
                       extra=[("Set-Cookie", "sid=abc123; Path=/"),
                              ("Set-Cookie", "pref=dark; Path=/")])
        elif path == "/referer":
            got = self.headers.get("Referer") or "nothing"
            self._send(b"<html><body><p id=ref>referer=" + got.encode() + b"</p></body></html>")
        elif path == "/whoami":
            got = self.headers.get("Cookie") or "nothing"
            self._send(b"<html><body><h1>you are</h1><p id=who>"
                       + got.encode() + b"</p></body></html>")
        elif path == "/bye":
            self._send(b"<html><body><h1>bye</h1>"
                       b"<p><a href=\"/whoami\">who am i</a></p></body></html>",
                       extra=[("Set-Cookie", "sid=; Path=/; Max-Age=0")])
        elif path == "/form":
            self._send(FORM)
        elif path == "/posts":
            self._send(POSTED)
        elif path == "/search-bar":
            self._send(SEARCH_BAR)
        elif path == "/choices":
            self._send(b'<title>dropdowns</title><style>select{width:220px;height:44px}'
                       b'#list{background:#102040;color:white}</style><form action="/said">'
                       b'<select id=list name=place><option value=au>Australia</option>'
                       b'<option value=ca>Canada</option><option value=fr>France</option></select>'
                       b'<p><select name=day><option>Sunday</option><option selected>Monday</option>'
                       b'<option disabled>Tuesday</option><option>Wednesday</option></select></p>'
                       b'<p><select name=number>' +
                       b''.join(b'<option value="%d">Number %d</option>' % (i, i) for i in range(30)) +
                       b'</select></p><select name=fruit><option>Apple</option>'
                       b'<option label=Berry value=blue>Blueberry</option></select>'
                       b'<p><select name=days multiple><option selected>Mon</option>'
                       b'<option>Tue</option><option disabled selected>Wed</option>'
                       b'<option>Thu</option><option>Fri</option></select></p>'
                       b'<input type=hidden id=events name=events value="">'
                       b'<input type=text name=finish></form><script>'
                       b"var pick=document.getElementById('list'), log=document.getElementById('events');"
                       b"pick.addEventListener('input',function(){log.value+='i';});"
                       b"pick.addEventListener('change',function(){log.value+=pick.value;});</script>")
        elif path == "/radios":
            self._send(b'<html><head><title>radio keys</title></head><body><form action="/said">'
                       b'<input disabled name="skip" value="private">'
                       b'<input type="radio" name="pick" value="old" checked>Old '
                       b'<input type="radio" name="pick" value="new">New '
                       b'<input type="radio" name="keep" value="yes" checked>Keep '
                       b'<input type="checkbox" name="extra" value="yes">Extra'
                       b'<button type="submit" name="choice" value="one">First</button>'
                       b'<button type="submit" name="choice" value="two">Second</button>'
                       b'</form></body></html>')
        elif path == "/said":
            self._said("get", query)
        elif path == "/second":
            self._send(SECOND)
        elif path == "/many-sheets":
            self._send(MANY_SHEETS)
        elif path.startswith("/sheet/") and path.endswith(".css") and path[7:-4].isdigit():
            self._send(_sheet(int(path[7:-4])), ctype="text/css")
        elif path == "/styled":
            self._send(STYLED)
        elif path == "/bare":
            self._send(BARE)
        elif path == "/logo.svg":
            self._send(DRAWING, ctype="image/svg+xml")
        elif path == "/drawn":
            self._send(DRAWN)
        elif path == "/logo.png":
            self._send(LOGO, ctype="image/png")
        elif path == "/picture":
            self._send(PICTURE)
        elif path == "/logo.webp":
            self._send(LOGO_WEBP, ctype="image/webp")
        elif path == "/dark-page":
            self._send(DARK_PAGE)
        elif path == "/flaky-sheet":
            FLAKY_ASKED["n"] = 0
            self._send(FLAKY_PAGE)
        elif path == "/flaky.css":
            FLAKY_ASKED["n"] += 1
            if FLAKY_ASKED["n"] == 1:
                self._send(b"busy", ctype="text/plain", status=503)
            else:
                self._send(FLAKY_SHEET, ctype="text/css")
        elif path == "/bg/page":
            self._send(BG_PAGE)
        elif path == "/bg/css/bg.css":
            self._send(BG_SHEET, ctype="text/css")
        elif path == "/bg/img/rose.png":
            self._send(LOGO, ctype="image/png")
        elif path == "/bg/img/half.png":
            self._send(HALF, ctype="image/png")
        elif path == "/bg/img/purple.png":
            self._send(PURPLE, ctype="image/png")
        elif path == "/bg/img/olive.png":
            self._send(OLIVE, ctype="image/png")
        elif path == "/bgjs":
            self._send(BGJS_PAGE)
        elif path == "/bg-budget":
            # One row over the 16 MiB allowance at four bytes per pixel.
            # The second box asks for its picture after the first one.
            self._send(b"""<!doctype html><title>budget</title>
<style>div{width:400px;height:150px;background-size:cover}#first{background-image:url(/bg-large.png)}</style>
<div id="first"></div><div id="box"></div>
<script>setTimeout(function(){document.getElementById('box').style.backgroundImage='url(/bg-small.png)'},3000)</script>""")
        elif path == "/bg-large.png":
            RECEIVED.append(("bg-large", ""))
            self._send(_logo(2048, 2049, (129, 63, 150)), ctype="image/png")
        elif path == "/bg-small.png":
            RECEIVED.append(("bg-small", ""))
            self._send(_logo(160, 90, (42, 117, 136)), ctype="image/png")
        elif path == "/sources":
            self._send(SOURCES_PAGE)
        elif path == "/bigsheet":
            self._send(BIGSHEET_PAGE)
        elif path == "/glass":
            self._send(GLASS_PAGE)
        elif path == "/peek":
            self._send(PEEK_PAGE)
        elif path == "/bigsheet.css":
            self._send(BIGSHEET_CSS, ctype="text/css")
        elif path == "/keys":
            self._send(KEYS_PAGE)
        elif path == "/paste":
            self._send(PASTE_PAGE)
        elif path == "/dl/mid.bin":
            # Three megabytes: held at once, but more than one call writes.
            self._send(BIG_BIN[:3 * 1024 * 1024], ctype="application/octet-stream",
                       extra=[("Content-Disposition", 'attachment; filename="mid.bin"')])
        elif path in ("/dl/big.bin", "/dl/whole.bin"):
            # big.bin is sent in parts when asked (Range, 206); whole.bin
            # always all of it, as a server that does not do ranges does.
            name = path.rsplit("/", 1)[1]
            extra = [("Content-Disposition", 'attachment; filename="%s"' % name)]
            m = re.match(r"bytes=(\d+)-(\d*)$", self.headers.get("Range", ""))
            if m and path == "/dl/big.bin":
                lo = int(m.group(1))
                hi = int(m.group(2)) if m.group(2) else len(BIG_BIN) - 1
                hi = min(hi, len(BIG_BIN) - 1)
                RANGES_ASKED.append((lo, hi))
                self._send(BIG_BIN[lo:hi + 1], ctype="application/octet-stream", status=206,
                           extra=extra + [("Content-Range", "bytes %d-%d/%d" % (lo, hi, len(BIG_BIN))),
                                          ("Accept-Ranges", "bytes")])
            else:
                self._send(BIG_BIN, ctype="application/octet-stream", extra=extra)
        elif path == "/dl/report.bin":
            self._send(REPORT_BIN, ctype="application/octet-stream",
                       extra=[("Content-Disposition", 'attachment; filename="report.bin"')])
        elif path == "/tab":
            self._send(TAB_PAGE)
        elif path == "/many":
            self._send(MANY_PAGE)
        elif path.startswith("/many/") and path.endswith(".png"):
            self._send(MANY_PNG, ctype="image/png")
        elif path == "/bigpic":
            self._send(BIGPIC_PAGE)
        elif path == "/rerender":
            self._send(RERENDER_PAGE)
        elif path == "/svgfill":
            self._send(SVGFILL_PAGE)
        elif path == "/cut":
            self._send(CUT_PAGE)
        elif path.startswith("/rr/") and path.endswith(".png"):
            self._send(RR_PNG, ctype="image/png")
        elif path == "/big.png":
            self._send(BIG_PNG, ctype="image/png")
        elif path == "/bgjs/teal.png":
            self._send(TEAL, ctype="image/png")
        elif path == "/bg/img/disc.svg":
            self._send(DISC, ctype="image/svg+xml")
        elif path == "/webp-picture":
            self._send(WEBP_PICTURE)
        elif path == "/held-picture":
            self._send(HELD_PAGE)
        elif path == "/late-picture":
            self._send(LATE_PAGE)
        elif path == "/canvas":
            self._send(CANVAS_PAGE)
        elif path == "/pseudo":
            self._send(PSEUDO_PAGE)
        elif path == "/inserted":
            self._send(INSERTED_PAGE)
        elif path == "/together":
            self._send(TOGETHER_PAGE)
        elif path == "/sheets":
            self._send(SHEETS_PAGE)
        elif path == "/folded":
            self._send(FOLDED_PAGE)
        elif path == "/based/":
            self._send(BASED_PAGE)
        elif path == "/vars":
            self._send(VARS_PAGE)
        elif path == "/basetarget/b.css":
            self._send(b"#s { background: #2a8a9a }", ctype="text/css")
        elif path == "/basetarget/b.js":
            self._send(b"window.based = 1;", ctype="application/javascript")
        elif path.startswith("/delay/") and path.endswith(".css"):
            global DELAY_NOW, DELAY_MOST
            import time
            n = path[len("/delay/"):-4]
            with DELAY_LOCK:
                DELAY_NOW += 1
                DELAY_MOST = max(DELAY_MOST, DELAY_NOW)
            time.sleep(1.0)
            with DELAY_LOCK:
                DELAY_NOW -= 1
            self._send(("#b { background: %s }" % SHEET_COLOURS.get(n, "#000")).encode(), ctype="text/css")
        elif path.startswith("/delay/") and path.endswith(".js"):
            import time
            n = path[len("/delay/"):-3]
            with DELAY_LOCK:
                DELAY_NOW += 1
                DELAY_MOST = max(DELAY_MOST, DELAY_NOW)
            time.sleep(1.0)
            with DELAY_LOCK:
                DELAY_NOW -= 1
            self._send(("window.order = (window.order || '') + '%s';" % n).encode(),
                       ctype="application/javascript")
        elif path == "/sprite":
            self._send(SPRITE_PAGE)
        elif path == "/sprite.svg":
            self._send(SPRITE_SVG, ctype="image/svg+xml")
        elif path == "/empty":
            self._send(EMPTY_PAGE)
        elif path == "/empty.css":
            self._send(b"", ctype="text/css")
        elif path == "/emptymod.js":
            self._send(b"", ctype="application/javascript")
        elif path == "/mods":
            self._send(MODS_PAGE)
        elif path == "/mods/top.js":
            self._send(MODS_TOP, ctype="application/javascript")
        elif path.startswith("/mdelay/") and path.endswith(".js"):
            global MDELAY_NOW, MDELAY_MOST
            import time
            n = path[len("/mdelay/"):-3]
            with DELAY_LOCK:
                MDELAY_NOW += 1
                MDELAY_MOST = max(MDELAY_MOST, MDELAY_NOW)
            time.sleep(1.0)
            with DELAY_LOCK:
                MDELAY_NOW -= 1
            self._send(("window.order = (window.order || '') + '%s';" % n).encode(),
                       ctype="application/javascript")
        elif path == "/dyn":
            self._send(DYN_PAGE)
        elif path == "/dyn/top.js":
            self._send(b"import { v as d } from '/dyn/dep.js';\nexport const v = d;\n", ctype="application/javascript")
        elif path == "/dyn/dep.js":
            self._send(b"export const v = 'dep';\n", ctype="application/javascript")
        elif path == "/dyn/slow":
            import time
            time.sleep(4.0)
            self._send(b"slow", ctype="text/plain")
        elif path == "/flaky":
            self._send(MODFLAKY_PAGE)
        elif path == "/flaky/main.js":
            self._send(MODFLAKY_MAIN, ctype="application/javascript")
        elif path == "/flaky/dep.js":
            with DELAY_LOCK:
                first = not MODFLAKY_REFUSED
                MODFLAKY_REFUSED.append(1)
            if first:
                self._send(b"busy", ctype="text/plain", status=503, extra=[("Retry-After", "1")])
            else:
                self._send(MODFLAKY_DEP, ctype="application/javascript")
        elif path == "/late.js":
            import time
            time.sleep(2.0)
            self._send(b"window.ranAt = ticks;", ctype="application/javascript")
        elif path == "/held/logo.png":
            HELD.wait(timeout=90)
            self._send(LOGO, ctype="image/png")
        elif path == "/inline-drawing":
            self._send(INLINE_DRAWING)
        elif path == "/missing-picture":
            self._send(MISSING)
        elif path == "/scripted":
            self._send(SCRIPTED)
        elif path == "/unscripted":
            self._send(UNSCRIPTED)
        elif path == "/live":
            self._send(LIVE)
        elif path == "/live.js":
            self._send(LIVE_JS, ctype="application/javascript")
        elif path == "/live.txt":
            self._send(b"teal", ctype="text/plain")
        elif path in ("/literal", "/escaped"):
            if path == "/literal":
                self._send(b"&<" * 32 + b"\n" + b"&<" * 32 + b"\nend of text", ctype="text/plain")
            else:
                self._send(b"<style>body{padding:16px}pre{font-size:14px;line-height:1.45}</style><pre>"
                           + b"&amp;&lt;" * 32 + b"\n" + b"&amp;&lt;" * 32 + b"\nend of text</pre>")
        elif path == "/live-quiet":
            self._send(LIVE_QUIET)
        elif path == "/style.css":
            self._send(SHEET, ctype="text/css")
        elif path == "/big":
            self._send(BIG, ctype="text/plain")
        elif path.startswith("/size/"):
            self._send(filler(int(path[6:])), ctype="text/plain")
        elif path == "/framed":
            # The same bytes as /measured, sent in pieces with a size on each
            # rather than with a length on the whole. A browser that gets the
            # decoding wrong renders this differently from the other one, and
            # comparing the two pictures is the check.
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            body = SAMPLE
            step = 97                    # an awkward size on purpose
            for i in range(0, len(body), step):
                piece = body[i:i + step]
                self.wfile.write(b"%X\r\n" % len(piece) + piece + b"\r\n")
            self.wfile.write(b"0\r\n\r\n")
        elif path == "/measured":
            self._send(SAMPLE)
        elif path == "/chunked":
            # No length: the body arrives in pieces and ends with a zero.
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            body = filler(50000)
            step = 4000
            for i in range(0, len(body), step):
                piece = body[i:i + step]
                self.wfile.write(b"%X\r\n" % len(piece) + piece + b"\r\n")
            self.wfile.write(b"0\r\n\r\n")
        elif path == "/close":
            # Neither a length nor chunks: the end of the body is the end of
            # the connection, which is what HTTP/1.0 servers still do.
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(filler(30000))
            self.close_connection = True
        elif path == "/shadowed":
            self._send(SHADOWED)
        elif path == "/component":
            self._send(COMPONENT)
        elif path == "/many-trees":
            self._send(MANY_TREES)
        elif path == "/long-page":
            self._send(LONG_PAGE)
        elif path == "/big-inline":
            self._send(BIG_INLINE)
        elif path.startswith("/big-script/") and path[12:].isdigit():
            self._send(big_script_page(int(path[12:])))
        elif path.startswith("/bundle/") and path.endswith(".js") and path[8:-3].isdigit():
            self._send(bundle(int(path[8:-3])), ctype="text/javascript")
        elif path == "/restyled":
            self._send(RESTYLED)
        elif path == "/scripted-sheets":
            self._send(SCRIPTED_SHEETS)
        elif path.startswith("/late-sheet/") and path[12:].isdigit():
            self._send(b".b%s{background:#00B050}" % path[12:].encode(), ctype="text/css")
        elif path == "/templated":
            self._send(TEMPLATED)
        elif path == "/meta-refresh":
            self._send(META_REFRESH)
        elif path == "/noscript-refresh":
            self._send(NOSCRIPT_REFRESH)
        elif path == "/redirect":
            self._send(b"moved", status=302, extra=[("Location", "/second")])
        elif path == "/redirect-relative":
            self._send(b"moved", status=301, extra=[("Location", "second")])
        elif path == "/loop":
            self._send(b"round", status=302, extra=[("Location", "/loop")])
        elif path == "/stalls":
            # Promises 2000 bytes, sends 500 and goes quiet until the client
            # does something. One that gave up closes the connection. One that
            # kept it asks again down it, and is sent the rest -- made to look
            # like an answer of its own, which it takes for its next answer.
            # Waited for rather than timed: how long a guest's four seconds
            # take here depends on how busy the host is.
            import select
            import time
            fake = b""
            for n in range(1400, 1500):
                head = (b"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"
                        b"Content-Length: %d\r\n\r\n" % n)
                if len(head) + n == 1500:
                    fake = head + b"<p>stale-tail</p>" + b" " * (n - 17)
                    break
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", "2000")
            self.end_headers()
            began = time.time()
            try:
                self.wfile.write(b"x" * 500)
                self.wfile.flush()
                sock = self.connection
                ready, _, _ = select.select([sock], [], [], 90)
                if ready and sock.recv(1, socket.MSG_PEEK):
                    STALLS.append((time.time() - began, "asked again"))
                    self.wfile.write(fake)
                    self.wfile.flush()
                else:
                    STALLS.append((time.time() - began,
                                   "closed" if ready else "did nothing"))
                    self.close_connection = True
            except OSError:
                STALLS.append((time.time() - began, "closed"))
                self.close_connection = True
        elif path == "/early-hints":
            # An interim answer first, as servers that hint at what a page
            # will need send it, then the real one.
            self.wfile.write(b"HTTP/1.1 103 Early Hints\r\n"
                             b"Link: </style.css>; rel=preload\r\n\r\n")
            self._send(b"<html><body><p>marker-early</p></body></html>")
        elif path == "/no-body":
            # No content, and so no length, with the connection kept.
            self.send_response(204)
            self.end_headers()
        elif path == "/slow":
            # A body that arrives in dribs, to catch anything that treats a
            # quiet moment as the end of the answer.
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", "2000")
            self.end_headers()
            import time
            for _ in range(4):
                self.wfile.write(b"x" * 500)
                self.wfile.flush()
                time.sleep(0.4)
        else:
            self._send(b"<html><body><h1>404</h1></body></html>", status=404)


class Server:
    """Started with `with`, so a check that fails still puts the port back."""

    def counts(self):
        """Connections opened and requests served, since the last reset."""
        return dict(COUNTS)

    def ranges(self):
        """The stretches of /dl/big.bin asked for, (first, last), oldest first."""
        return list(RANGES_ASKED)

    def stalls(self):
        """What clients did with the answer that stopped short."""
        return list(STALLS)

    def cookies(self):
        """The Cookie header of every request, oldest first."""
        return list(COOKIES)

    def reset_counts(self):
        COUNTS["connections"] = 0
        COUNTS["requests"] = 0
        del COOKIES[:]

    def received(self):
        """Every form this server was sent, oldest first."""
        return list(RECEIVED)

    def websockets(self):
        """What each WebSocket client did, as (path, what), oldest first."""
        return list(WS_LOG)

    def forget(self):
        del RECEIVED[:]

    def hold(self):
        """/held/logo.png waits from now until release."""
        HELD.clear()

    def release(self):
        HELD.set()

    def __init__(self):
        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.httpd.server_address[1]
        self.thread = threading.Thread(target=self.httpd.serve_forever,
                                       daemon=True)

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *a):
        self.httpd.shutdown()
        self.httpd.server_close()

    @property
    def host(self):
        """What the guest puts in a URL to reach this."""
        return "%s:%d" % (HOST_IP, self.port)

    def qemu_args(self, model="e1000"):
        """What to pass a guest so it can reach this. Ordinary user mode
        networking: the forwarding is slirp's own, and it is the same path
        that reaches the rest of the internet."""
        return ["-nic", "user,model=%s" % model]

    def instant_args(self, model="e1000"):
        """The same server, reached by a path that answers instantly.

        guestfwd carries exactly one connection and then stops answering,
        which is useless for a sequence of fetches and perfect for this: it
        replies from inside qemu, in the same virtual instant the guest sends,
        so the card's interrupt lands between the instruction that sends a
        segment and the one after it. That is the only arrangement here in
        which a stack that settles a sequence number after sending is
        reliably wrong, so it is the only one that can check it was not.

        The address is on this machine's own subnet, so nothing leaves it."""
        return ["-nic", "user,model=%s,guestfwd=tcp:%s:80-tcp:127.0.0.1:%d"
                % (model, INSTANT_IP, self.port)]


def reachable(port):
    """That the server is up on the host, before blaming the guest."""
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=2):
            return True
    except OSError:
        return False


def _doubled_routes():
    """The exact paths do_GET's chain of tests answers more than once. The
    first test takes the path and the second never runs: a new page once
    took /slow, where the web check's dribbled body was served, and the
    check failed for a reason nowhere near what it looks at."""
    import ast
    tree = ast.parse(open(__file__, encoding="utf-8").read())
    seen, doubled = set(), []
    for cls in tree.body:
        if not (isinstance(cls, ast.ClassDef) and cls.name == "Handler"):
            continue
        for fn in cls.body:
            if not (isinstance(fn, ast.FunctionDef) and fn.name == "do_GET"):
                continue
            for top in fn.body:
                node = top
                while isinstance(node, ast.If):
                    t = node.test
                    if (isinstance(t, ast.Compare) and isinstance(t.left, ast.Name) and t.left.id == "path"
                            and len(t.ops) == 1 and isinstance(t.ops[0], ast.Eq)
                            and isinstance(t.comparators[0], ast.Constant)):
                        p = t.comparators[0].value
                        if p in seen:
                            doubled.append(p)
                        seen.add(p)
                    node = node.orelse[0] if len(node.orelse) == 1 and isinstance(node.orelse[0], ast.If) else None
    return doubled


if _doubled_routes():
    raise SystemExit("webserver.py: do_GET answers %s more than once" % ", ".join(_doubled_routes()))
