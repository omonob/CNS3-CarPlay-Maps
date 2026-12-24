/* SPDX-License-Identifier: MIT */
#include "cns3_output_session.h"
#include <string.h>

static int valid_ops(const struct cp_ops *o)
{
    return o && o->claim && o->prepare && o->pause && o->inspect &&
        o->writer_start && o->writer_ready && o->writer_stop &&
        o->writer_released && o->restore && o->baseline_probe && o->dispose;
}

int cp_session_init(struct cp_session *s, const struct cp_ops *o, void *ctx)
{
    if (!s || !valid_ops(o)) return CP_BAD_ARGUMENT;
    memset(s, 0, sizeof(*s));
    s->ops = *o;
    s->ctx = ctx;
    s->state = CP_IDLE;
    return CP_OK;
}

static int observation(struct cp_session *s, struct cp_observation *v)
{
    memset(v, 0, sizeof(*v));
    if (s->ops.inspect(s->ctx, &s->baseline, s->generation, v)) return CP_NOT_READY;
    if (v->position < CP_AT_BASELINE || v->position > CP_FOREIGN_STATE) return CP_NOT_READY;
    if (v->position == CP_FOREIGN_STATE) return CP_CHANGED;
    return CP_OK;
}

static int finish(struct cp_session *s)
{
    s->ops.dispose(s->ctx, s->generation);
    s->claimed = s->prepared = s->pause_attempted = s->writer_attempted = 0;
    s->state = CP_RESTORED;
    return CP_OK;
}

/* This is called by the surviving supervisor, not by a dying writer. */
static int recover(struct cp_session *s)
{
    struct cp_observation v;
    int rc;
    if (!s->claimed) return CP_OK;
    s->state = CP_STOPPING;
    if (s->writer_attempted) {
        (void)s->ops.writer_stop(s->ctx, s->generation);
        if (s->ops.writer_released(s->ctx, s->generation)) {
            s->state = CP_RECOVERY_REQUIRED;
            return CP_NOT_RELEASED;
        }
        s->writer_attempted = 0;
    }
    if (s->pause_attempted) {
        rc = observation(s, &v);
        if (rc) {
            s->state = rc == CP_CHANGED ? CP_CONFLICT : CP_RECOVERY_REQUIRED;
            return rc;
        }
        if (v.position == CP_OWN_PAUSE) {
            s->state = CP_RESTORING;
            /* Result alone cannot prove success; original state may have been
             * partially restored even if the adapter returned an error. */
            (void)s->ops.restore(s->ctx, &s->baseline, s->generation);
        }
        if (s->ops.baseline_probe(s->ctx, &s->baseline, s->generation)) {
            rc = observation(s, &v);
            s->state = rc == CP_CHANGED ? CP_CONFLICT : CP_RECOVERY_REQUIRED;
            return rc == CP_CHANGED ? CP_CHANGED : CP_RESTORE_FAILED;
        }
    }
    return finish(s);
}

static int failed_begin(struct cp_session *s, int cause)
{
    int recovery;
    s->last_error = cause;
    recovery = recover(s);
    return recovery ? recovery : cause;
}

int cp_session_begin(struct cp_session *s, uint64_t generation,
                     uint64_t expected_unit, uint64_t now_ms, uint64_t duration_ms)
{
    struct cp_observation v;
    int rc;
    if (!s || !valid_ops(&s->ops) || !generation || !expected_unit ||
        !duration_ms || duration_ms > UINT64_MAX - now_ms) return CP_BAD_ARGUMENT;
    if (s->claimed || (s->state != CP_IDLE && s->state != CP_RESTORED &&
                       s->state != CP_REFUSED)) return CP_BUSY;
    if (generation <= s->generation) return CP_STALE;
    s->generation = generation;
    s->last_ms = now_ms;
    s->deadline_ms = now_ms + duration_ms;
    s->last_error = CP_OK;
    memset(&s->baseline, 0, sizeof(s->baseline));
    s->state = CP_PREPARING;
    if (s->ops.claim(s->ctx, generation, &s->baseline)) {
        s->state = CP_REFUSED;
        return s->last_error = CP_PREFLIGHT;
    }
    s->claimed = 1;
    if (s->baseline.unit != expected_unit || !s->baseline.surface ||
        !s->baseline.parameter || !s->baseline.endpoint ||
        (s->baseline.flags & CP_REQUIRED_FLAGS) != CP_REQUIRED_FLAGS ||
        (s->baseline.original_active && !s->baseline.fps))
        return failed_begin(s, CP_PREFLIGHT);
    rc = observation(s, &v);
    if (rc || v.position != CP_AT_BASELINE || !v.page_confirmed)
        return failed_begin(s, rc ? rc : CP_NOT_READY);
    /* Mark attempts before callbacks: even a failed operation can allocate. */
    s->prepared = 1;
    if (s->ops.prepare(s->ctx, generation)) return failed_begin(s, CP_PREPARE_FAILED);
    s->state = CP_PAUSING;
    s->pause_attempted = 1;
    if (s->ops.pause(s->ctx, &s->baseline, generation)) return failed_begin(s, CP_PAUSE_FAILED);
    rc = observation(s, &v);
    if (rc || v.position != CP_OWN_PAUSE || !v.native_released || !v.page_confirmed)
        return failed_begin(s, rc ? rc : CP_NOT_RELEASED);
    s->writer_attempted = 1;
    if (s->ops.writer_start(s->ctx, generation) || s->ops.writer_ready(s->ctx, generation))
        return failed_begin(s, CP_WRITER_FAILED);
    /* Catch foreign changes during allocation. Adapter guards remain needed. */
    rc = observation(s, &v);
    if (rc || v.position != CP_OWN_PAUSE || !v.native_released || !v.page_confirmed)
        return failed_begin(s, rc ? rc : CP_NOT_READY);
    s->state = CP_ACTIVE;
    return CP_OK;
}

int cp_session_stop(struct cp_session *s, uint64_t generation)
{
    if (!s) return CP_BAD_ARGUMENT;
    if (generation != s->generation) return CP_STALE;
    if (s->state == CP_RESTORED || s->state == CP_IDLE || s->state == CP_REFUSED) return CP_OK;
    if (s->state == CP_CONFLICT) return CP_CHANGED;
    return recover(s);
}

int cp_session_recover(struct cp_session *s, uint64_t generation)
{
    if (!s) return CP_BAD_ARGUMENT;
    if (generation != s->generation) return CP_STALE;
    if (s->state == CP_CONFLICT) return CP_CHANGED;
    if (s->state != CP_RECOVERY_REQUIRED) return CP_BAD_ARGUMENT;
    return recover(s);
}

int cp_session_tick(struct cp_session *s, uint64_t generation, uint64_t now_ms)
{
    struct cp_observation v;
    int rc;
    if (!s) return CP_BAD_ARGUMENT;
    if (generation != s->generation) return CP_STALE;
    if (s->state != CP_ACTIVE) return CP_BAD_ARGUMENT;
    if (now_ms < s->last_ms) return failed_begin(s, CP_BAD_ARGUMENT);
    s->last_ms = now_ms;
    if (now_ms >= s->deadline_ms) return failed_begin(s, CP_EXPIRED);
    rc = observation(s, &v);
    if (rc || v.position != CP_OWN_PAUSE || !v.native_released || !v.page_confirmed)
        return failed_begin(s, rc ? rc : CP_NOT_READY);
    if (s->ops.writer_ready(s->ctx, generation)) return failed_begin(s, CP_WRITER_FAILED);
    return CP_OK;
}

int cp_session_worker_lost(struct cp_session *s, uint64_t generation)
{
    if (!s) return CP_BAD_ARGUMENT;
    if (generation != s->generation) return CP_STALE;
    if (s->state != CP_ACTIVE) return CP_BAD_ARGUMENT;
    return failed_begin(s, CP_WRITER_FAILED);
}

const char *cp_state_name(enum cp_state state)
{
    static const char *const names[] = {"idle", "preparing", "pausing", "active",
        "stopping", "restoring", "restored", "refused", "recovery-required", "conflict"};
    return state >= CP_IDLE && state <= CP_CONFLICT ? names[state] : "invalid";
}
