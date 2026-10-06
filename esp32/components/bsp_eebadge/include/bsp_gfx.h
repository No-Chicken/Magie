#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t bsp_gfx_init(void);
void bsp_gfx_enabled_set(bool enabled);
bool bsp_gfx_fill_rgb565(uint16_t *pixels,uint32_t stride,uint32_t rows,
                       uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint16_t color);
#ifdef __cplusplus
}
#endif
