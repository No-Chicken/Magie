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
 *  1. UI data queue  — business->UI data where EVERY value must arrive, in order.
 *     Producers call app_ui_post(); the UI drains it from an lv_timer running
 *     INSIDE the LVGL task, so no LVGL lock is needed there. Currently has no
 *     producer -- see the note at the channel itself for what belongs here.
 *
 *  2. esp_event bus  — system-wide broadcasts (language change, button press,
 *     shake, ...). Handlers run in the esp_event loop task, NOT the LVGL task,
 *     so any handler that touches LVGL must take the display lock itself.
 *
 *  3. Latest-value snapshot — continuously-changing data where only the newest
 *     value matters. A queue is the wrong primitive for this: a 50 Hz producer
 *     overruns a 16-deep queue drained at 20 Hz, and the reader would be working
 *     through a backlog instead of reacting to now. Producer overwrites, reader
 *     reads whenever it happens to need a value. Every function on this channel
 *     says "snapshot" in its name, so a call site cannot be mistaken for a
 *     downward call into svc (which is a different thing entirely: svc is the UI
 *     asking a service to act, this is the UI reading data the app already has).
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

/* ---------------- Channel 1: UI data queue ----------------
 *
 * For business->UI data where the consumer must see EVERY value, in order.
 * That is a narrow class, and it is worth being strict about, because the queue's
 * cost is exactly what its guarantee buys: it holds values the consumer has not
 * caught up on yet, so a consumer that falls behind reads increasingly stale
 * data instead of current data.
 */

/**
 * Data pushed from business tasks to the UI.
 *
 * NO PRODUCER RIGHT NOW. Battery used to be the only member and moved to the
 * snapshot channel, which left this channel with nothing to carry -- it is kept
 * because the class of data it serves is real (see above) and the first case
 * that needs it should not have to rebuild the plumbing.
 *
 * The reserved member exists only because C forbids an empty struct. The first
 * real producer should delete it, and at the same time turn this into a tagged
 * union -- { msg_type; union { ... }; } -- so that a consumer can tell which
 * field is valid this time. With one member that tag would be pure overhead;
 * with two it is the difference between a correct consumer and a guessing one.
 */
typedef struct {
    int32_t reserved;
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

/* ---------------- Channel 3: latest-value snapshot ----------------
 *
 * Naming: everything here is app_snapshot_*, so a call site reads as "take the
 * latest value the app has" and cannot be confused with a svc_* call, which is
 * the UI asking a service to do something (and may reach the hardware).
 *
 * Reads are cheap -- a mutex held only for a struct copy, no bus traffic -- so a
 * per-frame LVGL timer may call them freely. That is the whole point: the
 * producing task already paid the I2C cost once, and every consumer shares it.
 *
 * Every function here takes a lock with a short timeout and returns
 * ESP_ERR_TIMEOUT rather than waiting, so a reader in the LVGL task can never
 * stall the display. Reaching that timeout means something that blocks got
 * inside the critical section (see app_bridge.c); it is not an expected outcome,
 * and a caller should treat it exactly like "no new value this time".
 */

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
 * Never fails for lack of space -- that is the point of this channel. Call it at
 * whatever rate the sensor is polled at. Takes the snapshot lock for the length
 * of a struct copy; ESP_ERR_TIMEOUT means a reader held it far too long, and
 * dropping the sample is the right response (the next one is one poll away).
 */
esp_err_t app_snapshot_motion_publish(const app_motion_t *sample);

/**
 * Read the newest motion sample (consumer, e.g. a game's LVGL timer).
 *
 * @return ESP_OK, or ESP_ERR_NOT_FOUND if nothing has been published yet --
 *         which is the normal state until the IMU task's first sample lands, so
 *         a caller should treat it as "no data yet", not as a fault.
 *         ESP_ERR_TIMEOUT leaves @p out untouched; keep drawing the last value.
 */
esp_err_t app_snapshot_motion_get(app_motion_t *out);

/**
 * Latest battery reading.
 *
 * On this channel rather than the UI queue because only the newest value has any
 * meaning: a status bar draws "now", and the percentage from three polls ago is
 * not something any consumer wants to catch up on.
 *
 * Only the percentage is here. The rest of the PMIC's state divides cleanly
 * elsewhere: charger plug/unplug is a discrete change (APP_EVT_CHARGING_CHANGED),
 * and the details a battery page wants -- millivolts, charge stage -- are read
 * on demand through svc_power_battery_get(), since nothing needs them
 * continuously.
 */
typedef struct {
    int      percent;       /*!< 0..100, or -1 when no battery is fitted --
                                 running on USB alone is a legitimate state. */
    uint32_t timestamp_ms;  /*!< When read, ms since boot. Lets a consumer
                                 tell a fresh reading from a stale one if the
                                 producing task ever dies.                   */
} app_battery_t;

/** Publish the newest battery reading, overwriting the previous one (producer). */
esp_err_t app_snapshot_battery_publish(const app_battery_t *sample);

/**
 * Read the newest battery reading (consumer).
 *
 * @return ESP_OK, or ESP_ERR_NOT_FOUND before the PMIC task's first reading --
 *         normal during the first seconds after boot, not a fault. A UI should
 *         draw nothing rather than 0% in that window.
 *         ESP_ERR_TIMEOUT leaves @p out untouched; keep drawing the last value.
 */
esp_err_t app_snapshot_battery_get(app_battery_t *out);

/* ---------------- Lifecycle ---------------- */

/** Create the UI queue, the snapshot lock and the default esp_event loop.
 *  Idempotent. */
esp_err_t app_bridge_init(void);

#ifdef __cplusplus
}
#endif
