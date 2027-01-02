"""Check Blob streams and Response byte readers through the desktop browser."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, Guest, ROOT, build_once, count_in


HTML = r"""<!doctype html><meta charset=utf-8><title>Binary data and streams</title>
<style>
body{background:#f5f8fb;color:#173348;margin:26px;font-size:18px}
section{padding:12px 18px;margin:10px 0;background:white;border-radius:12px}
b{color:#1e6a65}h1{font-size:26px;line-height:1.2;margin:14px 0 6px}
div{font-size:24px;line-height:1.38}
</style><body>
<h1>Binary data and streams</h1>
<section><b>Reading a Blob</b><div id="blob">Waiting</div></section>
<section><b>Response with a stream body</b><div id="resp">Waiting</div></section>
<section><b>Compression pipeline</b><div id="round">Waiting</div></section>
<script>
var colors={blob:'#d3f1dd',resp:'#c7ece5',round:'#d5eff8'};
async function test(key,fn) {
 var out=document.getElementById(key);
 try {
  var result=await fn();
  out.textContent=result===true?'Passed':'Incorrect data';
  out.style.backgroundColor=result===true?colors[key]:'#ffcead';
 } catch(e) {out.textContent=String(e);out.style.backgroundColor='#ffcead'}
}
test('blob',async function(){
 var b=new Blob(['hi']), s=b.stream();
 var reader=s.getReader(), value=(await reader.read()).value;
 return value instanceof Uint8Array && value[0]===104 && value[1]===105 && (await reader.read()).done;
});
test('resp',async function(){
 var src=new ReadableStream({start:function(c){c.enqueue(new Uint8Array([65,66]));c.enqueue(new Uint8Array([67]));c.close()}});
 var r=new Response(src);
 var same=r.body===src;
 var data=await r.text();
 return same&&r.bodyUsed&&data==='ABC';
});
test('round',async function(){
 var text='A small browser sample with Unicode \u00e9. '.repeat(20);
 var compressed=new Blob([text]).stream().pipeThrough(new CompressionStream('deflate'));
 var bytes=await new Response(compressed).arrayBuffer();
 var decoded=new Blob([bytes]).stream().pipeThrough(new DecompressionStream('deflate'));
 return bytes.byteLength<text.length && (await new Response(decoded).text())===text;
});
</script>"""

# Each check paints a distinct success colour. A pending promise never passes.
def matches(w, h, pixels):
    colors = [(211, 241, 221), (199, 236, 229), (213, 239, 248)]
    return (all(count_in(pixels, w, PAGE, color) > 12000 for color in colors)
            and count_in(pixels, w, PAGE, (255, 206, 173)) < 100)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = os.path.join(folder, "streams.img")
        page = Path(folder, "streams.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768", str(page)+":home/streams.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/streams.htm\n")
            _, _, _, shot, ok = mon.wait_screen("stream-check", matches, timeout=20)
            if not ok:
                raise SystemExit("FAIL binary streams " + shot)
            print("PASS Blob.stream, multi-chunk Response and deflate round trip")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
