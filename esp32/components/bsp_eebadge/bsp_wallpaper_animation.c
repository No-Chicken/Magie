#include "bsp_wallpaper_animation.h"

#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>

#include "bsp_wallpaper_animation_core.h"
#include "eebadge/storage.h"
#include "eebadge/wallpaper_animation.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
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
extern void *bsp_wallpaper_host_alloc(size_t bytes);
extern void bsp_wallpaper_host_free(void *pixels);
#endif

#define BSP_WALLPAPER_DIRECTORY "/wallpapers"
#define BSP_WALLPAPER_SOURCE_CACHE_BYTES 2048U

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
    char blob_key[BSP_WALLPAPER_BLOB_KEY_BYTES];
    uint8_t source_cache[BSP_WALLPAPER_SOURCE_CACHE_BYTES];
    uint32_t source_cache_offset;
    size_t source_cache_length;
    uint8_t *pixels[BSP_WALLPAPER_ANIMATION_SLOT_COUNT];
    lv_image_dsc_t descriptors[BSP_WALLPAPER_ANIMATION_SLOT_COUNT];
    uint8_t scratch[WALLPAPER_ANIMATION_TILE_SCRATCH_BYTES];
    uint16_t next_frame;
    uint8_t last_complete_slot;
    bool have_last_complete;
    bool worker_active;
    bool worker_done;
    bool worker_finalized;
    bool cleaned;
    bool destroy_requested;
    bsp_wallpaper_animation_diagnostics_t diagnostics;
#ifdef ESP_PLATFORM
    TaskHandle_t task_handle;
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

static void prepare_panel_byte_order(uint8_t *pixels)
{
    for (size_t index = 0U; index < BSP_WALLPAPER_RGB565_BYTES; index += 2U) {
        const uint8_t low = pixels[index];
        pixels[index] = pixels[index + 1U];
        pixels[index + 1U] = low;
    }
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
    return eebadge_blob_read(&player->blobs, player->blob_key, offset, bytes, length)
               ? length
               : 0U;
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
    if (length > sizeof(player->source_cache)) {
        return source_backend_read(player, offset, bytes, length);
    }
    size_t fill = player->source.length - offset;
    if (fill > sizeof(player->source_cache)) {
        fill = sizeof(player->source_cache);
    }
    const size_t actual = source_backend_read(
        player, offset, player->source_cache, fill);
    if (actual != fill) {
        player->source_cache_length = 0U;
        return 0U;
    }
    player->source_cache_offset = offset;
    player->source_cache_length = fill;
    memcpy(bytes, player->source_cache, length);
    return length;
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
    memset(descriptor, 0, sizeof(*descriptor));
#ifdef ESP_PLATFORM
    *descriptor = (lv_image_dsc_t){
        .header = {
            .magic = LV_IMAGE_HEADER_MAGIC,
            .cf = LV_COLOR_FORMAT_RGB565,
            .flags = LV_IMAGE_FLAGS_USER1,
            .w = BSP_WALLPAPER_WIDTH,
            .h = BSP_WALLPAPER_HEIGHT,
            .stride = BSP_WALLPAPER_WIDTH * 2U,
        },
        .data_size = BSP_WALLPAPER_RGB565_BYTES,
        .data = pixels,
    };
#else
    (void)pixels;
    descriptor->reserved = 1U;
#endif
}

static void cleanup_slots(struct bsp_wallpaper_animation_player *player)
{
    void *released[BSP_WALLPAPER_ANIMATION_SLOT_COUNT] = {0};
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
    player_unlock(player);
    for (uint8_t index = 0U; index < BSP_WALLPAPER_ANIMATION_SLOT_COUNT; ++index) {
        free_frame(released[index]);
    }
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

static void finish_worker(struct bsp_wallpaper_animation_player *player)
{
    bool cleanup = false;
    bool destroy = false;
    player_lock(player);
    if (player->worker_done) {
        player_unlock(player);
        return;
    }
    player->worker_active = false;
    player->worker_done = true;
#ifdef ESP_PLATFORM
    player->task_handle = NULL;
#endif
    player_unlock(player);
#ifndef ESP_PLATFORM
    fake_runtime_animation_worker_done(player);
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
    status = WALLPAPER_ANIMATION_OK;
    if (frame_index != 0U &&
        have_last_complete) {
        if (slot != last_complete_slot) {
            memcpy(player->pixels[slot], player->pixels[last_complete_slot],
                   BSP_WALLPAPER_RGB565_BYTES);
        }
        /* Stored complete frames use panel order; EEPA deltas require LE. */
        prepare_panel_byte_order(player->pixels[slot]);
    }
    status = wallpaper_animation_decode_frame_at(
        &player->source, &player->animation_directory, frame_index,
        player->pixels[slot], BSP_WALLPAPER_RGB565_BYTES,
        player->scratch, sizeof(player->scratch));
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
    prepare_panel_byte_order(player->pixels[slot]);
    player->last_complete_slot = slot;
    player->have_last_complete = true;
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
        finish_worker(player);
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
    finish_worker(player);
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
    esp_err_t result = open_source(&player, blob_key);
    if (result != ESP_OK) {
        return result;
    }
    status = wallpaper_animation_read_directory(
        &player.source, &player.animation_directory);
    if (status != WALLPAPER_ANIMATION_OK) {
        return ESP_FAIL;
    }
    cover->pixels = allocate_frame();
    if (cover->pixels == NULL) {
        return ESP_ERR_NO_MEM;
    }
    status = wallpaper_animation_decode_frame_at(
        &player.source, &player.animation_directory, 0U, cover->pixels,
        BSP_WALLPAPER_RGB565_BYTES, scratch, sizeof(scratch));
    if (status != WALLPAPER_ANIMATION_OK) {
        bsp_wallpaper_image_release(cover);
        return ESP_FAIL;
    }
    prepare_panel_byte_order(cover->pixels);
    cover->bytes = BSP_WALLPAPER_RGB565_BYTES;
    setup_descriptor(&cover->descriptor, cover->pixels);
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
#ifdef ESP_PLATFORM
    player->lock = xSemaphoreCreateMutexStatic(&player->lock_storage);
    if (player->lock == NULL) {
        free(player);
        return ESP_ERR_NO_MEM;
    }
#else
    atomic_flag_clear_explicit(&player->lock, memory_order_relaxed);
#endif
    esp_err_t result = open_source(player, blob_key);
    if (result != ESP_OK) {
        free(player);
        return result;
    }
    status = wallpaper_animation_read_directory(
        &player->source, &player->animation_directory);
    if (status != WALLPAPER_ANIMATION_OK) {
        ++player->diagnostics.start_failures;
        free(player);
        return ESP_FAIL;
    }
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
    if (xTaskCreate(player_worker, "wallpaper_decode", 4096U, player, 4U,
                    &player->task_handle) != pdPASS) {
        player->worker_active = false;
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
    const bool worker_done = player->worker_done;
#ifdef ESP_PLATFORM
    if (player->task_handle != NULL) { xTaskNotifyGive(player->task_handle); }
    player_unlock(player);
#else
    player_unlock(player);
    if (!fake_runtime_animation_callback_active()) { worker_outer(player); }
#endif
    if (worker_done) { finish_worker(player); }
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
