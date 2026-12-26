#pragma once

/* Image selection at Zelr's one device pixel per CSS pixel. Each sizes
   clause ends with one length, which may itself contain commas and spaces. */
static int image_space(char c) {
    return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f';
}

static int image_slot(const char *sizes, int fallback) {
    int viewport = css_view_w + css_mq_extra;
    for (const char *p = sizes; p && *p; ) {
        while (image_space(*p) || *p == ',') p++;
        const char *start = p, *length = p;
        int depth = 0;
        while (*p && (depth || *p != ',')) {
            if (*p == '(') depth++;
            if (*p == ')' && depth) depth--;
            if (!depth && image_space(*p)) {
                while (image_space(*p)) p++;
                if (*p && *p != ',') length = p;
            } else p++;
        }
        const char *end = p;
        while (end > length && image_space(end[-1])) end--;
        if (end <= length || end-length >= 160 || depth) continue;
        if (length > start) {
            int lo, hi;
            if (!css_mq(start, (int)(length-start), &lo, &hi) ||
                (lo >= 0 && viewport < lo) || (hi >= 0 && viewport > hi)) continue;
        }
        char token[160];
        memcpy(token, length, end-length);
        token[end-length] = 0;
        if (w_same_fold(token, "auto") && fallback > 0) return fallback;
        clen len = css_len_at(token, 16, 16, -1);
        if (len.unit == U_PCT || len.unit == U_AUTO) continue;
        int pixels = css_px(len, 16, 16, -1);
        if (pixels > 0) return pixels;
    }
    return fallback > 0 ? fallback : viewport > 0 ? viewport : 800;
}

/* Compare integer widths or thousandths of a density. Reject malformed
   descriptors instead of letting a corrupt entry hide its neighbours. */
static int image_descriptor(const char *p, const char *end, int *width) {
    *width = 0;
    while (end > p && image_space(end[-1])) end--;
    if (p == end) return 1000;
    int value = 0, digits = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        if (value > 100000) return 0;
        value = value * 10 + *p++ - '0';
        digits++;
    }
    if (end-p == 1 && *p == 'w') { *width = 1; return value; }
    value *= 1000;
    if (p < end && *p == '.') {
        p++;
        int scale = 100;
        if (p == end || *p < '0' || *p > '9') return 0;
        while (p < end && *p >= '0' && *p <= '9') {
            value += (*p++ - '0') * scale;
            scale /= 10;
            digits++;
        }
    }
    return digits && end-p == 1 && *p == 'x' ? value : 0;
}

static int srcset_pick(const char *ss, int slot, int has_src, char *out, int cap) {
    const char *best = 0;
    int n = 0, score = 0, widths = -1;
    for (const char *p = ss; p && *p; ) {
        while (*p == ',' || image_space(*p)) p++;
        if (!*p) break;
        const char *url = p;
        while (*p && !image_space(*p)) p++;
        const char *stop = p;
        while (stop > url && stop[-1] == ',') stop--;
        const char *desc = p;
        if (stop == p) {
            while (image_space(*p)) p++;
            desc = p;
            while (*p && *p != ',') p++;
        }
        int width;
        int v = image_descriptor(desc, p, &width);
        if (!v || stop == url || stop-url >= cap || (widths >= 0 && widths != width)) continue;
        widths = width;
        int target = width ? slot : 1000;
        if (!best || (score < target ? v > score : v >= target && v < score)) {
            best = url;
            n = (int)(stop-url);
            score = v;
        }
    }
    /* With density descriptors src supplies the implicit 1x candidate. */
    if (!best || (!widths && has_src && score != 1000)) return 0;
    memcpy(out, best, n);
    out[n] = 0;
    return n;
}
