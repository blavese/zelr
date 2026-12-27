# zelr

A 64-bit operating system written from scratch for x86. It boots itself off a
disc or a USB stick, through BIOS or UEFI, drives a framebuffer, manages its
own memory, preempts its own tasks, and starts every processor the firmware
describes.

It routes its interrupts through the IOAPIC, finds an NVMe, SATA or ATA disk,
reads the GPT on it, keeps files in directories on a FAT16 or FAT32 volume,
talks to the internet over its own TCP/IP stack, opens an https connection
with its own TLS (1.3, and 1.2 for a server with nothing newer) and checks
the certificate at the other end against its
own root store, takes input from PS/2 and USB, and runs a desktop whose
programs are real ring 3 processes.

### First steps on the Glass desktop

| To do this | Try this |
| --- | --- |
| Resize or tile a window | Drag a border or corner. Alt+Left and Alt+Right tile halves. Alt+1 through Alt+4 tile corners. Alt+Down restores. |
| Personalize your workspace | Drag shortcuts across the wallpaper or onto the dock. Drag a pin to reorder it. Alt+D shows or restores the desktop. |
| Adjust the display | Open Settings > Screen. Choose Auto fit on supported adapters. A manual preview reverts after 15 seconds unless you keep it. |
| Change the appearance | In Settings > Colours, switch from Glass to Modern or Built. Ctrl+G searches Settings. |
| Check sound | Open Settings > Sound. Test each speaker, use M to mute and the Left and Right arrows to adjust volume. |
| Get online in a VM | Connect the host to your network and use a virtual Ethernet adapter with NAT. Check the guest address in Settings > Network. |
| Browse | Ctrl+L focuses the address bar. Ctrl+T opens a tab. Ctrl+Shift+A searches tabs. Ctrl+G finds text on the page. |
| Browse privately | Ctrl+Shift+P opens a private tab. Ctrl+, opens browser settings. Private visits stay out of history. Bookmarks and saved files remain. |
| Watch local video | Open an MP4 in Files. Hover over the timeline to preview a time. Ctrl+J accepts 1:12, 80% or +30. Ctrl+K pauses and Ctrl+M mutes. |

**Current limits.** Switching tabs can reload a page. Some sites require
browser features Zelr lacks, and YouTube verification can stop playback
after about a minute. Wi-Fi joining has been tested with the simulated
radio. Physical wireless cards still need drivers. Display auto-fit
depends on the adapter and the host sending a supported mode.

![the zelr desktop](docs/desktop.png)

<table>
<tr>
<td width="50%"><img src="docs/launcher.png" alt="the launcher open over a terminal"></td>
<td width="50%"><img src="docs/files.png" alt="the file manager in front of the terminal"></td>
</tr>
<tr>
<td align="center"><sub>the launcher, animating open over a running terminal</sub></td>
<td align="center"><sub>two windows, and which of them has focus</sub></td>
</tr>
<tr>
<td width="50%"><img src="docs/paint.png" alt="the paint program with three strokes drawn"></td>
<td width="50%"><img src="docs/settings.png" alt="the settings program showing accent colours"></td>
</tr>
<tr>
<td align="center"><sub>paint, a ring 3 process like everything else</sub></td>
<td align="center"><sub>the theme, which changes as you touch it</sub></td>
</tr>
<tr>
<td width="50%"><img src="docs/wallpaper.png" alt="an animated wallpaper with the windows along the panel"></td>
<td width="50%"><img src="docs/maximised.png" alt="a terminal filling the whole screen with the panel gone"></td>
</tr>
<tr>
<td align="center"><sub>one of the six wallpapers that move, with the windows swept off it</sub></td>
<td align="center"><sub>and the panel tucked away for a window that wanted the screen</sub></td>
</tr>
<tr>
<td width="50%"><img src="docs/monitor.png" alt="the system monitor showing processor use and a task list"></td>
<td width="50%"><img src="docs/calc.png" alt="the calculator showing 19.5 over the system monitor"></td>
</tr>
<tr>
<td align="center"><sub>what the machine is doing, thirty seconds of it</sub></td>
<td align="center"><sub>and 78 / 4, worked out without a floating point unit</sub></td>
</tr>
</table>

![a web browser showing a page fetched over http](docs/browser.png)

<sub>a web browser: that page came off a real web server, over this system's
own TCP, and was parsed and laid out by the program showing it</sub>

![ctrl and f, with the word it found lit on the page](docs/find.png)

<sub>ctrl and f, which looks through what is on the screen rather than
through a list of programs: there is no text in a picture of text, so the
browser says what words it laid out, the desktop counts them, and the
browser paints behind the one it was taken to</sub>

Every one of those was photographed by `tools/shots.py`, which boots the
machine, drives it, and saves what came out. They are not mockups and they do
not go stale quietly.

It is not a clone of anything. About 139,600 lines in all, of which 47,200
are generated data that nobody types: the font coverage, the root certificate
store, the typeface at every size a browser might ask for. What is left is
roughly 42,600 hand-written lines of kernel, bootloaders and headers, 33,300
of ring 3 programs and the SDK they are built with, and 16,500 of build and
test tooling. No borrowed libc -- the one in `sdk/libc` was written here like
everything else -- no runtime dependencies, and nothing borrowed from another kernel:
every driver, the filesystem, the bootloader, the image writer and the font
are written here, from the specifications where there is one and from scratch
where there is not.

The one exception, since "from scratch" invites the question: `zelr.exe`, the
Windows launcher, is a C# program that bundles the .NET runtime, which is
most of its 172 MB. The kernel inside it is about 7 MB, most of that the
programs packed into it. Nothing third party
runs on the machine zelr boots.

## running it on Windows

To run 0.232.6, download **zelr.iso** from the
[release page](https://github.com/blavese/zelr/releases/tag/v0.232.6)
and boot it as a virtual DVD in QEMU. Give the machine at least 512 MiB
for browsing and attach Intel HD Audio for sound. From the directory
where the ISO is saved, with QEMU on the path, run

    qemu-system-x86_64 -m 1024 -cdrom zelr.iso -boot d -nic user,model=rtl8139 -device intel-hda -device hda-output

The graphical boots in `run.sh` and `zelr.bat` include the sound card.

The Windows launcher **zelr.exe** is available with
[0.232.0](https://github.com/blavese/zelr/releases/tag/v0.232.0).
It runs the older kernel bundled inside that file.

The launcher checks for QEMU, the emulator zelr boots on, and offers to install
it from Microsoft's package manager if it is missing. Then press Start and a
black window opens with the operating system running in it. Type `guide` when
you get there. The machine it starts has a gigabyte of memory, which QEMU takes
from Windows only as zelr uses it: the browser needs a few hundred megabytes for
a site like GitHub, and a program that runs out of memory is stopped with a
notice on the desktop saying so.

It runs as a normal user, needs no administrator rights, and cannot affect
Windows: the kernel only ever sees the pretend machine QEMU gives it. Your
files live in a disk image under `%LocalAppData%\zelr`.

It opens the desktop by itself, with a terminal on it. Escape leaves that
for the console, and `desktop` at the console goes back. Both directions are
there because both are useful: the desktop is what a machine with a screen
should do when you switch it on, and the console is what you want when you
are driving it down a serial line or something has gone wrong.

A terminal opens, over a desktop with icons down the left of it. Click the
name at the left of the dock, or the wallpaper, for the launcher: the
programs by kind -- a file manager, an editor, a spreadsheet, paint, settings, a system
monitor, a music player, a calculator, a calendar, a clock, a web browser,
a picture viewer, Help (every key, narrowed as you type), two card games, and
what the machine is made of, with a field in it that narrows the list as
you type. Press
ctrl and f, or the magnifier in the tray, to look for a word that is on the
screen rather than for a program to start. A notice the desktop shows above
the dock is kept: alt and n lists the last twelve with the time each came,
newest first, and the terminal's `notice TEXT` puts one up, a script's way
of saying it has finished. The desktop says the day's note from the
calendar as a notice when it opens and when the date turns over, and keeps
alarms: `alarm 07:30 wake up` in the terminal, and at that minute the
desktop says it and rings, whatever is open (`alarm` lists them, `alarm
clear` takes them away; they are /home/alarms, a line each). A part of a
day's note in the calendar that begins with a time ("14:30 the dentist",
parts parted by ;) is said and rung at that minute of that day as well. Alt and l (or Lock the screen in
the launcher) locks the screen behind a password set on Settings' Lock page;
it is kept as a salted SHA-256, never as itself, and nothing gets round the
lock but the password: not the pointer, not alt and Escape. The same page
sets how many minutes with nobody there before it locks by itself; sound
playing counts as somebody there, so a film or an album is not locked
away. With a password set the machine starts locked, so a restart does not
get round it: the desktop opens locked, and the console (started with the
word console, or reached before the desktop) asks for the password before
it takes a command, showing stars for what is typed. In the editor, ctrl and z
takes back a change and ctrl and y puts it back again; ctrl and h opens a
bar to find a word in the file and replace it, one at a time or every one at
once (ctrl and r), whatever its case; ctrl and o opens another file, chosen
from a list of the folder's folders and files, the one open chosen first
(Return opens, Backspace goes up, Escape lets it go; letters typed choose the name they begin, or are a
path, a new file's too), and says so first if the one open has changes not
saved; ctrl and g goes to a line by its
number, and Return starts the new line with the spaces the one before began
with. Paint keeps what is drawn: ctrl and s
saves it as a PNG (`paint FILE.png` opens one to draw on, and saves back to
it), ctrl and o opens another, chosen from a list of the folder's PNG files
(said first when what is drawn is not saved), and ctrl and z takes back the
last stroke. Beside the brushes are a
line, a rectangle and an ellipse, each dragged out and shown as it is
dragged, and a fill that spreads the colour over what it is clicked on
(also B, L, R, E and F). T puts words on the paper: click and type, in the
desktop's own typeface at 13, 15 bold, 20 or 40 pixels by the brush's
size, until Return or a click elsewhere; ctrl and z takes them back. Sheet, in the Productivity list, is a
spreadsheet: 26 columns by 200 rows, each cell a number, words, or = and a
formula of numbers, cells (B3), + - * / and brackets, and SUM, AVG, MIN,
MAX and COUNT of ranges (A1:C9). A formula compares (= <> < > <= >=, which
give TRUE or FALSE), joins words with & (="Total: "&B9), holds words in
quotes, and knows IF, AND, OR, NOT, ROUND, ABS and LEN. Ctrl and t puts the
rows from the chosen one down in order by its column (numbers, then words,
then errors, empty cells last), and again on the same column the other
way; each row moves whole, its formulas with it. Every cell is worked out again after any
change, and one that cannot be says why: #div/0, #cycle for a cell that
comes back to itself, #value for words in a sum, #ref, #name, #error. Tab
and Return move on as they do in other spreadsheets, F2 changes a cell,
ctrl and g goes to one by its name, ctrl and s keeps the sheet as CSV
(formulas as typed) and ctrl and o opens another, chosen from a list of the
folder's .csv files or typed; Files opens a .csv there. ctrl and d fills a cell from the one above it and ctrl and r from
the one to its left, and a cell copied with ctrl and c and pasted elsewhere
with ctrl and v, each with its references moved as far as it moved, but a
part with a $ before it ($A$1, A$1); one moved off the sheet says #ref. A
cut and paste keeps its references where they were. Drag a title bar to move a
window; the three buttons at its right put it away, fill the screen, or
close it.
Drag any edge or corner of a resizable window to change its size. Drag a
title bar to the left or right edge for a half, to the top to maximize, or
into a screen corner for a quarter. The highlighted area shows where the
window will land. Press Escape while moving or resizing to cancel.
Alt+1 and Alt+2 select the upper corners, left to right.
Alt+3 and Alt+4 select the lower corners. Alt+Left and Alt+Right select
halves. Alt+Up maximizes. Alt+Down restores the original size and position
or minimizes a free window. Alt+Tab switches windows and Alt+Shift+Tab
steps backwards. Alt+M minimizes, Alt+F fills the screen and Alt+Q closes
the window. Alt+D shows the desktop. Press it again while the desktop is
clear to restore the windows in order. Windows you had already minimized
stay minimized. Shaking a window sends the others away. Escape puts away
whatever the desktop has open, then goes to a program that has a use for it
-- the browser, the file manager, the calculator, blackjack -- and otherwise
returns to the shell; alt and Escape returns to the shell from anywhere.

Print Screen saves the screen as a PNG in `/home/pictures` (with Alt, the
window in front alone, frame and all, as "window" and the time), named by the
time, and says so in a notice above the dock for a few seconds, as any
program can (the browser does when it saves a download); the kernel compresses it with a deflate of its own (it had only ever
inflated), so a screen is a hundred kilobytes or so rather than two and a
third megabytes. Pictures, in the launcher's Media list, shows a PNG, JPEG,
GIF or WebP with the browser's decoders, fitted to the window, and the
arrow keys walk the rest of its folder; Files opens a picture there. + and
- make it twice or half the size (up to eight times), 0 fits it again, the
arrows or a drag move about one bigger than the window, and r turns it a
quarter to the right. W makes it the wallpaper, covering the screen; a
wallpaper chosen in Settings, or "take it away" there, puts it back. Ctrl
and o shows another picture, chosen from a list. S shows
the folder as a slideshow, three seconds a picture and the first again
after the last, until S again or an arrow. The
browser opens pages on the machine too: a path typed into its bar or handed
over by Files is a `file:` address, a page's sheets and pictures are read
from beside it, and a folder is shown as a page of what is in it, folders
first, with sizes, when each was written and a link up. An MP4 on the
disk plays in it, and Files opens one there. A page from the web cannot
reach them: it cannot link to one. No page's scripts are given one, whether
the page came from the web or from the disk, since a page saved from the
web and opened here is a page on the disk.

**Quick settings.** Click the speaker by the clock to adjust volume or open
Sound settings. With the panel open, use the arrow keys or scroll wheel
to adjust volume in steps of five. Press M or Space to mute and restore
the previous level. Right-clicking the speaker also toggles mute.
Click the network icon to open Network or Wi-Fi settings or request an IP
address. Network > Copy details puts the local IPv4 configuration and
traffic counters on the clipboard.

Drag across the wallpaper to select icons. Right-click the wallpaper for
the desktop menu. The launcher includes the power controls.

**Advanced settings.** Settings > Everything reads the kernel's list of
controls. Search for a setting with Ctrl+G to change the dock height, icon
size, window borders, animation timing or double-click interval. The
desktop stores these preferences in `/zelr.cfg`.

**Personalize the desktop.** Drag shortcuts across the wallpaper. Draw a
box around several or Ctrl+click them to select a group, then drag any
selected icon to move them together. Escape cancels a drag. Dropping
onto another shortcut leaves the whole group where it started. To go back
to the original layout, right-click the wallpaper and choose Arrange icons.

Drag a desktop app to the dock to pin it. Drop it over a pin to insert
it there. Dragging a group to the dock adds the unpinned apps together.
The Trash is a folder and stays on the desktop. Right-click a launcher
entry or a running app on the dock to toggle its pin. Drag a pin onto
another to reorder the row. Ctrl+click an app to start another copy.
Ctrl+Alt+1 through Ctrl+Alt+9 activate the first nine pins. Ctrl+Alt+0
activates the tenth. Some VM hosts reserve these key combinations.
In Settings > Colours you can switch from Glass to Modern or Built.
Press Ctrl+G in Settings to search for a control.

**Sound.** Settings > Sound lets you test each speaker separately.
Press Left or Right to adjust volume by five points and M to toggle mute.
Use Speaker balance to favour one side. Set it to 50 for equal levels,
0 for left only or 100 for right only. Mono audio combines the channels
before applying balance, so you can listen through one earbud. Swap left
and right corrects reversed speakers. Reset stereo restores equal levels
and the original channel order without changing volume. The controls
apply to all apps and the test tones. The L and R meters show peaks in
the outgoing audio. If the bars move but the speakers stay silent, check
the output device and the VM's host audio settings.

**Network.** Settings > Network shows your adapter, address, router and DNS
server. Request or refresh an IPv4 address there while you keep working.
If DHCP times out during a refresh, the current address stays in place.
The DHCP line in /sys/net reports idle, requesting, configured or failed.

Open Wireless to scan with a supported radio. The strongest networks
appear first. Choose a name, enter the WPA2 password and press Enter.
Escape clears the password. Zelr refuses a name advertised with conflicting
security settings. In a VM, connect the host to Wi-Fi and use a virtual
Ethernet adapter. The built-in simulated radio is for testing.

**Time zone.** On a fresh system, Settings > Time uses the time zone supplied
by your router if it sends DHCP option 101 and Zelr recognizes the name.
No location service is contacted. Otherwise the dock shows UTC. Choose a city
to override the router, or choose Use automatic to follow the network again.
A hardware clock set to local time needs a fixed zone. Existing manual choices
are preserved, including UTC. The shell commands `zone`, `zone list`,
`zone Asia/Tokyo` and `zone auto` show the current source, list supported
zones, choose a fixed zone and restore automatic mode. See `/sys/time` for
the local time, UTC, offset and source.

A file says
when it was written and made, in that same local time as FAT keeps it: the
shell's and the terminal's `ls -l` show it, and so does Files beside the
file chosen. Delete in Files puts a thing in the trash (`/home/trash`, in
its list of places and an icon on the desktop) rather than taking it off
the disk: ctrl+z there puts
it back where it came from, and Delete there, or ctrl+delete for all of it,
deletes for good on a second press. A stick's files are deleted for good,
as before. A .zip is gone into in Files like a folder: what is in it is
listed from the archive's own directory, a file in it opens (taken out into
`/tmp` first), and ctrl+E takes all of it out into a folder beside it, each
file checked against the CRC-32 the archive kept. Stored and deflated files
are read, which is nearly every archive; one locked with a password or
compressed some other way is refused saying so, and a name that would write
outside the folder is not written. A .tar, .tar.gz or .tgz is gone into and
taken out the same way (ustar, with GNU's and pax's long names; links are
left out), and a .gz of one file holds that file, which ctrl+E puts beside
it; a gzip is checked against its CRC-32 when it is opened. The other way, ctrl+K (or Make a zip in
the File menu) makes NAME.zip beside the file or folder selected, with
everything below it, each file deflated where that makes it smaller and
kept as it is where it does not; another system's zip tools read it. Home
and End go to the top and the bottom of the list. The View menu, or ctrl+1,
2 and 3, sorts it by name, by size (the largest first) or by date (the
newest first), folders always at the top. ctrl+P (or Details in the File
menu) says how big a folder is, counting its files, folders and bytes all
the way down, or a file's size and when it was written. Insert marks the
entry chosen and moves to the next, and ctrl+A marks every one (again,
none); copy, cut, paste, Delete and ctrl+P then take everything marked
together. In Files, / puts the keyboard in the
filter, which narrows the folder as you type; Return there looks in every
folder below it for names with those letters in them, and lists what it
finds by its path, to open, copy or put in the trash. Settings' Storage page says how much of the disk and of a stick
is used, as the kernel counts it (`/sys/storage`), and what the trash is
holding, with a button that opens Files on it. The machine's own clock is taken to keep UTC, as QEMU's does;
one that keeps local time instead, as Windows keeps the clock of a machine
it shares, is a switch on the same page, and the time is worked out from it
with the zone. And once the machine has an address it asks a time server
(SNTP, pool.ntp.org unless the file names another), so a clock a flat
battery put back years is corrected before the browser checks its first
certificate; the clock itself is never written, and the shell's `timesync`
asks again.

Everything on that desktop except the system info window is a separate
program running in ring 3. Settings cannot reach into the window manager at
all; it writes a file, and the window manager reads it, which is why the
desktop changes colour while the settings window is still open.

In the terminal, which is itself one of those ring 3 programs:

    tree /                 the whole filesystem
    cat /sys/memory        what is allocated, worked out as you read it
    ps                     what is running
    run hello              start another program and wait for it
    theme amber            and it is remembered next time
    cal 2 2028             a month, Monday first (this month with nothing)
    du /home               the bytes, files and folders below a folder
    df                     how much of the disk and of a stick is used
    diff old.txt new.txt   the fewest lines taken out and put in, with their numbers
    sort list | uniq -c    how many times each line comes
    grep -ri todo /home    every line with todo in it, any case, in every file below
    sha256sum zelr.iso     a file's SHA-256, to compare with the one published
    cmp a.img b.img        the first byte and line two files differ at
    cut -d, -f2 t.csv      the second field of each line
    cat t.csv | tr a-z A-Z the same in capitals
    unzip -l site.zip      what is in a zip, tar or .gz; unzip takes it out
    zip notes.zip notes    a folder and everything in it into a new zip
    source tidy.sh /home   a file of these lines run in turn, /home as its $1
    set dest /home/backup  a name, put in wherever $dest is written
    seq 10 | tac | nl      and seq, nl, tac, rev, basename, dirname and touch

The terminal's own commands can send what they say into a file: `ls >
list.txt` writes it, `>>` adds to what is there, and anything that goes
wrong is still shown rather than written. A `|` hands what one says to the
next, which reads it where it would have read a file: `cat names.txt |
sort | head 3`, or `help | grep file | wc` (cat, head, tail, wc, grep, sort,
uniq, sha256sum, cut and tr read it). Words in double quotes are one word,
the quotes left out: `grep "two words" notes.txt`. A word with * or ? in it
stands for the names it matches, in order: `cat notes/*.txt`, `rm *.tmp`. Tab completes commands and paths, up and down walk through history, ctrl+R
looks back through it for a line with a word in it (ctrl+R again for the
one before, Return to run it, an arrow to change it first, ctrl+G to let
it go), and PageUp scrolls back.

    mkdir work
    cd work
    write notes hello
    cat notes

    get example.com / page.html
    cat page.html

That downloads a live web page over TCP and saves it to a disk that survives
closing the window. Over https unless the address says otherwise, which is
the other way round from where this started. A machine with a card asks for an address at startup, so
there is nothing to do first; `dhcp` asks again, for when there was nothing
to answer the first time. `browser example.com`,
or the browser in the launcher, shows the same page laid out rather than as
markup. Anything typed at it that is not an address is something to look
for, so `browser how an operating system boots` comes back with results, and
clicking one goes to the page. Middle-click or Ctrl+click a link to queue
it in a background tab. Shift+click opens another window in regular browsing.
Ctrl+N opens another window on the start page. A page's own `window.open`
opens one too, when it is asked for in the reader's click or key and not
otherwise. The right button opens a menu of what can be done with what is
under it: a link opened, opened in a window of its own, its address copied
or what it links to saved; a picture opened, its address copied or saved;
and the page itself, back, forward, reloaded, saved or its address copied.
Ctrl+L selects the address. Type part of a page title or URL. Tab and
Shift+Tab cycle through matches. Enter on a Switch tab result activates
the existing tab. Private suggestions are limited to other private tabs.
On a page, Tab moves between form controls and Enter or Space activates a
focused button. Forms send the selected button's name and value.

In the address bar, Ctrl+C copies the address and Ctrl+X cuts it.
Ctrl++ and Ctrl+- change the text size. Ctrl+0 resets it.
Ctrl+G starts a page search and repeats it. Ctrl+Shift+G goes back a match.
Escape closes the search. F5 or Ctrl+R reloads the current page even if you
have started typing a different address. Back and Forward restore your
scroll position where the new page height allows it.

A page that draws a menu of its own is told first (`contextmenu`) and may
keep the button for it. Dragging across a page selects its words, whole
words from where the button went down to where the pointer is; ctrl+C
copies them, a line apart where the page has them on lines apart, ctrl+A
selects every word, and the right button's menu offers to copy them or to
look them up. A double click selects the word under the pointer and a
triple click its paragraph; the page hears `dblclick` as well. Where it has been is kept
on the disk and listed a day at a time at about:history, and as an address
is typed the bar suggests the bookmarks and then the history that match it.
The start page has search, quick links, bookmarks and recent visits.
Select **New private tab** to open a separate start page without recent visits.
A file a server sends to be kept goes to `/home/downloads`, a file
bigger than the eight megabytes the browser holds at once fetched in parts,
the window saying how far it has got.
ctrl+S keeps the page in
`/home/downloads`, named after its title, with where it came from written
at its head, so that opened from the disk it still takes its sheets and
pictures from the site.

## running it on a real machine

Download **zelr.iso**, write it to a USB stick or burn it to a disc, and boot
from it. One file, four ways in, and it picks the right one itself:

![the console at startup](docs/boot.png)

<sub>what it says on the way up, before anything graphical happens</sub>


| | from a disc | from a USB stick |
|---|---|---|
| **BIOS** | El Torito, first catalog entry | the MBR at the front of the image |
| **UEFI** | El Torito, second entry, platform 0xEF | the partition marked as an ESP |

Both bootloaders are ours. Nothing else is involved: no GRUB, no syslinux, no
isohybrid, and the image is written by `tools/mkiso.py` rather than by
xorriso. The EFI system partition inside it is a FAT16 filesystem built by
`tools/mkfat.py`, not by mtools.

**Testing on a PC.** Use a spare machine with valuable drives disconnected.
Zelr can mount existing FAT volumes for writing. Booting the ISO does
not guarantee a read-only session. For automatic setup, Zelr only formats
an unpartitioned disk of up to 64 MiB after reading every sector and
finding all zeros. A larger blank disk is left alone at startup, and
files stay in memory if no usable volume is mounted.

### what to expect on a laptop made this decade

Zelr asks UEFI for the preferred display mode at boot. It needs a usable
linear framebuffer to show the desktop.

Whether you can then *use* it depends on the machine, and this is the honest
boundary.

**Input** goes through PS/2 where a machine still has it, and through USB
where it does not. There is an xHCI driver and the HID boot protocol, so a
keyboard or mouse plugged into a USB port is found at boot, addressed, and
read; both feed the same buffer the PS/2 drivers fill, so nothing above the
driver knows which one was typed on.

Hubs are walked as well, down the five tiers USB allows, so a keyboard behind
one is found the same way as a keyboard on a port of the machine itself. That
matters more than it sounds on a laptop, where the built-in keyboard is often
behind a hub inside the chipset rather than on a port anybody can see.
Something plugged in after boot is noticed and enumerated from a kernel task,
and pulling it out is noticed too.

A USB stick works too. Mass storage is SCSI posted through two bulk
endpoints, so a stick is enumerated, asked how big it is, read and written a
sector at a time, and mounted: its files are under `/usb`.

What is not there is any other class. Only the machine's own ports are
watched for a change: plug a keyboard into a hub that is already connected
and it is not found until the next boot.

**A USB stick mounts.** Plug one in and its files are under `/usb`, read and
written like anything else, and `cp` moves files between it and the disk the
machine booted from. The block layer holds disks by number rather than
holding one picked at boot, which is what made that possible: a stick
registers itself when it arrives and the volume is mounted from its partition
table, or from the whole device when it has no table, which is the two shapes
a stick comes in.

**Files keep their names.** A FAT directory entry holds eight characters and
three more, and everything since 1995 has carried the real name in extra
entries in front of that one. Both are written and read, so
`a-rather-long-file-name.txt` is what it is called rather than
`A-RATHE~1.TXT`, and a name that always fitted is still stored the way it
always was. tools/readfat.py reads them too, so the two implementations
disagree out loud rather than quietly.

**It turns off.** There is no instruction for that: a machine is switched off
by asking the chipset for sleep state five, and what has to be written to ask
is two numbers the firmware chose and left in its own bytecode. The kernel
finds them by reading it. `shutdown` in the shell.

**Testing hardware without mounting disks.** A Multiboot loader can pass
`live` as a separate kernel argument. Zelr skips internal block controllers
and USB storage in this mode. Settings and files live in RAM until shutdown.
Check `cat /sys/hardware` for “Live mode, storage disabled”. The standard
BIOS and UEFI ISO starts normally with storage enabled. Use disposable media
when testing it. Run `python tools/storageisolation.py` to check both virtual
disks remain byte-for-byte unchanged in live mode.

**Bluetooth Classic (experimental).** Use a standard USB HCI radio and
the kernel console (Escape from the desktop). Make a device discoverable,
enter `bt scan`, wait about eight seconds, then enter `bt list`. Check
the device address before selecting its number. Only one session at a time
is supported. Examples below assume the first result.

- Before inquiry, Zelr checks for usable controller buffers and rejects a
  blank Bluetooth address. It requests the local name Zelr and a computer
  device class. Neither setting enables incoming pairing or discovery.
  The local address is never logged.
- Scanning requests extended inquiry results so available names appear
  automatically. Controllers that reject this request use basic inquiry.
  To look up a name, use `bt name 1` and then `bt list`. Names and
  categories come from the device and do not verify its identity.
  Zelr uses the timing information from discovery when connecting.

- For a Classic boot keyboard use `bt keyboard 1`, then `bt list`. If
  prompted, type all six digits on the new keyboard and press Enter.
  Input is accepted only after authenticated pairing and encryption.
  The driver opens both HID channels, then requests boot mode on the
  control channel and receives key reports on the interrupt channel.
  Zelr lets the selected encrypted keyboard or headset initiate its own
  control channel before starting an outgoing request. It accepts only
  the service selected by the user. A keyboard can open the second
  channel itself.
  Otherwise Zelr requests it after a short wait.
  A keyboard that reports it is still waking up gets up to three retries.
  Boot keyboards with and without a keyboard report ID are supported.
- For stereo headphones use `bt audio 1`, then `bt list`. On devices
  with no display, `bt confirm audio-only` explicitly allows an encrypted
  audio link without identity verification. This can send your audio to
  an impostor. Use it only if you trust the device and surroundings.
  It never permits keyboard input. Playback prefers 48 kHz stereo SBC and
  accepts 44.1 kHz. If headphones advertise both rates and reject the
  48 kHz setup, Zelr retries once at 44.1 kHz on the same endpoint. The sound
  device reports the negotiated rate to applications.
  Zelr negotiates SNR or loudness allocation with a bitpool of 12 to 32.
  It skips lower maxima to preserve stereo channel separation.
  If a sink advertises both allocation methods and rejects the SNR
  configurations, Zelr retries with loudness before trying another sink.
  It reassembles split capability responses from headsets. Both profiles
  can retry channel configuration once if the peer requests a smaller MTU.
  A connected sink can query its negotiated SBC configuration and
  suspend or restart the stream over AVDTP. On remote close or abort,
  Zelr stops audio and waits up to one second for acknowledgment delivery
  before closing the link.
  The Bluetooth route stays reserved while suspended. Zelr can split
  outgoing frames across smaller controller packets and continue a
  partial frame when the controller returns buffer credits.
  The volume meter samples queued Bluetooth audio. Changing output or
  clearing playback invalidates writes waiting for space on the old queue.
- Both profiles reassemble continued configuration options and request
  basic framing if the peer proposes an unsupported mode. See the
  [Bluetooth L2CAP specification](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-60/out/en/host/logical-link-control-and-adaptation-protocol-specification.html).
- After `bt scan`, use `bt info` for the controller version, manufacturer
  number, LMP subversion and buffer capacity. This command omits addresses.
  Scanning enables Classic Secure Connections when the controller advertises
  support. For a P-256 link the keyboard and audio profiles wait for AES-CCM
  and a controller-confirmed 16-byte encryption key.
- `bt pair 1` opens a link only. When two devices show comparison codes,
  enter `bt confirm NNNNNN` only if the six digits agree. Use `bt cancel`
  at the confirmation prompt to decline.
- When a sleeping device fails to answer the first connection request,
  Zelr retries one page without relying on the clock offset from discovery.
  An authentication failure is final.
- When a keyboard rejects the boot protocol request as unsupported or
  fails to acknowledge it, Zelr queries the current mode once. It accepts
  input only after boot mode is confirmed. See the [Bluetooth HID profile](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/hid_v1-1-2_1761240898/HID_v1.1.2/out/en/index-en.html).
- Caps Lock applies to letters on USB and Bluetooth boot keyboards.
  Shift reverses the case while pressed.
- A keyboard can open its input channel while control configuration is
  still pending. Both channels must be ready before boot protocol starts.
- If a keyboard sends Virtual Cable Unplug on its control channel,
  Zelr releases held keys and requests disconnection.
- Check `bt list` for status. Use `bt disconnect` to end the session.
  After a streaming session the local output is muted to avoid playing
  private audio through speakers. Unmute in Settings when ready.

Synthetic tests cover HCI events, channel setup, keyboard reports,
stereo packet framing and encoder arithmetic. The optional host test
`python tools/sbcinterop.py /path/to/ffmpeg` checks decoded channel
separation across all 84 configurations using an existing local decoder.
The decoder is not part of Zelr. Real devices remain
unverified. Persistent bonds, LE, headset microphones and volume remote
control remain unsupported.

**Optional RTL8852B USB patch.** Only use a firmware file you trust.
An idle controller can now receive `bt load-trusted /usb/rtl8852bu_fw.bin`
before its first scan. Zelr resets the controller and checks its identity
before issuing a vendor command. This sends executable
firmware to the controller. The checks establish format and revision
compatibility only. They do not authenticate the file. No firmware is
included or loaded automatically. For a supported Realtech v1 project 20
image the driver
queries the ROM, selects one matching patch, checks each acknowledgement
and reads the version again before restarting discovery. Hardware testing
is pending. See [Realtek USB Bluetooth](https://codebrowser.dev/linux/linux/drivers/bluetooth/btrtl.c.html).

The experimental v3.1 path accepts a specific three-record, 71,561-byte
`rtl8852b_mp_chip_new.dat` layout (BTNIC003, project 20, ECO 2).
With a trusted local copy named BT.DAT on a USB drive, `bt inspect /usb/bt.dat`
checks the layout and replays 274 fragments in RAM. This works without
a controller. `bt load-trusted /usb/bt.dat` requests a real download.
It requires a matching USB ROM revision and controller key ID. Register
destinations are fixed in the driver. On an acknowledgement failure, power
off before retrying. Other DAT layouts, v2 and LE-only devices remain
unsupported. See the [v3 command reference](https://github.com/Marcoapu/rtl8852be-dcut-bluetooth-fix/blob/main/patches/btrtl-fw-v3.patch).

**RTL8852BE (experimental).** Zelr checks PCI power, BAR2 and chip
version. If PCI memory decoding is off and bus mastering is disabled,
it temporarily enables memory decoding for the register read, then
restores the original command word. The `wifi` console command rechecks
existing firmware directories under `/firmware` and `/usb/firmware` for
`rtw8852b_fw-1.bin` or `rtw8852b_fw.bin`. It checks table bounds, overlapping
images and matching chip revisions. For the supported RTL8852B layout,
Zelr validates a raw file or selects a single non-manufacturing NIC entry
from a multi-image file. For an exact chip revision it prefers CE (type 5)
over normal (type 1). Duplicate entries at the preferred rank are rejected.
Type 0 and wake-only type 3 cannot authorize a station load. See the
[firmware type definitions](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/core.h.html#4637)
and [RTL8852B CE preference](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/rtw8852b.c.html#894).
The selected image must also match the revision in its inner header.
Inspection stages the payload in RAM only.
For multi-image firmware, `wifi inspect PATH` also checks the appended
2.4 GHz power records. After `wifi board`, it uses the last reported RF
front end for this diagnostic. Without a board reading, a unique file
table is shown as file-only. Coverage counts channels 1 through 11 with
usable worldwide entries for CCK, OFDM and MCS at 20 MHz on one chain.
It excludes beamforming. This check does not set a legal transmit power.
The country, antenna gain and exposure limits remain unresolved.
Malformed or unsupported power data stops an explicit load before DMA.
See the [firmware element layout](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/fw.h.html#4176)
and [power limit records](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/fw.h.html#5247).

No vendor image is bundled. Run `python tools/rtl8852guest.py`
to test selection in a guest with synthetic firmware and no radio.
Physical Wi-Fi requires cold-start initialization, verified firmware transfer,
calibration and a packet transport. The common wireless station accepts a
driver-provided channel list for active and passive scanning, with separate
5 GHz rates. This is covered by synthetic beacons. The simulated access
point remains a test fixture.

If `wifi` reports PCI low power, `wifi wake` requests D0 on a quiescent
RTL8852BE and repeats the chip probe. It skips devices with bus mastering
enabled and D3hot transitions that require a reset. This optional command
can leave the PCI function powered on. It reports the firmware processor
state and command and download readiness. It does not start the RF hardware.

To inspect an existing local Realtek 601 package, run
`wifi inspect /usb/rtwlane601.sys` with the actual path on your own media.
This reads up to 16 MiB as data. The supported layout contains four
candidates each for cuts 2 and 3. Zelr compares section lengths with the
package tables and filters by chip cut when available. These checks do
not authenticate firmware or distinguish the correct operating mode.
For the observed 601 layout, the guest checks section order, destination
addresses and lengths before staging the payload one block at a time
in RAM. Zelr builds a channel 12 firmware command containing the static
header, followed by section packets of at most 2,020 payload bytes.
The packets stay in RAM. No PCIe transmit queue is armed.
See the [firmware protocol](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/fw.c.html)
and [PCIe transport](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/pci.c.html).
The staging counters
exclude the header and trailing data. All candidates remain untrusted.
No Windows driver is executed and nothing is transferred to the radio.

**Hardware experiments.** These commands are unverified on physical
hardware. Use a test machine. None runs during boot. A failed power
sequence can leave the chip partially powered. Power off before retrying.

- `wifi start` requests early MAC power on a cold, idle RTL8852BE cut 2
  or 3 in PCI D0. It sequences the platform reset, crystal interface and
  isolation controls. It leaves power on. It does not initialize the packet
  buffers, firmware processor or baseband.
- `wifi baseband` releases both baseband resets, sequences the analog
  interface and selects PHY register timing. It requires an idle powered
  MAC with the firmware processor stopped. It does not program board
  parameters, select a channel or set transmit power.
- `wifi match` sets the baseband width, receive modes and clock compensation
  to an existing 20 MHz RF channel. Both paths must agree on a supported
  2.4 or 5 GHz channel. This does not tune a synthesizer, scan or grant
  permission to transmit.
- `wifi tune N` requests a receive-only channel change on channels 1 to
  11 before firmware startup. It requires a locked 20 MHz 2.4 GHz receiver
  on both paths and matching channel registers. It cannot establish that
  initial RF state. It checks synthesizer lock and attempts to restore the
  original channel after a failure. Power off if restoration fails.
- `wifi calibrate` is a separate receive RC experiment requiring an
  already released baseband, idle firmware and responsive RF paths.
  The early power sequence alone cannot satisfy these requirements.
  It saves both paths, triggers a measurement on each and tries to
  restore the previous codes if either fails. This does not perform
  transmitter calibration or enable association. All five temporarily
  disable PCI memory decoding to check BAR2 size and refuse active bus
  mastering. Use a dedicated test system with no active Bluetooth session.

- `wifi prepare` is a separate cold MAC experiment. It checks for empty
  queues, stops the PCIe channels, partitions the firmware packet memory
  and enables channel 12 flow control. It allocates the internal PCIe
  descriptor RAM and waits for reset to finish before enabling the TX
  engine with channels stopped. It leaves PCI memory decoding on
  for a subsequent trusted load and keeps bus mastering off. A failure
  may require a power cycle. This partition is for firmware commands only.
- `wifi board` reads factory settings from the awake, idle card before
  firmware transfer. It decodes the sparse calibration log, skips the MAC
  address and shows the RF front end, crystal trim, channel plan, antenna
  arrangement and path settings. Missing fields appear as ff. The antenna
  arrangement is inferred from the RF front end.
- `wifi crystal` explicitly applies the factory oscillator trim to both
  volatile capacitor settings before baseband release. It checks readback
  and attempts to restore both values on failure. Power off if restoration
  fails. This never programs factory memory or enables transmission.
  See [OTP layout](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/rtw8852b_common.h.html)
  and [crystal calibration](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/phy.c.html).
- `wifi trims` temporarily powers the factory trim read path on a supported
  idle device. It requests the power marker, thermal trim and PA bias for
  each path and restores the previous power settings. It does not program
  fuses or apply RF calibration.
- `wifi rf-trim` applies the card's factory thermal offsets and 2.4 and
  5 GHz amplifier bias values to both receive-mode paths. This requires
  a released, idle baseband before firmware startup and a complete
  factory calibration record. It checks readback and attempts rollback
  on failure. Power off if rollback fails. The trims do not establish
  per-channel transmit power limits. Transmission stays disabled.
- `wifi load-trusted PATH` can execute firmware on the card and enables
  PCI bus mastering during transfer. Only use a trusted multi-image binary
  with a unique preferred station image in the supported layout. Zelr cannot
  authenticate its origin. Raw images and Windows drivers are rejected.
  This command requires an awake, idle PCI function with memory decoding
  enabled, an initialized transmit engine and unused, isolated channel 12.
  It accepts a command-ready ROM or starts an idle firmware processor
  in download mode, then waits for command readiness before arming DMA.
  It does not initialize the packet buffer engine or isolate active queues.
  After claiming the queue it retains the DMA buffers until reboot, even
  on failure. The firmware queue alone cannot connect to an access point.

- `wifi station` changes the firmware download partition into single-channel
  station packet buffers. It checks the trusted handoff, firmware status,
  command queue completion and stopped DMA engines before programming
  buffer quotas and host flow control. This is an experimental hardware
  operation. It leaves the network offline.
- `wifi listen` requests a 30-second passive beacon count after `wifi station`.
  The baseband must already be released and RF configured. It enables PCI
  bus mastering, keeps transmit queues stopped, requests only beacon frames
  and restores the previous filters on normal exit. It prints counts only.
  It shares a receive queue with `wifi rx-test`. Only one can run at a time.
  Clean shutdown disables bus mastering, clears the RX cursor and
  detaches the ring. The next session reuses the same reserved pages.
  A failed shutdown may require powering off.
- For continuous reception use `wifi listen start` instead of the timed
  command. Check `wifi listen status` for startup errors and frame counts.
  `wifi listen list` prints up to 16 named networks advertising channels
  in the supported 2.4 and 5 GHz ranges on the current tuning. Names
  appear on the console only on explicit request. `wifi listen stop` requests shutdown. Check status
  again for completion. Entries are cleared on exit. The receiver never
  joins a network or changes channels. Restart only after a clean stop.
  Host transmit descriptors and release batches are tested in simulation.
  Board-specific RF initialization and power limits remain unresolved.
  Physical station transmission stays disabled.
- `wifi rx-test` opens the hardware receive queue after a
  successful trusted firmware load on the same idle PCI function. It
  enables bus mastering with transmit and report queues stopped. It counts
  completions, valid frames and beacons for about 250 ms or until a batch
  brings the count to 512 or more. It never forwards captured traffic to
  the connected network. DMA pages stay reserved until reboot. A timeout
  or failed shutdown may require powering off. This test cannot confirm
  association or replace a board-specific RF configuration.

The passive receive queue reassembles frames split across PCIe pages,
including ring wrap and multiple polls. It discards orphan continuations,
length mismatches and incomplete frames. The diagnostic never forwards
these packets to the active station. Kernel tests drive simulated access
point replies through both the descriptor boundary and station logic.
In the same tests, management and data frames go through separate
memory-backed AX transmit queues before the simulated access point sees
them. Release reports retire completed buffers in order and reject
duplicate or stale tokens in the simulated queues. These queues do not
transmit over the air. A usable hardware station still needs verified RF
and power tables, firmware validation on the card, live TX and report
queue integration and continuous data reception. No simulated network is advertised as a real interface.

Hardware references include the [firmware processor](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/mac.c.html),
[baseband controls](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/rtw8852b_common.c.html),
[AX descriptors](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/txrx.h.html),
[MAC power sequence](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/rtw8852b.c.html),
[receiver calibration](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/rtw8852b_rfk.c.html),
[PHY interface](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/phy.c.html),
[PCI register definitions](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/pci.h.html)
and [RTL8852B factory trim layout](https://codebrowser.dev/linux/linux/drivers/net/wireless/realtek/rtw89/rtw8852b_common.c.html).

The optional host checker uses the same parser. Build it with
`zig cc -O2 tools/rtl8852inspect.c -o build/rtl8852inspect.exe` and pass
the path to the local driver as its sole argument. To test with synthetic
data run `python tools/rtl8852check.py build/rtl8852inspect.exe`.
Module hints come from diagnostic labels in the section payloads. In
the observed 601 package, each cut has one image with scan offload and
Bluetooth coexistence labels, and a separate one with wake-on-wireless
labels. This evidence does not establish image roles. The tool never
extracts or runs these images.

**Device Manager.** Open Settings > System or run `settings devices` to
see hardware, driver status, and unsupported formats. Performance and
Details show kernel counters and hardware information. In the shell,
`cat /sys/hardware` and `cat /sys/memory` give text reports. Detection of a
Bluetooth radio or PCI Wi-Fi device does not imply pairing or connectivity.

**Sound** first tries Intel HD Audio. The codec graph walker now expands
connection ranges on mixers and selectors, including Realtek-style routes. The controller half is small: a list of buffer descriptors and a
run bit, and once it is running whatever is in the buffer is what comes out.
The work is the codec behind it, a graph of converters, mixers and physical
sockets where nothing says which of them you can actually hear. The driver
reads the configuration the manufacturer left on each socket, picks the one
most likely to be the speaker, and walks backwards along the connection lists,
through the mixers and selectors a machine's codec puts in the way, until it
reaches a converter; then every amplifier on the way is opened at its own
nought decibels, and every mixer's input from it unmuted. Tested by playing
notes and measuring the recording, because every step of an audio driver can
report success while producing silence, and by running the walk against
codecs simulated in the self test, laid out as the ones in machines are,
since QEMU's has one input on every widget. The buffer it plays from holds a second and a third, so a
program playing a stream can fetch the next piece of it without the sound
stopping, and a program asks how much room there is and how much is still
queued (`sound_info`), so the music player keeps only a third of a second in
it and its Stop is still heard to stop.

There is also an Ensoniq driver, because HD Audio is not what a virtual machine
necessarily offers: VMware hands a guest whose kind it does not recognise an
Ensoniq AudioPCI, and it does not recognise a system written from scratch. The
ES1370 and the ES1371 are one design with the front end swapped — the same
block of memory, size, format and run bit, which is the whole of what makes a
sound — so they are one driver with two ways of setting a rate and two mixers.
QEMU has only the ES1370, so the ES1371's start-up is run in the self test
against a chip simulated from its manual.
VMware Workstation's ES1371 needs the guest to acknowledge completed audio
blocks. Zelr polls for completion every timer tick and acknowledges each
1024-frame block while leaving the full playback buffer available. Both the
ES1371 and HD Audio paths have been tested in Workstation on Windows.
To check your VM, connect its sound card, leave the desktop with Escape
and enter `beep 440 450` at the Zelr prompt.

Zelr also supports Intel 82801AA AC'97 (8086:2415) stereo output at 48 kHz.
Enable an emulated sound card and host audio output in the VM settings.
The kernel tries HD Audio, Ensoniq, AC'97 and finally USB audio at boot.
The experimental xHCI output supports full-speed USB Audio Class 1 devices
with one adaptive or synchronous output endpoint, fixed 48 kHz stereo,
16-bit PCM and 192 bytes per millisecond. Connect before boot. Reboot
after reconnecting. Capture, asynchronous feedback and UAC2 are unsupported.
Run `python tools/speakercheck.py --usb` to check stereo output and mute
with a WAV file. Run `python tools/hardwarecheck.py` for USB removal and
memory protection checks.
Run `python tools/soundcheck.py --ac97` to measure its output in QEMU.
Run `python tools/soundcheck.py --second-hda` to test a second HD Audio
controller when the first one has no codec.

**Storage** is NVMe, AHCI and ATA. NVMe is what a laptop bought this decade
has instead of the other two, and it is reached the way the specification
describes: queues in ordinary memory, a doorbell whose spacing the controller
reports rather than one that is assumed, and completions recognised by their
phase bit.

**Partition tables** are read, GPT and MBR, with both of GPT's checksums
verified, so a filesystem is found on a disk somebody else partitioned rather
than only on an image. Neither is written. An existing partition is never
formatted, and the EFI System Partition is never touched: it is FAT, so it
passes every other test, and it is also how the machine starts.

**Filesystems** are FAT16 and FAT32. Which one a volume is gets decided by
counting its clusters, which is the only thing the specification says decides
it; the string "FAT32" in a boot sector is a label and some formatters get it
wrong.

**The boot sector a format writes carries a program**, because the 0x55 0xAA
at the end of it is a promise the firmware acts on: it loads the sector to
0x7C00 and jumps. A formatter that writes the mark and leaves the rest empty
makes a disk that a BIOS will start from and then execute four hundred bytes
of nought out of, which is a machine that works once and then does not, with
a message about invalid memory and no hint of where it came from. So the
sector says the disk is not the one to start from and halts, in twenty five
bytes of real mode. A volume zelr formatted before this was true is mended
when it is mounted rather than reformatted -- the jump and the empty space
behind the parameters, and nothing else, on a volume whose serial says it is
ours and whose jump lands on nought.

**Interrupts** are routed through the IOAPIC, with the firmware's list of
which legacy line really arrives where applied. Almost every machine moves
the timer from line 0 to line 2, and a kernel that assumes otherwise waits
forever for a tick that never comes.

**The machine describes itself** through ACPI: the tables are taken from the
pointer UEFI hands over rather than by searching memory a UEFI machine need
not have filled in, the XSDT is preferred where there is one, PCIe
configuration space is reached through the mapping MCFG describes, and every
processor the firmware lists is started. Until that pointer was wired through,
zelr had no ACPI on any UEFI machine at all, which is to say on every laptop,
and reported one processor whatever the machine had.

So: it boots, draws, finds every core, finds an NVMe disk, reads its GPT,
mounts a FAT32 partition without disturbing the one the firmware boots from,
takes a keystroke from a USB keyboard, and says what happened if any of that
fails.

### when it does not boot

A failure on a laptop used to be a black screen and nothing else. Under QEMU
the serial line carries the whole story out; the first boot on real hardware
is the one run where that is not available, and it is also the run most
likely to fail.

So the kernel narrates itself as it comes up, and there are three ways to
read it back.

**On the screen.** Any panic paints the tail of the log where a camera can
see it: the phase marks in blue, the fault and its registers in red. The last
mark is the thing that did not finish. Photograph it.

**From inside a running system.**

    cat /sys/boot        what this boot did
    cat /sys/lastboot    what the boot before it did

`/sys/lastboot` is the one that matters after a machine has failed to come
up: boot it again, read that, and the last mark names where it died. The
record is lifted off the disk early, before this boot writes its own, so
rebooting to ask the question does not destroy the answer.

**Over serial**, if the machine has a port. Every line is mirrored as it is
written, so nothing has to survive for it to be useful.

The log names what each phase found, not just that it ran, which is usually
the answer on its own:

    [    0] == disk
    [    0] disk none: no controller this kernel can drive
    [    0] == network
    [    0] net no card this kernel can drive

The disk copy lives in sectors reserved at the front of the volume, and is
written **only to a volume zelr formatted itself**. Four things about the boot
sector have to agree before a byte is written, and the sectors themselves
have to be blank or already hold a log. A disk that fails any of those gets
nothing and keeps working; the screen and serial routes are unaffected.

## running it from source

You need QEMU and Zig, and bash and Python to run the scripts. Zig is used
only as a cross compiler, so there is no
x86_64-elf toolchain to build first.

    ./run.sh          boot in a window
    ./run.sh -t       boot headless, console on stdout
    ./run.sh -T       run the built-in self test, exit code is the result
    ./run.sh -i       build a bootable image and boot it through our own
                      bootloader, the way a real machine would

`run.sh` creates a disk image and attaches a network card automatically. The
first three hand the kernel to QEMU with `-kernel`, which means QEMU is doing
the bootloader's job; `-i` is the one that does not.

The kernel handed to `-kernel` is `build/zelr.bin` rather than the ELF, and
that is not a detail: no multiboot loader will accept a 64-bit ELF, because
multiboot predates long mode. The multiboot header carries the a.out kludge,
which tells a loader to stop reading ELF headers and copy the flat image
instead.

    python tools/mkiso.py       write build/zelr.iso
    bash tools/iso_test.sh      boot it as a disc and as a stick
    bash tools/shell_test.sh    type at the shell over the serial line
    python tools/shotcheck.py   use the desktop and look at the screen
    python tools/termcheck.py   type into the terminal and check the result
    python tools/deskcheck.py   move the windows and check where they went
    python tools/usbcheck.py    boot with usb keyboard, mouse and stick, use them
    python tools/inputcheck.py  type on machines touched while they booted
    python tools/soundcheck.py  play notes and measure what came out
    python tools/enscheck.py    the same, out of the other sound card
    python tools/volcheck.py    drag the volume slider, listen to the result
    python tools/playcheck.py   click a stream's link in the browser, listen and look
    python tools/h264check.py   decode a live channel's renditions here and by Windows (not in the gate: it builds Windows programs)
    python tools/framecheck.py  move the pointer, ask what the frames cost
    python tools/mountcheck.py  mount a usb stick, copy files, watch the flushes
    python tools/namecheck.py   save long names and read them back
    python tools/filescheck.py  copy, move and rename in the file manager, from its keys
    python tools/trashcheck.py  delete into the trash, put back with ctrl+z, delete for good, empty it
    python tools/zipcheck.py    go into a .zip in Files, open a file from it, extract it, refuse a damaged one
    python tools/tarcheck.py    tar, .tar.gz, .tgz and .gz in Files: long names, ./, a link, a damaged gzip,
                                a path 132 bytes long once taken out
    python tools/calendarcheck.py  today on the host's clock, moving about, a note kept, a leap day
    python tools/paintcheck.py  open a PNG in Paint, draw, save, decode it here, undo, save again
    python tools/clockcheck.py  other places' times by their own rules, a stopwatch, a timer that rings
    python tools/lockcheck.py   set a password, lock with alt+L, a wrong one, alt+Escape, the pointer, the right one
    python tools/searchcheck.py look for a name in every folder below, act on a result, nothing found, back again
    python tools/m4acheck.py    play an .m4a and an .aac, hear each channel at its pitch, refuse one that is not
    python tools/musiccheck.py  music from its keys: the next follows by itself, a pause loses nothing
    python tools/idlecheck.py   locked by itself after a minute idle; not while the pointer moves or sound plays
    python tools/zipmakecheck.py make a zip of a folder and a file in Files, open it with Python's zipfile
    python tools/startlockcheck.py a password set: the console asks for it first, the desktop opens locked
    python tools/sortcheck.py   Files sorted by size, by date and by name, from its keys
    python tools/zoomcheck.py   a picture made bigger, moved about, fitted again and turned, counted by colour
    python tools/gotocheck.py   Notes goes to a line by number, and Return keeps the indent
    python tools/noticecheck.py notices from the terminal, listed with alt+N, put away, twelve kept
    python tools/daycheck.py    the desktop says today's calendar note when it opens, and only once a day
    python tools/detailcheck.py Files counts what a folder holds, and gives a file's size and date
    python tools/backcheck.py   the terminal's ctrl+R finds lines typed before, runs one, changes one, lets go
    python tools/wallcheck.py   a picture made the wallpaper from Pictures, seen by colour, and taken away
    python tools/shufflecheck.py Music's repeat goes round the list, its shuffle plays each once
    python tools/shapecheck.py  Paint's line, rectangle, fill and ellipse, read back from the PNG it saves
    python tools/helpcheck.py   Help's list of keys narrowed by a word, a key's name and a program's
    python tools/windowshotcheck.py alt+Print Screen saves the front window alone, decoded and counted
    python tools/alarmcheck.py  an alarm set for the coming minute is said in it, once, and its ring heard
    python tools/redirectcheck.py the terminal's > and >>: files written, added to, errors kept on the screen
    python tools/toolcheck.py   the terminal's cal against Python's calendar, du and df against what is there
    python tools/pipecheck.py   the terminal's |: sort, grep, wc, head and tail fed by the command before
    python tools/sheetcheck.py  Sheet: formulas worked out again, every error, CSV kept, read and Python's read
    python tools/fillcheck.py   Sheet's references moved by ctrl+D, ctrl+R and a paste, $ kept, #ref off the edge
    python tools/logiccheck.py  Sheet's comparisons, & and words in quotes, IF, AND, OR, NOT, ROUND, ABS, LEN
    python tools/ordercheck.py  Sheet's ctrl+T: rows in order by a column, both ways, formulas moved with them
    python tools/diffcheck.py   the terminal's diff judged by what it must be, and uniq after a | and with -c
    python tools/grepcheck.py   the terminal's grep -i and -r: case aside, three folders deep, bytes passed over
    python tools/sumcheck.py    the terminal's sha256sum against hashlib, and cmp's byte and line, on 3 MiB files
    python tools/cutcheck.py    the terminal's cut and tr against the same written in Python, and quoted words
    python tools/arccheck.py    the terminal's unzip of Python's zip, tar.gz and gz, and its zip read by zipfile
    python tools/scriptcheck.py the terminal's scripts: $1 to $9, $# and $*, set's names, a script sourcing itself
    python tools/textcheck.py   Sheet's UPPER, LOWER, TRIM, LEFT, RIGHT, MID and FIND against the same in Python
    python tools/countcheck.py  Sheet's COUNTIF, SUMIF and AVERAGEIF, criteria read as spreadsheets read them
    python tools/smallcheck.py  the terminal's seq, nl, tac, rev, basename, dirname and touch
    python tools/calccheck.py   the calculator's sums, square roots and memory, read off its tape on the console
    python tools/globcheck.py   the terminal's * and ? against Python's fnmatch, in a folder and after cd
    python tools/deepcheck.py   a song 194 bytes down: pwd, /bin/ls with no folder named, Music playing it
    python tools/slidecheck.py  Pictures' slideshow: in order, round again, a few seconds apart, and stopped
    python tools/choosecheck.py Files with several chosen: copied, cut, pasted, deleted and counted together
    python tools/eventcheck.py  a time in today's calendar note is said and rung in its minute, and only that one
    python tools/pickcheck.py   the file chooser in Notes, Sheet, Pictures and Paint: listed, typed, into folders, let go
    python tools/wordscheck.py  Paint's words, the saved PNG against face.h drawn here, pixel for pixel
    python tools/downloadcheck.py  a 12 MB download fetched in parts with Range, read back byte for byte
    python tools/notescheck.py  select all, copy, paste, save, undo, redo, find and replace in the editor, from its keys
    python tools/timecheck.py   set the time zone from the shell and in Settings, read the clocks and a file's time
    python tools/ntpcheck.py    put the clock back to 2020, serve the time from here, see it set
    python tools/printcheck.py  press print screen, decode the PNG here, compare it with the screen
    python tools/viewcheck.py   open pictures by name and from Files, walk the folder, count the colours
    python tools/localcheck.py  open a site on the disk in the browser; a web page asks for one of its files
    python tools/opencheck.py   open separate windows with Shift+click or Ctrl+N
    python tools/tablinks.py    queue links, reorder tabs and check private history
    python tools/menucheck.py   the browser's right button menu: a link, a picture and the page, each row
    python tools/selectcheck.py  drag over a page's words, copy them, and read the clipboard back
    python tools/historycheck.py  the browser's history kept, listed, suggested in the bar and forgotten
    python tools/powercheck.py  tell it to shut down, see if it does
    python tools/appcheck.py    make the calculator divide, play a file
    python tools/setcheck.py    write a setting by hand, watch the dock move
    python tools/piccheck.py    the decoders and the layout, with no screen
    python tools/abicheck.py    the structs the kernel writes and programs read
    python tools/netcheck.py    click for an address, see if one arrives
    python tools/hangcheck.py   wait on a server that never answers, carry on
    python tools/bigfilecheck.py  copy, move and save files past the old buffers
    python tools/shots.py       retake the screenshots in this readme

The Windows launcher lives in `launcher/` and is built with
`dotnet publish -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true`.
It embeds `build/zelr.elf` and a starter disk, so build the kernel and run
`userland/build.sh` first.

## what it actually does

**Boot.** Three ways in, all agreeing on one structure.

`bootloader/cdboot.S` is the BIOS one: the firmware drops it at 0x7C00 in
16-bit real mode and it opens the A20 gate, asks for the memory map, reads the
kernel off the boot device in 32 KiB chunks and copies each above 1 MiB
through unreal mode, which is the only way to write there without giving up
the BIOS calls it still needs. It handles both sector sizes, because a disc
reports 2048 bytes and a stick reports 512.

`uefi/loader.c` is the other. A UEFI machine never enters real mode and never
runs a boot sector, so none of that applies: it is an EFI application, a PE
executable the firmware loads and calls. The interface is transcribed from the
UEFI specification in `uefi/efi.h` rather than taken from gnu-efi. It locates
the graphics protocol and picks a mode, takes the ACPI pointer from the
configuration table, reads the kernel off the volume it booted from, and calls
ExitBootServices in the documented loop, because asking for the memory map
allocates, allocating changes the map, and that invalidates the key the call
wants.

Both build the same `handoff_t`, so the kernel has one entry contract and
never finds out which one started it. Multiboot could not have been that
contract: it cannot describe a framebuffer the firmware chose, has no room for
an ACPI pointer, and is 32-bit.

**Long mode.** `boot/boot.S` gets there from 32-bit protected mode, and the
order is fixed by the processor rather than by preference: long mode cannot be
entered without paging already on, and paging in long mode needs four levels
of tables that have to exist first. So it builds tables identity mapping the
first 4 GiB with 2 MiB pages, turns on PAE, asks for long mode, turns on
paging, and only then jumps through a 64-bit descriptor. It refuses to
continue on a processor without long mode rather than faulting somewhere less
explicable a few instructions later. The UEFI path skips all of this: the
firmware is already there.

**Descriptor tables.** A flat GDT (kernel and user code/data) plus a TSS, which
is how an interrupt taken in ring 3 finds a kernel stack to switch to. A 256-entry IDT with
stubs for all 32 CPU exceptions and 16 hardware IRQs, generated rather than
hand-written.

**Interrupts.** The 8259 PICs are remapped off the exception vectors to 32..47.
Exceptions that nothing handles print a register dump and halt, instead of
silently triple faulting.

**Physical memory.** A bitmap allocator, one bit per 4 KiB frame, built from
the firmware memory map. The kernel image and the bitmap itself are marked in
use so they can never be handed out.

**Virtual memory.** Four-level paging. The low 64 MiB is identity mapped a page
at a time so that enabling paging does not move the ground out from under the
kernel, the usable memory above it is mapped in 2 MiB pages, and
map_page / unmap_page / virt_to_phys work for anything mapped. Page faults
report the faulting address and whether it was a read or a write.

**Heap.** First-fit free list with boundary tags, coalescing neighbours on
free. kmalloc, kcalloc, kfree.

**Tasks.** Round-robin preemptive multitasking. Each task owns a kernel stack
holding a complete interrupt frame, so switching is a matter of telling the
interrupt return path to unwind a different one. Tasks sleep, yield and exit
with a status somebody can collect, and dead ones are reaped once it has
been, or after a grace period if nobody asks.

Every processor has an idle task, and for a long time none of them did. The
scheduler walked its ring, found nothing runnable, and returned the task it
had been given -- which was the task that had just asked to sleep. So a
sleep from ring 3 could return with no time passed: measured, `sleep_ms(100)`
took 0 ms. Nothing looked like that. What it looked like was a browser that
starved every other program, because it could not yield without stopping;
typing that went lossy under load, because the console was not read often
enough; a compositor that caught every frame half drawn, because no program
was ever between frames; and timer checks in page scripts that had to poll
the clock rather than sleep. Four faults and one cause. The idle task halts,
which is also what lets a processor cool down, and charges its ticks to
itself so the monitor still reads nothing when nothing is happening.

A task can also block on an address and cost nothing while it waits: the
scheduler skips it entirely, and whoever changes that thing wakes everyone
waiting on it. The channel is just an address, so nothing has to be declared
waitable, and a wait can carry a deadline and tell a timeout apart from an
actual wakeup.

**Disk.** Two drivers behind one block layer. AHCI is tried first, because it
is what a real machine and every modern virtual machine present: the driver
builds a command list and a scatter-gather table in memory and lets the
controller do the transfer itself. If there is no AHCI controller it falls back
to ATA PIO on the primary bus, which moves every word through the CPU and needs
no bus mastering setup. Whichever answers, the rest of the kernel sees the same
four calls.

**Filesystem.** FAT16 and FAT32, so the disk is not a sealed box: other
tools can open the image and files move in both directions. The width is
chosen by how many clusters the volume needs rather than named: past what
FAT16 can describe at all, which is where an eight gigabyte disk lands, it
is FAT32. Files are worked on in memory and
written through on every change. Writes are ordered so that losing power part
way through cannot destroy what was already there: the new cluster chain is
written and flushed first, the directory entry is committed as a single sector,
and only then is the old chain released. A delete runs the same way round:
the entry goes first and its clusters after, so an interruption leaks space
rather than leaving an entry pointing at clusters something else is given.
Anything an interruption stranded is found and reclaimed at the next mount,
and the reclaim frees nothing at all unless it managed to read every
directory. That is on a volume this system made. One another system made is
used as it is found: nothing swept, no folders made, no scratch folder
emptied, because clusters no entry reaches are what that system's own
repair tool would have saved, and its TMP is its own. The flushes that order all this go to the disk the file is on,
and reach the drive: FLUSH CACHE on AHCI and ATA, FLUSH on NVMe,
SYNCHRONIZE CACHE on a USB stick. Only those flushes: ATA used to flush after
every write as well. Clusters that sit next to each other on the disk are read
and written as one request, the table's changes for a whole file go down once
a sector rather than twice a cluster, and the last few directory sectors are
kept, so listing a folder reads it once. `/sys/devices` counts the reads,
writes and flushes. A name too long for eight and three is
found by its long name only, never by the short name it truncates to, so
`chapter10.txt` cannot open `chapter1.txt`. Automatic formatting is limited to fully checked blank disks up to 64 MiB. `tools/readfat.py` parses the image straight from the
specification, sharing no code with the kernel, and can copy a file in from the
host.

**Network.** PCI enumeration to find the card, then one of three drivers behind
a common interface. The Intel e1000 is tried first, since it is what VirtualBox
presents and what VMware presents to a guest it recognises; it is driven through
memory-mapped registers and descriptor rings the card DMAs into by itself. The
AMD PCnet-PCI II is what VMware hands a guest it does not recognise, which is
anything written from scratch, so it is the card most people who try this on
their own machine will actually get: no registers at fixed addresses, an
address port and two data ports, and a block of memory in a fixed layout that
the card is told to go and read. A Realtek RTL8139 driver covers QEMU's older
default with a circular receive buffer and four transmit descriptors.
An experimental polling driver for RTL8168/8111 (PCI 10ec:8168) uses
descriptor rings and relies on firmware for PHY setup. DHCP follows cable
changes and retries when a network takes time to respond. Device Manager
reports negotiated speed. A 16-packet queue absorbs bursts when all 64
transmit descriptors are busy. Check `cat /sys/net` for pending frames,
deferrals and drops. Pending packets are discarded on link loss.
Ring logic has
synthetic tests. Physical link and traffic still need hardware validation.
If none
of them matches, the machine says which controller it found and that there is
no driver for it, rather than saying there is no card. On top of any of them:
ethernet, ARP with a cache, IPv4 with checksums,
ICMP (it answers pings and sends them), UDP, a DHCP client, a DNS resolver, and
a TCP client that holds six connections at once, with a three way handshake,
orderly close,
retransmission with exponential backoff, and segments that arrive out of order
kept until the gap before them is filled. `fetch` uses all of it to do an
HTTP GET, and says how long it took.

**Two fonts, and one of them is a typeface.**

The first is ninety-five glyphs on an 8 by 16 cell, drawn by hand in
`tools/genfont.py` as pictures made of dots and hashes, which is also how they
are edited. It used to be traced from a system typeface, which made the shapes
somebody else's and put an imaging library in the way of building a font.
Capitals are nine rows, x-height is six, stems are one pixel. It draws the
boot console, where a fixed cell is what is wanted and there is nothing to
anti-alias against yet.

The second is a real typeface. Each glyph in `tools/genface.py` is an outline
on a thousand unit em, built out of stems, bars and arcs from proportions
written down once at the top, and filled by measuring how much of each pixel
lands inside it. That gives eight bits of coverage per pixel instead of a
yes or no, and it works at any size, because the outline is scaled before it
is measured rather than after. Nothing is imported and nothing is traced.

A bold cut is the same drawing with heavier strokes rather than a second set
of outlines, which is the point of having the proportions in one place. The
`a` is double storey, which is the letter that decides whether a face reads as
humanist or as something geometric; it was single storey for a while, and the
one letter that turns up in almost every word was the one letter out of step
with the rest of the alphabet.

The sizes are chosen against what uses them. Window chrome gets four, because
this system picks those sizes itself. A browser gets thirty-three, because a
page asks for whatever size it likes in whatever unit it likes and takes the
nearest: with four, a heading and its subheading came out identical and a
caption came out as body text. Those thirty-three are half a megabyte of
coverage and live in a header of their own, since a calculator has no business
carrying them.

There is a monospaced cut, and it is not the proportional one with the advance
replaced. That is the obvious thing to try and it does not work: `m` and `w`
are half again as wide as the cell and run straight into whatever follows
them. So anything wider than the cell is condensed into it and anything
narrower is centred in it, which is how a monospaced face derived from a
proportional one has always been made. The wide letters come out a little
narrow and the narrow ones have air around them; what it buys is that column
n sits under column n on the line above, which is the only thing a terminal
actually needs. The terminal and the editor draw with it, and used to draw
with the 8 by 16 bitmap — the one thing on the screen with a staircase on
every character, which no amount of rounded corners anywhere else makes up
for.

**Graphics.** Mode setting through the Bochs VBE dispatch ports rather than a
BIOS call, so it works from protected mode with no real mode trampoline and no
help from the bootloader. The aperture is found through the VGA device's PCI
BAR and mapped explicitly. Drawing goes to a back buffer, because compositing
directly in video memory over PCI is visibly slow. What is sent to the card is
the part of that buffer which differs from what the card was last given: a copy
of it is kept and compared a band of rows at a time, so moving the pointer
costs two bands of forty eight rather than three megabytes. Half of that
comparison goes to another processor when there is one to spare. And over a
window's contents or bare desktop, where nothing on the desktop draws itself
differently for the pointer being there, a move does not draw the desktop
again at all: the patch the arrow covered is put back and the arrow drawn
somewhere else, where it was a whole frame of wallpaper, windows and dock. A
desktop left alone draws nothing: the dock's clock is looked at once a second
and drawn when its minute changes, where it drew the whole screen every
second. Nor does it wake for nothing: its loop sleeps until the next thing it
reads by the clock, the theme file is read again only after something has
been written, the network's task sleeps until a frame arrives, and a program
waiting in `poll` sleeps until a pipe or a key wakes it, where each of those
looked a hundred times a second. And a frame that knows what changed draws
only that: every drawing
routine keeps to a clip rectangle, and a frame whose damage is one window's
contents starts from that window, because nothing under an opaque surface
shows. A program can say which part of its window changed
(`win_commit_rect`), and the terminal's blinking cursor is its bottom row,
where it was the whole desktop twice a second. The pointer moving over a title
bar's buttons, the dock or the icons draws that title bar, the dock or the
icon column, not the desktop. Even under a wallpaper that moves, a frame between
its twelve a second draws only what changed, painting it at the moment the
rest of the screen shows. Whatever a program commits,
the kernel copies only the pixels that differ from what is on the screen, so
a caret blinking in any program is a few hundred bytes and a few pixels. The console is redrawn on top
of it all with a bitmap font, so everything that already printed kept
working.

**Other processors.** A PC boots with one CPU running and does not say the
others exist, so `acpi.c` goes and reads the firmware tables to find them and
`smp.c` starts each one with an INIT signal followed by a startup signal
carrying a page number. It begins executing there in real mode with no stack
and no paging, which is what `bootloader/trampoline.S` is for. What they do
afterwards used to be: wait for a function to be handed to you, run it, go
back to sleep. That is real parallelism with a small surface and it is not a
processor running anything -- a machine given four cores ran every program
on one of them.

They run programs now. Each has a task state segment of its own, because
that is where a processor finds the stack to switch to when an interrupt
arrives from ring 3 and two processors sharing one would take their
interrupts onto the same kernel stack. Each has a current task of its own,
and a timer of its own: the 8254 sends its tick to one processor, and
without an interrupt of its own whatever a processor picked up would run
until it gave the processor back.

One lock covers the kernel. A processor holds it whenever it is not
executing ring 3 code, which is the coarsest lock there is and the honest
one to start with: the alternative is a lock on the heap, the task list, the
filesystem and every driver, which is not one change but forty, and the
first wrong one is a machine that corrupts itself occasionally. It works
because the kernel is already non-preemptive -- system calls arrive through
an interrupt gate, so no timer lands in the middle of one.

What decides whether to give the lock back is the frame being returned
through rather than what kind of task it is. Asking whether the task was a
program looked right and was wrong: a program preempted in the middle of a
system call is a program by that test, so it was resumed without the lock
and carried on in the kernel with nothing holding anybody else out. It
failed about one run in three, somewhere different each time.

The same gate means a system call must never wait by watching the clock:
the clock moves on the timer interrupt, and inside a call interrupts are off.
Every wait in the network stack did exactly that, a loop polling the card
until a deadline in ticks went by, and inside a call the deadline never came.
Answers that arrived still worked, which is how it hid, but a peer that never
answered -- a firewalled port, a silent name server, a web server that took
the connection and hung -- stopped the whole machine for good. A network wait
now sleeps a tick at a time instead, so the clock moves, every other program
runs while one waits, and a program stuck waiting can be killed; what it held
inside the stack is let go of when it is. `tools/hangcheck.py` points a
program at a server that never answers and checks all of that.

Kernel tasks stay on the boot processor. The handing out of functions is
still there, because the compositor gives half of every screen comparison to
whichever processor is free, and what it hands over is arithmetic over memory
the caller owns rather than anything the kernel keeps. `cat /sys/cpu` says
how many slices each processor has given to a program.

**Programs.** Ring 3, its own address space per process, and sixty-six
system calls through int 0x80. A program can start another program, block
until it finishes and read what it returned from `main`, so the terminal
starting `paint` is one ring 3 process starting another with the kernel only
lending a hand. An ELF64 loader maps each PT_LOAD segment where the
file asks and refuses anything that would land in kernel memory. `userland/`
holds programs built entirely separately: the only thing they share with the
kernel is the syscall numbers. They are then packed into the kernel image
(deflate, with each one's length and CRC-32, by `tools/packprogs.py`) and
inflated as they are read, so a fresh install already has something to run;
packed, the 13.7 MB of them take 5.7, and the image is 7.3 MB rather than
15.3. They are deliberately
never saved to the disk: if they were, the first boot would write them out and
every later boot would run the written copies, so rebuilding the kernel would
appear to change nothing.

A program with nothing to do sleeps. `win_wait` blocks until something arrives
for its window or a timeout passes, and the toolkit's loop uses it, so the
calculator, the notes, the files window and the settings draw a frame when a
key, the pointer or a blinking cursor asks for one, where they used to draw
sixty a second for the desktop to composite. The terminal blinks its cursor by
the clock and sleeps in between: left alone for five seconds it runs about
twenty seven times rather than two hundred and fifty. The card games draw
while cards are moving and sleep once they are down, the monitor wakes for
its four samples a second, paint for the pointer, and the browser for a key,
the pointer or whatever the page's scripts asked to have done next.

That is what `/bin` is, and for a long time it was the only place a name was
looked for -- so a program had to be built into the machine to be run by
typing its name. The loading was never the missing half: every spawn reads
through the same VFS as `cat`, so an ELF on the disk has always loaded and
run. A name is looked for in the working directory first, then `/usb`, then
`/bin`: a program somebody has just downloaded or copied is the one they
mean, and a name in both runs the one in front of you rather than the one
that shipped.

**Processes, the way Unix means the word.** Starting a program used to be
one call: hand over a path, get back a pid. That is a spawn, and it is not
what a shell is built out of. A shell needs to make a copy of itself, change
something in the copy, and only then become the new program, because
everything it wants to arrange first belongs to the child and must not touch
the parent.

So `fork` shares the address space and then copies the saved interrupt frame
with one register changed — the one a system call's answer comes back in. That
single register is why both sides return from the same line with different
answers, and it is the whole of the trick.

Shares rather than copies, because the case a shell spends all day on is a
fork followed by an exec, and every byte copied by that fork is thrown away
a moment later when the child replaces the address space it was handed. Both
sides point at the same pages with the write bit off; the first write on
either side faults, and that page -- only that page -- is copied. When
nobody else is left holding it there is nothing to copy and the write bit
simply goes back on, which is what stops a long lived program that forked
once from paying for it forever. Measured on a program holding four
megabytes: the fork cost 4208 KiB before and costs 40. `exec` does the opposite: it makes
no process at all, it throws away the program running in one and rewrites the
frame the interrupt return is about to unwind, so it never returns.

**Descriptors, which are two things rather than one.** An open file used to be
an index into one kernel-wide array tagged with a pid. That worked and it was
not a process model: the numbers were global, a child inherited nothing, and
there was no such thing as standard output to redirect. Now there is a table
of open file descriptions — the file, the position in it, whether it may be
written — and a small array per process mapping the numbers a program uses to
them. `fork` copies the array, so a child inherits what the parent had open.
`exec` keeps it, which is the point. `dup2` puts one description at another
number, and that is redirection written out in full.

Every program became redirectable when one line of `sys_write` changed, and
not one of them was recompiled to know about it: they write to descriptor 1
as they always did, and what 1 means is now somebody else's business.

**A pipe** is a ring buffer with three rules. A reader with nothing to read
waits; a writer with nowhere to put it waits; and the third is how it ends: a
read on an empty pipe with no writer left returns zero rather than waiting,
because zero is how every program already spells end of file, and a pipeline
whose left hand side has finished must not hang its right.

**Stopping one.** Until there were signals, a program that looped held the
console until the machine was restarted, which is the difference between a
shell you can use and a shell you can demonstrate. A signal is raised where
the keystroke arrives rather than where the console is read, because by the
time anybody reads the console the program being interrupted has not read
anything for a while — it is off in a loop, which is why it is being
interrupted. And it is acted on in the scheduler, because that is the one
place every task passes through whatever it is doing: a program spinning in a
loop makes no system calls and would never notice a signal checked on the way
out of one.

**And a shell that is a program.** `/bin/sh` knows three system calls — fork,
dup2 and exec — and everything it does is those three arranged differently.
`cmd > file` is a dup2 between the fork and the exec. `a | b` is a pipe, two
forks and a dup2 on each side. `cmd &` is not waiting. There is no fourth
mechanism and no list of commands inside it: a program written tomorrow runs
exactly as well as one that shipped with the kernel. The shell in the kernel
is still there, because a machine with no `/bin` still has to be usable, but
it is no longer the only one.

**And the pages can run.** The engine in `userland/js.h` knows nothing
about pages — it runs a language, and it was written that way so it could be
tested without one. The language is JavaScript as it was written from 2015 to
2021: `let` and `const` with their scopes, arrows, template strings,
destructuring, spread, default parameters, classes with private fields,
symbols and iteration, Map and Set, generators, promises and async functions
(run on stacks of their own), patterns with lookaround and named groups,
typed arrays, proxies, and eval. Modules are there too: `<script
type="module">`, import and export with live bindings, `import()`,
`import.meta`, import maps and top-level `await`, which GitHub, MDN, Reddit,
Cloudflare and BBC Sport are written in. Intl is there as well, in English
as the United States writes it -- numbers, currencies, dates in about seventy
time zones, plurals, relative times, lists, sorting and segmenting -- and
every object says en-US whatever it was asked for. And BigInt: whole numbers
of any size, with every operator, exact comparisons and DataView's 64-bit
methods. A page's workers run too, each a script with a world of its own,
talking to the page by copied messages, on the page's own time; and a
function gives back the text it was written as, which is what some pages
build their workers from. Scripts run in the order a browser runs them: the
deferred ones and the modules after the page has been read, not in the order
they were written. Web components are drawn: the shadow tree a component's
script attaches is laid out where the component stands, with its slots
filled and its own style sheets on it alone, and the components inside it are
made and told they are in the page as a browser tells them. Streams a page
makes are read and written as a browser does (through readers and writers,
as async iterators, teed, piped and transformed, a fetch's body among them),
and a page may be up to 1024 modules. A page can
draw on a canvas: shapes, curves, strokes with their joins, caps and dashes,
gradients, patterns, clipping, transparency and the ways one drawing is laid
over another, text in the browser's own letters, pictures, and the pixels
read and written directly; a chart library or an animation draws as it
would anywhere (shadows and filters are not drawn).
A page's scripts may hold a quarter of the memory the machine has free,
between 24 and 128 megabytes, at once: a collector gives back what they
have finished with, finding what is still in use by looking through the
machine's own stacks and memory for anything that points at it.
What it has instead is two hooks, how a property on a host object is read
and written, and `userland/jsdom.h` is the browser filling them in.

An element is a plain JavaScript object with its index in the document
written on it, so reading `el.textContent` walks the document as it stands
rather than a copy taken when the object was made, and writing it changes the
document the layout is about to read.

The world a script runs in is opened when the page is built and closed when
the page is left, rather than torn down the moment the scripts finish. That
is the difference between a page something happened to and a page that is
running: a handler is by definition a piece of a program that runs after the
program has finished, and before this there was nothing left for one to run
in. A page with no script and no handler attribute opens nothing and costs
nothing, which is still most pages.

What is bound is what a page can actually do. Reading and finding:
`getElementById`, `getElementsByTagName`, `textContent`, `className`,
`classList`, `id`, `tagName`, `value`, `checked`, `getAttribute`,
`setAttribute`, `parentNode`, `parentElement`, `firstChild`, `lastChild`,
`nextSibling`, `previousSibling`, `children`, `querySelector`,
`querySelectorAll` and `document.title`. Changing: `createElement`, `createTextNode`,
`appendChild`, `insertBefore`, `removeChild` and `remove`. Hearing:
`addEventListener` and `removeEventListener`, `onclick` and its relatives,
with an event that carries the element actually hit, `preventDefault` and
`stopPropagation`, delivered from that element up to the document. And
later: `setTimeout`, `setInterval` and the two that cancel them.

Appending a node that is already somewhere moves it, and putting an element
inside its own descendant is refused — that one is not a wrong answer but a
ring, and everything that walks children until there are none walks it
forever.

The selectors are the ones the style sheets already use, rather than a
second implementation of the same question. A page's idea of what
`nav > a.current` picks out has to be the same whether it came from a sheet
or from a script, and two of those agree until they do not -- and the day
they stop is the day a page styles one element and scripts another.

And the language has regular expressions. Literals and character classes,
anchors, groups capturing and not, alternation, and the repetitions each
greedy or lazy, with the g, i and m flags; `test` and `exec` with
`lastIndex`, and `match`, `search`, `split` and `replace`, the last with
`$1` and `$&` or with a function if the page would rather decide. No
lookahead, no lookbehind, no backreferences and no named groups: those are
refused when the pattern is compiled and the script is told which, because
a page that says what is wrong can be fixed and a page that silently
matches the wrong thing cannot.

The interesting part of that is the slash, which is the same character as
the one that divides. `a / b` and `/ab/` differ only in what came before,
so the lexer carries whether the token it just read could end an
expression -- after a number, a name, a string or a closing bracket a slash
divides, and anywhere else it opens a pattern.

Arrow functions, `instanceof` and labelled `break` and `continue` are here
because google's front page asked for them and said so one script at a
time. `instanceof` is not a walk up a prototype chain, because there is no
chain a script can reach into; every object made with `new` remembers what
made it instead. What is missing there is inheritance, and that is written
down rather than left to be found, because a false where a page expected
true is a branch not taken and the page looks like it decided something
rather than like it broke.

What is still absent is absent rather than approximated: no capture phase,
because a listener registered for capture and run at bubble time is worse
than one not run; no `innerHTML`, because that means running the parser
over a fragment and this parser builds whole documents; and no classes, no
generators and no `async`, which the parser refuses by name. A script that
uses `class` is told this engine does not have classes, which is a fact
somebody can act on, where treating it as an identifier would produce a
syntax error four lines later about something unrelated. A property that is
missing is better than one that quietly returns undefined and lets a page
believe it worked.

What it does have, it does the way every other engine does, because a page
tested somewhere else relies on the details. A number reads as the double
nearest its decimal and prints as the shortest decimal that reads back the
same, so 0.1 + 0.2 is 0.30000000000000004 and not 0.3 -- the hard cases are
worked out in whole numbers as large as they need to be. An object's keys
come back in the order they were made, the numbered ones first. A mistake is
an Error, a TypeError or a RangeError, with a name and a message a catch can
look at, and `new Error('x')` is a page's own. And a call gives back what it
used once it returns, unless a function made inside it can still reach it,
so a loop can call a small function as often as it likes: it used to run
out of memory in about forty thousand calls.

**And the forms work.** An `<input>` used to be laid out as nothing at all:
the layout had a name for a field and never made one, so there was no box to
click, nothing to type into and no path from a filled in form to a request —
which is to say a search box, the commonest thing on the web, did not work.
Text fields, passwords, checkboxes, radio buttons, textareas, buttons and
hidden fields are drawn now, take the keyboard, and are sent on Return or on
the button. A control keeps its value in the document as the attribute a
page would have written it in, so the layout, the drawing, a script asking
`el.value` and what is submitted are all one answer rather than four that
agree until somebody types.

Click to place the caret or drag to select text. Double-click a word or use
Ctrl+A for the whole field. Shift with the arrows, Home or End extends the
selection. Ctrl+C and Ctrl+X act on the selection and leave passwords off the
clipboard. Ctrl+V respects the field length limit. Tab and Shift+Tab move
between editable fields, read-only text and checkboxes or radio buttons.
Disabled controls are skipped and left out of the request. The editor still
uses a single line and a 1,023-byte buffer.

Click a dropdown or Tab to it and press Space. Use the wheel to scroll
long lists. Arrow keys, Home, End and the first letter of an option move
the highlight. Enter accepts a choice and Escape cancels. In a list with
checkboxes, click or press Space to toggle each choice immediately and
press Enter to close. Forms send the option values, including a repeated
key for each selected item in a multiple-choice list.

`GET` puts the fields in the address and `POST` puts them in a body, which
is the whole difference between a form and a password in a server's log. A
redirect after a `POST` is followed with `GET` for 301, 302 and 303 and with
the method kept for 307 and 308, because sending the form again to wherever
it was sent is how somebody orders twice.

**Windows.** A compositing window manager: windows are off-screen surfaces,
the manager owns the chrome, the stacking order and the pointer, and the whole
screen is assembled into the back buffer and pushed once per frame so a window
moving over another leaves no trail. Title bars drag, clicking raises, the
close box closes, and a chip on the dock shows what is open.

**Find, which is not a launcher.** The dock used to carry a wide field
down the middle of it, and all that field did was open the launcher — a
second way to start a program on a desktop that already had one, sitting in
the part of the bar the window chips grow into, so a machine with a few
windows open had nowhere to put them. It is a button in the tray now, the
size of the clock beside it, and ctrl and f opens it too.

What it opens looks through what is on the screen. That cannot be done by
looking: a window is a rectangle of pixels and there is no text in a picture
of text. So a program says what it is showing — the browser publishes the
words of the page as laid out, the terminal the lines you can still see —
and find looks through that. The bar counts what it found, takes you to it,
and the program paints behind the word so you can see which one it meant.
A program that has said nothing is not searched and is not pretended to be,
which is why the bar says how many windows it can look in: "nothing to look
at" and "that word is not here" are different answers and the count tells
them apart.

**The dock.** A bar welded to the bottom of the screen means a maximised
window is not maximised: it stops short, and the last thirty pixels of the
display are spent on something that is looked at occasionally. A bar that is
always hidden means reaching for it every time, which is worse. So the
default is neither. Nothing wants the room and it is out, floating clear of
the edge with the wallpaper showing around it; something does and it slides
away and the window has the whole screen; put the pointer at the bottom and
it comes back over the window, and stays as long as the pointer is on it.

That is the default and not the rule. All three answers are a setting --
never tuck away, tuck away when a window needs the room, or always -- along
with the height, the gaps, the corner and what is on it. A gap of nothing
welds it back to the bottom edge, which is what this was for fifteen
versions.

A window covering the whole screen also means the wallpaper and everything
under that window are being drawn and then painted over, twelve times a
second if the wallpaper is one that moves. Neither is drawn at all now.

The dock remembers up to ten pins. When the row fills up, longer titles
shorten first, then narrow buttons switch to icons. On small screens use
the three dots to advance a page, right-click them to go back, or scroll
over the row. Scroll while dragging to move a pin between pages. Drop
outside the row to cancel. When a window fills the screen, move the pointer
to the bottom edge to bring the dock back and click its buttons.

For a while a second field sat in the middle of the dock, and all it did was
open that launcher. It was a start menu for a desktop that had one, in the
part of the bar the window chips grow into, so a machine with a few windows
open had nowhere to put them. The middle of the bar is bare now and what is
in the tray is a find, which looks for a word on the screen rather than for
a program to start.

There are no icon files anywhere in this project. The five on the desktop
are drawn: flat shapes in a thirty two unit square, scaled to whatever size
the icons are set to, so a bigger icon is a bigger drawing rather than a
small one in the corner of a large tile.

**Display sizing.** At boot the UEFI loader reads the monitor's preferred
timing from EDID when available. It ranks the modes the firmware offers by
fit and aspect ratio, with a pixel budget of 3840 x 2160 in either orientation.
Without a preferred timing it chooses the largest supported mode in budget.
A firmware-only framebuffer stays at its boot size until restart.

QEMU standard VGA can also supply EDID directly. Zelr reads preferred
progressive timings from the base block or a DisplayID 1.x Type I extension.
When those have no preferred timing, Zelr also checks CTA extensions for a
native detailed timing or a common progressive HDMI television format.
If the desktop exceeds available memory or the rendering limit, Zelr tries
a smaller mode with the same aspect ratio. For example, a 4K monitor with
8 MiB of video memory can run at 1920 x 1080. Zelr checks the actual mode
the card accepted. A card that rejects an odd
width gets a second try at the nearest lower multiple of eight. The BIOS
fallback is 1024 x 768. On cards with live mode switching, choose **Auto fit**
in Settings > Screen to return to the detected size. Enter a custom width
and height and press Apply for an unusual aspect ratio. Settings previews a
new manual size for 15 seconds. Press Enter to keep it or Escape to revert.
If the picture disappears, wait for the desktop to restore the previous
setting. Closing Settings, locking or switching away also cancels the trial.
Only confirmation writes the manual size to disk. Each side is limited
to 4096 pixels and the total to 3840 x 2160 pixels. Windows snapped to the
sides or corners follow the new screen edges and dock height. A free
window that shrinks to fit a smaller screen recovers its previous size
and position when space returns. A manual resize sets a new preference.
On VMware Workstation with SVGA II, leave **Auto fit** selected and enable
**View > Autosize > Autofit Guest** in Workstation. Zelr listens for
single-display resizing requests from the host. The guest checks each
request against its memory budget and supported dimensions. Manual modes
override host requests. Other adapters still use startup sizing.

**Pointer hover.** Browser updates link highlights and shows destinations
as you move the pointer. Changing focus or opening a desktop panel clears
the highlight. Closing the panel restores it under a stationary pointer.
Programs can call `win_want_hover(handle)` and handle `WIN_EV_HOVER`.
Coordinates are relative to the window content. A leave event carries
(-1, -1). The server combines consecutive moves and keeps clicks separate.

**The window server.** A program in ring 3 cannot touch the framebuffer and
cannot be handed a kernel pointer, so a window's pixels are allocated on a page
boundary and mapped into the calling process with the user bit set. The program
draws into that memory directly and asks for a repaint; the kernel keeps the
window and hands back only a small integer handle, checked against the caller
on every call. Input travels the other way through a per-window event queue.
`paint` is an ordinary ELF executable that uses nothing else: sixteen colours,
four brush sizes, and strokes interpolated with Bresenham, because the mouse
reports in jumps and without it a quick stroke is a row of dots.

**Drivers.** Framebuffer and VGA text consoles, PS/2 keyboard with
shift/caps/ctrl/alt, arrows and function keys, PS/2 mouse with a drawn
pointer, PIT at 100 Hz, and a 16550 serial port driven by IRQ4. A key carries
the modifiers that were held when it was pressed rather than when it is read,
because by then a chord has usually been let go.

**The filesystem.** Six directories. `/home` is yours and where the shell
starts, `/doc` is what shipped, `/cfg` is what programs remember, `/tmp` is
emptied at boot. The other two are not stored anywhere: `/bin` holds the
programs that live inside the kernel image, and reading a file in `/sys` runs
the code that works out the answer, so it is never stale. Files that ship
with the system are offered once, recorded by generation on the disk, so one
you delete stays deleted.

**The desktop's programs.** The terminal, paint and settings are ordinary ELF
executables in ring 3. The terminal is a shell that is not part of the kernel:
listing a directory, reading a file, writing one, starting another program and
fetching a page over TCP all go through int 0x80, and its `get` command does
an HTTP GET from user space. It has a line editor, history kept in `/cfg`, tab
completion over both commands and paths, and sixty-two commands of its own.
Settings is the interesting one, because it changes how the desktop
looks without being able to reach the window manager at all. It writes
`/zelr.cfg`, a plain "key value" file, and the window manager re-reads that four
times a second. Anything the window can do can also be done with the shell's
`write` command.

Twelve wallpapers, six of which move: drifting stars, travelling waves,
aurora, rain, wandering orbs and rings going out from the middle. They are
all cheap on purpose, because this has to stay smooth on a machine with no
graphics acceleration of any kind: a column fill or a few thousand points a
frame, never a calculation per pixel of the screen. The curves come from a
seventeen entry table, since the kernel is built with no floating point in it
at all.

**Fourteen programs.** The terminal, the file manager, the editor, paint,
settings, a system monitor, a music player, a calculator, a calendar, a
clock, a web browser, a picture viewer and two card games, all ring 3 and all using nothing the kernel does not offer
everybody. The browser has a section of its own further down, because what
is interesting about it is not that it is a program.

The monitor is the one that says most about the machine, and the number it
puts at the top took two goes. The scheduler counts slices, one for whichever
task it picked on each tick, and the share of ticks handed out looks like the
answer. It is not: this is a round robin kernel, so a loop waiting for a key
is picked every tick and spends the slice halted. Measured that way an idle
machine reads a hundred per cent, and it did.

So a loop that is only waiting says so, the kernel counts the ticks it slept
through, and slices minus those is work. Two things came out of that. The
processor figure means something, and the desktop stopped spinning its loop
as fast as the processor would go when there was nothing on it to draw, which
on a laptop is the difference between a warm machine and a cool one.

The calculator is integer arithmetic. It was written when a program that used
a double faulted on the first instruction that touched one; programs have the
vector registers now, saved with every task, and only the kernel is built
without them. Everything in it is a sixty four bit count of millionths.

The music player reads WAV files, which is a header and then the samples.
The hardware plays at one rate and in stereo and will not be argued with, so
a file recorded at some other rate is stepped through at a ratio held in
sixteen fixed point bits and a mono file has each sample written twice. Put
one on a USB stick, plug it in, and it is under `/usb`. It plays AAC as well,
which is what most music bought or ripped now is: an `.m4a` has its frames
found from its own sample tables and an `.aac` read header by header, each
decoded by the same AAC decoder the stream player uses. It is worked from
the keys as well as the pointer: up and down choose, Return plays, Space
pauses and goes on from the same place, and left and right play the one
before or after. A song played from the list is followed by the next; R
makes the list go round, and S plays it in a shuffled order, each song once
before any twice.

**Games** offers four offline games. Chips are for play only and reset
when the game closes.

In Solitaire, draw one card with Space or click the stock. Click an exposed
card, then a highlighted destination, or drag the card between piles.
Build down in alternating colours and start empty columns with kings.
Click a top card twice to send it to its suit, starting with aces. U undoes
a move. H hints at a legal move. Replay repeats the deal and N shuffles
a new one. Finish completes a cleared tableau with an empty stock and at
most one waste card.

Roulette uses a single-zero wheel. Choose a chip, click one or more bets
and press Space to spin. Right-click a bet to remove it, or use Clear to
remove all bets. Rebet restores the previous stake if you can cover it.
A number pays 35 to 1, a dozen pays 2 to 1 and the other bets pay 1 to 1.
Only the straight bet on zero wins when the ball lands on zero.

In Blackjack, Enter deals, H hits, S stands, D doubles, P splits and R
surrenders when available. Refill restores 1,000 chips after a loss leaves
you with none. In Poker, C checks or calls, F folds and R raises to the
displayed amount. The hand label uses only your visible cards and the board.

Blackjack is a six deck shoe reshuffled at three quarters, a dealer that
stands on every seventeen including a soft one, blackjack at three to two,
double on any two cards and after a split, splitting to four hands with
split aces taking one card each, insurance against an ace, and late
surrender. Every one of those is a decision a real table makes differently,
so the ones this table made are written at the top of the file: a game that
does not say which rules it is playing is one you cannot tell is wrong. The
two that cost the player are in on purpose -- the dealer peeks under a ten
or an ace so nobody doubles into a blackjack that was already there, and an
odd bet paying three to two rounds down, the way a table does.

Poker is no limit Texas hold'em against three opponents, with blinds, a
button that moves, four betting rounds, and side pots. The side pots are the
part that makes it a poker program rather than a program that deals cards:
a player who is all in for less can only win the layer of the pot they paid
for, and the rest goes on without them. The odd chip in a split pot goes to
the first winner left of the button, because a chip cannot be halved and
somebody has to have it. Heads up, the button posts the small blind and
speaks first before the flop and last after it, which is the opposite of
every other seat count and is where a game that just walks left from the
button plays its last hands wrong.

The opponents cannot see your cards. There is no function that takes another
seat's hand: each of them is given its own two cards and the board, scores
them, and decides against what the pot is offering. They bluff about one
time in nine from a hand they would otherwise check, because an opponent
that never bluffs is one you can fold against forever.

None of that is drawn from a picture. There is no image file for a playing
card any more than there is one for a desktop icon: the pips are discs and
triangles sized from the card, so a bigger card is a bigger drawing. The
shuffle is Fisher-Yates walking down, over a generator seeded from the clock
and then stirred by every click and keystroke -- a generator seeded from the
clock alone deals the same cards to a machine that boots and starts the game
at the same moment, which on a machine that boots in four seconds is not a
rare accident.

The two games used to draw into memory of their own and copy the finished
frame over at the end, and that is in the window server now where it belongs.
A window's surface was the pixels the desktop composites from: `win_commit`
marked the window dirty and swapped nothing, so there was no moment at which
a frame became finished. The first thing a frame does is paint the table over
everything, and the compositor is a task like any other, so it ran in the gap
before the cards went back on. What that looked like was a maximised poker
game with no cards, no seats and no buttons in it -- a timing fault wearing a
drawing fault's clothes, and one every graphical program would have had to
work around for itself.

**Opening a file.** A program could be started and could not be told
anything, so a file manager could offer to open a file in the editor and had
no way to say which file. A task now carries one string, which for everything
that uses it is a path: the file manager decides from the name which program
should have it, and that program is told which file. The terminal passes one
too, so `music /usb/tone.wav` and `notes readme` do what they look like.

**Scrolling.** A PS/2 mouse reports three byte packets because that is what a
mouse reported in 1987, and only starts sending a fourth after it is asked in
a way no ordinary sequence of commands would produce by accident: three
sample rates in a fixed order, and then asking the device who it is. One with
a wheel answers 3. Above the driver it is one number, steps since somebody
last looked, and the window manager hands it to the window under the pointer
rather than the focused one.

**Desktop appearance.** Glass is the default on a new machine. The title
bars, menus and dock blur and tint the pixels underneath them. The contents
of windows stay opaque. Choose Modern or Built in Settings for the earlier
styles. Existing choices in `/zelr.cfg` keep their meaning. Modern is
`look 0`, Built is `look 1` and Glass is `look 2`.

What material actually costs is three routines in `gfx.c`: a rounded
rectangle whose corners are measured with sixteen samples per pixel rather
than stepped, a soft round light, and a gloss. The corner one is the whole
difference between a curve and a staircase, and it is sixteen comparisons
per edge pixel, of which there are a few dozen per window.

The rest follows from the palette. A modern surface is near white, because
nothing on it is a bevel needing room above and below; a built one is a warm
grey for exactly the opposite reason, set out below. Both are derived from
the same three colours in the theme, so the six accents and the dark ground
work under either.

The focused window is edged in the accent. Under the built look a title bar
was a band of it and there was no doubt; with a flat title bar the only thing
left saying which window the keyboard is talking to is the depth of its
shadow, and nobody reads a shadow deliberately.

**A desktop that is built rather than tinted.**

The whole of the look is one idea: a surface is not a colour, it is a plane
with a light above and to the left of it. Everything raised has a bright top
and left and a dark bottom and right, everything sunk has it the other way
round, and a control says what it is by which way its edges go. A button is
raised, so it can be pressed; a list is sunk, so it cannot. Pressing one does
not tint it, it turns the bevel over and moves the label a pixel down and
right, so the thing is genuinely depressed. That reads as a press at any size
and in any palette, which a colour change does not.

Two pixels rather than one, because one is a line and two is a bevel: the
outer pair carry the strong colours and the inner pair the soft ones, and
together they read as a chamfer.

It is a grey and not an off-white for a reason that took a rebuild to see.
Chrome built out of edges needs a surface with room above it and below it,
and a near-white one has nowhere to put a highlight: every bevel collapses to
a single grey line and the whole desktop goes flat. So the ground is a warm
neutral a few steps down, which is the only part of this that is a matter of
taste rather than mechanics.

Windows are square under this look, because a bevel has to turn a corner to
read as one and a rounded corner has nowhere to put four edges. Nothing casts
a shadow, because a bevel already says which way is up and a drop shadow on
top of one is two answers to the same question. The panel is flush to the
bottom edge and the full width of it under either look, because a panel is
part of the machine rather than a card lying on the desktop.

All of it comes out of the theme, so the six accents and the dark ground
still work: the four edge colours are derived from the surface the same way
every other colour here is, and a program gets them in the same struct it
already reads. One header changed and every window in the system changed
with it, which is the test of whether a toolkit is one.

**A menu bar, at last.** File, Edit, View, Help. The thing most missing from
this desktop: every window had its commands behind whichever button its
author found room for, so no two programs put anything in the same place and
nothing was discoverable. The file manager has one now, and everything in it
does what the toolbar button or the context menu does. A command reachable
two ways is not duplication, it is the difference between a program you can
learn and one you have to be told about.

**Desktop icons, drawn rather than stored.** A bitmap for each would mean a
file format, a loader for it and a directory to keep them in before anything
appeared on the screen at all, and at thirty two pixels a drawn shape and a
stored one are the same picture. Single click selects, a second within half a
second opens, because dragging one has to start with putting the pointer on
it. A program's first window opens to the right of them rather than on top,
which is the only reason to have put them on the left.

**A click that was never delivered.** A window's events arrive through a ring
of thirty two, and a pointer crossing the screen fills it with nothing but
positions. So the press was dropped for want of room, the release turned up
once the backlog had drained, and a release with no press before it sets
nothing: the program sees the button go up from a state where it was already
up. Nothing in the path reports a dropped event, so what this looked like was
a button that did not work, three times over, with the pointer sitting on it
in the photograph.

Positions are folded into one another now, so the ring cannot fill with them.
Which events count as positions took a second attempt: the release carries no
buttons and so does the move after it, and folding one into the other on that
alone puts the release wherever the pointer went next, which for a button
means it was let go somewhere else and the click is lost again. An event is
overwritten only when it carries the same buttons as the one before it and
the one after it.

**A web browser.** It opens a TCP connection with this system's own stack --
one of several, now that there are several to be had --
asks a server for a page, reads the HTML, lays it out against the width of
its own window and draws it with the letterforms in `face.h`. There is an
address bar, a history with back and forward, a scrollbar, and links you can
click.

It used to have no CSS at all, and drew pages the way pages were drawn
before there was any: headings bigger, links blue, one column. That is a
defensible answer for a document and the wrong one for the web as it is,
where the difference between a menu and a list of links, or between a
sidebar and the article, exists only in a style sheet. Without one a page is
not simplified — it is read in the wrong order, and nobody is told that is
what is happening. So there is a style sheet reader now: selectors with every
combinator, the cascade (the browser's own rules, then what the markup says
about itself, then the page's, each by `@layer`, then specificity, then
source order), inheritance, the box model, and block, inline, flex and table
layout.

Laying a page out works out which rules match each element once, however
often its style is asked for, and passes over a rule that wants an ancestor
the element does not have without walking up to look. A flex row inside
another is measured without being laid out twice, which had doubled the work
at every level of nesting. On a page of two and a half thousand elements a
relayout went from 708 million cycles to about a hundred.

Inline boxes have edges. An inline element's margin, border, padding and
background are applied on the left and the right, which is the difference
between a navigation bar and the word `GmailImages`: on a real page the gap
between two links written one after another is padding and nothing else. The
top and bottom deliberately are not, because padding above an inline box
does not move the line it sits on, and a layout that pushed the line down
would space every paragraph containing a styled word differently from one
without. A box that begins on one line and ends on another is drawn as
nothing rather than as a band across everything in between.

A page that asks to be replaced by another with `<meta http-equiv="refresh">`
is followed, bounded and never to its own address, because a page that
refreshes to itself is a loop every browser has had to stop.

And the page can be used rather than only read. A click goes to the page
before it goes to the browser, so a page that says the ordinary consequence
should not follow is obeyed; forms are drawn, typed into and sent.

Pages laid out the ways pages are laid out. Tables have columns: each as wide
as its widest cell needs, the table as wide as its columns or as it was told,
cells spanning rows and columns, and the attributes old markup still says it
all with -- `bgcolor`, `width`, `align`, `valign`, `cellpadding`, `border`,
`<font>` -- counted for less than any style sheet and more than the browser's
own. Floats go to their side and the lines beside them are shortened, so a
sidebar is beside the page and a picture has the text round it. Flex rows
wrap, and never squeeze an item narrower than its longest word. An
inline-block is laid out as a block and placed like a word, and a block
inside a link is still a block. Media queries are read for the window's
width, so a page gets the layout written for its size, and a style sheet for
print or a dark scheme is not taken for the page's. Selectors can ask about
attribute values, siblings, `:nth-child`, `:not` and elements the browser has
no name for, and states nothing is in when a page is drawn, such as `:focus`,
no longer match everything. Grids have their columns (lengths, percentages,
`fr`, `repeat()` with `auto-fill` and `minmax()`) and their named areas, so a
page's header, sidebar and article go where its `grid-template-areas` draws
them; placing an item by line number is left to the flow. `@supports` is
answered as this browser would, so a page's fallback for a browser without
something is the one it gets. GIF pictures are drawn (the first frame), and
WebP ones, lossless and lossy, with transparency and the first frame of an
animation. An SVG written into the page, the way most sites draw their logos
and icons, is drawn at the size the page gives it and in the colour of the
text around it, and a strip of cards in a grid that would scroll sideways is
laid out as rows of the cards that fit. The browser sizes, positions and
repeats background images, paints icons through masks and clips linear
and radial gradients to rounded corners. Radial gradients can use circles
or ellipses, named extents, explicit radii and off-centre origins. A picture's
clear parts show what is behind it. A picture can fit its box and have
rounded corners.
Custom properties (`--brand` and `var(--brand, fallback)`, inherited from
`:root`), `calc()`, `min()`, `max()` and `clamp()` are worked out, which is how
most sites written this decade give every colour and size. Two-colour
CSS `color-mix()` expressions support sRGB, linear sRGB and OKLab, including
nested mixes and percentage weights. Translucent letters blend with the
pixels behind them, including gradients and pictures. The browser paints
the first two layers of CSS text shadows, with inherited colours, offsets
and soft edges. Blur is approximated per glyph with a reusable 9 KiB mask.
Up to ninety-six
style sheets are read, each address once, with their `@import`s. What a page
puts in `::before` and `::after` is drawn as a box of its own -- its words,
an attribute's value, a block or a float with its own style -- though a
character from an icon font, which this browser has none of, is left out.

And a page's styles follow its scripts. The sheets used to be read once,
before any script ran, so a style element a script added or rewrote, a rule
it put in with `insertRule`, and a sheet it linked later never reached the
screen -- which is how most React pages are styled now, by emotion or
styled-components in the browser, and how most pages load the sheet they do
not need first, preloaded or linked for print until its onload says
otherwise. Now what the page's own sheets gave is kept as it was read, and
whenever the page's styles change everything else is read again after it:
style elements, links, a sheet's rules as a script left them, and the sheets
a script made and adopted. To a script the sheets are objects as well
(`document.styleSheets`, `cssRules`, a rule's selector and style, `new
CSSStyleSheet()`), and a stylesheet link says when it has loaded.

**What travels, and how often.** The body is asked for compressed and put
back together on arrival, using the deflate that was written for PNG with a
different wrapper in front of it — three to five times fewer bytes, which on
a machine this size is the difference between a page arriving and a page
arriving eventually. The connection is kept between
requests when the answer said how long it was, so a page and its pictures
are one handshake rather than a dozen, and over https a dozen of the
expensive kind; a kept connection that the far end has closed is not a fault
but the ordinary way of things, so a request that fails on one is tried once
more on a new one — but only when nothing came back at all, because a
request the server answered and then dropped may already have been acted on.
A request says which page asked for it, as every browser's does and no
more than the page's referrer policy allows: the whole address to the same
site, only the site to another, and nothing from an encrypted page to a
plain one. And cookies are remembered, with domain and path matching, so that a session
survives a click. They live in memory and go when the browser does, which is
a decision rather than half a job: a cookie written to disk is something
somebody has to be able to find and delete, and there is nowhere to say so
yet.

The work is not in the request. It is in the three ways a server can say
where a body ends, all of which are common and only one of which is obvious:
a content length, chunks each with their own size, or nothing at all and the
body ends when the connection does. A client that knows one of them loses the
end of about half the web without ever reporting a problem. It is also in the
markup: script that looks exactly like prose to anything reading for angle
brackets, tags that are never closed, entities that are not the characters
they spell, and a page full of curly quotes and dashes on a machine whose
font is the printable half of ASCII. Each of those is written back the way it
was written before there was anything but ASCII, so a reader loses the shape
of a mark rather than the sense of it.

It does https, which is most of the web and was most of the work. A typed
name goes to https unless it says otherwise, because guessing the other way
sends the address itself in the clear and then follows a redirect to the
encrypted one, by which point the thing worth hiding has already been said
out loud. The status line reports which of the two happened, in words,
either way: marking only the encrypted case teaches people to read a missing
mark as nothing in particular.

What the encryption proves is narrow and the browser does not overstate it.
It means the bytes came from whoever holds the name that was typed, because
a signature chains from that name to an authority this machine was built
trusting. It does not mean the site is honest or the page is safe.

**YouTube, Twitch and a Google search.** None of the three sends a page.
YouTube and Twitch send a few kilobytes of markup and megabytes of script,
and the script builds the page, so what a browser that cannot run that
application used to show was nothing. But what the page would show is
there to be read: YouTube puts it in the page as data, a megabyte and a half
of it, and Twitch answers it from a public API. So for those two the browser
reads that and draws a plain page of its own (`userland/sites.h`): on
YouTube, searches, a video with its description, the ones beside it and its
comments, channels, playlists and Shorts; on Twitch, who is live, its categories and
the streams in each, a channel's past broadcasts, and a search for
channels; every row with its picture and a link back to the site's own
address. A video's page shows
frames from it too, taken from the storyboards YouTube keeps for scrubbing:
sheets of small pictures at a fixed interval all the way through, and a
Twitch past broadcast does the same from Twitch's own. The JSON is read where
it lies rather than parsed into a tree, and everything taken from it is
escaped before it goes into the page, since it came from somebody else.

**Stream controls.** Twitch's Watch live link opens the HLS player.
Press Space or K to pause and resume, M to mute, and Up or Down to change
the player's volume. The sound card may still have about a third of a
second queued. Pausing a live stream stops requests. If the broadcaster
removes the old segments, playback resumes near the live edge. To skip
the backlog yourself, click **Go live** or press End. This also works
while paused. The player refreshes the playlist and starts from the
newest pair of segments.

The player follows up to five redirects for each HLS request. It resolves
relative links from the final playlist address, accepts signed addresses
up to 16,383 bytes and reads chunked segments with HTTP trailers. Run
`python tools/playcheck.py --redirects --fmp4` for the local redirect
fixture or `python tools/playcontrols.py --moving` for a sliding live
window.

For a finished HLS playlist, click the timeline or press 0 through 9 to
jump in tenths of the recording. Left and Right move one segment. Home
and End go to the first and last segments. Space replays a finished
recording. Seeks start at the segment boundary, so their precision depends
on the stream. The player indexes up to 16,384 segments in a playlist
under 1 MiB. These controls apply to the separate Player window. YouTube
uses the browser's own video controls and still has a verification issue.

The player (`userland/play.c`) asks
Twitch's API for an access token the way Twitch's own page does, takes the
channel's playlist with it, and fetches the two-second pieces of the stream
as they appear. Each piece is an MPEG transport stream (`ts.h`) of AAC
(`aac.h`) and H.264 (`h264.h`), both decoders written here from the
standards -- or, for the channels Twitch now sends that way, fragmented MP4
under an initialisation segment (`mp4.h`, the reader the browser's video
uses). The sound is checked sample for sample against Windows' own
decoding of the same files; the picture is exact by the standard, and is
checked frame for frame against Windows' decoding of streams Windows made and,
in the gate, of every rendition of a live channel, which have what Windows'
encoder never makes (the 8x8 transform, temporal direct prediction, weighted
prediction). The tables are numbers read out of the standards' published
reference software and checked to be whole. The player starts at the smallest
rendition and moves up while decoding takes well under the time it covers;
each frame is shown when the sound reaches it, the clock being the sample
being heard. It is a program of its own so that the waiting a stream does is
never the page's, and it writes no more than the sound card has room for, so
its waits are on the network rather than in a write. A harness serves a
stream from the host, clicks its link in the browser on the desktop, measures
the recording (its pitch, its length, any gap where the card ran dry) and
looks at the screen while it plays, for colours the stream holds, each for as
long as the sound says it should be there.

Run `python tools/playcheck.py --long --fmp4` for the 65-segment local
recording, `python tools/playcheck.py --video-only` for a stream without
audio, and `python tools/playcontrols.py` for pause, mute, timeline seeks
and replay. The guest plays synthetic test tones into a temporary WAV file.

A page's own player plays as well, the way the players on the web do it:
by Media Source Extensions. The page's script fetches the pieces of a film
itself and appends them to a `MediaSource` given to a `<video>`, and the
element does what the standard says -- `play()` and its promise, the ready
states climbing as the buffer reaches past the playing position, seeking,
waiting, `timeupdate` four times a second, `ended` -- while the pieces,
fragmented MP4 holding H.264 and AAC, are taken apart (`mp4.h`), decoded,
and played on the sound's clock (`media.h`), the picture drawn in the
element's box -- and only that box redrawn for each new frame, with
whatever the page lays over the video drawn over it again. Pausing,
seeking or leaving the page is heard at once: what the card still held is
dropped rather than left to play out. A page that simply names a file for its `<video>` or
`<audio>` plays too: an MP4 is asked for a stretch at a time by byte ranges,
its index found wherever the encoder put it. The players most sites use
run on it: hls.js, which reads a stream's playlists and turns its transport
stream into what the element takes, plays a stream with its sound apart from
its picture (tried on the host with public test streams). A harness serves
pages that do both from the host, and checks what the element told, the
colours in its box and the sound at the card.

**Live playback.** When a page supplies a live seek range, the browser
shows a Live timeline. Its start is the earliest available point in that
window. Click the timeline or enter a time with Ctrl+J relative to that
start. For example, 1:12 selects a point 72 seconds into the window.
Playback still depends on the site providing the requested segments.

Media Source Extensions apply append windows after the timestamp offset.
Frames crossing a boundary are skipped, and video resumes at a keyframe.
The player releases staging buffers larger than 1 MiB after parsing a
complete fragment. Run `python tools/livewindow.py` to test live seeking
and stereo playback on a local fixture.

**Media controls.** A page's audio or video element with `controls` gets a
bar below the page. Click or drag the timeline to seek. Next switches between players. Ctrl+K plays or pauses,
Ctrl+M mutes, Ctrl+Left and Ctrl+Right move ten seconds, and Ctrl+Up and
Ctrl+Down change the volume. Use the shortcuts with the cursor outside text
fields. Click the speed button on wider players to cycle through 0.5x to 2x,
or use Ctrl+[ and Ctrl+] to slow down or speed up in quarter steps.
The browser resamples audio with the video, so pitch changes with speed.
Page scripts can set playbackRate from 0.25 to 4 and use fastSeek().
The played ranges exclude skipped sections and retain up to 64 separate
intervals. A video can notify scripts of each new picture through
requestVideoFrameCallback(), with the decoded timestamp, dimensions and
frame count. A busy page may receive only the newest picture. The display
time estimate uses the handoff to the renderer.

One player at a time has the sound card. Silent and muted videos
leave it available. Direct MP4, M4A and WAVE links open with controls unless
the server marks them as downloads. WAVE playback accepts uncompressed
8-bit or 16-bit PCM, mono or stereo, at 8–48 kHz.

**Finding text.** Ctrl+F searches the desktop's sample of the page.
Ctrl+G searches the entire laid-out page. Type a word or phrase, use Enter
for the next match or Up for the previous one, and Escape to close.
The status bar counts matching words. Use Prev and Next to wrap around
the page or X to close the search in wider windows.
Ctrl+R reloads the current page.

**Alternate sources.** If a media file fails before metadata arrives,
the browser tries the next compatible source listed by the page. It keeps
the volume and mute settings. Video boxes use the page's CSS aspect ratio
while waiting for the first frame.

**Browser tabs and privacy.** Ctrl+T opens a tab outside video view and
selects the address field. Middle-click or Ctrl+click a link to queue it
without interrupting the current page. A dot marks a queued link. Its page
loads when you select it. Browser settings lets you switch these gestures
to new windows. Right-click a link to open it immediately in a new tab.

Drag tabs to reorder them. Middle-click a tab or use its close button to
close it, including a background tab. Ctrl+Tab and Ctrl+Page Down advance.
Ctrl+Shift+Tab and Ctrl+Page Up go back. Ctrl+1 through Ctrl+8 select by
position and Ctrl+9 selects the last tab. Ctrl+W closes the active tab.
Right-click a tab or the + button for tab actions. Ctrl+Shift+Page Up and
Ctrl+Shift+Page Down move the active tab left and right.

Ctrl+Shift+A searches open tabs. You can also right-click the active tab
and choose **Search open tabs**. Type words from the title or address,
choose a match with the arrow keys or Tab, and press Enter. You can also
click a result. Escape returns to the page. Regular and private tabs have
separate results. The search stays inside the browser window. Closing a
tab switches to a neighbour in the same group when one is available.

An unfinished address or search in the address bar stays with its tab,
including the insertion point. Closing a tab discards that draft.
Ctrl+Shift+K duplicates the current tab, including its Back and Forward
lists, scroll positions, text zoom and private mode. Session storage stays
with the original tab. The duplicate gets the committed address. Ctrl+Shift+T restores up to eight
recently closed regular tabs, newest first, with their navigation and zoom.
Clearing or pausing history empties this recovery list. Only the active tab runs. Returning to a tab
reloads it without adding a second visit to history. Save unfinished work
before switching.

Ctrl+Shift+P opens a private tab. Private tabs share temporary cookies until
the last one closes. Private visits stay out of history and closed-tab
recovery. Bookmarks and downloaded files remain. Websites and network
operators can still see traffic. Each new group of private tabs starts
with cross-site cookie protection on. Sharing cookies in one group
leaves the other group's protection unchanged.

Press Ctrl+, or open `about:settings` to pause history, change cookie
protection and choose how links open. Set the text size for new tabs
from 10 to 28 px. Ctrl+0 restores this size in the current tab. Choose
**Save defaults** in a regular tab to keep these four preferences in
`/home/webprefs.cfg` for future windows. **Reset this window** restores
the built-in choices until you close it. Save again to keep the reset.
Other open windows keep their own settings.

Clear site data
asks for confirmation, then clears cookies, local storage and session
storage for the current group of tabs (regular or private). This may sign
you out. History, bookmarks and the other group stay intact. Cookie
protection separates embedded cookies by top-level host. It does not
prevent fingerprinting or provide a full public suffix list.

**YouTube playback is experimental.** Click a video title or thumbnail to
load the full watch page directly. Zelr prioritizes the player script and
requests playback once. If YouTube is still showing its poster without
a video source, Zelr forwards the selection to the player's Play button.
If the site still waits for input, click Play.
Watch links, including direct URLs, fill the browser window once decoded.
Video view defers YouTube's desktop interface while the player is active.
Selecting Page lets the interface finish loading, which can take several seconds.
If no picture arrives within 20 seconds of deferring the interface, the
browser lets it load automatically.
Click the picture to pause or resume. Use Page and Video, or Ctrl+T, to
switch between the site and the window-sized picture.
The bottom bar shows Zelr's own playback controls. Click or drag the
timeline to jump, or use Ctrl+Left and Ctrl+Right for ten-second steps.
Ctrl+J accepts seconds, minutes and seconds (1:12) or hours, minutes
and seconds (1:02:03). Type 80% to jump four fifths of the way through
the video. Use +30, -1:00 or +10% for jumps relative to the playhead.
Hover over the timeline to preview the target time in wider windows.
YouTube may request browser verification after
about a minute, which can interrupt playback and prevent further seeks.
Recent pictures can be replayed without decoding again. Video view keeps
up to 64 MiB of pictures in memory, reducing the limit to 16 MiB or turning
it off when memory is low. A thin line under the timeline marks the cached
interval. Higher resolutions leave less time in this cache.
For other buffered jumps the decoder works forward from a keyframe before
resuming audio. Outside the buffered range, playback waits for YouTube to
supply more data.
When the home page has no recommendations, a labeled shelf shows real
search results for nature documentaries.
Ctrl+R opens the reader for descriptions and comments. Ctrl+U returns
to the original site. Use 1 GiB of guest RAM and Intel HD Audio as above.

The browser now preserves paths and queries up to 4,095 bytes. The old
639-byte limit cut off long media requests. Playback with sound was tested
on “Me at the zoo” in QEMU. There can still be pauses, delayed controls,
layout problems and rejected requests. Direct YouTube embed links now
open as watch pages to avoid the embedded player's error 152-4.
Some longer videos stop around one minute. In the 7:32 Feynman interview
test, the playable range ended at 60.52 seconds. YouTube returned HTTP 200
with a 170-byte control response requiring verification and no media.
The browser checks the stream protection field in the reply, independent
of its size. It still hands the full response to the site's own player.

When verification is required, the timeline highlights the buffered ranges.
For a recent refusal, the first jump outside those ranges keeps playback
going if the current position is still available. Repeat the jump within
three seconds to retry. Playback can stall if verification remains
incomplete. The browser cannot yet reliably complete this check.
To test the decoder independently, run `python tools/msecheck.py --long`.
It uses the local colour and stereo tone fixtures and checks both audio
channels, the number of frames and any playback waits.

For a streaming test, run `python tools/msecheck.py --sequence`. The page
appends 45 copies of a short clip to separate audio and video buffers.
Each copy restarts its timestamps at zero. In MediaSource sequence mode,
the browser joins these groups on one timeline even when a network chunk
ends in the middle of a fragment. Add `--jump` to seek to 1:12 and check
both audio channels after the jump. These local tests do not contact
YouTube or Twitch.

Google's results are made by a program that first decides whether a
person is asking, which is not something to get round, so a search asked of
Google is asked of DuckDuckGo, and the page says that too.

**The network, and being straight about it.** There is an icon on the panel
next to the speaker, and it says three things apart rather than two: no
link, a link with no address, and a link that can reach something. The
middle one is the state people actually get stuck in, and an icon with two
states cannot show it, which is why a cable plugged into a router with no
DHCP behind it looks, on most machines, exactly like no cable at all.
Clicking it opens a panel with the card, the address, the router, and a
button that asks for one. The machine asks by itself at startup, so the
button is for when that found nothing to answer; before it did, a freshly
booted machine sat there with a working card and no address while everything
that touched the network failed saying something else about itself. Either
way the asking happens in a task of its own, because a compositor that stops
for the length of a DHCP exchange is a desktop that freezes whenever somebody
plugs a cable in.

The panel also says what wireless hardware is present and whether it can be
used, which needs explaining. Most wireless cards run the 802.11 MAC as
firmware on a processor of their own, and that firmware is a binary from the
vendor. A kernel written from scratch cannot make such a card transmit at
all: the logic is not missing, it is on the other side of a chip that will
not start without its own software, and no amount of further code changes
that. Atheros parts are the exception, because their MAC is in hardware.
So a machine with wireless it cannot use says which card and why, which is
more useful than an empty list of networks and a good deal more honest.

Above whatever card it will be, the station is written: it scans the
channels for networks and what they protect with, joins one with
authentication, association and WPA2's 4-way handshake (the access point's
third message checked for every way an attacker's could be wrong, the group
key unwrapped), and then carries Ethernet frames encrypted with CCMP,
dropping any that are replayed, altered or sent in the clear once there are
keys. The encryption reproduces RFC 3610's vectors and the 802.11
standard's own test frame byte for byte, and the self test joins a
simulated access point written from the other side of the standard. It
is the machine's network as a card would be, behind the same device the
stack sends through. The shell's `wifi` scans, joins and leaves, and so does
Settings' Wireless page -- the networks heard, one chosen, its password,
join -- and the address follows a join by itself, as it does a cable at
startup. Use Tab or Shift+Tab to cycle through nearby networks, then
type the password and press Enter. Escape, changing the selection and
leaving Wireless clear the password. Settings keeps network names off
the serial console. A harness boots a machine with no network card and the simulated
access point as its radio, joins with the shell and then with Settings,
gets an address over the air and pings. No card's driver uses it yet.

**Ethernet over USB**, which is the answer to a laptop whose wireless will
not start without a vendor binary. There is still a socket on the side of
it, and a phone with tethering turned on presents itself as a network
adapter over the same protocol an adapter does. Nothing in it has to be
taken on trust from a binary: RNDIS is published, it is two bulk endpoints
and a handful of messages posted through the control endpoint, and it runs
over the xHCI stack that was already there for the keyboard.

Two things in it cost an afternoon each and are worth writing down. The
buffers a control message is built in cannot be on the stack: the controller
is handed a physical address and this kernel hands it the pointer it has, so
anything it is pointed at has to live where the two are the same, which the
heap is and a kernel stack is not always. And a query carries no information
buffer, so the offset of that buffer is zero: naming an offset for a buffer
that is not there puts it one past the end of the message, and a device that
checks stalls the whole transfer. What that looks like from this side is one
message sending and the next one not.

**WPA2, written out.** Joining a protected network is not sending the
password: the password never crosses the air. Both ends grind it into the
same key and then prove to each other that they did. All of that is
arithmetic and none of it needs a radio to be right, so it is written and
checked first: SHA-1, HMAC-SHA1, PBKDF2 and AES, and on top of them the key
a password and a network name turn into, the session keys, the signature on
a handshake message, and unwrapping the group key.

Every number it is checked against is somebody else's: FIPS 180-1, RFC 2202,
RFC 6070, IEEE 802.11i annex H, FIPS-197, RFC 3394. That is the point.
Cryptography that has only been made to agree with itself is cryptography
nobody should trust, including whoever wrote it.

Two details worth the space. The addresses and nonces go into the derivation
smallest first rather than in the order they arrived, because neither end is
in charge and both have to sort the same pair the same way; getting it wrong
gives two keys that are each perfectly well formed and are not the same, and
it surfaces later as traffic that cannot be read. And a signature is
compared a byte at a time with no early exit, because a comparison that
stops at the first difference tells anyone who can time it how much of a
guess was right.

**A trackpad.** The pad in a laptop answers as that same 1987 mouse unless
it is asked otherwise, and the asking is a knock of the same kind: there is
no command that takes an argument, so the argument goes through four
set-resolution commands two bits at a time, and a status request reads three
bytes back. A mouse answers with its resolution. A Synaptics answers with
0x47 in the middle byte, and that is the whole identification.

It has to be done before interrupts are on, which is not a detail. After
that the timer drains the 8042 on every tick and hands what it finds to the
packet decoder, so the three bytes of an answer are taken before the read
sees them, and a pad that is present and answering correctly reports as
absent.

What comes back is where the finger is, and a pointer needs how far it
moved, so the work is subtraction and the bugs are all ways subtraction goes
wrong. A finger that lifts and lands elsewhere must not drag the pointer, so
the first report of a contact sets an origin and moves nothing. A pad is
four thousand units across and a screen is a thousand pixels, so the
difference is divided down, and the remainder is kept, because a pointer
that cannot be moved slowly cannot be aimed. A finger arriving or leaving
changes which contact is being reported, and the jump that causes is caught
by noticing the count change rather than by the distance: the first attempt
used distance alone, with a limit smaller than an ordinary flick, and threw
away real movement.

Two fingers scroll. A tap is a contact that ended quickly and went nowhere,
one finger for the left button and two for the right, held for a few ticks
afterwards because the window manager reads the buttons once a pass and a
click released before the next one never happened.

No emulator has one of these, so none of that can be checked against
hardware here. What is checked is the decoder, by assembling reports and
feeding them to it, and the checks were themselves checked by breaking the
decoder six ways to see that each break is caught.

**Shell.** Reads from the keyboard or the serial line, whichever produces a
character first, so a person can type at it and a script can pipe into it. It
is still the kernel's own, on the console; the one in a window is a program.

## writing a program for it

Four files in `sdk/` are everything a program needs: `zelr.h`, which is the
seventy-three system calls and a little sugar over them, `zelr.ld`, which says
where a program is linked, a build line, and an example.

```bash
bash sdk/build.sh hello.c
```

That is a freestanding static ELF. Put it anywhere on a zelr disk and type
its name. It does not have to be in `/bin` -- `/bin` is the directory of
programs pasted into the kernel image, and a program does not have to be one
of those any more than a file has to be.

`sdk/README.md` is the interface written down: where a program begins and
what is on its stack when it does, the address space it is given, and what
each compiler flag is there to prevent.

The programs in `userland/` are built with exactly those four files and
nothing else, which is the only way to know they are enough. And
`tools/sdkcheck.py` copies them into a directory outside this repository,
builds there, writes the result onto a FAT volume, boots a machine with it
and types the program's name -- because a header that quietly needs a sibling
works perfectly until somebody takes it somewhere else.

A program written for some other system wants a C library, and `sdk/libc` is
one, written here like the rest: the standard headers with the signatures C
gives them, a heap over `sbrk`, `FILE` over a descriptor and a buffer, one
formatter behind `printf` and `snprintf`, `qsort`, and `math.h` worked out as
series. `tools/libccheck.py` builds a program that includes nothing but those
headers, outside the tree, runs it here, and checks what it printed to the
byte.

## testing

The kernel tests itself. `./run.sh -T` boots with selftest on the command line,
runs 865 checks across every subsystem, then writes to QEMU's debug-exit port
so the host gets a real exit status.

    [string]                 9 checks  [waiting]               16 checks
    [the identity map]       3 checks  [trackpad]              25 checks
    [physical memory]        6 checks  [crypto]                23 checks
    [paging]                 6 checks  [sha-256]               15 checks
    [user access]            5 checks  [aes-gcm]               11 checks
    [heap]                  10 checks  [x25519]                 8 checks
    [filesystem]             7 checks  [rsa]                    8 checks
    [paths]                 11 checks  [p-256]                 23 checks
    [directories]           12 checks  [sha-512]                4 checks
    [open files]            33 checks  [p-384]                  6 checks
    [timer]                  6 checks  [certificates]          45 checks
    [interrupts]             2 checks  [randomness]             9 checks
    [disk]                  15 checks  [tls 1.3]               55 checks
    [fat]                   68 checks  [tls 1.2]               18 checks
    [network]                9 checks  [wpa]                   19 checks
    [tcp]                    8 checks  [ccmp]                   8 checks
    [elf]                    9 checks  [wireless]              16 checks
    [userspace]             12 checks  [wait timeouts]          3 checks
    [video]                 14 checks  [processors]             4 checks
    [mouse]                  4 checks  [black box]             24 checks
    [graphics]              15 checks  [acpi and pcie]          5 checks
    [windows]               29 checks  [interrupt routing]     11 checks
    [window server]         40 checks  [clipboard]             14 checks
    [built-in programs]     12 checks  [clock]                 18 checks
    [theme]                 24 checks  [time zones]            18 checks
    [taskbar]               18 checks  [file times]             8 checks
                                       [network time]           7 checks
                                       [screenshots]            6 checks
    [live tree]             26 checks  [codec routes]           6 checks
    [layout]                11 checks  [es1371]                 5 checks
                                       [sound]                  skipped
                                       [kernel stack]           3 checks

    865 passed, 0 failed
    SELFTEST_PASS

The sound section is skipped because `run.sh -T` attaches no sound card (the
gate's q35 run gives it one), the
identity map is checked in four more places when there is more memory to map,
and the desktop keeps a copy of its wallpaper only when the memory allows it,
which two more checks need: given 256 MiB, as the gate gives it, the same run
is 871.

Two of the sections are about what happens when something goes wrong half
way, which a machine that keeps its power cannot show. `[fat]` makes the
disk fail every write after a chosen one and checks a delete cut short
leaves a leak rather than an entry pointing at free space, and hides a
directory from the reclaim to check it then frees nothing. `[tls 1.3]`
holds the order of the server's handshake to account: a finished message
with no signature before it, which is a server that has not shown it holds
the certificate's key, is refused by name, and the alert that tells the
server so is checked byte for byte, as is the answer to a key update.
`[fat]` also mounts a 16 GiB volume that exists only as answers to reads, to
count free space past 4 GiB without a 16 GiB image. `[window server]` closes a window
in the middle of a resize, lets go of the right button, forks a process with
a window and tears down one whose window is still mapped, and maximises a
program's window on a screen switched to 1920 wide.

The cryptographic sections are all known answers from published documents:
the hashes against FIPS 180, AES-GCM against the NIST vectors, X25519
against RFC 7748, the curves against their own test vectors, the TLS key
schedule against the handshake traced end to end in RFC 8448, a key agreed on
P-256 and the transcript of a server that asks to start again against the
second handshake it traces, TLS 1.2's PRF against an answer worked out apart
from this code, and the
certificate checks against a chain google.com actually served. A test that
only agrees with the thing it is testing proves nothing here, because an
implementation that is wrong in a consistent way passes it and then cannot
talk to anybody.

The processor section is four checks on a machine with one CPU and nineteen
on a machine with several, where it hands work to each of them and requires
the count they share to come back exact, and then starts more programs than
there are processors to check that handed work is neither given to a busy
one nor abandoned halfway for a program. `qemu-system-x86_64 -smp 4` with
256 MiB reaches 735, and the gate runs it.

The same checks run again on `-machine q35`, which has PCIe and an AHCI
controller rather than a 1996 chipset and a PIO disk, and reach 721 there.
Two bugs found the day that was added were invisible on the older machine:
the block layer would not split a request past the eight sectors AHCI
accepts, and the ACPI tables were never read on a UEFI machine at all.

The last section is about the run itself. Every kernel stack is painted
when its task is made, so what is still painted at the end says how deep
the whole run went: the deepest path is certificate verification, which
holds a 4096 bit modulus and several numbers of that size underneath it,
and it reaches a little over sixteen kilobytes with the interrupts that
land in the middle of it. It used to have a 16 KiB stack. The margin was
168 bytes, and on the runs where it was not, the bytes written past the end
were the header of the heap block underneath, so the fault surfaced as a
garbage pointer in the allocator, in some other task, some time later.

The tests are written to fail for the right reasons. The disk test writes a
pattern to a spare sector, reads it back, and restores the original. The FAT
test writes a file spanning several clusters, so it exercises chain following
rather than a single sector. The network test performs a real DHCP handshake,
pings the gateway and resolves a live hostname. The ELF test feeds the loader
six malformed images, including one asking to be mapped over the kernel, and
requires each to be refused. The user access test maps a kernel page and a user
page into the same page table and requires the kernel one to stay out of reach,
because that is the distinction a system call has to make about a pointer it is
handed. The userspace test watches the system call counter rather than the task
list, because a program can finish before a count is taken.

`tools/iso_test.sh` is the fourth, and the only one that does not use QEMU's
`-kernel`. It builds the image and boots it all four ways a real machine
might, typing at the shell each time rather than trusting the banner.

`tools/shell_test.sh` is the second half. It boots the OS, types commands at
the shell over the serial line, and checks what comes back, including running a
program that reports what it can see of its own window from ring 3.

`tools/shotcheck.py` is the third. Neither of the others can prove anything
reaches the screen, so this one boots headless, opens the desktop, drives the
real mouse through QEMU's monitor to draw a stroke in paint, takes a real
screenshot and counts pixels. It caught a bug the other two could not: the
surface was being mapped one page before the window's pixels, which drew a
recognisable but wrong toolbar.

## things that went wrong

The interesting part of writing a kernel is that nothing catches you. Every one
of these presented as a machine that stopped, with no message.

**memset called itself.** At -O2 clang recognises the byte-fill loop inside
memset as a memset, and replaces the body with a call to memset. It recursed
until the stack was gone. -fno-builtin does not stop the loop idiom pass; the
fix was volatile pointers in the three byte movers.

**The compiler emitted SSE.** Zig's default x86 target has SSE2 on, so clang
used movd xmm0 for a 64-bit integer move. The CPU had never been told the FPU
exists, so the first one raised an invalid opcode fault, far from anything that
looked related. Fixed with -mcpu=i686 at the time, and with -mno-sse and its
relatives since the move to long mode. tools/check_sse.py was written to fail
the build if an SSE opcode reached an executable section; for a while nothing
ran it, and by the time something did it had rotted into three false alarms.
The gate runs it on the kernel again.

**The TSS descriptor got an address where it wanted a length.** Passing
base + size - 1 instead of size - 1 as the limit made ltr fault, which triple
faulted the machine one instruction into gdt_init.

**One timer tick, then silence.** The PIC will not deliver another interrupt at
the same or lower priority until it is acknowledged. The end-of-interrupt write
was missing, so exactly one IRQ0 arrived and the kernel waited forever for the
second.

**Serial input arrived shredded.** Piping a command into the shell produced
"notes.txshell" instead of "notes.txt shell". Instrumenting both ends settled
it: for a 26 byte burst the kernel reported irqs=3 got=4 read=4 dropped=0. The
receive path had lost nothing, because it was never given the bytes. QEMU's
-serial stdio backend does not apply back pressure to a pipe. The kernel now
takes IRQ4 and buffers into a ring, and the harness types at human speed, which
the guest keeps up with exactly (irqs=104 got=104 read=104 dropped=0).

**The tests waited by sleeping, and lied about it.** The three harnesses that
drive the desktop each did the same thing: press a key, sleep three seconds,
take a screenshot, decide. On an idle machine that is enough. Under the full
gate, which runs four machines at once, it is not, so about one run in ten
failed on a different check each time. Every one of those reads as a broken
window manager, and one of them cost most of a day before it turned out that
tripling every sleep made the failure vanish on the exact commit that appeared
to have caused it. They wait for what they are waiting for now, which is both
reliable and two to four times faster, because a check that passes in 300 ms
no longer costs three seconds.

Three real faults were underneath that. Screenshots were read as soon as the
file existed rather than when QEMU had finished writing it, so the bottom of a
short one read as black and whatever was being counted was not there. QEMU's
serial output went to a pipe nobody drained, which stops the guest dead once
it fills. And the window manager reads the mouse once per pass of its own
loop, so a press and release that both land inside one pass is a click it
never sees; the harness holds the button down for longer now, and checks that
the click did something rather than assuming.

**A directory that ring 3 saw as empty.** `ls /` in the terminal on the
desktop listed nothing, and so did the file manager, while the same call from
the kernel's own shell listed six entries. vfs_list fills a name with strncpy,
strncpy pads to the full width, and the struct the readdir system call filled
had a 32 byte name in it while the width became 64 when long filenames
landed. Every readdir wrote 32 bytes past the end of a struct on the kernel
stack, upward, into the saved registers the call returns through: the listing
worked, and what the program got back was a zero the padding had written. The
field is as wide as what the kernel writes into it now, and a static assert
says so.

**A calculator that could not divide.** 78 / 4 came out as 0.099489, which is
78 / 784. Drawing the pending operation formatted the first number by writing
it into the display, keeping a copy of what was there and putting it back
afterwards; it put the string back and left the flag that says whether the
display is being typed into, so the digit after an operator was appended to
the first number instead of starting the second. Found by a check that makes
the calculator work out a sum and then types the answer in by hand: if the
arithmetic is right the two pictures of the display are identical, and it
reads no text off the screen at all.

**And three of them passed for the wrong reason.** The wallpaper checks were
the worst: one compared the length of a screenshot against zero, which is true
of any picture. The other two compared two pictures of the desktop and called
them different, and they were, because a window was still closing in the first
one and the mouse pointer had moved between them. Deliberately breaking the
config parser so that setting a wallpaper did nothing at all left all three
still reporting PASS. They wait for the windows to be gone and park the
pointer somewhere outside the comparison now, and all three fail on that
break.

## what it does not do

Being explicit about the boundary, because "operating system" covers a very
large range:

- **The network from a page is three requests at a time, and no HTTP/2.** A
  page has `fetch` (promises), `XMLHttpRequest`, `sendBeacon` and, since
  0.92.0, `WebSocket`. A request is made on the browser's next pass rather
  than inside the call, so the code after it runs first; since 0.106.0 it
  is started there and its answer taken on later passes, three at a time
  each on a connection of its own, so the page's timers, its video and the
  reader go on while it comes (a video's file is fetched the same way).
  Since 0.109.0 a new connection for them is made without waiting too: the
  kernel makes it in a task of its own while the page goes on. Since
  0.107.0 the page is shown before its pictures, which are fetched the same
  way and drawn as they come, and since 0.110.0 so are pictures its
  scripts add or give a source later (a picture loaded as it comes into
  view). A
  WebSocket, once open, is asked on every pass whether anything came (a
  socket can be told not to wait, `sock_wait`), and a page has four at
  once, out of the machine's six sockets. There is no permessage-deflate,
  no HTTP/2 and no HTTP/3.

  What a page can do after it has been read: a click reaches
  `addEventListener` and `onclick`, timers go off, `DOMContentLoaded` and
  `load` are delivered, scripts are fetched and run in their turns, modules
  and workers run, and anything that changes the document lays the page
  out again. This entry said none of that existed long after it all did.
- **Three signals.** A program can be interrupted, killed or asked to end.
  It can have the first and the last ignored — which is how a shell
  survives the ctrl-C meant for the program it started — or catch them and
  carry on. SIGKILL can be neither, because something has to be final.
  Any program can signal or kill any other program, and none of them can
  signal or kill the kernel's own tasks: those used to answer to their pid
  like anything else, so the monitor's stop button could end "idle".

  A handler runs on the program's own stack, between two of its own
  instructions, and returns through a few instructions `sdk/zelr.h`
  supplies, because the kernel has no code mapped in ring 3 for one to
  return into. The same signal is held off until its handler returns
  rather than arriving on top of itself. There is no `sigaction`, no mask
  a program can set for itself, and no restarting of an interrupted
  system call.
- **No process groups.** Which program a ctrl-C is meant for is worked out
  from the parent chain instead: the console remembers which task last read
  from it, and the interrupt goes to that task's running children, or to the
  task itself when it has none. That is the right answer in the case that
  matters and a guess in the ones that do not.
- **No job control.** `cmd &` starts something and stops waiting for it, and
  nothing keeps a list; `jobs` says so rather than printing an empty one.
- **Seventy-two system calls.** Enough to print, walk directories, read and
  write files, rename one, say when it must be on the disk and when it was
  written, open a TCP or
  TLS connection and say how long a read of it waits, join a wireless
  network, sleep, exit, fork, exec, wait on a child, make a pipe, wait
  on several descriptors at once, map memory, catch a signal and own a
  window. The numbers are fixed: a program built somewhere else has
  nothing but the number to go on, so a call that goes away leaves a gap
  rather than having its number reused.
- **No `fcntl` and no `ioctl`.** `dup` and `dup2` are what `F_DUPFD`
  would be for, and there are no file status flags to get or set: a
  descriptor here has no non-blocking mode, because `poll` is how a
  program avoids blocking. `ioctl` is a name for everything that did not
  fit anywhere else, and nothing here has asked to be that yet.
- **`rename` across directories, or to a long name, needs a disk this
  system made.** Such a rename writes a second entry and then deletes the
  first, and a power cut between the two leaves two names for one chain of
  clusters, which deleting either would corrupt. FAT has nowhere to record
  that two entries are one rename in progress, so the new entry carries a
  mark in a byte the format leaves alone until the old one is gone, and the
  sweep a disk made here gets when it is mounted finishes any rename it
  finds marked. Another system's disk is never swept, so there such renames
  are refused: copy and delete instead.
- **No environment.** A program is started on words and nothing else. `envp`
  is a terminator, present so that startup code walking past the end of
  `argv` finds what it expects.
- **No shared libraries**, no dynamic linking, no relocation: programs are
  static and linked to run at one address. Which is why every program here
  is a single `.c` file -- what would be a library is a header included into
  it.
- **Eight windows at once**, which is a fixed array and not a limit anybody
  reached. Resizing works, by the corner grip, by maximising and by snapping
  to an edge: the surface is reallocated and the program is told its new
  size. This entry used to say resizing did not exist, long after it did.
- **The system info window is still kernel code**, because it reports on the
  allocator, the scheduler and the clock, and no system call exposes those.
  Every other window on the desktop belongs to a ring 3 process.
- **A machine needs more memory than it used to.** The kernel is linked at
  sixteen megabytes rather than one, and the frame bitmap and the heap both
  follow the image up. It boots and passes its own checks on a machine with
  forty megabytes; the desktop wants more, for the compositor's two
  full-screen buffers, and always did.

  Sixteen rather than one because of what one cost. The kernel grew past
  seven megabytes some releases ago, and UEFI firmware keeps its ACPI
  tables a little way up — the one tested against puts its NVS at eight.
  A kernel linked at one megabyte and nine megabytes long therefore needed
  a range with the firmware's tables in the middle of it, which is not the
  firmware's to give and not the loader's to take, so both UEFI paths
  stopped booting and stayed that way for two releases. The loader reported
  a status number and nothing else, which is why nobody noticed.

  The address now lives in `linker.ld` and everything that needs it either
  reads it from there or is checked against it, because moving it turned up
  seven copies and the seventh was spelled `0x00100000` and did not come up
  in a search for `0x100000`. What that one did was read the kernel's entry
  point out of memory that no longer held it and jump there: an invalid
  opcode at address three, a triple fault, and a machine that reset with
  the loader's last and most confident message still on the screen.
- **Two processors cannot be inside the kernel at once.** They run programs
  in parallel, which is where programs spend their time, but one lock covers
  every system call and every fault. That is the coarsest lock there is and
  the honest one to start with: the alternative is a lock on the heap, the
  task list, the filesystem and every driver. Kernel tasks stay on the boot
  processor for the same reason. This entry used to say the other processors
  did not run tasks at all.
- **TCP holds six connections.** It retransmits with exponential backoff and
  gives up after six tries, but the send window is one segment per
  connection, and there is no congestion control, no window scaling and no
  selective acknowledgement.
- **The browser fetches one thing at a time.** Encrypted connections are no
  longer limited to one on the machine -- any of the six sockets can be one,
  so a program can have several and another program can have its own while
  the browser holds one -- but the browser still asks for a page's pictures
  one after another over its kept connection. Asking for them at once needs
  sockets a program can wait on together, which `poll` does not cover.
- **TLS is 1.3 with one cipher suite, and 1.2 only as far as nobody has
  broken it.** 1.3 is AES-128-GCM with SHA-256 over X25519, which every 1.3
  server must implement, or over P-256 for a server that has no X25519 and
  asks to start again with that (Microsoft's sign-in, Office and Outlook,
  Zillow). 1.2 was left out on purpose until 0.116.0, and about one popular
  site in twenty could not be reached (Imgur, Ars Technica, Genius,
  Microsoft's account sign-in). It is there now as ECDHE over X25519 or P-256
  signed with the certificate's key, AES-128-GCM, and the extended master
  secret when the server has it. Every attack that has broken this protocol
  in practice worked by talking two implementations into an old thing they
  both still supported, and those things are still not here: no 1.0 or 1.1,
  no RSA key transport, no CBC, no SHA-1, no compression, no renegotiation.
  Nor can a server that does 1.3 be talked down to 1.2: 1.3 has it say so in
  its random, and that is checked. There is no session resumption, so every
  connection does the full handshake.
- **Certificates are checked with SHA-256, SHA-384 and SHA-512 over RSA, and
  with ECDSA on P-256 and P-384.** Not SHA-1, which is broken for signatures
  and is not worth accepting to read a page. A root that signs itself with
  it is not a problem: a self-signature proves nothing, and the copy in the
  store is the one believed. The same goes for a served copy of a root the
  store holds, which is set aside unread, so a server still sending one that
  expired does not fail a chain the store's own copy completes. A failure is
  told to the server as an alert saying why, and a server that rotates its
  keys partway through a long download is followed rather than lost.
- **Ping only reaches the local network.** ICMP is implemented in both
  directions and pinging the gateway works. QEMU's user mode networking does
  not forward ICMP to the wider internet without elevated privileges, so
  pinging an outside address times out even though DNS and TCP to that same
  address work.
- **USB stops at keyboards, mice, hubs and storage.** No other class is
  claimed. Only the machine's own ports are watched for a change, so
  something plugged into a hub after boot is not found until the next one.
  The controller is polled on the timer tick rather than wired to an
  interrupt, which costs up to ten milliseconds of latency on a key press.
- **Two volumes at a time.** The disk the machine booted from, and one
  removable. A second stick is a disk with a number and no way to mount it.
- **Names are UTF-8, but the screen is ASCII.** A long name is written as the
  UTF-16 the format wants and read back as the UTF-8 it was given, so
  "café" is café on another system too, and a name that is not valid UTF-8
  is refused. The kernel's faces draw only ASCII, so such a name is stored
  and opened correctly but drawn with boxes.
- **Memory is capped at 64 GiB.** What the machine actually has is what gets
  mapped: the bottom 64 MiB a page at a time, and everything the firmware
  called usable above that in 2 MiB pages. The gaps between are left alone,
  because that is where devices keep their registers and they have to be
  mapped uncached rather than as ordinary memory. The kernel keeps a quarter
  of what it finds for its own heap, to half a gigabyte, and hands out the
  rest a page at a time; the heap starts after the kernel image, with room
  left for the bitmap that describes everything else.

It is a real kernel in that it boots itself on a bare machine, drives its own
hardware, and can fetch a file from a real server and keep it on a real disk.
It is not something you would run anything important on, and it is several
orders of magnitude away from Linux, which is roughly 30 million lines.

## layout

    boot/boot.S        multiboot header and entry point
    kernel/gdt.c       segments and the task state segment
    kernel/idt.c       interrupt descriptor table and dispatch
    kernel/isr.S       the 49 interrupt stubs (generated)
    kernel/pic.c       8259 remapping
    kernel/lapic.c     each processor's own interrupt controller
    kernel/ioapic.c    interrupt routing, and the firmware's overrides
    kernel/pmm.c       physical frame allocator
    kernel/paging.c    four-level paging
    kernel/heap.c      kmalloc
    kernel/sched.c     preemptive round-robin tasks
    kernel/wait.c      blocking on an address instead of spinning
    kernel/blockdev.c  picks a disk driver and hides which one
    kernel/ahci.c      sata through ahci
    kernel/nvme.c      nvme, the disk a modern laptop has
    kernel/ata.c       ata pio disk driver
    kernel/parts.c     gpt and mbr partition tables
    kernel/diskfs.c    reading and writing the filesystem image
    kernel/fs.c        the in-memory filesystem, for a machine with no disk
    kernel/pci.c       pci configuration space, ports and the pcie mapping
    kernel/netdev.c    picks a network driver and hides which one
    kernel/e1000.c     intel e1000 driver
    kernel/pcnet.c     amd pcnet-pci driver, what vmware gives an unknown guest
    kernel/rtl8139.c   rtl8139 driver
    kernel/net.c       ethernet, arp, ip, icmp, udp, dhcp, dns
    kernel/tcp.c       tcp client
    kernel/http.c      http get, over tls when the address says https
    kernel/fb.c        linear framebuffer via the bochs vbe ports
    kernel/fbcon.c     the text console drawn into it
    kernel/font.c      the 8x16 font (generated from the drawings)
    tools/genface.py   the typeface: outlines, weights, and the rasteriser
    kernel/mouse.c     ps/2 mouse and the drawn pointer
    kernel/fat.c       fat16 and fat32
    kernel/elf.c       elf64 loader
    kernel/syscall.c   the system call table
    kernel/user.c      building and launching ring 3 processes
    kernel/wm.c        the window manager and the launcher
    kernel/winsrv.c    handing window surfaces across to ring 3
    kernel/theme.c     every setting the desktop has, its range and its
                       default, and the file they live in
    kernel/synaptics.c a trackpad, and turning a position into a pointer
    kernel/crypto.c    sha-1, hmac, pbkdf2 and aes, written out
    kernel/sha256.c    sha-256, hkdf, the labelled form tls 1.3 uses, tls 1.2's prf
    kernel/sha512.c    sha-384 and sha-512
    kernel/gcm.c       aes-gcm, which is what tls 1.3 encrypts with
    kernel/x25519.c    the key exchange, rfc 7748
    kernel/ec.c        ecdsa on p-256 and p-384, and agreeing a key on them
    kernel/rsa.c       rsa signature checking, pkcs#1 and pss
    kernel/x509.c      certificates, and what makes a chain of them mean something
    kernel/roots.c     the authorities this machine believes (generated)
    kernel/tls.c       tls 1.3 and 1.2, client side
    kernel/rng.c       unpredictable bytes, and refusing to invent them
    kernel/wpa.c       what a wireless password turns into
    kernel/ccmp.c      what a protected wireless network's frames are encrypted with
    kernel/wlan.c      a wireless station: scanning, joining, the handshake, frames
    kernel/wlansim.c   a simulated access point, for the self test to join
    kernel/wifi.c      what wireless hardware is here, and whether it is usable
    kernel/usbnet.c    ethernet over usb, for a phone or an adapter
    userland/monitor.c what the machine is doing, while it does it
    userland/music.c   wav, m4a and aac files, resampled to whatever the card wants
    userland/calc.c    arithmetic in millionths, because there is no fpu
    userland/cards.h   a deck, a shuffle, and a card drawn rather than stored
    userland/poker.h   what five cards out of seven are worth
    userland/blackjack.c  six decks, a dealer that stands on seventeen
    userland/poker.c   no limit hold'em, side pots and all
    userland/roulette.c    single-zero roulette and play chips
    userland/solitaire.c   draw-one Klondike
    tools/tablecheck.py    game rules and desktop interactions
    tools/smpcheck.py  programs on more than one processor
    tools/tearcheck.py that what is composited is a frame that was finished
    tools/progcheck.py a program on the disk, run by typing its name
    sdk/               what a program written anywhere else needs: the
                       header, the link script, and how to build one
    tools/sdkcheck.py  builds sdk/hello.c outside the tree and runs it here
    sdk/libc/          a C library, for a program written for somewhere else
    tools/libccheck.py builds one of those outside the tree and runs it here
    tools/mkroots.py   builds kernel/roots.c from a published list of authorities
    docs/atlas/        every part of the tree, written down, and what is wrong
                       with it
    kernel/builtin.S   the user programs, packed into the kernel image
    kernel/apps.c      the system info window
    kernel/vfs.c       one namespace over the live tree, the disk and memory
    kernel/sysfs.c     /sys and /bin: files that are generated when read
    kernel/layout.c    the directory layout, and what ships in it
    kernel/acpi.c      the firmware tables: processors, and where pcie is
    kernel/blackbox.c  what the machine was doing when it stopped
    kernel/smp.c       starting them and handing them work
    bootloader/        the BIOS bootloader, and where a second cpu starts
    uefi/              the UEFI bootloader, and the firmware interface
                       it is written against
    kernel/gfx.c       drawing into off-screen surfaces
    kernel/vga.c       text console
    kernel/serial.c    16550 uart, interrupt driven
    kernel/keyboard.c  ps/2 keyboard
    kernel/xhci.c      the usb host controller every laptop has
    kernel/usb.c       enumeration, and the hid boot protocol
    kernel/usbdisk.c   usb sticks, which are scsi through bulk endpoints
    kernel/hda.c       the sound controller, and walking its codec
    kernel/ens.c       the one a virtual machine gives you instead
    kernel/sound.c     what is in the buffer when the hardware reads it
    kernel/power.c     turning the machine off, which means reading aml
    kernel/timer.c     programmable interval timer
    kernel/shell.c     the shell
    kernel/welcome.c   the first-run text and the guided tour
    kernel/selftest.c  the boot-time test suite
    kernel/divide.c    64-bit division helpers libgcc would normally provide
    userland/          programs, built separately from the kernel: the
                       terminal, the desktop's programs, the browser and its
                       engine, two card games, and the programs tests run
    tools/             build checks, the font and typeface generators, a FAT
                       reader and a FAT writer, the image builder, the
                       harnesses the gate runs, and harness.py, which is how
                       they drive a running machine and wait for it
    launcher/          the Windows launcher (C#/WPF)

## author and license

**zelr was written by blavese. Copyright © 2026 blavese.**
Licensed GPL-3.0-or-later — see [LICENSE](LICENSE) and [NOTICE](NOTICE).

Free to read, run, change and share. The condition is that anything built from
it stays that way: distribute a modified version and it carries the same
license, with the source, and with this copyright line still on it. Selling it
is allowed, and always has been under this license. Closing it is not, and
neither is taking the author's name off it.

Every part of this is original. No borrowed libc, no borrowed bootloader, no driver
lifted from another kernel, no cryptography library, no font file. Where a
published specification was implemented it is named in the source at the point
of implementation — RFC 7748, RFC 8448, FIPS 180, the NIST vectors — because
those were documents that were read, not code that was copied. The single
exception is named in [NOTICE](NOTICE) rather than left for somebody to find.

The machine says so itself: the author and the license are compiled into the
kernel image, printed at boot and by `uname`. A copy with that removed is a
copy somebody had to modify to make.

Versions up to and including 0.16.1 went out under MIT and stay under MIT.
Nothing here is retroactive.
