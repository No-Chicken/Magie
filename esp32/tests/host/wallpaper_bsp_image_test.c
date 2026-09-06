#include <assert.h>
#include <direct.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsp_wallpaper_image.h"

static const char k_bsp_fixture[] = "wallpaper_bsp_fixture";
static size_t s_bsp_alloc_bytes;
static size_t s_bsp_alloc_count;
static size_t s_bsp_free_count;
static bool s_bsp_fail_alloc;

const char *bsp_wallpaper_host_directory(void)
{
    return k_bsp_fixture;
}

void *bsp_wallpaper_host_alloc(size_t bytes)
{
    s_bsp_alloc_bytes = bytes;
    ++s_bsp_alloc_count;
    return s_bsp_fail_alloc ? NULL : malloc(bytes);
}

void bsp_wallpaper_host_free(void *pixels)
{
    if (pixels != NULL) {
        ++s_bsp_free_count;
        free(pixels);
    }
}

static void fixture_path(
    char *path, size_t capacity, const char *key)
{
    const int written = snprintf(
        path, capacity, "%s/%s", k_bsp_fixture, key);
    assert(written > 0 && (size_t)written < capacity);
}

static void write_fixture(const char *key, size_t bytes)
{
    char path[128];
    fixture_path(path, sizeof(path), key);
    FILE *file = fopen(path, "wb");
    assert(file != NULL);
    uint8_t block[1024] = {0};
    while (bytes > 0U) {
        const size_t count =
            bytes < sizeof(block) ? bytes : sizeof(block);
        assert(fwrite(block, 1U, count, file) == count);
        bytes -= count;
    }
    assert(fclose(file) == 0);
}

static void write_fixture_first_pixel(
    const char *key, uint16_t little_endian_pixel)
{
    char path[128];
    fixture_path(path, sizeof(path), key);
    FILE *file = fopen(path, "r+b");
    assert(file != NULL);
    const uint8_t bytes[2] = {
        (uint8_t)(little_endian_pixel & 0xFFU),
        (uint8_t)(little_endian_pixel >> 8U),
    };
    assert(fwrite(bytes, 1U, sizeof(bytes), file) == sizeof(bytes));
    assert(fclose(file) == 0);
}

static void remove_fixture(const char *key)
{
    char path[128];
    fixture_path(path, sizeof(path), key);
    (void)remove(path);
}

static void reset_bsp_fixture(void)
{
    (void)_mkdir(k_bsp_fixture);
    remove_fixture("wp_00000001.bin");
    remove_fixture("wp_00000002.bin");
    remove_fixture("wp_00000003.bin");
    memset(
        &(bsp_wallpaper_image_t){0}, 0,
        sizeof(bsp_wallpaper_image_t));
    s_bsp_alloc_bytes = 0U;
    s_bsp_alloc_count = 0U;
    s_bsp_free_count = 0U;
    s_bsp_fail_alloc = false;
}

static void assert_image_zeroed(
    const bsp_wallpaper_image_t *image)
{
    const bsp_wallpaper_image_t zero = {0};
    assert(memcmp(image, &zero, sizeof(zero)) == 0);
}

static void test_bsp_exact_load_and_idempotent_release(void)
{
    reset_bsp_fixture();
    write_fixture(
        "wp_00000001.bin", BSP_WALLPAPER_RGB565_BYTES);
    write_fixture_first_pixel("wp_00000001.bin", 0x1234U);
    bsp_wallpaper_image_t image = {0};
    assert(
        bsp_wallpaper_image_load_rgb565(
            "wp_00000001.bin", &image) == ESP_OK);
    assert(s_bsp_alloc_count == 1U);
    assert(s_bsp_alloc_bytes == BSP_WALLPAPER_RGB565_BYTES);
    assert(image.pixels != NULL);
    assert(image.bytes == BSP_WALLPAPER_RGB565_BYTES);
    assert(image.descriptor.reserved != 0U);
    assert(((const uint8_t *)image.pixels)[0] == 0x34U);
    assert(((const uint8_t *)image.pixels)[1] == 0x12U);

    bsp_wallpaper_image_release(&image);
    assert(s_bsp_free_count == 1U);
    assert_image_zeroed(&image);
    bsp_wallpaper_image_release(&image);
    assert(s_bsp_free_count == 1U);
    assert_image_zeroed(&image);
    remove_fixture("wp_00000001.bin");
}

static void test_bsp_missing_short_over_and_alloc_failure(void)
{
    reset_bsp_fixture();
    bsp_wallpaper_image_t image = {0};
    assert(
        bsp_wallpaper_image_load_rgb565(
            "wp_00000001.bin", &image) == ESP_ERR_NOT_FOUND);
    assert_image_zeroed(&image);

    write_fixture(
        "wp_00000001.bin", BSP_WALLPAPER_RGB565_BYTES - 1U);
    assert(
        bsp_wallpaper_image_load_rgb565(
            "wp_00000001.bin", &image) == ESP_FAIL);
    assert(s_bsp_alloc_count == 0U);
    assert_image_zeroed(&image);

    remove_fixture("wp_00000001.bin");
    write_fixture(
        "wp_00000001.bin", BSP_WALLPAPER_RGB565_BYTES + 1U);
    assert(
        bsp_wallpaper_image_load_rgb565(
            "wp_00000001.bin", &image) == ESP_FAIL);
    assert(s_bsp_alloc_count == 0U);
    assert_image_zeroed(&image);

    remove_fixture("wp_00000001.bin");
    write_fixture(
        "wp_00000001.bin", BSP_WALLPAPER_RGB565_BYTES);
    s_bsp_fail_alloc = true;
    assert(
        bsp_wallpaper_image_load_rgb565(
            "wp_00000001.bin", &image) == ESP_ERR_NO_MEM);
    assert(s_bsp_alloc_count == 1U);
    assert(s_bsp_free_count == 0U);
    assert_image_zeroed(&image);
    remove_fixture("wp_00000001.bin");
}

static void test_bsp_rejects_noncanonical_blob_keys(void)
{
    reset_bsp_fixture();
    static const char *const invalid[] = {
        "../wp_00000001.bin",
        "/wp_00000001.bin",
        "C:\\wp_00000001.bin",
        "wp_00000001.bin/extra",
        "wp_00000001.bin\\extra",
        "wp_0000001.bin",
        "wp_00000000.bin",
        "wp_00000001.BIN",
        "wp_\x1f" "0000001.bin",
        "wp_00000001.bin.extra",
    };
    bsp_wallpaper_image_t image = {0};
    for (size_t index = 0U;
         index < sizeof(invalid) / sizeof(invalid[0]);
         ++index) {
        assert(
            bsp_wallpaper_image_load_rgb565(
                invalid[index], &image) == ESP_ERR_INVALID_ARG);
        assert_image_zeroed(&image);
    }

    char nonterminated[BSP_WALLPAPER_BLOB_KEY_BYTES];
    memset(nonterminated, 'x', sizeof(nonterminated));
    assert(
        bsp_wallpaper_image_load_rgb565(
            nonterminated, &image) == ESP_ERR_INVALID_ARG);
    assert_image_zeroed(&image);

    char overlong[BSP_WALLPAPER_BLOB_KEY_BYTES + 2U];
    memset(overlong, '1', sizeof(overlong));
    memcpy(overlong, "wp_", 3U);
    overlong[sizeof(overlong) - 1U] = '\0';
    assert(
        bsp_wallpaper_image_load_rgb565(
            overlong, &image) == ESP_ERR_INVALID_ARG);
    assert_image_zeroed(&image);
}

int main(void)
{
    test_bsp_exact_load_and_idempotent_release();
    test_bsp_missing_short_over_and_alloc_failure();
    test_bsp_rejects_noncanonical_blob_keys();
    (void)_rmdir(k_bsp_fixture);
    puts(
        "EEBADGE_WALLPAPER_BSP_OK exact=434312 "
        "invalid=10 lifetime=idempotent");
    return 0;
}
