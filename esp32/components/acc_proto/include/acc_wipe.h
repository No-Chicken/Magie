#pragma once

#include <stddef.h>
#include <stdint.h>

/* A volatile store also clears transient copies just before they go out of scope. */
static inline void acc_wipe(void *buf, size_t n)
{
    volatile uint8_t *p = (volatile uint8_t *)buf;
    while (n--) *p++ = 0;
}
