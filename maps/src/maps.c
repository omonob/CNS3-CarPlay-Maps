/* SPDX-License-Identifier: MIT */
#include "video.h"
#include "build_identity.h"
#include <stdlib.h>
#include <string.h>

static const struct maps_identity identity = MAPS_BUILD_IDENTITY;
const struct maps_identity *maps_build_identity(void) { return &identity; }

const struct maps_display *maps_display_request(void)
{
    static const struct maps_display display = {
        MAPS_ALT, MAPS_WIDTH, MAPS_HEIGHT, 30, 1024, 384,
        "320", "maps:/car/instrumentcluster/map"
    };
    return &display;
}

struct maps {
    struct maps_host host;
    struct cp_session session;
    struct avb_output queue;
    struct maps_endpoint endpoint;
    struct video_config config;
    struct ts_mux mux;
    struct maps_status status;
    uint64_t unit, connection, deadline, last_now, last_picture;
    uint64_t last_pts, last_target, start_ms;
    uint32_t last_seq;
    int idr_notified, graceful, drain_failed;
};

static int match(const struct maps_identity *id)
{
    return id->external && id->mu && id->release && id->package && id->components_sha256 &&
        !strcmp(id->external, identity.external) && !strcmp(id->mu, identity.mu) &&
        !strcmp(id->release, identity.release) && !strcmp(id->package, identity.package) &&
        !strcmp(id->components_sha256, identity.components_sha256);
}

static uint64_t now_ms(const struct maps *m)
{
    return m->host.queue.now_ms(m->host.ctx);
}

static int observe(struct maps *m, struct cp_observation *o)
{
    memset(o, 0, sizeof(*o));
    return m->host.inspect(m->host.ctx, &m->session.baseline, m->status.generation, o);
}

static int lease_current(struct maps *m)
{
    uint64_t now = now_ms(m);
    if (now < m->last_now || now >= m->deadline) return 0;
    m->last_now = now;
    return 1;
}

/* The driver may have waited for a reusable buffer or retried a request.
 * Check the lease again before QBUF/STREAMON, never before cleanup calls. */
static int before_submit(void *ctx)
{
    struct maps *m = ctx;
    uint64_t previous = m->last_now;
    if (!lease_current(m)) return -1;
    if (previous != m->last_now) {
        struct cp_observation o;
        if (observe(m, &o) || !o.page_confirmed || !o.native_released ||
            o.position != CP_OWN_PAUSE || !lease_current(m)) return -1;
    }
    return 0;
}

static int emit(void *ctx, const uint8_t *group, uint64_t time90)
{
    struct maps *m = ctx;
    if (m->host.pace(m->host.ctx, m->status.generation, time90)) return -1;
    if (!lease_current(m)) return -1;
    /* Also poll during long access units, not only between pictures. */
    if (m->mux.groups % 25 == 0) {
        struct cp_observation o;
        if (observe(m, &o) || !o.page_confirmed || !o.native_released ||
            o.position != CP_OWN_PAUSE) return -1;
    }
    return avb_output_write(&m->queue, group, AVB_TS_GROUP);
}

static int claim(void *ctx, uint64_t g, struct cp_snapshot *s)
{
    struct maps *m = ctx;
    memset(&m->endpoint, 0, sizeof(m->endpoint));
    return m->host.claim(m->host.ctx, g, s, &m->endpoint);
}

static int prepare(void *ctx, uint64_t g)
{
    struct maps *m = ctx;
    struct maps_endpoint *ep = &m->endpoint;
    if (m->status.generation != g || !m->session.baseline.revision ||
        !m->session.baseline.page || !ep->major_id || !ep->driver[0] ||
        !memchr(ep->path, 0, sizeof(ep->path)) || !memchr(ep->driver, 0, sizeof(ep->driver)) ||
        strncmp(ep->path, "/dev/video", 10) || !ep->path[10] ||
        strspn(ep->path + 10, "0123456789") != strlen(ep->path + 10)) return -1;
    return 0;
}

static int pause_native(void *ctx, const struct cp_snapshot *s, uint64_t g)
{
    struct maps *m = ctx;
    if (!lease_current(m)) return -1;
    return m->host.pause(m->host.ctx, s, g);
}

static int inspect(void *ctx, const struct cp_snapshot *s, uint64_t g, struct cp_observation *o)
{
    struct maps *m = ctx;
    return m->host.inspect(m->host.ctx, s, g, o);
}

static int writer_start(void *ctx, uint64_t g)
{
    struct maps *m = ctx;
    const struct maps_endpoint *ep = &m->endpoint;
    if (m->status.generation != g || !lease_current(m) ||
        avb_output_open(&m->queue, ep->path, ep->major_id, ep->minor_id, ep->driver)) return -1;
    return ts_prime(&m->mux);
}

static int writer_ready(void *ctx, uint64_t g)
{
    struct maps *m = ctx;
    return g == m->status.generation && m->queue.started && m->queue.fd >= 0 ? 0 : -1;
}

static int writer_stop(void *ctx, uint64_t g)
{
    struct maps *m = ctx;
    if (m->status.generation != g) return -1;
    if (m->graceful && m->queue.started && avb_output_drain(&m->queue))
        m->drain_failed = 1;
    return avb_output_close(&m->queue);
}

static int writer_released(void *ctx, uint64_t g)
{
    struct maps *m = ctx;
    return m->status.generation == g && avb_output_released(&m->queue) ? 0 : -1;
}

static int restore(void *ctx, const struct cp_snapshot *s, uint64_t g)
{
    struct maps *m = ctx;
    if (writer_released(ctx, g)) return -1;
    return m->host.restore(m->host.ctx, s, g);
}

static int probe(void *ctx, const struct cp_snapshot *s, uint64_t g)
{
    struct maps *m = ctx;
    return m->host.baseline_probe(m->host.ctx, s, g);
}

static void dispose(void *ctx, uint64_t g)
{
    struct maps *m = ctx;
    m->host.dispose(m->host.ctx, g);
}

struct maps *maps_create(const struct maps_host *host)
{
    static const struct cp_ops ops = {
        claim, prepare, pause_native, inspect, writer_start, writer_ready,
        writer_stop, writer_released, restore, probe, dispose
    };
    if (!host || host->abi != MAPS_ABI || !host->claim || !host->pause || !host->inspect ||
        !host->restore || !host->baseline_probe || !host->dispose || !host->pace ||
        !host->request_idr) return NULL;
    struct maps *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->host = *host;
    if (cp_session_init(&m->session, &ops, m) ||
        avb_output_init(&m->queue, &host->queue, host->ctx, 100)) {
        free(m);
        return NULL;
    }
    m->queue.before_submit = before_submit;
    m->queue.guard_context = m;
    return m;
}

int maps_arm(struct maps *m, const struct maps_offer *o)
{
    if (!m || !o || !o->generation || !o->unit || !o->lease_ms) return CP_BAD_ARGUMENT;
    if (m->status.armed || m->session.claimed || !avb_output_released(&m->queue)) return CP_BUSY;
    if (o->generation <= m->status.generation) return CP_STALE;
    if (!match(&o->observed)) return MAPS_PROFILE;
    if (!o->streams || !o->count || o->count > MAPS_MAX_STREAMS) return MAPS_SELECTION;
    const struct maps_stream *alt = NULL;
    for (size_t i = 0; i < o->count; ++i) {
        if (o->streams[i].type != MAPS_ALT) continue;
        if (alt) return MAPS_SELECTION;
        alt = &o->streams[i];
    }
    if (!alt || !alt->connection) return MAPS_SELECTION;
    if (alt->width != MAPS_WIDTH || alt->height != MAPS_HEIGHT ||
        !alt->fps_limit || alt->fps_limit > maps_display_request()->max_fps) return MAPS_FORMAT;
    uint64_t now = now_ms(m);
    if (o->lease_ms > UINT64_MAX - now) return CP_BAD_ARGUMENT;
    if (video_configure(&m->config, o->avcc, o->avcc_size)) return MAPS_FORMAT;
    m->unit = o->unit;
    m->connection = alt->connection;
    m->status = (struct maps_status){.generation=o->generation, .armed=1, .waiting_idr=1};
    m->deadline = now + o->lease_ms;
    m->last_now = m->last_picture = now;
    m->last_seq = 0;
    m->last_pts = m->last_target = 0;
    m->graceful = m->drain_failed = m->idr_notified = 0;
    m->mux = (struct ts_mux){.ctx=m, .emit=emit};
    m->queue.buffers_returned = m->queue.buffers_submitted = m->queue.bytes_submitted = 0;
    return MAPS_OK;
}

/* End this generation; no implicit retry of an operation that lost ownership. */
static int finish(struct maps *m, int cause)
{
    int rc = CP_OK;
    m->graceful = !cause;
    if (m->session.state == CP_ACTIVE)
        rc = cp_session_stop(&m->session, m->status.generation);
    m->status.armed = m->status.waiting_idr = 0;
    memset(&m->config, 0, sizeof(m->config));
    if (!rc && m->session.state == CP_CONFLICT) rc = CP_CHANGED;
    if (!rc && m->drain_failed) rc = MAPS_IO;
    return m->status.last_error = rc ? rc : cause;
}

static int check_live(struct maps *m, uint64_t g)
{
    if (!m || !g) return CP_BAD_ARGUMENT;
    if (!m->status.armed || g != m->status.generation) return CP_STALE;
    uint64_t now = now_ms(m);
    if (now < m->last_now) return finish(m, CP_BAD_ARGUMENT);
    m->last_now = now;
    if (now >= m->deadline) return finish(m, CP_EXPIRED);
    if (now - m->last_picture >= MAPS_IDLE_MS) return finish(m, MAPS_NO_INPUT);
    if (m->session.state == CP_ACTIVE) {
        int rc = cp_session_tick(&m->session, g, now);
        if (rc) return finish(m, rc);
    }
    return MAPS_OK;
}

int maps_poll(struct maps *m, uint64_t g)
{
    int rc = check_live(m, g);
    if (rc || m->session.state != CP_ACTIVE) return rc;
    /* The host should tick even during still maps. Keep TS time moving with
     * PSI/PCR and null packets, never duplicate a video frame or extend a lease. */
    uint64_t elapsed = m->last_now - m->start_ms;
    if (elapsed > UINT64_MAX / 90 || ts_pad_until(&m->mux, elapsed * 90))
        return finish(m, MAPS_IO);
    return MAPS_OK;
}

int maps_check_config(struct maps *m, uint64_t g, uint64_t connection,
                      const uint8_t *avcc, size_t size)
{
    if (!m || !g) return CP_BAD_ARGUMENT;
    if (!m->status.armed || g != m->status.generation) return CP_STALE;
    if (connection != m->connection) return MAPS_OTHER_STREAM;
    int rc = check_live(m, g);
    if (rc) return rc;
    struct video_config next;
    if (video_configure(&next, avcc, size) ||
        next.length_size != m->config.length_size ||
        next.sps_size != m->config.sps_size || next.pps_size != m->config.pps_size ||
        memcmp(next.sps, m->config.sps, next.sps_size) ||
        memcmp(next.pps, m->config.pps, next.pps_size)) return finish(m, MAPS_FORMAT);
    return MAPS_OK;
}

static int need_idr(struct maps *m)
{
    m->status.waiting_idr = 1;
    m->status.skipped_frames++;
    if (!m->idr_notified) {
        m->idr_notified = 1;
        m->status.idr_requests++;
        m->host.request_idr(m->host.ctx, m->status.generation);
    }
    return MAPS_NEED_IDR;
}

int maps_push(struct maps *m, const struct maps_frame *f)
{
    if (!m || !f) return CP_BAD_ARGUMENT;
    if (!m->status.armed || m->status.generation != f->generation) return CP_STALE;
    if (f->type != MAPS_ALT || f->connection != m->connection) return MAPS_OTHER_STREAM;
    int rc = check_live(m, f->generation);
    if (rc) return rc;
    if (!f->sequence || (m->last_seq && (int32_t)(f->sequence - m->last_seq) <= 0))
        return CP_STALE;
    struct picture pic;
    if (video_picture(&m->config, f, &pic)) return finish(m, MAPS_INVALID_AU);
    uint32_t expected = m->last_seq == UINT32_MAX ? 1 : m->last_seq + 1;
    uint64_t dt = f->pts90k - m->last_pts;
    int gap = m->status.waiting_idr || expected != f->sequence || !dt || dt > 90000;
    uint64_t target = m->last_target + dt;
    uint64_t cursor = ts_time(&m->mux);
    if (target < m->last_target || (cursor > target && cursor - target > 4500)) gap = 1;
    if (gap && !pic.idr) {
        m->last_seq = f->sequence; /* Never accept a delayed older IDR. */
        free(pic.bytes);
        return need_idr(m);
    }
    if (!m->status.submitted_frames) {
        uint64_t now = m->last_now;
        m->start_ms = now;
        rc = cp_session_begin(&m->session, f->generation, m->unit, now, m->deadline - now);
        if (rc) { free(pic.bytes); return finish(m, rc); }
        target = 0;
    } else if (gap) {
        /* Start a fresh, monotonic epoch only on a genuine IDR. */
        target = cursor > m->last_target + 3000 ? cursor : m->last_target + 3000;
    }
    rc = ts_picture(&m->mux, &pic, target, gap && m->status.submitted_frames);
    free(pic.bytes);
    if (rc) return finish(m, MAPS_IO);
    m->last_seq = f->sequence;
    m->last_pts = f->pts90k;
    m->last_target = target;
    m->last_picture = m->last_now;
    m->status.submitted_frames++;
    m->status.keyframes += f->idr;
    m->status.waiting_idr = m->idr_notified = 0;
    return MAPS_OK;
}

int maps_teardown(struct maps *m, uint64_t g, uint32_t type, uint64_t connection)
{
    if (!m || !g || (!type && connection)) return CP_BAD_ARGUMENT;
    if (m->status.generation != g) return CP_STALE;
    if (type && (type != MAPS_ALT || connection != m->connection)) return MAPS_OTHER_STREAM;
    if (!m->status.armed)
        return m->session.claimed ? m->status.last_error : MAPS_OK;
    return finish(m, MAPS_OK);
}

int maps_recover(struct maps *m, uint64_t g)
{
    if (!m || !g) return CP_BAD_ARGUMENT;
    if (m->status.generation != g) return CP_STALE;
    if (m->session.state != CP_RECOVERY_REQUIRED) return CP_BAD_ARGUMENT;
    m->graceful = 0;
    return m->status.last_error = cp_session_recover(&m->session, g);
}

int maps_read_status(const struct maps *m, struct maps_status *s)
{
    if (!m || !s) return CP_BAD_ARGUMENT;
    *s = m->status;
    s->output = m->session.generation == m->status.generation ? m->session.state : CP_IDLE;
    s->groups = m->mux.groups;
    s->buffers_submitted = m->queue.buffers_submitted;
    s->buffers_returned = m->queue.buffers_returned;
    s->released = avb_output_released(&m->queue);
    return MAPS_OK;
}

int maps_destroy(struct maps *m)
{
    if (!m) return CP_BAD_ARGUMENT;
    if (m->status.armed || !avb_output_released(&m->queue)) return CP_BUSY;
    /* On a conflict leave the foreign state alone and drop only our lease. */
    if (m->session.claimed && m->session.state == CP_CONFLICT)
        dispose(m, m->status.generation);
    else if (m->session.claimed) return CP_BUSY;
    free(m);
    return MAPS_OK;
}
