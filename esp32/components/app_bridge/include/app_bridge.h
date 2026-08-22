/*
 * app_bridge — decoupling layer between business tasks and the UI.
 *
 * Named for what it is rather than for one of its channels: this was called
 * app_events back when the esp_event bus was all it had, but two of the three
 * channels below are not events at all. Anything both `app` and `ui` need to
 * agree on belongs here; nothing else does.
 *
 * Three channels, deliberately separate (see README):
 *
 *  1. UI data queue  — business->UI data where every value matters. Producers
 *     call app_ui_post(); the UI drains it from an lv_timer running INSIDE the
 *     LVGL task, so no LVGL lock is needed there.
 *
 *  2. esp_event bus  — system-wide broadcasts (language change, button press,
 *     shake, ...). Handlers run in the esp_event loop task, NOT the LVGL task,
 *     so any handler that touches LVGL must take the display lock itself.
 *
 *  3. Latest-value snapshot — continuously-changing sensor data where only the
 *     newest sample matters. A queue is the wrong primitive for this: a 50 Hz
 *     producer overruns a 16-deep queue drained at 20 Hz, and the reader would
 *     be working through a backlog instead of reacting to now. Producer
 *     overwrites, reader reads whenever it happens to need a value.
 *
 * This component is a leaf: it depends only on esp_event / freertos and never
 * touches LVGL or the BSP, so nothing above it creates a dependency cycle.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_event.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- Channel 1: UI data queue ---------------- */

/** Data pushed from business tasks to the UI. Extend as the app grows. */
typedef struct {
    int32_t battery_percent;   /*!< 电池电量 0..100，显示在下拉栏里 */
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
    APP_EVT_LOW_BATTERY,        /*!< battery fell past the warning level */
    /*!< charger plugged in or unplugged. A broadcast rather than a queue field
         because it is a discrete state change, not a stream of values: the UI
         wants to swap an icon once, not to be told the same thing every poll.
         Payload is an app_charging_t. */
    APP_EVT_CHARGING_CHANGED,
    APP_EVT_SETTINGS_CHANGED,   /*!< a setting changed from a non-UI source */
    APP_EVT_BUTTON_SHORT,       /*!< user key: single press, confirmed no double */
    APP_EVT_BUTTON_DOUBLE,      /*!< user key: two presses inside the window   */
    APP_EVT_BUTTON_LONG,        /*!< user key: held past the long threshold */
    /*!< power key tapped. Its own id rather than a payload on the two above,
         because it means something different: the key that owns power-off was
         touched. There is deliberately no long variant -- a hold is the PMIC
         cutting power in hardware, which the firmware never gets to see. */
    APP_EVT_BUTTON_POWER,
    APP_EVT_SHAKE,              /*!< IMU detected a deliberate shake        */
} app_event_id_t;

/**
 * Payload for APP_EVT_CHARGING_CHANGED.
 *
 * Carries the state rather than making the handler go and ask, so a UI that only
 * wants to swap an icon needs no access to the power service at all.
 */
typedef struct {
    bool usb_present;   /*!< charger is plugged in                        */
    bool charging;      /*!< actively charging -- false once full, so this
                             is not the same question as usb_present      */
} app_charging_t;

/** Post a broadcast event. Handlers run in the default event loop task. */
esp_err_t app_event_post(app_event_id_t id, const void *data, size_t data_size);

/** Register a handler for a broadcast event id (or ESP_EVENT_ANY_ID). */
esp_err_t app_event_handler_register(app_event_id_t id,
                                     esp_event_handler_t handler, void *arg);

/* ---------------- Channel 3: latest-value snapshot ---------------- */

/**
 * Most recent motion sample, in the display's frame of reference.
 *
 * Deliberately not the same struct as the BSP's bsp_imu_data_t: this component
 * must not depend on the BSP, and a consumer wants "which way is down" rather
 * than raw axes. The gyro is carried through because a game may want rotation
 * rate, but the die temperature is dropped -- nothing above the BSP wants it.
 */
typedef struct {
    float    accel_x, accel_y, accel_z;  /*!< Acceleration in g.             */
    float    gyro_x,  gyro_y,  gyro_z;   /*!< Angular rate in degrees/s.     */
    uint32_t timestamp_ms;               /*!< When sampled, ms since boot.   */
} app_motion_t;

/**
 * Publish the newest motion sample, overwriting whatever was there (producer).
 *
 * Never blocks and never fails for lack of space -- that is the point of this
 * channel. Call it at whatever rate the sensor is polled at.
 */
esp_err_t app_motion_publish(const app_motion_t *sample);

/**
 * Read the newest motion sample (consumer, e.g. a game's LVGL timer).
 *
 * @return ESP_OK, or ESP_ERR_NOT_FOUND if nothing has been published yet --
 *         which is the normal state until the IMU task's first sample lands, so
 *         a caller should treat it as "no data yet", not as a fault.
 */
esp_err_t app_motion_get(app_motion_t *out);

/* ---------------- Lifecycle ---------------- */

/** Create the UI queue, the snapshot lock and the default esp_event loop.
 *  Idempotent. */
esp_err_t app_bridge_init(void);

#ifdef __cplusplus
}
#endif
