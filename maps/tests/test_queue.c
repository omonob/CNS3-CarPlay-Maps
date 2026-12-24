/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "fake_queue.h"
static unsigned passed;
static void pass(void){passed++;}
static void opened(struct fake *f,struct avb_output *o)
{
    assert(avb_output_init(o,&io,f,100)==0);
    assert(avb_output_open(o,"/dev/video7",81,7,"avb-video")==0);
}
static void fill(unsigned char *data,size_t n)
{size_t i;memset(data,0,n);for(i=0;i<n;i+=188)data[i]=0x47;}
static void backend_tests(void)
{
    struct fake f;struct avb_output o;unsigned char ts[AVB_TS_GROUP*40];fill(ts,sizeof(ts));
    reset(&f);opened(&f,&o);
    assert(!o.started&&!o.buffers_submitted); /* Open is never video-ready. */
    f.eagain_once=1;assert(avb_output_write(&o,ts,sizeof(ts))==0&&o.started);
    assert(avb_output_drain(&o)==0&&o.buffers_returned==o.buffers_submitted);
    assert(avb_output_close(&o)==0&&avb_output_released(&o));
    assert(f.on==1&&f.off==1&&f.maps==f.unmaps&&f.releases==1&&f.closes==1);pass();

    reset(&f);opened(&f,&o);assert(avb_output_write(&o,ts,sizeof(ts)-1)==-EINVAL);
    ts[188]=0;assert(avb_output_write(&o,ts,sizeof(ts))==-EBADMSG&&f.submitted==0);
    fill(ts,sizeof(ts));assert(avb_output_close(&o)==0);pass();

    reset(&f);f.no_streaming=1;assert(avb_output_init(&o,&io,&f,100)==0);
    assert(avb_output_open(&o,"/dev/video7",81,7,"avb-video")==-ENODEV&&f.allocations==0);pass();
    reset(&f);f.bad_driver=1;assert(avb_output_init(&o,&io,&f,100)==0);
    assert(avb_output_open(&o,"/dev/video7",81,7,"avb-video")==-ENODEV);pass();
    reset(&f);f.bad_format=1;assert(avb_output_init(&o,&io,&f,100)==0);
    assert(avb_output_open(&o,"/dev/video7",81,7,"avb-video")==-ENOTSUP&&f.allocations==0);pass();
    reset(&f);f.open_busy=1;assert(avb_output_init(&o,&io,&f,100)==0);
    assert(avb_output_open(&o,"/dev/video7",81,7,"avb-video")==-EBUSY&&f.closes==0);pass();
    reset(&f);f.buffer_count=9;assert(avb_output_init(&o,&io,&f,100)==0);
    assert(avb_output_open(&o,"/dev/video7",81,7,"avb-video")==-ENOBUFS&&f.releases==1&&f.maps==0);pass();
    reset(&f);f.small_buffer=1;assert(avb_output_init(&o,&io,&f,100)==0);
    assert(avb_output_open(&o,"/dev/video7",81,7,"avb-video")==-ENOBUFS&&f.closes==1);pass();
    reset(&f);f.map_fail_at=3;assert(avb_output_init(&o,&io,&f,100)==0);
    assert(avb_output_open(&o,"/dev/video7",81,7,"avb-video")==-ENOMEM);
    assert(f.maps==2&&f.unmaps==2&&f.releases==1&&f.closes==1);pass();
    reset(&f);f.null_map_at=2;assert(avb_output_init(&o,&io,&f,100)==0);
    assert(avb_output_open(&o,"/dev/video7",81,7,"avb-video")==-EFAULT);
    assert(f.maps==1&&f.unmaps==1&&avb_output_released(&o));pass();
    reset(&f);opened(&f,&o);f.error_dequeue=1;
    assert(avb_output_write(&o,ts,sizeof(ts))==-EIO&&o.buffers_returned==1);
    assert(avb_output_close(&o)==0&&avb_output_released(&o));pass();
    reset(&f);opened(&f,&o);f.stall=1;
    assert(avb_output_write(&o,ts,sizeof(ts))==-ETIMEDOUT&&f.now>=100&&f.now<200);
    assert(avb_output_close(&o)==0);pass();
    reset(&f);opened(&f,&o);f.bad_dequeue=1;
    assert(avb_output_write(&o,ts,sizeof(ts))==-EPROTO);assert(avb_output_close(&o)==0);pass();
    reset(&f);opened(&f,&o);f.fail_start=1;
    assert(avb_output_write(&o,ts,sizeof(ts))==-EIO);assert(avb_output_close(&o)==0&&f.off==1);pass();
    reset(&f);opened(&f,&o);assert(avb_output_write(&o,ts,sizeof(ts))==0);f.fail_stop=1;
    assert(avb_output_close(&o)==-EIO&&!avb_output_released(&o)&&f.closes==1&&f.maps==f.unmaps);
    assert(avb_output_close(&o)==-EIO&&f.closes==1);pass();
    reset(&f);opened(&f,&o);f.fail_free=1;
    assert(avb_output_close(&o)==-EIO&&!avb_output_released(&o));pass();
    reset(&f);opened(&f,&o);f.fail_unmap_once=1;
    assert(avb_output_close(&o)==-EIO&&!avb_output_released(&o)&&f.releases==0);
    assert(f.unmaps==3&&f.closes==1);
    assert(avb_output_close(&o)==-EIO&&f.unmaps==4&&f.closes==1);pass();
    reset(&f);assert(avb_output_init(&o,&io,&f,100)==0);
    assert(avb_output_open(&o,"bad-endpoint",81,7,"avb-video")==-EINVAL);
    assert(avb_output_open(&o,"/dev/video7/../8",81,7,"avb-video")==-EINVAL);pass();
    reset(&f);f.eintr=1;assert(avb_output_init(&o,&io,&f,100)==0);
    assert(avb_output_open(&o,"/dev/video7",81,7,"avb-video")==-ETIMEDOUT&&f.now==100);pass();
    reset(&f);opened(&f,&o);assert(avb_output_write(&o,ts,AVB_TS_GROUP)==0);
    assert(avb_output_drain(&o)==-ENODATA&&f.on==0);assert(avb_output_close(&o)==0);pass();
}

struct adapter {struct fake fake;struct avb_output output;unsigned owner,paused,restored,page,conflict;};
static int claim(void *p,uint64_t g,struct cp_snapshot *s)
{
    struct adapter *a=p;a->owner=(unsigned)g;
    *s=(struct cp_snapshot){.unit=1,.surface=2,.parameter=3,.endpoint=4,.flags=CP_REQUIRED_FLAGS,.fps=10,.original_active=1};return 0;
}
static int prepare(void *p,uint64_t g){struct adapter *a=p;assert(a->owner==g);return 0;}
static int pause_native(void *p,const struct cp_snapshot *s,uint64_t g)
{struct adapter *a=p;(void)s;assert(a->owner==g);a->paused=1;return 0;}
static int inspect(void *p,const struct cp_snapshot *s,uint64_t g,struct cp_observation *v)
{
    struct adapter *a=p;(void)s;assert(a->owner==g);
    *v=(struct cp_observation){a->conflict?CP_FOREIGN_STATE:a->paused?CP_OWN_PAUSE:CP_AT_BASELINE,a->paused,a->page};return 0;
}
static int start(void *p,uint64_t g)
{
    struct adapter *a=p;unsigned char ts[AVB_TS_GROUP*40];assert(a->owner==g);fill(ts,sizeof(ts));
    if(avb_output_open(&a->output,"/dev/video7",81,7,"avb-video"))return -1;
    return avb_output_write(&a->output,ts,sizeof(ts));
}
static int ready(void *p,uint64_t g){struct adapter *a=p;assert(a->owner==g);return a->output.started?0:-1;}
static int stop(void *p,uint64_t g){struct adapter *a=p;assert(a->owner==g);return avb_output_close(&a->output);}
static int released(void *p,uint64_t g){struct adapter *a=p;assert(a->owner==g);return avb_output_released(&a->output)?0:-1;}
static int restore(void *p,const struct cp_snapshot *s,uint64_t g)
{struct adapter *a=p;(void)s;assert(a->owner==g&&avb_output_released(&a->output));a->restored++;a->paused=0;return 0;}
static int baseline(void *p,const struct cp_snapshot *s,uint64_t g)
{struct adapter *a=p;(void)s;assert(a->owner==g);return !a->paused&&!a->conflict?0:-1;}
static void dispose(void *p,uint64_t g){struct adapter *a=p;assert(a->owner==g);a->owner=0;}
static const struct cp_ops ops={claim,prepare,pause_native,inspect,start,ready,stop,released,restore,baseline,dispose};
static void setup(struct adapter *a,struct cp_session *s)
{memset(a,0,sizeof(*a));reset(&a->fake);a->page=1;assert(avb_output_init(&a->output,&io,&a->fake,100)==0);assert(cp_session_init(s,&ops,a)==0);}
static void handoff_tests(void)
{
    struct adapter a;struct cp_session s;
    setup(&a,&s);assert(cp_session_begin(&s,1,1,0,1000)==0);
    assert(cp_session_stop(&s,1)==0&&s.state==CP_RESTORED&&a.restored==1);pass();
    setup(&a,&s);a.page=0;assert(cp_session_begin(&s,1,1,0,1000)==CP_NOT_READY&&a.fake.on==0);pass();
    setup(&a,&s);assert(cp_session_begin(&s,1,1,0,1000)==0);a.fake.fail_stop=1;
    assert(cp_session_stop(&s,1)==CP_NOT_RELEASED&&s.state==CP_RECOVERY_REQUIRED&&a.restored==0);pass();
    setup(&a,&s);assert(cp_session_begin(&s,1,1,0,1000)==0);a.conflict=1;
    assert(cp_session_stop(&s,1)==CP_CHANGED&&s.state==CP_CONFLICT&&a.restored==0&&avb_output_released(&a.output));pass();
    setup(&a,&s);assert(cp_session_begin(&s,1,1,0,1000)==0);
    assert(cp_session_worker_lost(&s,1)==CP_WRITER_FAILED&&s.state==CP_RESTORED&&a.restored==1);pass();
}
int main(void)
{
    backend_tests();handoff_tests();
    printf("{\"passed\":%u,\"scope\":\"real-writer-code-with-device-and-native-handoff-mocked\"}\n",passed);
    return 0;
}
