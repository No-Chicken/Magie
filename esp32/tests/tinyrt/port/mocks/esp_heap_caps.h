#pragma once
#include <stddef.h>
#include <stdint.h>
#define MALLOC_CAP_8BIT (1u << 2)
#define MALLOC_CAP_SPIRAM (1u << 10)
#define MALLOC_CAP_INTERNAL (1u << 11)
typedef struct {
    size_t total_free_bytes, total_allocated_bytes, largest_free_block;
    size_t minimum_free_bytes, allocated_blocks, free_blocks, total_blocks;
} multi_heap_info_t;
size_t heap_caps_get_total_size(uint32_t caps);
size_t heap_caps_get_free_size(uint32_t caps);
size_t heap_caps_get_largest_free_block(uint32_t caps);
void heap_caps_get_info(multi_heap_info_t *info,uint32_t caps);
