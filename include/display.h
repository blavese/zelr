#pragma once

/* Shared by the EFI loader and the kernel. Check both the EDID block
   checksum and the inner DisplayID section before trusting any timing. */
static inline int display_checksum(const u8 *data, u32 size) {
    u8 sum = 0;
    for (u32 i = 0; i < size; i++) sum += data[i];
    return !sum;
}

/* A high pixel clock can exceed the base block's 16-bit timing field.
   DisplayID 1.x Type I uses a larger clock and stores active sizes minus one. */
static inline int display_extended(const u8 *ext, u32 *w, u32 *h) {
    if (ext[0] != 0x70 || ext[1] >> 4 != 1 || ext[2] > 121 ||
        !display_checksum(ext, 128) || !display_checksum(ext+1, 5u+ext[2])) return 0;
    u32 end = 5u + ext[2];
    for (u32 i = 5; i + 3 <= end; ) {
        u32 tag = ext[i], length = ext[i+2];
        i += 3;
        if (length > end-i) return 0;
        if (tag == 3 && length % 20 == 0) {
            for (u32 j = 0; j < length; j += 20) {
                const u8 *t = ext+i+j;
                if ((t[3] & 0x90) != 0x80) continue; /* preferred, progressive */
                u32 x = 1u + t[4] + (t[5] << 8);
                u32 y = 1u + t[12] + (t[13] << 8);
                if (x < 640 || y < 480 || x > 16384 || y > 16384) continue;
                *w = x; *h = y;
                return 1;
            }
        }
        i += length;
    }
    return 0;
}

static inline int display_detail(const u8 *d, u32 *w, u32 *h) {
    if (!(d[0] | d[1]) || (d[17] & 128)) return 0;
    u32 x = d[2] | ((d[4] & 240) << 4);
    u32 y = d[5] | ((d[7] & 240) << 4);
    if (x < 640 || y < 480) return 0;
    *w = x; *h = y;
    return 1;
}

/* HDMI televisions may advertise native formats only in a CTA extension.
   Prefer a native detailed timing. In a video block the high bit denotes
   native only for codes 1 through 64. Ignore interlaced and unknown codes. */
static inline int display_cta(const u8 *ext, u32 *w, u32 *h) {
    if (ext[0] != 2 || ext[1] < 3 || !display_checksum(ext, 128)) return 0;
    u32 end = ext[2], native = ext[3] & 15;
    if (end < 4 || end > 127 || end+18*native > 127) return 0;
    u32 x = 0, y = 0;
    for (u32 i = 4; i < end; ) {
        u32 tag = ext[i] >> 5, len = ext[i] & 31;
        i++;
        if (len > end-i) return 0;
        if (tag == 2) {
            for (u32 j = 0; j < len && !x; j++) {
                u32 code = ext[i+j];
                if (code <= 128 || code > 192) continue;
                switch (code-128) {
                case 1: x = 640; y = 480; break;
                case 2: case 3: x = 720; y = 480; break;
                case 17: case 18: x = 720; y = 576; break;
                case 4: case 19: case 41: case 47: case 60: case 61: case 62:
                    x = 1280; y = 720; break;
                case 16: case 31: case 32: case 33: case 34: case 63: case 64:
                    x = 1920; y = 1080; break;
                }
            }
        }
        i += len;
    }
    for (u32 j = 0; j < native; j++)
        if (display_detail(ext+end+18*j, w, h)) return 1;
    if (!x) return 0;
    *w = x; *h = y;
    return 1;
}

static inline int display_preferred(const u8 *data, u32 size, u32 *w, u32 *h) {
    if (!data || size < 128 || data[0] || data[7] || data[18] != 1) return 0;
    for (int i = 1; i < 7; i++) if (data[i] != 255) return 0;
    if (!display_checksum(data, 128)) return 0;
    if ((data[19] >= 4 || (data[24] & 2)) && display_detail(data+54, w, h)) return 1;
    for (u32 i = 1; i <= data[126] && (i+1)*128 <= size; i++)
        if (display_extended(data+i*128, w, h)) return 1;
    for (u32 i = 1; i <= data[126] && (i+1)*128 <= size; i++)
        if (display_cta(data+i*128, w, h)) return 1;
    return 0;
}

/* Spend the same pixel budget on landscape, portrait or ultrawide.
   Prefer native, then similar aspect ratios within the panel bounds. */
static inline u64 display_score(u32 w, u32 h, u32 pw, u32 ph) {
    if (!w || !h || w > 4096 || h > 4096 || w*h > 3840*2160) return 0;
    if (!pw || !ph) return w*h;
    if (pw == w && ph == h) return 1ull << 60;
    u32 a = w*ph, b = h*pw;
    u32 delta = a > b ? a-b : b-a;
    u32 error = (u32)((u64)delta * 100 / (a > b ? a : b));
    u64 fits = w <= pw && h <= ph && w >= 800 && h >= 600;
    return (fits << 48) + ((u64)(100-error) << 32) + w*h;
}

/* Choose a smaller desktop of the same shape when the preferred timing
   would exhaust the adapter or leave no room for the compositor. */
static inline int display_fit(u32 *w, u32 *h, u64 bytes) {
    u32 pw = *w, ph = *h;
    if (pw < 640 || ph < 480 || pw > 16384 || ph > 16384) return 0;
    if (display_score(pw, ph, 0, 0) && (u64)pw*ph*4 <= bytes) return 1;
    static const u32 sizes[] = {3840, 3440, 3200, 2880, 2560, 2304, 2048,
                                1920, 1680, 1600, 1440, 1360, 1280, 1152, 1024, 960, 800, 720, 640};
    u32 longest = pw > ph ? pw : ph;
    for (u32 i = 0; i < sizeof(sizes)/sizeof(sizes[0]); i++) {
        u32 side = sizes[i];
        if (side >= longest) continue;
        u32 x = ((pw*side + longest/2) / longest + 4) & ~7u;
        u32 y = (ph*side + longest/2) / longest;
        if (x < 640 || y < 480 || x > pw || y > ph) continue;
        if (!display_score(x, y, 0, 0) || (u64)x*y*4 > bytes) continue;
        *w = x; *h = y;
        return 1;
    }
    return 0;
}
