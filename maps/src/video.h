/* SPDX-License-Identifier: MIT */
#ifndef MAPS_VIDEO_H
#define MAPS_VIDEO_H
#include "cns3_maps.h"

struct video_config {
    unsigned length_size, sps_id, pps_id;
    size_t sps_size, pps_size;
    uint8_t sps[4096], pps[4096];
};
struct picture { uint8_t *bytes; size_t size; int idr; };
int video_configure(struct video_config *, const uint8_t *, size_t);
int video_picture(const struct video_config *, const struct maps_frame *, struct picture *);

struct ts_mux {
    void *ctx;
    int (*emit)(void *, const uint8_t *, uint64_t);
    uint64_t groups;
    unsigned pat_cc, pmt_cc, video_cc, null_cc;
    uint8_t group[AVB_TS_GROUP];
    unsigned used;
};
int ts_prime(struct ts_mux *);
int ts_pad_until(struct ts_mux *, uint64_t);
uint64_t ts_time(const struct ts_mux *);
int ts_picture(struct ts_mux *, const struct picture *, uint64_t, int);
#endif
