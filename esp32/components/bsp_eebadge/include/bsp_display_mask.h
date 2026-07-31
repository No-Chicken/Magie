#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

size_t bsp_display_mask_outside_disc_rgb565(
    uint16_t *pixels,
    int32_t x_start, int32_t y_start,
    int32_t x_end, int32_t y_end,
    uint16_t display_width, uint16_t display_height);

#ifdef __cplusplus
}
#endif
