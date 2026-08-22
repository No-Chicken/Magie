/*
 * BSP for EEBadge (Waveshare ESP32-S3-Touch-AMOLED-1.75 hardware)
 *
 * Self-written board support package. Owns every on-board peripheral -- display
 * (CO5300 AMOLED over QSPI + LVGL adapter), capacitive touch, IMU, RTC, audio
 * codec, PMIC and the user button -- and exposes each through a small
 * high-level API. Does not depend on the Waveshare BSP.
 *
 * Implementation is one file per peripheral (bsp_display.c, bsp_imu.c, ...)
 * plus bsp_i2c.c for the bus that six of them share.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * This is the STABLE, board-agnostic API. Pins, geometry and which controllers
 * are fitted live in the selected board profile (components/bsp_eebadge/boards/
 * <board>/board.h) and are private to the BSP implementation — callers above
 * the BSP must never depend on them.
 */

/* Display rotation, matches the panel MADCTL values used by CO5300. */
typedef enum {
    BSP_DISPLAY_ROTATE_0   = 0,
    BSP_DISPLAY_ROTATE_90  = 1,
    BSP_DISPLAY_ROTATE_180 = 2,
    BSP_DISPLAY_ROTATE_270 = 3,
} bsp_display_rotation_t;

/**
 * @brief Initialize the whole display stack and start LVGL.
 *
 * Brings up QSPI, CO5300 panel, CST9217 touch and the LVGL adapter task.
 * @return the LVGL display handle, or NULL on failure.
 */
lv_display_t *bsp_display_start(void);

/**
 * @brief Take the LVGL mutex before touching any LVGL API from your own task.
 * @param timeout_ms  wait timeout in ms, or -1 to wait forever.
 */
esp_err_t bsp_display_lock(uint32_t timeout_ms);

/** @brief Release the LVGL mutex taken with bsp_display_lock(). */
void bsp_display_unlock(void);

/**
 * @brief Set panel brightness (CO5300 command 0x51).
 * @param brightness_percent  0..100
 */
esp_err_t bsp_display_brightness_set(int brightness_percent);

/** @brief Get the last brightness set, in percent (0..100), or -1 if not ready. */
int bsp_display_brightness_get(void);

/** @brief Set display rotation (writes CO5300 MADCTL). */
esp_err_t bsp_display_rotation_set(bsp_display_rotation_t rotation);

/* ---------------------------------------------------------------------------
 * Hardware self-test
 *
 * Probes each block and reports per-device pass/fail. Board-agnostic: the
 * caller gets names and verdicts, never addresses or pin numbers.
 * ------------------------------------------------------------------------- */

/** @brief Outcome of one self-test check. */
typedef enum {
    BSP_SELFTEST_PASS = 0,  /**< Device answered as expected.               */
    BSP_SELFTEST_FAIL,      /**< Device should be present but did not answer. */
    BSP_SELFTEST_SKIP,      /**< Not fitted on this board / not compiled in. */
    BSP_SELFTEST_UNKNOWN,   /**< Silence is legitimate; needs manual check. */
} bsp_selftest_status_t;

/** @brief One line of the self-test report. */
typedef struct {
    const char           *name;    /**< Human-readable device name. */
    bsp_selftest_status_t status;
    const char           *detail;  /**< Short note, never NULL. */
} bsp_selftest_result_t;

/** @brief Maximum number of results bsp_selftest_run() can emit.
 *  Sized above the current check count so added checks cannot silently
 *  truncate the report (push() drops entries once the array is full). */
#define BSP_SELFTEST_MAX_RESULTS  (32)

/**
 * @brief Run every hardware check and fill @p out.
 *
 * Checks: display stack initialized, I2C bus alive, each expected I2C device,
 * PSRAM, flash, WiFi and BLE radio bring-up. Blocks for a few hundred ms.
 * Safe to call after bsp_display_start(); also logs the report at INFO.
 *
 * @param[out] out    array of at least @p max entries
 * @param      max    capacity of @p out
 * @return number of results written.
 */
size_t bsp_selftest_run(bsp_selftest_result_t *out, size_t max);

/** @brief Human-readable name for a status, for UI/log use. */
const char *bsp_selftest_status_str(bsp_selftest_status_t status);

/**
 * @brief Scan the whole I2C address space and log every address that ACKs.
 *
 * Diagnostic aid for bring-up: tells you what is actually on the bus, as
 * opposed to bsp_selftest_run() which only checks the addresses the board
 * profile expects. Logs at INFO; takes ~1 s.
 *
 * @return number of devices that answered.
 */
int bsp_i2c_scan(void);

#if CONFIG_EEBADGE_HAS_TOUCH
/**
 * @brief Poll the touch controller directly over I2C and log every reported point.
 *
 * Reads the controller's data register itself instead of going through
 * esp_lcd_touch and LVGL, so a hit proves the chip, the bus address and the
 * reset line are all good, and blames anything still broken on the INT pin or
 * the LVGL input path. Blocks for @p seconds; the user must touch the panel.
 *
 * @param seconds how long to poll for.
 * @return number of polls that reported a touch, or -1 if the bus is down.
 */
int bsp_touch_monitor(int seconds);
#endif

/* ---------------------------------------------------------------------------
 * Peripherals on the shared I2C bus, plus the user key.
 *
 * Every bsp_*_init() below is safe to call on a board profile that does not
 * fit the part: it returns ESP_ERR_NOT_SUPPORTED instead of failing to compile,
 * so a new profile needs no #ifdefs in application code. They all bring the
 * shared bus up themselves, so calling them before bsp_display_start() works.
 * ------------------------------------------------------------------------- */

/* ---- IMU (6-axis accelerometer + gyroscope) ---- */

/** @brief One IMU sample. */
typedef struct {
    float accel_x, accel_y, accel_z;  /**< Acceleration in g.            */
    float gyro_x,  gyro_y,  gyro_z;   /**< Angular rate in degrees/s.    */
    float temperature;                /**< Die temperature in degrees C. */
} bsp_imu_data_t;

/**
 * @brief Output data rate. Discrete because these are the chip's own steps, not
 *        a free-running divider -- asking for 40 Hz would silently become one of
 *        these anyway, so the API does not pretend otherwise.
 *
 * Pick by what reads the data, and remember the chip must sample at least as
 * fast as the caller polls or the same sample gets read twice:
 *   LOW    ~31 Hz  - shake detection, step counting, orientation
 *   NORMAL ~62 Hz  - tilt-controlled games; the default
 *   HIGH  ~125 Hz  - fast gestures, anything integrating the gyro
 * Current rises with rate, which on a battery-powered badge is the reason not to
 * simply leave it at the chip's 1000 Hz reset default.
 */
typedef enum {
    BSP_IMU_RATE_LOW = 0,
    BSP_IMU_RATE_NORMAL,
    BSP_IMU_RATE_HIGH,
} bsp_imu_rate_t;

/** @brief Nominal sample rate in Hz for @p rate, for a caller sizing its poll
 *         interval. Returns 0 for an invalid rate. */
int bsp_imu_rate_to_hz(bsp_imu_rate_t rate);

/**
 * @brief Bring up the IMU at @p rate, with both sensors running. Idempotent.
 *
 * Verifies the part answers with the expected WHO_AM_I, then configures range and
 * output data rate. The board leaves the IMU's interrupt pins unconnected, so
 * samples have to be polled -- there is no interrupt mode to select.
 *
 * Calling this again while already up only applies @p rate, so a caller may use
 * it to change rate without tearing anything down.
 */
esp_err_t bsp_imu_init(bsp_imu_rate_t rate);

/**
 * @brief Change the output data rate on a running IMU.
 *
 * Takes effect on the next sample. Does not disturb the enabled/disabled state,
 * so setting a rate on a disabled IMU stores it for the next enable.
 */
esp_err_t bsp_imu_set_rate(bsp_imu_rate_t rate);

/**
 * @brief Power the accelerometer and gyroscope down or back up.
 *
 * Disabling stops the chip converting, which is where the current goes; the
 * device stays configured and on the bus, so re-enabling is a single register
 * write and does not repeat the WHO_AM_I check. Use this rather than
 * re-initializing when, say, leaving a game page.
 *
 * While disabled bsp_imu_read() fails with ESP_ERR_INVALID_STATE rather than
 * handing back a stale sample that would look like a motionless badge.
 */
esp_err_t bsp_imu_enable(bool enable);

/** @brief Read one sample. Fails with ESP_ERR_INVALID_STATE before init or while
 *         disabled. */
esp_err_t bsp_imu_read(bsp_imu_data_t *out);

/* ---- RTC ---- */

/**
 * @brief Bring up the RTC and, if it holds a trustworthy time, adopt it.
 *
 * "Trustworthy" means the chip has not lost power since something last wrote to
 * it. When it has, the system clock is left alone and the call still returns
 * ESP_OK -- an unset clock is the normal state of a fresh board, not a fault.
 * Use bsp_rtc_is_valid() to tell the two apart.
 *
 * On success the standard time() / localtime() calls work without any further
 * BSP involvement, because the RTC value is pushed into the system clock here.
 */
esp_err_t bsp_rtc_init(void);

/** @brief Read the RTC directly, bypassing the system clock. */
esp_err_t bsp_rtc_get_time(struct tm *out);

/**
 * @brief Set the RTC and the system clock together.
 *
 * Also marks the stored time trustworthy. Only years 2000..2099 fit the chip's
 * two-digit-plus-century encoding; anything else is ESP_ERR_INVALID_ARG.
 */
esp_err_t bsp_rtc_set_time(const struct tm *in);

/** @brief False if the RTC lost power since it was last set. */
esp_err_t bsp_rtc_is_valid(bool *valid);

/* ---- Audio (codec + amplifier) ---- */

/**
 * @brief Bring up the codec and the I2S link to it, output path only.
 *
 * Leaves the amplifier muted; call bsp_audio_enable(true) before playing. The
 * amplifier draws current whenever it is on, so it is not enabled implicitly.
 *
 * @param sample_rate_hz  e.g. 16000 or 44100
 * @param bits_per_sample 16 or 32
 * @param channels        1 or 2
 */
esp_err_t bsp_audio_init(uint32_t sample_rate_hz, uint8_t bits_per_sample, uint8_t channels);

/** @brief Power the amplifier up or down. */
esp_err_t bsp_audio_enable(bool enable);

/**
 * @brief Write PCM frames, blocking until they are queued.
 * @param data  interleaved samples in the format passed to bsp_audio_init()
 * @param len   length of @p data in bytes
 */
esp_err_t bsp_audio_write(const void *data, size_t len);

/** @brief Set output volume, 0..100. */
esp_err_t bsp_audio_set_volume(int volume_percent);

/* ---- PMIC (battery / charger) ---- */

/**
 * @brief Which stage of charging the PMIC is in.
 *
 * Reported separately from bsp_pmic_status_t::charging because that flag cannot
 * distinguish "full" from "unplugged" -- it goes false in both cases, and a UI
 * wants a different icon for each.
 */
typedef enum {
    BSP_PMIC_CHARGE_NONE = 0,  /**< Not charging (unplugged, or inhibited). */
    BSP_PMIC_CHARGE_TRICKLE,   /**< Trickle: battery was deeply discharged. */
    BSP_PMIC_CHARGE_PRE,       /**< Pre-charge.                            */
    BSP_PMIC_CHARGE_CC,        /**< Constant current: the bulk of the fill. */
    BSP_PMIC_CHARGE_CV,        /**< Constant voltage: nearly full.         */
    BSP_PMIC_CHARGE_DONE,      /**< Full.                                  */
} bsp_pmic_charge_state_t;

/** @brief Battery and charger state, as read from the PMIC. */
typedef struct {
    int  battery_percent;   /**< 0..100, or -1 when no battery is detected. */
    int  battery_mv;        /**< Battery voltage in mV, 0 if unavailable.   */
    bool charging;          /**< Actively charging right now.               */
    bool vbus_present;      /**< USB power is plugged in.                   */
    bool battery_connected;
    bsp_pmic_charge_state_t charge_state;
} bsp_pmic_status_t;

/** @brief Bring up the PMIC and enable its measurement channels. Idempotent. */
esp_err_t bsp_pmic_init(void);

/** @brief Read the current battery and charger state. */
esp_err_t bsp_pmic_get_status(bsp_pmic_status_t *out);

/** @brief Human-readable name for a charge state, for UI/log use. */
const char *bsp_pmic_charge_state_str(bsp_pmic_charge_state_t state);

/**
 * @brief Arm the PMIC's own low-battery protection.
 *
 * Both limits are enforced by the chip in hardware, so they still work if the
 * firmware hangs -- which is the point. Over-discharging a lithium cell is
 * irreversible damage, and a polling task is not a safety mechanism.
 *
 * @param warn_percent      raise the warning IRQ below this; clamped to 5..20.
 * @param shutdown_percent  the PMIC cuts power below this; clamped to 0..15.
 *                          0 disables the shutdown limit.
 */
esp_err_t bsp_pmic_set_battery_protection(int warn_percent, int shutdown_percent);

/**
 * @brief How long the power key must be held. Board-agnostic, chip's own steps.
 *
 * These are the AXP2101's discrete register values, not a free-running timer.
 * The key is wired straight to the PMIC, so both thresholds are enforced in
 * hardware with no firmware involvement -- which is why they keep working even
 * when the firmware cannot read the key at all (see BSP_BUTTON_POWER).
 */
typedef enum {
    BSP_PMIC_PRESS_ON_128MS = 0,
    BSP_PMIC_PRESS_ON_512MS,
    BSP_PMIC_PRESS_ON_1S,
    BSP_PMIC_PRESS_ON_2S,
} bsp_pmic_press_on_t;

typedef enum {
    BSP_PMIC_PRESS_OFF_4S = 0,
    BSP_PMIC_PRESS_OFF_6S,
    BSP_PMIC_PRESS_OFF_8S,
    BSP_PMIC_PRESS_OFF_10S,
} bsp_pmic_press_off_t;

/**
 * @brief Set the power key's hold thresholds.
 *
 * Both are persisted in the PMIC's registers, which keep their value across a
 * power-off (the PMIC stays alive on VRTC) but reset when the battery is
 * physically disconnected. Call this from bring-up rather than relying on it
 * having been set once.
 */
esp_err_t bsp_pmic_set_key_timing(bsp_pmic_press_on_t on, bsp_pmic_press_off_t off);

/**
 * @brief Read back the key hold thresholds. Either pointer may be NULL.
 */
esp_err_t bsp_pmic_get_key_timing(bsp_pmic_press_on_t *on, bsp_pmic_press_off_t *off);

/**
 * @brief Set the charge current limit, in mA.
 *
 * Rounded DOWN to the chip's nearest step (100..1000 mA in uneven increments),
 * because rounding up would exceed a limit the caller chose for a reason -- a
 * small cell's datasheet maximum. Values below 100 mA disable charging.
 *
 * Match this to the cell: charging a small pouch cell at 1 A is how they swell.
 *
 * @param milliamps  0, or 100..1000.
 */
esp_err_t bsp_pmic_set_charge_current(int milliamps);

/** @brief Read back the charge current limit in mA, or -1 on failure. */
int bsp_pmic_get_charge_current(void);

/**
 * @brief Cut power to the board. Does not return when it works.
 *
 * This is a real power-off, not a sleep: the PMIC opens the battery FET and the
 * system stays down until the power key or a charger wakes it.
 *
 * On this board the power key is readable only by the PMIC, not by firmware, so
 * a hold of bsp_pmic_set_key_timing()'s on-threshold is the only way back up
 * besides plugging in a charger.
 */
esp_err_t bsp_pmic_shutdown(void);

/* ---- User keys ---- */

/**
 * @brief Which key. Board-agnostic identity, never a pin number.
 *
 * BSP_BUTTON_POWER is also the PMIC's power-on key: holding it makes the PMIC
 * cut power in hardware, with no firmware involvement and no way to veto it.
 * Firmware therefore only ever sees short presses on it -- see
 * BSP_BUTTON_EVENT_LONG_PRESS.
 */
typedef enum {
    BSP_BUTTON_USER = 0,   /**< The general-purpose key.                  */
    BSP_BUTTON_POWER,      /**< Doubles as the PMIC power key.            */
    BSP_BUTTON_COUNT,
} bsp_button_id_t;

/**
 * @brief What a key did.
 *
 * A long press fires the moment the hold threshold passes, while the key is
 * still down -- waiting for release would make the UI feel unresponsive. A press
 * that becomes long therefore never also produces a short event.
 *
 * SHORT and DOUBLE are mutually exclusive too, and this is where the cost of
 * double-click lives: with detection enabled, a short press cannot be reported on
 * release, because a second press might still be coming. It is held back until
 * the double-click window expires. Pass double_click_ms = 0 to
 * bsp_button_init() when that latency matters more than the gesture does.
 *
 * A key the board does not fit reports nothing at all rather than reporting
 * "never pressed", so a handler needs no per-board special cases.
 */
typedef enum {
    BSP_BUTTON_EVENT_SHORT_PRESS = 0,
    BSP_BUTTON_EVENT_DOUBLE_PRESS,
    BSP_BUTTON_EVENT_LONG_PRESS,
} bsp_button_event_t;

/**
 * @brief Key event callback.
 *
 * Runs on the BSP's own button task, not in interrupt context, so it may block
 * and use I2C. It must still take the LVGL mutex (bsp_display_lock()) before
 * touching any LVGL object.
 *
 * @param id    which key
 * @param event what it did
 */
typedef void (*bsp_button_cb_t)(bsp_button_id_t id, bsp_button_event_t event,
                                void *user_data);

/**
 * @brief Start watching every key the board fits.
 *
 * Sampling interval and debounce are fixed by the hardware (the keys have RC
 * filters on them) and are not tunable. The two thresholds below are, because
 * they are feel decisions rather than properties of the board.
 *
 * Calling this again replaces the callback without restarting the sampler, so a
 * later caller can take over the keys. The thresholds are not re-read.
 *
 * @param cb              called for each recognized event; NULL to just enable
 *                        bsp_button_is_pressed()
 * @param long_press_ms   hold time that counts as a long press; 0 selects the
 *                        BSP default (1000 ms)
 * @param double_click_ms how long to wait after a release for a second press
 *                        before deciding it was a single one. **0 disables
 *                        double-click entirely**, which makes short presses fire
 *                        on release with no added latency. 300 ms is a
 *                        reasonable starting point when it is wanted.
 * @param user_data       passed back to @p cb unchanged
 */
esp_err_t bsp_button_init(bsp_button_cb_t cb, uint32_t long_press_ms,
                          uint32_t double_click_ms, void *user_data);

/**
 * @brief True while @p id is physically held down.
 *
 * Answers from the same debounced state the events come from, so it will not
 * disagree with them. False for a key this board does not fit, and false before
 * bsp_button_init().
 */
bool bsp_button_is_pressed(bsp_button_id_t id);

#ifdef __cplusplus
}
#endif
