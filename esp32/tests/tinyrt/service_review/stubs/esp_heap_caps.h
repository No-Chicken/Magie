#pragma once
#include <stddef.h>
#include <stdint.h>
/* Match the IDF capability bits that distinguish PSRAM from internal/DMA RAM. */
#define MALLOC_CAP_8BIT (1u << 2)
#define MALLOC_CAP_DMA (1u << 3)
#define MALLOC_CAP_SPIRAM (1u << 10)
#define MALLOC_CAP_INTERNAL (1u << 11)
void *heap_caps_calloc(size_t count, size_t size, uint32_t caps);
