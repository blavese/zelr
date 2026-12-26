#pragma once

/* Shared by the EFI loader and the kernel. Only trust a complete EDID
   base block with a progressive preferred detailed timing. */
static inline int display_preferred(const u8 *data, u32 size, u32 *w, u32 *h) {
    if (!data || size < 128 || data[0] || data[7] || data[18] != 1) return 0;
    for (int i = 1; i < 7; i++) if (data[i] != 255) return 0;
    u8 sum = 0;
    for (int i = 0; i < 128; i++) sum += data[i];
    if (sum || (data[19] < 4 && !(data[24] & 2))) return 0;
    const u8 *d = data + 54;
    if (!(d[0] | d[1]) || (d[17] & 128)) return 0;
    u32 x = d[2] | ((d[4] & 240) << 4);
    u32 y = d[5] | ((d[7] & 240) << 4);
    if (x < 640 || y < 480) return 0;
    *w = x;
    *h = y;
    return 1;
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
