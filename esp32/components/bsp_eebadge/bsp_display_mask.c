#include "bsp_display_mask.h"

#include <string.h>

static bool pixel_inside_disc(
    int32_t x, int32_t y,
    int32_t display_width, int32_t display_height)
{
    const int32_t diameter =
        display_width < display_height ? display_width : display_height;
    const int32_t dx2 = 2 * x + 1 - display_width;
    const int32_t dy2 = 2 * y + 1 - display_height;
    return dx2 * dx2 + dy2 * dy2 <= diameter * diameter;
}

size_t bsp_display_mask_outside_disc_rgb565(
    uint16_t *pixels,
    int32_t x_start, int32_t y_start,
    int32_t x_end, int32_t y_end,
    uint16_t display_width, uint16_t display_height)
{
    if (pixels == NULL || display_width == 0U || display_height == 0U ||
            x_start < 0 || y_start < 0 ||
            x_end <= x_start || y_end <= y_start ||
            x_end > display_width || y_end > display_height) {
        return 0U;
    }

    const int32_t row_width = x_end - x_start;
    size_t masked_pixels = 0U;
    for (int32_t y = y_start; y < y_end; ++y) {
        int32_t inside_left = 0;
        while (inside_left < display_width &&
                !pixel_inside_disc(
                    inside_left, y, display_width, display_height)) {
            ++inside_left;
        }
        int32_t inside_right = display_width;
        while (inside_right > inside_left &&
                !pixel_inside_disc(
                    inside_right - 1, y,
                    display_width, display_height)) {
            --inside_right;
        }

        uint16_t *row =
            pixels + (size_t)(y - y_start) * (size_t)row_width;
        const int32_t left_end =
            x_end < inside_left ? x_end : inside_left;
        if (left_end > x_start) {
            const size_t count = (size_t)(left_end - x_start);
            memset(row, 0, count * sizeof(*row));
            masked_pixels += count;
        }
        const int32_t right_start =
            x_start > inside_right ? x_start : inside_right;
        if (x_end > right_start) {
            const size_t offset = (size_t)(right_start - x_start);
            const size_t count = (size_t)(x_end - right_start);
            memset(row + offset, 0, count * sizeof(*row));
            masked_pixels += count;
        }
    }
    return masked_pixels;
}
