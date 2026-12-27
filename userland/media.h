/* What a page's <video> or <audio> plays, below the script: samples a page
 * appended (Media Source Extensions, fragmented MP4) or a file it named,
 * decoded (h264.h, aac.h) and given out on a clock.
 *
 * A media_t is one element's pipeline. Its sources are the SourceBuffers a
 * script added: each keeps the bytes appended and not yet whole boxes, its
 * initialisation segment (mp4.h), and the samples it has read, in a list
 * by decoding time with their presentation times in seconds. What has been
 * read gives the buffered ranges a script asks for. Playing takes samples
 * in order from the playing position: sound is decoded at once into a queue
 * and handed to the card as it has room; pictures are decoded as they are
 * needed and each is shown when the sound reaches it (or, with no sound, a
 * clock of ticks). Seeking drops what is queued and starts again from the
 * last picture that needs no other before the new position.
 *
 * Memory: samples are copies, freed as they are played or removed; a source
 * keeps at most MEDIA_KEEP seconds behind the playing position.
 *
 * A source may hold pictures and sound together (a SourceBuffer of muxed
 * MP4, or a file): every sample says which it is, and each step takes only
 * its own. A file named as the src (not fragmented) is read by its index
 * (mp4_index): the pipeline says which bytes of it it wants next
 * (media_file_want), the page's side fetches them by a range, and hands them
 * back (media_file_feed), which takes every sample whole inside them.
 */
#pragma once
#include "mp4.h"

#define MEDIA_SOURCES 4
#define MEDIA_KEEP 30.0                  /* seconds kept behind the playing position */
#define MEDIA_PLAYED 64
#define MEDIA_QUEUE (48000 * 4)          /* four seconds of sound at 48 kHz, stereo */

/* A single window-sized player can keep recently displayed pictures in
   planar 4:2:0. The decoder stays at the live edge of this ring during
   replay. No reference pictures or decoder-owned pointers are retained. */
#define REPLAY_FRAMES 768
typedef struct {
    int first, count, capacity, bytes, next;
    h264_picture picture[REPLAY_FRAMES];
    u8 data[];
} media_replay;

typedef struct media_sample {
    struct media_sample *next;
    double dts, pts, dur;
    int key, len;
    unsigned short params_n;             /* Annex B decoder config after the video sync sample */
    u8 nal_len;
    int kind;                            /* MP4_VIDEO or MP4_AUDIO */
    u8 data[];
} media_sample;

typedef struct {
    int used, kind;                      /* MP4_VIDEO, MP4_AUDIO or both (a file with both) */
    u8 *pend;                            /* bytes appended and not yet whole boxes */
    long long pend_n, pend_cap;
    mp4_init init;
    int have_init;
    double offset;                       /* timestampOffset */
    int sequence, group_pending;         /* sequence mode starts a group at the next frame */
    double group_end, group_start;
    double last_decode[2], last_span[2];  /* separate audio and video discontinuity clocks */
    double window_start, window_end;      /* zero end for ordinary files */
    int await_key;                       /* resume video on a sync sample after clipping */
    media_sample *head, *tail;           /* by decoding time */
    int count;
    /* Hints point into this list only. Keep the last packet consumed so
       ordinary appends also become visible after reaching the old tail. */
    media_sample *audio_hint, *video_hint;
    double ranges[64];                   /* common 32-range TimeRanges query */
    int nranges, ranges_valid;
    double tail_interval;                /* preceding same-track decode cadence */
    char why[80];
} media_source;

typedef struct {
    media_source src[MEDIA_SOURCES];
    int nsrc;
    double duration;                     /* NaN until known */
    double position;                     /* the playing position, seconds */
    int playing, ended, seeking;
    int eos, flushed;                    /* the page said the stream has ended; the decoder emptied */
    double volume, speed;
    double played_from, played[2 * MEDIA_PLAYED];
    int played_count;
    int muted;
    int no_sound;                        /* another element has the card: played on the clock */
    /* Video. */
    h264_dec *vdec;
    int vw, vh;                          /* the size of the last frame */
    u8 *frame;                           /* the last frame shown, three bytes a pixel, vw x vh */
    double frame_time;                   /* presentation timestamp of the converted picture */
    int frame_new;                       /* a new frame since it was last drawn */
    double vnext;                        /* the decoding time of the next video sample to feed */
    u8 video_config[1024];
    int video_config_n;
    int need_key;                        /* at the start and after a seek: from a picture that needs no other */
    double show_from;                    /* pictures before this are decoded, not shown (a seek's) */
    int frames_shown, frames_dropped, seek_picture, seek_passes;
    int replay_budget;
    media_replay *replay;
    /* Sound. */
    aac_dec *adec;
    int a_open, a_rate, a_chans, long_audio;
    int pcm_bytes;                       /* bytes per PCM sample in a WAVE file, zero for AAC */
    short *queue;
    int qhead, qlen;
    double a_next;                       /* the decoding time of the next audio sample to decode */
    double a_end;                        /* the time at the end of the queue */
    u32 step, frac;
    double clock_at;                     /* with no sound: when (media_seconds) position was last moved */
    double clock_pos;
    /* A file named as the src: its samples by track, the next of each not
       yet taken, how long it is, and what is wanted of it next. */
    int file, file_ready, file_done;
    long long file_size, file_scan;      /* the whole length (0 unknown); where boxes are looked for */
    long long file_need;                 /* how much to ask for there: a moov's whole length */
    mp4_entry *fx[MP4_TRACKS];
    int fn[MP4_TRACKS], fnext[MP4_TRACKS];
    /* For a test: the seconds it says have passed, standing for the
       processor's ticks (negative: the real ones), and each decoded picture
       before it is converted. */
    double test_clock;
    void (*on_picture)(void *ctx, const h264_picture *p);
    void *on_ctx;
} media_t;

static int media_dev_rate, media_dev_chans, media_have_sound = -1;

static void media_sound_setup(void) {
    if (media_have_sound >= 0) return;
    media_have_sound = 0;
    zelr_sound snd;
    if (sound_info(&snd) == 0 && snd.present) {
        media_have_sound = 1;
        media_dev_rate = (int)snd.rate;
        media_dev_chans = (int)snd.channels > 2 ? 2 : (int)snd.channels;
        if (media_dev_chans < 1) media_dev_chans = 2;
    }
}

/* What this element handed the card and has not been heard yet, dropped,
   when the clock stops or jumps or the element goes: left to play out, a
   pause went on being heard for as long as the card held (a second and
   more), a seek played the old place's sound while the picture waited for
   it to run out, and a page left went on being heard after it. Only by the
   element that has the card's sound. */
static void media_drop_sound(media_t *m) {
    if (m->a_open && media_have_sound > 0 && !m->no_sound && m->test_clock < 0) sound_stop();
}

static void media_open(media_t *m) {
    for (int i = 0; i < (int)sizeof(*m); i++) ((volatile u8 *)m)[i] = 0;
    m->duration = 0.0 / 0.0;
    m->volume = 1;
    m->speed = 1;
    m->test_clock = -1;
    m->need_key = 1;                     /* the parameter sets go in before the first picture */
    media_sound_setup();
}

static void media_list_changed(media_source *s) {
    s->ranges_valid = 0;
    s->tail_interval = 0;
    s->audio_hint = s->video_hint = 0;
}

static void media_free_samples(media_source *s) {
    media_list_changed(s);
    while (s->head) { media_sample *x = s->head; s->head = x->next; free(x); }
    s->tail = 0;
    s->count = 0;
}

static void replay_clear(media_t *m) {
    if (!m->replay) return;
    if (m->replay->next < m->replay->count) {
        /* The samples changed underneath a replay. Decode from the new
           source at the playhead instead of continuing at the old edge. */
        m->need_key = 1;
        m->show_from = m->vnext = m->position;
        m->flushed = 0;
        if (m->vdec) { h264_close(m->vdec); h264_open(m->vdec); }
    }
    free(m->replay);
    m->replay = 0;
}

static void media_close(media_t *m) {
    if (m->replay) free(m->replay);
    if (m->playing) media_drop_sound(m);
    for (int i = 0; i < MEDIA_SOURCES; i++) {
        media_free_samples(&m->src[i]);
        if (m->src[i].pend) free(m->src[i].pend);
    }
    for (int i = 0; i < MP4_TRACKS; i++) if (m->fx[i]) free(m->fx[i]);
    if (m->vdec) { h264_close(m->vdec); free(m->vdec); }
    if (m->adec) free(m->adec);
    if (m->frame) free(m->frame);
    if (m->queue) free(m->queue);
    for (int i = 0; i < (int)sizeof(*m); i++) ((volatile u8 *)m)[i] = 0;
}

/* --- appending ---------------------------------------------------------------------------- */

typedef struct { media_t *m; media_source *s; } media_ctx;

/* A sequence joins coded frame groups, not appendBuffer calls. The same
   fragment can arrive in pieces and a single call can carry many fragments.
   Detect discontinuities in decoding order (B pictures reorder PTS). Keep
   one offset for both tracks so a multiplexed stream keeps its A/V delay. */
static void media_group_at(media_source *s, double at) {
    s->group_start = at;
    s->group_pending = 1;
}

static void media_take(void *ctx, const mp4_track *t, long long dts, long long pts, long long dur, int key,
                       const u8 *data, int len) {
    media_ctx *c = (media_ctx *)ctx;
    media_source *s = c->s;
    if (!t->timescale || len <= 0 || s->count > 200000) return;
    double presentation = (double)pts / t->timescale;
    double decode = (double)dts / t->timescale;
    double span = (double)(dur > 0 ? dur : t->def_duration) / t->timescale;
    int track = t->kind == MP4_AUDIO;
    if (s->sequence) {
        double delta = decode - s->last_decode[track];
        if (!s->group_pending && s->last_span[track] > 0 &&
            (delta < 0 || delta > 2*s->last_span[track]+1e-9 ||
             (delta == 0 && (track || key))))
            media_group_at(s, s->group_end);
        if (s->group_pending) {
            s->offset = s->group_start - presentation;
            s->group_end = s->group_start;
            s->group_pending = 0;
            s->last_span[0] = s->last_span[1] = 0;
            s->await_key = 1;
        }
        s->last_decode[track] = decode;
        s->last_span[track] = span;
    }
    double start = presentation + s->offset;
    if (s->window_end > 0) {
        /* The window is in presentation time, after timestampOffset.
           Never feed dependent pictures across a discarded reference.
           A clipped audio frame does not break the video chain. */
        if (start < s->window_start || start+span > s->window_end+1e-9) {
            if (t->kind == MP4_VIDEO) s->await_key = 1;
            return;
        }
        if (t->kind == MP4_VIDEO) {
            if (s->await_key && !key) return;
            s->await_key = 0;
        }
    }
    /* Later initialization segments may describe a different rendition.
       Keep the exact configuration at each random access point. */
    int params = key && t->kind == MP4_VIDEO ? t->params_n : 0;
    if (params < 0 || params > (int)sizeof(t->params)) return;
    media_sample *x = (media_sample *)malloc(sizeof(media_sample) + (u64)len + params);
    if (!x) return;
    x->next = 0;
    if (start+span > s->group_end) s->group_end = start+span;
    x->dts = decode + s->offset;
    x->pts = start;
    x->dur = span;
    x->key = key;
    x->len = len;
    x->kind = t->kind;
    x->params_n = (unsigned short)params;
    x->nal_len = t->nal_len ? t->nal_len : 4;
    for (int i = 0; i < params; i++) x->data[len + i] = t->params[i];
    for (int i = 0; i < len; i++) x->data[i] = data[i];
    s->kind |= t->kind;
    s->ranges_valid = 0;
    /* In decoding order: an append is normally after what is there, a
       re-append of an earlier stretch replaces its samples. */
    if (!s->tail || x->dts > s->tail->dts) {
        if (s->tail) {
            /* A missing duration can be inferred from the next packet.
               Across a discontinuity, spanning the entire gap makes
               seeks into absent media look ready. Use the preceding
               cadence when the gap exceeds two frame intervals. */
            if (s->tail->kind == x->kind) {
                double dt = x->dts - s->tail->dts;
                int gap = s->tail_interval > 0 && dt > 2*s->tail_interval + 1e-9;
                if (!s->tail->dur) s->tail->dur = gap ? s->tail_interval : dt;
                s->tail_interval = gap ? 0 : dt;
            } else s->tail_interval = 0;
            s->tail->next = x;
        } else s->head = x;
        s->tail = x;
        s->count++;
        return;
    }
    media_list_changed(s);
    if (x->kind == MP4_VIDEO && c->m->replay && c->m->replay->count) {
        media_replay *r = c->m->replay;
        if (x->pts <= r->picture[(r->first + r->count - 1) % r->capacity].pts / 1000000.0)
            replay_clear(c->m);
    }
    media_sample **pp = &s->head;
    while (*pp && ((*pp)->dts < x->dts || ((*pp)->dts == x->dts && (*pp)->kind != x->kind))) pp = &(*pp)->next;
    if (*pp && (*pp)->dts == x->dts && (*pp)->kind == x->kind) {   /* the same sample again: the new one wins */
        media_sample *old = *pp;
        x->next = old->next;
        *pp = x;
        if (s->tail == old) s->tail = x;
        free(old);
        return;
    }
    x->next = *pp;
    *pp = x;
    if (!x->next) s->tail = x;
    s->count++;
}

static void media_discard_pending(media_source *s) {
    if (s->pend) free(s->pend);
    s->pend = 0;
    s->pend_cap = s->pend_n = 0;
}

/* Bytes a script appended to source k; -1 with why said when they are not
   MP4 this reads. */
static int media_append(media_t *m, int k, const u8 *p, long long n) {
    media_source *s = &m->src[k];
    if (s->pend_n + n > s->pend_cap) {
        /* A full fragment already has a copy in the pending JS append.
           Grow partial boxes geometrically, but avoid doubling a large
           first append and keeping that allocation for the whole stream. */
        long long cap = (s->pend_n+n+65535) & ~65535LL;
        if (cap < s->pend_cap*2) cap = s->pend_cap*2;
        u8 *b = (u8 *)malloc((u64)cap);
        if (!b) return -1;
        for (long long i = 0; i < s->pend_n; i++) b[i] = s->pend[i];
        if (s->pend) free(s->pend);
        s->pend = b;
        s->pend_cap = cap;
    }
    for (long long i = 0; i < n; i++) s->pend[s->pend_n + i] = p[i];
    s->pend_n += n;
    long long used = 0;
    for (;;) {
        /* A whole top-level box at a time; a box cut short waits for the
           rest of it in the next append. */
        u8 *q = s->pend + used;
        long long left = s->pend_n - used, at = 0, bb, be;
        u32 type;
        if (!mp4_box(q, left, &at, &type, &bb, &be)) break;
        if (type == MP4_T('m', 'o', 'o', 'v')) {
            static mp4_init fresh;
            if (mp4_parse_init(q, be, &fresh) < 0) {
                int i = 0;
                for (; fresh.why[i] && i < (int)sizeof(s->why) - 1; i++) s->why[i] = fresh.why[i];
                s->why[i] = 0;
                return -1;
            }
            for (int a2 = 0; a2 < fresh.n; a2++)
                for (int b2 = 0; b2 < s->init.n; b2++)
                    if (fresh.t[a2].id == s->init.t[b2].id) fresh.t[a2].next_dts = s->init.t[b2].next_dts;
            for (int i = 0; i < (int)sizeof(fresh); i++) ((volatile u8 *)&s->init)[i] = ((u8 *)&fresh)[i];
            s->have_init = 1;
            if (s->init.duration && s->init.movie_timescale) {
                double d = (double)s->init.duration / s->init.movie_timescale;
                if (!(m->duration == m->duration) || d > m->duration) m->duration = d;
            }
            used += be;
            continue;
        }
        if (type == MP4_T('m', 'o', 'o', 'f')) {
            if (!s->have_init) {
                const char *w = "media before its initialisation segment";
                int i = 0;
                for (; w[i]; i++) s->why[i] = w[i];
                s->why[i] = 0;
                return -1;
            }
            /* The fragment and the mdat after it, both whole. */
            long long at2 = be, mb, me;
            u32 t2;
            if (!mp4_box(q, left, &at2, &t2, &mb, &me)) break;
            media_ctx c = { m, s };
            long long got = mp4_parse_media(q, me, &s->init, media_take, &c);
            if (got < 0) {
                int i = 0;
                for (; s->init.why[i] && i < (int)sizeof(s->why) - 1; i++) s->why[i] = s->init.why[i];
                s->why[i] = 0;
                return -1;
            }
            used += me;
            continue;
        }
        used += be;                                  /* ftyp, styp, sidx, free and the rest */
    }
    long long keep = s->pend_n - used;
    for (long long i = 0; i < keep; i++) s->pend[i] = s->pend[used + i];
    s->pend_n = keep;
    if (!keep && s->pend_cap > 1024*1024) media_discard_pending(s);
    return 0;
}

/* What source k holds, as ranges of presentation time joined across gaps
   of under a tenth of a second; returns how many, into r[2*i], r[2*i+1].
   The samples are in decoding order, and pictures that are shown later than
   they are decoded (B pictures) come out of order: each is put into the
   ranges where it belongs, which are kept sorted, rather than taken as the
   end of the last. */
#define MEDIA_RANGES 64
static int media_buffered_kind(media_t *m, int k, int kind, double *r, int max) {
    media_source *s = &m->src[k];
    double lo[MEDIA_RANGES], hi[MEDIA_RANGES];
    int n = 0;
    const double tol = 0.1;
    for (media_sample *x = s->head; x; x = x->next) {
        if (x->kind != kind) continue;
        double a = x->pts, b = x->pts + (x->dur > 0 ? x->dur : 0.02);
        int i = 0;
        while (i < n && hi[i] + tol < a) i++;
        if (i < n && lo[i] - tol <= b) {
            if (a < lo[i]) lo[i] = a;
            if (b > hi[i]) hi[i] = b;
            /* It may now reach the ranges after it. */
            while (i + 1 < n && lo[i + 1] - tol <= hi[i]) {
                if (hi[i + 1] > hi[i]) hi[i] = hi[i + 1];
                for (int j = i + 1; j + 1 < n; j++) { lo[j] = lo[j + 1]; hi[j] = hi[j + 1]; }
                n--;
            }
            continue;
        }
        if (n == MEDIA_RANGES) {                 /* no room: joined to its neighbour */
            if (i == n) i--;
            if (a < lo[i]) lo[i] = a;
            if (b > hi[i]) hi[i] = b;
            continue;
        }
        for (int j = n; j > i; j--) { lo[j] = lo[j - 1]; hi[j] = hi[j - 1]; }
        lo[i] = a;
        hi[i] = b;
        n++;
    }
    if (n > max) n = max;
    for (int i = 0; i < n; i++) { r[2 * i] = lo[i]; r[2 * i + 1] = hi[i]; }
    return n;
}

/* What source k holds: its one kind's ranges, or where its pictures' and its
   sound's overlap when it holds both (as the standard has a muxed buffer). */
static int media_collect_ranges(media_t *m, int k, double *r, int max) {
    media_source *s = &m->src[k];
    if (s->kind != (MP4_VIDEO | MP4_AUDIO)) return media_buffered_kind(m, k, s->kind & MP4_VIDEO ? MP4_VIDEO : MP4_AUDIO, r, max);
    double a[2 * MEDIA_RANGES], b[2 * MEDIA_RANGES];
    int na = media_buffered_kind(m, k, MP4_VIDEO, a, MEDIA_RANGES), nb = media_buffered_kind(m, k, MP4_AUDIO, b, MEDIA_RANGES);
    int w = 0;
    for (int i = 0; i < na; i++)
        for (int j = 0; j < nb && w < max; j++) {
            double lo = a[2 * i] > b[2 * j] ? a[2 * i] : b[2 * j];
            double hi = a[2 * i + 1] < b[2 * j + 1] ? a[2 * i + 1] : b[2 * j + 1];
            if (hi > lo) { r[2 * w] = lo; r[2 * w + 1] = hi; w++; }
        }
    return w;
}

/* A single frame can ask for the same ranges in the script, the player,
   the network scheduler and the timeline. Rebuild only after a change.
   Always cache the full common query, even for a one-range caller. */
static int media_buffered(media_t *m, int k, double *r, int max) {
    media_source *s = &m->src[k];
    if (max <= 0) return 0;
    if (max > 32) return media_collect_ranges(m, k, r, max);
    if (!s->ranges_valid) {
        s->nranges = media_collect_ranges(m, k, s->ranges, 32);
        s->ranges_valid = 1;
    }
    int n = s->nranges < max ? s->nranges : max;
    for (int i = 0; i < 2*n; i++) r[i] = s->ranges[i];
    return n;
}

/* Takes out what lies in [from, to) of source k. */
static void media_remove(media_t *m, int k, double from, double to) {
    media_source *s = &m->src[k];
    if ((s->kind & MP4_VIDEO) && m->replay && to > from) {
        media_replay *r = m->replay;
        if (r->count && to > r->picture[r->first].pts / 1000000.0 &&
            from <= r->picture[(r->first + r->count - 1) % r->capacity].pts / 1000000.0)
            replay_clear(m);
    }
    media_list_changed(s);
    media_sample **pp = &s->head, *last = 0;
    while (*pp) {
        media_sample *x = *pp;
        if (x->pts >= from && x->pts < to) {
            *pp = x->next;
            free(x);
            s->count--;
            continue;
        }
        last = x;
        pp = &x->next;
    }
    s->tail = last;
}

/* MediaSource.endOfStream: nothing more will be appended. The duration is
   then where what is buffered ends. */
static void media_end_of_stream(media_t *m) {
    m->eos = 1;
    double end = 0;
    for (int k = 0; k < MEDIA_SOURCES; k++) {
        double r[64];
        int n = media_buffered(m, k, r, 32);
        if (n && r[2 * n - 1] > end) end = r[2 * n - 1];
    }
    if (end > 0) m->duration = end;
}

/* --- a file ----------------------------------------------------------------------------------
 *
 * Its moov is looked for from the start, box by box: a box whose head has
 * arrived says where the next starts, so a moov at the end (as most encoders
 * write it) is found by asking for the bytes where it is. Once read, the
 * samples are asked for in the file's order from the earliest one not yet
 * taken, a stretch at a time, as far as MEDIA_AHEAD seconds past the playing
 * position. */
#define MEDIA_AHEAD 10.0
#define MEDIA_FILE_STRETCH (512 * 1024)

static void media_file_open(media_t *m) {
    m->file = 1;
    m->file_scan = 0;
}

/* The track the file's samples go into the one source as. */
static mp4_track *media_file_track(media_t *m, int i) { return &m->src[0].init.t[i]; }

/* The bytes [*from, *from + *len) it wants next; 0 for none now. */
static int media_file_want(media_t *m, long long *from, int *len) {
    if (!m->file || m->file_done) return 0;
    if (!m->file_ready) {
        if (m->file_size && m->file_scan >= m->file_size) return 0;
        *from = m->file_scan;
        *len = m->file_need > MEDIA_FILE_STRETCH ? (int)m->file_need : MEDIA_FILE_STRETCH;
        return 1;
    }
    /* The earliest sample not taken, of any track, if it is due. */
    int best = -1;
    double when = 0;
    for (int i = 0; i < m->src[0].init.n; i++) {
        if (m->fnext[i] >= m->fn[i]) continue;
        mp4_track *t = media_file_track(m, i);
        double d = (double)m->fx[i][m->fnext[i]].dts / t->timescale;
        if (best < 0 || d < when) { best = i; when = d; }
    }
    if (best < 0) { m->file_done = 1; m->eos = 1; return 0; }
    if (when > m->position + MEDIA_AHEAD) return 0;
    *from = m->fx[best][m->fnext[best]].off;
    *len = MEDIA_FILE_STRETCH;
    long long need = m->fx[best][m->fnext[best]].size;
    if (need > *len) *len = (int)(need > 64 * 1024 * 1024 ? 64 * 1024 * 1024 : need);
    return 1;
}

/* The moov, whole, at p: the source's init and every track's index. */
static int media_file_moov(media_t *m, const u8 *p, long long n) {
    media_source *s = &m->src[0];
    static mp4_init fresh;
    if (mp4_parse_init(p, n, &fresh) < 0) {
        int i = 0;
        for (; fresh.why[i] && i < (int)sizeof(s->why) - 1; i++) s->why[i] = fresh.why[i];
        s->why[i] = 0;
        return -1;
    }
    for (int i = 0; i < fresh.n; i++) {
        if (m->fx[i]) free(m->fx[i]);
        m->fx[i] = 0;
        m->fn[i] = mp4_index(p, &fresh.t[i], &m->fx[i], &fresh);
        if (m->fn[i] < 0) {
            int k = 0;
            for (; fresh.why[k] && k < (int)sizeof(s->why) - 1; k++) s->why[k] = fresh.why[k];
            s->why[k] = 0;
            return -1;
        }
        m->fnext[i] = 0;
    }
    for (int i = 0; i < (int)sizeof(fresh); i++) ((volatile u8 *)&s->init)[i] = ((u8 *)&fresh)[i];
    s->have_init = 1;
    s->used = 1;
    s->ranges_valid = 0;
    for (int i = 0; i < fresh.n; i++) s->kind |= fresh.t[i].kind;
    if (fresh.duration && fresh.movie_timescale) m->duration = (double)fresh.duration / fresh.movie_timescale;
    m->file_ready = 1;
    return 0;
}

static u32 media_le16(const u8 *p) { return p[0] | ((u32)p[1] << 8); }
static u32 media_le32(const u8 *p) { return media_le16(p) | (media_le16(p + 2) << 16); }

/* A PCM WAVE is already indexed by frame number. Group it in blocks that
   fit the audio queue and reuse the file loader for ranges and seeking.
   Skip padded metadata chunks before the samples in the first stretch. */
static int media_wave(media_t *m, const u8 *p, long long n) {
    if (n < 12 || mp4_u32(p + 8) != MP4_T('W','A','V','E')) return -1;
    long long limit = 8LL + media_le32(p + 4);
    if (m->file_size && limit > m->file_size) return -1;
    int rate = 0, channels = 0, bytes = 0, align = 0;
    for (long long off = 12; off + 8 <= n && off + 8 <= limit; ) {
        u32 type = mp4_u32(p + off);
        long long len = media_le32(p + off + 4);
        off += 8;
        if (off + len > limit) return -1;
        if (type == MP4_T('f','m','t',' ')) {
            if (len < 16 || off + len > n || media_le16(p + off) != 1) return -1;
            channels = media_le16(p + off + 2);
            rate = (int)media_le32(p + off + 4);
            int bits = media_le16(p + off + 14);
            if (rate < 8000 || rate > 48000 || (bits != 8 && bits != 16) ||
                (channels != 1 && channels != 2)) return -1;
            bytes = bits / 8;
            align = channels * bytes;
            if (media_le16(p + off + 12) != (u32)align) return -1;
        } else if (type == MP4_T('d','a','t','a')) {
            if (!align || !len || len % align) return -1;
            long long frames = len / align;
            if (frames > 200000LL * 1024) return -1;
            int blocks = (int)((frames + 1023) / 1024);
            mp4_entry *index = (mp4_entry *)malloc(sizeof(mp4_entry) * (u64)blocks);
            if (!index) return -1;
            for (int i = 0; i < blocks; i++) {
                int start = i * 1024;
                int count = frames - start < 1024 ? (int)(frames - start) : 1024;
                index[i].off = off + (long long)start * align;
                index[i].dts = start;
                index[i].size = count * align;
                index[i].cto = 0;
                index[i].dur = count;
                index[i].key = 1;
            }
            media_source *s = &m->src[0];
            s->init.n = s->used = s->have_init = 1;
            s->ranges_valid = 0;
            s->kind = s->init.t[0].kind = MP4_AUDIO;
            s->init.t[0].timescale = rate;
            s->init.t[0].channels = channels;
            m->pcm_bytes = bytes;
            m->duration = (double)frames / rate;
            m->fx[0] = index;
            m->fn[0] = blocks;
            m->file_ready = 1;
            return 0;
        }
        off += len + (len & 1);
    }
    return -1;
}

/* Bytes [at, at + n) of the file, and its whole length when the answer said
   (0 when not). -1 with why said when the file is not one this reads. */
static int media_file_feed(media_t *m, long long at, const u8 *p, long long n, long long total) {
    media_source *s = &m->src[0];
    if (total > 0) m->file_size = total;
    if (!m->file_ready) {
        if (at != m->file_scan) return 0;
        if (at == 0 && n >= 4 && mp4_u32(p) == MP4_T('R','I','F','F'))
            return media_wave(m, p, n);
        if (n < 8) return -1;
        /* Box by box from where the looking had got to. */
        long long off = 0;
        while (off + 8 <= n) {
            u64 size = mp4_u32(p + off);
            u32 type = mp4_u32(p + off + 4);
            long long head = 8;
            if (size == 1) {
                if (off + 16 > n) break;
                size = mp4_u64(p + off + 8);
                head = 16;
            } else if (size == 0) {
                size = m->file_size ? (u64)(m->file_size - (at + off)) : (u64)(n - off);
            }
            if (size < (u64)head) { const char *w = "a box whose size is less than its head"; int i = 0; for (; w[i]; i++) s->why[i] = w[i]; s->why[i] = 0; return -1; }
            if (type == MP4_T('m', 'o', 'o', 'v')) {
                if (size > 64 * 1024 * 1024) { const char *w = "a moov too big to read"; int i = 0; for (; w[i]; i++) s->why[i] = w[i]; s->why[i] = 0; return -1; }
                if (off + (long long)size <= n) return media_file_moov(m, p + off, (long long)size);
                /* Not all here: asked for again from its start, as long as
                   it is. A moov asked for whole that still came short is a
                   file shorter than it says. */
                if (off == 0 && m->file_need >= (long long)size) {
                    const char *w = "a moov cut short";
                    int i = 0;
                    for (; w[i]; i++) s->why[i] = w[i];
                    s->why[i] = 0;
                    return -1;
                }
                m->file_scan = at + off;
                m->file_need = (long long)size;
                return 0;
            }
            if (type == MP4_T('m', 'o', 'o', 'f')) {
                const char *w = "a fragmented file, which is appended, not named as a src";
                int i = 0;
                for (; w[i]; i++) s->why[i] = w[i];
                s->why[i] = 0;
                return -1;
            }
            off += (long long)size;
        }
        if (off == 0 && n >= 8) {
            /* The box at the start is longer than what came: what follows it
               is where to look next. */
            u64 size = mp4_u32(p);
            if (size == 1 && n >= 16) size = mp4_u64(p + 8);
            off = (long long)size;
        }
        m->file_scan = at + off;
        if (m->file_size && m->file_scan >= m->file_size) {
            const char *w = "no moov in the file";
            int i = 0;
            for (; w[i]; i++) s->why[i] = w[i];
            s->why[i] = 0;
            return -1;
        }
        return 0;
    }
    /* Every sample of every track that lies whole in what came. */
    media_ctx c = { m, s };
    for (int i = 0; i < s->init.n; i++) {
        mp4_track *t = &s->init.t[i];
        while (m->fnext[i] < m->fn[i]) {
            mp4_entry *e = &m->fx[i][m->fnext[i]];
            if (e->off < at || e->off + (long long)e->size > at + n) break;
            if (t->kind) media_take(&c, t, e->dts, e->dts + e->cto, e->dur, e->key, p + (e->off - at), (int)e->size);
            m->fnext[i]++;
        }
    }
    return 0;
}

/* After a seek: each track's next sample to take is back at the last one
   that needs no other at or before the position (the samples already taken
   are taken again, the new copy replacing the old). */
static void media_file_seek(media_t *m, double t) {
    if (!m->file || !m->file_ready) return;
    m->file_done = 0;
    m->eos = 0;
    for (int i = 0; i < m->src[0].init.n; i++) {
        mp4_track *tr = media_file_track(m, i);
        int k = 0;
        for (int j = 0; j < m->fn[i]; j++) {
            double d = (double)m->fx[i][j].dts / tr->timescale;
            if (d > t + 0.001) break;
            if (m->fx[i][j].key) k = j;
        }
        m->fnext[i] = k;
    }
}

/* --- playing ------------------------------------------------------------------------------ */

/* Seconds from the processor's ticks, or the test's. */
static double media_seconds(const media_t *m) {
    return m->test_clock >= 0 ? m->test_clock : ticks() / 100.0;
}

/* The time of what is heard now, in seconds: the sound's while there is
   sound to hear, and on from there by the ticks when it runs out (a video
   longer than its sound, or none). */
static double media_clock(media_t *m) {
    if (!m->playing) return m->position;
    double now = media_seconds(m);
    if (m->a_open && !m->no_sound && media_have_sound && m->a_rate) {
        zelr_sound snd;
        int queued = sound_info(&snd) == 0 ? (int)snd.queued : 0;
        /* Two interpolation samples alone can never reach the device. */
        if (m->qlen > 2 || queued > 0) {
            double t = m->a_end - (double)m->qlen / m->a_rate - (media_dev_rate ? (double)queued * m->speed / media_dev_rate : 0);
            if (t < m->position) t = m->position;
            m->clock_pos = t;
            m->clock_at = now;
            return t;
        }
    }
    return m->clock_pos + (now - m->clock_at) * m->speed;
}

static void replay_keep(media_t *m, const h264_picture *p) {
    if (m->replay_budget <= 0 || m->file || p->width <= 0 || p->height <= 0 ||
        p->width > 4096 || p->height > 4096 || ((p->width | p->height) & 1)) return;
    int bytes = p->width * p->height * 3 / 2;
    media_replay *r = m->replay;
    if (r && r->count) {
        h264_picture *last = &r->picture[(r->first + r->count - 1) % r->capacity];
        if (last->width != p->width || last->height != p->height ||
            p->pts < last->pts || p->pts - last->pts > 2000000) {
            replay_clear(m);
            r = 0;
        }
    }
    if (!r) {
        int cap = m->replay_budget / bytes;
        if (cap > REPLAY_FRAMES) cap = REPLAY_FRAMES;
        if (cap < 2) return;
        r = malloc(sizeof(*r) + (u64)cap * bytes);
        if (!r) { m->replay_budget = -1; return; }
        m->replay = r;
        r->capacity = cap;
        r->first = r->count = 0;
        r->bytes = bytes;
    }
    if (r->count == r->capacity) {
        r->first = (r->first + 1) % r->capacity;
        r->count--;
    }
    int at = (r->first + r->count++) % r->capacity;
    r->next = r->count;
    h264_picture *q = &r->picture[at];
    *q = *p;
    u8 *dst = r->data + at * r->bytes;
    q->stride_y = p->width;
    q->stride_c = p->width / 2;
    q->y = dst;
    q->cb = dst + p->width * p->height;
    q->cr = q->cb + p->width * p->height / 4;
    for (int plane = 0; plane < 3; plane++) {
        const u8 *src = plane == 0 ? p->y : plane == 1 ? p->cb : p->cr;
        int w = plane ? q->stride_c : q->stride_y;
        int stride = plane ? p->stride_c : p->stride_y;
        for (int j = 0; j < (plane ? p->height / 2 : p->height); j++) {
            for (int x = 0; x < w; x++) dst[x] = src[x];
            src += stride;
            dst += w;
        }
    }
}

/* The DOM's played ranges describe time actually traversed. Closing
   an interval before a seek avoids counting the gap, and playing back
   across a previous interval joins the two. No per-frame allocation. */
static void media_note_played(media_t *m, double end) {
    if (!m->playing) return;
    if (end > m->duration) end = m->duration;
    double start = m->played_from;
    if (!(end > start)) return;
    double *r = m->played;
    int n = m->played_count, i = 0;
    while (i < n && r[2*i+1] < start) i++;
    int j = i;
    while (j < n && r[2*j] <= end) {
        if (r[2*j] < start) start = r[2*j];
        if (r[2*j+1] > end) end = r[2*j+1];
        j++;
    }
    if (i == j) {
        /* At capacity forget a distant span instead of reporting unwatched
           content as played. Keep the interval at the current position. */
        if (n == MEDIA_PLAYED) {
            if (i > n / 2) {
                for (int k = 2; k < 2*n; k++) r[k-2] = r[k];
                i--;
            }
            n--;
        }
        for (int k = 2*n; k > 2*i; k--) r[k+1] = r[k-1];
        n++;
    } else if (j > i + 1) {
        int skip = j - i - 1;
        for (int k = 2*j; k < 2*n; k++) r[k-2*skip] = r[k];
        n -= skip;
    }
    r[2*i] = start;
    r[2*i+1] = end;
    m->played_count = n;
}

static void media_seek(media_t *m, double t) {
    if (m->playing) media_note_played(m, media_clock(m));
    m->played_from = t;
    for (int k = 0; k < MEDIA_SOURCES; k++) m->src[k].audio_hint = m->src[k].video_hint = 0;
    media_drop_sound(m);
    m->position = t;
    m->clock_pos = t;
    m->clock_at = media_seconds(m);
    m->qlen = 0;
    m->frac = 0;
    m->a_next = t;
    m->a_end = t;
    m->show_from = t;
    m->seek_picture = 1;
    m->seek_passes = 0;
    m->ended = 0;
    media_replay *r = m->replay;
    if (r && r->count && t >= r->picture[r->first].pts / 1000000.0 - 0.001) {
        int i = 0;
        while (i < r->count && r->picture[(r->first+i) % r->capacity].pts / 1000000.0 < t - 0.001) i++;
        if (i < r->count && r->picture[(r->first+i) % r->capacity].pts / 1000000.0 <= t + 0.5) {
            r->next = i;
            return;
        }
    }
    if (r) r->first = r->count = r->next = 0;
    m->vnext = t;
    m->need_key = 1;
    m->flushed = 0;
    if (m->vdec) { h264_close(m->vdec); h264_open(m->vdec); }
    media_file_seek(m, t);
}

static void media_play(media_t *m) {
    if (m->playing) return;
    m->playing = 1;
    m->played_from = m->position;
    m->clock_pos = m->position;
    m->clock_at = media_seconds(m);
}

__attribute__((unused)) static void media_pause(media_t *m) {
    if (!m->playing) return;
    m->position = media_clock(m);
    media_note_played(m, m->position);
    m->playing = 0;
    m->clock_pos = m->position;
    /* The sound starts again from here, not from where the queue had got
       to, and what the card still holds is dropped: it is past here. */
    media_drop_sound(m);
    m->qlen = 0;
    m->frac = 0;
    m->a_next = m->position;
    m->a_end = m->position;
}

/* Source frames consumed per device frame, in 16.16 fixed point.
   Resampling changes pitch along with speed. The device queue is measured
   in wall time, while the decode queue remains in source samples. */
static u32 media_sample_step(const media_t *m) {
    int output = media_dev_rate ? media_dev_rate : m->a_rate;
    if (!output) return 65536;
    double step = 65536.0 * m->a_rate * m->speed / output;
    return step < 1 ? 1 : (u32)(step + 0.5);
}

static inline void media_set_speed(media_t *m, double speed) {
    if (!(speed >= 0.25 && speed <= 4) || speed == m->speed) return;
    /* Freeze at the audible sample before discarding any output committed
       with the old step. Keep the decoder, picture and buffered ranges. */
    int resume = m->playing;
    if (resume) media_pause(m);
    m->speed = speed;
    if (m->a_open) m->step = media_sample_step(m);
    if (resume) media_play(m);
}

/* Rendering a block does not commit it. A device can accept less than
   it advertised, including no frames during an output change. Keep the
   unwritten part and the exact fractional sample for the next refill. */
static int media_write_frames(media_t *m, int want, int gain, int (*send)(const short *, int)) {
    static short out[4096 * 2];
    if (want > 4096) want = 4096;
    int made = 0;
    u64 phase = m->frac;
    while (made < want && (int)(phase >> 16) + 2 < m->qlen) {
        int i0 = (m->qhead + (int)(phase >> 16)) % MEDIA_QUEUE;
        int i1 = (i0 + 1) % MEDIA_QUEUE, f = (int)(phase & 65535);
        for (int c = 0; c < media_dev_chans; c++) {
            int a = m->queue[i0 * 2 + c], b = m->queue[i1 * 2 + c];
            int sample = a + (int)(((long long)(b - a) * f) >> 16);
            out[made * media_dev_chans + c] = (short)((sample * gain) >> 16);
        }
        made++;
        phase += m->step;
    }
    if (!made) return 0;
    int sent = send(out, made);
    if (sent <= 0 || sent > made) return 0;
    phase = m->frac + (u64)sent * m->step;
    int used = (int)(phase >> 16);
    if (used > m->qlen) used = m->qlen;
    m->qhead = (m->qhead + used) % MEDIA_QUEUE;
    m->qlen -= used;
    m->frac = (u32)phase & 65535;
    return sent;
}

/* Sound up to a little ahead of the clock, from every audio source. */
static void media_sound_step(media_t *m) {
    if (!media_have_sound || m->test_clock >= 0 || m->no_sound) return;
    for (int k = 0; k < MEDIA_SOURCES; k++) {
        media_source *s = &m->src[k];
        if (!(s->kind & MP4_AUDIO)) continue;
        mp4_track *t = 0;
        for (int i = 0; i < s->init.n; i++) if (s->init.t[i].kind == MP4_AUDIO) t = &s->init.t[i];
        if (!t) continue;
        if (!m->a_open) {
            if (!m->queue) m->queue = (short *)malloc((u64)MEDIA_QUEUE * 4);
            if (!m->queue) return;
            if (m->pcm_bytes) {
                m->a_rate = (int)t->timescale;
                m->a_chans = t->channels;
            } else {
                if (!m->adec) m->adec = (aac_dec *)malloc(sizeof(aac_dec));
                if (!m->adec || !aac_open(m->adec, t->sfi, t->channels ? t->channels : 2)) return;
                m->a_rate = AAC_RATES[m->adec->rate_idx].rate;
                m->a_chans = m->adec->channels;
            }
            m->a_open = 1;
            m->step = media_sample_step(m);
            m->a_end = m->position;
        }
        static short pcm[1024 * AAC_MAX_CH];
        /* Start the device before decoding seconds of AAC after a jump.
           Refill incrementally while the first samples are playing. */
        int packets = m->long_audio ? 12 : MEDIA_QUEUE;
        while (packets-- && m->qlen + 1024 < MEDIA_QUEUE && m->a_end < media_clock(m) + 2.0) {
            media_sample *x = s->audio_hint;
            if (!x || x->pts > m->a_next) x = s->head;
            while (x && (x->kind != MP4_AUDIO || (m->pcm_bytes ?
                   x->pts + x->dur <= m->a_next + 0.000001 : x->pts + 0.001 < m->a_next))) x = x->next;
            if (!x) break;
            s->audio_hint = x;
            int start = 0, frames = 1024;
            if (m->pcm_bytes) {
                frames = x->len / (m->pcm_bytes * m->a_chans);
                if (frames < 1 || frames > 1024) return;
                if (x->pts < m->a_next) start = (int)((m->a_next - x->pts) * m->a_rate + 0.5);
                for (int i = 0; i < frames * m->a_chans; i++)
                    pcm[i] = m->pcm_bytes == 1 ? (short)(((int)x->data[i] - 128) * 256)
                                               : (short)media_le16(x->data + 2 * i);
            }
            m->a_next = x->pts + (x->dur > 0 ? x->dur : 1024.0 / m->a_rate);
            if (!m->pcm_bytes && aac_decode(m->adec, x->data, x->len, pcm) != 1024) continue;
            if (m->qlen == 0) m->a_end = x->pts;
            for (int i = start; i < frames && m->qlen < MEDIA_QUEUE; i++) {
                int at = (m->qhead + m->qlen) % MEDIA_QUEUE;
                short l = pcm[i * m->a_chans], r = m->a_chans > 1 ? pcm[i * m->a_chans + 1] : l;
                m->queue[at * 2] = l;
                m->queue[at * 2 + 1] = r;
                m->qlen++;
            }
            m->a_end = x->pts + (double)frames / m->a_rate;
        }
        break;
    }
    if (!m->playing || !m->a_open) return;
    zelr_sound snd;
    if (sound_info(&snd) != 0) return;
    int room = (int)snd.room;
    /* The decode queue can hold seconds of sound. Apply gain on output
       with extra headroom for video decoding and page callbacks in the
       window-sized player. Its controls flush committed samples on changes. */
    int quarters = m->long_audio ? 3 : m->vdec ? 2 : 1;
    int ahead = media_dev_rate * quarters / 4 - (int)snd.queued;
    if (room > ahead) room = ahead;
    int gain = m->muted ? 0 : (int)(m->volume * 65536 + 0.5);
    while (room > 64 && m->qlen > 2) {
        int want = room < 4096 ? room : 4096;
        int sent = media_write_frames(m, want, gain, sound_write);
        if (sent < want) break;
        room -= sent;
    }
}

static int media_convert(media_t *m, const h264_picture *p) {
    if (p->width <= 0 || p->height <= 0 || p->width > 4096 || p->height > 4096) return 0;
    if (m->vw != p->width || m->vh != p->height || !m->frame) {
        /* The DOM still displays the previous frame until conversion succeeds. */
        u8 *next = (u8 *)malloc((u64)p->width * p->height * 3);
        if (!next) return 0;
        if (m->frame) free(m->frame);
        m->frame = next;
        m->vw = p->width;
        m->vh = p->height;
    }
    int hd = p->matrix == 1 || (p->matrix != 5 && p->matrix != 6 && p->height > 576), full = p->full_range;
    int cy = full ? 256 : 298, yo = full ? 0 : 16, rv, gu, gv, bu;
    if (hd) { rv = full ? 403 : 459; gu = full ? 48 : 55; gv = full ? 120 : 136; bu = full ? 475 : 541; }
    else    { rv = full ? 359 : 409; gu = full ? 88 : 100; gv = full ? 183 : 208; bu = full ? 454 : 516; }
    for (int y = 0; y < p->height; y++) {
        const u8 *ly = p->y + y * p->stride_y, *lu = p->cb + (y >> 1) * p->stride_c, *lv = p->cr + (y >> 1) * p->stride_c;
        u8 *o = m->frame + y * p->width * 3;
        for (int x = 0; x < p->width; x++) {
            int c = (ly[x] - yo) * cy, d = lu[x >> 1] - 128, e = lv[x >> 1] - 128;
            int r = (c + rv * e + 128) >> 8, g = (c - gu * d - gv * e + 128) >> 8, b = (c + bu * d + 128) >> 8;
            r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
            o[3 * x] = (u8)r;
            o[3 * x + 1] = (u8)g;
            o[3 * x + 2] = (u8)b;
        }
    }
    m->frame_time = (double)p->pts / 1000000.0;
    m->frame_new = 1;
    return 1;
}

/* Pictures: decode what is needed for one to be due, and show it when the
   clock reaches it. Returns whether a new frame was made. */
/* When the audio clock gets ahead, painting every obsolete frame
   makes the gap grow until eviction removes a still-needed reference.
   Advance only to a buffered sync sample the audio has already reached.
   Audio, played ranges and the public seeking state are untouched. */
static void media_catch_up(media_t *m, media_source *s, double now) {
    if (!m->playing || m->need_key || m->seek_picture || now < m->vnext + 0.45) return;
    media_sample *key = 0;
    int skip = 0, before_key = 0;
    media_sample *first = s->video_hint ? s->video_hint : s->head;
    for (media_sample *p = first; p; p = p->next) {
        if (p->kind != MP4_VIDEO || p->dts < m->vnext) continue;
        if (p->dts > now + 0.001) break;
        if (p->key && p->pts <= now + 0.001) { key = p; before_key = skip; }
        skip++;
    }
    if (!key || (!before_key && !m->vdec->need_idr)) return;
    m->frames_dropped += before_key;
    m->vnext = key->dts;
    m->flushed = 0;
    m->video_config_n = 0;
    h264_close(m->vdec);
    h264_open(m->vdec);
    s->video_hint = key;
}

static void media_configure_video(media_t *m, const media_sample *x, int first) {
    if (!x->key || !x->params_n) return;
    const u8 *params = x->data + x->len;
    int same = m->video_config_n == x->params_n;
    for (int i = 0; same && i < x->params_n; i++)
        if (m->video_config[i] != params[i]) same = 0;
    if (same && !first) return;
    if (!first && m->video_config_n) {
        h264_close(m->vdec);
        h264_open(m->vdec);
        m->flushed = 0;
    }
    m->video_config_n = x->params_n;
    for (int i = 0; i < x->params_n; i++) m->video_config[i] = params[i];
    int at = 0, st, len;
    while (h264_next_nal(params, x->params_n, &at, &st, &len)) h264_nal(m->vdec, params + st, len);
}

/* A late non-reference picture can be left compressed. Inspect the
   whole sample before skipping it. Even one reference slice or a new
   parameter set means the decoder must receive the access unit. */
static int media_disposable(const media_sample *x) {
    if (x->key || x->kind != MP4_VIDEO || x->nal_len < 1 || x->nal_len > 4) return 0;
    int at = 0, slices = 0;
    while (at < x->len) {
        if (x->len - at < x->nal_len) return 0;
        u32 n = 0;
        for (int i = 0; i < x->nal_len; i++) n = (n << 8) | x->data[at++];
        if (n < 2 || n > (u32)(x->len - at)) return 0;
        u8 h = x->data[at];
        if (h == 1) slices++;
        else if (h != 9 && h != 6 && h != 12) return 0;
        at += (int)n;
    }
    return slices != 0;
}

static int media_video_step(media_t *m) {
    media_replay *r = m->replay;
    if (r && r->next < r->count) {
        double now = media_clock(m);
        h264_picture *p = &r->picture[(r->first + r->next) % r->capacity];
        if (!m->seek_picture && (!m->playing || p->pts / 1000000.0 > now + 0.01)) return 0;
        while (r->next + 1 < r->count && m->playing) {
            h264_picture *next = &r->picture[(r->first + r->next + 1) % r->capacity];
            if (next->pts / 1000000.0 > now + 0.001) break;
            p = next;
            r->next++;
        }
        r->next++;
        if (m->on_picture) m->on_picture(m->on_ctx, p);
        if (!media_convert(m, p)) { m->frames_dropped++; return 0; }
        m->seek_picture = 0;
        m->frames_shown++;
        return 1;
    }
    for (int k = 0; k < MEDIA_SOURCES; k++) {
        media_source *s = &m->src[k];
        if (!(s->kind & MP4_VIDEO)) continue;
        mp4_track *t = 0;
        for (int i = 0; i < s->init.n; i++) if (s->init.t[i].kind == MP4_VIDEO) t = &s->init.t[i];
        if (!t) continue;
        if (!m->vdec) {
            m->vdec = (h264_dec *)malloc(sizeof(h264_dec));
            if (!m->vdec) return 0;
            h264_open(m->vdec);
        }
        double now = media_clock(m);
        media_catch_up(m, s, now);
        int skipped_late = 0;
        for (int guard = 0; guard < 16; guard++) {
            long long pts;
            if (h264_peek(m->vdec, &pts)) {
                double tp = (double)pts / 1000000.0;
                h264_picture p;
                if (tp < m->show_from - 0.001) {         /* before a seek's position: only to decode from */
                    h264_frame(m->vdec, &p);
                    continue;
                }
                if (m->playing ? tp > now + 0.01 : (m->frames_shown && !m->seek_picture && tp > m->position + 0.01)) return 0;
                h264_frame(m->vdec, &p);
                long long np;
                if (m->playing && tp < now - 0.1 && h264_peek(m->vdec, &np) && (double)np / 1000000.0 <= now) {
                    m->frames_dropped++;
                    continue;
                }
                /* A second frame can be ready to decode even when there
                   is no second decoded picture in the reorder buffer. */
                if (!skipped_late && m->playing && !m->seek_picture && tp < now - 0.12 &&
                    s->video_hint && s->video_hint->next && s->video_hint->next->dts < now - 0.04) {
                    skipped_late = 1;
                    m->frames_dropped++;
                    continue;
                }
                if (m->on_picture) m->on_picture(m->on_ctx, &p);
                replay_keep(m, &p);
                if (!media_convert(m, &p)) { m->frames_dropped++; return 0; }
                m->seek_picture = 0;
                m->frames_shown++;
                return 1;
            }
            if (h264_room(m->vdec) <= 0) return 0;
            media_sample *x = s->video_hint;
            if (!x || x->dts >= m->vnext) x = s->head;
            while (x && (x->kind != MP4_VIDEO || x->dts < m->vnext)) x = x->next;   /* vnext is just past the last one fed */
            if (m->need_key) {
                /* Back to the last picture that needs no other at or before
                   the position. */
                media_sample *key = 0;
                for (media_sample *y = s->head; y; y = y->next) {
                    if (y->kind != MP4_VIDEO) continue;
                    if (y->key && y->pts <= m->position + 0.001) key = y;
                    if (y->pts > m->position + 0.001 && key) break;
                }
                if (!key) key = s->head;
                while (key && (!key->key || key->kind != MP4_VIDEO)) key = key->next;
                x = key;
                if (!x) return 0;
                /* The configuration travels with this keyframe. */
            }
            if (!x) {
                /* Nothing more to feed: at the end of the stream, what the
                   decoder still holds for reordering comes out. */
                if (m->eos && !m->flushed) { h264_flush(m->vdec); m->flushed = 1; continue; }
                return 0;
            }
            /* Protect seeks, the final picture and frame inspection.
               A dropped picture must not take a later reference with it. */
            if (m->playing && !m->seek_picture && !m->need_key && !m->on_picture &&
                x->pts < now - 0.12 && x->next && x->next->kind == MP4_VIDEO &&
                x->next->dts <= now && media_disposable(x)) {
                m->frames_dropped++;
                s->video_hint = x;
                m->vnext = x->dts + 0.0005;
                continue;
            }
            media_configure_video(m, x, m->need_key);
            m->need_key = 0;
            s->video_hint = x;
            m->vdec->next_pts = (long long)(x->pts * 1000000.0);
            /* Length-prefixed NAL units. */
            int nl = x->nal_len, at = 0;
            while (nl >= 1 && nl <= 4 && x->len - at >= nl) {
                u32 len = 0;
                for (int i = 0; i < nl; i++) len = (len << 8) | x->data[at + i];
                at += nl;
                if (!len || len > (u32)(x->len - at)) break;
                h264_nal(m->vdec, x->data + at, len);
                at += len;
            }
            m->vnext = x->dts + 0.0005;
        }
        return 0;
    }
    return 0;
}

/* Once a pass of the browser's loop: sound fed, the position moved on,
   pictures made, samples long played let go. Returns whether a frame is new. */
static int media_step(media_t *m) {
    /* Decode from the previous keyframe before restarting sound. Otherwise
       the clock keeps running away from the requested still during a seek.
       Bound the work and fall back if the video track stops advancing. */
    if (m->seek_picture && m->playing && m->vdec && m->seek_passes < 32) {
        double before = m->vnext;
        m->playing = 0;
        int picture = media_video_step(m);
        m->playing = 1;
        m->clock_at = media_seconds(m);
        m->clock_pos = m->position;
        m->seek_passes++;
        if (picture || before != m->vnext) return picture;
        m->seek_passes = 32;
    }
    media_sound_step(m);
    int fresh = media_video_step(m);
    if (m->playing) {
        double now = media_clock(m);
        if (now > m->position) m->position = now;
        if (m->duration == m->duration && m->position >= m->duration - 0.02) {
            media_note_played(m, m->duration);
            m->ended = 1;
            m->playing = 0;
            m->position = m->duration;           /* the end is where it stops */
        }
        for (int k = 0; k < MEDIA_SOURCES; k++) {
            media_source *s = &m->src[k];
            while (s->head && s->head->pts + s->head->dur < m->position - MEDIA_KEEP) {
                media_sample *x = s->head;
                s->head = x->next;
                if (!s->head) { s->tail = 0; s->tail_interval = 0; }
                s->ranges_valid = 0;
                if (s->audio_hint == x) s->audio_hint = 0;
                if (s->video_hint == x) s->video_hint = 0;
                free(x);
                s->count--;
            }
        }
    }
    return fresh;
}
