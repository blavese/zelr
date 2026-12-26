"""Makes userland/mediadata.h: streams the tests already know, put into
fragmented MP4 the way a page's player appends them to a SourceBuffer
(Media Source Extensions): an initialisation segment, then media segments.

  - h264data.h's "main, CABAC, B pictures and reordering" stream, in three
    fragments of ten pictures, with each picture's composition offset from
    its picture order count. mediatest compares what comes out with the
    same checksums of Windows' decoding that h264test uses.
  - aacdata.h's second of tone as AAC in MP4, in two fragments.
  - Files as a page names one for a <video> (not fragmented): the MP4
    Windows' own encoder wrote for that stream, its moov after its media,
    and one made here with the pictures and the tone interleaved, the
    pictures' composition offsets made positive and taken back off by an
    edit list, as encoders write them.

Windows decodes each file made here (Media Foundation, through
tools/mfh264.c), so they are checked by a reader that is not ours before
they are written.

  python tools/genmedia.py
"""
import os
import re
import struct
import subprocess
import sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
OUT = os.path.join(ROOT, "userland", "mediadata.h")
TMP = os.path.join(ROOT, "build", "genmedia")
MF = os.path.join(ROOT, "build", "host", "mfh264.exe")


def header_array(name, header):
    text = open(os.path.join(ROOT, "userland", header), encoding="ascii").read()
    m = re.search(name + r"\[(\d+)\] = \{(.*?)\};", text, re.S)
    return bytes(int(v) for v in re.findall(r"\d+", m.group(2)))


def header_sums(k):
    text = open(os.path.join(ROOT, "userland", "h264data.h"), encoding="ascii").read()
    m = re.search(r"H264D_SUMS_%d\[\d+\] = \{(.*?)\};" % k, text, re.S)
    return [int(v, 16) for v in re.findall(r"0x[0-9a-f]+", m.group(1))]


def box(kind, *parts):
    body = b"".join(parts)
    return struct.pack(">I4s", 8 + len(body), kind) + body


def full(kind, version, flags, *parts):
    return box(kind, struct.pack(">I", (version << 24) | flags), *parts)


class Bits:
    def __init__(self, b):
        self.b, self.i = b, 0

    def u(self, n):
        v = 0
        for _ in range(n):
            v = (v << 1) | ((self.b[self.i >> 3] >> (7 - (self.i & 7))) & 1)
            self.i += 1
        return v

    def ue(self):
        z = 0
        while not self.u(1):
            z += 1
        return (1 << z) - 1 + self.u(z)


def rbsp(nal):
    out, zeros = bytearray(), 0
    for b in nal[1:]:
        if zeros >= 2 and b == 3:
            zeros = 0
            continue
        zeros = zeros + 1 if b == 0 else 0
        out.append(b)
    return bytes(out)


def video_units(stream):
    """SPS, PPS, and each picture's NAL units (length-prefixed) with its place
    in display order, in decoding order."""
    nals = [n for n in re.split(b"\x00\x00\x00\x01|\x00\x00\x01", stream) if n]
    sps = pps = None
    raw, cur = [], bytearray()
    log2_fn = log2_poc = 0
    for nal in nals:
        t = nal[0] & 31
        if t == 7:
            sps = nal
            b = Bits(rbsp(nal))
            b.u(24)
            b.ue()
            log2_fn = b.ue() + 4
            if b.ue() != 0:
                sys.exit("the stream is not picture order type 0")
            log2_poc = b.ue() + 4
            continue
        if t == 8:
            pps = nal
            continue
        if t == 9:
            continue
        cur += struct.pack(">I", len(nal)) + nal
        if t in (1, 5):
            b = Bits(rbsp(nal))
            b.ue()
            b.ue()
            b.ue()
            b.u(log2_fn)
            if t == 5:
                b.ue()
            raw.append((t == 5, b.u(log2_poc), bytes(cur)))
            cur = bytearray()
    pocs = sorted(set(p for _, p, _ in raw))
    step = min((b - a for a, b in zip(pocs, pocs[1:])), default=1)
    units, gop_start, shown_before = [], 0, 0
    for idr, poc, au in raw:
        if idr:
            gop_start = shown_before
        idx = gop_start + poc // step
        units.append((idr, idx, au))
        shown_before = max(shown_before, idx + 1)
    return sps, pps, units


def sps_size(sps):
    b = Bits(rbsp(sps))
    profile = b.u(8)
    b.u(16)
    b.ue()
    if profile in (100, 110, 122, 244, 44, 83, 86, 118, 128):
        sys.exit("a High profile SPS: not needed here")
    b.ue()
    if b.ue() == 0:
        b.ue()
    b.ue()
    b.u(1)
    w = (b.ue() + 1) * 16
    h = (b.ue() + 1) * 16
    return w, h


def init_segment(track_id, timescale, handler, sample_entry, width=0, height=0):
    mvhd = full(b"mvhd", 0, 0, struct.pack(">IIII", 0, 0, 1000, 0), struct.pack(">IH", 0x00010000, 0x0100),
                b"\0" * 10, struct.pack(">9I", 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000), b"\0" * 24,
                struct.pack(">I", track_id + 1))
    tkhd = full(b"tkhd", 0, 7, struct.pack(">IIIII", 0, 0, track_id, 0, 0), b"\0" * 8,
                struct.pack(">hhhh", 0, 0, 0x0100 if handler == b"soun" else 0, 0),
                struct.pack(">9I", 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000),
                struct.pack(">II", width << 16, height << 16))
    mdhd = full(b"mdhd", 0, 0, struct.pack(">IIII", 0, 0, timescale, 0), struct.pack(">HH", 0x55C4, 0))
    hdlr = full(b"hdlr", 0, 0, struct.pack(">I4s", 0, handler), b"\0" * 12, b"zelr\0")
    media_header = full(b"vmhd", 0, 1, b"\0" * 8) if handler == b"vide" else full(b"smhd", 0, 0, b"\0" * 4)
    dinf = box(b"dinf", full(b"dref", 0, 0, struct.pack(">I", 1), full(b"url ", 0, 1)))
    stbl = box(b"stbl", full(b"stsd", 0, 0, struct.pack(">I", 1), sample_entry),
               full(b"stts", 0, 0, struct.pack(">I", 0)), full(b"stsc", 0, 0, struct.pack(">I", 0)),
               full(b"stsz", 0, 0, struct.pack(">II", 0, 0)), full(b"stco", 0, 0, struct.pack(">I", 0)))
    minf = box(b"minf", media_header, dinf, stbl)
    trak = box(b"trak", tkhd, box(b"mdia", mdhd, hdlr, minf))
    mvex = box(b"mvex", full(b"trex", 0, 0, struct.pack(">IIIII", track_id, 1, 0, 0, 0)))
    ftyp = box(b"ftyp", b"iso5", struct.pack(">I", 0), b"iso5iso6mp41")
    return ftyp + box(b"moov", mvhd, trak, mvex)


def fragment(seq, track_id, base_dts, samples):
    """samples: (duration, size, flags, composition offset, data)."""
    def build(data_offset):
        entries = b"".join(struct.pack(">IIIi", d, s, f, c) for d, s, f, c, _ in samples)
        trun = full(b"trun", 1, 0x000F01, struct.pack(">Ii", len(samples), data_offset), entries)
        traf = box(b"traf", full(b"tfhd", 0, 0x020000, struct.pack(">I", track_id)),
                   full(b"tfdt", 1, 0, struct.pack(">Q", base_dts)), trun)
        return box(b"moof", full(b"mfhd", 0, 0, struct.pack(">I", seq)), traf)
    moof = build(0)
    moof = build(len(moof) + 8)
    return moof + box(b"mdat", b"".join(x[4] for x in samples))


def video_file():
    stream = header_array("H264D_2", "h264data.h")
    sps, pps, units = video_units(stream)
    w, h = sps_size(sps)
    avcc = bytes([1, sps[1], sps[2], sps[3], 0xFF, 0xE1]) + struct.pack(">H", len(sps)) + sps + \
        bytes([1]) + struct.pack(">H", len(pps)) + pps
    entry = box(b"avc1", b"\0" * 6, struct.pack(">H", 1), b"\0" * 16, struct.pack(">HH", w, h),
                struct.pack(">II", 0x480000, 0x480000), struct.pack(">I", 0), struct.pack(">H", 1), b"\0" * 32,
                struct.pack(">Hh", 0x18, -1), box(b"avcC", avcc))
    timescale, dur = 30000, 1000
    init = init_segment(1, timescale, b"vide", entry, w, h)
    media = b""
    for f in range(0, len(units), 10):
        chunk = units[f:f + 10]
        samples = []
        for i, (idr, idx, au) in enumerate(chunk):
            dts_i = f + i
            # Version 1's offsets may be negative, as encoders write them:
            # presentation starts at 0, not a picture or two later.
            cto = (idx - dts_i) * dur
            flags = 0x02000000 if idr else 0x01010000
            samples.append((dur, len(au), flags, cto, au))
        media += fragment(f // 10 + 1, 1, f * dur, samples)
    return init, media, len(units), w, h


def audio_file():
    ts = header_array("AACD_TS", "aacdata.h")
    # The ADTS frames out of the transport stream (playcheck's demuxer).
    from playcheck import ts_payloads, adts_frames
    frames = adts_frames(b"".join(ts_payloads(ts)[0x0F]))
    h = frames[0]
    sfi = (h[2] >> 2) & 15
    chans = ((h[2] & 1) << 2) | (h[3] >> 6)
    rate = [96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000][sfi]
    asc = struct.pack(">H", (2 << 11) | (sfi << 7) | (chans << 3))
    dec_specific = bytes([5, len(asc)]) + asc
    dec_config = bytes([4, 13 + len(dec_specific), 0x40, 0x15, 0, 0, 0]) + struct.pack(">II", 128000, 128000) + dec_specific
    es = bytes([3, 3 + len(dec_config) + 3]) + struct.pack(">HB", 0, 0) + dec_config + bytes([6, 1, 2])
    entry = box(b"mp4a", b"\0" * 6, struct.pack(">H", 1), b"\0" * 8, struct.pack(">HHHH", chans, 16, 0, 0),
                struct.pack(">I", rate << 16), full(b"esds", 0, 0, es))
    init = init_segment(2, rate, b"soun", entry)
    raw = [f[7:] for f in frames]
    media = b""
    half = len(raw) // 2
    for n, part in enumerate((raw[:half], raw[half:])):
        samples = [(1024, len(a), 0x02000000, 0, a) for a in part]
        media += fragment(n + 1, 2, n * half * 1024, samples)
    return init, media, len(raw), rate, chans, raw


def windows_file():
    """The MP4 Windows' sink writer made of h264data.h's third stream, which
    genh264.py leaves behind; made again the same way when it has not. Its
    stream must be the one h264data.h holds, so its answers are the same."""
    import genh264
    mp4 = os.path.join(ROOT, "build", "genh264", "case2.mp4")
    if not os.path.exists(mp4):
        os.makedirs(os.path.dirname(mp4), exist_ok=True)
        name, clip, W, H, prof, bf, gop, qp = genh264.CASES[2]
        frames = 30 if clip == "shapes" else 24
        raw = mp4[:-4] + ".yuv.in"
        open(raw, "wb").write((genh264.shapes if clip == "shapes" else genh264.busy)(W, H, frames))
        subprocess.run([MF, "encode", raw, str(W), str(H), "30", prof, str(bf), str(gop), str(qp), mp4], check=True,
                       stdout=subprocess.DEVNULL)
    stream, _ = genh264.annexb(mp4)
    if stream != header_array("H264D_2", "h264data.h"):
        sys.exit("Windows' file of the third stream is not the stream h264data.h holds")
    return open(mp4, "rb").read()


def stbl_tables(samples, chunk_of, offsets, ctts=None, sync=None):
    """A track's sample tables: samples (duration, size), which chunk each is
    in (in order), the chunks' offsets, composition offsets and the samples
    that need no other (1-based), or None for none or all."""
    runs = []
    for d, _ in samples:
        if runs and runs[-1][1] == d:
            runs[-1][0] += 1
        else:
            runs.append([1, d])
    stts = full(b"stts", 0, 0, struct.pack(">I", len(runs)), b"".join(struct.pack(">II", c, d) for c, d in runs))
    stsz = full(b"stsz", 0, 0, struct.pack(">II", 0, len(samples)), b"".join(struct.pack(">I", s) for _, s in samples))
    per = {}
    for c in chunk_of:
        per[c] = per.get(c, 0) + 1
    stsc_e, last = [], None
    for c in sorted(per):
        if per[c] != last:
            stsc_e.append(struct.pack(">III", c + 1, per[c], 1))
            last = per[c]
    stsc = full(b"stsc", 0, 0, struct.pack(">I", len(stsc_e)), b"".join(stsc_e))
    stco = full(b"stco", 0, 0, struct.pack(">I", len(offsets)), b"".join(struct.pack(">I", o) for o in offsets))
    out = stts + stsc + stsz + stco
    if ctts is not None:
        out += full(b"ctts", 0, 0, struct.pack(">I", len(ctts)), b"".join(struct.pack(">II", 1, o) for o in ctts))
    if sync is not None:
        out += full(b"stss", 0, 0, struct.pack(">I", len(sync)), b"".join(struct.pack(">I", s) for s in sync))
    return out


def muxed_file(stream="H264D_2", fps=30, tones=1, repeats=1):
    """A stream (h264data.h's third, unless another is named, at fps a
    second) and the tone (tones times over) in one file, half a second of
    each in turn, the moov after the media; the pictures' offsets made
    positive and an edit list saying where they start. Repeat whole video
    sequences with continuous presentation timestamps for longer tests."""
    sps, pps, units = video_units(header_array(stream, "h264data.h"))
    if repeats > 1:
        units = [(idr, idx + n * len(units), au)
                 for n in range(repeats) for idr, idx, au in units]
    w, h = sps_size(sps)
    avcc = bytes([1, sps[1], sps[2], sps[3], 0xFF, 0xE1]) + struct.pack(">H", len(sps)) + sps + \
        bytes([1]) + struct.pack(">H", len(pps)) + pps
    ventry = box(b"avc1", b"\0" * 6, struct.pack(">H", 1), b"\0" * 16, struct.pack(">HH", w, h),
                 struct.pack(">II", 0x480000, 0x480000), struct.pack(">I", 0), struct.pack(">H", 1), b"\0" * 32,
                 struct.pack(">Hh", 0x18, -1), box(b"avcC", avcc))
    from playcheck import ts_payloads, adts_frames
    frames = adts_frames(b"".join(ts_payloads(header_array("AACD_TS", "aacdata.h"))[0x0F]))
    hd = frames[0]
    sfi = (hd[2] >> 2) & 15
    chans = ((hd[2] & 1) << 2) | (hd[3] >> 6)
    rate = [96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000][sfi]
    asc = struct.pack(">H", (2 << 11) | (sfi << 7) | (chans << 3))
    dec_specific = bytes([5, len(asc)]) + asc
    dec_config = bytes([4, 13 + len(dec_specific), 0x40, 0x15, 0, 0, 0]) + struct.pack(">II", 128000, 128000) + dec_specific
    es = bytes([3, 3 + len(dec_config) + 3]) + struct.pack(">HB", 0, 0) + dec_config + bytes([6, 1, 2])
    aentry = box(b"mp4a", b"\0" * 6, struct.pack(">H", 1), b"\0" * 8, struct.pack(">HHHH", chans, 16, 0, 0),
                 struct.pack(">I", rate << 16), full(b"esds", 0, 0, es))
    raw = [f[7:] for f in frames] * tones
    vts, vdur = 30000, 30000 // fps
    lead = max(i - idx for i, (_, idx, _) in enumerate(units))
    # Chunks of fifteen pictures and of the sound under them, in turn.
    mdat = bytearray()
    voff, aoff, vchunk, achunk = [], [], [], []
    head = 64                                 # where the mdat's data starts (ftyp, mdat head)
    vi = ai = 0
    while vi < len(units) or ai < len(raw):
        if vi < len(units):
            voff.append(head + len(mdat))
            for _ in range(max(1, fps // 2)):
                if vi >= len(units):
                    break
                mdat += units[vi][2]
                vchunk.append(len(voff) - 1)
                vi += 1
        if ai < len(raw):
            aoff.append(head + len(mdat))
            end_t = vi / float(fps)
            while ai < len(raw) and (ai * 1024.0 / rate < end_t or vi >= len(units)):
                mdat += raw[ai]
                achunk.append(len(aoff) - 1)
                ai += 1
    vsamples = [(vdur, len(u[2])) for u in units]
    ctts = [(idx - i + lead) * vdur for i, (_, idx, _) in enumerate(units)]
    sync = [i + 1 for i, (idr, _, _) in enumerate(units) if idr]
    vstbl = box(b"stbl", full(b"stsd", 0, 0, struct.pack(">I", 1), ventry),
                stbl_tables(vsamples, vchunk, voff, ctts, sync))
    astbl = box(b"stbl", full(b"stsd", 0, 0, struct.pack(">I", 1), aentry),
                stbl_tables([(1024, len(a)) for a in raw], achunk, aoff))
    mvts = 1000
    vlen_mv = len(units) * vdur * mvts // vts
    alen_mv = len(raw) * 1024 * mvts // rate

    def trak(tid, ts, handler, stbl, w=0, hh=0, edit=None, length=0):
        tkhd = full(b"tkhd", 0, 7, struct.pack(">IIIII", 0, 0, tid, 0, length), b"\0" * 8,
                    struct.pack(">hhhh", 0, 0, 0x0100 if handler == b"soun" else 0, 0),
                    struct.pack(">9I", 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000), struct.pack(">II", w << 16, hh << 16))
        mdhd = full(b"mdhd", 0, 0, struct.pack(">IIII", 0, 0, ts, 0), struct.pack(">HH", 0x55C4, 0))
        hdlr = full(b"hdlr", 0, 0, struct.pack(">I4s", 0, handler), b"\0" * 12, b"zelr\0")
        mh = full(b"vmhd", 0, 1, b"\0" * 8) if handler == b"vide" else full(b"smhd", 0, 0, b"\0" * 4)
        dinf = box(b"dinf", full(b"dref", 0, 0, struct.pack(">I", 1), full(b"url ", 0, 1)))
        parts = [tkhd]
        if edit is not None:
            parts.append(box(b"edts", full(b"elst", 0, 0, struct.pack(">I", 1), struct.pack(">IiHH", length, edit, 1, 0))))
        parts.append(box(b"mdia", mdhd, hdlr, box(b"minf", mh, dinf, stbl)))
        return box(b"trak", *parts)
    mvhd = full(b"mvhd", 0, 0, struct.pack(">IIII", 0, 0, mvts, max(vlen_mv, alen_mv)), struct.pack(">IH", 0x00010000, 0x0100),
                b"\0" * 10, struct.pack(">9I", 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000), b"\0" * 24, struct.pack(">I", 3))
    moov = box(b"moov", mvhd, trak(1, vts, b"vide", vstbl, w, h, edit=lead * vdur, length=vlen_mv),
               trak(2, rate, b"soun", astbl, length=alen_mv))
    ftyp = box(b"ftyp", b"isom", struct.pack(">I", 0x200), b"isomiso2avc1mp41")
    pad = head - len(ftyp) - 8
    ftyp += box(b"free", b"\0" * (pad - 8))
    out = ftyp + struct.pack(">I4s", 8 + len(mdat), b"mdat") + bytes(mdat) + moov
    assert out[head:head + 4] == bytes(mdat[:4])
    return out, len(units), len(raw), rate, chans


def hls_fragments(stream="H264D_COLOURS", fps=10, segments=3, tones=2):
    """A stream as HLS serves it in fragmented MP4: one initialisation
    segment holding both tracks, and `segments` media segments, each the
    stream's pictures and the tone `tones` times over in a moof with a traf
    for each and one mdat, times running on from the segments before (the
    pictures from a second in, as playcheck's transport streams start).
    Returns (init, [segment], seconds a segment, pictures a segment)."""
    sps, pps, units = video_units(header_array(stream, "h264data.h"))
    w, h = sps_size(sps)
    avcc = bytes([1, sps[1], sps[2], sps[3], 0xFF, 0xE1]) + struct.pack(">H", len(sps)) + sps + \
        bytes([1]) + struct.pack(">H", len(pps)) + pps
    ventry = box(b"avc1", b"\0" * 6, struct.pack(">H", 1), b"\0" * 16, struct.pack(">HH", w, h),
                 struct.pack(">II", 0x480000, 0x480000), struct.pack(">I", 0), struct.pack(">H", 1), b"\0" * 32,
                 struct.pack(">Hh", 0x18, -1), box(b"avcC", avcc))
    from playcheck import ts_payloads, adts_frames
    frames = adts_frames(b"".join(ts_payloads(header_array("AACD_TS", "aacdata.h"))[0x0F]))
    hd = frames[0]
    sfi = (hd[2] >> 2) & 15
    chans = ((hd[2] & 1) << 2) | (hd[3] >> 6)
    rate = [96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000][sfi]
    asc = struct.pack(">H", (2 << 11) | (sfi << 7) | (chans << 3))
    dec_specific = bytes([5, len(asc)]) + asc
    dec_config = bytes([4, 13 + len(dec_specific), 0x40, 0x15, 0, 0, 0]) + struct.pack(">II", 128000, 128000) + dec_specific
    es = bytes([3, 3 + len(dec_config) + 3]) + struct.pack(">HB", 0, 0) + dec_config + bytes([6, 1, 2])
    aentry = box(b"mp4a", b"\0" * 6, struct.pack(">H", 1), b"\0" * 8, struct.pack(">HHHH", chans, 16, 0, 0),
                 struct.pack(">I", rate << 16), full(b"esds", 0, 0, es))
    raw = [f[7:] for f in frames] * tones
    vts, vdur = 90000, 90000 // fps

    def trak(tid, ts, handler, entry, ww=0, hh=0):
        tkhd = full(b"tkhd", 0, 7, struct.pack(">IIIII", 0, 0, tid, 0, 0), b"\0" * 8,
                    struct.pack(">hhhh", 0, 0, 0x0100 if handler == b"soun" else 0, 0),
                    struct.pack(">9I", 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000), struct.pack(">II", ww << 16, hh << 16))
        mdhd = full(b"mdhd", 0, 0, struct.pack(">IIII", 0, 0, ts, 0), struct.pack(">HH", 0x55C4, 0))
        hdlr = full(b"hdlr", 0, 0, struct.pack(">I4s", 0, handler), b"\0" * 12, b"zelr\0")
        mh = full(b"vmhd", 0, 1, b"\0" * 8) if handler == b"vide" else full(b"smhd", 0, 0, b"\0" * 4)
        dinf = box(b"dinf", full(b"dref", 0, 0, struct.pack(">I", 1), full(b"url ", 0, 1)))
        stbl = box(b"stbl", full(b"stsd", 0, 0, struct.pack(">I", 1), entry),
                   full(b"stts", 0, 0, struct.pack(">I", 0)), full(b"stsc", 0, 0, struct.pack(">I", 0)),
                   full(b"stsz", 0, 0, struct.pack(">II", 0, 0)), full(b"stco", 0, 0, struct.pack(">I", 0)))
        return box(b"trak", tkhd, box(b"mdia", mdhd, hdlr, box(b"minf", mh, dinf, stbl)))
    mvhd = full(b"mvhd", 0, 0, struct.pack(">IIII", 0, 0, 1000, 0), struct.pack(">IH", 0x00010000, 0x0100),
                b"\0" * 10, struct.pack(">9I", 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000), b"\0" * 24, struct.pack(">I", 3))
    mvex = box(b"mvex", full(b"trex", 0, 0, struct.pack(">IIIII", 1, 1, 0, 0, 0)),
               full(b"trex", 0, 0, struct.pack(">IIIII", 2, 1, 0, 0, 0)))
    init = box(b"ftyp", b"iso6", struct.pack(">I", 0), b"iso6mp41") + \
        box(b"moov", mvhd, trak(1, vts, b"vide", ventry, w, h), trak(2, rate, b"soun", aentry), mvex)

    per = len(units)
    lead = max(i - idx for i, (_, idx, _) in enumerate(units))
    segs = []
    for k in range(segments):
        vsamples = [(vdur, len(u), 0x02000000 if idr else 0x01010000, (idx - i + lead) * vdur, u)
                    for i, (idr, idx, u) in enumerate(units)]
        asamples = [(1024, len(a), 0x02000000, 0, a) for a in raw]
        vbase = vts + (k * per - lead) * vdur
        abase = rate + k * len(raw) * 1024

        def build(voff, aoff):
            def traf(tid, base, samples, off):
                entries = b"".join(struct.pack(">IIIi", d, s, f, c) for d, s, f, c, _ in samples)
                trun = full(b"trun", 1, 0x000F01, struct.pack(">Ii", len(samples), off), entries)
                return box(b"traf", full(b"tfhd", 0, 0x020000, struct.pack(">I", tid)),
                           full(b"tfdt", 1, 0, struct.pack(">Q", base)), trun)
            return box(b"moof", full(b"mfhd", 0, 0, struct.pack(">I", k + 1)),
                       traf(1, vbase, vsamples, voff), traf(2, abase, asamples, aoff))
        moof = build(0, 0)
        vbytes = sum(len(x[4]) for x in vsamples)
        moof = build(len(moof) + 8, len(moof) + 8 + vbytes)
        mdat = box(b"mdat", b"".join(x[4] for x in vsamples) + b"".join(x[4] for x in asamples))
        # As Twitch's do, an event message box before the fragment, which a
        # reader passes over.
        emsg = full(b"emsg", 0, 0, b"urn:zelr:test\0\0", struct.pack(">IIII", 1000, 0, 0, k))
        segs.append(emsg + moof + mdat)
    return init, segs, len(raw) * 1024.0 / rate, per


def c_bytes(name, data):
    o = ["static const unsigned char %s[%d] = {" % (name, len(data))]
    for i in range(0, len(data), 24):
        o.append("    " + ",".join(str(b) for b in data[i:i + 24]) + ",")
    o.append("};")
    return o


def main():
    os.makedirs(TMP, exist_ok=True)
    vinit, vmedia, frames, w, h = video_file()
    ainit, amedia, aframes, rate, chans, raw = audio_file()
    # Windows reads both as the files they claim to be.
    vfile, afile = os.path.join(TMP, "video.mp4"), os.path.join(TMP, "audio.mp4")
    open(vfile, "wb").write(vinit + vmedia)
    open(afile, "wb").write(ainit + amedia)
    if not os.path.exists(MF):
        import genh264
        genh264.build_mf()
    yuv = os.path.join(TMP, "video.yuv")
    r = subprocess.run([MF, "decode", vfile, yuv], stdout=subprocess.PIPE, text=True)
    if r.returncode or "frames %d" % frames not in r.stdout:
        sys.exit("Windows does not read the fragmented video as %d frames: %s" % (frames, r.stdout.strip()))
    # And decodes them as h264test's answers have them.
    got = open(yuv, "rb").read()
    fs = w * h * 3 // 2
    sums = header_sums(2)

    def fnv(d):
        v = 2166136261
        for b in d:
            v = ((v ^ b) * 16777619) & 0xFFFFFFFF
        return v
    for f in range(frames):
        fr = got[f * fs:(f + 1) * fs]
        if [fnv(fr[:w * h]), fnv(fr[w * h:w * h * 5 // 4]), fnv(fr[w * h * 5 // 4:])] != sums[3 * f:3 * f + 3]:
            sys.exit("Windows' decoding of the fragmented video differs at frame %d" % f)
    print("video: %d frames %dx%d, init %d bytes, media %d bytes; Windows reads it the same" % (frames, w, h, len(vinit), len(vmedia)))
    # The sound too, through Windows' own decoders into a WAV: as long as the
    # frames say, at the rate and channels they say.
    wav = os.path.join(TMP, "audio.wav")
    subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                    os.path.join(TOOLS, "mftranscode.ps1"), "-In", afile, "-Out", wav,
                    "-Channels", str(chans), "-Rate", str(rate)], check=True)
    d = open(wav, "rb").read()
    at, data = 12, b""
    while at + 8 <= len(d):
        size = struct.unpack("<I", d[at + 4:at + 8])[0]
        if d[at:at + 4] == b"data":
            data = d[at + 8:at + 8 + size]
            break
        at += 8 + size + (size & 1)
    heard = len(data) // (2 * chans)
    if abs(heard - aframes * 1024) > 2048:
        sys.exit("Windows reads the fragmented sound as %d samples, not %d" % (heard, aframes * 1024))
    print("audio: %d frames at %d Hz, %d channels, init %d bytes, media %d bytes; Windows reads %d samples"
          % (aframes, rate, chans, len(ainit), len(amedia), heard))
    # The files: Windows' own, and the muxed one, read back by Windows, the
    # pictures of both its decoding of the stream.
    wfile = windows_file()
    mfile, mframes, maframes, _, _ = muxed_file()
    for name, data in (("windows", wfile), ("muxed", mfile)):
        path = os.path.join(TMP, name + ".mp4")
        open(path, "wb").write(data)
        r = subprocess.run([MF, "decode", path, yuv], stdout=subprocess.PIPE, text=True)
        if r.returncode or "frames %d" % frames not in r.stdout:
            sys.exit("Windows does not read the %s file as %d frames: %s" % (name, frames, r.stdout.strip()))
        got = open(yuv, "rb").read()
        for f in range(frames):
            fr = got[f * fs:(f + 1) * fs]
            if [fnv(fr[:w * h]), fnv(fr[w * h:w * h * 5 // 4]), fnv(fr[w * h * 5 // 4:])] != sums[3 * f:3 * f + 3]:
                sys.exit("Windows' decoding of the %s file differs at frame %d" % (name, f))
    mwav = os.path.join(TMP, "muxed.wav")
    subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                    os.path.join(TOOLS, "mftranscode.ps1"), "-In", os.path.join(TMP, "muxed.mp4"), "-Out", mwav,
                    "-Channels", str(chans), "-Rate", str(rate)], check=True)
    d = open(mwav, "rb").read()
    at, mdata = 12, b""
    while at + 8 <= len(d):
        size = struct.unpack("<I", d[at + 4:at + 8])[0]
        if d[at:at + 4] == b"data":
            mdata = d[at + 8:at + 8 + size]
            break
        at += 8 + size + (size & 1)
    if abs(len(mdata) // (2 * chans) - maframes * 1024) > 2048:
        sys.exit("Windows reads the muxed file's sound as %d samples" % (len(mdata) // (2 * chans)))
    print("files: Windows' %d bytes, muxed %d bytes; Windows reads both, every picture the same" % (len(wfile), len(mfile)))

    o = ["/* Generated by tools/genmedia.py: streams the tests already know, in fragmented",
         "   MP4 as Media Source Extensions append them. Do not edit. */", "#pragma once", ""]
    o += c_bytes("MEDIA_VIDEO_INIT", vinit)
    o += c_bytes("MEDIA_VIDEO_MEDIA", vmedia)
    o.append("#define MEDIA_VIDEO_FRAMES %d" % frames)
    o.append("#define MEDIA_VIDEO_CASE 2          /* its checksums are H264_CASES[2]'s */")
    # The same checksums again, for a test that has no room for h264data.h.
    o.append("static const unsigned MEDIA_VIDEO_SUMS[%d] = {" % len(sums[:3 * frames]))
    for i in range(0, 3 * frames, 6):
        o.append("    " + ", ".join("0x%08x" % v for v in sums[i:i + 6]) + ",")
    o.append("};")
    o += c_bytes("MEDIA_AUDIO_INIT", ainit)
    o += c_bytes("MEDIA_AUDIO_MEDIA", amedia)
    o.append("#define MEDIA_AUDIO_FRAMES %d" % aframes)
    o.append("#define MEDIA_AUDIO_RATE %d" % rate)
    o.append("/* Files as a page names one: Windows' own (pictures, its moov at the end), and the")
    o.append("   pictures and the tone interleaved, with an edit list. */")
    o += c_bytes("MEDIA_FILE_WINDOWS", wfile)
    o += c_bytes("MEDIA_FILE_MUXED", mfile)
    o.append("#define MEDIA_FILE_AUDIO_FRAMES %d" % maframes)
    with open(OUT, "w", newline="\n") as f:
        f.write("\n".join(o) + "\n")
    print("wrote", OUT, os.path.getsize(OUT), "bytes")


if __name__ == "__main__":
    main()
