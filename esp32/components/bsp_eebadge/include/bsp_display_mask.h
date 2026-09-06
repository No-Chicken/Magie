#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    size_t nonzero_pixels;
    uint32_t fnv1a;
} bsp_display_rgb565_fingerprint_t;

bsp_display_rgb565_fingerprint_t bsp_display_fingerprint_rgb565(
    const uint16_t *pixels, size_t pixel_count);

bool bsp_display_disc_row_span(
    int32_t y,
    uint16_t display_width, uint16_t display_height,
    int32_t *inside_left, int32_t *inside_right);

size_t bsp_display_mask_outside_disc_rgb565(
    uint16_t *pixels,
    int32_t x_start, int32_t y_start,
    int32_t x_end, int32_t y_end,
    uint16_t display_width, uint16_t display_height);

#ifdef __cplusplus
}
#endif
