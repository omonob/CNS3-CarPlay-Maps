/* SPDX-License-Identifier: MIT
 * Portable coordinator prototype. No device, network, RSI or firmware calls.
 */
#ifndef CNS3_OUTPUT_SESSION_H
#define CNS3_OUTPUT_SESSION_H
#include <stdint.h>

enum cp_state {
    CP_IDLE, CP_PREPARING, CP_PAUSING, CP_ACTIVE, CP_STOPPING,
    CP_RESTORING, CP_RESTORED, CP_REFUSED, CP_RECOVERY_REQUIRED, CP_CONFLICT
};
enum cp_position { CP_AT_BASELINE, CP_OWN_PAUSE, CP_FOREIGN_STATE };
enum cp_error {
    CP_OK = 0, CP_BAD_ARGUMENT = -1, CP_BUSY = -2, CP_STALE = -3,
    CP_PREFLIGHT = -4, CP_PREPARE_FAILED = -5, CP_PAUSE_FAILED = -6,
    CP_NOT_RELEASED = -7, CP_WRITER_FAILED = -8, CP_RESTORE_FAILED = -9,
    CP_CHANGED = -10, CP_NOT_READY = -11, CP_EXPIRED = -12
};
#define CP_COMPLETE_SNAPSHOT 1u
#define CP_AUTHORIZED       2u
#define CP_EXCLUSIVE_TARGET 4u
#define CP_VERIFIED_ENDPOINT 8u
#define CP_REQUIRED_FLAGS   15u

struct cp_snapshot {
    /* Coordination summary, NOT an OEM DTO or a complete RSI JSON snapshot.
     * The adapter retains the full immutable recovery journal in its context:
     * geometry, references, stream parameters, reverse associations, observed
     * resource state and page state, bound to unit + generation + revision.
     * CP_COMPLETE_SNAPSHOT attests to that adapter-side journal. */
    uint64_t unit, surface, parameter, endpoint, revision;
    unsigned flags, fps, original_active, map_present;
    /* page identifies the baseline, not a guessed BAP command. */
    uint64_t page;
};
struct cp_observation {
    enum cp_position position;
    unsigned native_released, page_confirmed;
};

/* Adapter contract, NOT names or ABI of any OEM interface:
 * - claim failure is side-effect free; success locks this target and returns a
 *   complete, fresh, same-unit snapshot. No map application is required.
 * - prepare/dispose touch only our resources, never the native output.
 * - pause/restore are generation-bound, guarded mutations. Failure can mean
 *   partial success, so inspect/baseline_probe must independently verify it.
 * - inspect distinguishes OUR paused state from another controller's change.
 * - page_confirmed must be real evidence, never synthesized by this library.
 * - writer_ready means started/queued output, not PID alive or visible pixels.
 * - writer_released verifies queue, mappings, descriptors and worker are gone.
 * - restore must itself recheck ownership, preventing a check/write race.
 * If a real adapter cannot meet these contracts it must refuse, not emulate
 * authorization, page acknowledgement, atomicity or resource ownership.
 * All callbacks are bounded; one supervising thread serializes this API.
 */
struct cp_ops {
    int (*claim)(void *, uint64_t, struct cp_snapshot *);
    int (*prepare)(void *, uint64_t);
    int (*pause)(void *, const struct cp_snapshot *, uint64_t);
    int (*inspect)(void *, const struct cp_snapshot *, uint64_t, struct cp_observation *);
    int (*writer_start)(void *, uint64_t);
    int (*writer_ready)(void *, uint64_t);
    int (*writer_stop)(void *, uint64_t);
    int (*writer_released)(void *, uint64_t);
    int (*restore)(void *, const struct cp_snapshot *, uint64_t);
    int (*baseline_probe)(void *, const struct cp_snapshot *, uint64_t);
    void (*dispose)(void *, uint64_t);
};
struct cp_session {
    struct cp_ops ops;
    void *ctx;
    struct cp_snapshot baseline;
    enum cp_state state;
    uint64_t generation, deadline_ms, last_ms;
    unsigned claimed, prepared, pause_attempted, writer_attempted;
    int last_error;
};
int cp_session_init(struct cp_session *, const struct cp_ops *, void *);
int cp_session_begin(struct cp_session *, uint64_t generation,
                     uint64_t expected_unit, uint64_t now_ms, uint64_t duration_ms);
int cp_session_stop(struct cp_session *, uint64_t generation);
int cp_session_recover(struct cp_session *, uint64_t generation);
int cp_session_tick(struct cp_session *, uint64_t generation, uint64_t now_ms);
int cp_session_worker_lost(struct cp_session *, uint64_t generation);
const char *cp_state_name(enum cp_state);
#endif
