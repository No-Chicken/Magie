#include "fake_ble_runtime.h"

#include <stdlib.h>
#include <string.h>

#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

struct fake_queue {
    size_t length;
    size_t item_size;
    size_t head;
    size_t tail;
    size_t count;
    uint8_t *storage;
};

struct ble_hs_cfg_struct ble_hs_cfg;

static int64_t s_fake_time_us;
static void (*s_time_read_hook)(void *ctx);
static void *s_time_read_hook_ctx;

int64_t esp_timer_get_time(void)
{
    if (s_time_read_hook != NULL) {
        void (*hook)(void *) = s_time_read_hook;
        void *hook_ctx = s_time_read_hook_ctx;
        s_time_read_hook = NULL;
        s_time_read_hook_ctx = NULL;
        hook(hook_ctx);
    }
    return s_fake_time_us;
}

void fake_ble_set_time_us(int64_t time_us)
{
    s_fake_time_us = time_us;
}

void fake_ble_hook_next_time_read(
    void (*hook)(void *ctx), void *ctx)
{
    s_time_read_hook = hook;
    s_time_read_hook_ctx = ctx;
}

SemaphoreHandle_t xSemaphoreCreateMutexStatic(
    StaticSemaphore_t *storage)
{
    if (storage == NULL) {
        return NULL;
    }
    storage->available = true;
    return storage;
}

BaseType_t xSemaphoreTake(
    SemaphoreHandle_t semaphore, TickType_t ticks_to_wait)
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
    if (semaphore == NULL || semaphore->available) {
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

int ble_store_read_our_sec(
    const struct ble_store_key_sec *key,
    struct ble_store_value_sec *value)
{
    (void)key;
    (void)value;
    return BLE_HS_ENOTCONN;
}

int ble_store_write_our_sec(
    const struct ble_store_value_sec *value)
{
    (void)value;
    return 0;
}

int ble_store_read_peer_sec(
    const struct ble_store_key_sec *key,
    struct ble_store_value_sec *value)
{
    (void)key;
    (void)value;
    return BLE_HS_ENOTCONN;
}

int ble_store_write_peer_sec(
    const struct ble_store_value_sec *value)
{
    (void)value;
    return 0;
}

int ble_store_iterate(
    int object_type, ble_store_iterator_fn *callback, void *cookie)
{
    (void)object_type;
    (void)callback;
    (void)cookie;
    return 0;
}

int ble_store_util_delete_peer(const ble_addr_t *peer)
{
    (void)peer;
    return 0;
}

static ble_gap_event_fn s_advertising_callback;
static void *s_advertising_arg;
static ble_gap_event_fn s_connection_callback;
static void *s_connection_arg;
static struct ble_gap_conn_desc s_connection;
static bool s_connection_valid;
static bool s_disconnect_before_next_terminate;
static bool s_disconnect_during_next_terminate;
static bool s_pending_disconnect_valid;
static ble_gap_event_fn s_pending_disconnect_callback;
static void *s_pending_disconnect_arg;
static struct ble_gap_conn_desc s_pending_disconnect_connection;
static size_t s_notification_count;
static uint16_t s_last_notification_handle;
static size_t s_last_notification_length;
static uint8_t s_last_notification[1024];
static void (*s_queue_send_failure_hook)(void *ctx);
static void *s_queue_send_failure_hook_ctx;
static size_t s_queue_send_failure_hook_calls;
static void (*s_queue_send_success_hook)(void *ctx);
static void *s_queue_send_success_hook_ctx;
static size_t s_queue_send_success_hook_calls;
static void (*s_queue_receive_success_hook)(void *ctx);
static void *s_queue_receive_success_hook_ctx;
static void (*s_conn_find_success_hook)(void *ctx);
static void *s_conn_find_success_hook_ctx;
static void (*s_adv_start_before_publish_hook)(void *ctx);
static void *s_adv_start_before_publish_hook_ctx;
static void (*s_adv_start_after_publish_hook)(void *ctx);
static void *s_adv_start_after_publish_hook_ctx;
static int s_adv_stop_failure;
static size_t s_adv_stop_failures_remaining;
static size_t s_adv_stop_calls;
static bool s_advertising_active;
static int s_terminate_failure;
static size_t s_terminate_failures_remaining;
static size_t s_terminate_calls;
static size_t s_phy_request_calls;
static void (*s_terminate_hook)(void *ctx);
static void *s_terminate_hook_ctx;
static fake_ble_registered_characteristic_t
    s_registered_characteristics[16];
static size_t s_registered_characteristic_count;

QueueHandle_t xQueueCreate(size_t length, size_t item_size)
{
    if (length == 0U || item_size == 0U) {
        return NULL;
    }
    struct fake_queue *queue = calloc(1U, sizeof(*queue));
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
    return queue;
}

void vQueueDelete(QueueHandle_t queue)
{
    if (queue != NULL) {
        free(queue->storage);
        free(queue);
    }
}

BaseType_t xQueueSend(
    QueueHandle_t queue, const void *item, TickType_t ticks_to_wait)
{
    (void)ticks_to_wait;
    if (queue == NULL || item == NULL || queue->count == queue->length) {
        return pdFALSE;
    }
    if (s_queue_send_failure_hook != NULL) {
        void (*hook)(void *) = s_queue_send_failure_hook;
        void *hook_ctx = s_queue_send_failure_hook_ctx;
        s_queue_send_failure_hook = NULL;
        s_queue_send_failure_hook_ctx = NULL;
        s_queue_send_failure_hook_calls++;
        hook(hook_ctx);
        return pdFALSE;
    }
    memcpy(
        queue->storage + queue->tail * queue->item_size,
        item, queue->item_size);
    queue->tail = (queue->tail + 1U) % queue->length;
    queue->count++;
    if (s_queue_send_success_hook != NULL) {
        void (*hook)(void *) = s_queue_send_success_hook;
        void *hook_ctx = s_queue_send_success_hook_ctx;
        s_queue_send_success_hook = NULL;
        s_queue_send_success_hook_ctx = NULL;
        s_queue_send_success_hook_calls++;
        hook(hook_ctx);
    }
    return pdTRUE;
}

BaseType_t xQueueReceive(
    QueueHandle_t queue, void *item, TickType_t ticks_to_wait)
{
    (void)ticks_to_wait;
    if (queue == NULL || item == NULL || queue->count == 0U) {
        return pdFALSE;
    }
    memcpy(
        item, queue->storage + queue->head * queue->item_size,
        queue->item_size);
    queue->head = (queue->head + 1U) % queue->length;
    queue->count--;
    if (s_queue_receive_success_hook != NULL) {
        void (*hook)(void *) = s_queue_receive_success_hook;
        void *hook_ctx = s_queue_receive_success_hook_ctx;
        s_queue_receive_success_hook = NULL;
        s_queue_receive_success_hook_ctx = NULL;
        hook(hook_ctx);
    }
    return pdTRUE;
}

BaseType_t xQueueReset(QueueHandle_t queue)
{
    if (queue == NULL) {
        return pdFALSE;
    }
    queue->head = 0U;
    queue->tail = 0U;
    queue->count = 0U;
    return pdTRUE;
}

void vTaskDelay(TickType_t ticks)
{
    (void)ticks;
}

void fake_ble_reset(void)
{
    s_fake_time_us = 0;
    s_time_read_hook = NULL;
    s_time_read_hook_ctx = NULL;
    memset(&ble_hs_cfg, 0, sizeof(ble_hs_cfg));
    s_advertising_callback = NULL;
    s_advertising_arg = NULL;
    s_connection_callback = NULL;
    s_connection_arg = NULL;
    memset(&s_connection, 0, sizeof(s_connection));
    s_connection_valid = false;
    s_disconnect_before_next_terminate = false;
    s_disconnect_during_next_terminate = false;
    s_pending_disconnect_valid = false;
    s_pending_disconnect_callback = NULL;
    s_pending_disconnect_arg = NULL;
    memset(&s_pending_disconnect_connection, 0,
           sizeof(s_pending_disconnect_connection));
    s_notification_count = 0U;
    s_last_notification_handle = 0U;
    s_last_notification_length = 0U;
    memset(s_last_notification, 0, sizeof(s_last_notification));
    s_queue_send_failure_hook = NULL;
    s_queue_send_failure_hook_ctx = NULL;
    s_queue_send_failure_hook_calls = 0U;
    s_queue_send_success_hook = NULL;
    s_queue_send_success_hook_ctx = NULL;
    s_queue_send_success_hook_calls = 0U;
    s_queue_receive_success_hook = NULL;
    s_queue_receive_success_hook_ctx = NULL;
    s_conn_find_success_hook = NULL;
    s_conn_find_success_hook_ctx = NULL;
    s_adv_start_before_publish_hook = NULL;
    s_adv_start_before_publish_hook_ctx = NULL;
    s_adv_start_after_publish_hook = NULL;
    s_adv_start_after_publish_hook_ctx = NULL;
    s_adv_stop_failure = 0;
    s_adv_stop_failures_remaining = 0U;
    s_adv_stop_calls = 0U;
    s_advertising_active = false;
    s_terminate_failure = 0;
    s_terminate_failures_remaining = 0U;
    s_terminate_calls = 0U;
    s_phy_request_calls = 0U;
    s_terminate_hook = NULL;
    s_terminate_hook_ctx = NULL;
    memset(
        s_registered_characteristics, 0,
        sizeof(s_registered_characteristics));
    s_registered_characteristic_count = 0U;
}

void fake_ble_fail_next_queue_send(
    void (*hook)(void *ctx), void *ctx)
{
    s_queue_send_failure_hook = hook;
    s_queue_send_failure_hook_ctx = ctx;
}

size_t fake_ble_queue_send_failure_hook_calls(void)
{
    return s_queue_send_failure_hook_calls;
}

void fake_ble_hook_next_queue_send_success(
    void (*hook)(void *ctx), void *ctx)
{
    s_queue_send_success_hook = hook;
    s_queue_send_success_hook_ctx = ctx;
}

void fake_ble_hook_next_queue_receive_success(
    void (*hook)(void *ctx), void *ctx)
{
    s_queue_receive_success_hook = hook;
    s_queue_receive_success_hook_ctx = ctx;
}

size_t fake_ble_queue_send_success_hook_calls(void)
{
    return s_queue_send_success_hook_calls;
}

void fake_ble_hook_next_conn_find_success(
    void (*hook)(void *ctx), void *ctx)
{
    s_conn_find_success_hook = hook;
    s_conn_find_success_hook_ctx = ctx;
}

void fake_ble_hook_next_adv_start_before_publish(
    void (*hook)(void *ctx), void *ctx)
{
    s_adv_start_before_publish_hook = hook;
    s_adv_start_before_publish_hook_ctx = ctx;
}

void fake_ble_hook_next_adv_start_after_publish(
    void (*hook)(void *ctx), void *ctx)
{
    s_adv_start_after_publish_hook = hook;
    s_adv_start_after_publish_hook_ctx = ctx;
}

void fake_ble_fail_next_adv_stops(int result, size_t count)
{
    s_adv_stop_failure = result;
    s_adv_stop_failures_remaining = count;
}

size_t fake_ble_adv_stop_calls(void)
{
    return s_adv_stop_calls;
}

bool fake_ble_advertising_active(void)
{
    return s_advertising_active;
}

void fake_ble_set_advertising_active(bool active)
{
    s_advertising_active = active;
}

const fake_ble_registered_characteristic_t *
fake_ble_registered_characteristic(uint8_t uuid_suffix)
{
    for (size_t index = 0U;
         index < s_registered_characteristic_count; ++index) {
        if (s_registered_characteristics[index].uuid_suffix ==
            uuid_suffix) {
            return &s_registered_characteristics[index];
        }
    }
    return NULL;
}

void fake_ble_set_connection(
    uint16_t handle, uint8_t address_type,
    const uint8_t address[6], bool secure)
{
    memset(&s_connection, 0, sizeof(s_connection));
    s_connection.conn_handle = handle;
    s_connection.peer_id_addr.type = address_type;
    memcpy(s_connection.peer_id_addr.val, address, 6U);
    s_connection.sec_state.encrypted = secure;
    s_connection.sec_state.authenticated = secure;
    s_connection.sec_state.bonded = secure;
    s_connection_valid = true;
}

void fake_ble_emit_connect(uint16_t handle)
{
    if (s_advertising_callback == NULL) {
        return;
    }
    struct ble_gap_event event = {
        .type = BLE_GAP_EVENT_CONNECT,
        .connect = {.status = 0, .conn_handle = handle},
    };
    s_advertising_active = false;
    (void)s_advertising_callback(&event, s_advertising_arg);
}

void fake_ble_emit_encryption_change(uint16_t handle, int status)
{
    if (s_connection_callback == NULL) {
        return;
    }
    struct ble_gap_event event = {
        .type = BLE_GAP_EVENT_ENC_CHANGE,
        .enc_change = {.status = status, .conn_handle = handle},
    };
    (void)s_connection_callback(&event, s_connection_arg);
}

void fake_ble_emit_disconnect(uint16_t handle)
{
    if (s_connection_callback == NULL) {
        return;
    }
    struct ble_gap_event event = {
        .type = BLE_GAP_EVENT_DISCONNECT,
        .disconnect = {.conn = s_connection},
    };
    event.disconnect.conn.conn_handle = handle;
    (void)s_connection_callback(&event, s_connection_arg);
    s_connection_callback = NULL;
    s_connection_arg = NULL;
    s_connection_valid = false;
}

void fake_ble_disconnect_before_next_terminate(void)
{
    s_disconnect_before_next_terminate = true;
}

void fake_ble_disconnect_during_next_terminate(void)
{
    s_disconnect_during_next_terminate = true;
}

bool fake_ble_pending_disconnect(void)
{
    return s_pending_disconnect_valid;
}

void fake_ble_emit_pending_disconnect(void)
{
    if (!s_pending_disconnect_valid ||
        s_pending_disconnect_callback == NULL) {
        return;
    }
    struct ble_gap_event event = {
        .type = BLE_GAP_EVENT_DISCONNECT,
        .disconnect = {.conn = s_pending_disconnect_connection},
    };
    ble_gap_event_fn callback = s_pending_disconnect_callback;
    void *arg = s_pending_disconnect_arg;
    s_pending_disconnect_valid = false;
    s_pending_disconnect_callback = NULL;
    s_pending_disconnect_arg = NULL;
    (void)callback(&event, arg);
}

void fake_ble_emit_subscribe(
    uint16_t handle, uint16_t value_handle, bool notify)
{
    if (s_connection_callback == NULL) {
        return;
    }
    struct ble_gap_event event = {
        .type = BLE_GAP_EVENT_SUBSCRIBE,
        .subscribe = {
            .conn_handle = handle,
            .attr_handle = value_handle,
            .cur_notify = notify,
        },
    };
    (void)s_connection_callback(&event, s_connection_arg);
}

size_t fake_ble_notification_count(void)
{
    return s_notification_count;
}

uint16_t fake_ble_last_notification_handle(void)
{
    return s_last_notification_handle;
}

size_t fake_ble_last_notification_length(void)
{
    return s_last_notification_length;
}

const uint8_t *fake_ble_last_notification_bytes(void)
{
    return s_last_notification;
}

int ble_uuid_cmp(const ble_uuid_t *left, const ble_uuid_t *right)
{
    return memcmp(left, right, sizeof(ble_uuid128_t));
}

int ble_gap_adv_set_fields(const struct ble_hs_adv_fields *fields)
{
    return fields == NULL ? -1 : 0;
}

int ble_gap_adv_start(
    uint8_t own_addr_type, const ble_addr_t *direct_addr,
    int32_t duration, const struct ble_gap_adv_params *params,
    ble_gap_event_fn callback, void *arg)
{
    (void)own_addr_type;
    (void)direct_addr;
    (void)duration;
    if (params == NULL || callback == NULL) {
        return -1;
    }
    if (s_adv_start_before_publish_hook != NULL) {
        void (*hook)(void *) = s_adv_start_before_publish_hook;
        void *hook_ctx = s_adv_start_before_publish_hook_ctx;
        s_adv_start_before_publish_hook = NULL;
        s_adv_start_before_publish_hook_ctx = NULL;
        hook(hook_ctx);
    }
    s_advertising_callback = callback;
    s_advertising_arg = arg;
    s_advertising_active = true;
    if (s_adv_start_after_publish_hook != NULL) {
        void (*hook)(void *) = s_adv_start_after_publish_hook;
        void *hook_ctx = s_adv_start_after_publish_hook_ctx;
        s_adv_start_after_publish_hook = NULL;
        s_adv_start_after_publish_hook_ctx = NULL;
        hook(hook_ctx);
    }
    return 0;
}

int ble_gap_adv_stop(void)
{
    s_adv_stop_calls++;
    if (s_adv_stop_failures_remaining != 0U) {
        s_adv_stop_failures_remaining--;
        return s_adv_stop_failure;
    }
    s_advertising_callback = NULL;
    s_advertising_arg = NULL;
    s_advertising_active = false;
    return 0;
}

int ble_gap_security_initiate(uint16_t connection_handle)
{
    return connection_handle == BLE_HS_CONN_HANDLE_NONE ? -1 : 0;
}

int ble_gap_set_event_cb(
    uint16_t connection_handle, ble_gap_event_fn callback, void *arg)
{
    if (connection_handle == BLE_HS_CONN_HANDLE_NONE || callback == NULL) {
        return -1;
    }
    s_connection_callback = callback;
    s_connection_arg = arg;
    return 0;
}

int ble_gap_set_prefered_le_phy(
    uint16_t connection_handle, uint8_t tx_phys_mask,
    uint8_t rx_phys_mask, uint16_t phy_options)
{
    (void)phy_options;
    ++s_phy_request_calls;
    return connection_handle == BLE_HS_CONN_HANDLE_NONE ||
                   tx_phys_mask != BLE_GAP_LE_PHY_2M_MASK ||
                   rx_phys_mask != BLE_GAP_LE_PHY_2M_MASK
               ? BLE_HS_EINVAL
               : 0;
}

int ble_gap_terminate(uint16_t connection_handle, uint8_t reason)
{
    (void)reason;
    s_terminate_calls++;
    if (s_terminate_hook != NULL) {
        void (*hook)(void *) = s_terminate_hook;
        void *hook_ctx = s_terminate_hook_ctx;
        s_terminate_hook = NULL;
        s_terminate_hook_ctx = NULL;
        hook(hook_ctx);
    }
    if (s_terminate_failures_remaining != 0U) {
        s_terminate_failures_remaining--;
        return s_terminate_failure;
    }
    if (s_disconnect_during_next_terminate && s_connection_valid &&
        connection_handle == s_connection.conn_handle) {
        s_disconnect_during_next_terminate = false;
        const struct ble_gap_conn_desc disconnected = s_connection;
        ble_gap_event_fn callback = s_connection_callback;
        void *arg = s_connection_arg;
        s_connection_callback = NULL;
        s_connection_arg = NULL;
        s_connection_valid = false;
        if (callback != NULL) {
            struct ble_gap_event event = {
                .type = BLE_GAP_EVENT_DISCONNECT,
                .disconnect = {.conn = disconnected},
            };
            (void)callback(&event, arg);
        }
        return BLE_HS_ENOTCONN;
    }
    if (s_disconnect_before_next_terminate && s_connection_valid &&
        connection_handle == s_connection.conn_handle) {
        s_disconnect_before_next_terminate = false;
        s_pending_disconnect_valid = true;
        s_pending_disconnect_callback = s_connection_callback;
        s_pending_disconnect_arg = s_connection_arg;
        s_pending_disconnect_connection = s_connection;
        s_connection_callback = NULL;
        s_connection_arg = NULL;
        s_connection_valid = false;
        return BLE_HS_ENOTCONN;
    }
    return connection_handle == BLE_HS_CONN_HANDLE_NONE
               ? BLE_HS_ENOTCONN : 0;
}

void fake_ble_fail_next_terminates(int result, size_t count)
{
    s_terminate_failure = result;
    s_terminate_failures_remaining = count;
}

void fake_ble_hook_next_terminate(
    void (*hook)(void *ctx), void *ctx)
{
    s_terminate_hook = hook;
    s_terminate_hook_ctx = ctx;
}

size_t fake_ble_terminate_calls(void)
{
    return s_terminate_calls;
}

size_t fake_ble_phy_request_calls(void)
{
    return s_phy_request_calls;
}

int ble_gap_conn_find(
    uint16_t connection_handle, struct ble_gap_conn_desc *descriptor)
{
    if (!s_connection_valid || descriptor == NULL ||
        connection_handle != s_connection.conn_handle) {
        return BLE_HS_ENOTCONN;
    }
    *descriptor = s_connection;
    if (s_conn_find_success_hook != NULL) {
        void (*hook)(void *) = s_conn_find_success_hook;
        void *hook_ctx = s_conn_find_success_hook_ctx;
        s_conn_find_success_hook = NULL;
        s_conn_find_success_hook_ctx = NULL;
        hook(hook_ctx);
    }
    return 0;
}

int ble_sm_inject_io(
    uint16_t connection_handle, const struct ble_sm_io *input)
{
    return connection_handle == BLE_HS_CONN_HANDLE_NONE || input == NULL
               ? -1 : 0;
}

int ble_att_set_preferred_mtu(uint16_t mtu)
{
    return mtu == 0U ? -1 : 0;
}

int ble_gatts_count_cfg(const struct ble_gatt_svc_def *services)
{
    return services == NULL ? -1 : 0;
}

int ble_gatts_add_svcs(const struct ble_gatt_svc_def *services)
{
    if (services == NULL) {
        return -1;
    }

    memset(
        s_registered_characteristics, 0,
        sizeof(s_registered_characteristics));
    s_registered_characteristic_count = 0U;
    uint16_t next_handle = 1U;

    for (const struct ble_gatt_svc_def *service = services;
         service->type != 0U; ++service) {
        next_handle++;
        if (service->characteristics == NULL) {
            continue;
        }
        for (const struct ble_gatt_chr_def *characteristic =
                 service->characteristics;
             characteristic->uuid != NULL; ++characteristic) {
            if (s_registered_characteristic_count >=
                sizeof(s_registered_characteristics) /
                    sizeof(s_registered_characteristics[0])) {
                return -1;
            }

            fake_ble_registered_characteristic_t *registered =
                &s_registered_characteristics[
                    s_registered_characteristic_count++];
            registered->uuid = characteristic->uuid;
            registered->access_cb = characteristic->access_cb;
            registered->arg = characteristic->arg;
            registered->flags = characteristic->flags;
            registered->declaration_handle = next_handle++;
            registered->value_handle = next_handle++;
            if ((characteristic->flags &
                 (BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_INDICATE)) !=
                0U) {
                registered->cccd_handle = next_handle++;
            }
            if (characteristic->uuid->type == 128U) {
                registered->uuid_suffix =
                    ((const ble_uuid128_t *)characteristic->uuid)
                        ->value[12];
            }
            if (characteristic->val_handle != NULL) {
                *characteristic->val_handle = registered->value_handle;
            }
            if (ble_hs_cfg.gatts_register_cb != NULL) {
                struct ble_gatt_register_ctxt context = {
                    .op = BLE_GATT_REGISTER_OP_CHR,
                    .chr = {
                        .chr_def = characteristic,
                        .def_handle = registered->declaration_handle,
                        .val_handle = registered->value_handle,
                    },
                };
                ble_hs_cfg.gatts_register_cb(
                    &context, ble_hs_cfg.gatts_register_arg);
            }
        }
    }
    return 0;
}

int ble_gatts_notify_custom(
    uint16_t connection_handle, uint16_t value_handle,
    struct os_mbuf *packet)
{
    if (connection_handle == BLE_HS_CONN_HANDLE_NONE ||
        value_handle == 0U || packet == NULL) {
        free(packet);
        return -1;
    }
    s_notification_count++;
    s_last_notification_handle = value_handle;
    s_last_notification_length = packet->length;
    memcpy(s_last_notification, packet->bytes, packet->length);
    free(packet);
    return 0;
}

int ble_svc_gap_device_name_set(const char *name)
{
    return name == NULL ? -1 : 0;
}

int ble_hs_id_infer_auto(int privacy, uint8_t *own_addr_type)
{
    (void)privacy;
    if (own_addr_type == NULL) {
        return -1;
    }
    *own_addr_type = 0U;
    return 0;
}

struct os_mbuf *ble_hs_mbuf_from_flat(
    const void *bytes, uint16_t length)
{
    if ((bytes == NULL && length != 0U) || length > 1024U) {
        return NULL;
    }
    struct os_mbuf *packet = calloc(1U, sizeof(*packet));
    if (packet != NULL && length != 0U) {
        memcpy(packet->bytes, bytes, length);
        packet->length = length;
    }
    return packet;
}

int ble_hs_mbuf_to_flat(
    const struct os_mbuf *packet, void *bytes,
    uint16_t maximum, uint16_t *length)
{
    if (packet == NULL || bytes == NULL || length == NULL ||
        packet->length > maximum) {
        return -1;
    }
    memcpy(bytes, packet->bytes, packet->length);
    *length = packet->length;
    return 0;
}

int os_mbuf_append(
    struct os_mbuf *packet, const void *bytes, uint16_t length)
{
    if (packet == NULL || bytes == NULL ||
        length > sizeof(packet->bytes) - packet->length) {
        return -1;
    }
    memcpy(packet->bytes + packet->length, bytes, length);
    packet->length += length;
    return 0;
}

int nimble_port_init(void) { return ESP_OK; }
int nimble_port_deinit(void) { return ESP_OK; }
int nimble_port_stop(void) { return ESP_OK; }
void nimble_port_run(void) {}
void nimble_port_freertos_init(void (*task)(void *))
{
    (void)task;
    if (ble_hs_cfg.sync_cb != NULL) {
        ble_hs_cfg.sync_cb();
    }
}
void nimble_port_freertos_deinit(void) {}
int ble_store_clear(void) { return 0; }
void ble_store_config_init(void) {}
int ble_store_util_status_rr(int object_type, void *object)
{
    (void)object_type;
    (void)object;
    return 0;
}
