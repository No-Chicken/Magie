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

bsp_display_rgb565_fingerprint_t bsp_display_fingerprint_rgb565(
    const uint16_t *pixels, size_t pixel_count)
{
    bsp_display_rgb565_fingerprint_t fingerprint = {
        .nonzero_pixels = 0U,
        .fnv1a = 2166136261U,
    };
    if (pixels == NULL) {
        fingerprint.fnv1a = 0U;
        return fingerprint;
    }

    for (size_t index = 0U; index < pixel_count; ++index) {
        const uint16_t pixel = pixels[index];
        if (pixel != 0U) {
            ++fingerprint.nonzero_pixels;
        }
        fingerprint.fnv1a ^= pixel & 0xFFU;
        fingerprint.fnv1a *= 16777619U;
        fingerprint.fnv1a ^= pixel >> 8U;
        fingerprint.fnv1a *= 16777619U;
    }
    return fingerprint;
}

bool bsp_display_disc_row_span(
    int32_t y,
    uint16_t display_width, uint16_t display_height,
    int32_t *inside_left, int32_t *inside_right)
{
    if (display_width == 0U || display_height == 0U ||
            y < 0 || y >= display_height ||
            inside_left == NULL || inside_right == NULL) {
        return false;
    }

    const int32_t center_x = display_width / 2;
    if (!pixel_inside_disc(
            center_x, y, display_width, display_height)) {
        *inside_left = display_width;
        *inside_right = display_width;
        return false;
    }

    int32_t low = 0;
    int32_t high = center_x;
    while (low < high) {
        const int32_t middle = low + (high - low) / 2;
        if (pixel_inside_disc(
                middle, y, display_width, display_height)) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }
    *inside_left = low;
    *inside_right = (int32_t)display_width - low;
    return true;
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
        int32_t inside_right = 0;
        (void)bsp_display_disc_row_span(
            y, display_width, display_height,
            &inside_left, &inside_right);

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
