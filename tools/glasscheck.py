"""Silent desktop captures and resize checks. All inputs target a private guest."""
import os
import re
import sys
import time
import tempfile
from pathlib import Path

from harness import BUILD, Guest, build_once, count_in
from shots import write_png

def main():
    build_once()
    wide = "--uhd" in sys.argv
    portrait = "--portrait" in sys.argv
    stress = wide or portrait
    x, y = (3840,2160) if wide else (2160,3840) if portrait else (1280,800)
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        vm = Guest(os.path.join(tmp,"glass.img"), memory=1536 if stress else 512,
                   extra=["-nic","none","-audio","none","-vga","none","-device",
                          f"VGA,xres={x},yres={y},vgamem_mb=32"])
        try:
            vm.wait_boot()
            mon = vm.monitor()

            def take(name, delay=2):
                time.sleep(delay)
                w,h,p,path = mon.screen(f"glass-{x}-{name}")
                if (w,h)!=(x,y):
                    raise SystemExit(f"unexpected resolution {w}x{h}")
                if not stress:
                    write_png(os.path.join(BUILD,f"glass-{name}.png"),w,h,p)
                Path(path).unlink()
                print("captured",name,w,h,flush=True)
                return p

            def key(name, delay=1):
                mon.send("sendkey "+name,settle=delay)

            def app(command):
                vm.type(command+"\n")
                time.sleep(3)

            def check_guest():
                result=vm.serial()[serial_mark:]
                if re.search(r'(?i)page fault|general protection|kernel panic|out of memory',result):
                    raise SystemExit("Guest failure\n"+result[-800:])

            serial_mark=len(vm.serial())
            app("desktop")
            time.sleep(2)
            if stress:
                app("browser")
                # A light internal start page fills the far side only when
                # the surface and the compositor agree on the full width.
                patch=(x-280,y-380,x-80,y-180)
                def start_pixels(p):
                    return count_in(p,x,patch,(242,245,253))
                for i in range(3):
                    key("alt-f", 2)
                    full=take("large",3)
                    key("alt-f", 2)
                    small=take("restored",2)
                    print("start page pixels",start_pixels(full),start_pixels(small),flush=True)
                    if start_pixels(full)<8000 or start_pixels(small)>4000:
                        write_png(os.path.join(BUILD,f"failed-{x}.png"),x,y,full)
                        raise SystemExit("FAIL resize")
                check_guest()
                print("PASS three maximize and restore cycles")
                return

            key("alt-d")
            mon.move_to(1154, 631)
            desktop=take("desktop")
            mon.click(69,y-35)
            time.sleep(1)
            mon.click(68,y-58-8-244+10+3*32+16)
            take("games")
            key("esc")
            mon.click(x-182,y-36)
            mon.move_to(625, 466)
            panel=take("bluetooth")
            changed=sum(panel[j]!=desktop[j] for row in range(545,680)
                        for j in range((row*x+948)*3,(row*x+1218)*3,3))
            if changed<25000:
                raise SystemExit("Bluetooth tray failed to open")
            mon.click(1170,705)
            devices=take("devices",3)
            # The blue Devices tab can open further left if the terminal
            # stays hidden. Avoid depending on a particular cascade offset.
            if count_in(devices,x,(260,64,812,164),(110,138,232))<1500:
                raise SystemExit("Devices link did not select Device Manager")
            key("alt-q",1.5)
            key("alt-d")
            for command in ("browser","settings devices","solitaire","roulette"):
                app(command)
                name=command.split()[0]
                if name=="solitaire":
                    key("spc")
                if name=="roulette":
                    mon.click(627,241)
                    key("spc",4)
                    mon.move_to(24,380)
                take(name)
                key("alt-q",1.5)
            check_guest()
            print("PASS Bluetooth and Device Manager")
        finally:
            vm.stop()

if __name__=="__main__":
    main()
