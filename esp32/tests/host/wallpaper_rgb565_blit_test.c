#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "wallpaper_rgb565_blit.h"

static void copies_a_center_crop_row_for_row(void)
{
    const uint16_t source_pixels[16] = {
        0x0000, 0x0001, 0x0002, 0x0003,
        0x0010, 0x0011, 0x0012, 0x0013,
        0x0020, 0x0021, 0x0022, 0x0023,
        0x0030, 0x0031, 0x0032, 0x0033,
    };
    uint16_t target_pixels[4] = {0};
    const wallpaper_rgb565_source_t source = {
        .pixels = source_pixels,
        .stride_pixels = 4U,
        .width = 4U,
        .height = 4U,
    };
    wallpaper_rgb565_target_t target = {
        .pixels = target_pixels,
        .stride_pixels = 2U,
        .width = 2U,
        .height = 2U,
    };

    assert(
        wallpaper_rgb565_copy_rect(
            &target, 0, 0, &source, 1, 1, 2U, 2U) == 4U);
    assert(target_pixels[0] == 0x0011);
    assert(target_pixels[1] == 0x0012);
    assert(target_pixels[2] == 0x0021);
    assert(target_pixels[3] == 0x0022);
}

static void clips_the_destination_and_advances_the_source(void)
{
    const uint16_t source_pixels[6] = {
        0x0100, 0x0101, 0x0102,
        0x0200, 0x0201, 0x0202,
    };
    uint16_t target_pixels[4] = {
        0xAAAA, 0xAAAA,
        0xAAAA, 0xAAAA,
    };
    const wallpaper_rgb565_source_t source = {
        .pixels = source_pixels,
        .stride_pixels = 3U,
        .width = 3U,
        .height = 2U,
    };
    wallpaper_rgb565_target_t target = {
        .pixels = target_pixels,
        .stride_pixels = 2U,
        .width = 2U,
        .height = 2U,
    };

    assert(
        wallpaper_rgb565_copy_rect(
            &target, -1, 0, &source, 0, 0, 3U, 2U) == 4U);
    assert(target_pixels[0] == 0x0101);
    assert(target_pixels[1] == 0x0102);
    assert(target_pixels[2] == 0x0201);
    assert(target_pixels[3] == 0x0202);
}

static void rejects_invalid_or_fully_clipped_surfaces(void)
{
    uint16_t pixel = 0x1234;
    const wallpaper_rgb565_source_t source = {
        .pixels = &pixel,
        .stride_pixels = 1U,
        .width = 1U,
        .height = 1U,
    };
    wallpaper_rgb565_target_t target = {
        .pixels = &pixel,
        .stride_pixels = 1U,
        .width = 1U,
        .height = 1U,
    };

    assert(
        wallpaper_rgb565_copy_rect(
            &target, 2, 2, &source, 0, 0, 1U, 1U) == 0U);
    target.stride_pixels = 0U;
    assert(
        wallpaper_rgb565_copy_rect(
            &target, 0, 0, &source, 0, 0, 1U, 1U) == 0U);
}

static void preserves_nonzero_overlay_pixels(void)
{
    const uint16_t source_pixels[4] = {
        0x1111U, 0x2222U, 0x3333U, 0x4444U,
    };
    uint16_t target_pixels[4] = {
        0U, 0xFFFFU, 0U, 0U,
    };
    const wallpaper_rgb565_source_t source = {
        .pixels = source_pixels,
        .stride_pixels = 4U,
        .width = 4U,
        .height = 1U,
    };
    wallpaper_rgb565_target_t target = {
        .pixels = target_pixels,
        .stride_pixels = 4U,
        .width = 4U,
        .height = 1U,
    };

    assert(
        wallpaper_rgb565_copy_rect_under_nonzero(
            &target, 0, 0, &source, 0, 0, 4U, 1U) == 3U);
    assert(target_pixels[0] == 0x1111U);
    assert(target_pixels[1] == 0xFFFFU);
    assert(target_pixels[2] == 0x3333U);
    assert(target_pixels[3] == 0x4444U);
}

static void swaps_little_endian_pixels_under_overlay(void)
{
    const uint16_t source_pixels[4] = {
        0x1234U, 0xABCDU, 0x00FFU, 0xFF00U,
    };
    uint16_t target_pixels[4] = {
        0U, 0x7777U, 0U, 0U,
    };
    const wallpaper_rgb565_source_t source = {
        .pixels = source_pixels,
        .stride_pixels = 2U,
        .width = 2U,
        .height = 2U,
    };
    wallpaper_rgb565_target_t target = {
        .pixels = target_pixels,
        .stride_pixels = 2U,
        .width = 2U,
        .height = 2U,
    };

    assert(
        wallpaper_rgb565_copy_rect_under_nonzero_swapped(
            &target, 0, 0, &source, 0, 0, 2U, 2U) == 3U);
    assert(target_pixels[0] == 0x3412U);
    assert(target_pixels[1] == 0x7777U);
    assert(target_pixels[2] == 0xFF00U);
    assert(target_pixels[3] == 0x00FFU);
}

int main(void)
{
    copies_a_center_crop_row_for_row();
    clips_the_destination_and_advances_the_source();
    rejects_invalid_or_fully_clipped_surfaces();
    preserves_nonzero_overlay_pixels();
    swaps_little_endian_pixels_under_overlay();
    puts("wallpaper rgb565 blit tests passed");
    return 0;
}
