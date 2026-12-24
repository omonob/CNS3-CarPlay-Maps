/* SPDX-License-Identifier: MIT
 * Adapter for caller-owned *snapshots* of the project's existing frame ABI.
 * Supply a stable snapshot or serialize producer/reader. This header does not
 * create, discover, map or open shared memory, and grants no ownership.
 */
#ifndef CNS3_MAPS_RING_H
#define CNS3_MAPS_RING_H
#include "cns3_maps.h"
#include "altscreen_frame_protocol.h"
#include <string.h>

enum { MAPS_RING_PENDING = 3, MAPS_RING_OVERRUN = -107 };
struct maps_sample {
    uint32_t type, sequence, flags;
    uint64_t pts90k;
    size_t size;
    uint8_t data[ALT_FRAME_RING_SLOT_DATA_MAX];
};

static inline int maps_ring_read(const AltFrameRing *ring, size_t bytes,
                                 uint32_t generation, uint32_t wanted,
                                 struct maps_sample *dst)
{
    if (!ring || !dst || !wanted || !generation || bytes != sizeof(*ring))
        return CP_BAD_ARGUMENT;
    if (ring->magic != ALT_FRAME_RING_MAGIC || ring->version != ALT_FRAME_RING_VERSION ||
        generation != ring->generation) return CP_STALE;
    uint32_t high = ring->write_sequence;
    if (!high || (int32_t)(high - wanted) < 0) return MAPS_RING_PENDING;
    if (high - wanted >= ALT_FRAME_RING_SLOT_COUNT) return MAPS_RING_OVERRUN;
    const AltFrameRingSlot *slot = &ring->slots[(wanted - 1) % ALT_FRAME_RING_SLOT_COUNT];
    if (slot->committed_sequence != wanted) return MAPS_RING_PENDING;
    size_t n = slot->size;
    if (!n || n > sizeof(dst->data) ||
        (slot->type != ALT_FRAME_TYPE_CONFIG && slot->type != ALT_FRAME_TYPE_VIDEO) ||
        (slot->flags & ~ALT_FRAME_FLAG_KEYFRAME)) return MAPS_INVALID_AU;
    dst->size = n;
    dst->type = slot->type;
    dst->sequence = slot->source_sequence;
    dst->flags = slot->flags;
    /* Project ring uses 32.32 media timestamps, not integer nanoseconds. */
    dst->pts90k = (uint64_t)slot->media_timestamp_hi * 90000u +
        (((uint64_t)slot->media_timestamp_lo * 90000u + (1u << 31)) >> 32);
    memcpy(dst->data, slot->data, n);
    if (slot->committed_sequence != wanted || ring->generation != generation) {
        dst->size = 0;
        return CP_STALE;
    }
    return MAPS_OK;
}

/* After maps_arm, supply the same confirmed type-111 producer only. A ring
 * slot has no session ID or ownership proof; the host must bind those. */
static inline int maps_ring_submit(struct maps *m, uint64_t generation,
                                   uint64_t connection, const struct maps_sample *sample)
{
    if (!sample || !sample->size || sample->size > sizeof(sample->data))
        return CP_BAD_ARGUMENT;
    if (sample->type == ALT_FRAME_TYPE_CONFIG)
        return maps_check_config(m, generation, connection, sample->data, sample->size);
    if (sample->type != ALT_FRAME_TYPE_VIDEO ||
        (sample->flags & ~ALT_FRAME_FLAG_KEYFRAME)) return MAPS_INVALID_AU;
    const struct maps_frame f = {generation, connection, sample->pts90k,
        MAPS_ALT, sample->sequence, !!(sample->flags & ALT_FRAME_FLAG_KEYFRAME),
        sample->data, sample->size};
    return maps_push(m, &f);
}
#endif
