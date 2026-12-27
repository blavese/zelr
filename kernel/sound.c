/* What is in the buffer when the hardware reads it.
 *
 * The controller is never stopped. It reads one buffer round and round for as
 * long as the machine is up, so there is no starting a sound and no stopping
 * one: there is only what happens to be in the buffer at the moment the
 * hardware gets to it. Silence is zeroes. A note is a sine written in ahead of
 * where it has got to.
 *
 * That arrangement has one hazard, which is the whole of the bookkeeping
 * below. A sound written once and left there plays again every time the loop
 * comes round, forever. So everything that has just been played is zeroed
 * behind the playing position, which happens on the timer tick, and a buffer
 * nobody is writing to goes quiet on its own within one pass.
 */
#include "sound.h"
#include "usb.h"
#include "hda.h"
#include "ens.h"
#include "ac97.h"
#include "heap.h"
#include "string.h"
#include "printf.h"
#include "timer.h"
#include "sched.h"
#include "io.h"
#include "smp.h"

/* About a second and a third at 48 kHz in stereo. A program that plays a
   stream has to fetch the next piece of it, and while it waits on the
   network nothing writes: a third of a second ran dry under a fetch. A
   program that wants its sound heard soon writes a little at a time, so the
   size is room, not delay. 65536 frames is as many as the Ensoniq's size
   register can count. */
#define RING_FRAMES  65536

/* Never fill it completely. A writer allowed to catch its own tail would
   overwrite the sample the hardware is reading at that instant. */
#define GUARD_FRAMES 256

/* All drivers expose a circular stereo PCM buffer and a byte cursor. */
typedef enum { SND_NONE, SND_HDA, SND_ENS, SND_AC97, SND_USB } snd_dev_t;
static snd_dev_t device;

static u32 snd_rate(void) {
    if (device == SND_USB) return 48000;
    return device == SND_HDA ? hda_rate() : device == SND_ENS ? ens_rate() : device == SND_AC97 ? 48000 : 0;
}
static u32 snd_channels(void) {
    if (device == SND_USB) return 2;
    return device == SND_HDA ? hda_channels()
         : device == SND_ENS ? ens_channels() : device == SND_AC97 ? 2 : 0;
}
static u32 snd_frame_bytes(void) {
    if (device == SND_USB) return 4;
    return device == SND_HDA ? hda_frame_bytes()
         : device == SND_ENS ? ens_frame_bytes() : device == SND_AC97 ? 4 : 0;
}
static u32 snd_position(void) {
    if (device == SND_USB) return usb_pcm_position();
    return device == SND_HDA ? hda_position()
         : device == SND_ENS ? ens_position() : device == SND_AC97 ? ac97_position() : 0;
}
static const char *snd_name(void) {
    if (device == SND_USB) return "USB PCM 48 kHz stereo";
    return device == SND_HDA ? hda_describe()
         : device == SND_ENS ? ens_describe() : device == SND_AC97 ? "ac97 Intel ICH" : "none";
}
static bool snd_start(void *buf, u32 bytes, u32 rate) {
    if (device == SND_USB) return usb_pcm_start(buf, bytes);
    return device == SND_HDA ? hda_start(buf, bytes, rate)
         : device == SND_ENS ? ens_start(buf, bytes, rate)
         : device == SND_AC97 && ac97_start(buf, bytes);
}

/* A wireless output must never mirror private playback to the local
   speakers. Drain and silence both paths when the user changes routes. */
#define BT_FRAMES 16384
static i16 wireless[BT_FRAMES*2];
static u32 produced, consumed;
static spinlock_t audio_lock;
static u32 route_generation;
static volatile u32 remote; /* negotiated sample rate, zero for local sound */
static bool  ready;
static i16  *ring;
static u32   ring_bytes;
static u32   frame_bytes;

/* Both counted in bytes and never wrapped, so the distance between them is
   just a subtraction. The hardware's own pointer does wrap, and turning that
   into this is what advance does. */
static u64 played;
static u64 written;
static u64 zeroed;
static u32 last_pos;

/* Everything written goes through this. Seventy rather than a hundred
   because a machine that comes up at full volume is a machine somebody
   turns down once and resents twice. */
static u32 volume = 70, balance = 50;
static bool mono_output, swap_output;

void sound_set_output(u32 percent, bool mono, bool swap) {
    balance = percent > 100 ? 100 : percent;
    mono_output = mono;
    swap_output = swap;
}

u32 sound_volume(void) { return volume; }
u64 sound_played(void) { return played; }


void sound_set_volume(u32 percent) {
    if (percent > 100) percent = 100;
    bool on=spin_lock_irqsave(&audio_lock);
    volume = percent;
    /* Silence already queued samples without discarding the playback
       time that a browser uses to synchronise its video. */
    if (!percent && remote) memset(wireless,0,sizeof wireless);
    spin_unlock_irqrestore(&audio_lock,on);
    if (!percent && ready) memset(ring, 0, ring_bytes);
}

static void copy_at(i16 *dst, const i16 *src, u32 frames) {
    u32 level = volume;
    if (!level) { memset(dst, 0, (u64)frames * 4); return; }
    if (!mono_output && !swap_output && balance == 50) {
        if (level == 100) { memcpy(dst, src, (u64)frames * 4); return; }
        for (u32 i = 0; i < frames*2; i++)
            dst[i] = (i16)(((i32)src[i] * (i32)level) / 100);
        return;
    }
    sound_mix mix = sound_levels(level, balance, mono_output, swap_output);
    for (u32 i = 0; i < frames; i++)
        sound_pair(dst + 2*i, src + 2*i, mix);
}

void sound_bt_route(u32 rate) {
    if (rate && rate!=48000 && rate!=44100) return;
    bool on=spin_lock_irqsave(&audio_lock);
    if (remote==rate) { spin_unlock_irqrestore(&audio_lock,on); return; }
    if (ready) memset(ring,0,ring_bytes);
    if (!rate) volume=0; /* user unmutes local speakers */
    route_generation++;
    produced=consumed=0;
    memset(wireless,0,sizeof wireless);
    remote=rate;
    spin_unlock_irqrestore(&audio_lock,on);
}

void sound_bt_pull(i16 *frames) {
    bool on=spin_lock_irqsave(&audio_lock);
    for (int i=0;i<64;i++) {
        u32 at=(consumed%BT_FRAMES)*2;
        bool data=remote && produced!=consumed;
        frames[i*2]=data ? wireless[at] : 0;
        frames[i*2+1]=data ? wireless[at+1] : 0;
        if (data) consumed++;
    }
    spin_unlock_irqrestore(&audio_lock,on);
}

static u32 bt_queued(void) {
    bool on=spin_lock_irqsave(&audio_lock);
    u32 n=produced-consumed;
    spin_unlock_irqrestore(&audio_lock,on);
    return n;
}

bool sound_present(void)  { return remote || ready; }
u32  sound_rate(void)     { return remote ? remote : snd_rate(); }
u32  sound_channels(void) { return remote ? 2 : snd_channels(); }

const char *sound_describe(void) {
    if (remote) return "Bluetooth SBC stereo";
    return ready ? snd_name() : "none";
}

/* A sine, without a floating point unit or a table.
 *
 * A parabola through zero, a peak and zero again is within a few percent of a
 * sine over half a period, and the ear cannot tell the difference at a single
 * frequency. The phase is sixteen bits of a full turn, so the top bit is
 * which half of the wave this is and the rest is how far through it. */
static i16 isin(u16 phase) {
    u32 half = phase & 0x7FFF;
    i32 y = (i32)((half * (32768u - half)) >> 13);
    if (y > 32767) y = 32767;
    return (i16)((phase & 0x8000) ? -y : y);
}

/* Whether the hardware will say where it has got to at all.
 *
 * VMware's Ensoniq plays the buffer perfectly well and never updates the
 * field that says how far through it is. It raises the interrupt that means
 * a buffer went out and leaves the current count at zero for as long as the
 * machine is on, which from here is indistinguishable from a controller that
 * was set up and never started.
 *
 * It is not indistinguishable in its consequences, and they are bad in both
 * directions. Nothing is ever counted as played, so the buffer is never
 * silenced behind the hardware and whatever was last written to it repeats
 * forever; and nothing ever frees room, so a writer waiting for some waits
 * for good and every note longer than the buffer is cut off.
 *
 * So when the register has not moved after a quarter of a second of the
 * machine being up, the clock is used instead: the rate is known, the tick
 * is known, and the product is where the hardware must be. It drifts, it
 * cannot be resynchronised against anything, and it is a great deal better
 * than a buffer that never empties. sound_clocked says which it is, and the
 * boot log prints it, because a machine keeping time for its own sound card
 * is worth knowing about. */
static bool pos_moves;        /* the register has been seen to change */
static bool clocked;          /* and when it never does, this takes over */
static u64  clock_from_tick;
static u64  clock_from_played;
static u64  started_at;

bool sound_clocked(void) { return clocked; }

/* Where the hardware has got to, as a number that only goes up.
 *
 * Read and updated with nothing else running, which is the whole of it.
 *
 * This is called from two places -- the timer, which silences what has been
 * played, and whoever is writing audio -- and it reads the hardware's
 * position, compares it against the last one, and stores the new one. Let the
 * timer land between the read and the store and the writer comes back with a
 * position from before the interrupt and a mark from after it, which is a
 * position that has gone backwards, which this reads as the buffer having
 * wrapped all the way round: the play mark jumps forward by a whole ring.
 *
 * What that does is free the entire buffer, so a writer that should have
 * waited for room does not. A note longer than the third of a second the ring
 * holds was written into it three or four times over at memory speed, each
 * pass landing on top of the one before, and what came out was the last third
 * of the note and nothing else. sound_tone said it blocks for as long as the
 * note lasts; it was returning in three percent of that. */
static void advance(void) {
    if (!ready) return;

    bool were_on = interrupts_enabled();
    if (were_on) cli();

    u32 pos = snd_position();
    if (pos >= ring_bytes) pos %= ring_bytes;
    /* A position halfway through a stereo frame must never become
       the first byte of a new write, even after an underrun. */
    pos -= pos % frame_bytes;
    /* Only worth asking while the answer can still change anything: once the
       clock has taken over, last_pos is derived from it and no longer has
       anything to say about the register. */
    if (!clocked && pos != last_pos) pos_moves = true;

    if (!pos_moves && !clocked &&
        timer_ticks() - started_at > (u64)timer_hz() / 4) {
        clocked = true;
        clock_from_tick = timer_ticks();
        clock_from_played = played;
    }

    if (clocked) {
        /* Ticks since the fallback took over, turned into bytes at the rate
           the stream is running. Never allowed to go backwards. */
        u64 since = timer_ticks() - clock_from_tick;
        u64 want = clock_from_played +
                   (since * (u64)snd_rate() / (u64)timer_hz()) * frame_bytes;
        if (want > played) played = want;
        last_pos = (u32)(played % ring_bytes);
    } else {
        played += (pos >= last_pos) ? (pos - last_pos)
                                    : (ring_bytes - last_pos + pos);
        last_pos = pos;
    }

    /* Nothing was queued, so what is in front of the hardware is whatever was
       played last time round. Keep the written mark up with the playing one
       and the zeroing below turns it into silence. */
    if (written < played) written = played;

    if (were_on) sti();
}

void sound_poll(void) {
    if (!ready) return;
    advance();

    /* Everything that is not queued audio has to be silence, all the way
       round the buffer, and not merely the part just played.
     *
       Zeroing only behind the playing position looks right and is not: when
       a sound ends, the rest of the buffer in front of it still holds the
       sound, and the hardware walks straight into it and plays it again
       before anything gets round to clearing it. What that sounds like is
       every noise ending with a stutter of itself, and what it measured as
       was two notes running into one.
     *
       So the region cleared is from the end of what is queued, forward, all
       the way to where the hardware will be in one pass. Almost every tick
       that is the couple of kilobytes played since the last one. It is the
       whole buffer exactly once, just after a sound ends. */
    u64 front = written > played ? written : played;
    u64 limit = played + ring_bytes;
    if (zeroed < front) zeroed = front;

    u32 budget = ring_bytes;
    while (zeroed < limit && budget) {
        u32 at = (u32)(zeroed % ring_bytes);
        u32 run = ring_bytes - at;
        u64 left = limit - zeroed;
        if (run > left) run = (u32)left;
        if (run > budget) run = budget;

        memset((u8 *)ring + at, 0, run);
        zeroed += run;
        budget -= run;
    }
}

/* How many frames a write could take now without waiting: what is neither
   queued nor too close to what is being read. A program that must not stop
   (the browser's player, between fetches) writes no more than this. */
u32 sound_room(void) {
    if (remote) return BT_FRAMES-bt_queued();
    if (!ready) return 0;
    advance();
    i64 room = (i64)ring_bytes - (i64)(written - played) - (i64)GUARD_FRAMES * frame_bytes;
    return room > 0 ? (u32)(room / frame_bytes) : 0;
}

/* How many frames are written and not played yet: what a program that
   wants to be heard to stop (music's Stop) keeps short, now the ring holds
   more than a second. */
u32 sound_queued(void) {
    if (remote) return bt_queued();
    if (!ready) return 0;
    advance();
    return (u32)((written - played) / frame_bytes);
}

/* Only sample when requested. Take a consistent cursor snapshot and
   let playback continue during the scan. A concurrent clear may lower a
   displayed peak, but no audio is consumed or delayed by the meter. */
void sound_peaks(u32 *left, u32 *right) {
    *left = *right = 0;
    if (remote) {
        bool on=spin_lock_irqsave(&audio_lock);
        unsigned n=produced-consumed;
        if (n>512) n=512;
        u32 peak[2]={0};
        for (unsigned i=0;i<n;i++) for (unsigned j=0;j<2;j++) {
            int sample=wireless[2*((consumed+i)%BT_FRAMES)+j];
            unsigned magnitude=sample<0 ? -sample:sample;
            if (magnitude>peak[j]) peak[j]=magnitude;
        }
        spin_unlock_irqrestore(&audio_lock,on);
        *left=peak[0]; *right=peak[1];
        return;
    }
    if (!ready || !volume) return;
    bool were_on = interrupts_enabled();
    if (were_on) cli();
    u32 cursor = (u32)(played % ring_bytes) / frame_bytes;
    u32 count = (u32)((written - played) / frame_bytes);
    if (were_on) sti();
    u32 limit = snd_rate() / 10;
    if (count > limit) count = limit;
    u32 l = 0, r = 0;
    while (count--) {
        i32 a = ring[2*cursor], b = ring[2*cursor+1];
        if (a < 0) a = -a;
        if (b < 0) b = -b;
        if ((u32)a > l) l = a;
        if ((u32)b > r) r = b;
        if (++cursor == RING_FRAMES) cursor = 0;
    }
    *left = l;
    *right = r;
}

u32 sound_write(const i16 *frames, u32 count) {
    if (!frames || !count || count>0x3fffffffu) return 0;
    if (remote) {
        /* Copy user data before taking the lock. A writer sleeping for
           space must never resume on a replacement headset. */
        bool on=spin_lock_irqsave(&audio_lock);
        u32 session=route_generation;
        spin_unlock_irqrestore(&audio_lock,on);
        u32 n=0,waits=0;
        i16 block[256];
        while (n<count) {
            u32 chunk=count-n;
            if (chunk>128) chunk=128;
            memcpy(block,frames+2*n,chunk*4);
            on=spin_lock_irqsave(&audio_lock);
            if (!remote || session!=route_generation) {
                spin_unlock_irqrestore(&audio_lock,on);
                break;
            }
            u32 room=BT_FRAMES-(produced-consumed),at=produced%BT_FRAMES;
            if (chunk>room) chunk=room;
            if (chunk>BT_FRAMES-at) chunk=BT_FRAMES-at;
            if (chunk) {
                copy_at(wireless+2*at,block,chunk);
                produced+=chunk;
                n+=chunk;
                waits=0;
            }
            spin_unlock_irqrestore(&audio_lock,on);
            if (!chunk) {
                if (++waits>50) break;
                sleep_ms(10);
            }
        }
        return n;
    }
    if (!ready) return 0;

    const u8 *src = (const u8 *)frames;
    u32 want = count * frame_bytes;
    u32 done = 0;

    /* Room only appears when the hardware consumes what is already there, so
       a stream that is not running never makes any and a caller waiting for
       it waits for good. That is not a theoretical worry: it is what a stream
       descriptor set up but never started looks like, and it hung the shell.
       Half a second without the play position moving is taken as stopped,
       and half a second is fifty of these now that the sleep below sleeps. */
    u64 seen = played;
    u32 stalled = 0;

    while (done < want) {
        advance();

        /* How much of the buffer is not either queued already or too close to
           what is being read right now. */
        bool were_on = interrupts_enabled();
        if (were_on) cli();
        u64 queued = written - played;
        u64 room = (u64)ring_bytes - queued - (u64)GUARD_FRAMES * frame_bytes;
        if ((i64)room <= 0) {
            if (were_on) sti();
            if (played != seen) {
                seen = played;
                stalled = 0;
            } else if (++stalled > 50) {
                break;
            }
            /* The only way to make room is to wait for it to be played. */
            sleep_ms(2);
            continue;
        }

        u32 chunk = (u32)room;
        if (chunk > want - done) chunk = want - done;

        u32 at = (u32)(written % ring_bytes);
        u32 run = ring_bytes - at;
        if (run > chunk) run = chunk;

        /* Claimed before it is filled. The silencing above runs from the
           timer, so it can land in the middle of this copy, and if it were
           to see the old mark it would zero the bytes being written. */
        written += run;
        if (were_on) sti();
        copy_at((i16 *)((u8 *)ring + at), (const i16 *)(src + done), run / frame_bytes);
        done += run;

        if (zeroed < written) zeroed = written;
    }
    return done / frame_bytes;
}

void sound_tone(u32 hz, u32 ms) {
    if (!sound_present() || !hz || !ms) return;

    u32 chans = sound_channels();
    u32 rate = sound_rate();
    u32 total = (rate * ms) / 1000;
    if (!total) return;

    /* A block at a time, because the buffer is smaller than most notes and
       sound_write would otherwise be waiting inside a single call for the
       whole length of it. */
    i16 block[512 * 2];
    u32 per_block = (sizeof block / sizeof block[0]) / chans;

    u32 phase = 0;
    u32 step = (u32)(((u64)hz << 16) / rate);

    /* A note that begins and ends at full height steps the cone, and a step
       is a click. Five milliseconds at each end takes it out. That is far too
       short to hear as a fade and it is the difference between a note and a
       note with a tick on both sides of it, which is very audible on short
       ones -- and the shortest note here is the one the volume slider plays,
       where the tick would be most of what there was. */
    u32 ramp = rate / 200;
    if (ramp > total / 2) ramp = total / 2;

    u32 done = 0;
    u32 left = total;

    while (left) {
        u32 n = left < per_block ? left : per_block;
        for (u32 i = 0; i < n; i++) {
            i32 s = isin((u16)(phase >> 0));
            phase = (phase + step) & 0xFFFF;

            u32 at = done + i;
            if (ramp) {
                if (at < ramp)                 s = s * (i32)at / (i32)ramp;
                else if (at >= total - ramp)   s = s * (i32)(total - at) / (i32)ramp;
            }
            for (u32 c = 0; c < chans; c++) block[i * chans + c] = (i16)s;
        }
        sound_write(block, n);
        done += n;
        left -= n;
    }

    /* The ring holds more than a second, so most notes go in whole and the
       call would come back as the note starts. The shell's beep lasted about
       its note when the ring was a third of a second, and a second beep
       typed after it is a second note, not more of the first: wait until no
       more than that third is left. Never longer than the note itself, so a
       click from the desktop over a stream that keeps the ring full costs at
       most its own length. */
    for (u32 waited = 0; sound_queued() > rate / 3 && waited < ms; waited += 10) sleep_ms(10);
}

void sound_silence(void) {
    bool on=spin_lock_irqsave(&audio_lock);
    if (remote) { route_generation++; consumed=produced; memset(wireless,0,sizeof wireless); }
    spin_unlock_irqrestore(&audio_lock,on);
    if (!ready) return;
    memset(ring, 0, ring_bytes);
    advance();
    written = played;
    zeroed = played;
}

const void *sound_ring_address(void) { return ring; }

bool sound_init(void) {
    ready = false;
    device = SND_NONE;

    ring_bytes = RING_FRAMES * 4;

    /* On a 128-byte boundary: HD Audio's buffer descriptors must start on
       one, and the heap gives eight. QEMU reads from anywhere; a controller
       that drops the low bits plays from somewhere before the ring. */
    u8 *raw = (u8 *)kmalloc(ring_bytes + 128);
    if (!raw) { device = SND_NONE; return false; }
    ring = (i16 *)(((u64)raw + 127) & ~(u64)127);
    memset(ring, 0, ring_bytes);

    /* Forty eight thousand is asked for and whatever is agreed to is what is
       used: the Ensoniq's older half makes its rate by dividing a crystal
       and cannot produce this one at all. sound_rate reports what happened
       rather than what was wanted, and everything that makes a sound reads
       it. */
    for (snd_dev_t try = SND_HDA; try <= SND_USB; try++) {
        if (!(try == SND_HDA ? hda_init() : try == SND_ENS ? ens_init() : try == SND_USB ? usb_pcm_available() : ac97_init())) continue;
        device = try;
        frame_bytes = snd_frame_bytes();
        if (frame_bytes == 4 && snd_start(ring, ring_bytes, 48000)) break;
        device = SND_NONE;
    }
    if (device == SND_NONE) { kfree(raw); ring = 0; return false; }

    played = written = zeroed = 0;
    last_pos = snd_position() % ring_bytes;
    last_pos -= last_pos % frame_bytes;
    pos_moves = false;
    clocked = false;
    started_at = timer_ticks();
    ready = true;
    return true;
}


void sound_usb_detached(void) {
    if (device == SND_USB) {
        ready = false;
        device = SND_NONE;
    }
}
