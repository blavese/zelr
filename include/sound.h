#pragma once
#include "types.h"

/* Sound, above the controller.
 *
 * kernel/hda.c gets a buffer playing on a loop and never stops it. Everything
 * here is about what is in that buffer at the moment the hardware reads it:
 * writing samples in ahead of where it has got to, and putting silence back
 * behind it so that nothing plays twice.
 *
 * Samples are signed sixteen bit, interleaved, at whatever rate the hardware
 * agreed to, which sound_rate reports rather than anybody assuming. */

bool sound_init(void);
bool sound_present(void);
const char *sound_describe(void);

/* How loud, as a percentage, applied to everything on its way into the
   buffer. Zero is silence and is how mute is spelt. */
u32  sound_volume(void);
void sound_set_volume(u32 percent);
void sound_set_output(u32 balance, bool mono, bool swap);

/* The same stereo routing for every controller. Apply balance to the
   physical outputs after choosing which source goes to each speaker. */
typedef struct { i32 left, right; bool mono, swap; } sound_mix;

static inline sound_mix sound_levels(u32 level, u32 balance, bool mono, bool swap) {
    if (level > 100) level = 100;
    if (balance > 100) balance = 100;
    return (sound_mix){level * (balance > 50 ? 200 - 2*balance : 100),
                       level * (balance < 50 ? 2*balance : 100), mono, swap};
}

static inline void sound_pair(i16 *dst, const i16 *src, sound_mix mix) {
    i32 l = src[mix.swap ? 1 : 0], r = src[mix.swap ? 0 : 1];
    if (mix.mono) l = r = (l+r)/2;
    dst[0] = (i16)(l * mix.left / 10000);
    dst[1] = (i16)(r * mix.right / 10000);
}

u32 sound_rate(void);
u32 sound_channels(void);
/* Peak magnitude per output, 0 to 32768, over the next 100 ms. */
void sound_peaks(u32 *left, u32 *right);

/* Writes frames, waiting when the buffer is full, and returns how many went
   in. A frame is one sample for every channel. */
u32 sound_write(const i16 *frames, u32 count);
u32 sound_room(void);                 /* frames a write would take without waiting */
u32 sound_queued(void);               /* frames written and not yet played */

/* A note. Blocks for about as long as the note lasts, because it is writing
   into a buffer that only drains in real time. */
void sound_tone(u32 hz, u32 ms);

/* Stops whatever is queued, now, rather than letting it finish. */
void sound_silence(void);

/* Bytes the hardware has read since the machine started, which only goes up.
 *
 * This is the one number about a sound controller that cannot be produced by
 * a driver that is not working. Every other thing it can be asked -- the
 * device is there, the codec answered, the stream is set up, the run bit is
 * set -- is reported by the driver about itself. This one is the hardware
 * saying where it has got to, and if it does not move then nothing is being
 * played whatever else is true. */
u64 sound_played(void);

/* Whether that number comes from the hardware or from the clock. Some
   controllers play the buffer and never say how far through it they are, and
   the difference is worth reporting rather than hiding. */
bool sound_clocked(void);

/* Puts silence behind the playing position, so a sound that has finished is
   not still in the buffer when the loop comes round again. Called from the
   timer, like the other things that have to keep happening. */
void sound_poll(void);

/* For the self test: where the ring the controller reads begins. */
const void *sound_ring_address(void);

void sound_usb_detached(void);

void sound_bt_route(bool enabled);
void sound_bt_pull(i16 *frames);
