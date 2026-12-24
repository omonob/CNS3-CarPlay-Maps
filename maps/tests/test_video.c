/* SPDX-License-Identifier: MIT */
#include "video.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Project-generated tests/fixture.h264, first SPS and PPS. */
static const uint8_t avcc[] = {1,0x42,0xc0,0x1f,0xff,0xe1,0,26,
    0x67,0x42,0xc0,0x1f,0xda,1,0,0x31,0xe2,0x25,0xc0,0x44,0,0,3,0,
    4,0,0,3,0,0xf2,0x3c,0x60,0xca,0x80,1,0,4,0x68,0xce,0x0f,0xc8};

int main(void)
{
    struct video_config cfg;
    struct picture pic;
    unsigned cases = 0;
    assert(!video_configure(&cfg,avcc,sizeof(avcc)));
    for(size_t n=0;n<sizeof(avcc);n++)
        assert(video_configure(&cfg,avcc,n)!=0);
    assert(cfg.length_size==4 && cfg.pps_size==4 && cfg.sps_size==26); cases++;
    uint8_t record[sizeof(avcc)];
    memcpy(record,avcc,sizeof(record));record[4]=0xfe;
    assert(video_configure(&cfg,record,sizeof(record))!=0); cases++;
    for(unsigned ls=1;ls<=4;ls*=2) {
        record[4]=(uint8_t)(0xfc|((ls-1)&3));
        assert(!video_configure(&cfg,record,sizeof(record)) && cfg.length_size==ls);
        uint8_t data[1024]={0};
        size_t n=0;
        for(unsigned i=0;i<90;i++) {
            n+=ls;data[n-1]=2;data[n++]=i?0x06:0x65;data[n++]=0xb8;
        }
        struct maps_frame f={.data=data,.size=n,.idr=1};
        assert(!video_picture(&cfg,&f,&pic));
        assert(pic.size==6+26+4+8+90*6 && pic.idr);
        free(pic.bytes); cases++;
        f.size=n-1;
        assert(video_picture(&cfg,&f,&pic)!=0); cases++;
        f.size=n;data[ls-1]=0;
        assert(video_picture(&cfg,&f,&pic)!=0); cases++;
        data[ls-1]=2; data[ls]=0x67;
        assert(video_picture(&cfg,&f,&pic)!=0); cases++;
        data[ls]=0x65;data[2*ls+2]=0x41;
        assert(video_picture(&cfg,&f,&pic)!=0); cases++;
    }
    /* An IDR label on an unusable slice must never start the writer. */
    memcpy(record,avcc,sizeof(record));
    record[sizeof(record)-3]=0xa0; /* PPS 0 references absent SPS 1 */
    assert(video_configure(&cfg,record,sizeof(record))!=0); cases++;
    assert(!video_configure(&cfg,avcc,sizeof(avcc)));
    assert(cfg.sps_id==0 && cfg.pps_id==0);
    uint8_t slices[]={0,0,0,2,0x65,0xb8, 0,0,0,2,0x65,0x4e};
    struct maps_frame frame={.data=slices,.size=sizeof(slices),.idr=1};
    assert(!video_picture(&cfg,&frame,&pic)); free(pic.bytes); cases++;
    slices[11]=0xb8; /* two pictures with first_mb=0 in a single AU */
    assert(video_picture(&cfg,&frame,&pic)!=0); cases++;
    frame.size=6; slices[5]=0x4e; /* missing first slice */
    assert(video_picture(&cfg,&frame,&pic)!=0); cases++;
    slices[5]=0xb4; /* absent PPS 1 */
    assert(video_picture(&cfg,&frame,&pic)!=0); cases++;
    slices[5]=0xe0; /* P slice masquerading as IDR */
    assert(video_picture(&cfg,&frame,&pic)!=0); cases++;
    slices[5]=0xb8; slices[4]=0x05; /* non-reference IDR */
    assert(video_picture(&cfg,&frame,&pic)!=0); cases++;
    slices[4]=0x41; frame.idr=0; slices[5]=0xa8; /* B slice */
    assert(video_picture(&cfg,&frame,&pic)!=0); cases++;
    slices[5]=0xe0; /* normal P slice */
    assert(!video_picture(&cfg,&frame,&pic)); free(pic.bytes); cases++;
    slices[5]=0x88; /* truncated PPS id */
    assert(video_picture(&cfg,&frame,&pic)!=0); cases++;
    printf("{\"passed\":%u}\n",cases);
    return 0;
}
