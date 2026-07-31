#include "wallpaper_rgb565_blit.h"

#include <stdbool.h>
#include <string.h>

static size_t copy_rect(
    wallpaper_rgb565_target_t *target,
    int32_t target_x,
    int32_t target_y,
    const wallpaper_rgb565_source_t *source,
    int32_t source_x,
    int32_t source_y,
    uint16_t width,
    uint16_t height,
    bool preserve_nonzero,
    bool swap_source_bytes)
{
    if (target == NULL || source == NULL ||
        target->pixels == NULL || source->pixels == NULL ||
        target->width == 0U || target->height == 0U ||
        source->width == 0U || source->height == 0U ||
        target->stride_pixels < target->width ||
        source->stride_pixels < source->width ||
        width == 0U || height == 0U) {
        return 0U;
    }

    int64_t dx = target_x;
    int64_t dy = target_y;
    int64_t sx = source_x;
    int64_t sy = source_y;
    int64_t copy_width = width;
    int64_t copy_height = height;

    if (dx < 0) {
        const int64_t clipped = -dx;
        dx = 0;
        sx += clipped;
        copy_width -= clipped;
    }
    if (dy < 0) {
        const int64_t clipped = -dy;
        dy = 0;
        sy += clipped;
        copy_height -= clipped;
    }
    if (sx < 0) {
        const int64_t clipped = -sx;
        sx = 0;
        dx += clipped;
        copy_width -= clipped;
    }
    if (sy < 0) {
        const int64_t clipped = -sy;
        sy = 0;
        dy += clipped;
        copy_height -= clipped;
    }
    if (copy_width <= 0 || copy_height <= 0 ||
        dx >= target->width || dy >= target->height ||
        sx >= source->width || sy >= source->height) {
        return 0U;
    }

    const int64_t target_width =
        (int64_t)target->width - dx;
    const int64_t target_height =
        (int64_t)target->height - dy;
    const int64_t source_width =
        (int64_t)source->width - sx;
    const int64_t source_height =
        (int64_t)source->height - sy;
    if (copy_width > target_width) {
        copy_width = target_width;
    }
    if (copy_width > source_width) {
        copy_width = source_width;
    }
    if (copy_height > target_height) {
        copy_height = target_height;
    }
    if (copy_height > source_height) {
        copy_height = source_height;
    }
    if (copy_width <= 0 || copy_height <= 0) {
        return 0U;
    }

    uint16_t *destination =
        target->pixels +
        (size_t)dy * target->stride_pixels + (size_t)dx;
    const uint16_t *input =
        source->pixels +
        (size_t)sy * source->stride_pixels + (size_t)sx;
    const size_t row_bytes =
        (size_t)copy_width * sizeof(uint16_t);
    size_t copied_pixels = 0U;
    for (int64_t row = 0; row < copy_height; ++row) {
        if (!preserve_nonzero && !swap_source_bytes) {
            memcpy(destination, input, row_bytes);
            copied_pixels += (size_t)copy_width;
        } else if (!preserve_nonzero) {
            for (int64_t column = 0;
                    column < copy_width; ++column) {
                const uint16_t pixel = input[column];
                destination[column] =
                    (uint16_t)((pixel << 8U) | (pixel >> 8U));
            }
            copied_pixels += (size_t)copy_width;
        } else {
            int64_t column = 0;
            while (column < copy_width) {
                while (column < copy_width &&
                        destination[column] != 0U) {
                    ++column;
                }
                const int64_t run_start = column;
                while (column < copy_width &&
                        destination[column] == 0U) {
                    ++column;
                }
                if (column > run_start) {
                    const size_t run_pixels =
                        (size_t)(column - run_start);
                    if (!swap_source_bytes) {
                        memcpy(
                            destination + run_start,
                            input + run_start,
                            run_pixels * sizeof(uint16_t));
                    } else {
                        for (int64_t index = run_start;
                                index < column; ++index) {
                            const uint16_t pixel = input[index];
                            destination[index] = (uint16_t)(
                                (pixel << 8U) | (pixel >> 8U));
                        }
                    }
                    copied_pixels += run_pixels;
                }
            }
        }
        destination += target->stride_pixels;
        input += source->stride_pixels;
    }
    return copied_pixels;
}

size_t wallpaper_rgb565_copy_rect(
    wallpaper_rgb565_target_t *target,
    int32_t target_x,
    int32_t target_y,
    const wallpaper_rgb565_source_t *source,
    int32_t source_x,
    int32_t source_y,
    uint16_t width,
    uint16_t height)
{
    return copy_rect(
        target, target_x, target_y,
        source, source_x, source_y,
        width, height, false, false);
}

size_t wallpaper_rgb565_copy_rect_under_nonzero(
    wallpaper_rgb565_target_t *target,
    int32_t target_x,
    int32_t target_y,
    const wallpaper_rgb565_source_t *source,
    int32_t source_x,
    int32_t source_y,
    uint16_t width,
    uint16_t height)
{
    return copy_rect(
        target, target_x, target_y,
        source, source_x, source_y,
        width, height, true, false);
}

size_t wallpaper_rgb565_copy_rect_under_nonzero_swapped(
    wallpaper_rgb565_target_t *target,
    int32_t target_x,
    int32_t target_y,
    const wallpaper_rgb565_source_t *source,
    int32_t source_x,
    int32_t source_y,
    uint16_t width,
    uint16_t height)
{
    return copy_rect(
        target, target_x, target_y,
        source, source_x, source_y,
        width, height, true, true);
}
