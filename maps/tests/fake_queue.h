/* SPDX-License-Identifier: MIT
 * Linux host tests. All device operations and native handoff calls are mocked.
 * Memory-only V4L2 queue and optional TS capture. No physical backend is linked.
 */
#ifndef CNS3_FAKE_QUEUE_H
#define CNS3_FAKE_QUEUE_H
#include "cns3_avb_queue.h"
#include "cns3_output_session.h"
#include <assert.h>
#include <errno.h>
#include <time.h>
#include <linux/videodev2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

struct fake {
    unsigned maps,unmaps,closes,allocations,releases,on,off,submitted,returned;
    unsigned head,tail,q[16],map_attempt,query_attempt;
    unsigned no_streaming,bad_format,bad_driver,buffer_count,map_fail_at,small_buffer;
    unsigned open_busy,stall,eagain_once,bad_dequeue,fail_start,fail_stop,fail_free,fail_unmap_once,eintr;
    unsigned null_map_at, error_dequeue;
    uint64_t now;
    void *addresses[8];size_t lengths[8];
    void *capture;
    void (*record)(void *, const void *, size_t);
};
static void reset(struct fake *f){memset(f,0,sizeof(*f));f->buffer_count=4;}
static int f_open(void *p,const char *path,unsigned maj,unsigned min)
{
    struct fake *f=p;assert(!strcmp(path,"/dev/video7")&&maj==81&&min==7);
    if(f->open_busy){errno=EBUSY;return -1;}return 17;
}
static int f_ioctl(void *p,int fd,unsigned long command,void *arg)
{
    struct fake *f=p;assert(fd==17);
    if(f->eintr){f->now+=10;errno=EINTR;return -1;}
    switch(command){
    case VIDIOC_QUERYCAP:{
        struct v4l2_capability *c=arg;
        strcpy((char *)c->driver,f->bad_driver?"other":"avb-video");
        c->capabilities=V4L2_CAP_DEVICE_CAPS;
        c->device_caps=V4L2_CAP_VIDEO_OUTPUT|(f->no_streaming?0:V4L2_CAP_STREAMING);return 0;}
    case VIDIOC_G_FMT:((struct v4l2_format *)arg)->fmt.pix.pixelformat=f->bad_format?V4L2_PIX_FMT_H264:V4L2_PIX_FMT_MPEG;return 0;
    case VIDIOC_REQBUFS:{
        struct v4l2_requestbuffers *r=arg;
        if(!r->count){f->releases++;if(f->fail_free){errno=EIO;return -1;}return 0;}
        f->allocations++;r->count=f->buffer_count;return 0;}
    case VIDIOC_QUERYBUF:{
        struct v4l2_buffer *b=arg;f->query_attempt++;
        /* Exercise unequal output buffer sizes. */
        b->length=f->small_buffer?188:AVB_TS_GROUP*(b->index%2?3:11);
        b->m.offset=b->index*4096;return 0;}
    case VIDIOC_QBUF:{
        struct v4l2_buffer *b=arg;
        assert(b->index<f->buffer_count&&b->bytesused>0&&b->bytesused%AVB_TS_GROUP==0);
        assert(b->bytesused<=f->lengths[b->index]&&f->tail-f->head<8);
        if(f->record)f->record(f->capture,f->addresses[b->index],b->bytesused);
        f->q[f->tail++%16]=b->index;f->submitted++;return 0;}
    case VIDIOC_DQBUF:{
        struct v4l2_buffer *b=arg;
        if(f->stall||f->eagain_once){f->eagain_once=0;errno=EAGAIN;return -1;}
        assert(f->head<f->tail);b->index=f->bad_dequeue?99:f->q[f->head++%16];f->returned++;
        if(f->error_dequeue)b->flags|=V4L2_BUF_FLAG_ERROR;
        return 0;}
    case VIDIOC_STREAMON:
        f->on++;if(f->fail_start){errno=EIO;return -1;}return 0;
    case VIDIOC_STREAMOFF:
        f->off++;if(f->fail_stop){errno=EIO;return -1;}return 0;
    default:assert(0);return -1;
    }
}
static void *f_map(void *p,int fd,size_t n,off_t offset)
{
    struct fake *f=p;unsigned i=(unsigned)(offset/4096);assert(fd==17&&i<8);
    f->map_attempt++;
    if(f->map_fail_at==f->map_attempt){errno=ENOMEM;return MAP_FAILED;}
    if(f->null_map_at==f->map_attempt)return NULL;
    f->lengths[i]=n;f->addresses[i]=calloc(1,n);assert(f->addresses[i]);f->maps++;return f->addresses[i];
}
static int f_unmap(void *p,void *address,size_t n)
{struct fake *f=p;(void)n;if(f->fail_unmap_once){f->fail_unmap_once=0;errno=EIO;return -1;}free(address);f->unmaps++;return 0;}
static int f_wait(void *p,int fd,int ms)
{struct fake *f=p;assert(fd==17&&ms>0&&ms<=20);f->now+=(uint64_t)ms;return 1;}
static int f_close(void *p,int fd){struct fake *f=p;assert(fd==17);f->closes++;return 0;}
static uint64_t f_now(void *p){return ((struct fake *)p)->now;}
static const struct avb_io io={f_open,f_ioctl,f_map,f_unmap,f_wait,f_close,f_now};
#endif
