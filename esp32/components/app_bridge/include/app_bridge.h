/*
 * app_bridge — decoupling layer between business tasks and the UI.
 *
 * Three channels, deliberately separate (see README):
 *
 *  1. UI data queue  — high-frequency business->UI data. Producers call
 *     app_ui_post(); the UI drains it from an lv_timer running INSIDE the LVGL
 *     task, so no LVGL lock is needed there.
 *
 *  2. esp_event bus  — system-wide broadcasts (language change, low battery,
 *     BLE, ...). Handlers run in the esp_event loop task, NOT the LVGL task, so
 *     any handler that touches LVGL must take the display lock itself.
 *
 *  3. Latest-value snapshots — continuously changing measurements such as
 *     motion and battery level. Producers overwrite; consumers read on demand.
 *
 * This component is a leaf: it depends only on esp_event / freertos and never
 * touches LVGL or the BSP, so nothing above it creates a dependency cycle.
 */
#pragma once

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_event.h"
#include "eebadge/events/app_event_ids.h"
#include "eebadge/events/ui_command.h"
#include "eebadge/events/ui_state.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- Channel 1: UI data queue ---------------- */

/**
 * Post a typed UI state value (business side).
 * Non-blocking; preserves queued FIFO values and rejects the newest if full.
 */
esp_err_t app_ui_post(const app_ui_msg_t *msg);

/**
 * Receive one UI data message (UI side, called from an lv_timer).
 * @param ticks_to_wait  usually 0 for non-blocking drain.
 * @return ESP_OK if a message was dequeued, ESP_ERR_TIMEOUT if none.
 */
esp_err_t app_ui_receive(app_ui_msg_t *msg, uint32_t ticks_to_wait);

/* Durable, non-overwrite Wallpaper navigation protocol lane. */
#define APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY 8U
esp_err_t app_wallpaper_navigation_enqueue(
    const app_ui_command_t *command);
esp_err_t app_wallpaper_navigation_take(
    app_ui_command_t *command, uint32_t ticks_to_wait);

/* ---------------- Channel 2: esp_event broadcast bus ---------------- */

ESP_EVENT_DECLARE_BASE(APP_EVENTS);

/** Post a broadcast event. Handlers run in the default event loop task. */
esp_err_t app_event_post(app_event_id_t id, const void *data, size_t data_size);

/** Register a handler for a broadcast event id (or ESP_EVENT_ANY_ID). */
esp_err_t app_event_handler_register(app_event_id_t id,
                                     esp_event_handler_t handler, void *arg);

/** Validate and post a typed UI-to-business command by value. */
esp_err_t app_ui_command_post(const app_ui_command_t *command);

typedef struct {
    uint32_t ui_posted;
    uint32_t ui_received;
    uint32_t ui_dropped_full;
    uint32_t ui_invalid;
    uint32_t command_invalid;
} app_bridge_diagnostics_t;

/** Copy the current non-blocking queue/validation diagnostic counters. */
esp_err_t app_bridge_diagnostics_get(app_bridge_diagnostics_t *diagnostics);

/* ---------------- Channel 3: latest-value snapshots ---------------- */

typedef struct {
    float accel_x, accel_y, accel_z;
    float gyro_x, gyro_y, gyro_z;
    uint32_t timestamp_ms;
} app_motion_t;

typedef struct {
    int percent;
    uint32_t timestamp_ms;
} app_battery_t;

typedef struct {
    bool usb_present;
    bool charging;
} app_charging_t;

esp_err_t app_snapshot_motion_publish(const app_motion_t *sample);
esp_err_t app_snapshot_motion_get(app_motion_t *out);
esp_err_t app_snapshot_battery_publish(const app_battery_t *sample);
esp_err_t app_snapshot_battery_get(app_battery_t *out);

/* ---------------- Lifecycle ---------------- */

/** Create the UI queues and the default esp_event loop. Idempotent. */
esp_err_t app_bridge_init(void);

/**
 * Delete component-owned resources. Idempotent.
 * A default event loop that existed before init remains owned by its creator.
 */
esp_err_t app_bridge_deinit(void);

#ifdef __cplusplus
}
#endif
