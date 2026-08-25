#include "bsp_wallpaper_animation.h"

#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>
#include <inttypes.h>

#include "bsp_eebadge.h"
#include "bsp_wallpaper_animation_core.h"
#include "eebadge/storage.h"
#include "eebadge/wallpaper_animation.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#else
extern bool fake_runtime_animation_register(void (*callback)(void *), void *context);
extern void fake_runtime_animation_unregister(void *context);
extern uint32_t fake_runtime_animation_length(void);
extern size_t fake_runtime_animation_read_keyed(
    const char *key, uint32_t offset, uint8_t *bytes, size_t length);
extern bool fake_runtime_animation_callback_active(void);
extern void fake_runtime_animation_worker_done(void *context);
extern bool fake_runtime_animation_package_cache_allowed(void);
extern void *fake_runtime_animation_record_alloc(size_t bytes);
extern void fake_runtime_animation_record_free(void *memory);
extern void *bsp_wallpaper_host_alloc(size_t bytes);
extern void bsp_wallpaper_host_free(void *pixels);
#endif

#define BSP_WALLPAPER_DIRECTORY "/wallpapers"
#define BSP_WALLPAPER_SOURCE_CACHE_BYTES (64U * 1024U)
#define BSP_WALLPAPER_RECORD_BUFFER_COUNT 2U
#define BSP_WALLPAPER_PACKAGE_CACHE_RESERVE_BYTES (256U * 1024U)

#ifdef ESP_PLATFORM
static const char *TAG = "wallpaper_anim";
#endif

typedef struct {
    uint16_t frame_index;
    uint16_t changed_tile_count;
    uint32_t record_bytes;
    uint32_t flash_reads;
    uint64_t flash_read_us;
    uint64_t decode_us;
    uint64_t tile_apply_us;
    bool dense_path;
    bool cache_hit;
    uint64_t cache_fill_us;
} animation_frame_metrics_t;

typedef enum {
    ANIMATION_RECORD_FREE = 0,
    ANIMATION_RECORD_FILLING,
    ANIMATION_RECORD_READY,
    ANIMATION_RECORD_DECODING,
} animation_record_state_t;

typedef struct {
    uint8_t *bytes;
    size_t capacity;
    uint32_t offset;
    size_t length;
    uint16_t frame_index;
    uint32_t flash_reads;
    uint64_t flash_read_us;
    uint64_t cache_fill_us;
    bool cache_hit;
    animation_record_state_t state;
} animation_record_slot_t;

struct bsp_wallpaper_animation_player {
#ifdef ESP_PLATFORM
    StaticSemaphore_t lock_storage;
    SemaphoreHandle_t lock;
#else
    atomic_flag lock;
#endif
    bsp_wallpaper_animation_core_t core;
    wallpaper_animation_source_t source;
    wallpaper_animation_directory_t animation_directory;
    eebadge_directory_context_t directory;
    eebadge_blob_store_t blobs;
    eebadge_directory_blob_reader_t reader;
    bool reader_open;
    char blob_key[BSP_WALLPAPER_BLOB_KEY_BYTES];
    uint8_t *source_cache;
    uint32_t source_cache_offset;
    size_t source_cache_length;
    animation_record_slot_t records[BSP_WALLPAPER_RECORD_BUFFER_COUNT];
    animation_record_slot_t *active_record;
    size_t record_capacity;
    uint8_t *package_cache;
    bool package_cached[WALLPAPER_ANIMATION_MAX_FRAMES];
    uint16_t package_cached_count;
    bool package_cache_enabled;
    bool async_prefetch_enabled;
    bool prefetch_failed;
    uint16_t prefetch_next_frame;
    bool profile_reads;
    uint32_t profile_flash_reads;
    uint64_t profile_flash_read_us;
    uint8_t *pixels[BSP_WALLPAPER_ANIMATION_SLOT_COUNT];
    lv_image_dsc_t descriptors[BSP_WALLPAPER_ANIMATION_SLOT_COUNT];
    animation_frame_metrics_t metrics[BSP_WALLPAPER_ANIMATION_SLOT_COUNT];
    uint8_t scratch[WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES];
    uint16_t next_frame;
    uint64_t last_present_us;
    uint8_t last_complete_slot;
    bool have_last_complete;
    bool worker_active;
    bool worker_done;
    bool prefetch_worker_active;
    bool prefetch_worker_done;
    bool worker_finalized;
    bool cleaned;
    bool destroy_requested;
    bsp_wallpaper_animation_diagnostics_t diagnostics;
#ifdef ESP_PLATFORM
    TaskHandle_t task_handle;
    TaskHandle_t prefetch_task_handle;
#endif
};

static void player_lock(struct bsp_wallpaper_animation_player *player)
{
#ifdef ESP_PLATFORM
    (void)xSemaphoreTake(player->lock, portMAX_DELAY);
#else
    while (atomic_flag_test_and_set_explicit(&player->lock,
                                              memory_order_acquire)) {
    }
#endif
}

static void player_unlock(struct bsp_wallpaper_animation_player *player)
{
#ifdef ESP_PLATFORM
    (void)xSemaphoreGive(player->lock);
#else
    atomic_flag_clear_explicit(&player->lock, memory_order_release);
#endif
}

static bool canonical_blob_key(const char *blob_key)
{
    size_t length = 0U;
    bool nonzero = false;
    if (blob_key == NULL) {
        return false;
    }
    while (length < BSP_WALLPAPER_BLOB_KEY_BYTES && blob_key[length] != '\0') {
        ++length;
    }
    if (length != 15U || memcmp(blob_key, "wp_", 3U) != 0 ||
        memcmp(blob_key + 11U, ".bin", 4U) != 0) {
        return false;
    }
    for (size_t index = 3U; index < 11U; ++index) {
        if (blob_key[index] < '0' || blob_key[index] > '9') {
            return false;
        }
        nonzero = nonzero || blob_key[index] != '0';
    }
    return nonzero;
}

static void *allocate_frame(void)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(BSP_WALLPAPER_RGB565_BYTES,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return bsp_wallpaper_host_alloc(BSP_WALLPAPER_RGB565_BYTES);
#endif
}

static void free_frame(void *pixels)
{
#ifdef ESP_PLATFORM
    heap_caps_free(pixels);
#else
    bsp_wallpaper_host_free(pixels);
#endif
}

static uint8_t *allocate_source_cache(void)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(BSP_WALLPAPER_SOURCE_CACHE_BYTES,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(BSP_WALLPAPER_SOURCE_CACHE_BYTES);
#endif
}

static void free_source_cache(uint8_t *cache)
{
#ifdef ESP_PLATFORM
    heap_caps_free(cache);
#else
    free(cache);
#endif
}

static uint8_t *allocate_record_cache(size_t bytes)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return fake_runtime_animation_record_alloc(bytes);
#endif
}

static void free_record_cache(uint8_t *cache)
{
#ifdef ESP_PLATFORM
    heap_caps_free(cache);
#else
    fake_runtime_animation_record_free(cache);
#endif
}

#ifdef ESP_PLATFORM
typedef struct {
    const char *key;
    uint32_t length;
    bool found;
} blob_lookup_t;

static bool find_blob(void *context, const char *key, uint32_t size)
{
    blob_lookup_t *lookup = context;
    if (strcmp(key, lookup->key) == 0) {
        lookup->found = true;
        lookup->length = size;
    }
    return true;
}
#endif

static size_t source_backend_read(
    struct bsp_wallpaper_animation_player *player, uint32_t offset,
    uint8_t *bytes, size_t length)
{
#ifdef ESP_PLATFORM
    const int64_t started_us = esp_timer_get_time();
    const bool read = player->reader_open
        ? eebadge_directory_blob_reader_read(
              &player->reader, offset, bytes, length)
        : eebadge_blob_read(
              &player->blobs, player->blob_key, offset, bytes, length);
    const size_t actual = read ? length : 0U;
    const int64_t finished_us = esp_timer_get_time();
    if (player->profile_reads) {
        ++player->profile_flash_reads;
        if (finished_us >= started_us) {
            player->profile_flash_read_us +=
                (uint64_t)(finished_us - started_us);
        }
    }
    return actual;
#else
    return fake_runtime_animation_read_keyed(
        player->blob_key, offset, bytes, length);
#endif
}

static size_t source_read(void *context, uint32_t offset, uint8_t *bytes,
                          size_t length)
{
    struct bsp_wallpaper_animation_player *player = context;
    if (player == NULL || bytes == NULL || length == 0U ||
        offset > player->source.length ||
        length > player->source.length - offset) {
        return 0U;
    }
    if (player->active_record != NULL &&
        offset >= player->active_record->offset &&
        offset - player->active_record->offset <= player->active_record->length &&
        length <= player->active_record->length -
                      (offset - player->active_record->offset)) {
        memcpy(bytes,
               &player->active_record->bytes[
                   offset - player->active_record->offset],
               length);
        return length;
    }
    if (offset >= player->source_cache_offset &&
        offset - player->source_cache_offset <= player->source_cache_length &&
        length <= player->source_cache_length -
                      (offset - player->source_cache_offset)) {
        memcpy(
            bytes,
            &player->source_cache[offset - player->source_cache_offset],
            length);
        return length;
    }
    if (player->source_cache == NULL ||
        length > BSP_WALLPAPER_SOURCE_CACHE_BYTES) {
        return source_backend_read(player, offset, bytes, length);
    }
    size_t fill = player->source.length - offset;
    if (fill > BSP_WALLPAPER_SOURCE_CACHE_BYTES) {
        fill = BSP_WALLPAPER_SOURCE_CACHE_BYTES;
    }
    const size_t actual = source_backend_read(
        player, offset, player->source_cache, fill);
#ifdef ESP_PLATFORM
    /* A directory-backed read performs synchronous flash I/O. Let the idle
     * task run between bounded cache fills while decoding a dense frame. */
    vTaskDelay(1U);
#endif
    if (actual != fill) {
        player->source_cache_length = 0U;
        return 0U;
    }
    player->source_cache_offset = offset;
    player->source_cache_length = fill;
    memcpy(bytes, player->source_cache, length);
    return length;
}

static void configure_record_cache(
    struct bsp_wallpaper_animation_player *player)
{
    size_t maximum_span = 0U;
    for (uint16_t index = 0U;
         index < player->animation_directory.header.frame_count; ++index) {
        const uint32_t start =
            player->animation_directory.frames[index].record_offset;
        const uint32_t end =
            index + 1U < player->animation_directory.header.frame_count
                ? player->animation_directory.frames[index + 1U].record_offset
                : player->animation_directory.header.total_length;
        const size_t span = end >= start ? (size_t)(end - start) : 0U;
        if (span > maximum_span) {
            maximum_span = span;
        }
    }
    if (maximum_span == 0U) {
        return;
    }
    player->record_capacity = maximum_span;
    for (uint8_t index = 0U;
         index < BSP_WALLPAPER_RECORD_BUFFER_COUNT; ++index) {
        player->records[index].bytes = allocate_record_cache(maximum_span);
        if (player->records[index].bytes == NULL) {
            break;
        }
        player->records[index].capacity = maximum_span;
    }
}

static bool package_cache_is_safe(
    struct bsp_wallpaper_animation_player *player)
{
#ifdef ESP_PLATFORM
    const size_t package_bytes = player->source.length;
    const size_t remaining_required =
        BSP_WALLPAPER_RGB565_BYTES * BSP_WALLPAPER_ANIMATION_SLOT_COUNT +
        BSP_WALLPAPER_PACKAGE_CACHE_RESERVE_BYTES;
    const size_t free_bytes =
        heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    const size_t largest =
        heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return package_bytes <= largest &&
           package_bytes <= free_bytes &&
           remaining_required <= free_bytes - package_bytes;
#else
    (void)player;
    return fake_runtime_animation_package_cache_allowed();
#endif
}

static void configure_package_cache(
    struct bsp_wallpaper_animation_player *player)
{
    if (!package_cache_is_safe(player)) {
#ifdef ESP_PLATFORM
        ESP_LOGI(TAG,
                 "EEBADGE_ANIM_PACKAGE_CACHE enabled=0 package_bytes=%" PRIu32
                 " psram_free=%u psram_largest=%u reason=capacity_gate",
                 player->source.length,
                 (unsigned)heap_caps_get_free_size(
                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(
                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#endif
        return;
    }
    player->package_cache = allocate_record_cache(player->source.length);
    player->package_cache_enabled = player->package_cache != NULL;
#ifdef ESP_PLATFORM
    ESP_LOGI(TAG,
             "EEBADGE_ANIM_PACKAGE_CACHE enabled=%u package_bytes=%" PRIu32
             " mode=progressive",
             player->package_cache_enabled ? 1U : 0U,
             player->source.length);
#endif
}

static bool frame_record_span(
    const struct bsp_wallpaper_animation_player *player,
    uint16_t frame_index, uint32_t *start, size_t *span)
{
    if (frame_index >= player->animation_directory.header.frame_count ||
        start == NULL || span == NULL) {
        return false;
    }
    const uint32_t record_start =
        player->animation_directory.frames[frame_index].record_offset;
    const uint32_t end =
        frame_index + 1U < player->animation_directory.header.frame_count
            ? player->animation_directory.frames[frame_index + 1U].record_offset
            : player->animation_directory.header.total_length;
    const size_t length =
        end >= record_start ? (size_t)(end - record_start) : 0U;
    if (length == 0U || length > player->record_capacity) {
        return false;
    }
    *start = record_start;
    *span = length;
    return true;
}

static bool fill_record_slot(
    struct bsp_wallpaper_animation_player *player,
    animation_record_slot_t *record, uint16_t frame_index)
{
    uint32_t start = 0U;
    size_t span = 0U;
    if (record == NULL || record->bytes == NULL ||
        !frame_record_span(player, frame_index, &start, &span) ||
        span > record->capacity) {
        return false;
    }
#ifdef ESP_PLATFORM
    const int64_t started_us = esp_timer_get_time();
#endif
    bool cache_hit = player->package_cache_enabled &&
                     player->package_cached[frame_index];
    uint64_t flash_read_us = 0U;
    uint32_t flash_reads = 0U;
    if (cache_hit) {
        memcpy(record->bytes, &player->package_cache[start], span);
    } else {
#ifdef ESP_PLATFORM
        const int64_t flash_started_us = esp_timer_get_time();
#endif
        if (source_backend_read(player, start, record->bytes, span) != span) {
            return false;
        }
        flash_reads = 1U;
#ifdef ESP_PLATFORM
        const int64_t flash_finished_us = esp_timer_get_time();
        if (flash_finished_us >= flash_started_us) {
            flash_read_us = (uint64_t)(flash_finished_us - flash_started_us);
        }
#endif
        if (player->package_cache_enabled) {
            memcpy(&player->package_cache[start], record->bytes, span);
            if (!player->package_cached[frame_index]) {
                player->package_cached[frame_index] = true;
                ++player->package_cached_count;
            }
        }
    }
    record->offset = start;
    record->length = span;
    record->frame_index = frame_index;
    record->flash_reads = flash_reads;
    record->flash_read_us = flash_read_us;
    record->cache_hit = cache_hit;
#ifdef ESP_PLATFORM
    const int64_t finished_us = esp_timer_get_time();
    record->cache_fill_us = finished_us >= started_us
                                ? (uint64_t)(finished_us - started_us)
                                : 0U;
#else
    record->cache_fill_us = 0U;
#endif
    return true;
}

static animation_record_slot_t *synchronous_record(
    struct bsp_wallpaper_animation_player *player, uint16_t frame_index)
{
    animation_record_slot_t *record = &player->records[0];
    if (record->bytes == NULL || !fill_record_slot(player, record, frame_index)) {
        return NULL;
    }
    record->state = ANIMATION_RECORD_DECODING;
    return record;
}

static esp_err_t open_source(struct bsp_wallpaper_animation_player *player,
                             const char *blob_key)
{
    uint32_t length;
    size_t key_length = 0U;
    while (key_length < sizeof(player->blob_key) &&
           blob_key[key_length] != '\0') {
        ++key_length;
    }
    if (key_length >= sizeof(player->blob_key)) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(player->blob_key, 0, sizeof(player->blob_key));
    memcpy(player->blob_key, blob_key, key_length + 1U);
#ifdef ESP_PLATFORM
    blob_lookup_t lookup = {.key = player->blob_key};
    if (!eebadge_directory_context_init(&player->directory,
                                        BSP_WALLPAPER_DIRECTORY)) {
        return ESP_FAIL;
    }
    player->blobs = eebadge_directory_blob_store(&player->directory);
    if (!eebadge_blob_list(&player->blobs, find_blob, &lookup)) {
        return ESP_FAIL;
    }
    if (!lookup.found) {
        return ESP_ERR_NOT_FOUND;
    }
    length = lookup.length;
    player->reader_open = eebadge_directory_blob_reader_open(
        &player->reader, &player->directory, player->blob_key, length);
#else
    (void)blob_key;
    length = fake_runtime_animation_length();
    if (length == 0U) {
        return ESP_ERR_NOT_FOUND;
    }
#endif
    player->source = (wallpaper_animation_source_t){
        .read_at = source_read,
        .ctx = player,
        .length = length,
    };
    return ESP_OK;
}

static void setup_descriptor(lv_image_dsc_t *descriptor, const uint8_t *pixels)
{
    bsp_wallpaper_image_init_rgb565_descriptor(descriptor, pixels);
}

static void cleanup_slots(struct bsp_wallpaper_animation_player *player)
{
    void *released[BSP_WALLPAPER_ANIMATION_SLOT_COUNT] = {0};
    uint8_t *released_cache = NULL;
    uint8_t *released_records[BSP_WALLPAPER_RECORD_BUFFER_COUNT] = {0};
    uint8_t *released_package_cache = NULL;
    bool close_reader = false;
    if (player == NULL) {
        return;
    }
    player_lock(player);
    if (player->cleaned) {
        player_unlock(player);
        return;
    }
    player->cleaned = true;
    for (uint8_t index = 0U; index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
        released[index] = player->pixels[index];
        player->pixels[index] = NULL;
    }
    released_cache = player->source_cache;
    player->source_cache = NULL;
    for (uint8_t index = 0U;
         index < BSP_WALLPAPER_RECORD_BUFFER_COUNT; ++index) {
        released_records[index] = player->records[index].bytes;
        player->records[index].bytes = NULL;
    }
    released_package_cache = player->package_cache;
    player->package_cache = NULL;
    close_reader = player->reader_open;
    player->reader_open = false;
    player_unlock(player);
    for (uint8_t index = 0U; index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
        free_frame(released[index]);
    }
    free_source_cache(released_cache);
    for (uint8_t index = 0U;
         index < BSP_WALLPAPER_RECORD_BUFFER_COUNT; ++index) {
        free_record_cache(released_records[index]);
    }
    free_record_cache(released_package_cache);
#ifdef ESP_PLATFORM
    if (close_reader) {
        (void)eebadge_directory_blob_reader_close(&player->reader);
    }
#else
    (void)close_reader;
#endif
}

static bool has_borrowed_slot(const struct bsp_wallpaper_animation_player *player)
{
    for (uint8_t index = 0U; index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
        if (player->core.slots[index].state == BSP_WALLPAPER_ANIMATION_SLOT_DISPLAY) {
            return true;
        }
    }
    return false;
}

static void finish_worker(
    struct bsp_wallpaper_animation_player *player, bool prefetch_worker)
{
    bool cleanup = false;
    bool destroy = false;
    player_lock(player);
    if (prefetch_worker) {
        if (player->prefetch_worker_done) {
            player_unlock(player);
            return;
        }
        player->prefetch_worker_active = false;
        player->prefetch_worker_done = true;
#ifdef ESP_PLATFORM
        player->prefetch_task_handle = NULL;
#endif
    } else {
        if (player->worker_done) {
            player_unlock(player);
            return;
        }
        player->worker_active = false;
        player->worker_done = true;
#ifdef ESP_PLATFORM
        player->task_handle = NULL;
#endif
    }
    const bool all_workers_done =
        player->worker_done && player->prefetch_worker_done;
    player_unlock(player);
    if (!all_workers_done) {
        return;
    }
#ifndef ESP_PLATFORM
    if (!prefetch_worker) {
        fake_runtime_animation_worker_done(player);
    }
#endif

    player_lock(player);
    cleanup = bsp_wallpaper_animation_core_stop_requested(&player->core) &&
              !has_borrowed_slot(player);
    if (!cleanup) {
        player->worker_finalized = true;
    }
    player_unlock(player);
    if (cleanup) {
        cleanup_slots(player);
        player_lock(player);
        player->worker_finalized = true;
        destroy = player->destroy_requested;
        player_unlock(player);
    }
    if (destroy) {
        free(player);
    }
}

#ifdef ESP_PLATFORM
static animation_record_slot_t *find_free_record(
    struct bsp_wallpaper_animation_player *player)
{
    for (uint8_t index = 0U;
         index < BSP_WALLPAPER_RECORD_BUFFER_COUNT; ++index) {
        if (player->records[index].bytes != NULL &&
            player->records[index].state == ANIMATION_RECORD_FREE) {
            return &player->records[index];
        }
    }
    return NULL;
}

static animation_record_slot_t *find_ready_record(
    struct bsp_wallpaper_animation_player *player, uint16_t frame_index)
{
    for (uint8_t index = 0U;
         index < BSP_WALLPAPER_RECORD_BUFFER_COUNT; ++index) {
        if (player->records[index].state == ANIMATION_RECORD_READY &&
            player->records[index].frame_index == frame_index) {
            return &player->records[index];
        }
    }
    return NULL;
}

static void prefetch_worker_task(void *context)
{
    struct bsp_wallpaper_animation_player *player = context;
    for (;;) {
        player_lock(player);
        const bool stop =
            bsp_wallpaper_animation_core_stop_requested(&player->core);
        animation_record_slot_t *record = stop ? NULL : find_free_record(player);
        if (stop) {
            player_unlock(player);
            break;
        }
        if (record == NULL) {
            player_unlock(player);
            (void)xTaskNotifyWait(0U, UINT32_MAX, NULL, portMAX_DELAY);
            continue;
        }
        const uint16_t frame_index = player->prefetch_next_frame;
        record->state = ANIMATION_RECORD_FILLING;
        player_unlock(player);

        const bool filled = fill_record_slot(player, record, frame_index);
        player_lock(player);
        if (!filled) {
            record->state = ANIMATION_RECORD_FREE;
            player->prefetch_failed = true;
            ++player->diagnostics.read_failures;
            bsp_wallpaper_animation_core_request_stop(&player->core);
        } else if (bsp_wallpaper_animation_core_stop_requested(&player->core)) {
            record->state = ANIMATION_RECORD_FREE;
        } else {
            record->state = ANIMATION_RECORD_READY;
            player->prefetch_next_frame =
                (uint16_t)(frame_index + 1U);
            if (player->prefetch_next_frame ==
                player->animation_directory.header.frame_count) {
                player->prefetch_next_frame = 0U;
            }
        }
        if (player->task_handle != NULL) {
            xTaskNotifyGive(player->task_handle);
        }
        const bool failed = player->prefetch_failed;
        player_unlock(player);
        if (failed) {
            break;
        }
    }
    finish_worker(player, true);
    vTaskDelete(NULL);
}

static animation_record_slot_t *acquire_async_record(
    struct bsp_wallpaper_animation_player *player, uint16_t frame_index)
{
    for (;;) {
        player_lock(player);
        animation_record_slot_t *record =
            find_ready_record(player, frame_index);
        if (record != NULL) {
            record->state = ANIMATION_RECORD_DECODING;
            player->active_record = record;
            if (player->prefetch_task_handle != NULL) {
                xTaskNotifyGive(player->prefetch_task_handle);
            }
            player_unlock(player);
            return record;
        }
        const bool stop = player->prefetch_failed ||
            bsp_wallpaper_animation_core_stop_requested(&player->core);
        player_unlock(player);
        if (stop) {
            return NULL;
        }
        (void)xTaskNotifyWait(0U, UINT32_MAX, NULL, portMAX_DELAY);
    }
}
#endif

static animation_record_slot_t *acquire_frame_record(
    struct bsp_wallpaper_animation_player *player, uint16_t frame_index)
{
#ifdef ESP_PLATFORM
    if (player->async_prefetch_enabled) {
        return acquire_async_record(player, frame_index);
    }
#endif
    animation_record_slot_t *record =
        synchronous_record(player, frame_index);
    player->active_record = record;
    return record;
}

static void release_record(
    struct bsp_wallpaper_animation_player *player,
    animation_record_slot_t *record)
{
    if (record == NULL) {
        return;
    }
    player_lock(player);
    if (player->active_record == record) {
        player->active_record = NULL;
    }
    record->state = ANIMATION_RECORD_FREE;
#ifdef ESP_PLATFORM
    if (player->prefetch_task_handle != NULL) {
        xTaskNotifyGive(player->prefetch_task_handle);
    }
#endif
    player_unlock(player);
}

static bool worker_step(struct bsp_wallpaper_animation_player *player)
{
    uint8_t slot;
    wallpaper_animation_status_t status;
    if (player == NULL) {
        return true;
    }
    player_lock(player);
    if (bsp_wallpaper_animation_core_stop_requested(&player->core)) {
        player_unlock(player);
        return true;
    }
    if (!bsp_wallpaper_animation_core_reserve_decode(&player->core, &slot)) {
        player_unlock(player);
        return false;
    }
    const uint16_t frame_index = player->next_frame;
    const bool have_last_complete = player->have_last_complete;
    const uint8_t last_complete_slot = player->last_complete_slot;
    player_unlock(player);
    player->profile_flash_reads = 0U;
    player->profile_flash_read_us = 0U;
    player->profile_reads = !player->async_prefetch_enabled;
    status = WALLPAPER_ANIMATION_OK;
    const bool record_buffered = player->records[0].bytes != NULL;
    animation_record_slot_t *record = record_buffered
        ? acquire_frame_record(player, frame_index)
        : NULL;
    if (record_buffered && record == NULL) {
        player->profile_reads = false;
        player_lock(player);
        const bool stopped =
            bsp_wallpaper_animation_core_stop_requested(&player->core);
        player_unlock(player);
        if (stopped) {
            return true;
        }
        status = WALLPAPER_ANIMATION_READ_FAILED;
    }
    if (frame_index != 0U &&
        have_last_complete && status == WALLPAPER_ANIMATION_OK) {
        if (slot != last_complete_slot) {
            memcpy(player->pixels[slot], player->pixels[last_complete_slot],
                   BSP_WALLPAPER_RGB565_BYTES);
        }
        /* Complete frames and EEPA deltas share the RGB565-LE contract. */
    }
#ifdef ESP_PLATFORM
    const uint64_t flash_before_decode_us = player->profile_flash_read_us;
    const int64_t decode_started_us = esp_timer_get_time();
#else
    const uint64_t flash_before_decode_us = 0U;
#endif
    const bool dense_path =
        wallpaper_animation_frame_prefers_dense_path(
            &player->animation_directory.frames[frame_index]) &&
        record != NULL &&
        record->offset ==
            player->animation_directory.frames[frame_index].record_offset;
    if (status == WALLPAPER_ANIMATION_OK) {
        status = dense_path
            ? wallpaper_animation_decode_prefetched_frame(
                  &player->animation_directory, frame_index,
                  record->bytes, record->length,
                  player->pixels[slot], BSP_WALLPAPER_RGB565_BYTES)
            : wallpaper_animation_decode_frame_at(
                  &player->source, &player->animation_directory, frame_index,
                  player->pixels[slot], BSP_WALLPAPER_RGB565_BYTES,
                  player->scratch, sizeof(player->scratch));
    }
    player->profile_reads = false;
#ifdef ESP_PLATFORM
    const int64_t decode_finished_us = esp_timer_get_time();
    const uint64_t decode_us = decode_finished_us >= decode_started_us
                                   ? (uint64_t)(decode_finished_us - decode_started_us)
                                   : 0U;
#else
    const uint64_t decode_us = 0U;
#endif
    const uint64_t flash_during_decode_us =
        player->profile_flash_read_us >= flash_before_decode_us
            ? player->profile_flash_read_us - flash_before_decode_us
            : 0U;
    const animation_record_slot_t record_metrics =
        record != NULL ? *record : (animation_record_slot_t){0};
    release_record(player, record);
    player_lock(player);
    if (bsp_wallpaper_animation_core_stop_requested(&player->core)) {
        player_unlock(player);
        return true;
    }
    if (status != WALLPAPER_ANIMATION_OK) {
        if (status == WALLPAPER_ANIMATION_READ_FAILED) {
            ++player->diagnostics.read_failures;
        } else if (status == WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH) {
            ++player->diagnostics.crc_failures;
        } else {
            ++player->diagnostics.decode_failures;
        }
        bsp_wallpaper_animation_core_request_stop(&player->core);
        player_unlock(player);
        return true;
    }
    player->last_complete_slot = slot;
    player->have_last_complete = true;
    player->metrics[slot] = (animation_frame_metrics_t){
        .frame_index = frame_index,
        .changed_tile_count =
            player->animation_directory.frames[frame_index].changed_tile_count,
        .record_bytes =
            player->animation_directory.frames[frame_index].record_length,
        .flash_reads = record != NULL
                           ? record_metrics.flash_reads
                           : player->profile_flash_reads,
        .flash_read_us = record != NULL
                             ? record_metrics.flash_read_us
                             : player->profile_flash_read_us,
        .decode_us = decode_us,
        .tile_apply_us = decode_us >= flash_during_decode_us
                             ? decode_us - flash_during_decode_us
                             : 0U,
        .dense_path = dense_path,
        .cache_hit = record_metrics.cache_hit,
        .cache_fill_us = record_metrics.cache_fill_us,
    };
#ifdef ESP_PLATFORM
    ESP_LOGI(TAG,
             "EEBADGE_ANIM_DECODE frame_index=%u duration_ticks=%u "
             "record_bytes=%" PRIu32 " changed_tiles=%u flash_reads=%" PRIu32
             " flash_read_us=%" PRIu64 " decode_us=%" PRIu64
             " tile_apply_us=%" PRIu64 " cache_fill_us=%" PRIu64
             " cache_hit=%u path=%s",
             (unsigned)frame_index,
             (unsigned)player->animation_directory.frames[frame_index].duration_ticks,
             player->metrics[slot].record_bytes,
             (unsigned)player->metrics[slot].changed_tile_count,
             player->metrics[slot].flash_reads,
             player->metrics[slot].flash_read_us,
             player->metrics[slot].decode_us,
             player->metrics[slot].tile_apply_us,
             player->metrics[slot].cache_fill_us,
             player->metrics[slot].cache_hit ? 1U : 0U,
             dense_path ? "dense_prefetched_fullframe" : "sparse_tile");
#endif
    (void)bsp_wallpaper_animation_core_publish(&player->core, slot,
        player->animation_directory.frames[frame_index].duration_ticks,
        NULL);
    ++player->next_frame;
    if (player->next_frame ==
        player->animation_directory.header.frame_count) {
        player->next_frame = 0U;
    }
    player_unlock(player);
    return false;
}

#ifndef ESP_PLATFORM
static void worker_outer(void *context)
{
    struct bsp_wallpaper_animation_player *player = context;
    if (worker_step(player)) {
        fake_runtime_animation_unregister(player);
        finish_worker(player, false);
        return;
    }
}
#endif

#ifdef ESP_PLATFORM
static void player_worker(void *context)
{
    struct bsp_wallpaper_animation_player *player = context;
    for (;;) {
        player_lock(player);
        const bool stop = bsp_wallpaper_animation_core_stop_requested(&player->core);
        player_unlock(player);
        if (stop) {
            break;
        }
        if (worker_step(player)) {
            break;
        }
        player_lock(player);
        const bool should_wait = !bsp_wallpaper_animation_core_stop_requested(&player->core);
        player_unlock(player);
        if (should_wait) {
            (void)xTaskNotifyWait(0U, UINT32_MAX, NULL, portMAX_DELAY);
        }
    }
    finish_worker(player, false);
    vTaskDelete(NULL);
}
#endif

esp_err_t bsp_wallpaper_animation_cover_load(const char *blob_key,
                                             bsp_wallpaper_image_t *cover)
{
    struct bsp_wallpaper_animation_player player;
    wallpaper_animation_status_t status;
    uint8_t scratch[WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES];
    if (cover == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(cover, 0, sizeof(*cover));
    if (!canonical_blob_key(blob_key)) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(&player, 0, sizeof(player));
    player.source_cache = allocate_source_cache();
    if (player.source_cache == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t result = open_source(&player, blob_key);
    if (result != ESP_OK) {
        free_source_cache(player.source_cache);
        return result;
    }
    status = wallpaper_animation_read_directory(
        &player.source, &player.animation_directory);
    if (status != WALLPAPER_ANIMATION_OK) {
#ifdef ESP_PLATFORM
        if (player.reader_open) {
            (void)eebadge_directory_blob_reader_close(&player.reader);
        }
#endif
        free_source_cache(player.source_cache);
        return ESP_FAIL;
    }
    const uint32_t cover_record_start =
        player.animation_directory.frames[0].record_offset;
    const uint32_t cover_record_end =
        player.animation_directory.header.frame_count > 1U
            ? player.animation_directory.frames[1].record_offset
            : player.animation_directory.header.total_length;
    if (cover_record_end - cover_record_start >
        BSP_WALLPAPER_SOURCE_CACHE_BYTES) {
        configure_record_cache(&player);
    }
    cover->pixels = allocate_frame();
    if (cover->pixels == NULL) {
        free_source_cache(player.source_cache);
        for (uint8_t index = 0U;
             index < BSP_WALLPAPER_RECORD_BUFFER_COUNT; ++index) {
            free_record_cache(player.records[index].bytes);
        }
#ifdef ESP_PLATFORM
        if (player.reader_open) {
            (void)eebadge_directory_blob_reader_close(&player.reader);
        }
#endif
        return ESP_ERR_NO_MEM;
    }
    animation_record_slot_t *record = player.records[0].bytes != NULL
        ? synchronous_record(&player, 0U)
        : NULL;
    if (player.records[0].bytes != NULL && record == NULL) {
        bsp_wallpaper_image_release(cover);
        free_source_cache(player.source_cache);
        for (uint8_t index = 0U;
             index < BSP_WALLPAPER_RECORD_BUFFER_COUNT; ++index) {
            free_record_cache(player.records[index].bytes);
        }
#ifdef ESP_PLATFORM
        if (player.reader_open) {
            (void)eebadge_directory_blob_reader_close(&player.reader);
        }
#endif
        return ESP_FAIL;
    }
    player.active_record = record;
    status = wallpaper_animation_decode_frame_at(
        &player.source, &player.animation_directory, 0U, cover->pixels,
        BSP_WALLPAPER_RGB565_BYTES, scratch, sizeof(scratch));
    if (status != WALLPAPER_ANIMATION_OK) {
        bsp_wallpaper_image_release(cover);
        free_source_cache(player.source_cache);
        for (uint8_t index = 0U;
             index < BSP_WALLPAPER_RECORD_BUFFER_COUNT; ++index) {
            free_record_cache(player.records[index].bytes);
        }
#ifdef ESP_PLATFORM
        if (player.reader_open) {
            (void)eebadge_directory_blob_reader_close(&player.reader);
        }
#endif
        return ESP_FAIL;
    }
    cover->bytes = BSP_WALLPAPER_RGB565_BYTES;
    setup_descriptor(&cover->descriptor, cover->pixels);
    free_source_cache(player.source_cache);
    for (uint8_t index = 0U;
         index < BSP_WALLPAPER_RECORD_BUFFER_COUNT; ++index) {
        free_record_cache(player.records[index].bytes);
    }
#ifdef ESP_PLATFORM
    if (player.reader_open) {
        (void)eebadge_directory_blob_reader_close(&player.reader);
    }
#endif
    return ESP_OK;
}

esp_err_t bsp_wallpaper_animation_start(const char *blob_key, uint32_t generation,
                                        bsp_wallpaper_animation_player_t **out_player)
{
    struct bsp_wallpaper_animation_player *player;
    wallpaper_animation_status_t status;
    if (out_player == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_player = NULL;
    if (!canonical_blob_key(blob_key)) {
        return ESP_ERR_INVALID_ARG;
    }
    player = calloc(1U, sizeof(*player));
    if (player == NULL) {
        return ESP_ERR_NO_MEM;
    }
    player->prefetch_worker_done = true;
#ifdef ESP_PLATFORM
    player->lock = xSemaphoreCreateMutexStatic(&player->lock_storage);
    if (player->lock == NULL) {
        free(player);
        return ESP_ERR_NO_MEM;
    }
#else
    atomic_flag_clear_explicit(&player->lock, memory_order_relaxed);
#endif
    player->source_cache = allocate_source_cache();
    if (player->source_cache == NULL) {
        free(player);
        return ESP_ERR_NO_MEM;
    }
    esp_err_t result = open_source(player, blob_key);
    if (result != ESP_OK) {
        free_source_cache(player->source_cache);
        free(player);
        return result;
    }
    status = wallpaper_animation_read_directory(
        &player->source, &player->animation_directory);
    if (status != WALLPAPER_ANIMATION_OK) {
        ++player->diagnostics.start_failures;
#ifdef ESP_PLATFORM
        if (player->reader_open) {
            (void)eebadge_directory_blob_reader_close(&player->reader);
        }
#endif
        free_source_cache(player->source_cache);
        free(player);
        return ESP_FAIL;
    }
    configure_record_cache(player);
    configure_package_cache(player);
    player->source_cache_length = 0U;
    bsp_wallpaper_animation_core_init(&player->core, generation);
    for (uint8_t index = 0U; index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
        player->pixels[index] = allocate_frame();
        if (player->pixels[index] == NULL) {
            cleanup_slots(player);
            free(player);
            return ESP_ERR_NO_MEM;
        }
        setup_descriptor(&player->descriptors[index], player->pixels[index]);
    }
    player->worker_active = true;
#ifdef ESP_PLATFORM
    player->async_prefetch_enabled =
        player->records[0].bytes != NULL &&
        player->records[1].bytes != NULL;
    if (player->async_prefetch_enabled) {
        player->prefetch_worker_active = true;
        player->prefetch_worker_done = false;
        if (xTaskCreate(prefetch_worker_task, "wallpaper_prefetch", 3072U,
                        player, 4U, &player->prefetch_task_handle) != pdPASS) {
            player->prefetch_worker_active = false;
            player->prefetch_worker_done = true;
            player->async_prefetch_enabled = false;
        }
    }
    if (xTaskCreate(player_worker, "wallpaper_decode", 4096U, player, 4U,
                    &player->task_handle) != pdPASS) {
        player->worker_active = false;
        player_lock(player);
        bsp_wallpaper_animation_core_request_stop(&player->core);
        player_unlock(player);
        if (player->prefetch_task_handle != NULL) {
            xTaskNotifyGive(player->prefetch_task_handle);
            for (;;) {
                player_lock(player);
                const bool prefetch_done = player->prefetch_worker_done;
                player_unlock(player);
                if (prefetch_done) {
                    break;
                }
                vTaskDelay(1U);
            }
        }
        cleanup_slots(player);
        free(player);
        return ESP_FAIL;
    }
#else
    if (!fake_runtime_animation_register(worker_outer, player)) {
        player->worker_active = false;
        cleanup_slots(player);
        free(player);
        return ESP_FAIL;
    }
#endif
    *out_player = player;
    return ESP_OK;
}

bool bsp_wallpaper_animation_poll_frame(bsp_wallpaper_animation_player_t *player,
                                        uint64_t now_us,
                                        bsp_wallpaper_animation_frame_t *frame)
{
    uint8_t slot;
    uint32_t sequence;
    uint16_t duration_ticks;
    if (player == NULL || frame == NULL) {
        return false;
    }
    player_lock(player);
    const uint64_t target_deadline_us =
        player->core.clock_started ? player->core.deadline_us : now_us;
#ifndef ESP_PLATFORM
    (void)target_deadline_us;
#endif
    if (!bsp_wallpaper_animation_core_poll(&player->core, now_us, &slot, &sequence,
                                           &duration_ticks)) {
        uint64_t observed_now = now_us;
        bool ready = false;
        if (player->core.clock_started && observed_now < player->core.last_now_us) {
            observed_now = player->core.last_now_us;
        }
        for (uint8_t index = 0U; index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
            ready = ready || player->core.slots[index].state ==
                                 BSP_WALLPAPER_ANIMATION_SLOT_READY;
        }
        if (player->core.clock_started && observed_now >= player->core.deadline_us &&
            !ready && !bsp_wallpaper_animation_core_stop_requested(&player->core)) {
            ++player->diagnostics.underruns;
        }
        player_unlock(player);
        return false;
    }
    *frame = (bsp_wallpaper_animation_frame_t){
        .descriptor = &player->descriptors[slot],
        .generation = player->core.generation,
        .sequence = sequence,
        .duration_ticks = duration_ticks,
        .slot = slot,
    };
#ifdef ESP_PLATFORM
    const uint64_t actual_present_us =
        now_us < player->core.last_now_us ? player->core.last_now_us : now_us;
    const uint64_t overrun_us = actual_present_us > target_deadline_us
                                    ? actual_present_us - target_deadline_us
                                    : 0U;
    const animation_frame_metrics_t metrics = player->metrics[slot];
    const uint64_t period_us =
        player->last_present_us != 0U && actual_present_us >= player->last_present_us
            ? actual_present_us - player->last_present_us
            : 0U;
    player->last_present_us = actual_present_us;
    ESP_LOGI(TAG,
             "EEBADGE_ANIM_PRESENT frame_index=%u duration_ticks=%u "
             "target_deadline=%" PRIu64 " actual_present=%" PRIu64
             " period_us=%" PRIu64 " overrun_us=%" PRIu64
             " lcd_flush_us=%" PRIu32 " dropped=%u reanchored=%u",
             (unsigned)metrics.frame_index, (unsigned)duration_ticks,
             target_deadline_us, actual_present_us, period_us, overrun_us,
             bsp_display_last_refresh_us(),
             (unsigned)player->core.last_dropped_ready_frames,
             player->core.last_reanchored ? 1U : 0U);
#endif
    player_unlock(player);
#ifdef ESP_PLATFORM
    player_lock(player);
    if (player->task_handle != NULL) { xTaskNotifyGive(player->task_handle); }
    player_unlock(player);
#endif
    return true;
}

void bsp_wallpaper_animation_release_frame(bsp_wallpaper_animation_player_t *player,
                                           uint8_t slot, uint32_t sequence)
{
    if (player == NULL) {
        return;
    }
    player_lock(player);
    bsp_wallpaper_animation_core_release(&player->core, slot, sequence);
    const bool cleanup = player->worker_finalized &&
                         bsp_wallpaper_animation_core_stop_requested(&player->core) &&
                         !has_borrowed_slot(player);
    const bool destroy = cleanup && player->destroy_requested;
#ifdef ESP_PLATFORM
    if (!player->worker_finalized && player->task_handle != NULL) {
        xTaskNotifyGive(player->task_handle);
    }
#endif
    player_unlock(player);
    if (cleanup) {
        cleanup_slots(player);
    }
    if (destroy) {
        free(player);
        return;
    }
}

void bsp_wallpaper_animation_request_stop(bsp_wallpaper_animation_player_t *player)
{
    if (player == NULL) {
        return;
    }
    player_lock(player);
    bsp_wallpaper_animation_core_request_stop(&player->core);
#ifdef ESP_PLATFORM
    if (player->task_handle != NULL) { xTaskNotifyGive(player->task_handle); }
    if (player->prefetch_task_handle != NULL) {
        xTaskNotifyGive(player->prefetch_task_handle);
    }
    player_unlock(player);
#else
    player_unlock(player);
    if (!fake_runtime_animation_callback_active()) { worker_outer(player); }
#endif
}

bool bsp_wallpaper_animation_take_stopped(bsp_wallpaper_animation_player_t *player,
                                          bsp_wallpaper_animation_diagnostics_t *diagnostics)
{
    if (player == NULL) {
        return false;
    }
    player_lock(player);
    const bool stopped = player->worker_finalized &&
                         bsp_wallpaper_animation_core_stop_requested(&player->core);
    if (!stopped) { player_unlock(player); return false; }
    if (diagnostics != NULL) {
        *diagnostics = player->diagnostics;
    }
    player_unlock(player);
    return true;
}

void bsp_wallpaper_animation_destroy(bsp_wallpaper_animation_player_t *player)
{
    if (player == NULL) {
        return;
    }
    bool finalize = false;
    player_lock(player);
    player->destroy_requested = true;
    bsp_wallpaper_animation_core_request_stop(&player->core);
#ifdef ESP_PLATFORM
    if (player->task_handle != NULL) {
        xTaskNotifyGive(player->task_handle);
    }
    if (player->prefetch_task_handle != NULL) {
        xTaskNotifyGive(player->prefetch_task_handle);
    }
#endif
    finalize = player->worker_finalized && !has_borrowed_slot(player);
    if (finalize) {
        player->cleaned = true;
    }
    player_unlock(player);
    if (finalize) {
        /* The finalizer owns the object after this point. */
        for (uint8_t index = 0U; index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
            free_frame(player->pixels[index]);
            player->pixels[index] = NULL;
        }
        free_source_cache(player->source_cache);
        player->source_cache = NULL;
        for (uint8_t index = 0U;
             index < BSP_WALLPAPER_RECORD_BUFFER_COUNT; ++index) {
            free_record_cache(player->records[index].bytes);
            player->records[index].bytes = NULL;
        }
        free_record_cache(player->package_cache);
        player->package_cache = NULL;
#ifdef ESP_PLATFORM
        if (player->reader_open) {
            player->reader_open = false;
            (void)eebadge_directory_blob_reader_close(&player->reader);
        }
#endif
        free(player);
        return;
    }
#ifndef ESP_PLATFORM
    if (!fake_runtime_animation_callback_active()) {
        worker_outer(player);
        return;
    }
#endif
    /* A running worker observes stop under the same lock and becomes the only
     * finalizer. No player access is permitted after this return. */
}
