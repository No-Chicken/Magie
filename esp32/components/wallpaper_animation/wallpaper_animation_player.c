#include "eebadge/wallpaper_animation_player.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "eebadge/storage.h"
#include "eebadge/wallpaper_animation.h"
#include "wallpaper_animation_player_core.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#else
extern bool fake_runtime_animation_register(void (*callback)(void *),
                                            void *context);
extern void fake_runtime_animation_unregister(void *context);
extern uint32_t fake_runtime_animation_length(void);
extern size_t fake_runtime_animation_read_keyed(
    const char *key, uint32_t offset, uint8_t *bytes, size_t length);
extern bool fake_runtime_animation_callback_active(void);
extern void fake_runtime_animation_worker_done(void *context);
extern void *wallpaper_animation_host_alloc(size_t bytes);
extern void wallpaper_animation_host_free(void *pixels);
#endif

#define WALLPAPER_DIRECTORY "/wallpapers"
#define WALLPAPER_BLOB_KEY_BYTES 32U
#define WALLPAPER_FRAME_ALIGNMENT 16U

typedef struct {
    eebadge_directory_context_t directory;
    eebadge_blob_store_t blobs;
    eebadge_directory_blob_reader_t reader;
    bool reader_open;
    char blob_key[WALLPAPER_BLOB_KEY_BYTES];
    uint32_t length;
} wallpaper_animation_reader_t;

struct wallpaper_animation_player {
#ifdef ESP_PLATFORM
    StaticSemaphore_t lock_storage;
    SemaphoreHandle_t lock;
#else
    atomic_flag lock;
#endif
    wallpaper_animation_player_core_t core;
    wallpaper_animation_reader_t reader;
    wallpaper_animation_source_t source;
    wallpaper_animation_directory_t animation;
    uint8_t *pixels[WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT];
    uint16_t next_frame_index;
    bool worker_active;
    bool worker_done;
    bool worker_finalized;
    bool cleaned;
    bool destroy_requested;
    wallpaper_animation_player_diagnostics_t diagnostics;
#ifdef ESP_PLATFORM
    TaskHandle_t task_handle;
#endif
};

static void player_lock(wallpaper_animation_player_t *player)
{
#ifdef ESP_PLATFORM
    (void)xSemaphoreTake(player->lock, portMAX_DELAY);
#else
    while (atomic_flag_test_and_set_explicit(&player->lock,
                                              memory_order_acquire)) {
    }
#endif
}

static void player_unlock(wallpaper_animation_player_t *player)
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
    while (length < WALLPAPER_BLOB_KEY_BYTES && blob_key[length] != '\0') {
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

static void set_failure(
    wallpaper_animation_failure_t *failure,
    wallpaper_animation_failure_t value)
{
    if (failure != NULL) {
        *failure = value;
    }
}

static wallpaper_animation_failure_t failure_from_status(
    wallpaper_animation_status_t status)
{
    if (status == WALLPAPER_ANIMATION_OK) {
        return WALLPAPER_ANIMATION_FAILURE_NONE;
    }
    if (status == WALLPAPER_ANIMATION_INVALID_ARGUMENT) {
        return WALLPAPER_ANIMATION_FAILURE_ARGUMENT;
    }
    if (status == WALLPAPER_ANIMATION_READ_FAILED) {
        return WALLPAPER_ANIMATION_FAILURE_READ;
    }
    if (status == WALLPAPER_ANIMATION_HEADER_CRC_MISMATCH ||
        status == WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH) {
        return WALLPAPER_ANIMATION_FAILURE_CRC;
    }
    return WALLPAPER_ANIMATION_FAILURE_FORMAT;
}

static wallpaper_animation_failure_t failure_from_esp(esp_err_t result)
{
    if (result == ESP_ERR_INVALID_ARG) {
        return WALLPAPER_ANIMATION_FAILURE_ARGUMENT;
    }
    if (result == ESP_ERR_NO_MEM) {
        return WALLPAPER_ANIMATION_FAILURE_RESOURCE;
    }
    return result == ESP_OK ? WALLPAPER_ANIMATION_FAILURE_NONE
                            : WALLPAPER_ANIMATION_FAILURE_READ;
}

static uint8_t *allocate_frame(void)
{
#ifdef ESP_PLATFORM
    return heap_caps_aligned_alloc(
        WALLPAPER_FRAME_ALIGNMENT, WALLPAPER_ANIMATION_FRAME_BYTES,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return wallpaper_animation_host_alloc(WALLPAPER_ANIMATION_FRAME_BYTES);
#endif
}

static void free_frame(void *pixels)
{
#ifdef ESP_PLATFORM
    heap_caps_free(pixels);
#else
    wallpaper_animation_host_free(pixels);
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

static size_t source_read(void *context, uint32_t offset, uint8_t *bytes,
                          size_t length)
{
    wallpaper_animation_reader_t *reader = context;
    if (reader == NULL || bytes == NULL || length == 0U ||
        offset > reader->length || length > reader->length - offset) {
        return 0U;
    }
#ifdef ESP_PLATFORM
    return reader->reader_open && eebadge_directory_blob_reader_read(
                                      &reader->reader, offset, bytes, length)
               ? length
               : 0U;
#else
    return fake_runtime_animation_read_keyed(
        reader->blob_key, offset, bytes, length);
#endif
}

static esp_err_t open_source(wallpaper_animation_reader_t *reader,
                             const char *blob_key,
                             wallpaper_animation_source_t *source)
{
    const size_t key_length = strlen(blob_key);
    memset(reader, 0, sizeof(*reader));
    memcpy(reader->blob_key, blob_key, key_length + 1U);
#ifdef ESP_PLATFORM
    blob_lookup_t lookup = {.key = reader->blob_key};
    if (!eebadge_directory_context_init(&reader->directory,
                                        WALLPAPER_DIRECTORY)) {
        return ESP_FAIL;
    }
    reader->blobs = eebadge_directory_blob_store(&reader->directory);
    if (!eebadge_blob_list(&reader->blobs, find_blob, &lookup)) {
        return ESP_FAIL;
    }
    if (!lookup.found) {
        return ESP_ERR_NOT_FOUND;
    }
    reader->length = lookup.length;
    reader->reader_open = eebadge_directory_blob_reader_open(
        &reader->reader, &reader->directory, reader->blob_key, reader->length);
    if (!reader->reader_open) {
        return ESP_FAIL;
    }
#else
    reader->length = fake_runtime_animation_length();
    if (reader->length == 0U) {
        return ESP_ERR_NOT_FOUND;
    }
#endif
    *source = (wallpaper_animation_source_t){
        .read_at = source_read,
        .ctx = reader,
        .length = reader->length,
    };
    return ESP_OK;
}

static bool close_source(wallpaper_animation_reader_t *reader)
{
#ifdef ESP_PLATFORM
    if (reader->reader_open) {
        reader->reader_open = false;
        return eebadge_directory_blob_reader_close(&reader->reader);
    }
#else
    (void)reader;
#endif
    return true;
}

static bool has_borrowed_slot(const wallpaper_animation_player_t *player)
{
    for (uint8_t index = 0U; index < WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT;
         ++index) {
        if (player->core.slots[index].state ==
            WALLPAPER_ANIMATION_PLAYER_SLOT_DISPLAY) {
            return true;
        }
    }
    return false;
}

static void cleanup_resources(wallpaper_animation_player_t *player)
{
    void *released[WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT] = {0};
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
    for (uint8_t index = 0U; index < WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT;
         ++index) {
        released[index] = player->pixels[index];
        player->pixels[index] = NULL;
    }
    close_reader = player->reader.reader_open;
    player_unlock(player);
    for (uint8_t index = 0U; index < WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT;
         ++index) {
        free_frame(released[index]);
    }
#ifdef ESP_PLATFORM
    if (close_reader) {
        (void)close_source(&player->reader);
    }
#else
    (void)close_reader;
#endif
}

typedef enum {
    WORKER_PROGRESS = 0,
    WORKER_WAIT,
    WORKER_STOP,
} worker_result_t;

static worker_result_t worker_step(wallpaper_animation_player_t *player)
{
    uint8_t slot = 0U;
    if (player == NULL) {
        return WORKER_STOP;
    }
    player_lock(player);
    if (wallpaper_animation_player_core_stop_requested(&player->core)) {
        player_unlock(player);
        return WORKER_STOP;
    }
    if (!wallpaper_animation_player_core_reserve_load(&player->core, &slot)) {
        player_unlock(player);
        return WORKER_WAIT;
    }
    const uint16_t frame_index = player->next_frame_index;
    player_unlock(player);

    const wallpaper_animation_status_t status = wallpaper_animation_read_frame(
        &player->source, &player->animation, frame_index,
        player->pixels[slot], WALLPAPER_ANIMATION_FRAME_BYTES);

    player_lock(player);
    if (wallpaper_animation_player_core_stop_requested(&player->core)) {
        player->core.slots[slot].state = WALLPAPER_ANIMATION_PLAYER_SLOT_FREE;
        ++player->diagnostics.stale_frames;
        player_unlock(player);
        return WORKER_STOP;
    }
    if (status != WALLPAPER_ANIMATION_OK) {
        player->core.slots[slot].state = WALLPAPER_ANIMATION_PLAYER_SLOT_FREE;
        if (status == WALLPAPER_ANIMATION_READ_FAILED) {
            ++player->diagnostics.read_failures;
        } else if (status == WALLPAPER_ANIMATION_FRAME_CRC_MISMATCH) {
            ++player->diagnostics.crc_failures;
        } else {
            ++player->diagnostics.format_failures;
        }
        wallpaper_animation_player_core_request_stop(&player->core);
        player_unlock(player);
        return WORKER_STOP;
    }
    if (!wallpaper_animation_player_core_publish(
            &player->core, slot,
            player->animation.frames[frame_index].duration_ticks, NULL)) {
        player->core.slots[slot].state = WALLPAPER_ANIMATION_PLAYER_SLOT_FREE;
        ++player->diagnostics.format_failures;
        wallpaper_animation_player_core_request_stop(&player->core);
        player_unlock(player);
        return WORKER_STOP;
    }
    player->next_frame_index = (uint16_t)(frame_index + 1U);
    if (player->next_frame_index == player->animation.header.frame_count) {
        player->next_frame_index = 0U;
    }
    player_unlock(player);
    return WORKER_PROGRESS;
}

static void finish_worker(wallpaper_animation_player_t *player)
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
    cleanup = wallpaper_animation_player_core_stop_requested(&player->core) &&
              !has_borrowed_slot(player);
    if (!cleanup) {
        player->worker_finalized = true;
    }
    player_unlock(player);
    if (cleanup) {
        cleanup_resources(player);
        player_lock(player);
        player->worker_finalized = true;
        destroy = player->destroy_requested;
        player_unlock(player);
    }
    if (destroy) {
        free(player);
    }
}

#ifndef ESP_PLATFORM
static void worker_outer(void *context)
{
    wallpaper_animation_player_t *player = context;
    const worker_result_t result = worker_step(player);
    if (result == WORKER_STOP) {
        fake_runtime_animation_unregister(player);
        finish_worker(player);
    }
}
#else
static void player_worker(void *context)
{
    wallpaper_animation_player_t *player = context;
    for (;;) {
        const worker_result_t result = worker_step(player);
        if (result == WORKER_STOP) {
            break;
        }
        if (result == WORKER_WAIT) {
            (void)xTaskNotifyWait(0U, UINT32_MAX, NULL, portMAX_DELAY);
        }
    }
    finish_worker(player);
    vTaskDelete(NULL);
}
#endif

esp_err_t wallpaper_animation_cover_load(
    const char *blob_key, wallpaper_animation_cover_t *cover,
    wallpaper_animation_failure_t *failure)
{
    wallpaper_animation_reader_t reader;
    wallpaper_animation_source_t source;
    wallpaper_animation_directory_t animation;
    set_failure(failure, WALLPAPER_ANIMATION_FAILURE_NONE);
    if (cover == NULL) {
        set_failure(failure, WALLPAPER_ANIMATION_FAILURE_ARGUMENT);
        return ESP_ERR_INVALID_ARG;
    }
    memset(cover, 0, sizeof(*cover));
    if (!canonical_blob_key(blob_key)) {
        set_failure(failure, WALLPAPER_ANIMATION_FAILURE_ARGUMENT);
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t result = open_source(&reader, blob_key, &source);
    if (result != ESP_OK) {
        set_failure(failure, failure_from_esp(result));
        return result;
    }
    wallpaper_animation_status_t status =
        wallpaper_animation_read_directory(&source, &animation);
    if (status != WALLPAPER_ANIMATION_OK) {
        (void)close_source(&reader);
        set_failure(failure, failure_from_status(status));
        return ESP_FAIL;
    }
    cover->pixels = allocate_frame();
    if (cover->pixels == NULL) {
        (void)close_source(&reader);
        set_failure(failure, WALLPAPER_ANIMATION_FAILURE_RESOURCE);
        return ESP_ERR_NO_MEM;
    }
    status = wallpaper_animation_read_frame(
        &source, &animation, 0U, cover->pixels,
        WALLPAPER_ANIMATION_FRAME_BYTES);
    if (status != WALLPAPER_ANIMATION_OK) {
        set_failure(failure, failure_from_status(status));
        (void)close_source(&reader);
        wallpaper_animation_cover_release(cover);
        return ESP_FAIL;
    }
    if (!close_source(&reader)) {
        set_failure(failure, WALLPAPER_ANIMATION_FAILURE_READ);
        wallpaper_animation_cover_release(cover);
        return ESP_FAIL;
    }
    cover->bytes = WALLPAPER_ANIMATION_FRAME_BYTES;
    return ESP_OK;
}

void wallpaper_animation_cover_release(wallpaper_animation_cover_t *cover)
{
    if (cover == NULL) {
        return;
    }
    free_frame(cover->pixels);
    memset(cover, 0, sizeof(*cover));
}

esp_err_t wallpaper_animation_player_start(
    const char *blob_key, uint32_t generation,
    wallpaper_animation_player_t **out_player,
    wallpaper_animation_failure_t *failure)
{
    set_failure(failure, WALLPAPER_ANIMATION_FAILURE_NONE);
    if (out_player == NULL) {
        set_failure(failure, WALLPAPER_ANIMATION_FAILURE_ARGUMENT);
        return ESP_ERR_INVALID_ARG;
    }
    *out_player = NULL;
    if (!canonical_blob_key(blob_key)) {
        set_failure(failure, WALLPAPER_ANIMATION_FAILURE_ARGUMENT);
        return ESP_ERR_INVALID_ARG;
    }
    wallpaper_animation_player_t *player = calloc(1U, sizeof(*player));
    if (player == NULL) {
        set_failure(failure, WALLPAPER_ANIMATION_FAILURE_RESOURCE);
        return ESP_ERR_NO_MEM;
    }
#ifdef ESP_PLATFORM
    player->lock = xSemaphoreCreateMutexStatic(&player->lock_storage);
    if (player->lock == NULL) {
        free(player);
        set_failure(failure, WALLPAPER_ANIMATION_FAILURE_RESOURCE);
        return ESP_ERR_NO_MEM;
    }
#else
    atomic_flag_clear_explicit(&player->lock, memory_order_relaxed);
#endif
    esp_err_t result = open_source(&player->reader, blob_key, &player->source);
    if (result != ESP_OK) {
        free(player);
        set_failure(failure, failure_from_esp(result));
        return result;
    }
    const wallpaper_animation_status_t status =
        wallpaper_animation_read_directory(&player->source,
                                           &player->animation);
    if (status != WALLPAPER_ANIMATION_OK) {
        (void)close_source(&player->reader);
        free(player);
        set_failure(failure, failure_from_status(status));
        return ESP_FAIL;
    }
    wallpaper_animation_player_core_init(&player->core, generation);
    for (uint8_t index = 0U; index < WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT;
         ++index) {
        player->pixels[index] = allocate_frame();
        if (player->pixels[index] == NULL) {
            cleanup_resources(player);
            free(player);
            set_failure(failure, WALLPAPER_ANIMATION_FAILURE_RESOURCE);
            return ESP_ERR_NO_MEM;
        }
    }
    player->worker_active = true;
#ifdef ESP_PLATFORM
    if (xTaskCreate(player_worker, "wallpaper_raw", 4096U, player, 4U,
                    &player->task_handle) != pdPASS) {
        player->worker_active = false;
        wallpaper_animation_player_core_request_stop(&player->core);
        cleanup_resources(player);
        free(player);
        set_failure(failure, WALLPAPER_ANIMATION_FAILURE_RESOURCE);
        return ESP_FAIL;
    }
#else
    if (!fake_runtime_animation_register(worker_outer, player)) {
        player->worker_active = false;
        wallpaper_animation_player_core_request_stop(&player->core);
        cleanup_resources(player);
        free(player);
        set_failure(failure, WALLPAPER_ANIMATION_FAILURE_RESOURCE);
        return ESP_FAIL;
    }
#endif
    *out_player = player;
    return ESP_OK;
}

bool wallpaper_animation_player_poll(
    wallpaper_animation_player_t *player, uint64_t now_us,
    wallpaper_animation_player_frame_t *frame)
{
    uint8_t slot = 0U;
    uint32_t sequence = 0U;
    uint16_t duration_ticks = 0U;
    if (player == NULL || frame == NULL) {
        return false;
    }
    player_lock(player);
    if (!wallpaper_animation_player_core_poll(
            &player->core, now_us, &slot, &sequence, &duration_ticks)) {
        uint64_t observed_now = now_us;
        bool ready = false;
        if (player->core.clock_started &&
            observed_now < player->core.last_now_us) {
            observed_now = player->core.last_now_us;
        }
        for (uint8_t index = 0U;
             index < WALLPAPER_ANIMATION_PLAYER_SLOT_COUNT; ++index) {
            ready = ready ||
                    player->core.slots[index].state ==
                        WALLPAPER_ANIMATION_PLAYER_SLOT_READY;
        }
        if (player->core.clock_started &&
            observed_now >= player->core.deadline_us && !ready &&
            !wallpaper_animation_player_core_stop_requested(&player->core)) {
            ++player->diagnostics.underruns;
        }
        player_unlock(player);
        return false;
    }
    player->diagnostics.late_frame_drops +=
        player->core.last_dropped_ready_frames;
    *frame = (wallpaper_animation_player_frame_t){
        .pixels = player->pixels[slot],
        .generation = player->core.generation,
        .sequence = sequence,
        .duration_ticks = duration_ticks,
        .slot = slot,
    };
#ifdef ESP_PLATFORM
    if (player->task_handle != NULL) {
        xTaskNotifyGive(player->task_handle);
    }
#endif
    player_unlock(player);
    return true;
}

void wallpaper_animation_player_release(
    wallpaper_animation_player_t *player, uint8_t slot, uint32_t sequence)
{
    if (player == NULL) {
        return;
    }
    player_lock(player);
    wallpaper_animation_player_core_release(&player->core, slot, sequence);
    const bool cleanup =
        player->worker_finalized &&
        wallpaper_animation_player_core_stop_requested(&player->core) &&
        !has_borrowed_slot(player);
    const bool destroy = cleanup && player->destroy_requested;
#ifdef ESP_PLATFORM
    if (!player->worker_finalized && player->task_handle != NULL) {
        xTaskNotifyGive(player->task_handle);
    }
#endif
    player_unlock(player);
    if (cleanup) {
        cleanup_resources(player);
    }
    if (destroy) {
        free(player);
    }
}

void wallpaper_animation_player_request_stop(wallpaper_animation_player_t *player)
{
    if (player == NULL) {
        return;
    }
    player_lock(player);
    wallpaper_animation_player_core_request_stop(&player->core);
#ifdef ESP_PLATFORM
    if (player->task_handle != NULL) {
        xTaskNotifyGive(player->task_handle);
    }
#endif
    player_unlock(player);
#ifndef ESP_PLATFORM
    if (!fake_runtime_animation_callback_active()) {
        worker_outer(player);
    }
#endif
}

bool wallpaper_animation_player_take_stopped(
    wallpaper_animation_player_t *player,
    wallpaper_animation_player_diagnostics_t *diagnostics)
{
    if (player == NULL) {
        return false;
    }
    player_lock(player);
    const bool stopped =
        player->worker_finalized &&
        wallpaper_animation_player_core_stop_requested(&player->core);
    if (stopped && diagnostics != NULL) {
        *diagnostics = player->diagnostics;
    }
    player_unlock(player);
    return stopped;
}

void wallpaper_animation_player_destroy(wallpaper_animation_player_t *player)
{
    if (player == NULL) {
        return;
    }
    player_lock(player);
    player->destroy_requested = true;
    wallpaper_animation_player_core_request_stop(&player->core);
#ifdef ESP_PLATFORM
    if (player->task_handle != NULL) {
        xTaskNotifyGive(player->task_handle);
    }
#endif
    const bool finalize = player->worker_finalized &&
                          !has_borrowed_slot(player);
    player_unlock(player);
    if (finalize) {
        cleanup_resources(player);
        free(player);
        return;
    }
#ifndef ESP_PLATFORM
    if (!fake_runtime_animation_callback_active()) {
        worker_outer(player);
    }
#endif
}
