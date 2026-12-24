/* SPDX-License-Identifier: MIT
 * Session-local H.264 / PES / TS mux. CNS3 transport grouping; no RTP layer.
 * Six 188-byte packets per AVB submission; timestamped, no network headers.
 */
#include "video.h"
#include <string.h>

#define TS 188u
#define PER_GROUP 6u
#define TABLE_INTERVAL 50u
#define PMT 0x0010u
#define VIDEO 0x0011u
#define PCR 0x1000u
#define CLOCK_START 45000u
#define LEAD 9000u
_Static_assert(TS * PER_GROUP == AVB_TS_GROUP, "TS grouping");

uint64_t ts_time(const struct ts_mux *m)
{
    /* 12,288,000 bits/s -> 705/64 ticks per packet at 90 kHz. */
    return m->groups * PER_GROUP * 705u / 64u;
}

static uint8_t *header(struct ts_mux *m, unsigned pid, int start, unsigned afc, unsigned cc)
{
    uint8_t *p = m->group + TS * m->used++;
    memset(p, 0xff, TS);
    p[0] = 0x47;
    p[1] = (uint8_t)((start ? 0x40 : 0) | (pid >> 8));
    p[2] = (uint8_t)pid;
    p[3] = (uint8_t)((afc << 4) | (cc & 15));
    return p;
}

static void table(struct ts_mux *m, unsigned pid, unsigned cc, const uint8_t *src, size_t n)
{
    uint8_t *p = header(m, pid, 1, 1, cc);
    p[4] = 0;
    memcpy(p + 5, src, n);
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        crc ^= (uint32_t)src[i] << 24;
        for (unsigned bit = 0; bit < 8; bit++)
            crc = (crc << 1) ^ ((crc >> 31) ? 0x04c11db7u : 0);
    }
    for (unsigned i = 0; i < 4; ++i) p[5+n+i] = (uint8_t)(crc >> (24-8*i));
}

static void begin_group(struct ts_mux *m)
{
    if (m->used || m->groups % TABLE_INTERVAL) return;
    static const uint8_t pat[] =
        {0,0xb0,13,0,1,0xc1,0,0,0,1,0xe0 | (PMT >> 8),PMT & 255};
    static const uint8_t pmt[] =
        {2,0xb0,18,0,1,0xc1,0,0,0xe0 | (PCR >> 8),PCR & 255,0xf0,0,
         0x1b,0xe0 | (VIDEO >> 8),VIDEO & 255,0xf0,0};
    table(m, 0, m->pat_cc++, pat, sizeof(pat));
    table(m, PMT, m->pmt_cc++, pmt, sizeof(pmt));
    uint64_t v = CLOCK_START + (m->groups * PER_GROUP + m->used) * 705u / 64u;
    uint8_t *p = header(m, PCR, 0, 2, 0);
    p[4] = 183; p[5] = 0x10;
    p[6] = (uint8_t)(v >> 25);
    p[7] = (uint8_t)(v >> 17);
    p[8] = (uint8_t)(v >> 9);
    p[9] = (uint8_t)(v >> 1);
    p[10] = (uint8_t)((v << 7) | 0x7e);
    p[11] = 0;
}

static int flush(struct ts_mux *m)
{
    begin_group(m);
    while (m->used < PER_GROUP) header(m, 0x1fff, 0, 1, m->null_cc++);
    if (m->emit(m->ctx, m->group, ts_time(m))) return -1;
    m->groups++;
    m->used = 0;
    return 0;
}

int ts_prime(struct ts_mux *m)
{
    /* Only after real IDR validation and a verified handoff. STREAMON needs
     * two buffers. Do not emit fabricated pictures during pre-roll. */
    if (flush(m)) return -1;
    return flush(m);
}

int ts_pad_until(struct ts_mux *m, uint64_t target)
{
    uint64_t now = ts_time(m);
    if (target > now && target - now > 90000u) return -1;
    while (ts_time(m) < target) if (flush(m)) return -1;
    return 0;
}

int ts_picture(struct ts_mux *m, const struct picture *pic, uint64_t target, int discontinuity)
{
    if (ts_pad_until(m, target)) return -1;
    uint64_t pts = (CLOCK_START + LEAD + target) & UINT64_C(0x1ffffffff);
    const uint8_t pes[] = {
        0,0,1,0xe0,0,0,0x80,0x80,5,
        (uint8_t)(0x21 | ((pts >> 29) & 14)), (uint8_t)(pts >> 22),
        (uint8_t)((pts >> 14) | 1), (uint8_t)(pts >> 7), (uint8_t)((pts << 1) | 1)
    };
    size_t off = 0;
    do {
        begin_group(m);
        int first = !off;
        size_t room = first ? 182 - sizeof(pes) : 184;
        size_t n = pic->size - off < room ? pic->size - off : room;
        size_t pad = 184 - n - (first ? sizeof(pes) : 0);
        uint8_t *packet = header(m, VIDEO, first, pad ? 3 : 1, m->video_cc++);
        if (pad) packet[4] = (uint8_t)(pad - 1);
        if (pad > 1) packet[5] = first ? (uint8_t)((pic->idr ? 0x40 : 0) |
                                                   (discontinuity ? 0x80 : 0)) : 0;
        uint8_t *dst = packet + 4 + pad;
        if (first) { memcpy(dst, pes, sizeof(pes)); dst += sizeof(pes); }
        memcpy(dst, pic->bytes + off, n);
        off += n;
        if (m->used == PER_GROUP && flush(m)) return -1;
    } while (off < pic->size);
    return m->used ? flush(m) : 0;
}
