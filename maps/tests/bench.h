/* SPDX-License-Identifier: MIT */
#ifndef CNS3_MAPS_BENCH_H
#define CNS3_MAPS_BENCH_H
#include "cns3_maps_ring.h"
#include "fake_queue.h"

struct bench {
    struct fake q; /* queue callbacks see the initial member */
    struct maps *m;
    struct maps_stream streams[3];
    struct maps_offer offer;
    uint64_t owner, last_tick;
    int page, paused, foreign, failed_restore, fail_pace, bad_endpoint, no_release, no_map;
    unsigned claims, pauses, restores, disposes, requests, paces, mismatch;
};
static struct maps_identity observed;
static struct maps_sample config;
static int claim(void *ctx, uint64_t gen, struct cp_snapshot *s, struct maps_endpoint *ep)
{
    struct bench *b = ctx;
    assert(!b->owner && gen);
    b->owner = gen;
    b->claims++;
    *s = (struct cp_snapshot){.unit=10, .surface=20, .parameter=30, .endpoint=40,
        .revision=50, .flags=CP_REQUIRED_FLAGS, .fps=10, .original_active=1,
        .map_present=!b->no_map, .page=60};
    if (b->mismatch) s->flags &= ~CP_VERIFIED_ENDPOINT;
    *ep = (struct maps_endpoint){"/dev/video7", "avb-video", 81, 7};
    if (b->bad_endpoint) ep->driver[0]=0;
    return 0;
}
static int pause_native(void *ctx, const struct cp_snapshot *s, uint64_t gen)
{
    struct bench *b = ctx;
    assert(s->unit == 10 && gen == b->owner && !b->paused && b->page);
    b->paused = 1; b->pauses++;
    return 0;
}
static int inspect(void *ctx, const struct cp_snapshot *s, uint64_t gen, struct cp_observation *o)
{
    struct bench *b = ctx;
    assert(s->revision == 50 && gen == b->owner);
    o->position = b->foreign ? CP_FOREIGN_STATE : b->paused ? CP_OWN_PAUSE : CP_AT_BASELINE;
    o->page_confirmed = b->page;
    o->native_released = b->paused && !b->no_release;
    return 0;
}
static int restore(void *ctx, const struct cp_snapshot *s, uint64_t gen)
{
    struct bench *b = ctx;
    assert(s->page == 60 && gen == b->owner && b->paused && !b->foreign);
    assert(s->original_active && s->map_present == (unsigned)!b->no_map);
    assert(b->q.maps == b->q.unmaps && b->q.allocations == b->q.releases);
    assert(b->q.closes >= b->q.allocations && b->q.off == b->q.on);
    b->restores++;
    if (b->failed_restore) return -1;
    b->paused = 0;
    return 0;
}
static int probe(void *ctx, const struct cp_snapshot *s, uint64_t gen)
{
    struct bench *b = ctx;
    assert(gen == b->owner && s->page == 60);
    return b->paused || b->foreign;
}
static void dispose(void *ctx, uint64_t gen)
{
    struct bench *b = ctx;
    assert(gen == b->owner);
    b->disposes++; b->owner = 0;
}
static int pace(void *ctx, uint64_t gen, uint64_t time90)
{
    struct bench *b = ctx;
    assert(b->owner == gen && b->paused && !b->foreign);
    if (time90) assert(time90 > b->last_tick);
    b->last_tick = time90;
    b->paces++;
    return b->fail_pace ? -1 : 0;
}
static void need_idr(void *ctx, uint64_t gen)
{
    struct bench *b = ctx;
    assert(gen == b->offer.generation);
    b->requests++;
}
static void init(struct bench *b)
{
    memset(b, 0, sizeof(*b));
    reset(&b->q); b->page = 1;
    struct maps_host host = {MAPS_ABI,b,io,claim,pause_native,inspect,restore,probe,
                             dispose,pace,need_idr};
    b->m = maps_create(&host);
    assert(b->m);
    b->streams[0] = (struct maps_stream){110, 13, 1280, 720, 60};
    b->streams[1] = (struct maps_stream){111, 14, 1010, 376, 30};
    b->streams[2] = (struct maps_stream){100, 15, 0, 0, 0};
    b->offer = (struct maps_offer){observed, 10, 55, 120000, b->streams, 3,
                                   config.data, config.size};
}
static void arm(struct bench *b)
{
    init(b);
    assert(!maps_arm(b->m, &b->offer) && !b->owner && !b->pauses);
}
static struct maps_status status(struct bench *b)
{
    struct maps_status s;
    assert(!maps_read_status(b->m, &s));
    return s;
}
#endif
