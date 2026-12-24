/* SPDX-License-Identifier: MIT
 * Strict AVCC input subset. Validate the cropped SPS before taking ownership.
 * This is a framing and geometry check, not a general purpose video decoder.
 */
#include "video.h"
#include <stdlib.h>
#include <string.h>

struct bits {
    const uint8_t *data;
    size_t count, pos;
    int error;
};

static uint32_t get(struct bits *b, unsigned n)
{
    uint32_t v = 0;
    if (n > 32 || n > b->count - b->pos) { b->error = 1; return 0; }
    while (n--) {
        size_t p = b->pos++;
        v = (v << 1) | ((b->data[p / 8] >> (7 - p % 8)) & 1);
    }
    return v;
}

static uint32_t ue(struct bits *b)
{
    unsigned zeros = 0;
    while (!get(b, 1)) {
        if (b->error || ++zeros > 30) { b->error = 1; return 0; }
    }
    return ((1u << zeros) - 1u) + get(b, zeros);
}

static int geometry(const uint8_t *sps, size_t n, unsigned *id)
{
    uint8_t raw[4096];
    unsigned zeros = 0;
    size_t len = 0;
    if (n < 5 || n > sizeof(raw) || (sps[0] & 0x9f) != 7 || !(sps[0] & 0x60)) return 0;
    for (size_t i = 1; i < n; ++i) {
        if (zeros >= 2 && sps[i] == 3) {
            if (i + 1 == n || sps[i + 1] > 3) return 0;
            zeros = 0;
            continue;
        }
        raw[len++] = sps[i];
        zeros = sps[i] ? 0 : zeros + 1;
    }
    struct bits b = {raw, len * 8, 0, 0};
    unsigned profile = get(&b, 8);
    get(&b, 16); /* constraints and level */
    *id = ue(&b);
    if (*id > 31) return 0;
    if (profile == 100) {
        if (ue(&b) != 1 || ue(&b) || ue(&b)) return 0; /* 8-bit, 4:2:0 */
        get(&b, 1);
        if (get(&b, 1)) return 0; /* scaling lists out of scope */
    } else if (profile != 66 && profile != 77) return 0;
    if (ue(&b) > 12) return 0;
    unsigned poc = ue(&b);
    if (poc == 0) {
        if (ue(&b) > 12) return 0;
    } else if (poc == 1) {
        get(&b, 1); ue(&b); ue(&b);
        unsigned count = ue(&b);
        if (count > 255) return 0;
        while (count--) ue(&b);
    } else if (poc != 2) return 0;
    ue(&b); get(&b, 1);
    uint32_t cols = ue(&b) + 1;
    uint32_t rows = ue(&b) + 1;
    if (cols != 64 || rows != 24 || !get(&b, 1)) return 0; /* progressive */
    get(&b, 1);
    if (!get(&b, 1)) return 0;
    uint32_t left = ue(&b);
    uint32_t right = ue(&b);
    uint32_t top = ue(&b);
    uint32_t bottom = ue(&b);
    get(&b, 1); /* vui_parameters_present_flag */
    return !b.error && (uint64_t)left + right == (cols * 16 - MAPS_WIDTH) / 2 &&
           (uint64_t)top + bottom == (rows * 16 - MAPS_HEIGHT) / 2;
}

/* Parse just the bounded leading header fields, not macroblock data. Three
 * supported Exp-Golomb codes need at most 183 bits after unescaping. */
static int leading_fields(const uint8_t *nal, size_t n, uint32_t *fields, unsigned count)
{
    uint8_t prefix[24];
    size_t len = 0;
    unsigned zeros = 0;
    for (size_t i = 1; i < n && len < sizeof(prefix); i++) {
        if (zeros >= 2 && nal[i] == 3) {
            if (i + 1 == n || nal[i + 1] > 3) return -1;
            zeros = 0;
            continue;
        }
        prefix[len++] = nal[i];
        zeros = nal[i] ? 0 : zeros + 1;
    }
    struct bits b = {prefix, len * 8, 0, 0};
    for (unsigned i = 0; i < count; ++i) fields[i] = ue(&b);
    return b.error ? -1 : 0;
}

static size_t be(const uint8_t *p, unsigned n)
{
    size_t v = 0;
    while (n--) v = (v << 8) | *p++;
    return v;
}

int video_configure(struct video_config *c, const uint8_t *p, size_t n)
{
    struct video_config v = {0};
    if (!p || n < 11 || p[0] != 1 || (p[4] & 0xfc) != 0xfc || p[5] != 0xe1)
        return -1;
    v.length_size = (p[4] & 3) + 1;
    if (v.length_size == 3) return -1;
    v.sps_size = be(p + 6, 2);
    if (v.sps_size > sizeof(v.sps) || v.sps_size > n - 11 ||
        !geometry(p + 8, v.sps_size, &v.sps_id) || memcmp(p + 9, p + 1, 3)) return -1;
    memcpy(v.sps, p + 8, v.sps_size);
    size_t off = 8 + v.sps_size;
    if (p[off++] != 1) return -1;
    v.pps_size = be(p + off, 2);
    off += 2;
    if (v.pps_size < 2 || v.pps_size > sizeof(v.pps) || v.pps_size > n - off ||
        (p[off] & 0x9f) != 8 || !(p[off] & 0x60)) return -1;
    uint32_t pps[2];
    if (leading_fields(p + off, v.pps_size, pps, 2) || pps[0] > 255 || pps[1] != v.sps_id)
        return -1;
    v.pps_id = pps[0];
    memcpy(v.pps, p + off, v.pps_size);
    off += v.pps_size;
    if (off != n && !(p[1] == 100 && n - off == 4 &&
                      !memcmp(p + off, "\xfd\xf8\xf8\0", 4))) return -1;
    *c = v;
    return 0;
}

static void put_nal(struct picture *pic, const uint8_t *src, size_t n)
{
    memcpy(pic->bytes + pic->size, "\0\0\0\1", 4);
    memcpy(pic->bytes + pic->size + 4, src, n);
    pic->size += 4 + n;
}

int video_picture(const struct video_config *c, const struct maps_frame *f,
                  struct picture *out)
{
    const unsigned ls = c->length_size;
    size_t off = 0, total = 6;
    int vcl = 0;
    uint32_t last_mb = 0;
    if (!f->data || !f->size || f->size > MAPS_MAX_AU || !ls || ls > 4)
        return -1;
    /* Measure *all* start codes first, including short 1/2-byte NAL lengths. */
    while (off < f->size) {
        if (f->size - off < ls) return -1;
        size_t n = be(f->data + off, ls);
        off += ls;
        if (!n || n > f->size - off) return -1;
        const uint8_t *nal = f->data + off;
        unsigned kind = nal[0] & 31;
        if ((nal[0] & 0x80) || !kind || kind > 12 || (kind >= 2 && kind <= 4))
            return -1;
        if (kind == 7 && (n != c->sps_size || memcmp(nal, c->sps, n))) return -1;
        if (kind == 8 && (n != c->pps_size || memcmp(nal, c->pps, n))) return -1;
        if (kind == 1 || kind == 5) {
            if (n < 2 || (vcl && vcl != (int)kind)) return -1;
            /* This mux emits PTS only. Refuse B/SP/SI and mixed pictures
             * instead of handing them off with a false decode timeline. */
            uint32_t h[3]; /* first_mb_in_slice, slice_type, pic_parameter_set_id */
            if (leading_fields(nal, n, h, 3) || h[0] >= 64u * 24u ||
                (!vcl ? h[0] != 0 : h[0] <= last_mb) || h[1] > 9 ||
                (h[1] % 5 != 0 && h[1] % 5 != 2) || h[2] != c->pps_id ||
                (kind == 5 && (!(nal[0] & 0x60) || h[1] % 5 != 2))) return -1;
            last_mb = h[0];
            vcl = (int)kind;
        }
        if (kind != 7 && kind != 8 && kind != 9) total += n + 4;
        if (total > MAPS_MAX_AU) return -1;
        off += n;
    }
    if (!vcl || f->idr != (vcl == 5)) return -1;
    if (f->idr) total += c->sps_size + c->pps_size + 8;
    if (total > MAPS_MAX_AU) return -1;
    *out = (struct picture){malloc(total), 0, f->idr};
    if (!out->bytes) return -1;
    static const uint8_t aud[] = {9, 0xf0};
    put_nal(out, aud, sizeof(aud));
    if (f->idr) {
        put_nal(out, c->sps, c->sps_size);
        put_nal(out, c->pps, c->pps_size);
    }
    for (off = 0; off < f->size;) {
        size_t n = be(f->data + off, ls);
        off += ls;
        unsigned kind = f->data[off] & 31;
        if (kind != 7 && kind != 8 && kind != 9) put_nal(out, f->data + off, n);
        off += n;
    }
    return 0;
}
