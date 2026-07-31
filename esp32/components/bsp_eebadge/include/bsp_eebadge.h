/*
 * BSP for EEBadge (Waveshare ESP32-S3-Touch-AMOLED-1.75 hardware)
 *
 * Self-written board support package: brings up the QSPI bus, the CO5300 AMOLED
 * panel, the CST9217 capacitive touch controller and the LVGL adapter, then
 * exposes a small high-level API. Does not depend on the Waveshare BSP.
 */
#pragma once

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
