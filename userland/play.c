/* A player for live streams: a Twitch channel, or any HLS stream.
 *
 *   play twitch:<channel>         what the channel is broadcasting now
 *   play https://.../index.m3u8   any HLS stream of H.264 and AAC, in MPEG-TS
 *                                 or fragmented MP4
 *
 * The browser starts it from a live channel's page. A program of its own,
 * so the waiting a stream does -- for the next segment, for room in the
 * sound buffer -- never holds up a page.
 *
 * For Twitch the stream is found the way Twitch's own page finds it: an
 * access token from its API (sites.h, twitch_ask, which also learns the
 * Client-Id again if Twitch changes it), then the channel's master playlist
 * from usher with that token, then a rendition's media playlist, read again
 * every couple of seconds for the segments it adds. Each segment is an MPEG
 * transport stream (ts.h), or -- when the playlist names an initialisation
 * segment (EXT-X-MAP), as Twitch's do for some channels now -- fragmented
 * MP4 (mp4.h), whose pictures come as length-prefixed units, made Annex B
 * for the decoder with the parameter sets put before each that needs no
 * other, and whose sound comes as bare AAC frames, decoded with what the
 * initialisation segment said of them. Its AAC frames (aac.h) are decoded at once into a
 * queue of samples, handed to the sound card as fast as it has room, at the
 * card's rate. Its H.264 access units (h264.h) are kept and decoded only as
 * the picture needs them, and each frame is shown when the sound reaches
 * its time: the clock is the sample being heard, worked out from what is
 * queued here and in the card. A frame already late is passed over.
 *
 * The rendition starts at the smallest with a picture and moves up while
 * decoding takes well under the time it covers, down when it does not keep
 * up; Twitch's renditions are cut at the same moments, each piece starting
 * with a picture that needs no other, so a change is clean.
 *
 * Starting a little behind the live edge (the last two segments) gives the
 * queue something to play while the next segment is fetched; a stream that
 * falls further behind than the playlist reaches starts again at its end. A
 * finished stream (a playlist that says it has ended) plays from its start.
 *
 * Started where there is no desktop (the kernel shell on a machine without
 * a screen) it plays without a window, says how it is going on the console,
 * and leaves when the stream ends.
 */
#include "zelr.h"
#include "alloc.h"
#include "ui.h"
#include "web.h"
#include "fetch.h"
#include "sites.h"
#include "hls.h"
#include "ts.h"
#include "mp4.h"
#include "aac.h"
#include "h264.h"

#define QUEUE_FRAMES (48000 * 20)        /* twenty seconds at 48 kHz */
#define SEGMENT_MAX  (8 << 20)
#define BAR 40                           /* the status line under the picture */
#define AHEAD_MS 6000                    /* how much to have fetched ahead */

static char status[160] = "starting";
static char title[96] = "";
static int dirty = 1;
static hls_playlist list;
static long long next_seq = -1;
static int paused, muted, volume = 100, playing, live_request, requested = -1;
static int ahead_ms, position_ms;
static long long video_base = -1;
static int video_tick, pause_tick;
static int video_done;
static u64 written_frames;

static void say(const char *s) {
    if (!w_same(status, s)) { w_copy(status, sizeof(status), s, sizeof(status)); dirty = 1; }
    puts("play: ");
    puts(s);
    putc('\n');
}

/* --- the sound out ---------------------------------------------------------------------- */

static short *queue;                     /* interleaved stereo at the stream's rate */
static int qhead, qlen;                  /* frames */
static int stream_rate = 48000;
static int dev_rate, dev_chans, have_sound;
static u32 step, frac;                   /* stream frames an output frame moves, 16.16 */
static long long audio_end = -1;         /* the time (90 kHz) at the end of what is queued */

static void queue_put(const short *pcm, int frames, int chans) {
    for (int i = 0; i < frames; i++) {
        if (qlen >= QUEUE_FRAMES) return;          /* full: the newest is lost, not the oldest */
        int at = (qhead + qlen) % QUEUE_FRAMES;
        short l = pcm[i * chans], r = chans > 1 ? pcm[i * chans + 1] : l;
        queue[at * 2] = l;
        queue[at * 2 + 1] = r;
        qlen++;
    }
}

/* What the card has room for, from the queue, at the card's rate. */
static int drain_tick = -1;
static void feed(void) {
    zelr_sound snd;
    if (sound_info(&snd)!=0 || !snd.present || !snd.rate) {
        if (have_sound) { have_sound=0; drain_tick=-1; dirty=1; }
        return;
    }
    int channels=snd.channels==1 ? 1 : 2;
    if (!have_sound || dev_rate!=(int)snd.rate || channels!=dev_chans) {
        dev_rate=snd.rate;
        dev_chans=channels;
        have_sound=dirty=1;
        step=(u32)(((u64)stream_rate<<16)/dev_rate);
    }
    int room = (int)snd.room;
    /* Bound control latency without clearing another program's sound. */
    int limit = dev_rate / 3 - (int)snd.queued;
    if (room > limit) room = limit;
    static short out[4096 * 2];
    while (room > 64 && qlen > 2) {
        int made = 0, saved_head = qhead, saved_len = qlen;
        u32 saved_frac = frac;
        int want = room < 4096 ? room : 4096;
        while (made < want && qlen > 2) {
            int i0 = qhead, i1 = (qhead + 1) % QUEUE_FRAMES;
            int f = (int)(frac & 0xFFFF);
            for (int c = 0; c < dev_chans; c++) {
                int cc = c < 2 ? c : 1;
                int a = queue[i0 * 2 + cc], b = queue[i1 * 2 + cc];
                int sample = a + (int)(((long long)(b-a) * f) >> 16);
                out[made * dev_chans + c] = muted ? 0 : (short)(sample * volume / 100);
            }
            made++;
            frac += step;
            while (frac >= 0x10000 && qlen) { frac -= 0x10000; qhead = (qhead + 1) % QUEUE_FRAMES; qlen--; }
            if (!qlen) frac = 0;
        }
        if (!made) break;
        int wrote = sound_write(out, made);
        if (wrote < 0) wrote = 0;
        written_frames += wrote;
        if (wrote < made) {
            /* The sound device may have accepted just part of the block.
               Put back everything else, including the resampler phase. */
            u64 phase = saved_frac + (u64)step * wrote;
            int used = (int)(phase >> 16);
            if (used > saved_len) used = saved_len;
            qhead = (saved_head + used) % QUEUE_FRAMES;
            qlen = saved_len - used;
            frac = qlen ? (u32)phase & 65535 : 0;
            break;
        }
        room -= made;
    }
}

/* Without a sound card the queue is let go at the rate it would be heard,
   so the picture still has a clock to keep to. */
static void drain(void) {
    if (have_sound) return;
    int now = ticks();
    if (drain_tick < 0) drain_tick = now;
    int frames = (int)((long long)(now - drain_tick) * stream_rate / 100);
    if (frames <= 0) return;
    drain_tick += (int)((long long)frames * 100 / stream_rate);
    if (frames > qlen) frames = qlen;
    qhead = (qhead + frames) % QUEUE_FRAMES;
    qlen -= frames;
}

/* The time of the sample being heard now, or -1 before there is sound. */
static long long heard_now(void) {
    if (audio_end < 0 || !stream_rate)
        return video_base < 0 ? -1 : video_base + (long long)(ticks()-video_tick)*900;
    long long behind = (long long)qlen * 90000 / stream_rate;
    if (have_sound) {
        zelr_sound snd;
        if (sound_info(&snd) == 0 && dev_rate) behind += (long long)snd.queued * 90000 / dev_rate;
    }
    return audio_end - behind;
}

/* --- the picture ------------------------------------------------------------------------- */

typedef struct au { struct au *next; long long pts; int n; u8 data[]; } au;
static au *au_head, *au_tail;
static int au_count,au_bytes;
static h264_dec vdec;
static int have_video, video_w, video_h;
static int shown, dropped, decode_ticks;
static long long decoded_span;           /* the time the decoded units cover, 90 kHz */
static long long last_au_pts = -1;
static int video_failed;

static void au_put(long long pts, const u8 *p, int n) {
    if (pts < 0) pts = last_au_pts < 0 ? 0 : last_au_pts + 3000;
    if (video_base < 0) { video_base = pts; video_tick = ticks(); }
    if (n<=0 || n>32*1024*1024-au_bytes || au_count>=2000) return;                   /* a stream far ahead of what is shown */
    au *a = (au *)malloc(sizeof(au) + (u64)n);
    if (!a) return;
    a->next = 0;
    a->pts = pts;
    a->n = n;
    memcpy(a->data,p,(u64)n);
    if (au_tail) au_tail->next = a; else au_head = a;
    au_tail = a;
    au_count++;
    au_bytes+=n;
}

static void au_clear(void) {
    while (au_head) { au *a = au_head; au_head = a->next; free(a); }
    au_tail = 0;
    au_count = au_bytes = 0;
}

/* Whether the YUV is BT.709 (HD) or BT.601, as the stream says or its size
   suggests, and limited or full range: the multipliers, times 256. */
static void colour_terms(const h264_picture *p, int *cy, int *yo, int *rv, int *gu, int *gv, int *bu) {
    int hd = p->matrix == 1 || (p->matrix != 5 && p->matrix != 6 && p->height > 576);
    int full = p->full_range;
    *cy = full ? 256 : 298;
    *yo = full ? 0 : 16;
    if (hd) { *rv = full ? 403 : 459; *gu = full ? 48 : 55; *gv = full ? 120 : 136; *bu = full ? 475 : 541; }
    else    { *rv = full ? 359 : 409; *gu = full ? 88 : 100; *gv = full ? 183 : 208; *bu = full ? 454 : 516; }
}

static inline u32 clip8(int v) { return (u32)(v < 0 ? 0 : v > 255 ? 255 : v); }

static int boxed_w = -1, boxed_h = -1, boxed_ww = -1, boxed_wh = -1;

/* A frame into the window's picture area, scaled to fit and centred, the
   rest black. */
static void blit(int win, const h264_picture *p) {
    int w = win_width(win), h = win_height(win) - BAR;
    u32 *px = win_surface(win);
    if (!px || w <= 0 || h <= 0 || p->width <= 0 || p->height <= 0) return;
    int dw = w, dh = (int)((long long)p->height * w / p->width);
    if (dh > h) { dh = h; dw = (int)((long long)p->width * h / p->height); }
    if (dw < 1 || dh < 1) return;
    int ox = (w - dw) / 2, oy = (h - dh) / 2;
    if (boxed_w != dw || boxed_h != dh || boxed_ww != w || boxed_wh != h) {
        for (int i = 0; i < w * h; i++) px[i] = 0;
        boxed_w = dw; boxed_h = dh; boxed_ww = w; boxed_wh = h;
    }
    int cy, yo, rv, gu, gv, bu;
    colour_terms(p, &cy, &yo, &rv, &gu, &gv, &bu);
    static int xmap[4096];
    for (int x = 0; x < dw && x < 4096; x++) xmap[x] = (int)((long long)x * p->width / dw);
    int previous=-1;
    for (int y = 0; y < dh; y++) {
        int sy = (int)((long long)y * p->height / dh);
        if (sy==previous) {
            u32 *line=px+(oy+y)*w+ox;
            memcpy(line,line-w,(u64)dw*4);
            continue;
        }
        previous=sy;
        const u8 *ly = p->y + sy * p->stride_y;
        const u8 *lu = p->cb + (sy >> 1) * p->stride_c, *lv = p->cr + (sy >> 1) * p->stride_c;
        u32 *out = px + (oy + y) * w + ox;
        for (int x = 0; x < dw; x++) {
            int sx = x < 4096 ? xmap[x] : (int)((long long)x * p->width / dw);
            int c = (ly[sx] - yo) * cy, d = lu[sx >> 1] - 128, e = lv[sx >> 1] - 128;
            out[x] = clip8((c + rv * e + 128) >> 8) << 16 | clip8((c - gu * d - gv * e + 128) >> 8) << 8 |
                     clip8((c + bu * d + 128) >> 8);
        }
    }
}

/* Shows the frame that is due, if the sound has reached it; decodes what
   is needed to have one due. Returns whether the window changed. */
static int video_step(int win) {
    if (video_failed) { au_clear(); return 0; }
    if (!have_video) return 0;
    long long now = heard_now();
    for (int guard = 0; guard < 16; guard++) {
        long long pts;
        if (!h264_peek(&vdec, &pts)) {
            if (!au_head || h264_room(&vdec) <= 0) return 0;
            au *a = au_head;
            au_head = a->next;
            if (!au_head) au_tail = 0;
            au_count--;
            au_bytes-=a->n;
            int t0 = ticks();
            if (h264_decode_au(&vdec, a->data, a->n, a->pts) < 0 && vdec.errors > 50 && !vdec.frames_decoded) {
                video_failed = 1;
                say(vdec.why);
            }
            decode_ticks += ticks() - t0;
            if (last_au_pts >= 0 && a->pts > last_au_pts && a->pts - last_au_pts < 90000) decoded_span += a->pts - last_au_pts;
            last_au_pts = a->pts;
            free(a);
            continue;
        }
        if (!video_done && (now < 0 || pts > now + 900)) return 0;      /* not its time yet */
        h264_picture p;
        h264_frame(&vdec, &p);
        if (pts < now - 9000 && h264_peek(&vdec, &pts) && pts <= now) {   /* late, and another is due: pass it */
            dropped++;
            continue;
        }
        if (win >= 0) blit(win, &p);
        if (p.width != video_w || p.height != video_h) { video_w = p.width; video_h = p.height; dirty = 1; }
        shown++;
        return 1;
    }
    return 0;
}

/* --- the stream in --------------------------------------------------------------------- */

static aac_dec dec;
static int dec_open;
static int frames_decoded, frames_bad;

/* Different renditions and inserted breaks can use different AAC
   formats. Keep the existing queue in one timebase until the next seek.
   Convert new frames to that rate before appending behind older PCM. */
static int input_rate, input_phase;
static int prepare_audio(int sfi, int channels) {
    if (dec_open && dec.rate_idx==aac_rate_row(sfi) && dec.channels==channels) return 1;
    dec_open=aac_open(&dec,sfi,channels);
    if (!dec_open) return 0;
    input_rate=AAC_RATES[dec.rate_idx].rate;
    input_phase=0;
    if (audio_end<0 && !qlen) stream_rate=input_rate;
    step=(u32)(((u64)stream_rate<<16)/(dev_rate ? dev_rate : stream_rate));
    return 1;
}

static void append_audio(const short *pcm) {
    if (stream_rate==input_rate) {
        queue_put(pcm,1024,dec.channels);
        return;
    }
    int channels=dec.channels;
    while (input_phase<1024*stream_rate) {
        int i=input_phase/stream_rate, w=input_phase%stream_rate;
        int next=i==1023 ? i : i+1;
        short pair[2];
        for (int k=0;k<2;k++) {
            int c=k<channels ? k : 0;
            int a=pcm[i*channels+c], b=pcm[next*channels+c];
            pair[k]=(short)(a+(long long)(b-a)*w/stream_rate);
        }
        queue_put(pair,1,2);
        input_phase+=input_rate;
    }
    input_phase-=1024*stream_rate;
}

/* A discontinuity may restart timestamps at zero. Join the next
   interval to the end of the buffered audio and retain the A/V offset. */
static long long pts_offset, join_at=-1;
static long long stream_pts(long long pts) {
    if (pts<0) return pts;
    if (join_at>=0) {
        pts_offset=join_at-pts;
        join_at=-1;
    }
    return pts+pts_offset;
}

static void on_pes(void *ctx, int type, long long pts, const u8 *p, int n) {
    (void)ctx;
    if (type==TS_H264 || type==TS_AAC) pts=stream_pts(pts);
    if (type == TS_H264) {
        have_video = 1;
        au_put(pts, p, n);
        return;
    }
    if (type != TS_AAC) return;
    static short pcm[1024 * AAC_MAX_CH];
    int at = 0, made = 0;
    while (at + 7 <= n) {
        aac_adts h;
        if (!aac_adts_read(p + at, n - at, &h) || at + h.frame_len > n) break;
        if (!prepare_audio(h.sfi,h.channels)) { frames_bad++; return; }
        if (aac_decode(&dec, p + at + h.header_len, h.frame_len - h.header_len, pcm) == 1024) {
            append_audio(pcm);
            frames_decoded++;
            made++;
        } else {
            frames_bad++;
        }
        at += h.frame_len;
    }
    /* The time at the end of the queue: from the packet's own when it has
       one, so the clock keeps to the stream's even across a lost piece. */
    if (made && input_rate) {
        long long dur = (long long)made * 1024 * 90000 / input_rate;
        audio_end = pts >= 0 ? pts + dur : (audio_end >= 0 ? audio_end + dur : -1);
    }
}

static char *segbuf, *textbuf;

/* --- fragmented MP4 -------------------------------------------------------------------- */

static mp4_init minit;                   /* the initialisation segment last read */
static char minit_from[HLS_URI];         /* and where it came from */
static int minit_ok;
static u8 *annexb;                       /* one access unit made Annex B */
#define ANNEXB_MAX (4 << 20)

/* A sample of a fragmented segment: a picture's units made Annex B and kept
   as a transport stream's would be, or a frame of sound decoded. Times are
   in the track's timescale, made the transport stream's 90 kHz. */
static void on_sample(void *ctx, const mp4_track *t, long long dts, long long pts, long long dur,
                      int key, const u8 *data, int len) {
    (void)ctx; (void)dts; (void)dur;
    long long p90 = t->timescale ? pts * 90000 / (long long)t->timescale : 0;
    if (t->kind==MP4_VIDEO || t->kind==MP4_AUDIO) p90=stream_pts(p90);
    if (t->kind == MP4_VIDEO) {
        if (!annexb) annexb = (u8 *)malloc(ANNEXB_MAX);
        if (!annexb) return;
        int n = 0, nl = t->nal_len ? t->nal_len : 4, at = 0;
        /* Its parameter sets before a picture that needs no other: a change
           of rendition brings new ones, and the decoder starts there. */
        if (key && t->params_n && t->params_n < ANNEXB_MAX)
            for (int i = 0; i < t->params_n; i++) annexb[n++] = t->params[i];
        while (at + nl <= len) {
            u32 ul = 0;
            for (int i = 0; i < nl; i++) ul = (ul << 8) | data[at + i];
            at += nl;
            if (!ul || ul>(u32)(len-at) || n>ANNEXB_MAX-4 || ul>(u32)(ANNEXB_MAX-n-4)) return;
            annexb[n++] = 0; annexb[n++] = 0; annexb[n++] = 0; annexb[n++] = 1;
            for (u32 i = 0; i < ul; i++) annexb[n++] = data[at + i];
            at += ul;
        }
        if (n) { have_video = 1; au_put(p90, annexb, n); }
        return;
    }
    if (t->kind != MP4_AUDIO) return;
    if (!prepare_audio(t->sfi,t->channels ? t->channels : 2)) { frames_bad++; return; }
    static short pcm[1024 * AAC_MAX_CH];
    if (aac_decode(&dec, data, len, pcm) == 1024) {
        append_audio(pcm);
        frames_decoded++;
        audio_end = p90 + 1024LL * 90000 / input_rate;
    } else {
        frames_bad++;
    }
}

/* The initialisation segment a fragmented stream names, read when it is
   one not read yet: at the start, and at each change of rendition. */
static int take_init(const char *url) {
    if (minit_ok && w_same(url, minit_from)) return 1;
    int st = 0;
    int n = hls_get(url, segbuf, SEGMENT_MAX, &st);
    if (n <= 0 || st != 200) return 0;
    minit_ok = mp4_parse_init((const u8 *)segbuf, n, &minit) > 0;
    if (!minit_ok) { say(minit.why[0] ? minit.why : "the stream's start could not be read"); return 0; }
    w_copy(minit_from, sizeof(minit_from), url, sizeof(minit_from));
    return 1;
}

/* A segment fetched and taken apart; 0 when it could not be had. */
static int take_segment(const char *url, const char *hls_map) {
    int st = 0;
    if (hls_map[0] && !take_init(hls_map)) return 0;
    int n = hls_get(url, segbuf, SEGMENT_MAX, &st);
    if (n <= 0 || st != 200) return 0;
    /* A transport stream starts with its sync byte; anything else under a
       playlist that named an initialisation segment is fragmented MP4. */
    if (hls_map[0] && (u8)segbuf[0] != 0x47) {
        if (mp4_parse_media((const u8 *)segbuf, n, &minit, on_sample, 0) < 0) {
            say(minit.why[0] ? minit.why : "a segment could not be read");
            return 0;
        }
        return 1;
    }
    ts_demux t;
    ts_init(&t, on_pes, 0);
    ts_feed(&t, (const u8 *)segbuf, n);
    ts_flush(&t);
    ts_free(&t);
    return t.nstreams > 0;
}

/* --- finding the stream ---------------------------------------------------------------- */

/* The master playlist's address for a channel, from an access token the way
   Twitch's page asks for one; 0 with a reason said. */
static int twitch_master(const char *login, char *out, int cap) {
    for (const char *p = login; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_')) {
            say("that is not a channel's name");
            return 0;
        }
    static char query[512], buf[65536];
    int n = 0;
    n = wh_add(query, sizeof(query), n, "query{streamPlaybackAccessToken(channelName:\"");
    if (n >= 0) n = wh_add(query, sizeof(query), n, login);
    if (n >= 0) n = wh_add(query, sizeof(query), n, "\", params:{platform:\"web\",playerBackend:\"mediaplayer\",playerType:\"site\"}){value signature}}");
    if (n < 0) return 0;
    response_t r;
    int rc = twitch_ask(query, buf, sizeof(buf), &r);
    if (rc != 200) { say("Twitch did not give an access token"); return 0; }
    int tok = sj_find(r.body, 0, r.len, "streamPlaybackAccessToken");
    if (tok < 0 || r.body[tok] != '{') { say("Twitch gave no access token for that channel"); return 0; }
    static char value[4096], sig[128], ev[12288];
    int end = sj_skip(r.body, tok, r.len);
    int vat = sj_find(r.body, tok, end, "value"), sat = sj_find(r.body, tok, end, "signature");
    if (vat < 0 || sat < 0) { say("Twitch's access token was not as expected"); return 0; }
    sj_str(r.body, vat, end, value, sizeof(value));
    sj_str(r.body, sat, end, sig, sizeof(sig));
    url_escape(value, ev, sizeof(ev));
    n = 0;
    n = wh_add(out, cap, n, "https://usher.ttvnw.net/api/channel/hls/");
    if (n >= 0) n = wh_add(out, cap, n, login);
    if (n >= 0) n = wh_add(out, cap, n, ".m3u8?allow_source=true&allow_audio_only=true&fast_bread=true&player=twitchweb&p=");
    if (n >= 0) n = wh_add_num(out, cap, n, (int)(ticks() % 1000000));
    if (n >= 0) n = wh_add(out, cap, n, "&sig=");
    if (n >= 0) n = wh_add(out, cap, n, sig);
    if (n >= 0) n = wh_add(out, cap, n, "&token=");
    if (n >= 0) n = wh_add(out, cap, n, ev);
    return n >= 0;
}

/* The renditions with a picture, smallest first (by height, then bandwidth);
   Twitch's sound-only one apart. */
static hls_variant variants[16];
static int nvariants, order[16], norder, cur_rung = -1, audio_variant = -1;

static void rank_variants(void) {
    norder = 0;
    for (int i = 0; i < nvariants; i++) {
        if (w_same(variants[i].name, "audio_only") || (variants[i].codecs[0] && !hls_line_has(variants[i].codecs, "avc1"))) {
            if (w_same(variants[i].name, "audio_only")) audio_variant = i;
            continue;
        }
        order[norder++] = i;
    }
    for (int a = 1; a < norder; a++) {
        int x = order[a], b = a - 1;
        while (b >= 0 && (variants[order[b]].height > variants[x].height ||
                          (variants[order[b]].height == variants[x].height && variants[order[b]].bandwidth > variants[x].bandwidth))) {
            order[b + 1] = order[b];
            b--;
        }
        order[b + 1] = x;
    }
}

/* --- the window ------------------------------------------------------------------------ */

/* Nothing more to do but show why: until the window is closed, or at once
   when there is none to show it in. */
static void linger(int win) {
    if (win < 0) exit(1);
    for (;;) {
        win_event ev;
        if (win_poll(win, &ev) && ev.type == WIN_EV_CLOSE) exit(0);
        ui_wait(win);
    }
}

/* The downloaded playlist remains in textbuf. Seeking goes to the start
   of a segment so that the decoder receives an independent picture. */
static int seekable(void) {
    return list.ended && list.count && list.duration_ms > 0;
}

/* Seek only within the playlist we hold. End still refetches the
   current signed playlist to return to live after a long pause. */
static int timeline(void) {
    return list.count && list.duration_ms>0 && (list.ended || (playing && list.count>1));
}

static void reset_pipeline(void) {
    au_clear();
    h264_close(&vdec);
    h264_open(&vdec);
    dec_open = qhead = qlen = frac = 0;
    written_frames = frames_decoded = 0;
    video_base = audio_end = last_au_pts = join_at = -1;
    pts_offset=0;
    decode_ticks = decoded_span = video_failed = video_done = frames_bad = 0;
    drain_tick = -1;
    ahead_ms = 0;
    paused = 0;
    playing = dirty = 1;
}

static void restart_at(int index) {
    reset_pipeline();
    next_seq = list.first + index;
    position_ms = list.segs[index].start_ms;
    puts("play: seek to segment ");
    putn(index);
    putc('\n');
}

static void control(int key) {
    if (key == ' ' || key == 'k' || key == 'K') {
        if (!playing && seekable()) requested = 0;
        else if (playing) {
            paused = !paused;
            if (paused) pause_tick = ticks();
            else {
                if (video_base >= 0) video_tick += ticks()-pause_tick;
                drain_tick = -1;
            }
            say(paused ? "paused" : "playing");
        }
    } else if (key == 'm' || key == 'M') {
        muted = !muted;
        puts(muted ? "play: muted\n" : "play: unmuted\n");
    } else if (key == KEY_UP || key == '+' || key == KEY_DOWN || key == '-') {
        volume += key == KEY_UP || key == '+' ? 10 : -10;
        if (volume > 100) volume = 100;
        if (volume < 0) volume = 0;
        muted = 0;
    } else if (key == KEY_END && playing && !list.ended) {
        live_request = 1;
    } else if (timeline()) {
        int at = requested >= 0 ? requested : hls_at(&list, position_ms);
        if ((key == KEY_RIGHT || key=='l' || key=='L') && at+1 < list.count) requested = at+1;
        else if (key == KEY_LEFT || key=='j' || key=='J') requested = at > 0 ? at-1 : 0;
        else if (key == KEY_HOME) requested = 0;
        else if (key == KEY_END) requested = list.count-1;
        else if (key >= '0' && key <= '9')
            requested = hls_at(&list, (long long)list.duration_ms*(key-'0')/10);
    }
    dirty = 1;
}

#define TRACK_X 238
static void click_bar(int x, int width) {
    if (x >= 6 && x < 76) control(' ');
    else if (x >= 80 && x < 158) control('m');
    else if (x >= 162 && x < 194) control('-');
    else if (x >= 198 && x < 230) control('+');
    else if (width >= TRACK_X+96 && !list.ended && x >= TRACK_X && x < TRACK_X+80)
        control(KEY_END);
    else {
        int start=list.ended ? TRACK_X : TRACK_X+88;
        if (width>=start+96 && x>=start && x<width-8 && timeline())
            requested=hls_at(&list,(long long)(x-start)*list.duration_ms/(width-8-start));
    }
}

static void button(surface *s, const ui_theme *t, int x, int w, const char *label) {
    if (x+w > s->w) return;
    int y = s->h-BAR+5;
    rect(s, x, y, w, BAR-10, t->raised);
    face_draw(s, x+6, y+6, label, t->fg, UI_FACE_BODY);
}

static int clock_label(char *line, int n, int ms) {
    int seconds = ms/1000;
    n = wh_add_num(line, 96, n, seconds/60);
    n = wh_add(line, 96, n, seconds%60 < 10 ? ":0" : ":");
    return wh_add_num(line, 96, n, seconds%60);
}

static void draw_bar(int win) {
    int w = win_width(win), h = win_height(win);
    u32 *px = win_surface(win);
    if (!px || w <= 0 || h < BAR) return;
    surface s = { px, w, h };
    ui_theme t = ui_load_theme();
    if (!shown) {
        fill(&s, t.bg);
        boxed_w = -1;
        face_draw(&s, UI_PAD * 2, UI_PAD * 2, title, t.fg, UI_FACE_HEAD);
        face_draw(&s, UI_PAD * 2, UI_PAD * 2 + 34, status, t.dim, UI_FACE_BODY);
    }
    rect(&s, 0, h-BAR, w, BAR, t.panel);
    if (!playing && !seekable()) {
        face_draw(&s, 8, h-BAR+10, status, t.dim, UI_FACE_BODY);
        return;
    }
    button(&s, &t, 6, 70, !playing ? "Replay" : paused ? "Play" : "Pause");
    button(&s, &t, 80, 78, muted ? "Unmute" : "Mute");
    button(&s, &t, 162, 32, "-");
    button(&s, &t, 198, 32, "+");
    if (w < TRACK_X+96) return;
    char line[96];
    int n = wh_add_num(line, sizeof(line), 0, muted ? 0 : volume);
    n = wh_add(line, sizeof(line), n, "%   ");
    if (seekable()) {
        n = clock_label(line, n, position_ms);
        n = wh_add(line, sizeof(line), n, " / ");
        n = clock_label(line, n, list.duration_ms);
        int span = w-TRACK_X-8;
        int progress = (int)((long long)span*position_ms/list.duration_ms);
        rect(&s, TRACK_X, h-10, span, 5, t.stroke);
        rect(&s, TRACK_X, h-10, progress, 5, t.accent);
    } else if (!list.ended) {
        button(&s, &t, TRACK_X, 80, "Go live");
        if (w < TRACK_X+152) return;
        if (timeline() && w>=TRACK_X+184) {
            int start=TRACK_X+88, span=w-start-8;
            int at=position_ms>list.duration_ms ? list.duration_ms : position_ms;
            rect(&s,start,h-10,span,5,t.stroke);
            rect(&s,start,h-10,(int)((long long)span*at/list.duration_ms),5,t.accent);
            n=wh_add(line,sizeof line,n,"Live  -");
            n=clock_label(line,n,list.duration_ms-at);
        }
    }
    if (w >= 560) {
        n = wh_add(line, sizeof(line), n, "   ");
        if (!have_sound) n = wh_add(line, sizeof(line), n, "No audio device");
        else if (paused) n = wh_add(line, sizeof(line), n, "Paused");
        else {
            n = wh_add_num(line, sizeof(line), n, ahead_ms/1000);
            n = wh_add(line, sizeof(line), n, " s ahead");
        }
    }
    if (n >= 0) face_draw(&s, list.ended ? TRACK_X : TRACK_X+88, h-BAR+4, line, t.fg, UI_FACE_BODY);
}

static void poll_controls(int win) {
    win_event ev;
    while (win >= 0 && win_poll(win, &ev)==1) {
        if (ev.type == WIN_EV_CLOSE) { hls_drop_all(); exit(0); }
        if (ev.type == WIN_EV_RESIZE) { boxed_w = -1; dirty = 1; }
        if (ev.type == WIN_EV_KEY) control(KEY_CODE(ev.key));
        if (ev.type == WIN_EV_MOUSE && (ev.buttons & WIN_BTN_DOWN) &&
            (ev.buttons & WIN_BTN_LEFT) && ev.y >= win_height(win)-BAR)
            click_bar(ev.x, win_width(win));
    }
}

/* hls_read uses this between small socket waits. Never re-enter a fetch
   or replace the playlist while the parser has pointers into it. */
static int stream_win=-1, reading_segment, service_tick=-1;
static int service_stream(void) {
    int now=ticks();
    if (now==service_tick) return 1;
    service_tick=now;
    int win=stream_win;
    if (reading_segment) {
        poll_controls(win);
        if (requested>=0 || live_request) return 0;
    }
    if (!playing) return 1;
    int frame=0;
    if (!paused) {
        feed();
        drain();
        frame=video_step(win);
    }
    if (win>=0 && (frame || dirty)) {
        if (dirty) { draw_bar(win); dirty=0; }
        win_commit(win);
    }
    return 1;
}

int main(int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "";
    int win = win_create("Player", 640, 360 + BAR);
    if (win >= 0) win_allow_resize(win);
    queue = (short *)malloc((u64)QUEUE_FRAMES * 4);
    segbuf = (char *)malloc(SEGMENT_MAX);
    textbuf = (char *)malloc(1 << 20);
    if (!queue || !segbuf || !textbuf) { say("not enough memory for a stream"); exit(1); }
    h264_open(&vdec);

    zelr_sound snd;
    if (sound_info(&snd) == 0 && snd.present) {
        have_sound = 1;
        dev_rate = (int)snd.rate;
        dev_chans = (int)snd.channels > 2 ? 2 : (int)snd.channels;
        if (dev_chans < 1) dev_chans = 2;
    } else {
        say("this machine has no sound hardware; the stream is shown but not heard");
    }
    step = 0x10000;

    static char master[HLS_URI];
    if (w_starts_fold(what, "twitch:")) {
        int k = 0;
        for (const char *p = "Twitch: "; *p; p++) title[k++] = *p;
        for (const char *p = what + 7; *p && k < (int)sizeof(title) - 1; p++) title[k++] = *p;
        title[k] = 0;
        if (win >= 0) { draw_bar(win); win_commit(win); }
        say("asking Twitch for the stream");
        if (!twitch_master(what + 7, master, sizeof(master))) {
            if (win >= 0) { draw_bar(win); win_commit(win); }
            linger(win);
        }
    } else if (w_starts_fold(what, "http://") || w_starts_fold(what, "https://")) {
        w_copy(master, sizeof(master), what, sizeof(master));
        w_copy(title, sizeof(title), what, sizeof(title));
    } else {
        w_copy(title, sizeof(title), "Player", sizeof(title));
        say("give it twitch:<channel> or the address of a playlist");
        if (win >= 0) { draw_bar(win); win_commit(win); }
        linger(win);
    }

    int fails = 0, retry_at = 0;
    int last_list = -1000, last_draw = 0;

    /* The master playlist, or a media one given directly, which is then
       already read: a finished one is never asked for twice. */
    static char media[HLS_URI], playlist_base[HLS_URI];
    int st = 0;
    int n = hls_fetch(master, textbuf, (1 << 20) - 1, &st, playlist_base);
    if (n > 0 && st == 200) {
        textbuf[n] = 0;
        nvariants = hls_master(playlist_base, textbuf, n, variants, 16);
        if (nvariants > 0) {
            rank_variants();
            int k = norder ? order[0] : audio_variant >= 0 ? audio_variant : 0;
            cur_rung = norder ? 0 : -1;
            w_copy(media, sizeof(media), variants[k].uri, sizeof(media));
        } else {
            w_copy(media, sizeof(media), master, sizeof(media));
            if (!hls_media(&list, textbuf, n)) {
                list.count = 0;
                media[0] = 0;
                say("playlist too large or invalid");
            }
            last_list = ticks();
        }
        if (media[0]) say("playing");
    } else {
        say(st == 404 ? "the channel is not live" : "the stream could not be reached");
    }
    playing = media[0] != 0;
    stream_win=win;
    hls_service=service_stream;
    for (;;) {
        int viewport_w, viewport_h;
        if (win>=0 && !win_begin_frame(win,&viewport_w,&viewport_h)) { hls_drop_all(); return 0; }
        static int old_w,old_h;
        if (win>=0 && (viewport_w!=old_w || viewport_h!=old_h)) {
            old_w=viewport_w; old_h=viewport_h; dirty=1;
        }
        poll_controls(win);
        if (live_request) {
            /* The saved segment numbers can be stale after a long pause.
               Force an immediate refresh and join the newest pair. */
            reset_pipeline();
            list.count = live_request = retry_at = fails = 0;
            requested=-1;
            next_seq = -1;
            last_list = -1000;
            say("returning to live");
        }
        if (requested >= 0 && timeline()) {
            restart_at(requested);
            requested = -1;
            retry_at = fails = 0;
        }

        if (playing && !paused) {
            feed();
            drain();
            if (video_step(win) && win >= 0) {
                if (dirty) { draw_bar(win); dirty = 0; last_draw = ticks(); }
                win_commit(win);
            }
            int queued_ms = stream_rate ? (int)((long long)qlen * 1000 / stream_rate) : 0;
            int card = 0;
            if (have_sound && dev_rate && sound_info(&snd) == 0)
                card = (int)((long long)snd.queued*1000 / dev_rate);
            ahead_ms = queued_ms + card;
            if (audio_end < 0 && au_tail && video_base >= 0) {
                long long gap = au_tail->pts - heard_now();
                if (gap > 0 && gap < 90000LL*3600) ahead_ms = (int)(gap/90);
            }
            if (timeline() && next_seq >= list.first) {
                long long index = next_seq-list.first;
                int end_ms = index < list.count ? list.segs[index].start_ms : list.duration_ms;
                position_ms = end_ms > ahead_ms ? end_ms-ahead_ms : 0;
            }

            /* Every few seconds of picture, whether to change rendition: up
               while decoding takes under a third of the time it covers, down
               when it takes more than four fifths. */
            if (!list.ended && cur_rung >= 0 && decoded_span >= 4 * 90000) {
                int cost = (int)((long long)decode_ticks * 900 * 100 / decoded_span);   /* per cent */
                int to = cur_rung;
                if (cost < 33 && cur_rung + 1 < norder && variants[order[cur_rung + 1]].height <= 1080) to++;
                else if (cost > 80 && cur_rung > 0) to--;
                if (to != cur_rung) {
                    cur_rung = to;
                    w_copy(media, sizeof(media), variants[order[to]].uri, sizeof(media));
                    list.count = 0;
                    last_list = -1000;
                }
                decode_ticks = 0;
                decoded_span = 0;
            }

            /* Segments the playlist listed that are not taken yet. Until they
               are, it is not read again: a finished one never is, so a queue
               that filled before the last of them must still come back for
               it. */
            int left = list.count && next_seq >= list.first && next_seq < list.first+list.count;
            if (!list.ended && !left && ahead_ms < AHEAD_MS && ticks() - last_list >= 100) {
                last_list = ticks();
                int ln = hls_fetch(media, textbuf, (1 << 20) - 1, &st, playlist_base);
                if (ln > 0 && st == 200) {
                    textbuf[ln] = 0;
                    if (!hls_media(&list, textbuf, ln)) {
                        list.count = list.ended = 0;
                        say("playlist too large or invalid");
                    }
                } else {
                    list.count = 0;
                    say("the stream stopped answering");
                }
            }
            if (list.count) {
                long long first = list.first, end = first+list.count;
                if (next_seq < first || next_seq > end)
                    next_seq = list.ended || list.count < 2 ? first : end-2;
            }
            left = list.count && next_seq < list.first+list.count;
            /* Take one segment per pass so controls get a turn between requests. */
            if (left && ahead_ms < AHEAD_MS && ticks() >= retry_at) {
                static char uri[HLS_URI], map_uri[HLS_URI];
                int index = (int)(next_seq-list.first);
                if (list.segs[index].discontinuity) {
                    join_at=audio_end>=0 ? audio_end : au_tail ? au_tail->pts+3000 : -1;
                    dec_open=0;
                }
                int old_bad=frames_bad;
                reading_segment=1;
                int ok=hls_resolve(playlist_base,textbuf,&list,index,uri,map_uri) &&
                       take_segment(uri,map_uri);
                reading_segment=0;
                if (requested>=0 || live_request) continue;
                if (ok) {
                    next_seq++;
                    fails = 0;
                    if (frames_bad>old_bad) say("some of the sound could not be decoded");
                    else if (!w_same(status, "playing")) say("playing");
                } else {
                    say("a segment could not be fetched");
                    retry_at = ticks()+100;
                    if (++fails >= 3) { next_seq++; fails = 0; }
                }
                if (!paused) feed();
                continue;
            }
            /* Wait for the card as well as the software queue. A final
               video frame may have a timestamp beyond the last sample. */
            if (list.ended && !left && qlen <= 2 && !card) {
                if (audio_end >= 0) video_done = 1;
                if (au_head) { sleep_ms(10); continue; }
                h264_flush(&vdec);
                long long pending;
                if (!video_failed && h264_peek(&vdec, &pending)) {
                    if (!video_done && pending > heard_now()+900) { sleep_ms(10); continue; }
                    if (video_step(win) && win >= 0) win_commit(win);
                    continue;
                }
                position_ms = list.duration_ms;
                say("the stream has ended");
                puts("play: AAC blocks ");
                putn(frames_decoded);
                puts(", device frames written ");
                putn(written_frames);
                puts(", rate ");
                putn(dev_rate);
                putc('\n');
                puts("play: shown ");
                putn(shown);
                puts(" frames, passed over ");
                putn(dropped);
                putc('\n');
                playing = 0;
                hls_drop_all();
                au_clear();
                /* Without a window there is nothing to stay for once the card
                   has played what it holds. */
                if (win < 0) exit(0);
            }
        }

        if (win < 0) { if (!playing) exit(1); sleep_ms(10); continue; }
        if (dirty || ticks() - last_draw >= 50) {
            draw_bar(win);
            if (shown && win_height(win)>=BAR) win_commit_rect(win,0,win_height(win)-BAR,win_width(win),BAR);
            else win_commit(win);
            dirty = 0;
            last_draw = ticks();
        }
        /* A picture wants looking at every tick; sound alone every few. */
        ui_due(ticks() + (have_video && playing && !paused ? 1 : 4));
        ui_wait(win);
    }
}
