#include <stdbool.h>
#include <stdatomic.h>

#include "app_bridge.h"
#include "eebadge/events/wallpaper_navigation.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"

ESP_EVENT_DEFINE_BASE(APP_EVENTS);

static const char *TAG = "app_bridge";

static QueueHandle_t s_ui_queue = NULL;
static QueueHandle_t s_wallpaper_navigation_queue = NULL;
static bool s_initialized = false;
static bool s_owns_default_loop = false;
static StaticSemaphore_t s_snapshot_lock_storage;
static SemaphoreHandle_t s_snapshot_lock = NULL;
static app_motion_t s_motion;
static app_battery_t s_battery;
static bool s_motion_valid;
static bool s_battery_valid;
static atomic_uint_least32_t s_ui_posted;
static atomic_uint_least32_t s_ui_received;
static atomic_uint_least32_t s_ui_dropped_full;
static atomic_uint_least32_t s_ui_invalid;
static atomic_uint_least32_t s_command_invalid;

_Static_assert(sizeof(app_ui_msg_t) <= UINT16_MAX,
               "UI state size field cannot represent app_ui_msg_t");
_Static_assert(sizeof(app_ui_command_t) <= UINT16_MAX,
               "UI command size field cannot represent app_ui_command_t");

static bool app_id_is_valid(app_id_t app_id)
{
    return app_id >= APP_ID_SYSTEM && app_id < APP_ID_COUNT;
}

static bool ui_state_is_valid(const app_ui_msg_t *message)
{
    return message != NULL &&
           message->version == APP_UI_MSG_VERSION &&
           message->size == sizeof(*message) &&
           app_id_is_valid(message->app_id) &&
           message->type > APP_UI_STATE_NONE &&
           message->type < APP_UI_STATE_COUNT;
}

static bool ui_command_is_valid(const app_ui_command_t *command)
{
    if (command == NULL) {
        return false;
    }
    const int type = (int)command->type;
    return command->version == APP_UI_COMMAND_VERSION &&
           command->size == sizeof(*command) &&
           app_id_is_valid(command->app_id) &&
           type > APP_UI_CMD_NONE && type < APP_UI_CMD_COUNT &&
           type != 4 && type != 5 && type != 6;
}

static bool bytes_are_zero(const uint8_t *bytes, size_t byte_count)
{
    for (size_t index = 0U; index < byte_count; ++index) {
        if (bytes[index] != 0U) {
            return false;
        }
    }
    return true;
}

static bool wallpaper_navigation_command_is_valid(
    const app_ui_command_t *command)
{
    if (!ui_command_is_valid(command) ||
        command->app_id != APP_ID_WALLPAPER) {
        return false;
    }
    switch (command->type) {
    case APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN:
    case APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END:
        return command->payload.wallpaper_navigation_session.session_epoch !=
            0U;
    case APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT:
        return command->sequence != 0U &&
            app_wallpaper_navigation_command_payload_valid(
                &command->payload.wallpaper_navigation);
    case APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS: {
        const app_ui_wallpaper_navigation_status_command_t *status =
            &command->payload.wallpaper_navigation_status;
        return status->session_epoch != 0U &&
            status->request_sequence != 0U && status->query_nonce != 0U &&
            bytes_are_zero(status->reserved, sizeof(status->reserved));
    }
    default:
        return false;
    }
}

static void diagnostics_reset(void)
{
    atomic_store_explicit(&s_ui_posted, 0, memory_order_relaxed);
    atomic_store_explicit(&s_ui_received, 0, memory_order_relaxed);
    atomic_store_explicit(&s_ui_dropped_full, 0, memory_order_relaxed);
    atomic_store_explicit(&s_ui_invalid, 0, memory_order_relaxed);
    atomic_store_explicit(&s_command_invalid, 0, memory_order_relaxed);
}

static bool snapshot_lock(void)
{
    return s_snapshot_lock != NULL &&
        xSemaphoreTake(s_snapshot_lock, pdMS_TO_TICKS(2U)) == pdTRUE;
}

esp_err_t app_bridge_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    diagnostics_reset();
    s_owns_default_loop = false;
    s_ui_queue =
        xQueueCreate(APP_UI_QUEUE_CAPACITY, sizeof(app_ui_msg_t));
    if (!s_ui_queue) {
        ESP_LOGE(TAG, "failed to create UI queue");
        return ESP_ERR_NO_MEM;
    }

    s_wallpaper_navigation_queue = xQueueCreate(
        APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY,
        sizeof(app_ui_command_t));
    if (!s_wallpaper_navigation_queue) {
        ESP_LOGE(TAG, "failed to create Wallpaper navigation queue");
        vQueueDelete(s_ui_queue);
        s_ui_queue = NULL;
        return ESP_ERR_NO_MEM;
    }

    s_snapshot_lock = xSemaphoreCreateMutexStatic(&s_snapshot_lock_storage);
    if (s_snapshot_lock == NULL) {
        ESP_LOGE(TAG, "failed to create snapshot lock");
        vQueueDelete(s_wallpaper_navigation_queue);
        s_wallpaper_navigation_queue = NULL;
        vQueueDelete(s_ui_queue);
        s_ui_queue = NULL;
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event loop create failed: %s", esp_err_to_name(err));
        vQueueDelete(s_wallpaper_navigation_queue);
        s_wallpaper_navigation_queue = NULL;
        vQueueDelete(s_ui_queue);
        s_ui_queue = NULL;
        s_snapshot_lock = NULL;
        return err;
    }

    s_owns_default_loop = err == ESP_OK;
    s_initialized = true;
    return ESP_OK;
}

esp_err_t app_bridge_deinit(void)
{
    if (!s_initialized) {
        return ESP_OK;
    }

    vQueueDelete(s_ui_queue);
    s_ui_queue = NULL;
    vQueueDelete(s_wallpaper_navigation_queue);
    s_wallpaper_navigation_queue = NULL;
    s_snapshot_lock = NULL;
    s_motion_valid = false;
    s_battery_valid = false;
    s_initialized = false;

    esp_err_t result = ESP_OK;
    if (s_owns_default_loop) {
        result = esp_event_loop_delete_default();
    }
    s_owns_default_loop = false;
    return result;
}

esp_err_t app_ui_post(const app_ui_msg_t *msg)
{
    if (!ui_state_is_valid(msg)) {
        atomic_fetch_add_explicit(
            &s_ui_invalid, 1, memory_order_relaxed);
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized || !s_ui_queue) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xQueueSend(s_ui_queue, msg, 0) != pdTRUE) {
        atomic_fetch_add_explicit(
            &s_ui_dropped_full, 1, memory_order_relaxed);
        return ESP_ERR_NO_MEM;
    }
    atomic_fetch_add_explicit(&s_ui_posted, 1, memory_order_relaxed);
    return ESP_OK;
}

esp_err_t app_ui_receive(app_ui_msg_t *msg, uint32_t ticks_to_wait)
{
    if (!msg) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized || !s_ui_queue) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xQueueReceive(s_ui_queue, msg, ticks_to_wait) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    atomic_fetch_add_explicit(&s_ui_received, 1, memory_order_relaxed);
    return ESP_OK;
}

esp_err_t app_wallpaper_navigation_enqueue(
    const app_ui_command_t *command)
{
    if (!wallpaper_navigation_command_is_valid(command)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized || !s_wallpaper_navigation_queue) {
        return ESP_ERR_INVALID_STATE;
    }
    return xQueueSend(s_wallpaper_navigation_queue, command, 0) == pdTRUE
        ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t app_wallpaper_navigation_take(
    app_ui_command_t *command, uint32_t ticks_to_wait)
{
    if (command == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized || !s_wallpaper_navigation_queue) {
        return ESP_ERR_INVALID_STATE;
    }
    return xQueueReceive(
        s_wallpaper_navigation_queue, command, ticks_to_wait) == pdTRUE
        ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_event_post(app_event_id_t id, const void *data, size_t data_size)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    return esp_event_post(APP_EVENTS, id, (void *)data, data_size, 0);
}

esp_err_t app_event_handler_register(app_event_id_t id,
                                     esp_event_handler_t handler, void *arg)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    return esp_event_handler_register(APP_EVENTS, id, handler, arg);
}

esp_err_t app_ui_command_post(const app_ui_command_t *command)
{
    if (!ui_command_is_valid(command)) {
        atomic_fetch_add_explicit(
            &s_command_invalid, 1, memory_order_relaxed);
        return ESP_ERR_INVALID_ARG;
    }
    return app_event_post(
        APP_EVT_UI_COMMAND, command, sizeof(*command));
}

esp_err_t app_bridge_diagnostics_get(app_bridge_diagnostics_t *diagnostics)
{
    if (diagnostics == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    diagnostics->ui_posted =
        atomic_load_explicit(&s_ui_posted, memory_order_relaxed);
    diagnostics->ui_received =
        atomic_load_explicit(&s_ui_received, memory_order_relaxed);
    diagnostics->ui_dropped_full =
        atomic_load_explicit(&s_ui_dropped_full, memory_order_relaxed);
    diagnostics->ui_invalid =
        atomic_load_explicit(&s_ui_invalid, memory_order_relaxed);
    diagnostics->command_invalid =
        atomic_load_explicit(&s_command_invalid, memory_order_relaxed);
    return ESP_OK;
}

esp_err_t app_snapshot_motion_publish(const app_motion_t *sample)
{
    if (sample == NULL || s_snapshot_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snapshot_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    s_motion = *sample;
    s_motion_valid = true;
    xSemaphoreGive(s_snapshot_lock);
    return ESP_OK;
}

esp_err_t app_snapshot_motion_get(app_motion_t *out)
{
    if (out == NULL || s_snapshot_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snapshot_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    const bool valid = s_motion_valid;
    if (valid) {
        *out = s_motion;
    }
    xSemaphoreGive(s_snapshot_lock);
    return valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t app_snapshot_battery_publish(const app_battery_t *sample)
{
    if (sample == NULL || s_snapshot_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snapshot_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    s_battery = *sample;
    s_battery_valid = true;
    xSemaphoreGive(s_snapshot_lock);
    return ESP_OK;
}

esp_err_t app_snapshot_battery_get(app_battery_t *out)
{
    if (out == NULL || s_snapshot_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snapshot_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    const bool valid = s_battery_valid;
    if (valid) {
        *out = s_battery;
    }
    xSemaphoreGive(s_snapshot_lock);
    return valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}
