/* SPDX-License-Identifier: MIT */
#ifndef CNS3_AVB_QUEUE_H
#define CNS3_AVB_QUEUE_H
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define AVB_TS_GROUP (188u * 6u)
#define AVB_MAX_BUFFERS 8u

/* Injected adapter; R76 has no built-in device backend.
 * Caller must first resolve the same-unit endpoint, arrange native ownership
 * handoff, and confirm the instrument page. This library grants none of those. */
struct avb_io {
    int (*open_device)(void *, const char *, unsigned, unsigned);
    int (*ioctl_device)(void *, int, unsigned long, void *);
    void *(*map_buffer)(void *, int, size_t, off_t);
    int (*unmap_buffer)(void *, void *, size_t);
    int (*wait_output)(void *, int, int);
    int (*close_device)(void *, int);
    uint64_t (*now_ms)(void *);
};
struct avb_buffer { void *address; size_t length; unsigned mapped, queued; };
struct avb_output {
    struct avb_io io;
    void *context;
    int fd, release_error;
    unsigned count, requested, start_attempted, started, queued;
    size_t chunk_limit;
    unsigned timeout_ms;
    uint64_t buffers_submitted, buffers_returned, bytes_submitted;
    /* Internal guard, including after waits and on interrupted retries. */
    int (*before_submit)(void *);
    void *guard_context;
    struct avb_buffer buffers[AVB_MAX_BUFFERS];
};
int avb_output_init(struct avb_output *, const struct avb_io *, void *, unsigned);
int avb_output_open(struct avb_output *, const char *, unsigned, unsigned, const char *);
int avb_output_write(struct avb_output *, const unsigned char *, size_t);
int avb_output_drain(struct avb_output *);
int avb_output_close(struct avb_output *);
int avb_output_released(const struct avb_output *);
#endif
