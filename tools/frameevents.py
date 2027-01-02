"""Click real controls in three isolated frame documents in a silent guest."""
from html import escape
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from opencheck import box_of
from harness import BUILD, ROOT, Guest, build_once, count_in


def child(color, script=""):
    return escape(f"""<!doctype html><style>
body{{margin:7px;background:#f4f8fc}}
button{{height:38px;width:225px;background:#{color}}}
p{{background:#ffdbd2;padding:5px;margin:4px}}
</style>
<button onclick="this.textContent='Clicked';
document.getElementById('status').textContent='The click reached the panel';
document.getElementById('status').style.backgroundColor='#a4e2c6'">Change the result</button>
<p id=status>Ready for input</p>{script}""")


HTML = f"""<!doctype html><title>Frame buttons</title>
<style>
body{{font-size:16px;color:#163250;margin:12px}}
iframe{{display:block;width:490px;height:96px;margin:2px 0 6px}}
</style>
<body>Markup only
<iframe srcdoc="{child('a3d9fc')}"></iframe>
Markup and script
<iframe sandbox="allow-scripts" srcdoc="{child('bcadee', '<script>var value=123;</script>')}"></iframe>
Sandboxed without scripts
<iframe sandbox srcdoc="{child('ffd396')}"></iframe>"""

BUTTONS = [(163, 217, 252), (188, 173, 238), (255, 211, 150)]
SUCCESS = (164, 226, 198)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "buttons.img"))
        page = Path(folder, "buttons.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/buttons.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/buttons.htm\n")

            w, h, p, shot, ok = mon.wait_screen("buttons-start", lambda w, h, p:
                all(count_in(p, w, PAGE, c) > 2500 for c in BUTTONS), timeout=20)
            assert ok and count_in(p, w, PAGE, SUCCESS) == 0, shot
            for i, color in enumerate(BUTTONS):
                x, y, right, bottom = box_of(w, h, p, color)
                mon.click((x + right) // 2, (y + bottom) // 2)
                name = "buttons-%d" % i
                if i < 2:
                    # Starting the script environment on the first click can
                    # take several frames, especially with other guests busy.
                    result = (x, bottom, right, bottom + 39)
                    w, h, p, shot, ok = mon.wait_screen(name, lambda w, h, p:
                        count_in(p, w, result, SUCCESS) > 1500, timeout=10)
                    assert ok, (i, shot)
                else:
                    # There must be no update from the sandboxed button.
                    time.sleep(1)
                    w, h, p, shot = mon.screen(name)
                # An earlier panel must not hide a failure in a later one.
                for j, other in enumerate(BUTTONS):
                    left, _, right, bottom = box_of(w, h, p, other)
                    box = (left, bottom, right, bottom + 39)
                    green = count_in(p, w, box, SUCCESS)
                    assert (green > 1500 if j <= i and j < 2 else green == 0), (i, j, green, shot)
            print("PASS clicks in a handler-only frame and a scripted sandbox update distinct panels")
            print("PASS a sandbox without script permission never runs its click attribute")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
