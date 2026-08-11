#include "lvgl.h"

#include <string.h>

#include "esp_heap_caps.h"

static const uint32_t k_lvgl_psram_caps =
    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
static const uint32_t k_lvgl_fallback_caps =
    MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

void lv_mem_init(void)
{
}

void lv_mem_deinit(void)
{
}

lv_mem_pool_t lv_mem_add_pool(void *mem, size_t bytes)
{
    (void)mem;
    (void)bytes;
    return NULL;
}

void lv_mem_remove_pool(lv_mem_pool_t pool)
{
    (void)pool;
}

void *lv_malloc_core(size_t size)
{
    return heap_caps_malloc_prefer(
        size, 2U, k_lvgl_psram_caps, k_lvgl_fallback_caps);
}

void *lv_realloc_core(void *pointer, size_t new_size)
{
    return heap_caps_realloc_prefer(
        pointer, new_size, 2U,
        k_lvgl_psram_caps, k_lvgl_fallback_caps);
}

void lv_free_core(void *pointer)
{
    heap_caps_free(pointer);
}

void lv_mem_monitor_core(lv_mem_monitor_t *monitor)
{
    if (monitor == NULL) {
        return;
    }
    multi_heap_info_t info = {0};
    heap_caps_get_info(&info, k_lvgl_psram_caps);
    memset(monitor, 0, sizeof(*monitor));
    monitor->total_size =
        info.total_allocated_bytes + info.total_free_bytes;
    monitor->free_cnt = info.free_blocks;
    monitor->free_size = info.total_free_bytes;
    monitor->free_biggest_size = info.largest_free_block;
    monitor->used_cnt = info.allocated_blocks;
    monitor->max_used =
        monitor->total_size -
        heap_caps_get_minimum_free_size(k_lvgl_psram_caps);
    if (monitor->total_size > 0U) {
        monitor->used_pct = (uint8_t)(
            (monitor->total_size - monitor->free_size) * 100U /
            monitor->total_size);
    }
}

lv_result_t lv_mem_test_core(void)
{
    void *probe = lv_malloc_core(1U);
    if (probe == NULL) {
        return LV_RESULT_INVALID;
    }
    lv_free_core(probe);
    return LV_RESULT_OK;
}
