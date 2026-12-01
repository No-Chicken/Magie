#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"

/* 网络缓冲都放 PSRAM，避免长连接和小包打碎内部 RAM。 */
static inline void *net_alloc(size_t size)
{
    void *p = heap_caps_calloc(1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : calloc(1, size);
}

static inline void *net_realloc(void *ptr, size_t size)
{
    void *p = heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : realloc(ptr, size);
}

/* 单生产者单消费者字节环；调用方持锁。 */
typedef struct {
    uint8_t *data;
    uint32_t capacity, head, used;
} net_ring_t;

static inline int net_ring_init(net_ring_t *r, uint32_t capacity)
{
    r->data = net_alloc(capacity);
    r->capacity = r->data ? capacity : 0;
    r->head = r->used = 0;
    return r->data ? 0 : -1;
}

static inline void net_ring_free(net_ring_t *r)
{
    free(r->data);
    r->data = NULL;
    r->capacity = r->head = r->used = 0;
}

static inline uint32_t net_ring_space(const net_ring_t *r)
{
    return r->capacity - r->used;
}

static inline uint32_t net_ring_write(net_ring_t *r, const void *src, uint32_t length)
{
    const uint8_t *in = src;
    uint32_t n = length < net_ring_space(r) ? length : net_ring_space(r);
    for (uint32_t done = 0; done < n;) {
        uint32_t tail = (r->head + r->used) % r->capacity;
        uint32_t run = r->capacity - tail;
        if (run > n - done) run = n - done;
        memcpy(r->data + tail, in + done, run);
        r->used += run;
        done += run;
    }
    return n;
}

static inline uint32_t net_ring_read(net_ring_t *r, void *dst, uint32_t length)
{
    uint8_t *out = dst;
    uint32_t n = length < r->used ? length : r->used;
    for (uint32_t done = 0; done < n;) {
        uint32_t run = r->capacity - r->head;
        if (run > n - done) run = n - done;
        memcpy(out + done, r->data + r->head, run);
        r->head = (r->head + run) % r->capacity;
        r->used -= run;
        done += run;
    }
    return n;
}
