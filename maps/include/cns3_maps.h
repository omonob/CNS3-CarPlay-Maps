/* SPDX-License-Identifier: MIT
 * R76: post-negotiation video bridge. No firmware patching, login, transport
 * listener or implicit device backend. Single owner; callbacks must not reenter.
 */
#ifndef CNS3_MAPS_H
#define CNS3_MAPS_H
#include "cns3_avb_queue.h"
#include "cns3_output_session.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAPS_ABI 1u
#define MAPS_ALT 111u
#define MAPS_WIDTH 1010u
#define MAPS_HEIGHT 376u
#define MAPS_MAX_AU (2u * 1024u * 1024u)
#define MAPS_MAX_STREAMS 64u
#define MAPS_IDLE_MS 2000u

enum maps_result {
    MAPS_OK = 0, MAPS_OTHER_STREAM = 1, MAPS_NEED_IDR = 2,
    MAPS_PROFILE = -101, MAPS_SELECTION = -102, MAPS_FORMAT = -103,
    MAPS_INVALID_AU = -104, MAPS_IO = -105, MAPS_NO_INPUT = -106
}; /* CP_* negatives from the output coordinator are also possible. */

struct maps_identity {
    const char *external, *mu, *release, *package, *components_sha256;
};

struct maps_stream {
    uint32_t type;
    uint64_t connection;
    uint32_t width, height, fps_limit;
};

/* Read-only request data for the host's authorized display API. The host
 * owns negotiation; this API never changes the main screen's properties. */
struct maps_display {
    uint32_t type, width, height, max_fps, panel_width, panel_height;
    const char *cluster, *initial_url;
};

struct maps_offer {
    /* Independently observed identity from profiles.py; not a permission grant. */
    struct maps_identity observed;
    uint64_t unit, generation, lease_ms;
    const struct maps_stream *streams;
    size_t count;
    const uint8_t *avcc; /* One AVCDecoderConfigurationRecord; copied on arm. */
    size_t avcc_size;
};

struct maps_frame {
    uint64_t generation, connection, pts90k;
    uint32_t type, sequence;
    int idr; /* 0 or 1, checked against NAL contents. */
    const uint8_t *data; /* One complete AVCC access unit; immutable until return. */
    size_t size;
};

struct maps_endpoint {
    char path[33], driver[16];
    unsigned major_id, minor_id;
};

/* Native callbacks follow the cp_snapshot contract in cns3_output_session.h.
 * claim must bind endpoint and baseline to the same current, exclusive lease.
 * inspect must use independent fresh observations; never infer page from video.
 * pace uses a relative 90 kHz output clock (zero at first group). In replay
 * it advances virtual time; in a host adapter enforce a bounded deadline.
 * request_idr notifies the supplying app once per gap, not a wire command.
 */
struct maps_host {
    uint32_t abi;
    void *ctx;
    struct avb_io queue;
    int (*claim)(void *, uint64_t, struct cp_snapshot *, struct maps_endpoint *);
    int (*pause)(void *, const struct cp_snapshot *, uint64_t);
    int (*inspect)(void *, const struct cp_snapshot *, uint64_t, struct cp_observation *);
    int (*restore)(void *, const struct cp_snapshot *, uint64_t);
    int (*baseline_probe)(void *, const struct cp_snapshot *, uint64_t);
    void (*dispose)(void *, uint64_t);
    int (*pace)(void *, uint64_t, uint64_t);
    void (*request_idr)(void *, uint64_t);
};

struct maps_status {
    uint64_t generation, submitted_frames, skipped_frames, keyframes, idr_requests;
    uint64_t groups, buffers_submitted, buffers_returned;
    enum cp_state output;
    unsigned armed, waiting_idr, released;
    int last_error;
};

struct maps;
const struct maps_identity *maps_build_identity(void);
const struct maps_display *maps_display_request(void);
struct maps *maps_create(const struct maps_host *);
int maps_arm(struct maps *, const struct maps_offer *);
/* Repeated config notifications are common at IDRs. A format change ends
 * this lease; require a new generation and a new confirmed offer. */
int maps_check_config(struct maps *, uint64_t generation, uint64_t connection,
                      const uint8_t *avcc, size_t size);
int maps_push(struct maps *, const struct maps_frame *);
int maps_poll(struct maps *, uint64_t generation);
/* Full teardown: type=0, connection=0. A different stream is left untouched. */
int maps_teardown(struct maps *, uint64_t generation, uint32_t type, uint64_t connection);
int maps_recover(struct maps *, uint64_t generation);
int maps_read_status(const struct maps *, struct maps_status *);
/* Never discards a live or unreleased queue. Stop and inspect first. */
int maps_destroy(struct maps *);

#ifdef __cplusplus
}
#endif
#endif
