#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define MALLOC_CAP_8BIT 4
void *heap_caps_malloc(size_t,unsigned);
void *heap_caps_calloc(size_t,size_t,unsigned);
void heap_caps_free(void *);
size_t heap_caps_get_allocated_size(void *);
size_t heap_caps_get_free_size(unsigned);
size_t heap_caps_get_largest_free_block(unsigned);
void heap_caps_print_heap_info(unsigned);

#include <stdint.h>
#define MALLOC_CAP_DMA 8
typedef struct {
 size_t total_free_bytes,total_allocated_bytes,largest_free_block;
 size_t minimum_free_bytes,allocated_blocks,free_blocks,total_blocks;
} multi_heap_info_t;
size_t heap_caps_get_total_size(uint32_t);
void heap_caps_get_info(multi_heap_info_t *,uint32_t);
void heap_caps_register_failed_alloc_callback(void (*)(size_t,uint32_t,const char *));
size_t esp_get_free_heap_size(void);
