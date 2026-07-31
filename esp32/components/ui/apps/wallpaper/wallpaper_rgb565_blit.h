#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const uint16_t *pixels;
    size_t stride_pixels;
    uint16_t width;
    uint16_t height;
} wallpaper_rgb565_source_t;

typedef struct {
    uint16_t *pixels;
    size_t stride_pixels;
    uint16_t width;
    uint16_t height;
} wallpaper_rgb565_target_t;

size_t wallpaper_rgb565_copy_rect(
    wallpaper_rgb565_target_t *target,
    int32_t target_x,
    int32_t target_y,
    const wallpaper_rgb565_source_t *source,
    int32_t source_x,
    int32_t source_y,
    uint16_t width,
    uint16_t height);

size_t wallpaper_rgb565_copy_rect_under_nonzero(
    wallpaper_rgb565_target_t *target,
    int32_t target_x,
    int32_t target_y,
    const wallpaper_rgb565_source_t *source,
    int32_t source_x,
    int32_t source_y,
    uint16_t width,
    uint16_t height);

size_t wallpaper_rgb565_copy_rect_under_nonzero_swapped(
    wallpaper_rgb565_target_t *target,
    int32_t target_x,
    int32_t target_y,
    const wallpaper_rgb565_source_t *source,
    int32_t source_x,
    int32_t source_y,
    uint16_t width,
    uint16_t height);
