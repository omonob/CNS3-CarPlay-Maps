/* SPDX-License-Identifier: MIT
 * Consumer of the PUBLIC R76 API, linked against one specific shared object.
 * No production callbacks, network, device descriptors or original code.
 */
#define _POSIX_C_SOURCE 200809L
#include "bench.h"
static unsigned cases;
static struct maps_sample idr, pred;
static AltFrameRing *ring;
static void record(void *out, const void *data, size_t n) { assert(fwrite(data,1,n,out)==n); }
static void passed(void) { cases++; }

static struct maps_frame frame(struct bench *b, const struct maps_sample *v)
{
    return (struct maps_frame){b->offer.generation, 14, v->pts90k, MAPS_ALT,
        v->sequence, !!(v->flags & ALT_FRAME_FLAG_KEYFRAME), v->data, v->size};
}
static int first(struct bench *b)
{
    struct maps_frame f = frame(b, &idr);
    return maps_push(b->m, &f);
}
static void close_bench(struct bench *b)
{
    assert(!maps_destroy(b->m) && !b->owner && b->claims == b->disposes);
    assert(b->q.maps == b->q.unmaps);
}
static void test_selection(void)
{
    struct bench b;
    const struct maps_display *d=maps_display_request();
    assert(d && d->type==111 && d->width==1010 && d->height==376 && d->max_fps==30);
    assert(d->panel_width==1024 && d->panel_height==384 && !strcmp(d->cluster,"320"));
    assert(!strcmp(d->initial_url,"maps:/car/instrumentcluster/map")); passed();
    init(&b);
    assert(!maps_create(NULL));
    assert(!maps_create(&(struct maps_host){.abi=MAPS_ABI})); passed();
    struct maps_offer o = b.offer;
    o.observed.external = "0465";
    assert(maps_arm(b.m,&o) == MAPS_PROFILE); passed();
    o = b.offer; o.observed.components_sha256 = "stale";
    assert(maps_arm(b.m,&o) == MAPS_PROFILE); passed();
    o = b.offer; o.observed.mu = "0000";
    assert(maps_arm(b.m,&o) == MAPS_PROFILE); passed();
    o = b.offer; o.count = 1;
    assert(maps_arm(b.m,&o) == MAPS_SELECTION); passed();
    o.count = MAPS_MAX_STREAMS + 1;
    assert(maps_arm(b.m,&o) == MAPS_SELECTION); passed();
    o = b.offer;
    b.streams[0].type = MAPS_ALT;
    assert(maps_arm(b.m,&o) == MAPS_SELECTION); passed();
    b.streams[0].type = 110; b.streams[1].width = 1024;
    assert(maps_arm(b.m,&o) == MAPS_FORMAT); passed();
    b.streams[1].width = 1010; b.streams[1].fps_limit = 60;
    assert(maps_arm(b.m,&o) == MAPS_FORMAT); passed();
    b.streams[1].fps_limit = 30; o.avcc_size--;
    assert(maps_arm(b.m,&o) == MAPS_FORMAT); passed();
    assert(!b.claims && !b.q.maps); close_bench(&b);

    for (unsigned i = 0; i < 3; i++) {
        init(&b);
        struct maps_stream save = b.streams[i];
        b.streams[i] = b.streams[1]; b.streams[1] = save;
        assert(!maps_arm(b.m,&b.offer));
        assert(maps_arm(b.m,&b.offer)==CP_BUSY && maps_destroy(b.m)==CP_BUSY);
        struct maps_frame f = frame(&b,&idr);
        f.type = 110;
        assert(maps_push(b.m,&f) == MAPS_OTHER_STREAM);
        f.type = MAPS_ALT; f.connection++;
        assert(maps_push(b.m,&f) == MAPS_OTHER_STREAM);
        assert(!b.q.maps && !b.claims);
        assert(!first(&b) && b.q.on == 1);
        assert(maps_teardown(b.m,55,110,13) == MAPS_OTHER_STREAM);
        assert(maps_teardown(b.m,55,111,77) == MAPS_OTHER_STREAM);
        assert(maps_teardown(b.m,54,0,0) == CP_STALE && !b.restores);
        assert(!maps_teardown(b.m,55,MAPS_ALT,14));
        assert(!maps_teardown(b.m,55,0,0) && b.restores == 1);
        assert(maps_arm(b.m,&b.offer) == CP_STALE);
        ++b.offer.generation;
        assert(!maps_arm(b.m,&b.offer));
        assert(maps_teardown(b.m,55,0,0) == CP_STALE);
        assert(!maps_teardown(b.m,56,0,0) && b.claims == 1);
        close_bench(&b); passed();
    }
}
static void test_lifecycle(void)
{
    struct bench b;
    arm(&b); b.page = 0;
    assert(first(&b)==CP_NOT_READY && !b.pauses && !b.q.on); close_bench(&b); passed();
    arm(&b); b.no_release = 1;
    assert(first(&b)==CP_NOT_RELEASED && !b.q.maps && b.restores==1); close_bench(&b); passed();
    arm(&b); b.bad_endpoint = 1;
    assert(first(&b)==CP_PREPARE_FAILED && !b.pauses); close_bench(&b); passed();
    arm(&b); b.mismatch = 1;
    assert(first(&b)==CP_PREFLIGHT && !b.pauses); close_bench(&b); passed();
    arm(&b); b.q.fail_start = 1;
    assert(first(&b)==CP_WRITER_FAILED && b.restores==1); close_bench(&b); passed();
    arm(&b); assert(!first(&b)); b.page = 0;
    assert(maps_poll(b.m,55)==CP_NOT_READY && b.restores==1);
    assert(status(&b).output==CP_RESTORED && first(&b)==CP_STALE); close_bench(&b); passed();
    arm(&b); assert(!first(&b)); b.foreign = 1;
    assert(maps_poll(b.m,55)==CP_CHANGED && !b.restores);
    assert(status(&b).output==CP_CONFLICT && status(&b).released); close_bench(&b); passed();
    arm(&b); assert(!first(&b)); b.failed_restore = 1;
    assert(maps_teardown(b.m,55,0,0)==CP_RESTORE_FAILED);
    assert(status(&b).output==CP_RECOVERY_REQUIRED && maps_destroy(b.m)==CP_BUSY);
    b.failed_restore = 0;
    assert(maps_recover(b.m,54)==CP_STALE && !maps_recover(b.m,55) && b.restores==2);
    close_bench(&b); passed();
    arm(&b); b.q.now = MAPS_IDLE_MS;
    assert(maps_poll(b.m,55)==MAPS_NO_INPUT && !b.claims); close_bench(&b); passed();
    arm(&b); assert(!first(&b)); b.q.now = MAPS_IDLE_MS;
    assert(maps_poll(b.m,55)==MAPS_NO_INPUT && b.restores==1); close_bench(&b); passed();
    arm(&b); assert(!first(&b));
    uint64_t before=status(&b).groups;
    b.q.now=250;
    assert(!maps_poll(b.m,55) && status(&b).groups>before && status(&b).submitted_frames==1);
    assert(!maps_teardown(b.m,55,0,0)); close_bench(&b); passed();
    arm(&b); assert(!first(&b));
    assert(maps_check_config(b.m,54,14,config.data,config.size)==CP_STALE);
    assert(maps_check_config(b.m,55,13,config.data,config.size)==MAPS_OTHER_STREAM);
    assert(!maps_ring_submit(b.m,55,14,&config) && b.claims==1 && !b.restores);
    uint8_t different[8208]; assert(config.size<=sizeof(different));
    memcpy(different,config.data,config.size);
    different[4]=0xfd; /* Different AVCC length width needs a new offer. */
    assert(maps_check_config(b.m,55,14,different,config.size)==MAPS_FORMAT);
    assert(status(&b).output==CP_RESTORED && b.restores==1);
    close_bench(&b); passed();
    arm(&b); assert(!first(&b)); b.q.now = b.offer.lease_ms;
    assert(maps_poll(b.m,55)==CP_EXPIRED && b.restores==1); close_bench(&b); passed();
    /* A 20 ms DQ wait must not submit one more buffer after a 10 ms lease. */
    init(&b); b.offer.lease_ms=10; b.q.buffer_count=2; b.q.eagain_once=1;
    assert(!maps_arm(b.m,&b.offer));
    assert(first(&b)==MAPS_IO && b.q.now==20 && b.q.submitted==2 && b.restores==1);
    assert(status(&b).output==CP_RESTORED); close_bench(&b); passed();
    arm(&b); b.q.buffer_count=2; b.q.error_dequeue=1;
    assert(first(&b)==MAPS_IO && b.q.submitted==2 && status(&b).released);
    assert(status(&b).submitted_frames==0 && b.restores==1); close_bench(&b); passed();
    arm(&b); assert(!first(&b)); b.fail_pace = 1;
    struct maps_frame f = frame(&b,&pred);
    assert(maps_push(b.m,&f)==MAPS_IO && b.restores==1); close_bench(&b); passed();
    arm(&b); assert(!first(&b)); b.q.stall = 1;
    assert(maps_teardown(b.m,55,0,0)==MAPS_IO && b.restores==1);
    assert(status(&b).released && status(&b).last_error==MAPS_IO); close_bench(&b); passed();
    arm(&b); assert(!first(&b));
    uint64_t initial_groups = status(&b).groups;
    assert(!maps_teardown(b.m,55,0,0));
    b.offer.generation=56;
    assert(!maps_arm(b.m,&b.offer) && !first(&b));
    assert(status(&b).groups==initial_groups && status(&b).submitted_frames==1);
    assert(maps_teardown(b.m,55,0,0)==CP_STALE && status(&b).output==CP_ACTIVE);
    assert(!maps_teardown(b.m,56,0,0) && b.restores==2 && b.q.off==2);
    close_bench(&b); passed();
    struct bench other;
    arm(&b); arm(&other); assert(!first(&b) && !first(&other));
    b.page=0;
    assert(maps_poll(b.m,55)==CP_NOT_READY && other.owner==55 && !other.restores);
    assert(status(&other).output==CP_ACTIVE && !maps_teardown(other.m,55,0,0));
    close_bench(&b); close_bench(&other); passed();
}

static void test_frames(void)
{
    struct bench b;
    arm(&b);
    struct maps_frame f = frame(&b,&pred);
    assert(maps_push(b.m,&f)==MAPS_NEED_IDR);
    f.sequence++;
    assert(maps_push(b.m,&f)==MAPS_NEED_IDR && b.requests==1 && !b.claims);
    assert(first(&b)==CP_STALE && !b.claims);
    struct maps_frame resume = frame(&b,&idr);
    resume.sequence = 4;
    assert(!maps_push(b.m,&resume));
    assert(maps_push(b.m,&resume)==CP_STALE);
    f.sequence = 6;
    assert(maps_push(b.m,&f)==MAPS_NEED_IDR && b.requests==2);
    resume.sequence = 7; resume.pts90k = 90000*30;
    assert(!maps_push(b.m,&resume));
    assert(status(&b).submitted_frames==2 && status(&b).skipped_frames==3);
    assert(!maps_teardown(b.m,55,0,0)); close_bench(&b); passed();
    arm(&b);
    f = frame(&b,&pred); f.idr=1;
    assert(maps_push(b.m,&f)==MAPS_INVALID_AU && !b.pauses); close_bench(&b); passed();
    arm(&b); f = frame(&b,&idr); f.size--;
    assert(maps_push(b.m,&f)==MAPS_INVALID_AU && !b.pauses); close_bench(&b); passed();
    arm(&b); assert(!first(&b));
    f = frame(&b,&pred); f.size=MAPS_MAX_AU+1;
    assert(maps_push(b.m,&f)==MAPS_INVALID_AU && b.restores==1); close_bench(&b); passed();
    arm(&b); f = frame(&b,&idr); f.idr=0;
    assert(maps_push(b.m,&f)==MAPS_INVALID_AU && !b.pauses); close_bench(&b); passed();
    arm(&b); f=frame(&b,&idr); f.sequence=UINT32_MAX;
    assert(!maps_push(b.m,&f)); f=frame(&b,&pred); f.sequence=1;
    assert(!maps_push(b.m,&f) && !b.requests && status(&b).submitted_frames==2);
    assert(!maps_teardown(b.m,55,0,0)); close_bench(&b); passed();
    arm(&b); assert(!first(&b)); f=frame(&b,&pred); f.pts90k=idr.pts90k;
    assert(maps_push(b.m,&f)==MAPS_NEED_IDR && b.requests==1);
    assert(!maps_teardown(b.m,55,0,0) && b.restores==1); close_bench(&b); passed();
}

static uint32_t u32(FILE *fp)
{
    unsigned char d[4];
    assert(fread(d,1,4,fp)==4);
    return d[0] | ((uint32_t)d[1]<<8) | ((uint32_t)d[2]<<16) | ((uint32_t)d[3]<<24);
}

/* Synthetic producer, using the shared ring slot definition. */
static void publish(FILE *fp, uint32_t slot, struct maps_sample *out)
{
    AltFrameRingSlot *s=&ring->slots[(slot-1)%ALT_FRAME_RING_SLOT_COUNT];
    s->committed_sequence=0;
    s->type=slot==1 ? ALT_FRAME_TYPE_CONFIG : ALT_FRAME_TYPE_VIDEO;
    s->source_sequence=slot-1;
    s->size=u32(fp); s->flags=u32(fp);
    uint64_t ntp = (UINT64_C(1)<<32) + (slot==1 ? 0 : (((uint64_t)slot-2)<<32)/30);
    s->media_timestamp_lo=(uint32_t)ntp;
    s->media_timestamp_hi=(uint32_t)(ntp>>32);
    assert(s->size && s->size<=sizeof(s->data));
    assert(fread(s->data,1,s->size,fp)==s->size);
    assert(maps_ring_read(ring,sizeof(*ring),8,slot,out)==MAPS_RING_PENDING);
    ring->write_sequence=slot;
    assert(maps_ring_read(ring,sizeof(*ring),8,slot,out)==MAPS_RING_PENDING);
    s->committed_sequence=slot;
    assert(!maps_ring_read(ring,sizeof(*ring),8,slot,out));
}
static void read_header(FILE *fp, uint32_t *count)
{
    *count=u32(fp);
    assert(*count>=2 && *count<=600);
    ring->magic=ALT_FRAME_RING_MAGIC;
    ring->version=ALT_FRAME_RING_VERSION;
    ring->generation=8;
    ring->write_sequence=0;
    publish(fp,1,&config); assert(config.type==ALT_FRAME_TYPE_CONFIG);
}

int main(int argc, char **argv)
{
    assert(argc==9 || (argc==10 && (!strcmp(argv[9],"--gap") || !strcmp(argv[9],"--timed-gap"))));
    int gap = argc==10;
    int timed = gap && !strcmp(argv[9],"--timed-gap");
    observed = (struct maps_identity){argv[4],argv[5],argv[6],argv[7],argv[8]};
    const struct maps_identity *lib=maps_build_identity();
    if (!strcmp(argv[1],"--mismatch")) {
        struct bench wrong;
        init(&wrong);
        assert(strcmp(lib->external,observed.external));
        assert(maps_arm(wrong.m,&wrong.offer)==MAPS_PROFILE);
        assert(!wrong.claims && !wrong.pauses && !wrong.q.maps);
        close_bench(&wrong);
        puts("{\"profile_rejected_before_claim\":true}");
        return 0;
    }
    assert(!strcmp(lib->external,observed.external) && !strcmp(lib->mu,observed.mu) &&
           !strcmp(lib->release,observed.release) && !strcmp(lib->package,observed.package) &&
           !strcmp(lib->components_sha256,observed.components_sha256));
    FILE *input=fopen(argv[1],"rb");
    assert(input);
    ring=calloc(1,sizeof(*ring)); assert(ring);
    uint32_t count;
    read_header(input,&count);
    publish(input,2,&idr); publish(input,3,&pred);
    assert(idr.flags==ALT_FRAME_FLAG_KEYFRAME && !pred.flags);
    assert(maps_ring_read(ring,sizeof(*ring),9,2,&idr)==CP_STALE); passed();
    assert(maps_ring_read(ring,sizeof(*ring)-1,8,2,&idr)==CP_BAD_ARGUMENT); passed();
    ring->slots[1].size = ALT_FRAME_RING_SLOT_DATA_MAX+1;
    assert(maps_ring_read(ring,sizeof(*ring),8,2,&idr)==MAPS_INVALID_AU); passed();
    ring->slots[1].size = idr.size;
    test_selection(); test_lifecycle(); test_frames();

    FILE *wrong=fopen(argv[3],"rb"); assert(wrong);
    uint32_t n;
    read_header(wrong,&n); assert(!fclose(wrong));
    struct bench b;
    init(&b);
    assert(maps_arm(b.m,&b.offer)==MAPS_FORMAT && !b.claims); close_bench(&b); passed();

    rewind(input); read_header(input,&count);
    if (gap) assert(count==90);
    arm(&b); b.q.capture=fopen(argv[2],"wb"); assert(b.q.capture); b.q.record=record;
    b.q.eagain_once=1; b.no_map=timed;
    unsigned polls=0;
    for(uint32_t i=0;i<count;i++) {
        publish(input,i+2,&pred);
        assert(pred.type==ALT_FRAME_TYPE_VIDEO && pred.pts90k==90000+i*3000);
        b.q.now=i*1000/30;
        /* Independent supervisor clock, even when the source is missing. */
        if (timed && i) {
            assert(!maps_poll(b.m,55));
            ++polls;
        }
        if (gap && i==13) continue; /* Omit sequence 14; next IDR is 31. */
        if (pred.flags || i%30==0) assert(!maps_ring_submit(b.m,55,14,&config));
        int rc=maps_ring_submit(b.m,55,14,&pred);
        assert(rc==(gap && i>=14 && i<30 ? MAPS_NEED_IDR : MAPS_OK));
        if (i==5) assert(maps_teardown(b.m,55,110,13)==MAPS_OTHER_STREAM);
    }
    if (count >= ALT_FRAME_RING_SLOT_COUNT)
        assert(maps_ring_read(ring,sizeof(*ring),8,1,&pred)==MAPS_RING_OVERRUN);
    assert(fgetc(input)==EOF && !ferror(input) && !fclose(input));
    assert(!maps_teardown(b.m,55,0,0) && !fclose(b.q.capture));
    struct maps_status s=status(&b);
    assert(!s.armed && s.released && s.output==CP_RESTORED && b.restores==1);
    assert(s.submitted_frames==count-(gap?17:0) && s.skipped_frames==(gap?16u:0u) &&
           s.keyframes>0 && b.requests==(unsigned)gap);
    assert(s.groups && s.groups==b.paces && s.groups==b.q.submitted &&
           s.buffers_submitted==s.buffers_returned && b.q.submitted==b.q.returned);
    assert(b.q.on==1 && b.q.off==1 && b.q.releases==1 && b.q.closes==1);
    close_bench(&b);
    free(ring);
    printf("{\"version\":\"%s\",\"cases\":%u,\"frames\":%u,\"keyframes\":%llu,"
           "\"source_gap\":%d,\"idr_requests\":%u,\"polls\":%u,\"map_present\":%d,"
           "\"skipped\":%llu,\"queued\":%u,\"returned\":%u,\"stream_on\":%u,"
           "\"stream_off\":%u,\"mock_restores\":%u}\n",
           lib->external,cases,(unsigned)s.submitted_frames,(unsigned long long)s.keyframes,gap,b.requests,
           polls,!b.no_map,
           (unsigned long long)s.skipped_frames,b.q.submitted,b.q.returned,b.q.on,b.q.off,b.restores);
    return 0;
}
