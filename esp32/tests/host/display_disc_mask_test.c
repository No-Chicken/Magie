#include <stdint.h>
#include <stdio.h>

#include "bsp_display_mask.h"

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            fprintf(stderr, "CHECK failed at %s:%d: %s\n",                 \
                    __FILE__, __LINE__, #condition);                         \
            return 1;                                                        \
        }                                                                    \
    } while (0)

static bool pixel_is_inside_disc(
    int32_t x, int32_t y, int32_t width, int32_t height)
{
    const int32_t diameter = width < height ? width : height;
    const int32_t dx2 = 2 * x + 1 - width;
    const int32_t dy2 = 2 * y + 1 - height;
    return dx2 * dx2 + dy2 * dy2 <= diameter * diameter;
}

int main(void)
{
    for (int32_t height = 1; height <= 9; ++height) {
        for (int32_t width = 1; width <= 9; ++width) {
            for (int32_t y = 0; y < height; ++y) {
                int32_t expected_left = 0;
                while (expected_left < width &&
                        !pixel_is_inside_disc(
                            expected_left, y, width, height)) {
                    ++expected_left;
                }
                int32_t expected_right = width;
                while (expected_right > expected_left &&
                        !pixel_is_inside_disc(
                            expected_right - 1,
                            y, width, height)) {
                    --expected_right;
                }
                int32_t actual_left = -1;
                int32_t actual_right = -1;
                const bool has_span =
                    bsp_display_disc_row_span(
                        y, (uint16_t)width, (uint16_t)height,
                        &actual_left, &actual_right);
                CHECK(has_span == (expected_left < expected_right));
                CHECK(actual_left == expected_left);
                CHECK(actual_right == expected_right);
            }
        }
    }
    int32_t invalid_left = -1;
    int32_t invalid_right = -1;
    CHECK(!bsp_display_disc_row_span(
        -1, 6, 6, &invalid_left, &invalid_right));
    CHECK(!bsp_display_disc_row_span(
        0, 0, 6, &invalid_left, &invalid_right));
    CHECK(!bsp_display_disc_row_span(
        0, 6, 6, NULL, &invalid_right));

    const uint16_t fingerprint_pixels[4] = {
        0x0000U, 0x1234U, 0x0000U, 0xABCDU,
    };
    const bsp_display_rgb565_fingerprint_t fingerprint =
        bsp_display_fingerprint_rgb565(fingerprint_pixels, 4U);
    CHECK(fingerprint.nonzero_pixels == 2U);
    CHECK(fingerprint.fnv1a != 0U);

    uint16_t full[6U * 6U];
    for (size_t index = 0U; index < 36U; ++index) {
        full[index] = 0x5AA5U;
    }
    size_t expected_masked = 0U;
    for (int32_t y = 0; y < 6; ++y) {
        for (int32_t x = 0; x < 6; ++x) {
            if (!pixel_is_inside_disc(x, y, 6, 6)) {
                ++expected_masked;
            }
        }
    }
    CHECK(bsp_display_mask_outside_disc_rgb565(
              full, 0, 0, 6, 6, 6, 6) == expected_masked);
    for (int32_t y = 0; y < 6; ++y) {
        for (int32_t x = 0; x < 6; ++x) {
            const uint16_t expected =
                pixel_is_inside_disc(x, y, 6, 6) ? 0x5AA5U : 0U;
            CHECK(full[(size_t)y * 6U + (size_t)x] == expected);
        }
    }

    uint16_t partial[3U * 3U];
    for (size_t index = 0U; index < 9U; ++index) {
        partial[index] = 0x1234U;
    }
    expected_masked = 0U;
    for (int32_t y = 0; y < 3; ++y) {
        for (int32_t x = 0; x < 3; ++x) {
            if (!pixel_is_inside_disc(x, y, 6, 6)) {
                ++expected_masked;
            }
        }
    }
    CHECK(bsp_display_mask_outside_disc_rgb565(
              partial, 0, 0, 3, 3, 6, 6) == expected_masked);
    for (int32_t y = 0; y < 3; ++y) {
        for (int32_t x = 0; x < 3; ++x) {
            const uint16_t expected =
                pixel_is_inside_disc(x, y, 6, 6) ? 0x1234U : 0U;
            CHECK(partial[(size_t)y * 3U + (size_t)x] == expected);
        }
    }

    CHECK(bsp_display_mask_outside_disc_rgb565(
              NULL, 0, 0, 6, 6, 6, 6) == 0U);
    CHECK(bsp_display_mask_outside_disc_rgb565(
              full, -1, 0, 6, 6, 6, 6) == 0U);
    CHECK(bsp_display_mask_outside_disc_rgb565(
              full, 0, 0, 7, 6, 6, 6) == 0U);
    CHECK(bsp_display_mask_outside_disc_rgb565(
              full, 0, 0, 6, 6, 0, 6) == 0U);

    puts("EEBADGE_DISPLAY_DISC_MASK_OK full=6x6 partial=3x3");
    return 0;
}
