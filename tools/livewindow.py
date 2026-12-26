"""Silent live MediaSource test with a nonzero start and two local tracks."""
import os
import time

import msecheck as mse
from harness import Guest, build_once
from browsercheck import INNER_X, INNER_Y, WIN_CH, UI_ROW
from playcheck import close_to, pitch_of, read_stereo, stretches

PAGE = b"""<title>live</title><video controls id=v width=640 height=352></video>
<script>
var v=document.getElementById('v'),ms=new MediaSource();
function note(what){fetch('/mse-note?'+what)}
function append(sb,url){
 return fetch(url).then(function(r){return r.arrayBuffer()}).then(function(b){
   return new Promise(function(resolve){
     sb.onupdateend=function(){sb.onupdateend=null;resolve()};
     sb.appendBuffer(b)
   })
 })
}
ms.onsourceopen=function(){
 var vb=ms.addSourceBuffer('video/mp4'),ab=ms.addSourceBuffer('audio/mp4');
 ms.duration=Infinity;ms.setLiveSeekableRange(600,690);
 vb.timestampOffset=ab.timestampOffset=672;
 vb.appendWindowStart=ab.appendWindowStart=672;
 vb.appendWindowEnd=ab.appendWindowEnd=674;
 append(vb,'/film/v-init').then(function(){return append(ab,'/film/a-init')})
 .then(function(){return append(vb,'/all-v')}).then(function(){return append(ab,'/all-a')})
 .then(function(){
   var r=v.seekable,b=v.buffered;
   note([r.start(0),r.end(0),b.start(0),b.end(0)<=674,b.end(0)>673.9].join('_'));
 })
};
v.onseeking=function(){note('seeking-'+Math.round(v.currentTime))};
v.onseeked=function(){note('seeked-'+Math.round(v.currentTime));v.play()};
v.onplaying=function(){note('playing')};
v.onwaiting=function(){if(v.currentTime>=673.8)note('reached-tail')};
v.onerror=function(){note('error-'+v.error.code)};
v.src=URL.createObjectURL(ms)
</script>"""


def main():
    build_once()
    server, *_ = mse.serve()
    files = mse.Handler.files
    files["/all-v"] = (b"".join(mse.colour_film()[1]), "video/mp4")
    files["/all-a"] = (b"".join(mse.tone_film()[1]), "audio/mp4")
    files["/live.html"] = (PAGE, "text/html")
    try:
        vm = Guest(mse.DISK, memory=512, machine="q35",
                   extra=mse.AUDIO+["-nic", "user,model=e1000"])
        try:
            vm.wait_boot()
            vm.run("dhcp", timeout=25)
            vm.type("desktop\n")
            mon = vm.monitor()
            time.sleep(4)
            vm.type("browser http://10.0.2.2:%d/live.html\n" % server.server_address[1])

            def wait(note):
                end = time.monotonic()+20
                while note not in mse.NOTES and time.monotonic() < end:
                    time.sleep(0.15)
                if note not in mse.NOTES:
                    mon.screen("live-window-failed")
                    raise SystemExit("FAIL "+note+" "+repr(mse.NOTES)+"\n"+vm.serial()[-700:])
                print("PASS", note, flush=True)

            wait("600_690_672_true_true")
            mon.screen("live-window")
            mon.send("sendkey ctrl-j", settle=0.4)
            vm.type("1:12\n")
            wait("seeked-672")
            wait("playing")
            wait("reached-tail")
            mon.send("sendkey ctrl-right", settle=0.5)
            wait("seeking-684")
            mon.send("sendkey ctrl-right", settle=0.5)
            wait("seeking-690")
            # At 860px, the live timeline starts at 653 and spans 193px.
            mon.click(INNER_X+653+96, INNER_Y+WIN_CH-UI_ROW//2)
            wait("seeking-645")
        finally:
            vm.stop()
        rate, left, right = read_stereo(mse.WAV)
        for data, hz in [(left, 440), (right, 660)]:
            run = stretches(data, rate)
            if not run or run[1]-run[0] < 1.8*rate or not close_to(pitch_of(data[run[0]:run[1]], rate), hz, .03):
                raise SystemExit("FAIL missing stereo tone after live seek")
        print("PASS both stereo channels after DVR seek")
    finally:
        server.shutdown()
        server.server_close()
        for path in (mse.DISK, mse.WAV):
            if os.path.exists(path):
                os.remove(path)


if __name__ == "__main__":
    main()
