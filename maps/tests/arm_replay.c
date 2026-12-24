/* SPDX-License-Identifier: MIT
 * Fixed no-OS test for our five media objects. Only compiled into the CPU
 * test, never into a distribution .so. Input and output are virtual RAM.
 */
#include "bench.h"
#include "build_identity.h"

static struct maps_identity expected = MAPS_BUILD_IDENTITY;
static uint8_t heap[3u * 1024 * 1024];
static size_t used;
static int err;
int *__errno_location(void) { return &err; }
uintptr_t __stack_chk_guard = UINT64_C(0xc3234ac0fe021908);
_Noreturn void __stack_chk_fail(void) { __builtin_trap(); }
_Noreturn void __assert_fail(const char *a, const char *file, unsigned line, const char *fn)
{
    (void)a; (void)file; (void)line; (void)fn;
    __builtin_trap();
}

/* Minimal C runtime for one bounded, single-use test image. */
void *malloc(size_t n)
{
    if (n > sizeof(heap) - used) return NULL;
    void *p = heap + used;
    used += (n + 15u) & ~(size_t)15u;
    return p;
}
void free(void *p) { (void)p; } /* Entire test instance is discarded after each clip. */
void *memset(void *p, int c, size_t n)
{
    unsigned char *d=p;
    while (n--) *d++=(unsigned char)c;
    return p;
}
void *memcpy(void *p, const void *src, size_t n)
{
    unsigned char *d=p;
    const unsigned char *s=src;
    while (n--) *d++=*s++;
    return p;
}
void *__memcpy_chk(void *p,const void *src,size_t n,size_t capacity)
{
    assert(n<=capacity);
    return memcpy(p,src,n);
}
void *calloc(size_t n,size_t width)
{
    if (width && n > sizeof(heap)/width) return NULL;
    void *p=malloc(n*width);
    return p ? memset(p,0,n*width) : NULL;
}
int memcmp(const void *a,const void *b,size_t n)
{
    const unsigned char *p=a,*q=b;
    for(size_t i=0;i<n;i++) if(p[i]!=q[i])return (int)p[i]-q[i];
    return 0;
}
void *memchr(const void *p,int c,size_t n)
{
    const unsigned char *b=p;
    for(size_t i=0;i<n;i++)if(b[i]==(unsigned char)c)return (void *)(b+i);
    return NULL;
}
size_t strlen(const char *s) { size_t n=0; while(s[n])n++; return n; }
int strcmp(const char *a,const char *b)
{
    while (*a && *a==*b) {a++;b++;}
    return (unsigned char)*a-(unsigned char)*b;
}
int strncmp(const char *a,const char *b,size_t n)
{
    while(n && *a && *a==*b){a++;b++;n--;}
    return n ? (unsigned char)*a-(unsigned char)*b : 0;
}
size_t strspn(const char *p,const char *accept)
{
    size_t n=0;
    while (p[n] && memchr(accept,p[n],strlen(accept))) n++;
    return n;
}
char *strcpy(char *d,const char *s) { return memcpy(d,s,strlen(s)+1); }

struct sink { uint8_t *out; size_t pos, cap; };
static void record(void *ctx,const void *data,size_t size)
{
    struct sink *o=ctx;
    assert(size==1128 && size<=o->cap-o->pos);
    memcpy(o->out+o->pos,data,size);
    o->pos+=size;
}
static uint32_t pop(const uint8_t **p, const uint8_t *end)
{
    uint32_t v;
    assert(end-*p>=4);
    memcpy(&v,*p,4);
    *p+=4;
    return v;
}
__attribute__((section(".replay"))) size_t arm_replay(
    const uint8_t *p,size_t len,uint8_t *out,size_t cap,unsigned gap)
{
    const uint8_t *end=p+len;
    struct sink capture={out,0,cap};
    struct bench b;
    uint32_t count=pop(&p,end);
    assert(count==90 || count==60);
    config.size=pop(&p,end);
    assert(config.size<=sizeof(config.data) && config.size<=(size_t)(end-p) &&
           !pop(&p,end) && config.size<=(size_t)(end-p));
    memcpy(config.data,p,config.size);p+=config.size;
    observed=expected;
    arm(&b);
    b.no_map=gap==2;
    b.q.record=record;
    b.q.capture=&capture;
    for(unsigned i=0;i<count;i++) {
        size_t size=pop(&p,end);
        unsigned flags=pop(&p,end);
        assert(flags<=1 && size<=(size_t)(end-p));
        struct maps_frame f={55,14,90000+3000*i,111,i+1,(int)flags,p,size};
        p+=size;
        b.q.now=(i*1000)/30;
        if(gap==2 && i)assert(!maps_poll(b.m,55));
        if(gap && i==13)continue;
        if(flags)assert(maps_check_config(b.m,55,14,config.data,config.size)==0);
        assert(maps_push(b.m,&f)==(gap && i>=14 && i<30 ? MAPS_NEED_IDR : MAPS_OK));
    }
    assert(p==end && !maps_teardown(b.m,55,0,0));
    struct maps_status s=status(&b);
    assert(s.output==CP_RESTORED && b.restores==1 && s.released &&
           s.submitted_frames==count-(gap?17:0) && b.requests==!!gap &&
           s.groups*1128==capture.pos && s.buffers_returned==s.groups);
    assert(!maps_destroy(b.m));
    return capture.pos;
}
