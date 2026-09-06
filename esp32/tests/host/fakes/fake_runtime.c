#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "eebadge/storage.h"
#include "fake_runtime.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

struct fake_queue {
    size_t length;
    size_t item_size;
    size_t head;
    size_t tail;
    size_t count;
    unsigned char *storage;
};

SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *storage)
{
    if (storage == NULL) {
        return NULL;
    }
    storage->available = true;
    return storage;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore,
                          TickType_t ticks_to_wait)
{
    (void)ticks_to_wait;
    if (semaphore == NULL || !semaphore->available) {
        return pdFALSE;
    }
    semaphore->available = false;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    if (semaphore == NULL) {
        return pdFALSE;
    }
    semaphore->available = true;
    return pdTRUE;
}

void vSemaphoreDelete(SemaphoreHandle_t semaphore)
{
    if (semaphore != NULL) {
        semaphore->available = false;
    }
}

bool eebadge_directory_context_init(
    eebadge_directory_context_t *context, const char *base_path)
{
    (void)context;
    (void)base_path;
    return false;
}

eebadge_blob_store_t eebadge_directory_blob_store(
    eebadge_directory_context_t *context)
{
    (void)context;
    return (eebadge_blob_store_t){0};
}

bool eebadge_blob_list(
    const eebadge_blob_store_t *store,
    eebadge_blob_visitor_t visitor, void *visitor_ctx)
{
    (void)store;
    (void)visitor;
    (void)visitor_ctx;
    return false;
}

bool eebadge_blob_read(
    const eebadge_blob_store_t *store, const char *key, uint32_t offset,
    uint8_t *bytes, size_t length)
{
    (void)store;
    (void)key;
    (void)offset;
    (void)bytes;
    (void)length;
    return false;
}

static size_t s_queue_creates;
static size_t s_queue_deletes;
static size_t s_queue_fail_create_after = SIZE_MAX;
static size_t s_event_loop_creates;
static size_t s_event_loop_deletes;
static esp_err_t s_event_loop_create_result;
static esp_event_base_t s_handler_base;
static int32_t s_handler_id;
static esp_event_handler_t s_handler;
static void *s_handler_arg;
static const uint8_t *s_animation_bytes;
static uint32_t s_animation_length;
static fake_runtime_decode_callback_t s_decode_callback;
static void *s_decode_context;
static size_t s_animation_allocations;
static size_t s_animation_frees;
static size_t s_animation_live_allocations;
static size_t s_animation_fail_after = (size_t)-1;
static size_t s_animation_record_allocations;
static size_t s_animation_record_live_allocations;
static size_t s_animation_record_fail_once_at = (size_t)-1;
static size_t s_animation_task_creates;
static size_t s_animation_task_deletes;
static size_t s_animation_reads;
static size_t s_animation_read_bytes;
static bool s_animation_fail_task_create;
static bool s_animation_package_cache_allowed = true;
static bool s_animation_fail_reads;
static fake_runtime_read_hook_t s_animation_read_hook;
static void *s_animation_read_hook_context;
static fake_runtime_worker_done_hook_t s_animation_worker_done_hook;
static void *s_animation_worker_done_hook_context;
static bool s_animation_read_active;
static size_t s_animation_free_while_read;
static char s_animation_expected_key[16];
static size_t s_animation_wrong_key_reads;
static size_t s_animation_keyed_reads;

void fake_runtime_reset(void)
{
    s_queue_creates = 0;
    s_queue_deletes = 0;
    s_queue_fail_create_after = SIZE_MAX;
    s_event_loop_creates = 0;
    s_event_loop_deletes = 0;
    s_event_loop_create_result = ESP_OK;
    s_handler_base = NULL;
    s_handler_id = 0;
    s_handler = NULL;
    s_handler_arg = NULL;
    s_animation_bytes = NULL;
    s_animation_length = 0U;
    s_decode_callback = NULL;
    s_decode_context = NULL;
    s_animation_allocations = 0U;
    s_animation_frees = 0U;
    s_animation_live_allocations = 0U;
    s_animation_fail_after = (size_t)-1;
    s_animation_record_allocations = 0U;
    s_animation_record_live_allocations = 0U;
    s_animation_record_fail_once_at = (size_t)-1;
    s_animation_task_creates = 0U;
    s_animation_task_deletes = 0U;
    s_animation_reads = 0U;
    s_animation_read_bytes = 0U;
    s_animation_fail_task_create = false;
    s_animation_package_cache_allowed = true;
    s_animation_fail_reads = false;
    s_animation_read_hook = NULL;
    s_animation_read_hook_context = NULL;
    s_animation_worker_done_hook = NULL;
    s_animation_worker_done_hook_context = NULL;
    s_animation_read_active = false;
    s_animation_free_while_read = 0U;
    memset(s_animation_expected_key, 0, sizeof(s_animation_expected_key));
    s_animation_wrong_key_reads = 0U;
    s_animation_keyed_reads = 0U;
}

void fake_runtime_animation_set_blob(const uint8_t *bytes, uint32_t length)
{
    s_animation_bytes = bytes;
    s_animation_length = length;
    strcpy(s_animation_expected_key, "wp_00000001.bin");
}

void fake_runtime_animation_expect_key(const char *key)
{
    assert(key != NULL);
    assert(strlen(key) < sizeof(s_animation_expected_key));
    strcpy(s_animation_expected_key, key);
}

void fake_runtime_animation_fail_alloc_after(size_t successful_allocations)
{
    s_animation_fail_after = successful_allocations;
}

void fake_runtime_animation_fail_record_alloc_once_at(size_t allocation_index)
{
    s_animation_record_fail_once_at = allocation_index;
}

void fake_runtime_animation_fail_task_create(bool fail)
{
    s_animation_fail_task_create = fail;
}

void fake_runtime_animation_fail_reads(bool fail)
{
    s_animation_fail_reads = fail;
}

void fake_runtime_animation_set_read_hook(fake_runtime_read_hook_t hook,
                                           void *context)
{
    s_animation_read_hook = hook;
    s_animation_read_hook_context = context;
}

void fake_runtime_animation_set_worker_done_hook(
    fake_runtime_worker_done_hook_t hook, void *context)
{
    s_animation_worker_done_hook = hook;
    s_animation_worker_done_hook_context = context;
}

void fake_runtime_animation_worker_done(void *context)
{
    if (s_animation_worker_done_hook != NULL) {
        fake_runtime_worker_done_hook_t hook = s_animation_worker_done_hook;
        void *hook_context = s_animation_worker_done_hook_context;
        s_animation_worker_done_hook = NULL;
        s_animation_worker_done_hook_context = NULL;
        assert(context == hook_context);
        hook(hook_context);
    }
}

bool fake_runtime_animation_package_cache_allowed(void)
{
    return s_animation_package_cache_allowed;
}

void fake_runtime_animation_set_package_cache_allowed(bool allowed)
{
    s_animation_package_cache_allowed = allowed;
}

void fake_runtime_complete_decode(void)
{
    if (s_decode_callback != NULL) {
        s_decode_callback(s_decode_context);
    }
}

size_t fake_runtime_live_allocations(void) { return s_animation_live_allocations; }
size_t fake_runtime_allocation_count(void) { return s_animation_allocations; }
size_t fake_runtime_free_count(void) { return s_animation_frees; }
size_t fake_runtime_task_create_count(void) { return s_animation_task_creates; }
size_t fake_runtime_task_delete_count(void) { return s_animation_task_deletes; }
size_t fake_runtime_read_count(void) { return s_animation_reads; }
size_t fake_runtime_read_bytes(void) { return s_animation_read_bytes; }
size_t fake_runtime_free_while_read_count(void) { return s_animation_free_while_read; }
size_t fake_runtime_wrong_key_read_count(void) { return s_animation_wrong_key_reads; }
size_t fake_runtime_keyed_read_count(void) { return s_animation_keyed_reads; }

bool fake_runtime_animation_register(fake_runtime_decode_callback_t callback,
                                     void *context)
{
    if (callback == NULL || s_animation_fail_task_create ||
        s_decode_callback != NULL) {
        return false;
    }
    s_decode_callback = callback;
    s_decode_context = context;
    ++s_animation_task_creates;
    return true;
}

void fake_runtime_animation_unregister(void *context)
{
    if (s_decode_callback != NULL && s_decode_context == context) {
        s_decode_callback = NULL;
        s_decode_context = NULL;
        ++s_animation_task_deletes;
    }
}

bool fake_runtime_animation_callback_active(void)
{
    return s_animation_read_active;
}

uint32_t fake_runtime_animation_length(void) { return s_animation_length; }

static size_t animation_read_bytes(
    uint32_t offset, uint8_t *bytes, size_t length)
{
    s_animation_read_active = true;
    if (s_animation_read_hook != NULL) {
        fake_runtime_read_hook_t hook = s_animation_read_hook;
        s_animation_read_hook = NULL;
        hook(s_animation_read_hook_context);
    }
    if (s_animation_fail_reads || s_animation_bytes == NULL ||
        offset > s_animation_length || length > s_animation_length - offset) {
        s_animation_read_active = false;
        return 0U;
    }
    memcpy(bytes, s_animation_bytes + offset, length);
    s_animation_read_active = false;
    return length;
}

size_t fake_runtime_animation_read(uint32_t offset, uint8_t *bytes,
                                   size_t length)
{
    ++s_animation_reads;
    s_animation_read_bytes += length;
    return animation_read_bytes(offset, bytes, length);
}

size_t fake_runtime_animation_read_keyed(
    const char *key, uint32_t offset, uint8_t *bytes, size_t length)
{
    ++s_animation_reads;
    s_animation_read_bytes += length;
    ++s_animation_keyed_reads;
    if (key == NULL || strcmp(key, s_animation_expected_key) != 0) {
        ++s_animation_wrong_key_reads;
        return 0U;
    }
    return animation_read_bytes(offset, bytes, length);
}

void *bsp_wallpaper_host_alloc(size_t bytes)
{
    if (s_animation_allocations >= s_animation_fail_after) {
        return NULL;
    }
    void *memory = malloc(bytes);
    if (memory != NULL) {
        ++s_animation_allocations;
        ++s_animation_live_allocations;
    }
    return memory;
}

size_t fake_runtime_animation_record_live_allocations(void)
{
    return s_animation_record_live_allocations;
}

void *fake_runtime_animation_record_alloc(size_t bytes)
{
    const size_t allocation = s_animation_record_allocations++;
    if (allocation == s_animation_record_fail_once_at) {
        s_animation_record_fail_once_at = (size_t)-1;
        return NULL;
    }
    void *memory = malloc(bytes);
    if (memory != NULL) {
        ++s_animation_record_live_allocations;
    }
    return memory;
}

void fake_runtime_animation_record_free(void *memory)
{
    if (memory != NULL) {
        free(memory);
        --s_animation_record_live_allocations;
    }
}

void bsp_wallpaper_host_free(void *pixels)
{
    if (pixels != NULL) {
        if (s_animation_read_active) {
            ++s_animation_free_while_read;
        }
        free(pixels);
        ++s_animation_frees;
        --s_animation_live_allocations;
    }
}

const char *bsp_wallpaper_host_directory(void)
{
    return ".";
}

void fake_event_loop_create_result(esp_err_t result)
{
    s_event_loop_create_result = result;
}

void fake_queue_fail_create_after(size_t successful_creates)
{
    s_queue_fail_create_after = successful_creates;
}

size_t fake_queue_create_count(void) { return s_queue_creates; }
size_t fake_queue_delete_count(void) { return s_queue_deletes; }
size_t fake_event_loop_create_count(void) { return s_event_loop_creates; }
size_t fake_event_loop_delete_count(void) { return s_event_loop_deletes; }

QueueHandle_t xQueueCreate(size_t length, size_t item_size)
{
    if (s_queue_creates >= s_queue_fail_create_after) {
        return NULL;
    }
    struct fake_queue *queue = calloc(1, sizeof(*queue));
    if (queue == NULL) {
        return NULL;
    }
    queue->storage = calloc(length, item_size);
    if (queue->storage == NULL) {
        free(queue);
        return NULL;
    }
    queue->length = length;
    queue->item_size = item_size;
    ++s_queue_creates;
    return queue;
}

void vQueueDelete(QueueHandle_t queue)
{
    if (queue == NULL) {
        return;
    }
    free(queue->storage);
    free(queue);
    ++s_queue_deletes;
}

BaseType_t xQueueSend(QueueHandle_t queue, const void *item,
                      TickType_t ticks_to_wait)
{
    (void)ticks_to_wait;
    if (queue == NULL || item == NULL || queue->count == queue->length) {
        return pdFALSE;
    }
    memcpy(queue->storage + queue->tail * queue->item_size,
           item, queue->item_size);
    queue->tail = (queue->tail + 1U) % queue->length;
    ++queue->count;
    return pdTRUE;
}

BaseType_t xQueueReceive(QueueHandle_t queue, void *item,
                         TickType_t ticks_to_wait)
{
    (void)ticks_to_wait;
    if (queue == NULL || item == NULL || queue->count == 0) {
        return pdFALSE;
    }
    memcpy(item, queue->storage + queue->head * queue->item_size,
           queue->item_size);
    queue->head = (queue->head + 1U) % queue->length;
    --queue->count;
    return pdTRUE;
}

esp_err_t esp_event_loop_create_default(void)
{
    ++s_event_loop_creates;
    return s_event_loop_create_result;
}

esp_err_t esp_event_loop_delete_default(void)
{
    ++s_event_loop_deletes;
    return ESP_OK;
}

esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id,
                                     esp_event_handler_t handler, void *arg)
{
    if (handler == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    s_handler_base = base;
    s_handler_id = id;
    s_handler = handler;
    s_handler_arg = arg;
    return ESP_OK;
}

esp_err_t esp_event_post(esp_event_base_t base, int32_t id,
                         void *data, size_t data_size, uint32_t ticks)
{
    (void)data_size;
    (void)ticks;
    if (s_handler != NULL && s_handler_base == base &&
        (s_handler_id == id || s_handler_id == ESP_EVENT_ANY_ID)) {
        s_handler(s_handler_arg, base, id, data);
    }
    return ESP_OK;
}

const char *esp_err_to_name(esp_err_t error)
{
    (void)error;
    return "fake";
}
