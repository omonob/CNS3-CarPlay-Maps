/* SPDX-License-Identifier: MIT
 * Per-instance MPEG-TS V4L2 writer. No S_FMT, sysfs writes, ready markers,
 * service operations, native producer control or firmware-library loading.
 */
#include "cns3_avb_queue.h"
#include <errno.h>
#include <time.h>
#include <linux/videodev2.h>
#include <string.h>
#include <sys/mman.h>

static int error_code(void) { return -(errno ? errno : EIO); }
static int io_valid(const struct avb_io *o)
{
    return o && o->open_device && o->ioctl_device && o->map_buffer &&
        o->unmap_buffer && o->wait_output && o->close_device && o->now_ms;
}
static uint64_t deadline(struct avb_output *o)
{
    uint64_t now=o->io.now_ms(o->context);
    return UINT64_MAX-now<o->timeout_ms?UINT64_MAX:now+o->timeout_ms;
}
static int control(struct avb_output *o,unsigned long request,void *arg)
{
    uint64_t end=deadline(o);
    unsigned retries=1024; /* Also bound a broken clock / repeated EINTR. */
    do {
        if((request==VIDIOC_QBUF||request==VIDIOC_STREAMON)&&o->before_submit&&
           o->before_submit(o->guard_context))return -ECANCELED;
        if(!o->io.ioctl_device(o->context,o->fd,request,arg))return 0;
        if(errno!=EINTR)return error_code();
    }while(--retries && o->io.now_ms(o->context)<end);
    return -ETIMEDOUT;
}
int avb_output_init(struct avb_output *o,const struct avb_io *io,void *ctx,unsigned timeout)
{
    if(!o||!io_valid(io)||!timeout||timeout>5000)return -EINVAL;
    memset(o,0,sizeof(*o));o->fd=-1;o->io=*io;o->context=ctx;o->timeout_ms=timeout;
    return 0;
}
int avb_output_released(const struct avb_output *o)
{
    unsigned i;
    if(!o||o->fd>=0||o->requested||o->queued||o->started||o->release_error)return 0;
    for(i=0;i<AVB_MAX_BUFFERS;i++)if(o->buffers[i].mapped)return 0;
    return 1;
}
int avb_output_close(struct avb_output *o)
{
    unsigned i,mappings_remaining=0;int rc=0,x;
    enum v4l2_buf_type type=V4L2_BUF_TYPE_VIDEO_OUTPUT;
    if(!o||!io_valid(&o->io))return -EINVAL;
    if(o->fd>=0&&o->start_attempted){
        x=control(o,VIDIOC_STREAMOFF,&type);if(x&&!rc)rc=x;
        o->started=o->start_attempted=0;
    }
    for(i=0;i<o->count;i++)if(o->buffers[i].mapped){
        if(o->io.unmap_buffer(o->context,o->buffers[i].address,o->buffers[i].length)){
            if(!rc)rc=error_code();
            mappings_remaining++;
        }else{o->buffers[i].mapped=0;o->buffers[i].address=NULL;}
    }
    if(o->fd>=0&&o->requested&&!mappings_remaining){
        struct v4l2_requestbuffers r;
        memset(&r,0,sizeof(r));r.type=type;r.memory=V4L2_MEMORY_MMAP;
        x=control(o,VIDIOC_REQBUFS,&r);if(x&&!rc)rc=x;
    }
    if(o->fd>=0){
        /* Linux close must not be retried after EINTR: the number can be reused. */
        if(o->io.close_device(o->context,o->fd)&&!rc)rc=error_code();
        o->fd=-1;
    }
    o->requested=o->queued=0;
    for(i=0;i<o->count;i++)o->buffers[i].queued=0;
    if(rc)o->release_error=rc;
    /* Sticky uncertainty prevents the coordinator from declaring restoration. */
    return o->release_error;
}
static int failed_open(struct avb_output *o,int cause)
{
    int rc=avb_output_close(o);return rc?rc:cause;
}
int avb_output_open(struct avb_output *o,const char *path,unsigned major_id,unsigned minor_id,const char *driver)
{
    struct v4l2_capability cap;struct v4l2_format fmt;struct v4l2_requestbuffers req;
    unsigned i;uint32_t capabilities;int rc;
    if(!o||!io_valid(&o->io)||!path||strncmp(path,"/dev/video",10)||!path[10]||
       strspn(path+10,"0123456789")!=strlen(path+10)||strlen(path)>32||
       !driver||!driver[0]||strlen(driver)>=sizeof(cap.driver)||!major_id)return -EINVAL;
    if(!avb_output_released(o))return -EBUSY;
    memset(o->buffers,0,sizeof(o->buffers));o->count=0;o->chunk_limit=SIZE_MAX;
    o->buffers_submitted=o->buffers_returned=o->bytes_submitted=0;
    o->fd=o->io.open_device(o->context,path,major_id,minor_id);
    if(o->fd<0)return error_code();
    memset(&cap,0,sizeof(cap));rc=control(o,VIDIOC_QUERYCAP,&cap);
    if(rc)return failed_open(o,rc);
    capabilities=cap.capabilities&V4L2_CAP_DEVICE_CAPS?cap.device_caps:cap.capabilities;
    if(!memchr(cap.driver,0,sizeof(cap.driver))||strcmp((char *)cap.driver,driver)||
       (capabilities&(V4L2_CAP_VIDEO_OUTPUT|V4L2_CAP_STREAMING))!=(V4L2_CAP_VIDEO_OUTPUT|V4L2_CAP_STREAMING))
        return failed_open(o,-ENODEV);
    memset(&fmt,0,sizeof(fmt));fmt.type=V4L2_BUF_TYPE_VIDEO_OUTPUT;
    rc=control(o,VIDIOC_G_FMT,&fmt);if(rc)return failed_open(o,rc);
    if(fmt.fmt.pix.pixelformat!=V4L2_PIX_FMT_MPEG)return failed_open(o,-ENOTSUP);
    memset(&req,0,sizeof(req));req.type=fmt.type;req.memory=V4L2_MEMORY_MMAP;req.count=AVB_MAX_BUFFERS;
    o->requested=1;rc=control(o,VIDIOC_REQBUFS,&req);
    if(rc)return failed_open(o,rc);
    if(req.count<2||req.count>AVB_MAX_BUFFERS)return failed_open(o,-ENOBUFS);
    o->count=req.count;
    for(i=0;i<o->count;i++){
        struct v4l2_buffer b;size_t capacity;
        memset(&b,0,sizeof(b));b.type=fmt.type;b.memory=req.memory;b.index=i;
        rc=control(o,VIDIOC_QUERYBUF,&b);if(rc)return failed_open(o,rc);
        if(b.length<AVB_TS_GROUP||b.length>16u*1024u*1024u)return failed_open(o,-ENOBUFS);
        capacity=b.length/AVB_TS_GROUP*AVB_TS_GROUP;
        if(capacity<o->chunk_limit)o->chunk_limit=capacity;
        o->buffers[i].length=b.length;
        o->buffers[i].address=o->io.map_buffer(o->context,o->fd,b.length,b.m.offset);
        if(o->buffers[i].address==MAP_FAILED)return failed_open(o,error_code());
        if(!o->buffers[i].address)return failed_open(o,-EFAULT);
        o->buffers[i].mapped=1;
    }
    return 0;
}
static int take_returned(struct avb_output *o)
{
    uint64_t end=deadline(o);
    for(unsigned retries=0;retries<1024;retries++){
        struct v4l2_buffer b;uint64_t now;int remaining,rc;
        memset(&b,0,sizeof(b));b.type=V4L2_BUF_TYPE_VIDEO_OUTPUT;b.memory=V4L2_MEMORY_MMAP;
        if(!o->io.ioctl_device(o->context,o->fd,VIDIOC_DQBUF,&b)){
            if(b.index>=o->count||!o->buffers[b.index].queued)return -EPROTO;
            o->buffers[b.index].queued=0;o->queued--;o->buffers_returned++;
            return (b.flags&V4L2_BUF_FLAG_ERROR)?-EIO:0;
        }
        if(errno!=EAGAIN&&errno!=EINTR)return error_code();
        now=o->io.now_ms(o->context);if(now>=end)return -ETIMEDOUT;
        remaining=(int)(end-now);if(remaining>20)remaining=20;
        rc=o->io.wait_output(o->context,o->fd,remaining);
        if(rc<0&&errno!=EINTR)return error_code();
    }
    return -ETIMEDOUT;
}
int avb_output_write(struct avb_output *o,const unsigned char *data,size_t size)
{
    size_t offset;unsigned i;int rc;
    if(!o||o->fd<0||!o->count||!data||!size||size%AVB_TS_GROUP)return -EINVAL;
    /* Validate before any partial submission. */
    for(offset=0;offset<size;offset+=188)if(data[offset]!=0x47)return -EBADMSG;
    for(offset=0;offset<size;){
        struct v4l2_buffer b;size_t amount;
        if(o->queued==o->count){rc=take_returned(o);if(rc)return rc;}
        for(i=0;i<o->count&&o->buffers[i].queued;i++){}
        if(i==o->count)return -EPROTO;
        amount=size-offset<o->chunk_limit?size-offset:o->chunk_limit;
        memcpy(o->buffers[i].address,data+offset,amount);
        memset(&b,0,sizeof(b));b.type=V4L2_BUF_TYPE_VIDEO_OUTPUT;b.memory=V4L2_MEMORY_MMAP;
        b.index=i;b.bytesused=(uint32_t)amount;b.field=V4L2_FIELD_NONE;
        rc=control(o,VIDIOC_QBUF,&b);if(rc)return rc;
        o->buffers[i].queued=1;o->queued++;o->buffers_submitted++;o->bytes_submitted+=amount;
        if(!o->started&&o->queued>=2){
            enum v4l2_buf_type type=V4L2_BUF_TYPE_VIDEO_OUTPUT;
            o->start_attempted=1;rc=control(o,VIDIOC_STREAMON,&type);if(rc)return rc;o->started=1;
        }
        offset+=amount;
    }
    return 0;
}
int avb_output_drain(struct avb_output *o)
{
    int rc;
    if(!o||o->fd<0)return -EINVAL;
    if(o->queued&&!o->started)return -ENODATA;
    while(o->queued){rc=take_returned(o);if(rc)return rc;}
    return 0;
}
