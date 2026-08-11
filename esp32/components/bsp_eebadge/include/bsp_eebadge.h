/*
 * Board-agnostic BSP facade for EEBadge V1 and Waveshare 1.75C hardware.
 *
 * Self-written board support package: brings up the QSPI bus, the CO5300 AMOLED
 * panel, the selected capacitive touch controller and the LVGL adapter, then
 * exposes one high-level API for either board profile.
 */
#pragma once

#include <stddef.h>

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

typedef void (*bsp_display_rgb565_pre_submit_cb_t)(
    uint16_t *pixels,
    int32_t x_start, int32_t y_start,
    int32_t x_end, int32_t y_end,
    void *user_ctx);

/**
 * @brief Initialize the whole display stack and start LVGL.
 *
 * Brings up QSPI, the CO5300 panel, the profile-selected touch controller and
 * the LVGL adapter task.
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

/**
 * @brief Register a synchronous RGB565 compositor before panel submission.
 *
 * The callback runs in the LVGL display task after normal draw tasks finish
 * and before the physical round-screen mask is applied. Pass NULL to clear
 * the callback before releasing any referenced pixel sources.
 */
esp_err_t bsp_display_set_rgb565_pre_submit_callback(
    bsp_display_rgb565_pre_submit_cb_t callback,
    void *user_ctx);

#ifdef __cplusplus
}
#endif
