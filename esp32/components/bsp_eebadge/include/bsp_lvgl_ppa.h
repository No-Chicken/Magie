#pragma once
#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Call with the LVGL lock held, after initialization. */
esp_err_t bsp_lvgl_ppa_init(void);
void bsp_lvgl_ppa_stats(uint32_t *fills, uint32_t *pixels, uint32_t *fallbacks);
void bsp_lvgl_ppa_enabled_set(bool enabled);
#ifdef __cplusplus
}
#endif
