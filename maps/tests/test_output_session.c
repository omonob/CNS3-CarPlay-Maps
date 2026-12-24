/* SPDX-License-Identifier: MIT -- entirely synthetic adapters, no device IO. */
#include "cns3_output_session.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct mock {
    struct cp_snapshot base;
    uint64_t owner;
    enum cp_position pos;
    unsigned native_released, page, writer, prepared;
    unsigned claims, pauses, starts, stops, restores, disposes, inspections;
    int fail_claim, fail_prepare, fail_pause, pause_no_effect, fail_inspect;
    int no_release, fail_start, fail_ready, stuck_writer, fail_restore;
    int false_restore_success, fail_baseline, foreign_at_restore, foreign_on_start;
    int page_after_pause, stop_error_but_released, restore_error_but_done;
    char events[128];
    unsigned nevents;
};
static void event(struct mock *m, char c)
{
    assert(m->nevents + 1 < sizeof(m->events));
    m->events[m->nevents++] = c;
    m->events[m->nevents] = 0;
}
static void same(struct mock *m, uint64_t g) { assert(m->owner == g && g); }
static int claim(void *p, uint64_t g, struct cp_snapshot *s)
{
    struct mock *m=p; ++m->claims; event(m,'C');
    if (m->owner || m->fail_claim) return -1;
    m->owner=g; *s=m->base; return 0;
}
static int prepare(void *p, uint64_t g)
{
    struct mock *m=p; same(m,g); event(m,'P');
    assert(m->pos==CP_AT_BASELINE && !m->writer);
    m->prepared=1; return m->fail_prepare ? -1 : 0;
}
static int pause_native(void *p, const struct cp_snapshot *s, uint64_t g)
{
    struct mock *m=p; same(m,g); assert(!memcmp(s,&m->base,sizeof(*s)));
    ++m->pauses; event(m,'N');
    if (!m->pause_no_effect) {
        m->pos=CP_OWN_PAUSE; m->native_released=!m->no_release;
        if (m->page_after_pause) m->page=0;
    }
    return m->fail_pause ? -1 : 0;
}
static int inspect(void *p, const struct cp_snapshot *s, uint64_t g, struct cp_observation *o)
{
    struct mock *m=p; same(m,g); (void)s; ++m->inspections; event(m,'I');
    if (m->fail_inspect) return -1;
    o->position=m->pos; o->native_released=m->native_released; o->page_confirmed=m->page;
    return 0;
}
static int writer_start(void *p, uint64_t g)
{
    struct mock *m=p; same(m,g); event(m,'W'); ++m->starts;
    assert(m->pos==CP_OWN_PAUSE && m->native_released && m->prepared && m->page);
    m->writer=1; if (m->foreign_on_start) m->pos=CP_FOREIGN_STATE;
    return m->fail_start ? -1 : 0;
}
static int ready(void *p, uint64_t g)
{
    struct mock *m=p; same(m,g); event(m,'Q');
    return !m->writer || m->fail_ready ? -1 : 0;
}
static int stop(void *p, uint64_t g)
{
    struct mock *m=p; same(m,g); event(m,'S'); ++m->stops;
    if (!m->stuck_writer) m->writer=0;
    return m->stuck_writer || m->stop_error_but_released ? -1 : 0;
}
static int released(void *p, uint64_t g)
{
    struct mock *m=p; same(m,g); event(m,'L'); return m->writer ? -1 : 0;
}
static int restore(void *p, const struct cp_snapshot *s, uint64_t g)
{
    struct mock *m=p; same(m,g); assert(!memcmp(s,&m->base,sizeof(*s)));
    event(m,'R'); ++m->restores; assert(!m->writer);
    if (m->foreign_at_restore) { m->pos=CP_FOREIGN_STATE; return -1; }
    assert(m->pos==CP_OWN_PAUSE);
    if (m->fail_restore || m->false_restore_success) return m->fail_restore ? -1 : 0;
    m->pos=CP_AT_BASELINE; m->native_released=!m->base.original_active;
    m->page=1; return m->restore_error_but_done ? -1 : 0;
}
static int baseline(void *p, const struct cp_snapshot *s, uint64_t g)
{
    struct mock *m=p; same(m,g); (void)s; event(m,'B');
    return m->fail_baseline || m->pos!=CP_AT_BASELINE || m->writer ? -1 : 0;
}
static void dispose(void *p, uint64_t g)
{
    struct mock *m=p; same(m,g); event(m,'D');
    assert(!m->writer && m->pos==CP_AT_BASELINE);
    m->prepared=0; m->owner=0; ++m->disposes;
}
static const struct cp_ops ops={claim,prepare,pause_native,inspect,writer_start,
    ready,stop,released,restore,baseline,dispose};
static struct mock mock;
static struct cp_session session;
static unsigned passed;
static void reset(void)
{
    memset(&mock,0,sizeof(mock));
    mock.base=(struct cp_snapshot){.unit=0x1234,.surface=12,.parameter=23,
        .endpoint=34,.revision=42,.flags=CP_REQUIRED_FLAGS,.fps=30,
        .original_active=1,.map_present=0,.page=19};
    mock.page=1;
    assert(cp_session_init(&session,&ops,&mock)==0);
}
static int begin(void) { return cp_session_begin(&session,1,0x1234,1000,500); }
static void done(const char *name)
{
    printf("PASS %s state=%s trace=%s\n",name,cp_state_name(session.state),mock.events);
    ++passed;
}
static void fully_restored(void)
{
    assert(session.state==CP_RESTORED && !mock.writer && !mock.owner && !mock.prepared);
    assert(mock.pos==CP_AT_BASELINE && mock.disposes==1);
}

int main(void)
{
    unsigned n;
    reset(); assert(begin()==0); assert(cp_session_stop(&session,1)==0);
    fully_restored(); assert(strstr(mock.events,"SLIRBD")); done("no-map-active-output-cycle");
    reset(); mock.base.map_present=1; assert(begin()==0); assert(cp_session_stop(&session,1)==0);
    fully_restored(); done("map-present-same-lifecycle");
    reset(); mock.base.original_active=0; mock.base.fps=0; mock.native_released=1;
    assert(begin()==0); assert(cp_session_stop(&session,1)==0); fully_restored(); done("idle-baseline-restored-as-idle");
    reset(); mock.fail_claim=1; assert(begin()==CP_PREFLIGHT);
    assert(!mock.pauses && !mock.starts && !mock.disposes); done("claim-refused-no-effects");
    reset(); mock.owner=99; assert(begin()==CP_PREFLIGHT && mock.owner==99); done("foreign-lease-not-touched");
    for(n=0;n<4;++n) {
        reset(); mock.base.flags &= ~(1u<<n); assert(begin()==CP_PREFLIGHT);
        fully_restored(); assert(!mock.pauses && !mock.starts); done("each-required-preflight-flag");
    }
    reset(); mock.base.unit=99; assert(begin()==CP_PREFLIGHT); fully_restored(); done("same-unit-mismatch");
    reset(); mock.base.parameter=0; assert(begin()==CP_PREFLIGHT); fully_restored(); done("missing-original-reference");
    reset(); mock.base.fps=0; assert(begin()==CP_PREFLIGHT); fully_restored(); done("invalid-active-baseline");
    reset(); mock.page=0; assert(begin()==CP_NOT_READY); fully_restored();
    assert(!mock.pauses && !mock.starts); done("page-unconfirmed-refuses-without-forcing-page");
    reset(); mock.fail_prepare=1; assert(begin()==CP_PREPARE_FAILED); fully_restored(); done("prepare-partial-allocation-cleanup");
    reset(); mock.fail_pause=1; assert(begin()==CP_PAUSE_FAILED); fully_restored();
    assert(mock.restores==1 && !mock.starts); done("pause-error-after-mutation-restores");
    reset(); mock.fail_pause=1; mock.pause_no_effect=1; assert(begin()==CP_PAUSE_FAILED);
    fully_restored(); assert(!mock.restores); done("pause-error-without-mutation-no-redundant-write");
    reset(); mock.pause_no_effect=1; assert(begin()==CP_NOT_RELEASED); fully_restored(); done("pause-success-but-no-state-change");
    reset(); mock.no_release=1; assert(begin()==CP_NOT_RELEASED); fully_restored();
    assert(!mock.starts); done("configuration-ack-is-not-resource-release");
    reset(); mock.page_after_pause=1; assert(begin()==CP_NOT_RELEASED); fully_restored(); done("page-lost-before-writer");
    reset(); mock.fail_start=1; assert(begin()==CP_WRITER_FAILED); fully_restored();
    assert(mock.stops==1); done("writer-start-partial-allocation");
    reset(); mock.fail_ready=1; assert(begin()==CP_WRITER_FAILED); fully_restored(); done("writer-process-not-output-readiness");
    reset(); mock.foreign_on_start=1; assert(begin()==CP_CHANGED);
    assert(session.state==CP_CONFLICT && !mock.writer && !mock.restores); done("foreign-change-during-open-no-stale-restore");
    reset(); assert(begin()==0); n=mock.nevents; assert(cp_session_stop(&session,99)==CP_STALE);
    assert(mock.nevents==n && mock.writer); assert(cp_session_stop(&session,1)==0); done("stale-stop-no-effects");
    reset(); assert(begin()==0); n=mock.nevents; assert(begin()==CP_BUSY);
    assert(mock.nevents==n); assert(cp_session_stop(&session,1)==0); done("duplicate-begin-no-effects");
    reset(); assert(begin()==0); assert(cp_session_stop(&session,1)==0); n=mock.nevents;
    assert(cp_session_stop(&session,1)==0 && mock.nevents==n); done("idempotent-stop");
    reset(); assert(begin()==0); mock.stuck_writer=1;
    assert(cp_session_stop(&session,1)==CP_NOT_RELEASED && !mock.restores);
    assert(session.state==CP_RECOVERY_REQUIRED); mock.stuck_writer=0;
    assert(cp_session_recover(&session,1)==0); fully_restored(); done("release-failure-blocks-restore-and-allows-retry");
    reset(); assert(begin()==0); mock.fail_restore=1;
    assert(cp_session_stop(&session,1)==CP_RESTORE_FAILED && session.state==CP_RECOVERY_REQUIRED);
    mock.fail_restore=0; assert(cp_session_recover(&session,1)==0); fully_restored(); done("restore-failure-is-not-success");
    reset(); assert(begin()==0); mock.false_restore_success=1;
    assert(cp_session_stop(&session,1)==CP_RESTORE_FAILED && session.state==CP_RECOVERY_REQUIRED);
    mock.false_restore_success=0; assert(cp_session_recover(&session,1)==0); fully_restored(); done("restore-ack-needs-independent-probe");
    reset(); assert(begin()==0); mock.fail_inspect=1;
    assert(cp_session_stop(&session,1)==CP_NOT_READY && !mock.restores && !mock.writer);
    mock.fail_inspect=0; assert(cp_session_recover(&session,1)==0); fully_restored(); done("unknown-ownership-no-blind-restore");
    reset(); assert(begin()==0); mock.pos=CP_FOREIGN_STATE;
    assert(cp_session_tick(&session,1,1100)==CP_CHANGED && !mock.writer && !mock.restores);
    n=mock.nevents; assert(cp_session_recover(&session,1)==CP_CHANGED && mock.nevents==n);
    done("external-controller-change-latches-conflict");
    reset(); assert(begin()==0); mock.foreign_at_restore=1;
    assert(cp_session_stop(&session,1)==CP_CHANGED && session.state==CP_CONFLICT);
    assert(!mock.writer && !mock.disposes); done("adapter-guards-check-write-race");
    reset(); assert(begin()==0); mock.stop_error_but_released=1;
    assert(cp_session_stop(&session,1)==0); fully_restored(); done("release-probe-overrides-ambiguous-error");
    reset(); assert(begin()==0); mock.restore_error_but_done=1;
    assert(cp_session_stop(&session,1)==0); fully_restored(); done("baseline-probe-overrides-ambiguous-error");
    reset(); assert(begin()==0); assert(cp_session_tick(&session,1,1499)==0);
    assert(cp_session_tick(&session,1,1500)==CP_EXPIRED); fully_restored(); done("bounded-lease-expiration");
    reset(); assert(begin()==0); assert(cp_session_worker_lost(&session,1)==CP_WRITER_FAILED);
    fully_restored(); done("surviving-supervisor-recovers-writer-loss");
    reset(); assert(begin()==0); mock.page=0;
    assert(cp_session_tick(&session,1,1100)==CP_NOT_READY); fully_restored(); done("page-loss-stops-output-without-page-forgery");
    reset(); assert(begin()==0); mock.fail_ready=1;
    assert(cp_session_tick(&session,1,1100)==CP_WRITER_FAILED); fully_restored(); done("runtime-writer-failure");
    reset(); assert(begin()==0); assert(cp_session_tick(&session,1,999)==CP_BAD_ARGUMENT);
    fully_restored(); done("clock-regression-releases-output");
    reset(); assert(begin()==0); assert(cp_session_stop(&session,1)==0); n=mock.nevents;
    assert(begin()==CP_STALE && mock.nevents==n);
    assert(cp_session_begin(&session,2,0x1234,1600,500)==0);
    n=mock.nevents; assert(cp_session_worker_lost(&session,1)==CP_STALE && mock.nevents==n);
    assert(cp_session_stop(&session,2)==0); done("new-generation-rejects-old-worker-events");
    reset(); assert(cp_session_begin(&session,1,0x1234,UINT64_MAX-4,10)==CP_BAD_ARGUMENT);
    assert(!mock.claims); done("deadline-overflow-refused");
    reset(); { struct cp_ops missing=ops; missing.restore=0;
        assert(cp_session_init(&session,&missing,&mock)==CP_BAD_ARGUMENT); }
    done("missing-adapter-operation-refused");
    printf("{\"passed\":%u,\"scope\":\"host-mock-only\",\"vehicle_connected\":false}\n",passed);
    return 0;
}
