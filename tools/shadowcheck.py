"""Check live stylesheet changes and repeated style reads in a silent guest."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from harness import BUILD, Guest, ROOT, build_once, count_in


PAGE = """<!doctype html>
<title>Component styles</title>
<style>
body { margin:32px; color:#143554; background:#f1f6fa }
#result { padding:20px; background:#ffcead }
</style>
<h1>Component styles</h1>
<div id="first"></div>
<div id="second"></div>
<p id="result">Checking style changes...</p>
<script>
var shared = new CSSStyleSheet(), accent = new CSSStyleSheet();
shared.replaceSync('.row {display:flex} .cell {background:#21665c; color:white; padding:16px; width:200px}');
// A selection rule must neither abort adoption nor style the cell itself.
shared.insertRule('.row ::selection, .row .cell::selection {background:red; padding:60px !important}',2);
if (shared.cssRules.length!==3) throw new Error('missing selection rule');
accent.replaceSync('.cell {background:#305e9f; padding:22px}');
function mount(id) {
    var root = document.getElementById(id).attachShadow({mode:'open'});
    root.innerHTML = '<div class="row"><div class="cell">Column one</div><div class="cell">Column two</div></div>';
    root.adoptedStyleSheets = [shared];
    return root;
}
var left = mount('first'), right = mount('second');
var a = left.querySelector('.cell'), b = right.querySelector('.cell');
function pad(el) { return getComputedStyle(el).paddingLeft }
var before = pad(a);
left.adoptedStyleSheets.push(accent);
var after = pad(a), other = pad(b);
var nodes = [];
for (var j=0; j<600; j++) {
    var node = document.createElement('section');
    node.attachShadow({mode:'open'});
    nodes.push(node);
}
var start = performance.now(), count = 0;
for (var k=0; k<1200; k++) if (pad(b)==='16px') count++;
var elapsed = performance.now()-start;
document.title = 'Styles ms '+elapsed+' / '+before+' / '+after+' / '+other+' / '+count;
var out = document.getElementById('result');
out.textContent = document.title;
if (before==='16px' && after==='22px' && other==='16px' && count===1200) {
    out.style.backgroundColor='#a3edd8';
    out.textContent = '1,200 style reads in '+elapsed+' ms. The blue and green rows have independent styles.';
}
</script>"""


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = os.path.join(folder, "styles.img")
        page = Path(folder, "styles.htm")
        page.write_text(PAGE, encoding="ascii")
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "mkfat.py"),
                        disk, "32768", str(page)+":home/styles.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            vm.type("browser /home/styles.htm\n")

            def matches(w, h, pixels):
                area = (0, 40, w, h - 40)
                return (count_in(pixels, w, area, (163, 237, 216)) > 8000 and
                        count_in(pixels, w, area, (33, 102, 92)) > 9500 and
                        count_in(pixels, w, area, (48, 94, 159)) > 9500)

            _, _, _, shot, ok = mon.wait_screen("shadow-styles", matches, timeout=20)
            print([line for line in vm.serial().splitlines() if "styles.htm" in line][-1:])
            if not ok:
                raise SystemExit("FAIL component styles " + shot)
            print("PASS selection rule isolation, live adopted stylesheets and 1200 computed style reads")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
