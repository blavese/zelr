"""Compare binary copies across all nine typed array formats in a silent guest."""
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from browsercheck import PAGE
from harness import BUILD, ROOT, Guest, build_once, count_in


HTML = r"""<!doctype html><title>Checking sample formats</title>
<style>body{background:#f5f8fc;color:#173049;font-size:18px;padding:28px}h1{font-size:26px}#grid{font:17px monospace;line-height:1.65;background:#f9d4c9;padding:18px;border-radius:12px}p{color:#324761}</style>
<body><h1>Copying between views of the same buffer</h1><p id=report>Checking the stored bytes</p><pre id=grid></pre>
<p>The row gives the original format and the column gives the destination. Each pair uses five arrangements, including shifted and overlapping byte ranges.</p>
<script>
var types=[Int8Array,Uint8Array,Uint8ClampedArray,Int16Array,Uint16Array,Int32Array,Uint32Array,Float32Array,Float64Array];
var names=[' I8',' U8','U8C','I16','U16','I32','U32','F32','F64'];
var pairs=[[0,0],[8,0],[0,8],[16,24],[32,8]],passed=0,grid='    '+names.join(' ')+'\n',bad='';
var buf=new ArrayBuffer(112),ref=new ArrayBuffer(112);
var bytes=new Uint8Array(buf),copy=new Uint8Array(ref);
var values=[1,-7,45,256,254.5,1.5,-0,2000008,-0.25];
for(var i=0;i<9;i++){
 grid+=names[i]+' ';
 for(var j=0;j<9;j++){
   var count=0;
   for(var p=0;p<5;p++){
      var S=types[i],T=types[j];
      var u=pairs[p][0],v=pairs[p][1],offset=p===0 ? 0 : 1;
      bytes.fill(83);
      var src=new S(buf,u,9),dst=new T(buf,v,10);
      src.set(values);
      copy.set(bytes);
      var expectSrc=new S(src),expectDst=new T(ref,v,10);
      for(var k=0;k<9;k++)expectDst[k+offset]=expectSrc[k];
      dst.set(src,offset);
      for(k=0;k<bytes.length;k++)if(bytes[k]!==copy[k])break;
      if(k===bytes.length){count++;passed++}
      else if(!bad)bad=i+' to '+j+' case '+p+' byte '+k;
   }
   grid+='  '+count+' ';
 }
 grid+='\n';
}
document.getElementById('grid').textContent=grid;
document.getElementById('report').textContent=passed+' of 405 copies matched independent conversions. '+bad;
if(passed===405)document.getElementById('grid').style.backgroundColor='#c4f4de';
document.title='Matrix '+passed+' / 405 '+bad;
</script>"""

SUCCESS = (196, 244, 222)


def main():
    build_once()
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        disk = str(Path(folder, "matrix.img"))
        page = Path(folder, "matrix.htm")
        page.write_text(HTML, encoding="ascii")
        subprocess.run([sys.executable, str(Path(ROOT, "tools", "mkfat.py")),
                        disk, "32768", str(page)+":home/matrix.htm"],
                       check=True, stdout=subprocess.DEVNULL)
        vm = Guest(disk, memory=768, reuse=True, keep=True,
                   extra=["-nic", "none", "-audio", "none"])
        try:
            vm.wait_boot()
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            mon.move_to(15, 15)
            vm.type("browser /home/matrix.htm\n")

            _, _, _, shot, ok = mon.wait_screen("typed-matrix", lambda w, h, p:
                count_in(p, w, PAGE, SUCCESS) > 50000, timeout=25)
            if not ok or not vm.wait_serial("Matrix 405 / 405", timeout=5):
                raise SystemExit("FAIL typed array conversions " + shot)
            print("PASS 405 typed array copies in a shared buffer compared byte by byte")
        finally:
            vm.stop()


if __name__ == "__main__":
    main()
