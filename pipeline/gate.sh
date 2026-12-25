#!/usr/bin/env bash
# Whether the tree is in a state worth keeping.
#
# This is the only thing in the pipeline that decides anything. Neither agent
# gets a say: they write code, this says whether it works, and nothing lands
# on main without it passing. An agent that reports success is not evidence;
# this is.
#
#   gate.sh fast     build, the kernel's checks on two different machines,
#                    the serial shell test, the boot log across a reboot  ~4 min
#   gate.sh screen   the above, plus everything that drives the desktop, the
#                    terminal, the windows, USB and the input path    ~5 min
#   gate.sh full     the above, plus the disks (gpt, fat32, nvme) and all four
#                    boot paths                                       ~17 min
#
# Steps that do not share state run at once. Each boots its own machine and
# builds its own disk, named after its own process id, so the only thing they
# contend for is the host.
#
# fast runs after every change, because a fast check that runs is worth more
# than a thorough one that gets skipped. full runs before anything reaches
# main, because the boot paths and the window manager are exactly where this
# project's real bugs have been.
#
# screen exists because four of full's steps take six minutes each and all
# four are about disks and boot sectors. A change to the keyboard, the
# compositor or the window manager cannot reach any of them, and paying
# seventeen minutes to be told so is how a gate stops being run.

set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

MODE="${1:-fast}"
case "$MODE" in
  fast|screen|full) ;;
  *) echo "gate.sh [fast|screen|full]"; exit 2 ;;
esac
QEMU="${QEMU:-/c/Program Files/qemu/qemu-system-x86_64.exe}"
[ -x "$QEMU" ] || QEMU="$(command -v qemu-system-x86_64 || echo "$QEMU")"

# --- one at a time ---------------------------------------------------------
#
# Every step here boots a machine, builds a disk in the tree and drives the
# screen of whatever it booted. Two gates at once therefore do not get twice
# as much done, they get half as much done twice while contending for the
# same files. That happened three times in one day, and each time the result
# was a list of failures with nothing to do with the code. Refusing is
# better than remembering not to.
LOCK="${TMPDIR:-/tmp}/zelr-gate.lock"
if ! mkdir "$LOCK" 2>/dev/null; then
  echo "a gate is already running here (pid $(cat "$LOCK/pid" 2>/dev/null))."
  echo "wait for it, or remove $LOCK if it is not."
  exit 2
fi
echo $$ > "$LOCK/pid"
trap 'rm -rf "$LOCK"' EXIT INT TERM

# And nothing else should be using the machine either. One virtual machine
# left open in a window is enough to make the screen harnesses miss their
# timing, which is how three of them were blamed on the kernel.
others=$(ps -W 2>/dev/null | grep -ciE 'qemu-system|vmware-vmx|VirtualBox' || true)
if [ "${others:-0}" -gt 0 ]; then
  echo "note: $others virtual machine(s) are already running; close them, or"
  echo "      the screen checks will be sharing this host with them"
fi

failures=0
started_at=$(date +%s)
report() {
  local mark="PASS"
  if [ "$2" -ne 0 ]; then mark="FAIL"; failures=$((failures + 1)); fi
  if [ -n "${3:-}" ]; then printf '  %s  %-56s %4ds\n' "$mark" "$1" "$3"
  else                     printf '  %s  %s\n' "$mark" "$1"; fi
}

run_step() {
  local name="$1"; shift
  local out
  out="$("$@" 2>&1)"
  local rc=$?
  printf '%s\n' "$out" | tail -3 | sed 's/^/        /'
  report "$name" "$rc"
  return $rc
}

# --- running several steps at once ----------------------------------------
#
# Every step here is a QEMU boot, and QEMU boots are the whole cost: the full
# run was fifty five minutes, almost all of it one machine at a time while
# the host sat idle. Nothing in these steps shares state. They each build
# their own disk, and since the harnesses started naming those after their
# own process id, two of them can run at once without one deleting the
# other's image.
#
# Output has to be held rather than printed, or three machines interleave
# their lines and none of it can be read. Each step writes to its own file
# and they are reported in a fixed order when all have finished, so the
# result reads exactly as it did when this was serial.
PARALLEL_DIR=""
par_names=()
par_files=()
par_pids=()
par_cmds=()

# How many machines may run at once.
#
# It used to be all of them: the last group starts thirteen, and thirteen
# emulated machines on one host is not thirteen times the work done, it is
# one host that cannot keep up. The checks that suffer are the ones that
# measure something in real time — a sound coming back at the pitch it was
# sent, a pointer arriving where it was put, a keystroke reaching a window —
# and they fail for reasons that have nothing to do with what they check.
#
# Four is not much slower. A group takes as long as its slowest member
# whatever the limit is, and the slowest member here is four minutes.
PAR_MAX="${PAR_MAX:-4}"

par_start() {                      # par_start <name> <function>
  local name="$1"; shift
  [ -n "$PARALLEL_DIR" ] || PARALLEL_DIR="$(mktemp -d)"
  while [ "$(jobs -rp | wc -l)" -ge "$PAR_MAX" ]; do sleep 1; done
  local f="$PARALLEL_DIR/step$(( ${#par_names[@]} )).txt"
  ( s=$(date +%s); "$@" > "$f" 2>&1; rc=$?
    echo "rc=$rc" >> "$f"; echo "secs=$(( $(date +%s) - s ))" >> "$f" ) &
  par_names+=("$name")
  par_files+=("$f")
  par_pids+=("$!")
  par_cmds+=("$*")                 # kept so a failure can be tried once more
}

par_wait() {                       # collect everything par_start launched
  local i
  for i in "${!par_pids[@]}"; do wait "${par_pids[$i]}" 2>/dev/null; done

  local again_names=() again_cmds=()
  for i in "${!par_names[@]}"; do
    local f="${par_files[$i]}"
    local rc secs
    rc="$(grep -m1 '^rc=' "$f" | cut -d= -f2)"
    secs="$(grep -m1 '^secs=' "$f" | cut -d= -f2)"
    # Three lines is the right amount for a step that passed and nowhere
    # near enough for one that did not.
    if [ "${rc:-1}" -eq 0 ]; then
      grep -vE '^(rc|secs)=' "$f" | tail -3 | sed 's/^/        /'
      report "${par_names[$i]}" 0 "${secs:-0}"
    else
      grep -vE '^(rc|secs)=' "$f" | tail -12 | sed 's/^/        /'
      printf '  ....  %-56s %4ds\n' \
             "${par_names[$i]} (busy host; again, alone)" "${secs:-0}"
      again_names+=("${par_names[$i]}")
      again_cmds+=("${par_cmds[$i]}")
    fi
  done

  # A step that failed gets one more go, by itself.
  #
  # Everything above ran at once, and what they contend for is the host:
  # four emulated machines on one. A check that drives the desktop sends a
  # click as a walk and a drag as nine messages, and a starved guest drops
  # some of them, which reads as a window manager that will not resize, or
  # a dealer that will not deal, or a calculator that cannot divide.
  #
  # Measured, over three runs of this gate on one tree: two failures, then
  # one, then two, never the same check twice, and every one of them
  # passing on its own straight afterwards. PAR_MAX going from thirteen to
  # four made that rarer and did not make it stop.
  #
  # So the second result is the one that counts. This forgives a busy host
  # and nothing else: a real failure fails alone as well, and takes the
  # gate down with it. The first failure is still printed in full and the
  # line above says a second go was needed, because a check that needs two
  # is worth knowing about even when the second one passes.
  if [ "${#again_names[@]}" -gt 0 ]; then
    for i in "${!again_names[@]}"; do
      local s2 rc2
      s2=$(date +%s)
      ${again_cmds[$i]} > "$PARALLEL_DIR/again$i.txt" 2>&1
      rc2=$?
      if [ "$rc2" -eq 0 ]; then
        tail -3 "$PARALLEL_DIR/again$i.txt" | sed 's/^/        /'
      else
        tail -12 "$PARALLEL_DIR/again$i.txt" | sed 's/^/        /'
      fi
      report "${again_names[$i]}, alone" "$rc2" "$(( $(date +%s) - s2 ))"
    done
  fi

  rm -rf "$PARALLEL_DIR"
  PARALLEL_DIR=""
  par_names=(); par_files=(); par_pids=(); par_cmds=()
}

# --- deciding a step, without throwing away the evidence -------------------
#
# Every harness here prints a line when it is happy and a list of what broke
# when it is not. These steps used to be written as a pipe straight into
# grep -q, which decided correctly and discarded the rest: a failing step
# reported FAIL and one blank line, and the only way to find out what had
# actually happened was to run the harness again by hand. That is a slow way
# to learn something the run already knew.
#
# So the output is held. On success nothing is printed. On failure the end of
# it is, with the PASS lines dropped so what is left is the failures.
#
# The decision is the exit status, not a phrase in the output. Matching a
# phrase makes the wording part of the contract, and nothing says so: two of
# these harnesses were reworded from "all checks passed" to "all 9 checks
# passed", which is the same harness reporting the same success, and the gate
# called both of them failures while printing the word PASS underneath. Every
# one of these exits non-zero when it fails, which is the thing actually
# worth asking about.
keep() {
  local out rc
  out="$("$@" 2>&1)"; rc=$?
  if [ "$rc" -eq 0 ]; then return 0; fi
  printf '%s\n' "$out" | grep -vE '^\s*PASS' | tail -10
  return 1
}

echo "=== gate ($MODE) ==="

# --- it has to build at all ------------------------------------------------
#
# Nothing else runs if this fails. build/zelr.bin is whatever the last
# successful build left there, so carrying on would test the previous version
# and say something true about code that no longer exists.
#
# Decided by build.sh's exit status. It used to be decided by whether the
# output contained the word "error", which a missing compiler, a missing file,
# a failed command or a Python traceback does not say -- and each of those
# went on to test the previous binary and pass.
build_out="$(bash build.sh 2>&1)"
build_rc=$?
if [ "$build_rc" -ne 0 ] || printf '%s' "$build_out" | grep -qE '\berror\b'; then
  printf '%s\n' "$build_out" | tail -8 | sed 's/^/        /'
  echo "        (build.sh exited $build_rc)"
  report "it builds" 1
  echo
  echo "gate ($MODE): it does not build, so nothing else was run"
  exit 1
fi
report "it builds" 0

# Every harness below builds for itself, which is right when one is run
# on its own and wrong here. These run several at a time, and four
# builds writing one build directory means one process opens a file
# another is still writing: on Windows that is a permission error, and
# it arrives as whichever harness lost the race reporting that the
# feature it tests is broken. The tree has just been built, so say so.
export ZELR_PREBUILT=1

# Warnings are not failures, but a build that started producing them is
# something a person should see rather than have buried.
warncount="$(printf '%s' "$build_out" | grep -c 'warning:')"
[ "$warncount" -gt 0 ] && printf '        (%s build warnings)\n' "$warncount"

# What the kernel says its version is, which is also what goes inside the
# downloads. It is edited by hand and nothing depended on it, so it has
# drifted twice: once three releases behind, once one.
# Decided on the exit code, not on a word in the output: "version" appears
# in what it prints when it is happy and in what it prints when it is not,
# so matching that would have passed either way.
vercheck() { python tools/check_version.py; }
run_step "the version is not behind the newest tag" vercheck

# Every struct that crosses a system call is declared twice, once for the
# kernel and once for programs, and nothing makes the two agree. The kernel
# copies the size of its own, so a field that is wider on its side is written
# past the end of the program's variable. That has happened twice, and cost a
# day each time. This reads both headers, and takes no time at all.
abicheck() { python tools/abicheck.py; }
run_step "the kernel and its programs agree on the structs" abicheck

# --- and the kernel has no vector instructions in it -------------------------
#
# The kernel is compiled without SSE and keeps the vector registers for
# programs alone (include/fpu.h). A compiler that slips one in anyway -- zig's
# default target did, once -- corrupts whichever program's registers were
# live when the kernel ran it. This scanner existed and nothing ran it, and it
# had rotted into reporting three false alarms by then.
ssecheck() { python tools/check_sse.py build/zelr.elf; }
run_step "the kernel uses no vector instructions" ssecheck

# --- and leaves a small machine room for its programs -----------------------
#
# Every program is pasted into the image, and the image is loaded whole at 16
# MiB. It had grown to 27 MB, two thirds of it debug information nothing
# reads, and on the 64 MiB machine run.sh starts the heap came out short and
# programs had almost no memory. Reads the programs and the image's size.
imagecheck() { python tools/check_image.py; }
run_step "the image leaves a small machine room for its programs" imagecheck

# The other end of the same question: the machine the launcher starts has to
# have room for the browser. It had 64 MiB, and the first page loaded ran it
# out of memory.
launchercheck() { python tools/check_launcher.py; }
run_step "the launcher gives the machine room to browse" launchercheck

# --- and on what a machine with no settings file looks like ---------------
#
# The other half of the same problem. The kernel holds the defaults because
# it draws a desktop before anybody has written a file; the settings program
# holds them because it shows controls before it has read one. When the two
# disagree, the desktop comes up one way, Settings reports another, and
# changing anything at all in that window rewrites the file out of Settings'
# idea of the world. Reads both files; takes no time at all.
defaultcheck() { python tools/defaultcheck.py; }
run_step "and on what a new machine looks like" defaultcheck

# --- the kernel's own checks ----------------------------------------------
#
# A fresh disk each time: a test that passes only because a previous run left
# a file behind is worse than no test.
selftest() {
  rm -f gate.img
  head -c 33554432 /dev/zero > gate.img
  local out
  out="$(timeout 300 "$QEMU" -kernel build/zelr.bin -m 256 -no-reboot \
      -display none -serial stdio -append selftest \
      -drive "file=gate.img,format=raw,if=ide,index=0" \
      -device isa-debug-exit,iobase=0xf4,iosize=0x04 2>&1)"
  rm -f gate.img
  printf '%s\n' "$out" | grep -E 'FAIL|passed,' | tail -3
  printf '%s' "$out" | grep -q SELFTEST_PASS
}
par_start "the kernel's own checks" selftest

# --- and the checks the kernel cannot run ---------------------------------
#
# Floating point, the heap, and JavaScript are all ring 3. The kernel's own
# self test reaches none of them: it runs inside a kernel compiled without
# the vector instructions, with no allocator and no interpreter, before
# there is a program at all. These are programs, and this runs them.
ring3test() { keep timeout 600 python tools/ring3check.py; }
par_start "what a program can do that it could not" ring3test

# --- and again on a machine made this century ------------------------------
#
# The default QEMU machine is a 1996 chipset: no PCIe, so configuration space
# goes through the port pair, and the disk is the ATA driver. q35 has an MCFG
# table and an AHCI controller, so it exercises the mapped path and the other
# driver. Every check is the same; what differs is the hardware underneath.
#
# This is here because both bugs found on the day it was added were invisible
# to the run above: the block layer would not split a request past eight
# sectors, which only AHCI refuses, and ACPI was never given the pointer the
# UEFI loader had already found. Both would have shown up first on a laptop.
#
# With an HD Audio controller that plays to nowhere, so [sound] runs: no other
# run here has a sound card, and its checks (the ring's room and what is
# queued, a note's length) skipped themselves in every gate until 0.96.0.
selftest_q35() {
  rm -f gateq.img
  head -c 33554432 /dev/zero > gateq.img
  local out
  out="$(timeout 300 "$QEMU" -machine q35 -kernel build/zelr.bin -m 256 -no-reboot \
      -display none -serial stdio -append selftest \
      -audiodev none,id=snd0 -device intel-hda -device hda-output,audiodev=snd0 \
      -drive "file=gateq.img,format=raw,if=none,id=d0" \
      -device ahci,id=ahci -device ide-hd,drive=d0,bus=ahci.0 \
      -device isa-debug-exit,iobase=0xf4,iosize=0x04 2>&1)"
  rm -f gateq.img
  printf '%s\n' "$out" | grep -E 'FAIL|passed,' | tail -3
  printf '%s' "$out" | grep -q SELFTEST_PASS
}
par_start "the same checks on q35, with pcie and ahci" selftest_q35

# --- and on four processors ------------------------------------------------
#
# Both runs above have one, and the half of [processors] that needs another skips
# itself there: a second processor coming up, work handed to it and joined,
# a lock two of them contend for, and handed work keeping its processor
# while there are programs to run. It ran only when somebody remembered to
# pass -smp by hand, which is how a flush that waited seconds for a busy
# processor went unnoticed by every check here.
selftest_smp() {
  rm -f gates.img
  head -c 33554432 /dev/zero > gates.img
  local out
  out="$(timeout 300 "$QEMU" -kernel build/zelr.bin -m 256 -smp 4 -no-reboot \
      -display none -serial stdio -append selftest \
      -drive "file=gates.img,format=raw,if=ide,index=0" \
      -device isa-debug-exit,iobase=0xf4,iosize=0x04 2>&1)"
  rm -f gates.img
  printf '%s\n' "$out" | grep -E 'FAIL|passed,' | tail -3
  printf '%s' "$out" | grep -q SELFTEST_PASS
}
par_start "the same checks on four processors" selftest_smp

# --- the shell, over the serial line --------------------------------------
shelltest() { keep timeout 400 bash tools/shell_test.sh; }
par_start "the shell answers over serial" shelltest

# --- and a line that arrives all at once ------------------------------------
#
# The receive FIFO's trigger was one byte, under which QEMU takes one byte
# and drops the rest of a burst. Everything above types slowly because of
# it; this types the way a paste does.
serialtest() { keep timeout 300 python tools/serialcheck.py; }
par_start "a line typed all at once arrives whole" serialtest

# --- the words on the kernel's command line -----------------------------------
#
# QEMU puts the kernel file's path in front of them, and from a checkout deep
# in folders that path filled the 128 bytes the kernel keeps: "console" was
# cut off and every harness waited for a prompt the desktop never gave.
argstest() { keep timeout 300 python tools/argscheck.py; }
par_start "the kernel hears its command line from a file deep in folders" argstest

# --- the black box, which needs two boots to check at all -----------------
#
# In fast rather than full because everything about running on real hardware
# depends on it: if this is broken, the first failure on a laptop is a black
# screen with nothing behind it, and every other check here is being run
# against a machine that can no longer explain itself.
bbtest() { keep timeout 400 bash tools/blackbox_test.sh; }
par_start "the boot log survives a reboot" bbtest

par_wait


if [ "$MODE" = "full" ]; then
  # --- the disks and the things written on them ---------------------------
  #
  # These run here rather than in fast because each one boots the machine
  # several times, and fast has to stay quick enough that it is actually
  # used. They are the first thing full does, because storage is where this
  # project's last several real bugs have been and there is no point
  # spending half an hour on the desktop harnesses if the disk is wrong.
  #
  # A disk image is one filesystem written across the whole of a disk, and
  # every other test in this project uses one. None of what these cover is
  # reachable that way: a partition table, the variant of FAT that every EFI
  # System Partition uses, or a controller that is not AHCI or ATA.
  gpttest() { keep timeout 600 bash tools/gpt_test.sh; }
  par_start "gpt is read, and refused when it does not add up" gpttest

  fat32test() { keep timeout 600 bash tools/fat32_test.sh; }
  par_start "fat32 is read and written, and survives a reboot" fat32test

  nvmetest() { keep timeout 600 bash tools/nvme_test.sh; }
  par_start "nvme is a disk, partitioned and not" nvmetest

  # Copy and paste, which needs a real key press on real hardware to check
  # at all: the control bit has to survive the keyboard driver, the window
  # manager and a system call, and each of those has dropped it.
  cliptest() { keep timeout 400 python tools/clipcheck.py; }
  par_start "copy and paste moves text out of a program" cliptest

  # And the kernel's own checks once more, on the third driver. The block
  # layer splits a request differently for each one, and that splitting is
  # what was silently broken on AHCI for as long as it existed.
  selftest_nvme() {
    rm -f gatenv.img
    head -c 67108864 /dev/zero > gatenv.img
    local out
    out="$(timeout 300 "$QEMU" -machine q35 -kernel build/zelr.bin -m 256 -no-reboot \
        -display none -serial stdio -append selftest \
        -drive "file=gatenv.img,format=raw,if=none,id=nv0" \
        -device nvme,drive=nv0,serial=zelr0001 \
        -device isa-debug-exit,iobase=0xf4,iosize=0x04 2>&1)"
    rm -f gatenv.img
    printf '%s\n' "$out" | grep -E 'FAIL|passed,' | tail -3
    printf '%s' "$out" | grep -q SELFTEST_PASS
  }
  par_start "the same checks again, on an nvme disk" selftest_nvme

  par_wait
fi

if [ "$MODE" = "full" ]; then
  # --- every way the machine can be started -------------------------------
  #
  # BIOS and UEFI, disc and stick. This is where the bugs that only appear on
  # a stricter machine than QEMU have all been.
  boottest() { keep timeout 900 bash tools/iso_test.sh; }
  par_start "all four boot paths" boottest
fi

if [ "$MODE" = "screen" ] || [ "$MODE" = "full" ]; then
  # --- the parts only a screenshot can check ------------------------------
  shottest() { keep timeout 600 python tools/shotcheck.py; }
  par_start "the desktop reaches the screen" shottest

  termtest() { keep timeout 900 python tools/termcheck.py; }
  par_start "typing reaches the terminal" termtest

  desktest() { keep timeout 900 python tools/deskcheck.py; }

  # The only check in this project that says anything about whether zelr
  # would take a keystroke on a laptop. Everything else types over the serial
  # line or at a PS/2 keyboard, and a machine built this decade has neither.
  usbtest() { keep timeout 600 python tools/usbcheck.py; }

  # Machines that were interfered with while they were starting, which is
  # what people actually do and what nothing else here covered.
  inputtest() { keep timeout 600 python tools/inputcheck.py; }

  # Notes played, and then measured in a recording of what came out, which is
  # the only part of an audio driver that cannot report success while silent.
  soundtest() { keep timeout 600 python tools/soundcheck.py; }

  # The same notes out of the other controller. VMware gives a guest whose
  # kind it does not recognise an Ensoniq rather than HD Audio, and it does
  # not recognise this one, so the card most people will actually meet is
  # the one the check above does not touch.
  enstest() { keep timeout 600 python tools/enscheck.py; }

  # And the slider on the dock, which is the one place sound is a feature
  # rather than a driver: the note it plays is played at the level it was
  # just set to, so the check is that the quiet one is quieter.
  voltest() { keep timeout 600 python tools/volcheck.py; }

  # A stream's sound, by ear: a finished playlist from a server on the host,
  # fetched, taken apart, decoded and played by /bin/play, and the recording
  # measured for its pitch, its length and any gap where the card ran dry.
  playtest() { keep timeout 600 python tools/playcheck.py; }
  # And the same stream as fragmented MP4 under an initialisation segment,
  # as Twitch sends some channels now.
  playtest_fmp4() { keep timeout 600 python tools/playcheck.py --fmp4; }

  # A page's own film, by Media Source Extensions: a page from a server on
  # the host appends fragmented MP4 to a MediaSource given to a <video> and
  # plays it, and what the element told, the colours in its box and the
  # recording are looked at.
  msetest() { keep timeout 600 python tools/msecheck.py; }
  wavetest() { keep timeout 180 python tools/wavecheck.py; }

  # A machine with no network card joins a wireless network through the
  # shell and gets an address over it: the simulated access point as its
  # radio ("wlansim"), so everything but a card's driver is on the road.
  wifitest() { keep timeout 600 python tools/wificheck.py; }

  # And what a frame costs. The desktop sends the bands of the screen that
  # differ from the last one rather than all of it, and hands half of the
  # comparison to a second processor; both are easy to claim and easy to
  # break silently, because a screen that is drawn correctly the slow way
  # looks exactly like one drawn correctly the fast way.
  frametest() { keep timeout 600 python tools/framecheck.py; }

  # A stick with a filesystem on it, mounted and copied to and from.
  mounttest() { keep timeout 600 python tools/mountcheck.py; }

  # Files with the names they were given, across a restart, read back by
  # something that is not this kernel.
  nametest() { keep timeout 600 python tools/namecheck.py; }

  # And the machine turning itself off.
  powertest() { keep timeout 600 python tools/powercheck.py; }

  # The programs that come with it: a calculator checked by making it work
  # out a sum and then typing the answer in by hand, and a music player
  # checked by recording what came out of the machine.
  apptest() { keep timeout 600 python tools/appcheck.py; }
  shtest() { keep timeout 600 python tools/shcheck.py; }

  # Every number the desktop is drawn from is a line in a file now. This
  # asks the kernel to describe its own settings, writes one from the
  # console and watches the dock move, and then works the same control in
  # the settings window and watches the same thing happen. The last of
  # those is the one that matters: the window used to keep its own copy of
  # the list and delete from the file every key it had not heard of.
  settest() { keep timeout 600 python tools/setcheck.py; }

  # The picture decoders, the rasteriser and the layout, which are
  # arithmetic and need no screen at all. They are checked against answers
  # produced by somebody else's libraries on the host, and for a while
  # nothing ran them: ninety odd checks sitting in the image where only
  # somebody who knew their names would find them.
  pictest() { keep timeout 600 python tools/piccheck.py; }

  # The network, from the icon on the panel to an address. The reply comes
  # from QEMU's own DHCP server rather than from anything here, which is the
  # only reason getting one proves anything. Run twice, with a card and
  # without, because a panel that says the same either way reads nothing.
  nettest() { keep timeout 900 python tools/netcheck.py; }

  # And pages off a web server that is not part of this project, so what the
  # client gets right is measured against somebody else's implementation
  # rather than against another half of the same idea.
  webtest() { keep timeout 900 python tools/webcheck.py; }

  # And the browser on top of it: a page off that server, drawn, with its
  # links clicked and its history walked.
  #
  # One step, and quick now for a reason that has nothing to do with this
  # file: it used to sleep a fixed nine to fourteen seconds at every page it
  # visited. It was briefly three steps as well, which made it flaky and
  # starved whatever ran beside it -- every poll in there writes a two
  # megabyte screenshot, and three at once is a gigabyte of writes.
  # These checks can take over ten minutes even on an otherwise idle
  # host. Leave room for the last pages without changing any page timeout.
  browsertest() { keep timeout 1200 python tools/browsercheck.py; }

  # A page that does its work after it has been read: on a click, on a
  # timer, out of a file of its own, and from an answer it asked the
  # network for. Three of those four were working and unchecked, which
  # is how the readme came to say none of them existed.
  livetest() { keep timeout 700 python tools/livecheck.py; }

  # A page's WebSocket against the test server: echo, a close from either
  # end, an upgrade answered for the wrong key, a subprotocol, binary, and
  # what only the server can say (masked frames, pong, cookie and origin).
  wstest() { keep timeout 600 python tools/wscheck.py; }

  # Filling a form in and sending it, checked against what the server was
  # actually sent rather than against what the browser says it sent. The
  # second is the client marking its own work and passes just as happily
  # with the escaping wrong.
  formtest() { keep timeout 600 python tools/formcheck.py; }

  # What travels, rather than what is shown: a compressed body put back
  # together, a connection kept between requests, and a cookie that comes
  # back. The middle one is counted by the server, because a client that
  # opened one connection per request looks the same from inside itself.
  wiretest() { keep timeout 600 python tools/wirecheck.py; }

  # A server that takes the connection and never answers, and a network
  # where nothing outside answers at all. Either one used to stop the whole
  # machine for good: a network wait inside a system call spun on a clock
  # that only moves with interrupts on, and interrupts are off in there. The
  # same run checks that the program left waiting can be stopped, and that a
  # program cannot stop the kernel's own tasks.
  hangtest() { keep timeout 900 python tools/hangcheck.py; }

  # Files bigger than the buffers three programs used to read them into: a
  # copy and a move in the terminal, and an edit saved in Notes, each read
  # back off the disk image on this side byte for byte. Each used to lose
  # the end of the file without a word.
  bigfiletest() { keep timeout 600 python tools/bigfilecheck.py; }

  # The file manager's own copy, cut and rename, driven from the keyboard
  # and read back off the disk the same way. Files had no check of its own:
  # its copy and rename were only ever tested through the terminal's cp and
  # mv, which share nothing with it but the system calls.
  filestest() { keep timeout 600 python tools/filescheck.py; }

  # Notes from its keys: select all, copy, paste, save and undo, read back
  # off the disk. Its chords were typed into the text as control characters.
  notestest() { keep timeout 600 python tools/notescheck.py; }

  # The time zone, from the shell and from Settings' Time page: /sys/time,
  # the file, the date and the dock's clock follow it, and the console prints
  # nothing over the desktop.
  timetest() { keep timeout 600 python tools/timecheck.py; }

  # A machine whose clock says 2020 asks a time server on this side once it
  # has an address, and is told the real time; two that misbehave are not
  # believed.
  ntptest() { keep timeout 600 python tools/ntpcheck.py; }

  # Print Screen on the desktop, and the PNG it saves taken apart here and
  # held up against QEMU's own dump of the screen.
  printtest() { keep timeout 600 python tools/printcheck.py; }

  # Pictures: a PNG opened by name and from Files, the folder walked with the
  # arrows, each step counted on the screen by the picture's own colours.
  viewtest() { keep timeout 600 python tools/viewcheck.py; }

  # Pages on this machine: file: addresses, a page's sheet and picture read
  # beside it, a folder listed, Files opening a page, and a page off the
  # network refused a file its script asks for.
  localtest() { keep timeout 600 python tools/localcheck.py; }
  opentest() { keep timeout 600 python tools/opencheck.py; }
  menutest() { keep timeout 900 python tools/menucheck.py; }
  selecttest() { keep timeout 900 python tools/selectcheck.py; }
  historytest() { keep timeout 900 python tools/historycheck.py; }
  trashtest() { keep timeout 600 python tools/trashcheck.py; }
  ziptest_files() { keep timeout 600 python tools/zipcheck.py; }
  calendartest() { keep timeout 600 python tools/calendarcheck.py; }
  painttest() { keep timeout 600 python tools/paintcheck.py; }
  clocktest() { keep timeout 600 python tools/clockcheck.py; }
  locktest() { keep timeout 600 python tools/lockcheck.py; }
  searchtest() { keep timeout 600 python tools/searchcheck.py; }
  m4atest() { keep timeout 600 python tools/m4acheck.py; }
  musictest() { keep timeout 600 python tools/musiccheck.py; }
  idletest() { keep timeout 900 python tools/idlecheck.py; }
  zipmaketest() { keep timeout 600 python tools/zipmakecheck.py; }
  startlocktest() { keep timeout 600 python tools/startlockcheck.py; }
  sorttest() { keep timeout 600 python tools/sortcheck.py; }
  zoomtest() { keep timeout 600 python tools/zoomcheck.py; }
  gototest() { keep timeout 600 python tools/gotocheck.py; }
  noticetest() { keep timeout 600 python tools/noticecheck.py; }
  daytest() { keep timeout 600 python tools/daycheck.py; }
  detailtest() { keep timeout 600 python tools/detailcheck.py; }
  backtest() { keep timeout 600 python tools/backcheck.py; }
  walltest() { keep timeout 600 python tools/wallcheck.py; }
  shuffletest() { keep timeout 600 python tools/shufflecheck.py; }
  shapetest() { keep timeout 600 python tools/shapecheck.py; }
  helptest() { keep timeout 600 python tools/helpcheck.py; }
  windowshottest() { keep timeout 600 python tools/windowshotcheck.py; }
  alarmtest() { keep timeout 600 python tools/alarmcheck.py; }
  redirecttest() { keep timeout 600 python tools/redirectcheck.py; }
  tooltest() { keep timeout 600 python tools/toolcheck.py; }
  pipetest() { keep timeout 600 python tools/pipecheck.py; }
  sheettest() { keep timeout 900 python tools/sheetcheck.py; }
  filltest() { keep timeout 900 python tools/fillcheck.py; }
  wordstest() { keep timeout 900 python tools/wordscheck.py; }
  tartest() { keep timeout 900 python tools/tarcheck.py; }
  logictest() { keep timeout 900 python tools/logiccheck.py; }
  ordertest() { keep timeout 900 python tools/ordercheck.py; }
  difftest() { keep timeout 900 python tools/diffcheck.py; }
  greptest() { keep timeout 900 python tools/grepcheck.py; }
  sumtest() { keep timeout 900 python tools/sumcheck.py; }
  cuttest() { keep timeout 900 python tools/cutcheck.py; }
  arctest() { keep timeout 900 python tools/arccheck.py; }
  scripttest() { keep timeout 900 python tools/scriptcheck.py; }
  texttest() { keep timeout 900 python tools/textcheck.py; }
  counttest() { keep timeout 900 python tools/countcheck.py; }
  smalltest() { keep timeout 900 python tools/smallcheck.py; }
  calctest() { keep timeout 900 python tools/calccheck.py; }
  globtest() { keep timeout 900 python tools/globcheck.py; }
  deeptest() { keep timeout 900 python tools/deepcheck.py; }
  slidetest() { keep timeout 900 python tools/slidecheck.py; }
  choosetest() { keep timeout 900 python tools/choosecheck.py; }
  eventtest() { keep timeout 900 python tools/eventcheck.py; }
  picktest() { keep timeout 900 python tools/pickcheck.py; }
  downloadtest() { keep timeout 900 python tools/downloadcheck.py; }

  # The second boot of a machine, which is the one nothing else reaches:
  # every other check starts the kernel directly and never asks a firmware
  # to start from the disk the kernel formatted.
  boottest() { keep timeout 900 python tools/bootcheck.py; }

  # ctrl+f, and that what it finds is a word on the screen rather than a
  # program in a list. The desktop cannot read a window, so this is really
  # a check that the programs say what they are showing.
  findtest() { keep timeout 600 python tools/findcheck.py; }

  # The two card games on the screen. What the rules are worth is checked
  # inside the machine by cardtest, which ring3test runs; this is the half
  # that needs a window -- a Games row that opens onto something, cards
  # that reach the cloth, and a dealer that plays its own hand out.
  gametest() { keep timeout 900 python tools/gamecheck.py; }

  # That what the desktop composites is a frame a program had finished. A
  # window's pixels used to be the pixels the program was still writing, so
  # there was no moment at which a frame became finished.
  teartest() { keep timeout 600 python tools/tearcheck.py; }

  # A program the kernel was not built with, run by typing its name. The
  # loading was never the missing half: both shells looked in /bin and
  # nowhere else, and /bin is what is pasted into the kernel image.
  progtest() { keep timeout 600 python tools/progcheck.py; }

  # The power going out in the middle of a write. kernel/fat.c claims
  # there is no moment where neither the old file nor the new one is
  # live; this kills the machine to find out. Fifteen boots, so it is not
  # cheap and it is the only check of a claim that otherwise fails once,
  # on somebody's real disk, months later.
  crashtest() { keep timeout 900 python tools/crashcheck.py; }

  # A program built outside this repository, from sdk/ alone, on a volume
  # this repository wrote rather than one the kernel formatted. The one
  # check that says whether zelr can run software it did not write.
  sdktest() { keep timeout 600 python tools/sdkcheck.py; }

  # And the same again in standard C, against sdk/libc, with no mention of
  # zelr anywhere in the program. sdkcheck proves the SDK is enough;
  # this proves a program nobody wrote for this machine can run on it, and
  # checks what it printed rather than only that it printed.
  libctest() { keep timeout 600 python tools/libccheck.py; }

  # Programs on more than one processor. Invisible on a machine with one,
  # so this is the one check that asks for four.
  smptest() { keep timeout 600 python tools/smpcheck.py; }

  # https against the actual web. Everything else about TLS is checked
  # against fixed answers, which proves the arithmetic and cannot prove that
  # a real server will talk to it. This needs a working connection and fails
  # without one, on purpose: a machine that cannot reach the web should not
  # be reporting that its https works.
  tlstest() { keep timeout 900 python tools/tlscheck.py; }

  # YouTube and Twitch, read from the data in their pages and from Twitch's
  # API, and a Google search answered by DuckDuckGo, against the real sites.
  # sitetest checks the reader against pages of their shape; only the sites
  # can say whether they still send that shape. Outward, like tlscheck, and
  # failing without a connection for the same reason.
  sitetest() { keep timeout 900 python tools/sitecheck.py; }

  # The H.264 decoder against live streams, which have what Windows' own
  # encoder never makes (the 8x8 transform, temporal direct, weighted
  # prediction, several references): every rendition of a live channel
  # decoded by Windows and by zelr's decoder built for the host, frame by
  # frame. Outward, like sitecheck, and failing without a connection.
  par_start "the windows go where they are told" desktest
  par_start "a usb keyboard and mouse are found and used" usbtest
  par_start "input survives being touched during boot" inputtest
  par_start "notes come out at the pitch they were asked for" soundtest
  par_start "and out of the ensoniq as well" enstest
  par_start "the volume slider can be heard changing the volume" voltest
  par_start "a stream is heard whole and at its pitch" playtest
  par_start "a stream of fragmented MP4 is heard and seen" playtest_fmp4
  par_start "a page plays a film by media source extensions" msetest
  par_start "the browser plays stereo PCM and controls its volume" wavetest
  par_start "a machine joins a wireless network and gets an address" wifitest
  par_start "a frame sends the part of the screen that changed" frametest
  par_start "a usb stick mounts, and files copy off it" mounttest
  par_start "files keep the names they were given" nametest
  par_start "the machine turns itself off" powertest
  par_start "an address is asked for and arrives" nettest
  par_start "pages come back off a real web server" webtest
  par_start "https works against the real web" tlstest
  par_start "youtube and twitch are read, and a google search answered" sitetest
  # Not here: "live streams decode as windows decodes them" (h264check.py).
  # It builds two Windows programs with zig (mfh264.exe on Media Foundation,
  # h264native.exe) and runs them, and Windows' Smart App Control flags a
  # freshly built program that nobody has signed. The decoder is still
  # checked exactly against Windows' answers, kept in h264data.h, by h264test
  # inside the machine (ring3check).
  par_start "the browser shows a page and follows a link" browsertest
  par_start "a page does its work on a click, a timer and an answer" livetest
  par_start "a page's websocket talks to a server both ways" wstest
  par_start "a form is filled in and arrives as it was filled in" formtest
  par_start "bodies arrive compressed and connections are kept" wiretest
  par_start "a server that never answers does not stop the machine" hangtest
  par_start "big files are copied, moved and saved whole" bigfiletest
  par_start "the file manager copies, moves and renames" filestest
  par_start "the text editor's keys copy, paste, save and undo" notestest
  par_start "the clock is told in the zone the machine is in" timetest
  par_start "a clock that is wrong is set from a time server" ntptest
  par_start "print screen saves the screen as it is" printtest
  par_start "a picture is shown, and its folder walked" viewtest
  par_start "pages on this machine open, and the web cannot read them" localtest
  par_start "a link opens in a window of its own" opentest
  par_start "the browser's right button menu does what its rows say" menutest
  par_start "words dragged over are selected and copied" selecttest
  par_start "the browser keeps, lists and suggests where it has been" historytest
  par_start "a file deleted in Files waits in the trash" trashtest
  par_start "an archive is gone into, opened from and extracted" ziptest_files
  par_start "the calendar knows today and keeps a note for a day" calendartest
  par_start "paint opens a picture, saves it and takes a stroke back" painttest
  par_start "the clock tells other places' time, times and rings" clocktest
  par_start "the screen locks, and only its password opens it" locktest
  par_start "files finds a name in every folder below" searchtest
  par_start "music plays an m4a and an aac, each channel at its pitch" m4atest
  par_start "music from its keys, the next by itself, a pause that loses nothing" musictest
  par_start "the screen locks by itself when nobody is there" idletest
  par_start "files makes a zip that another system reads" zipmaketest
  par_start "a machine with a password starts locked" startlocktest
  par_start "files sorts by name, size and date" sorttest
  par_start "a picture zoomed, moved about and turned" zoomtest
  par_start "notes goes to a line and keeps the indent" gototest
  par_start "the notices given are kept and listed" noticetest
  par_start "the desktop says the day's calendar note" daytest
  par_start "files counts what a folder holds" detailtest
  par_start "the terminal looks back through its lines with ctrl+R" backtest
  par_start "a picture made the wallpaper and taken away" walltest
  par_start "music repeats and shuffles its list" shuffletest
  par_start "paint draws lines, rectangles, ellipses and fills" shapetest
  par_start "help lists every key, narrowed as you type" helptest
  par_start "alt+print screen saves the front window alone" windowshottest
  par_start "an alarm is said and rung at its minute" alarmtest
  par_start "the terminal sends output into a file" redirecttest
  par_start "the terminal's cal, du and df" tooltest
  par_start "the terminal hands one command's output to the next" pipetest
  par_start "a spreadsheet works its formulas out and keeps them as CSV" sheettest
  par_start "a spreadsheet moves references as a formula is filled and pasted" filltest
  par_start "paint puts words on the paper in the desktop's typeface" wordstest
  par_start "files reads tar, .tar.gz, .tgz and .gz" tartest
  par_start "a spreadsheet compares, joins words and decides" logictest
  par_start "a spreadsheet puts rows in order" ordertest
  par_start "the terminal compares two files, and counts lines alike" difftest
  par_start "the terminal's grep finds words in any case and in every folder below" greptest
  par_start "the terminal sums a file as other systems do, and finds where two differ" sumtest
  par_start "the terminal cuts fields out of lines and turns letters into others" cuttest
  par_start "the terminal takes archives apart and makes zips" arctest
  par_start "the terminal runs a file of its lines, with the words given and names set" scripttest
  par_start "a spreadsheet takes words apart and finds words in words" texttest
  par_start "a spreadsheet counts and adds up what meets a criterion" counttest
  par_start "the terminal's small tools count, number, turn round, name and touch" smalltest
  par_start "the calculator keeps a number aside and takes square roots" calctest
  par_start "the terminal's * and ? stand for the names they match" globtest
  par_start "programs work in a folder deeper than 127 bytes" deeptest
  par_start "pictures shows a folder as a slideshow" slidetest
  par_start "files chooses several and moves them together" choosetest
  par_start "a time in the calendar rings at its minute" eventtest
  par_start "notes opens another file chosen from a list" picktest
  par_start "a download bigger than the browser holds is saved whole" downloadtest
  par_start "a machine still starts once it has formatted its disk" boottest
  par_start "ctrl+f finds a word that is on the screen" findtest
  par_start "a deal reaches the cloth and the dealer plays it out" gametest
  par_start "what is on the screen is a frame that was finished" teartest
  par_start "a program on the disk runs by typing its name" progtest
  par_start "a file survives the power going out mid-write" crashtest
  par_start "a program built outside the tree runs on the machine" sdktest
  par_start "and one written in nothing but standard C" libctest
  par_start "programs run on more than one processor" smptest
  par_start "the programs it ships with do what they say" apptest
  par_start "a shell, with pipes and redirection" shtest
  par_start "a setting written by hand reaches the screen" settest
  par_start "the decoders and the layout, with no screen at all" pictest

  par_wait
fi

# --- tidy up after ourselves ----------------------------------------------
#
# After ourselves, and not after anybody else. The working files carry the
# process id of the check that made them, and each check removes its own on
# the way out. This sweep is only for the ones left behind by a run that was
# killed, so it has to leave alone anything newer than the moment this run
# started: that is somebody else's, still in use, and deleting it produces a
# builder that cannot find its input, in another terminal, minutes later.
# Which is the failure the process id in those names was added to prevent,
# reintroduced here by a wildcard.
stale() {
  find . -maxdepth 1 -name "$1" ! -newermt "@$started_at" -delete 2>/dev/null
}
rm -f gate.img gateq.img gatenv.img deskcheck.img termcheck.img shotcheck.img sel.img blackbox.img 2>/dev/null
for pat in 'gpttest.*.img' 'fat32test.*.img' 'nvmetest.*.img' 'clipcheck.*.img' \
           'shotcheck.*.img' 'termcheck.*.img' 'deskcheck.*.img' 'usbcheck.*.img' \
           'fat32probe.*.txt' 'fat32high.*.txt' 'hangcheck.*.img' 'mounttrace.*.log' \
           'bigfile.*.img' 'bigfile.*.big' 'bigfile.*.huge' \
           'files.*.img' 'files.*.letter' 'files.*.zeta' 'files.*.box' \
           'webcheck.*.pcap' 'sitecheck.*.img'; do
  stale "$pat"
done
rm -f build/*.ppm 2>/dev/null

echo
took=$(( $(date +%s) - started_at ))
if [ "$failures" -eq 0 ]; then
  echo "gate ($MODE): everything passed in $((took / 60))m $((took % 60))s"
  exit 0
fi
echo "gate ($MODE): $failures failed, after $((took / 60))m $((took % 60))s"
exit 1
