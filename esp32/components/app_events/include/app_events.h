/*
 * app_events — decoupling layer between business tasks and the UI.
 *
 * Two channels, deliberately separate (see README):
 *
 *  1. UI data queue  — high-frequency business->UI data. Producers call
 *     app_ui_post(); the UI drains it from an lv_timer running INSIDE the LVGL
 *     task, so no LVGL lock is needed there.
 *
 *  2. esp_event bus  — system-wide broadcasts (language change, low battery,
 *     BLE, ...). Handlers run in the esp_event loop task, NOT the LVGL task, so
 *     any handler that touches LVGL must take the display lock itself.
 *
 * This component is a leaf: it depends only on esp_event / freertos and never
 * touches LVGL or the BSP, so nothing above it creates a dependency cycle.
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "esp_event.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- Channel 1: UI data queue ---------------- */

/** Data pushed from business tasks to the UI. Extend as the app grows. */
typedef struct {
    int32_t counter;   /*!< demo value shown on the main page */
} app_ui_msg_t;

/** Post a UI data message (business side). Non-blocking; drops if full. */
esp_err_t app_ui_post(const app_ui_msg_t *msg);

/**
 * Receive one UI data message (UI side, called from an lv_timer).
 * @param ticks_to_wait  usually 0 for non-blocking drain.
 * @return ESP_OK if a message was dequeued, ESP_ERR_TIMEOUT if none.
 */
esp_err_t app_ui_receive(app_ui_msg_t *msg, uint32_t ticks_to_wait);

/* ---------------- Channel 2: esp_event broadcast bus ---------------- */

ESP_EVENT_DECLARE_BASE(APP_EVENTS);

/** System-wide event ids posted on the APP_EVENTS base. */
typedef enum {
    APP_EVT_LANG_CHANGED = 1,   /*!< UI language switched */
    APP_EVT_LOW_BATTERY,        /*!< (placeholder) battery low */
    APP_EVT_SETTINGS_CHANGED,   /*!< a setting changed from a non-UI source */
} app_event_id_t;

/** Post a broadcast event. Handlers run in the default event loop task. */
esp_err_t app_event_post(app_event_id_t id, const void *data, size_t data_size);

/** Register a handler for a broadcast event id (or ESP_EVENT_ANY_ID). */
esp_err_t app_event_handler_register(app_event_id_t id,
                                     esp_event_handler_t handler, void *arg);

/* ---------------- Lifecycle ---------------- */

/** Create the UI queue and the default esp_event loop. Idempotent. */
esp_err_t app_events_init(void);

#ifdef __cplusplus
}
#endif
