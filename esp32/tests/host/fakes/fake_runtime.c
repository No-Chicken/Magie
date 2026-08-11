#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "fake_runtime.h"
#include "freertos/queue.h"

struct fake_queue {
    size_t length;
    size_t item_size;
    size_t head;
    size_t tail;
    size_t count;
    unsigned char *storage;
};

static size_t s_queue_creates;
static size_t s_queue_deletes;
static size_t s_event_loop_creates;
static size_t s_event_loop_deletes;
static esp_err_t s_event_loop_create_result;
static esp_event_base_t s_handler_base;
static int32_t s_handler_id;
static esp_event_handler_t s_handler;
static void *s_handler_arg;

void fake_runtime_reset(void)
{
    s_queue_creates = 0;
    s_queue_deletes = 0;
    s_event_loop_creates = 0;
    s_event_loop_deletes = 0;
    s_event_loop_create_result = ESP_OK;
    s_handler_base = NULL;
    s_handler_id = 0;
    s_handler = NULL;
    s_handler_arg = NULL;
}

void fake_event_loop_create_result(esp_err_t result)
{
    s_event_loop_create_result = result;
}

size_t fake_queue_create_count(void) { return s_queue_creates; }
size_t fake_queue_delete_count(void) { return s_queue_deletes; }
size_t fake_event_loop_create_count(void) { return s_event_loop_creates; }
size_t fake_event_loop_delete_count(void) { return s_event_loop_deletes; }

QueueHandle_t xQueueCreate(size_t length, size_t item_size)
{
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
