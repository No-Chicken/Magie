#ifdef WALLPAPER_BSP_HOST_TEST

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
    assert(((const uint8_t *)image.pixels)[0] == 0x12U);
    assert(((const uint8_t *)image.pixels)[1] == 0x34U);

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

#else

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_events.h"
#include "bsp_wallpaper_animation.h"
#include "bsp_wallpaper_image.h"
#include "codex_usage_controller.h"
#include "esp_timer.h"
#include "lv_lib_pm.h"
#include "pomodoro_animation.h"
#include "pomodoro_controller.h"
#include "task_wallpaper.h"
#include "ui_global_settings_bridge.h"
#include "ui_global_settings_sheet.h"
#include "ui_metrics.h"
#include "ui_wallpaper_rebind_modal.h"
#include "wallpaper_assets.h"
#include "wallpaper_controller.h"
#include "wallpaper_navigation_session_closer.h"
#include "wallpaper_view.h"
#include "weather_animation.h"
#include "weather_controller.h"
#include "weather_paper_assets.h"

void wallpaper_controller_test_seed_visit_token(uint64_t token);

_Static_assert(
    APP_UI_COMMAND_VERSION == 8U,
    "Navigation commands require command ABI version 8");
_Static_assert(
    APP_UI_MSG_VERSION == 12U,
    "Typed wallpaper navigation requires message ABI version 12");
_Static_assert(
    APP_UI_CMD_WALLPAPER_DELETE_REVEAL == APP_UI_CMD_POMODORO_RESET + 1,
    "Wallpaper delete commands must append after the existing ABI");
_Static_assert(
    APP_UI_CMD_WALLPAPER_DELETE ==
        APP_UI_CMD_WALLPAPER_DELETE_REVEAL + 3,
    "Wallpaper delete command phases must remain contiguous");
_Static_assert(
    APP_UI_WALLPAPER_ERROR_DELETE_FAILED == 0x8001,
    "Wallpaper delete failure must remain UI-local");
_Static_assert(
    APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE == 0x8002,
    "Wallpaper animation failure must remain UI-local");
_Static_assert(
    sizeof(((app_ui_command_payload_t *)0)->wallpaper_item.item_id) ==
        sizeof(uint32_t),
    "Wallpaper delete payload must carry a stable item ID");
_Static_assert(
    sizeof(((app_ui_wallpaper_state_t *)0)->delete_state) ==
        sizeof(uint8_t),
    "Wallpaper UI state must publish its delete phase");
_Static_assert(
    sizeof(((app_ui_wallpaper_carousel_state_t *)0)
               ->selected_visible_index) ==
        sizeof(uint16_t),
    "Wallpaper UI state must publish its committed focused index");
_Static_assert(
    sizeof(((app_ui_wallpaper_carousel_state_t *)0)
               ->transition_direction) ==
        sizeof(int8_t),
    "Wallpaper UI state must publish its transition direction");
_Static_assert(
    sizeof(((app_ui_wallpaper_carousel_state_t *)0)
               ->transition_active) ==
        sizeof(uint8_t),
    "Wallpaper UI state must publish its transition lifecycle");
_Static_assert(
    sizeof(task_wallpaper_ble_result_t) == 16U,
    "Wallpaper BLE result ABI must remain exact and value-only");
_Static_assert(
    offsetof(task_wallpaper_ble_result_t, lifecycle) == 0U,
    "Wallpaper BLE lifecycle offset must remain stable");
_Static_assert(
    offsetof(task_wallpaper_ble_result_t, status) == 1U,
    "Wallpaper BLE status offset must remain stable");
_Static_assert(
    offsetof(task_wallpaper_ble_result_t, error_code) == 2U,
    "Wallpaper BLE error offset must remain stable");
_Static_assert(
    offsetof(task_wallpaper_ble_result_t, passkey_text) == 4U,
    "Wallpaper BLE passkey offset must remain stable");
_Static_assert(
    offsetof(task_wallpaper_ble_result_t, rebind_error_code) == 12U,
    "Wallpaper rebind error must append to the BLE result");
_Static_assert(
    offsetof(task_wallpaper_ble_result_t, rebind_state) == 14U,
    "Wallpaper rebind state must append to the BLE result");
_Static_assert(
    offsetof(task_wallpaper_ble_result_t,
             rebind_seconds_remaining) == 15U,
    "Wallpaper rebind countdown must append to the BLE result");
#if 0 /* Task 7 replaced the page-window domain layout. */
_Static_assert(
    sizeof(wallpaper_state_t) == 380U,
    "Wallpaper domain state ABI must remain exact and value-only");
_Static_assert(offsetof(wallpaper_state_t, page) == 0U,
               "Wallpaper domain page offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, focused_item_id) == 4U,
               "Wallpaper domain focus ID offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, focused_visible_index) == 8U,
               "Wallpaper domain focus index offset must remain stable");
_Static_assert(
    offsetof(wallpaper_state_t, transition_target_visible_index) == 10U,
    "Wallpaper domain transition target offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, transition_direction) == 12U,
               "Wallpaper domain direction offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, transition_active) == 13U,
               "Wallpaper domain transition offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, delete_visible_index) == 14U,
               "Wallpaper domain delete index offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, delete_refresh_pending) == 16U,
               "Wallpaper domain delete refresh offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, transfer_received_bytes) == 20U,
               "Wallpaper domain received offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, transfer_total_bytes) == 24U,
               "Wallpaper domain total-byte offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, total_count) == 28U,
               "Wallpaper domain count offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, custom_capacity) == 30U,
               "Wallpaper domain capacity offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, page_offset) == 32U,
               "Wallpaper domain page-window offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, error_code) == 34U,
               "Wallpaper domain error offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, item_count) == 36U,
               "Wallpaper domain item-count offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, ble_lifecycle) == 37U,
               "Wallpaper domain lifecycle offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, ble_status) == 38U,
               "Wallpaper domain BLE status offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, passkey_text) == 39U,
               "Wallpaper domain passkey offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, items) == 48U,
               "Wallpaper domain items offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, hold_active) == 368U,
               "Wallpaper domain hold offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, hold_ready) == 369U,
               "Wallpaper domain hold-ready offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, hold_elapsed_ms) == 372U,
               "Wallpaper domain hold elapsed offset must remain stable");
_Static_assert(
    offsetof(wallpaper_state_t, rebind_error_code) == 376U,
    "Wallpaper domain rebind error must append after v9 fields");
_Static_assert(
    offsetof(wallpaper_state_t, rebind_state) == 378U,
    "Wallpaper domain rebind state must append after its error");
_Static_assert(
    offsetof(wallpaper_state_t, rebind_seconds_remaining) == 379U,
    "Wallpaper domain countdown must append after its state");
#endif
_Static_assert(sizeof(wallpaper_state_t) == 448U,
               "Wallpaper domain carousel ABI must remain value-only");
_Static_assert(offsetof(wallpaper_state_t, navigation) == 328U,
               "Wallpaper navigation state must append to the domain ABI");
_Static_assert(offsetof(wallpaper_state_t, page) == 0U,
               "Wallpaper domain page offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, carousel) == 4U,
               "Wallpaper domain carousel offset must remain stable");
_Static_assert(
    offsetof(wallpaper_state_t, delete_visible_index) == 288U,
    "Wallpaper domain delete index offset must remain stable");
_Static_assert(
    offsetof(wallpaper_state_t, transfer_received_bytes) == 292U,
    "Wallpaper domain transfer offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, custom_capacity) == 300U,
               "Wallpaper domain capacity offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, hold_elapsed_ms) == 316U,
               "Wallpaper domain hold offset must remain stable");

const lv_font_t eepaki_font_12 = {.line_height = 12U};
const lv_font_t eepaki_font_16 = {.line_height = 16U};
const lv_font_t eepaki_font_18 = {.line_height = 18U};
const lv_font_t eepaki_font_20 = {.line_height = 20U};
const lv_font_t eepaki_font_22 = {.line_height = 22U};
const lv_font_t eepaki_font_28 = {.line_height = 28U};
const lv_font_t eepaki_font_36 = {.line_height = 36U};
const lv_font_t eepaki_font_38 = {.line_height = 38U};
const lv_font_t eepaki_font_58 = {.line_height = 58U};

const lv_image_dsc_t wallpaper_asset_eepaki = {0};
const lv_image_dsc_t img_wallpaper_1 = {0};
const lv_image_dsc_t img_wallpaper_2 = {0};
const lv_image_dsc_t img_wallpaper_3 = {0};

const lv_image_dsc_t weather_paper_sun = {0};
const lv_image_dsc_t weather_paper_sun_integrated = {0};
const lv_image_dsc_t weather_paper_rays = {0};
const lv_image_dsc_t weather_paper_cloud_bright = {0};
const lv_image_dsc_t weather_paper_cloud_small = {0};
const lv_image_dsc_t weather_paper_cloud_overcast = {0};
const lv_image_dsc_t weather_paper_cloud_storm = {0};
const lv_image_dsc_t weather_paper_raindrop = {0};
const lv_image_dsc_t weather_paper_lightning = {0};
const lv_image_dsc_t weather_paper_snowflake = {0};
const lv_image_dsc_t weather_paper_fog_near = {0};
const lv_image_dsc_t weather_paper_fog_far = {0};
const lv_image_dsc_t weather_paper_dust = {0};
const lv_image_dsc_t weather_paper_error_cloud = {0};

static uint8_t s_wallpaper_fake_pixels[16];
static bool s_wallpaper_fake_active[16];
static size_t s_wallpaper_load_count;
static size_t s_wallpaper_release_count;
static size_t s_wallpaper_live_images;
static size_t s_wallpaper_peak_live_images;
static size_t s_wallpaper_observed_peak_live_images;
static size_t s_wallpaper_successful_allocations;
static size_t s_wallpaper_successful_frees;
static char s_wallpaper_loaded_key[BSP_WALLPAPER_BLOB_KEY_BYTES];
static char s_wallpaper_load_keys[128][BSP_WALLPAPER_BLOB_KEY_BYTES];
static size_t s_wallpaper_load_key_count;
static char s_wallpaper_fail_key[BSP_WALLPAPER_BLOB_KEY_BYTES];
static char s_wallpaper_second_fail_key[
    BSP_WALLPAPER_BLOB_KEY_BYTES];
static bool s_wallpaper_fail_all;
static size_t s_wallpaper_animation_cover_load_count;
struct bsp_wallpaper_animation_player {
    bool stopped;
    bool destroy_requested;
    bool freed;
};
static struct bsp_wallpaper_animation_player s_animation_player;
static size_t s_wallpaper_animation_start_count;
static size_t s_wallpaper_animation_release_frame_count;
static bool s_wallpaper_animation_frame_ready;
static uint32_t s_wallpaper_animation_frame_sequence;
static uint8_t s_wallpaper_animation_frame_slot;
static lv_image_dsc_t s_wallpaper_animation_frame_descriptors[2];
static uint32_t s_wallpaper_animation_generation;
static uint32_t s_wallpaper_animation_frame_generation;
static bool s_wallpaper_animation_frame_descriptor_null;
static size_t s_wallpaper_animation_borrows;
static bool s_wallpaper_animation_start_fails;
static bool s_wallpaper_animation_stopped_observable;
typedef enum {
    WALLPAPER_TERMINAL_NONE = 0,
    WALLPAPER_TERMINAL_READ,
    WALLPAPER_TERMINAL_CRC,
    WALLPAPER_TERMINAL_DECODE,
} wallpaper_terminal_failure_t;
static wallpaper_terminal_failure_t s_wallpaper_animation_terminal_failure;
static uint64_t s_wallpaper_animation_now_us;
static uint64_t s_wallpaper_animation_next_due_us;
static uint64_t s_wallpaper_animation_last_poll_us;
static size_t s_wallpaper_animation_destroy_count;
static size_t s_wallpaper_animation_free_count;

esp_err_t bsp_wallpaper_image_load_rgb565(
    const char *blob_key, bsp_wallpaper_image_t *image)
{
    assert(blob_key != NULL);
    assert(image != NULL);
    ++s_wallpaper_load_count;
    assert(s_wallpaper_load_key_count <
           sizeof(s_wallpaper_load_keys) /
               sizeof(s_wallpaper_load_keys[0]));
    (void)snprintf(
        s_wallpaper_load_keys[s_wallpaper_load_key_count++],
        BSP_WALLPAPER_BLOB_KEY_BYTES, "%s", blob_key);
    (void)snprintf(
        s_wallpaper_loaded_key, sizeof(s_wallpaper_loaded_key),
        "%s", blob_key);
    if (s_wallpaper_fail_all ||
        (s_wallpaper_fail_key[0] != '\0' &&
         strcmp(blob_key, s_wallpaper_fail_key) == 0) ||
        (s_wallpaper_second_fail_key[0] != '\0' &&
         strcmp(blob_key, s_wallpaper_second_fail_key) == 0)) {
        memset(image, 0, sizeof(*image));
        return ESP_ERR_NOT_FOUND;
    }
    size_t slot = sizeof(s_wallpaper_fake_pixels);
    for (size_t index = 0U;
         index < sizeof(s_wallpaper_fake_pixels); ++index) {
        if (!s_wallpaper_fake_active[index]) {
            slot = index;
            break;
        }
    }
    assert(slot < sizeof(s_wallpaper_fake_pixels));
    s_wallpaper_fake_active[slot] = true;
    image->pixels = &s_wallpaper_fake_pixels[slot];
    image->bytes = BSP_WALLPAPER_RGB565_BYTES;
    image->descriptor.reserved = 1U;
    ++s_wallpaper_live_images;
    ++s_wallpaper_successful_allocations;
    if (s_wallpaper_live_images > s_wallpaper_peak_live_images) {
        s_wallpaper_peak_live_images = s_wallpaper_live_images;
    }
    if (s_wallpaper_live_images >
        s_wallpaper_observed_peak_live_images) {
        s_wallpaper_observed_peak_live_images =
            s_wallpaper_live_images;
    }
    return ESP_OK;
}

void bsp_wallpaper_image_release(bsp_wallpaper_image_t *image)
{
    assert(image != NULL);
    if (image->pixels != NULL) {
        assert(s_wallpaper_live_images > 0U);
        const ptrdiff_t slot =
            (uint8_t *)image->pixels - s_wallpaper_fake_pixels;
        assert(slot >= 0);
        assert((size_t)slot < sizeof(s_wallpaper_fake_pixels));
        assert(s_wallpaper_fake_active[slot]);
        s_wallpaper_fake_active[slot] = false;
        --s_wallpaper_live_images;
        ++s_wallpaper_release_count;
        ++s_wallpaper_successful_frees;
    }
    memset(image, 0, sizeof(*image));
}

esp_err_t bsp_wallpaper_animation_cover_load(
    const char *blob_key, bsp_wallpaper_image_t *cover)
{
    ++s_wallpaper_animation_cover_load_count;
    return bsp_wallpaper_image_load_rgb565(blob_key, cover);
}

esp_err_t bsp_wallpaper_animation_start(
    const char *blob_key, uint32_t generation,
    bsp_wallpaper_animation_player_t **player)
{
    assert(blob_key != NULL);
    assert(generation != 0U);
    assert(player != NULL);
    ++s_wallpaper_animation_start_count;
    if (s_wallpaper_animation_start_fails) {
        *player = NULL;
        return ESP_FAIL;
    }
    s_animation_player = (struct bsp_wallpaper_animation_player){0};
    s_wallpaper_animation_generation = generation;
    *player = &s_animation_player;
    return ESP_OK;
}

bool bsp_wallpaper_animation_poll_frame(
    bsp_wallpaper_animation_player_t *player, uint64_t now_us,
    bsp_wallpaper_animation_frame_t *frame)
{
    assert(player == &s_animation_player);
    assert(!s_animation_player.freed);
    s_wallpaper_animation_last_poll_us = now_us;
    if (!s_wallpaper_animation_frame_ready || frame == NULL ||
        now_us < s_wallpaper_animation_next_due_us) {
        return false;
    }
    *frame = (bsp_wallpaper_animation_frame_t){
        .descriptor = s_wallpaper_animation_frame_descriptor_null
                          ? NULL
                          : &s_wallpaper_animation_frame_descriptors[
                                s_wallpaper_animation_frame_sequence % 2U],
        .generation = s_wallpaper_animation_frame_generation != 0U
                          ? s_wallpaper_animation_frame_generation
                          : s_wallpaper_animation_generation,
        .sequence = s_wallpaper_animation_frame_sequence,
        .slot = s_wallpaper_animation_frame_slot,
    };
    ++s_wallpaper_animation_borrows;
    s_wallpaper_animation_next_due_us = now_us + 1000U;
    s_wallpaper_animation_frame_ready = false;
    return true;
}

void bsp_wallpaper_animation_release_frame(
    bsp_wallpaper_animation_player_t *player,
    uint8_t slot, uint32_t sequence)
{
    assert(player == &s_animation_player);
    assert(slot < 3U);
    assert(sequence != 0U);
    ++s_wallpaper_animation_release_frame_count;
    assert(s_wallpaper_animation_borrows > 0U);
    --s_wallpaper_animation_borrows;
    if (s_animation_player.destroy_requested &&
        s_wallpaper_animation_borrows == 0U) {
        s_animation_player.freed = true;
        ++s_wallpaper_animation_free_count;
    }
}

void bsp_wallpaper_animation_request_stop(
    bsp_wallpaper_animation_player_t *player)
{
    assert(player == &s_animation_player);
    s_animation_player.stopped = true;
}

bool bsp_wallpaper_animation_take_stopped(
    bsp_wallpaper_animation_player_t *player,
    bsp_wallpaper_animation_diagnostics_t *diagnostics)
{
    assert(player == &s_animation_player);
    if (diagnostics != NULL) {
        *diagnostics = (bsp_wallpaper_animation_diagnostics_t){0};
        if (s_wallpaper_animation_terminal_failure ==
            WALLPAPER_TERMINAL_READ) {
            diagnostics->read_failures = 1U;
        } else if (s_wallpaper_animation_terminal_failure ==
                   WALLPAPER_TERMINAL_CRC) {
            diagnostics->crc_failures = 1U;
        } else if (s_wallpaper_animation_terminal_failure ==
                   WALLPAPER_TERMINAL_DECODE) {
            diagnostics->decode_failures = 1U;
        }
    }
    return s_animation_player.stopped &&
           s_wallpaper_animation_stopped_observable;
}

void bsp_wallpaper_animation_destroy(
    bsp_wallpaper_animation_player_t *player)
{
    assert(player == &s_animation_player);
    assert(!s_animation_player.destroy_requested);
    s_animation_player.destroy_requested = true;
    ++s_wallpaper_animation_destroy_count;
    if (s_wallpaper_animation_borrows == 0U) {
        s_animation_player.freed = true;
        ++s_wallpaper_animation_free_count;
    }
}

static uint32_t s_command_counts[APP_UI_CMD_COUNT];
static app_ui_command_t s_command_log[128];
static size_t s_command_log_count;
static app_ui_command_t s_navigation_lane[8];
static uint8_t s_navigation_head, s_navigation_count;
static app_ui_wallpaper_navigation_command_t s_navigation_commit_log[128];
static uint8_t s_navigation_commit_log_count;
static uint32_t s_weather_animation_start_count;
static uint32_t s_pop_exit_count;
static uint32_t s_root_exit_count;
static esp_err_t s_pop_exit_result = ESP_OK;
static esp_err_t s_root_exit_result = ESP_OK;
static esp_err_t s_command_post_result = ESP_OK;
static bool s_pm_transition_active;
static uint8_t s_catalog_post_failures_remaining;

esp_err_t app_ui_command_post(const app_ui_command_t *command)
{
    assert(command != NULL);
    assert(command->type > APP_UI_CMD_NONE);
    assert(command->type < APP_UI_CMD_COUNT);
    ++s_command_counts[command->type];
    assert(s_command_log_count <
           sizeof(s_command_log) / sizeof(s_command_log[0]));
    s_command_log[s_command_log_count++] = *command;
    if (command->type == APP_UI_CMD_WALLPAPER_CATALOG_REQUEST &&
        s_catalog_post_failures_remaining > 0U) {
        --s_catalog_post_failures_remaining;
        return ESP_FAIL;
    }
    return s_command_post_result;
}

esp_err_t lv_lib_pm_pop_ex(lv_lib_pm_transition_t transition)
{
    assert(transition == LV_LIB_PM_TRANSITION_RIGHT);
    ++s_pop_exit_count;
    return s_pop_exit_result;
}

esp_err_t lv_lib_pm_push_ex(
    const char *name, lv_lib_pm_transition_t transition)
{
    assert(name != NULL);
    assert(strcmp(name, "launcher") == 0);
    assert(transition == LV_LIB_PM_TRANSITION_UP);
    return ESP_OK;
}

esp_err_t lv_lib_pm_goto_root_ex(
    const char *name, lv_lib_pm_transition_t transition)
{
    assert(name != NULL);
    assert(strcmp(name, "launcher") == 0);
    assert(transition == LV_LIB_PM_TRANSITION_RIGHT);
    ++s_root_exit_count;
    return s_root_exit_result;
}

bool lv_lib_pm_transition_active(void)
{
    return s_pm_transition_active;
}

void weather_animation_start(
    const weather_animation_targets_t *targets, uint8_t condition)
{
    (void)targets;
    (void)condition;
    ++s_weather_animation_start_count;
}

void weather_animation_stop(
    const weather_animation_targets_t *targets)
{
    (void)targets;
}

void pomodoro_animation_progress(lv_obj_t *arc, int32_t value)
{
    lv_arc_set_value(arc, value);
}

void pomodoro_animation_stop(lv_obj_t *arc)
{
    (void)arc;
}

void codex_usage_animation_arc(lv_obj_t *arc, int32_t percent)
{
    lv_arc_set_value(arc, percent);
}

static void reset_command_counts(void)
{
    if (!wallpaper_controller_visit_active()) {
        wallpaper_navigation_session_closer_init();
    }
    memset(s_command_counts, 0, sizeof(s_command_counts));
    memset(s_command_log, 0, sizeof(s_command_log));
    memset(s_navigation_lane, 0, sizeof(s_navigation_lane));
    memset(s_navigation_commit_log, 0, sizeof(s_navigation_commit_log));
    s_command_log_count = 0U;
    s_navigation_head = s_navigation_count = 0U;
    s_navigation_commit_log_count = 0U;
    s_command_post_result = ESP_OK;
    s_catalog_post_failures_remaining = 0U;
}

static void reset_exit_navigation_fake(void)
{
    s_pop_exit_count = 0U;
    s_root_exit_count = 0U;
    s_pop_exit_result = ESP_OK;
    s_root_exit_result = ESP_OK;
}

static void release_wallpaper_runtime_for_test(void)
{
    wallpaper_runtime_t *runtime = wallpaper_runtime_shared();
    if (runtime->initialized) {
        wallpaper_runtime_deinit(runtime);
    }
}

static void reset_wallpaper_image_fake(void)
{
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
    for (size_t index = 0U;
         index < sizeof(s_wallpaper_fake_active); ++index) {
        assert(!s_wallpaper_fake_active[index]);
    }
    s_wallpaper_load_count = 0U;
    s_wallpaper_release_count = 0U;
    s_wallpaper_peak_live_images = 0U;
    memset(s_wallpaper_loaded_key, 0, sizeof(s_wallpaper_loaded_key));
    memset(s_wallpaper_load_keys, 0, sizeof(s_wallpaper_load_keys));
    s_wallpaper_load_key_count = 0U;
    memset(s_wallpaper_fail_key, 0, sizeof(s_wallpaper_fail_key));
    memset(
        s_wallpaper_second_fail_key, 0,
        sizeof(s_wallpaper_second_fail_key));
    s_wallpaper_fail_all = false;
    s_wallpaper_animation_cover_load_count = 0U;
    s_wallpaper_animation_start_count = 0U;
    s_wallpaper_animation_release_frame_count = 0U;
    s_wallpaper_animation_frame_ready = false;
    s_wallpaper_animation_frame_sequence = 0U;
    s_wallpaper_animation_frame_slot = 0U;
    s_wallpaper_animation_generation = 0U;
    s_wallpaper_animation_frame_generation = 0U;
    s_wallpaper_animation_frame_descriptor_null = false;
    s_wallpaper_animation_borrows = 0U;
    s_wallpaper_animation_start_fails = false;
    s_wallpaper_animation_stopped_observable = true;
    s_wallpaper_animation_terminal_failure = WALLPAPER_TERMINAL_NONE;
    s_wallpaper_animation_now_us = 0U;
    s_wallpaper_animation_next_due_us = 0U;
    s_wallpaper_animation_last_poll_us = 0U;
    s_animation_player = (struct bsp_wallpaper_animation_player){0};
    s_wallpaper_animation_destroy_count = 0U;
    s_wallpaper_animation_free_count = 0U;
}

uint64_t wallpaper_runtime_host_now_us(void)
{
    return s_wallpaper_animation_now_us;
}

static void assert_hold_lifecycle_once(lv_obj_t *face)
{
    assert(face != NULL);
    assert(fake_lvgl_event_count(face, LV_EVENT_PRESSED) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_RELEASED) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_PRESS_LOST) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_INDEV_RESET) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_CANCEL) == 1U);
    reset_command_counts();
    fake_lvgl_set_point(200, 200);
    assert(lv_obj_send_event(face, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_BEGIN] == 1U);
    assert(lv_obj_send_event(face, LV_EVENT_RELEASED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_RELEASE] == 1U);

    reset_command_counts();
    fake_lvgl_set_point(200, 200);
    assert(lv_obj_send_event(face, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_BEGIN] == 1U);
    assert(lv_obj_send_event(face, LV_EVENT_CANCEL, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_CANCEL] == 1U);
}

static app_ui_msg_t wallpaper_carousel_message(
    uint32_t selected_item_id, uint16_t focused_index,
    uint16_t total_count)
{
    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    message.payload.wallpaper.page = 1U;
    app_ui_wallpaper_carousel_state_t *carousel =
        &message.payload.wallpaper.carousel;
    carousel->catalog_revision = 1U;
    wallpaper_controller_navigation_snapshot_t navigation = {0};
    assert(wallpaper_controller_navigation_snapshot(&navigation));
    message.payload.wallpaper.navigation.active_session_epoch =
        navigation.active_session_epoch;
    message.payload.wallpaper.navigation.selection =
        (app_ui_wallpaper_committed_selection_t){
            .item_id = selected_item_id,
            .catalog_revision = 1U,
            .visible_index = focused_index,
            .generation = 1U,
            .reason = APP_UI_WALLPAPER_SELECTION_INITIAL,
        };
    if (total_count == 0U) {
        carousel->selected_visible_index = UINT16_MAX;
        carousel->transition_target_visible_index = UINT16_MAX;
        return message;
    }
    focused_index = (uint16_t)(focused_index % total_count);
    carousel->total_count = total_count;
    carousel->selected_item_id = selected_item_id;
    carousel->selected_visible_index = focused_index;
    carousel->transition_target_item_id = selected_item_id;
    carousel->transition_target_visible_index = focused_index;
    const uint16_t indices[3] = {
        (uint16_t)((focused_index + total_count - 1U) % total_count),
        focused_index,
        (uint16_t)((focused_index + 1U) % total_count),
    };
    app_ui_wallpaper_slot_t *slots[3] = {
        &carousel->previous, &carousel->current, &carousel->next};
    for (uint8_t index = 0U; index < 3U; ++index) {
        const uint32_t item_id = indices[index] == focused_index
            ? selected_item_id : 100U + indices[index];
        slots[index]->valid = 1U;
        slots[index]->visible_index = indices[index];
        slots[index]->item = (app_ui_wallpaper_item_t){
            .item_id = item_id,
            .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
            .available = 1U,
            .media_kind = APP_UI_WALLPAPER_MEDIA_STATIC,
            .frame_count = 1U,
            .byte_length = BSP_WALLPAPER_RGB565_BYTES,
        };
        (void)snprintf(slots[index]->item.name,
                       sizeof(slots[index]->item.name),
                       "Custom %u", (unsigned)(indices[index] + 1U));
        (void)snprintf(slots[index]->item.blob_key,
                       sizeof(slots[index]->item.blob_key),
                       "wp_%08u.bin", (unsigned)(indices[index] + 1U));
    }
    return message;
}

static task_wallpaper_worker_result_t normalized_fixture_result(
    const task_wallpaper_worker_command_t *request,
    const app_ui_msg_t *message)
{
    const app_ui_wallpaper_carousel_state_t *c =
        &message->payload.wallpaper.carousel;
    task_wallpaper_worker_result_t result = {
        .catalog_epoch = request->catalog_epoch,
        .type = TASK_WALLPAPER_RESULT_CATALOG,
        .payload.normalized_projection = {
            .worker_request_sequence = request->request_sequence,
            .projection_generation = request->projection_generation,
            .validated_catalog_revision = c->catalog_revision,
            .requested_item_id = request->item_id,
            .selected_item_id = c->current.item.item_id,
            .requested_former_visible_index = request->selected_visible_index,
            .selected_visible_index = c->current.visible_index,
            .replacement_visible_index = UINT16_MAX,
            .total_count = c->total_count,
            .custom_capacity = 8U,
            .normalization_reason =
                c->current.item.item_id == request->item_id
                    ? TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM
                    : request->selected_visible_index < c->total_count
                          ? TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX
                          : TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX,
            .previous = c->previous, .current = c->current, .next = c->next,
        },
    };
    if (result.payload.normalized_projection.normalization_reason !=
        TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM) {
        result.payload.normalized_projection.replacement_item_id =
            c->current.item.item_id;
        result.payload.normalized_projection.replacement_visible_index =
            c->current.visible_index;
    }
    return result;
}

static app_ui_wallpaper_slot_t *wallpaper_test_slot_at(
    app_ui_msg_t *message, uint16_t visible_index)
{
    app_ui_wallpaper_carousel_state_t *carousel =
        &message->payload.wallpaper.carousel;
    app_ui_wallpaper_slot_t *slots[] = {
        &carousel->previous, &carousel->current, &carousel->next};
    for (size_t index = 0U; index < 3U; ++index) {
        if (slots[index]->valid != 0U &&
            slots[index]->visible_index == visible_index) {
            return slots[index];
        }
    }
    return NULL;
}

static app_ui_wallpaper_item_t *wallpaper_test_item_at(
    app_ui_msg_t *message, uint16_t visible_index)
{
    app_ui_wallpaper_slot_t *slot =
        wallpaper_test_slot_at(message, visible_index);
    assert(slot != NULL);
    return &slot->item;
}

static void wallpaper_test_clear_carousel(app_ui_msg_t *message)
{
    app_ui_wallpaper_carousel_state_t *carousel =
        &message->payload.wallpaper.carousel;
    memset(&carousel->previous, 0,
           sizeof(carousel->previous) + sizeof(carousel->current) +
               sizeof(carousel->next));
    carousel->selected_item_id = 0U;
    carousel->selected_visible_index = UINT16_MAX;
    carousel->total_count = 0U;
    carousel->transition_target_item_id = 0U;
    carousel->transition_target_visible_index = UINT16_MAX;
    carousel->transition_direction = 0;
    carousel->transition_active = 0U;
}

static app_ui_msg_t wallpaper_full_cache_message(
    uint32_t selected_item_id, uint8_t custom_count)
{
    assert(custom_count <= 3U);
    const uint16_t total_count = (uint16_t)(custom_count + 1U);
    uint16_t selected_index = 0U;
    if (selected_item_id >= 20U &&
        selected_item_id < 20U + custom_count) {
        selected_index = (uint16_t)(selected_item_id - 19U);
    }
    app_ui_msg_t message = wallpaper_carousel_message(
        selected_item_id, selected_index, total_count);
    app_ui_wallpaper_slot_t *slots[] = {
        &message.payload.wallpaper.carousel.previous,
        &message.payload.wallpaper.carousel.current,
        &message.payload.wallpaper.carousel.next,
    };
    for (size_t slot_index = 0U; slot_index < 3U; ++slot_index) {
        if (slots[slot_index]->valid == 0U ||
            slots[slot_index]->visible_index != 0U) {
            continue;
        }
        app_ui_wallpaper_item_t *builtin = &slots[slot_index]->item;
        builtin->item_id = 10U;
        builtin->kind = APP_UI_WALLPAPER_ITEM_BUILT_IN;
        builtin->available = 1U;
        (void)snprintf(
            builtin->name, sizeof(builtin->name), "%s", "EEPaki");
        (void)snprintf(builtin->blob_key, sizeof(builtin->blob_key),
                       "%s", "builtin/eepaki");
    }
    for (uint8_t index = 0U; index < custom_count; ++index) {
        for (size_t slot_index = 0U; slot_index < 3U;
             ++slot_index) {
            app_ui_wallpaper_slot_t *slot = slots[slot_index];
            if (slot->valid == 0U ||
                slot->visible_index != (uint16_t)(index + 1U)) {
                continue;
            }
            app_ui_wallpaper_item_t *item = &slot->item;
            item->item_id = 20U + index;
            item->kind = APP_UI_WALLPAPER_ITEM_CUSTOM;
            item->available = 1U;
            (void)snprintf(
                item->name, sizeof(item->name),
                "Custom %u", (unsigned)(index + 1U));
            (void)snprintf(
                item->blob_key, sizeof(item->blob_key),
                "wp_%08u.bin", (unsigned)(index + 1U));
        }
    }
    return message;
}

static lv_obj_t *wallpaper_target(lv_obj_t *face)
{
    lv_obj_t *target = fake_lvgl_child_at(face, 0U);
    assert(target != NULL);
    return target;
}

static lv_obj_t *wallpaper_current_visual(lv_obj_t *target)
{
    lv_obj_t *image = fake_lvgl_child_at(target, 0U);
    assert(image != NULL);
    return image;
}

static lv_obj_t *wallpaper_neighbor_visual(lv_obj_t *target)
{
    lv_obj_t *image = fake_lvgl_child_at(target, 1U);
    assert(image != NULL);
    return image;
}

static lv_obj_t *wallpaper_frame_visual(lv_obj_t *target)
{
    lv_obj_t *image = fake_lvgl_child_at(target, 2U);
    assert(image != NULL);
    return image;
}

static void wallpaper_press(
    lv_obj_t *target, int32_t x, int32_t y)
{
    fake_lvgl_set_point(x, y);
    assert(lv_obj_send_event(
               target, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
}

static void wallpaper_move(
    lv_obj_t *target, int32_t x, int32_t y)
{
    fake_lvgl_set_point(x, y);
    assert(lv_obj_send_event(
               target, LV_EVENT_PRESSING, NULL) == LV_RESULT_OK);
}

static void wallpaper_release(
    lv_obj_t *target, int32_t x, int32_t y)
{
    fake_lvgl_set_point(x, y);
    assert(lv_obj_send_event(
               target, LV_EVENT_RELEASED, NULL) == LV_RESULT_OK);
}

static void wallpaper_finish_cache_warm(void)
{
    fake_lvgl_drain_async();
    for (uint8_t frame = 0U; frame < 3U; ++frame) {
        if (fake_lvgl_live_timer_count() == 0U) {
            break;
        }
        fake_lvgl_fire_timers();
    }
}

static void build_and_enter_wallpaper_controller(lv_obj_t *screen)
{
    assert(screen != NULL);
    wallpaper_controller_build(screen);
    wallpaper_controller_enter();
    assert(wallpaper_controller_visit_active());
}

static void test_wallpaper_non_top_down_owns_delete(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(100U, 0U, 3U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    assert(surface != NULL);
    const int32_t top_edge = ui_metrics_top_edge();

    reset_command_counts();
    wallpaper_press(surface->root, 180, top_edge);
    wallpaper_move(surface->root, 180, top_edge + 72);
    assert(!ui_global_settings_sheet_visible());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    wallpaper_release(surface->root, 180, top_edge + 72);
    fake_lvgl_finish_animations();

    reset_command_counts();
    wallpaper_press(surface->root, 180, 150);
    wallpaper_move(surface->root, 192, 162);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_NEXT_PAGE] +
           s_command_counts[APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 0U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static size_t wallpaper_delete_carousel_command_count(void)
{
    return s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] +
           s_command_counts[APP_UI_CMD_WALLPAPER_NEXT_PAGE] +
           s_command_counts[APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] +
           s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_REVEAL] +
           s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_ARM] +
           s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE] +
           s_command_counts[APP_UI_CMD_WALLPAPER_DELETE];
}

static app_ui_msg_t armed_rebind_state(app_ui_msg_t state, uint32_t sequence)
{
    state.sequence = sequence;
    state.payload.wallpaper.rebind_state =
        APP_UI_WALLPAPER_REBIND_ARMED;
    state.payload.wallpaper.rebind_seconds_remaining = 30U;
    (void)snprintf(
        state.payload.wallpaper.passkey_text,
        sizeof(state.payload.wallpaper.passkey_text), "%s", "123456");
    return state;
}

static void test_rebind_modal_settles_admitted_horizontal_move(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(100U, 0U, 3U);
    state.sequence = 600U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 200, 200);
    wallpaper_move(surface->root, 120, 200);
    assert(wallpaper_view_interaction_active());
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);

    app_ui_msg_t modal = armed_rebind_state(state, 601U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!wallpaper_view_interaction_active());
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 0U);
    const size_t after_cancel = wallpaper_delete_carousel_command_count();

    wallpaper_release(surface->root, 120, 200);
    fake_lvgl_finish_animations();
    assert(wallpaper_delete_carousel_command_count() == after_cancel);
    app_ui_msg_t settled = armed_rebind_state(state, 602U);
    settled.payload.wallpaper.carousel.transition_active = 0U;
    wallpaper_controller_state(&settled);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    assert(!wallpaper_view_interaction_active());
    ui_wallpaper_rebind_modal_state(&settled);
    assert(ui_wallpaper_rebind_modal_visible());

    const size_t before_late = wallpaper_delete_carousel_command_count();
    app_ui_msg_t late = settled;
    late.sequence = 601U;
    late.payload.wallpaper.carousel.transition_active = 1U;
    wallpaper_controller_state(&late);
    wallpaper_release(surface->root, 120, 200);
    assert(wallpaper_delete_carousel_command_count() == before_late);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    ui_wallpaper_rebind_modal_reset();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_rebind_modal_closes_admitted_delete_reveal(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(200U, 0U, 3U);
    state.sequence = 700U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 180, 200);
    wallpaper_move(surface->root, 180, 272);
    assert(wallpaper_view_interaction_active());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);

    app_ui_msg_t modal = armed_rebind_state(state, 701U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!wallpaper_view_interaction_active());
    assert(!wallpaper_view_delete_revealed());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
    const size_t after_close = wallpaper_delete_carousel_command_count();
    wallpaper_release(surface->root, 180, 272);
    assert(wallpaper_delete_carousel_command_count() == after_close);

    app_ui_msg_t closed = armed_rebind_state(state, 702U);
    closed.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_CLOSED;
    wallpaper_controller_state(&closed);
    ui_wallpaper_rebind_modal_state(&closed);
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!wallpaper_view_interaction_active());
    assert(!wallpaper_view_delete_revealed());
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);

    const size_t before_late = wallpaper_delete_carousel_command_count();
    app_ui_msg_t late = closed;
    late.sequence = 701U;
    late.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    wallpaper_controller_state(&late);
    wallpaper_release(surface->root, 180, 272);
    assert(wallpaper_delete_carousel_command_count() == before_late);
    ui_wallpaper_rebind_modal_reset();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_rebind_modal_closes_authoritatively_open_delete(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(300U, 0U, 3U);
    state.sequence = 800U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 180, 150);
    wallpaper_move(surface->root, 180, 222);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);

    app_ui_msg_t revealed = state;
    revealed.sequence = 801U;
    revealed.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    wallpaper_controller_state(&revealed);
    wallpaper_release(surface->root, 180, 222);
    fake_lvgl_finish_animations();
    assert(!wallpaper_view_interaction_active());
    assert(wallpaper_view_delete_revealed());

    app_ui_msg_t modal = armed_rebind_state(revealed, 802U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!wallpaper_view_interaction_active());
    assert(!wallpaper_view_delete_revealed());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);

    app_ui_msg_t closed = modal;
    closed.sequence = 803U;
    closed.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_CLOSED;
    wallpaper_controller_state(&closed);
    ui_wallpaper_rebind_modal_state(&closed);
    assert(ui_wallpaper_rebind_modal_visible());
    const size_t before_late = wallpaper_delete_carousel_command_count();
    wallpaper_release(surface->root, 180, 222);
    assert(wallpaper_delete_carousel_command_count() == before_late);

    ui_wallpaper_rebind_modal_reset();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_rebind_modal_closes_admitted_reveal_after_reverse_drag(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(350U, 0U, 3U);
    state.sequence = 2000U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    assert(surface != NULL);
    reset_command_counts();

    wallpaper_press(surface->root, 180, 150);
    wallpaper_move(surface->root, 180, 222);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    app_ui_msg_t revealed = state;
    revealed.sequence = 2001U;
    revealed.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    wallpaper_controller_state(&revealed);
    wallpaper_move(surface->root, 180, 200);
    assert(wallpaper_view_interaction_active());
    assert(!wallpaper_view_delete_revealed());

    s_command_post_result = ESP_FAIL;
    app_ui_msg_t modal = armed_rebind_state(revealed, 2002U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!wallpaper_view_interaction_active());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);

    const size_t after_preemption =
        wallpaper_delete_carousel_command_count();
    wallpaper_release(surface->root, 180, 200);
    assert(wallpaper_delete_carousel_command_count() == after_preemption);

    app_ui_msg_t late_revealed = armed_rebind_state(revealed, 2003U);
    wallpaper_controller_state(&late_revealed);
    ui_wallpaper_rebind_modal_state(&late_revealed);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);

    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 2U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);
    s_command_post_result = ESP_OK;
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 3U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(!ui_wallpaper_rebind_modal_visible());

    app_ui_msg_t equal_closed = late_revealed;
    equal_closed.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_CLOSED;
    wallpaper_controller_state(&equal_closed);
    ui_wallpaper_rebind_modal_state(&equal_closed);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 3U);

    app_ui_msg_t newer_closed = equal_closed;
    newer_closed.sequence = 2004U;
    wallpaper_controller_state(&newer_closed);
    ui_wallpaper_rebind_modal_state(&newer_closed);
    assert(ui_wallpaper_rebind_modal_visible());
    const size_t after_closed = wallpaper_delete_carousel_command_count();

    wallpaper_controller_state(&late_revealed);
    ui_wallpaper_rebind_modal_state(&late_revealed);
    wallpaper_release(surface->root, 180, 200);
    assert(wallpaper_delete_carousel_command_count() == after_closed);
    assert(ui_wallpaper_rebind_modal_visible());

    ui_wallpaper_rebind_modal_reset();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static lv_obj_t *modal_settings_sensor(void)
{
    assert(ui_global_settings_sheet_init(
        ui_global_settings_bridge_callbacks()));
    lv_obj_t *const sensor = ui_global_settings_sheet_sensor();
    assert(sensor != NULL);
    return sensor;
}

static bool modal_settings_blocked(const lv_obj_t *sensor)
{
    return sensor != NULL &&
           (fake_lvgl_flags(sensor) & LV_OBJ_FLAG_HIDDEN) != 0U;
}

static void finish_rebind_settlement_test(
    lv_obj_t *screen)
{
    ui_wallpaper_rebind_modal_reset();
    ui_global_settings_sheet_deinit();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_rebind_move_cancel_retries_then_waits_for_idle(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(400U, 0U, 3U);
    state.sequence = 900U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *const sensor = modal_settings_sensor();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 200, 200);
    wallpaper_move(surface->root, 120, 200);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_MOVE_PENDING);

    s_command_post_result = ESP_FAIL;
    app_ui_msg_t modal = armed_rebind_state(state, 901U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(modal_settings_blocked(sensor));
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);

    s_command_post_result = ESP_OK;
    fake_lvgl_fire_timers();
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 2U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_CANCEL_POSTED);
    assert(!ui_wallpaper_rebind_modal_visible());

    app_ui_msg_t settled = armed_rebind_state(state, 902U);
    settled.payload.wallpaper.carousel.transition_active = 0U;
    wallpaper_controller_state(&settled);
    ui_wallpaper_rebind_modal_state(&settled);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    assert(ui_wallpaper_rebind_modal_visible());
    finish_rebind_settlement_test(screen);
}

static void test_rebind_move_retry_preserves_select_posted(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(410U, 0U, 3U);
    state.sequence = 920U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    (void)modal_settings_sensor();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 200, 200);
    wallpaper_move(surface->root, 120, 200);

    s_command_post_result = ESP_FAIL;
    app_ui_msg_t modal = armed_rebind_state(state, 921U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);

    s_command_post_result = ESP_OK;
    app_ui_msg_t transition = armed_rebind_state(state, 922U);
    transition.payload.wallpaper.carousel.transition_active = 1U;
    transition.payload.wallpaper.carousel.transition_direction = 1;
    transition.payload.wallpaper.carousel.transition_target_item_id = 101U;
    transition.payload.wallpaper.carousel.transition_target_visible_index =
        1U;
    wallpaper_controller_state(&transition);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_SELECT_POSTED);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 2U);
    assert(fake_lvgl_live_timer_count() == 0U);
    ui_wallpaper_rebind_modal_state(&transition);
    assert(!ui_wallpaper_rebind_modal_visible());

    const uint32_t select_count =
        s_command_counts[APP_UI_CMD_WALLPAPER_SELECT];
    fake_lvgl_fire_timers();
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] ==
           select_count);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_SELECT_POSTED);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(!ui_wallpaper_rebind_modal_visible());

    app_ui_msg_t idle = armed_rebind_state(state, 923U);
    wallpaper_controller_state(&idle);
    ui_wallpaper_rebind_modal_state(&idle);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] ==
           select_count);
    assert(ui_wallpaper_rebind_modal_visible());
    finish_rebind_settlement_test(screen);
}

static void test_rebind_move_retry_accepts_authoritative_idle(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(420U, 0U, 3U);
    state.sequence = 940U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    (void)modal_settings_sensor();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 200, 200);
    wallpaper_move(surface->root, 120, 200);

    s_command_post_result = ESP_FAIL;
    app_ui_msg_t modal = armed_rebind_state(state, 941U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);

    s_command_post_result = ESP_OK;
    app_ui_msg_t authoritative_idle = armed_rebind_state(state, 942U);
    authoritative_idle.payload.wallpaper.carousel.previous =
        state.payload.wallpaper.carousel.current;
    authoritative_idle.payload.wallpaper.carousel.current =
        state.payload.wallpaper.carousel.next;
    authoritative_idle.payload.wallpaper.carousel.next =
        state.payload.wallpaper.carousel.previous;
    authoritative_idle.payload.wallpaper.carousel.selected_item_id = 101U;
    authoritative_idle.payload.wallpaper.carousel.selected_visible_index =
        1U;
    authoritative_idle.payload.wallpaper.carousel.transition_target_item_id =
        101U;
    authoritative_idle.payload.wallpaper.carousel
        .transition_target_visible_index = 1U;
    wallpaper_controller_state(&authoritative_idle);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(fake_lvgl_live_timer_count() == 0U);
    ui_wallpaper_rebind_modal_state(&authoritative_idle);
    assert(ui_wallpaper_rebind_modal_visible());

    const uint32_t select_count =
        s_command_counts[APP_UI_CMD_WALLPAPER_SELECT];
    fake_lvgl_fire_timers();
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] ==
           select_count);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(ui_wallpaper_rebind_modal_visible());
    finish_rebind_settlement_test(screen);
}

static void test_rebind_delete_close_retries_and_rejects_late_revealed(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(500U, 0U, 3U);
    state.sequence = 1000U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *const sensor = modal_settings_sensor();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 180, 150);
    wallpaper_move(surface->root, 180, 222);
    assert(wallpaper_view_delete_revealed());

    s_command_post_result = ESP_FAIL;
    app_ui_msg_t modal = armed_rebind_state(state, 1001U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(modal_settings_blocked(sensor));
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);

    app_ui_msg_t late_revealed = armed_rebind_state(state, 1002U);
    late_revealed.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    wallpaper_controller_state(&late_revealed);
    ui_wallpaper_rebind_modal_state(&late_revealed);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);

    s_command_post_result = ESP_OK;
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 2U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(!ui_wallpaper_rebind_modal_visible());

    app_ui_msg_t closed = armed_rebind_state(state, 1003U);
    closed.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_CLOSED;
    wallpaper_controller_state(&closed);
    ui_wallpaper_rebind_modal_state(&closed);
    assert(ui_wallpaper_rebind_modal_visible());
    finish_rebind_settlement_test(screen);
}

static void test_rebind_move_cancel_retry_exhaustion_aborts_request(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(600U, 0U, 3U);
    state.sequence = 1100U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *const sensor = modal_settings_sensor();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 200, 200);
    wallpaper_move(surface->root, 120, 200);

    s_command_post_result = ESP_FAIL;
    app_ui_msg_t modal = armed_rebind_state(state, 1101U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 3U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(sensor));
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    const size_t after_abort =
        wallpaper_delete_carousel_command_count();
    wallpaper_release(surface->root, 120, 200);
    assert(wallpaper_delete_carousel_command_count() == after_abort);

    s_command_post_result = ESP_OK;
    modal.sequence++;
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    fake_lvgl_fire_timers();
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 3U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(sensor));

    app_ui_msg_t terminal = modal;
    terminal.sequence++;
    terminal.payload.wallpaper.rebind_state =
        APP_UI_WALLPAPER_REBIND_TERMINAL;
    terminal.payload.wallpaper.rebind_seconds_remaining = 0U;
    wallpaper_controller_state(&terminal);
    ui_wallpaper_rebind_modal_state(&terminal);
    app_ui_msg_t next_presentation = armed_rebind_state(
        state, terminal.sequence + 1U);
    wallpaper_controller_state(&next_presentation);
    ui_wallpaper_rebind_modal_state(&next_presentation);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 3U);
    assert(ui_wallpaper_rebind_modal_visible());
    finish_rebind_settlement_test(screen);
}

static void test_rebind_delete_close_retry_exhaustion_aborts_request(void)
{
    fake_lvgl_reset();
    ui_wallpaper_rebind_modal_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(700U, 0U, 3U);
    state.sequence = 1200U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *const sensor = modal_settings_sensor();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    reset_command_counts();
    wallpaper_press(surface->root, 180, 150);
    wallpaper_move(surface->root, 180, 222);

    s_command_post_result = ESP_FAIL;
    app_ui_msg_t modal = armed_rebind_state(state, 1201U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 3U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(sensor));
    const size_t after_abort =
        wallpaper_delete_carousel_command_count();
    wallpaper_release(surface->root, 180, 222);
    assert(wallpaper_delete_carousel_command_count() == after_abort);

    s_command_post_result = ESP_OK;
    modal.sequence++;
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 3U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(sensor));
    finish_rebind_settlement_test(screen);
}

static void test_rebind_settlement_retry_lifecycle_rejects_late_timer(void)
{
    for (uint8_t lifecycle_case = 0U;
         lifecycle_case < 2U; ++lifecycle_case) {
        fake_lvgl_reset();
        ui_wallpaper_rebind_modal_reset();
        reset_command_counts();
        reset_wallpaper_image_fake();
        lv_obj_t *const old_screen = lv_obj_create(NULL);
        build_and_enter_wallpaper_controller(old_screen);
        app_ui_msg_t old_state = wallpaper_carousel_message(
            800U + lifecycle_case * 100U, 0U, 3U);
        old_state.sequence = 1300U + lifecycle_case * 100U;
        wallpaper_controller_state(&old_state);
        wallpaper_finish_cache_warm();
        lv_obj_t *const old_sensor = modal_settings_sensor();
        wallpaper_surface_t *const old_surface = wallpaper_view_surface();
        reset_command_counts();
        if (lifecycle_case == 0U) {
            wallpaper_press(old_surface->root, 200, 200);
            wallpaper_move(old_surface->root, 120, 200);
        } else {
            wallpaper_press(old_surface->root, 180, 150);
            wallpaper_move(old_surface->root, 180, 222);
        }
        s_command_post_result = ESP_FAIL;
        app_ui_msg_t old_modal = armed_rebind_state(
            old_state, old_state.sequence + 1U);
        wallpaper_controller_state(&old_modal);
        ui_wallpaper_rebind_modal_state(&old_modal);
        assert(fake_lvgl_live_timer_count() == 1U);
        assert(modal_settings_blocked(old_sensor));
        fake_lvgl_capture_next_deleted_timer();
        if (lifecycle_case == 0U) {
            wallpaper_controller_leave();
            wallpaper_controller_destroy();
        } else {
            wallpaper_controller_destroy();
        }
        assert(fake_lvgl_live_timer_count() == 0U);
        assert(!ui_wallpaper_rebind_modal_visible());
        assert(!modal_settings_blocked(old_sensor));
        ui_wallpaper_rebind_modal_reset();
        ui_global_settings_sheet_deinit();
        lv_obj_delete(old_screen);

        reset_command_counts();
        reset_wallpaper_image_fake();
        lv_obj_t *const fresh_screen = lv_obj_create(NULL);
        build_and_enter_wallpaper_controller(fresh_screen);
        app_ui_msg_t fresh_state = wallpaper_carousel_message(
            1000U + lifecycle_case * 100U, 0U, 3U);
        fresh_state.sequence = 1500U + lifecycle_case * 100U;
        wallpaper_controller_state(&fresh_state);
        wallpaper_finish_cache_warm();
        (void)modal_settings_sensor();
        wallpaper_surface_t *const fresh_surface =
            wallpaper_view_surface();
        reset_command_counts();
        wallpaper_press(fresh_surface->root, 200, 200);
        wallpaper_move(fresh_surface->root, 120, 200);
        s_command_post_result = ESP_FAIL;
        app_ui_msg_t fresh_modal = armed_rebind_state(
            fresh_state, fresh_state.sequence + 1U);
        wallpaper_controller_state(&fresh_modal);
        ui_wallpaper_rebind_modal_state(&fresh_modal);
        assert(fake_lvgl_live_timer_count() == 1U);
        const uint32_t select_count =
            s_command_counts[APP_UI_CMD_WALLPAPER_SELECT];
        fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
        assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] ==
               select_count);
        assert(fake_lvgl_live_timer_count() == 1U);

        s_command_post_result = ESP_OK;
        finish_rebind_settlement_test(fresh_screen);
        fake_lvgl_fire_timers();
        assert(fake_lvgl_live_timer_count() == 0U);
    }
}

static void test_wallpaper_three_slot_cache_yields_between_images(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 3U);
    wallpaper_controller_state(&state);

    assert(s_wallpaper_load_count == 0U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);
    fake_lvgl_drain_async();
    assert(s_wallpaper_load_count == 0U);

    fake_lvgl_fire_timers();
    assert(s_wallpaper_load_count == 1U);
    assert(s_wallpaper_live_images == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);

    fake_lvgl_fire_timers();
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_live_images == 2U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
}

static void settings_pointer(
    lv_obj_t *target, lv_event_code_t code, int32_t x, int32_t y)
{
    assert(target != NULL);
    fake_lvgl_set_point(x, y);
    assert(lv_obj_send_event(target, code, NULL) == LV_RESULT_OK);
}

static void settings_sheet_open_from_top_edge(void)
{
    assert(ui_global_settings_sheet_init(
        ui_global_settings_bridge_callbacks()));
    lv_obj_t *sensor = ui_global_settings_sheet_sensor();
    settings_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
    settings_pointer(sensor, LV_EVENT_PRESSING, 180, 17);
    settings_pointer(sensor, LV_EVENT_PRESSING, 180, 110);
    settings_pointer(sensor, LV_EVENT_RELEASED, 180, 110);
    fake_lvgl_finish_animations();
    assert(ui_global_settings_sheet_visible());
}

static void settings_sheet_close_in_place(void)
{
    lv_obj_t *capture = ui_global_settings_sheet_capture();
    settings_pointer(capture, LV_EVENT_PRESSED, 180, 110);
    settings_pointer(capture, LV_EVENT_PRESSING, 180, 0);
    settings_pointer(capture, LV_EVENT_RELEASED, 180, 0);
    fake_lvgl_finish_animations();
    assert(!ui_global_settings_sheet_visible());
}

static void test_management_warm_waits_for_home_transition_destroy(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    bsp_wallpaper_image_t home_images[3] = {0};
    for (uint8_t index = 0U; index < 3U; ++index) {
        char key[BSP_WALLPAPER_BLOB_KEY_BYTES];
        (void)snprintf(key, sizeof(key), "wp_%08u.bin",
                       (unsigned)(index + 10U));
        assert(bsp_wallpaper_image_load_rgb565(
                   key, &home_images[index]) == ESP_OK);
    }
    assert(s_wallpaper_live_images == 3U);

    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    s_pm_transition_active = true;
    app_ui_msg_t state = wallpaper_carousel_message(100U, 0U, 3U);
    wallpaper_controller_state(&state);
    for (uint8_t index = 0U; index < 4U; ++index) {
        fake_lvgl_fire_timers();
    }
    assert(s_wallpaper_load_count == 3U);
    assert(s_wallpaper_live_images == 3U);

    for (uint8_t index = 0U; index < 3U; ++index) {
        bsp_wallpaper_image_release(&home_images[index]);
    }
    s_pm_transition_active = false;
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_live_images == 3U);
    assert(s_wallpaper_peak_live_images == 3U);
    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
}

static void wallpaper_tap(lv_obj_t *target, int32_t x, int32_t y)
{
    wallpaper_press(target, x, y);
    wallpaper_release(target, x, y);
    assert(lv_obj_send_event(
               target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
}

static void test_wallpaper_animation_gallery_uses_cover_without_player(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    (*wallpaper_test_item_at(&state, 1U)).package_version = 1U;
    (*wallpaper_test_item_at(&state, 1U)).frame_count = 2U;
    (*wallpaper_test_item_at(&state, 1U)).duration_ticks = 240U;
    wallpaper_controller_state(&state);

    wallpaper_finish_cache_warm();
    assert(s_wallpaper_animation_cover_load_count == 1U);
    assert(s_wallpaper_load_count == 1U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
}

static void test_wallpaper_animation_preview_waits_for_matching_permission(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_RADIO_START] == 1U);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 40U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    assert(lv_obj_send_event(
               target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST] == 1U);
    const uint32_t request_sequence =
        s_command_log[s_command_log_count - 1U].sequence;
    assert(request_sequence != 0U);

    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 999U;
    state.payload.wallpaper.playback_request_sequence = request_sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_controller_state(&state);
    assert(s_wallpaper_animation_start_count == 0U);

    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    wallpaper_controller_state(&state);
    assert(s_wallpaper_animation_start_count == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    wallpaper_controller_leave();
    assert(wallpaper_runtime_shared()->surface == NULL);
    wallpaper_controller_destroy();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_RADIO_STOP] == 1U);
    assert(s_wallpaper_animation_destroy_count == 1U);
    assert(s_wallpaper_animation_free_count == 1U);
}

static void test_wallpaper_leave_never_keeps_radio_stop_timer(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_RADIO_START] == 1U);
    s_command_post_result = ESP_FAIL;
    wallpaper_controller_leave();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_RADIO_STOP] == 1U);
    assert(fake_lvgl_live_timer_count() == 0U);
    s_command_post_result = ESP_OK;
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_RADIO_STOP] == 1U);
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_settings_round_trip_preserves_pending_wallpaper_move(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    lv_obj_t *const target = surface->root;
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 140, 200);
    wallpaper_runtime_snapshot_t before = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &before));
    const size_t commands_before = s_command_log_count;

    settings_sheet_open_from_top_edge();
    settings_sheet_close_in_place();
    wallpaper_runtime_snapshot_t after = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &after));
    assert(wallpaper_view_surface() == surface);
    assert(after.cache_generation == before.cache_generation);
    assert(after.current_descriptor == before.current_descriptor);
    assert(s_command_log_count == commands_before);
    wallpaper_release(target, 140, 200);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    ui_global_settings_sheet_deinit();
    lv_obj_delete(screen);
}

static void test_wallpaper_animation_native_frame_retirement_is_exactly_once(void)
{
    wallpaper_runtime_preview_snapshot_t preview = {0};
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 50U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    assert(lv_obj_send_event(target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    const uint32_t request_sequence =
        s_command_log[s_command_log_count - 1U].sequence;
    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    state.payload.wallpaper.playback_request_sequence = request_sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_controller_state(&state);
    assert(wallpaper_runtime_preview_snapshot(
        wallpaper_runtime_shared(), &preview));
    assert(preview.active && preview.player_active &&
           preview.poll_timer_active);

    s_wallpaper_animation_frame_sequence = 1U;
    s_wallpaper_animation_frame_slot = 0U;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_borrows == 1U);
    wallpaper_runtime_t *runtime = wallpaper_runtime_shared();
    wallpaper_runtime_snapshot_t before_sheet = {0};
    assert(wallpaper_runtime_snapshot(runtime, &before_sheet));
    const size_t loads_before_sheet = s_wallpaper_load_count;
    const lv_image_dsc_t *const descriptor_before_sheet =
        before_sheet.current_descriptor;
    assert(fake_lvgl_image_source(wallpaper_frame_visual(target)) ==
           &s_wallpaper_animation_frame_descriptors[1]);

    settings_sheet_open_from_top_edge();
    assert(runtime->obscured);
    assert(wallpaper_runtime_preview_snapshot(runtime, &preview));
    assert(preview.active && preview.player_active &&
           preview.poll_timer_active && preview.outstanding_frames == 1U);
    wallpaper_runtime_snapshot_t while_sheet = {0};
    assert(wallpaper_runtime_snapshot(runtime, &while_sheet));
    assert(while_sheet.selected_item_id == before_sheet.selected_item_id);
    assert(while_sheet.cache_generation == before_sheet.cache_generation);
    assert(while_sheet.current_descriptor == descriptor_before_sheet);
    assert(s_wallpaper_load_count == loads_before_sheet);

    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_release_frame_count == 1U);
    assert(s_wallpaper_animation_borrows == 0U);
    fake_lvgl_complete_draw(wallpaper_frame_visual(target));
    assert(s_wallpaper_animation_release_frame_count == 1U);

    s_wallpaper_animation_frame_sequence = 2U;
    s_wallpaper_animation_frame_slot = 1U;
    s_wallpaper_animation_frame_ready = true;
    s_wallpaper_animation_now_us = 1000U;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_borrows == 0U);
    settings_sheet_close_in_place();
    assert(!runtime->obscured);
    assert(wallpaper_runtime_preview_snapshot(runtime, &preview));
    assert(preview.active && preview.player_active &&
           preview.poll_timer_active);
    wallpaper_runtime_snapshot_t after_sheet = {0};
    assert(wallpaper_runtime_snapshot(runtime, &after_sheet));
    assert(after_sheet.selected_item_id == before_sheet.selected_item_id);
    assert(after_sheet.cache_generation == before_sheet.cache_generation);
    assert(after_sheet.current_descriptor == descriptor_before_sheet);
    assert(s_wallpaper_load_count == loads_before_sheet);

    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_borrows == 1U);
    assert(fake_lvgl_image_source(wallpaper_frame_visual(target)) ==
           &s_wallpaper_animation_frame_descriptors[0]);
    fake_lvgl_fire_timers();
    assert(wallpaper_runtime_preview_snapshot(
        runtime, &preview));
    assert(preview.outstanding_frames == 0U);
    assert(s_wallpaper_animation_release_frame_count == 2U);
    fake_lvgl_complete_draw(wallpaper_frame_visual(target));
    assert(s_wallpaper_animation_release_frame_count == 2U);
    ui_global_settings_sheet_deinit();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(!wallpaper_runtime_shared()->initialized);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(s_wallpaper_animation_release_frame_count == 2U);
    assert(s_wallpaper_animation_borrows == 0U);
    assert(s_wallpaper_animation_free_count == 1U);
}

static void test_wallpaper_animation_stopped_borrow_releases_before_destroy(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 55U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    lv_obj_t *target = wallpaper_target(fake_lvgl_child_at(screen, 0U));
    wallpaper_tap(target, 220, 220);
    const uint32_t request_sequence =
        s_command_log[s_command_log_count - 1U].sequence;
    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    state.payload.wallpaper.playback_request_sequence = request_sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_controller_state(&state);

    s_wallpaper_animation_frame_sequence = 1U;
    s_wallpaper_animation_frame_slot = 0U;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_borrows == 1U);

    /* WILL_LEAVE returns the DISPLAY borrow before delayed destroy. */
    const uint32_t creates = fake_lvgl_timer_create_count();
    const uint32_t deletes = fake_lvgl_timer_delete_count();
    lv_obj_t *const frame_visual = wallpaper_frame_visual(target);
    wallpaper_runtime_preview_stop(wallpaper_runtime_shared());
    assert(s_wallpaper_animation_release_frame_count == 1U);
    assert(s_wallpaper_animation_borrows == 0U);
    assert(s_wallpaper_animation_destroy_count == 1U);
    assert(s_wallpaper_animation_free_count == 1U);
    assert(lv_obj_has_flag(frame_visual, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(frame_visual) == NULL);
    assert(fake_lvgl_timer_create_count() == creates);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(fake_lvgl_timer_delete_count() == deletes + 2U);
    assert(fake_lvgl_timer_double_delete_count() == 0U);
}

static void test_wallpaper_animation_retire_timer_has_single_owner(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 57U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = wallpaper_target(fake_lvgl_child_at(screen, 0U));
    wallpaper_tap(target, 220, 220);
    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    state.payload.wallpaper.playback_request_sequence =
        s_command_log[s_command_log_count - 1U].sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_controller_state(&state);
    s_wallpaper_animation_frame_sequence = 1U;
    s_wallpaper_animation_frame_slot = 0U;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();

    s_wallpaper_animation_stopped_observable = false;
    wallpaper_controller_leave();
    assert(s_wallpaper_animation_borrows == 0U);
    assert(!wallpaper_runtime_shared()->initialized);
    assert(fake_lvgl_live_timer_count() == 0U);
    const size_t commands_after_leave = s_command_log_count;
    const uint32_t creates_after_leave = fake_lvgl_timer_create_count();
    const uint32_t deletes_after_leave = fake_lvgl_timer_delete_count();
    wallpaper_controller_destroy();
    wallpaper_controller_destroy();
    assert(s_command_log_count == commands_after_leave);
    assert(fake_lvgl_timer_create_count() == creates_after_leave);
    assert(fake_lvgl_timer_delete_count() == deletes_after_leave);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_timer_double_delete_count() == 0U);
    s_wallpaper_animation_stopped_observable = true;
    fake_lvgl_fire_timers();
    assert(fake_lvgl_timer_create_count() == creates_after_leave);
    assert(fake_lvgl_timer_delete_count() == deletes_after_leave);
    assert(fake_lvgl_timer_double_delete_count() == 0U);
    assert(s_wallpaper_animation_destroy_count == 1U);
    assert(s_wallpaper_animation_free_count == 1U);
}

static void test_failed_build_after_preview_has_no_runtime_access(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const active = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(active);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 520U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(active);

    lv_obj_t *const failed = lv_obj_create(NULL);
    fake_lvgl_fail_create_after(0U);
    wallpaper_controller_build(failed);
    assert(!wallpaper_controller_visit_active());
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_destroy();
    lv_obj_delete(failed);
}

static void test_wallpaper_animation_rejects_unaccepted_frame_tokens(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 56U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = wallpaper_target(fake_lvgl_child_at(screen, 0U));
    wallpaper_tap(target, 220, 220);
    const uint32_t request_sequence =
        s_command_log[s_command_log_count - 1U].sequence;
    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    state.payload.wallpaper.playback_request_sequence = request_sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_controller_state(&state);

    s_wallpaper_animation_frame_sequence = 1U;
    s_wallpaper_animation_frame_slot = 0U;
    s_wallpaper_animation_frame_generation =
        s_wallpaper_animation_generation + 1U;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_release_frame_count == 1U);
    assert(s_wallpaper_animation_borrows == 0U);

    s_wallpaper_animation_now_us = 1000U;
    s_wallpaper_animation_frame_sequence = 2U;
    s_wallpaper_animation_frame_slot = 1U;
    s_wallpaper_animation_frame_generation = 0U;
    s_wallpaper_animation_frame_descriptor_null = true;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_release_frame_count == 2U);
    assert(s_wallpaper_animation_borrows == 0U);

    lv_obj_t *const retired_current = wallpaper_current_visual(target);
    wallpaper_view_stop();
    s_wallpaper_animation_now_us = 2000U;
    s_wallpaper_animation_frame_sequence = 3U;
    s_wallpaper_animation_frame_slot = 2U;
    s_wallpaper_animation_frame_descriptor_null = false;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_release_frame_count == 3U);
    assert(s_wallpaper_animation_borrows == 0U);
    /* A late or duplicate draw completion cannot release a new token. */
    fake_lvgl_complete_draw(retired_current);
    assert(s_wallpaper_animation_release_frame_count == 3U);

    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(s_wallpaper_animation_destroy_count == 1U);
    assert(s_wallpaper_animation_free_count == 1U);
}

static void test_wallpaper_animation_five_preview_cycles_balance_tokens(void)
{
    for (uint8_t cycle = 0U; cycle < 5U; ++cycle) {
        fake_lvgl_reset();
        reset_command_counts();
        reset_wallpaper_image_fake();
        lv_obj_t *screen = lv_obj_create(NULL);
        build_and_enter_wallpaper_controller(screen);
        app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
        state.sequence = 100U + cycle;
        state.payload.wallpaper.carousel.selected_visible_index = 1U;
        (*wallpaper_test_item_at(&state, 1U)).media_kind =
            APP_UI_WALLPAPER_MEDIA_ANIMATION;
        wallpaper_controller_state(&state);
        wallpaper_finish_cache_warm();
        lv_obj_t *target = wallpaper_target(fake_lvgl_child_at(screen, 0U));
        wallpaper_tap(target, 220, 220);
        ++state.sequence;
        state.payload.wallpaper.playback_item_id = 20U;
        state.payload.wallpaper.playback_request_sequence =
            s_command_log[s_command_log_count - 1U].sequence;
        state.payload.wallpaper.playback_permission =
            APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
        wallpaper_controller_state(&state);
        s_wallpaper_animation_frame_sequence = cycle + 1U;
        s_wallpaper_animation_frame_slot = cycle % 3U;
        s_wallpaper_animation_frame_ready = true;
        fake_lvgl_fire_timers();
        wallpaper_controller_leave();
        wallpaper_controller_destroy();
        assert(s_wallpaper_animation_borrows == 0U);
        assert(s_wallpaper_animation_destroy_count == 1U);
        assert(s_wallpaper_animation_free_count == 1U);
    }
}

#if 0 /* Global rebind modal now has its own focused host target. */
static app_ui_msg_t wallpaper_pairing_message(
    uint32_t sequence, const char *passkey, uint8_t seconds,
    app_ui_wallpaper_rebind_state_t rebind_state)
{
    app_ui_msg_t message = wallpaper_full_cache_message(10U, 1U);
    message.sequence = sequence;
    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_PAIRING;
    message.payload.wallpaper.rebind_state = (uint8_t)rebind_state;
    message.payload.wallpaper.rebind_seconds_remaining = seconds;
    if (passkey != NULL) {
        (void)snprintf(
            message.payload.wallpaper.passkey_text,
            sizeof(message.payload.wallpaper.passkey_text),
            "%s", passkey);
    }
    return message;
}

static lv_obj_t *wallpaper_pairing_overlay(lv_obj_t *face)
{
    lv_obj_t *title = fake_lvgl_find_descendant_by_text(
        face, "Pair new device");
    if (title == NULL || title->parent == NULL) {
        return NULL;
    }
    return title->parent->parent;
}

static void assert_wallpaper_pairing_modal_text(
    lv_obj_t *face, const char *passkey, const char *countdown)
{
    lv_obj_t *title = fake_lvgl_find_descendant_by_text(
        face, "Pair new device");
    lv_obj_t *code = fake_lvgl_find_descendant_by_text(face, passkey);
    lv_obj_t *seconds = fake_lvgl_find_descendant_by_text(
        face, countdown);
    lv_obj_t *instruction = fake_lvgl_find_descendant_by_text(
        face, "Confirm this code on your phone");
    assert(title != NULL && code != NULL && seconds != NULL &&
           instruction != NULL);
    assert(fake_lvgl_is_effectively_visible(title));
    assert(fake_lvgl_is_effectively_visible(code));
    assert(fake_lvgl_is_effectively_visible(seconds));
    assert(fake_lvgl_is_effectively_visible(instruction));
}

static void test_wallpaper_pairing_modal_maps_values_and_blocks_input(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    assert(face != NULL);

    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    state.sequence = 100U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    assert(wallpaper_pairing_overlay(face) == NULL);
    const uint32_t baseline_live = fake_lvgl_live_object_count();

    lv_obj_t *target = wallpaper_target(face);
    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 100, 220);
    assert(wallpaper_view_interaction_active());

    state = wallpaper_pairing_message(
        101U, "000042", 30U, APP_UI_WALLPAPER_REBIND_ARMED);
    state.payload.wallpaper.hold_active = 1U;
    state.payload.wallpaper.hold_percent = 50U;
    wallpaper_controller_state(&state);
    lv_obj_t *overlay = wallpaper_pairing_overlay(face);
    assert(overlay != NULL);
    assert(!wallpaper_view_interaction_active());
    assert(fake_lvgl_width(overlay) == 464);
    assert(fake_lvgl_height(overlay) == 464);
    assert((fake_lvgl_flags(overlay) & LV_OBJ_FLAG_CLICKABLE) != 0U);
    assert(fake_lvgl_is_top_child(overlay));
    assert(fake_lvgl_child_count(overlay) == 1U);
    assert(fake_lvgl_child_count(
               fake_lvgl_find_descendant_by_text(
                   face, "Pair new device")->parent) == 4U);
    assert_wallpaper_pairing_modal_text(face, "000042", "30s");
    lv_obj_t *legacy_pairing = fake_lvgl_find_descendant_by_text(
        face, "Pairing");
    assert(legacy_pairing == NULL ||
           !fake_lvgl_is_effectively_visible(legacy_pairing));
    assert(fake_lvgl_live_timer_count() == 0U);

    const uint32_t creates = fake_lvgl_object_create_count();
    const uint32_t deletes = fake_lvgl_object_delete_count();
    ++state.sequence;
    state.payload.wallpaper.rebind_state =
        APP_UI_WALLPAPER_REBIND_PAIRING;
    state.payload.wallpaper.rebind_seconds_remaining = 29U;
    wallpaper_controller_state(&state);
    assert(wallpaper_pairing_overlay(face) == overlay);
    assert_wallpaper_pairing_modal_text(face, "000042", "29s");
    assert(fake_lvgl_object_create_count() == creates);
    assert(fake_lvgl_object_delete_count() == deletes);
    assert(fake_lvgl_live_timer_count() == 0U);

    (void)snprintf(
        state.payload.wallpaper.passkey_text,
        sizeof(state.payload.wallpaper.passkey_text), "%s", "999999");
    assert_wallpaper_pairing_modal_text(face, "000042", "29s");

    reset_command_counts();
    wallpaper_tap(target, 220, 220);
    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 100, 220);
    wallpaper_release(target, 100, 220);
    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 220, 310);
    wallpaper_release(target, 220, 310);
    lv_obj_t *delete_label = fake_lvgl_find_descendant_by_text(
        face, "Delete");
    assert(delete_label != NULL && delete_label->parent != NULL);
    assert(lv_obj_send_event(
               delete_label->parent, LV_EVENT_CLICKED, NULL) ==
           LV_RESULT_OK);
    assert(s_command_log_count == 0U);

    ++state.sequence;
    state.payload.wallpaper.rebind_seconds_remaining = 1U;
    (void)snprintf(
        state.payload.wallpaper.passkey_text,
        sizeof(state.payload.wallpaper.passkey_text), "%s", "000042");
    wallpaper_controller_state(&state);
    assert(wallpaper_pairing_overlay(face) == overlay);
    assert_wallpaper_pairing_modal_text(face, "000042", "1s");

    const uint32_t modal_creates =
        fake_lvgl_live_object_count() - baseline_live;
    state.sequence++;
    state.payload.wallpaper.rebind_state =
        APP_UI_WALLPAPER_REBIND_TERMINAL;
    state.payload.wallpaper.rebind_seconds_remaining = 0U;
    memset(
        state.payload.wallpaper.passkey_text, 0,
        sizeof(state.payload.wallpaper.passkey_text));
    wallpaper_controller_state(&state);
    assert(wallpaper_pairing_overlay(face) == NULL);
    assert(fake_lvgl_find_descendant_by_text(face, "000042") == NULL);
    assert(fake_lvgl_live_object_count() == baseline_live);
    assert(fake_lvgl_object_delete_count() - deletes == modal_creates);
    const uint32_t terminal_deletes = fake_lvgl_object_delete_count();
    wallpaper_controller_state(&state);
    assert(fake_lvgl_object_delete_count() == terminal_deletes);

    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
}

static void test_wallpaper_pairing_modal_validates_and_balances_five_cycles(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    state.sequence = 200U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    const uint32_t baseline_live = fake_lvgl_live_object_count();

    const struct {
        const char *passkey;
        uint8_t seconds;
        app_ui_wallpaper_rebind_state_t rebind_state;
    } invalid[] = {
        {"12345", 30U, APP_UI_WALLPAPER_REBIND_ARMED},
        {"12345A", 30U, APP_UI_WALLPAPER_REBIND_PAIRING},
        {"123456", 0U, APP_UI_WALLPAPER_REBIND_ARMED},
        {"123456", 31U, APP_UI_WALLPAPER_REBIND_PAIRING},
        {"123456", 30U, APP_UI_WALLPAPER_REBIND_SUCCEEDED},
    };
    for (size_t index = 0U;
         index < sizeof(invalid) / sizeof(invalid[0]); ++index) {
        state = wallpaper_pairing_message(
            ++state.sequence, invalid[index].passkey,
            invalid[index].seconds, invalid[index].rebind_state);
        wallpaper_controller_state(&state);
        assert(wallpaper_pairing_overlay(face) == NULL);
        assert(fake_lvgl_live_object_count() == baseline_live);
    }

    const uint32_t creates_before = fake_lvgl_object_create_count();
    const uint32_t deletes_before = fake_lvgl_object_delete_count();
    for (uint8_t cycle = 0U; cycle < 5U; ++cycle) {
        state = wallpaper_pairing_message(
            ++state.sequence, "314159", 30U,
            APP_UI_WALLPAPER_REBIND_ARMED);
        wallpaper_controller_state(&state);
        lv_obj_t *overlay = wallpaper_pairing_overlay(face);
        assert(overlay != NULL);
        const uint32_t update_creates =
            fake_lvgl_object_create_count();
        const uint32_t update_deletes =
            fake_lvgl_object_delete_count();
        ++state.sequence;
        state.payload.wallpaper.rebind_seconds_remaining = 29U;
        wallpaper_controller_state(&state);
        assert(wallpaper_pairing_overlay(face) == overlay);
        assert(fake_lvgl_object_create_count() == update_creates);
        assert(fake_lvgl_object_delete_count() == update_deletes);
        ++state.sequence;
        state.payload.wallpaper.rebind_state =
            APP_UI_WALLPAPER_REBIND_IDLE;
        state.payload.wallpaper.rebind_seconds_remaining = 0U;
        memset(
            state.payload.wallpaper.passkey_text, 0,
            sizeof(state.payload.wallpaper.passkey_text));
        wallpaper_controller_state(&state);
        assert(wallpaper_pairing_overlay(face) == NULL);
        assert(fake_lvgl_live_object_count() == baseline_live);
        assert(fake_lvgl_live_timer_count() == 0U);
    }
    assert(fake_lvgl_object_create_count() - creates_before ==
           fake_lvgl_object_delete_count() - deletes_before);
    wallpaper_controller_destroy();
}

static void test_wallpaper_pairing_modal_hold_exit_and_stale_state_fence(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_pop_exit_count = 0U;
    s_root_exit_count = 0U;
    s_pop_exit_result = ESP_OK;
    s_root_exit_result = ESP_OK;

    task_wallpaper_t task;
    task_wallpaper_init(&task);
    const app_ui_command_t open = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    assert(task_wallpaper_handle_command(&task, &open, 1U));
    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_START);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);
    const task_wallpaper_worker_result_t repository = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 1U,
            .custom_capacity = 3U,
            .item_count = 1U,
            .items = {{
                .item_id = 10U,
                .kind = APP_UI_WALLPAPER_ITEM_BUILT_IN,
                .available = 1U,
                .name = "EEPaki",
            }},
        },
    };
    const task_wallpaper_worker_result_t armed = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE,
            .status = APP_UI_WALLPAPER_BLE_STATUS_PAIRING,
            .passkey_text = "271828",
            .rebind_state = APP_UI_WALLPAPER_REBIND_ARMED,
            .rebind_seconds_remaining = 30U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &repository));
    assert(task_wallpaper_enqueue_worker_result(&task, &armed));
    assert(task_wallpaper_tick(&task, 2U));
    app_ui_msg_t pairing;
    assert(task_wallpaper_take_state(&task, 2U, &pairing));

    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    wallpaper_controller_state(&pairing);
    wallpaper_finish_cache_warm();
    lv_obj_t *overlay = wallpaper_pairing_overlay(face);
    assert(overlay != NULL);
    assert(fake_lvgl_event_count(overlay, LV_EVENT_PRESSED) == 1U);
    assert(fake_lvgl_event_count(overlay, LV_EVENT_PRESSING) == 1U);
    assert(fake_lvgl_event_count(overlay, LV_EVENT_RELEASED) == 1U);
    assert(fake_lvgl_event_count(overlay, LV_EVENT_CLICKED) == 1U);
    assert(fake_lvgl_event_count(overlay, LV_EVENT_PRESS_LOST) == 1U);
    assert(fake_lvgl_event_count(overlay, LV_EVENT_INDEV_RESET) == 1U);
    assert(fake_lvgl_event_count(overlay, LV_EVENT_CANCEL) == 1U);

    /* A short press routes only the hold lifecycle and cannot exit. */
    reset_command_counts();
    fake_lvgl_set_point(220, 220);
    assert(lv_obj_send_event(
               overlay, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 1U);
    assert(s_command_log[0].type == APP_UI_CMD_HOLD_BEGIN);
    assert(task_wallpaper_handle_command(
        &task, &s_command_log[0], 100U));
    assert(lv_obj_send_event(
               overlay, LV_EVENT_RELEASED, NULL) == LV_RESULT_OK);
    assert(lv_obj_send_event(
               overlay, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 2U);
    assert(s_command_log[1].type == APP_UI_CMD_HOLD_RELEASE);
    assert(task_wallpaper_handle_command(
        &task, &s_command_log[1], 1099U));
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(task_wallpaper_take_state(&task, 1099U, &pairing));
    wallpaper_controller_state(&pairing);
    assert(wallpaper_pairing_overlay(face) == overlay);
    assert(s_pop_exit_count == 0U);

    /* Movement cancels hold without invoking gallery navigation or close. */
    reset_command_counts();
    fake_lvgl_set_point(220, 220);
    assert(lv_obj_send_event(
               overlay, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(task_wallpaper_handle_command(
        &task, &s_command_log[0], 2000U));
    fake_lvgl_set_point(250, 220);
    assert(lv_obj_send_event(
               overlay, LV_EVENT_PRESSING, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 2U);
    assert(s_command_log[0].type == APP_UI_CMD_HOLD_BEGIN);
    assert(s_command_log[1].type == APP_UI_CMD_HOLD_CANCEL);
    assert(task_wallpaper_handle_command(
        &task, &s_command_log[1], 2050U));
    assert(lv_obj_send_event(
               overlay, LV_EVENT_RELEASED, NULL) == LV_RESULT_OK);
    assert(lv_obj_send_event(
               overlay, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 2U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST] == 0U);
    assert(s_command_counts[APP_UI_CMD_CLOSE_APP] == 0U);
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(task_wallpaper_take_state(&task, 2050U, &pairing));
    wallpaper_controller_state(&pairing);
    assert(wallpaper_pairing_overlay(face) == overlay);

    /* Cancellation is also exit-only and never becomes a release. */
    reset_command_counts();
    fake_lvgl_set_point(220, 220);
    assert(lv_obj_send_event(
               overlay, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(task_wallpaper_handle_command(
        &task, &s_command_log[0], 2200U));
    assert(lv_obj_send_event(
               overlay, LV_EVENT_CANCEL, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 2U);
    assert(s_command_log[1].type == APP_UI_CMD_HOLD_CANCEL);
    assert(task_wallpaper_handle_command(
        &task, &s_command_log[1], 2250U));
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(task_wallpaper_take_state(&task, 2250U, &pairing));
    wallpaper_controller_state(&pairing);
    assert(wallpaper_pairing_overlay(face) == overlay);

    /* A full 2000 ms hold closes through the real fenced task path. */
    reset_command_counts();
    fake_lvgl_set_point(220, 220);
    assert(lv_obj_send_event(
               overlay, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 1U);
    assert(s_command_log[0].type == APP_UI_CMD_HOLD_BEGIN);
    assert(task_wallpaper_handle_command(
        &task, &s_command_log[0], 3000U));
    assert(task_wallpaper_tick(&task, 5000U));
    app_ui_msg_t progress;
    assert(task_wallpaper_take_state(&task, 5000U, &progress));
    assert(progress.payload.wallpaper.hold_active == 1U);
    assert(progress.payload.wallpaper.hold_percent == 100U);
    wallpaper_controller_state(&progress);
    assert(wallpaper_pairing_overlay(face) == overlay);
    assert(fake_lvgl_is_top_child(overlay));
    assert(lv_obj_send_event(
               overlay, LV_EVENT_RELEASED, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 2U);
    assert(s_command_log[1].type == APP_UI_CMD_HOLD_RELEASE);
    assert(task_wallpaper_handle_command(
        &task, &s_command_log[1], 5000U));
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_CANCEL_TRANSFER);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_STOP);
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));
    app_ui_msg_t exited;
    assert(task_wallpaper_take_state(&task, 5000U, &exited));
    assert(exited.payload.wallpaper.exit_requested == 1U);
    wallpaper_controller_state(&exited);
    assert(wallpaper_pairing_overlay(face) == NULL);
    assert(s_pop_exit_count == 1U);
    wallpaper_controller_state(&progress);
    assert(wallpaper_pairing_overlay(face) == NULL);

    wallpaper_controller_destroy();
    assert(s_command_counts[APP_UI_CMD_CLOSE_APP] == 1U);
    assert(s_wallpaper_live_images == 0U);
}

#endif

static void test_wallpaper_animation_start_failure_restores_cover(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_wallpaper_animation_start_fails = true;
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 60U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    const void *cover =
        fake_lvgl_image_source(wallpaper_current_visual(target));
    assert(lv_obj_send_event(target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    const uint32_t request_sequence =
        s_command_log[s_command_log_count - 1U].sequence;
    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    state.payload.wallpaper.playback_request_sequence = request_sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_controller_state(&state);
    assert(s_wallpaper_animation_start_count == 1U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_PLAYBACK_STOP] == 1U);
    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) == cover);
    assert(strcmp(
               fake_lvgl_label_text(fake_lvgl_child_at(face, 3U)),
               "Animation unavailable") == 0);
    wallpaper_controller_destroy();
}

static void test_wallpaper_animation_terminal_failures_restore_cover(void)
{
    for (wallpaper_terminal_failure_t failure = WALLPAPER_TERMINAL_READ;
         failure <= WALLPAPER_TERMINAL_DECODE; ++failure) {
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 65U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    const void *cover =
        fake_lvgl_image_source(wallpaper_current_visual(target));
    wallpaper_tap(target, 220, 220);
    const uint32_t request_sequence =
        s_command_log[s_command_log_count - 1U].sequence;
    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    state.payload.wallpaper.playback_request_sequence = request_sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_controller_state(&state);

    s_wallpaper_animation_frame_sequence = 1U;
    s_wallpaper_animation_frame_slot = 0U;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_borrows == 1U);
    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) == cover);
    assert(fake_lvgl_image_source(
               wallpaper_frame_visual(target)) != NULL);
    assert(!lv_obj_has_flag(
        wallpaper_frame_visual(target), LV_OBJ_FLAG_HIDDEN));

    /* A terminal worker stop is distinct from an ordinary underrun. */
    s_wallpaper_animation_terminal_failure = failure;
    s_animation_player.stopped = true;
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PLAYBACK_STOP] == 1U);
    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) == cover);
    assert(lv_obj_has_flag(
        wallpaper_frame_visual(target), LV_OBJ_FLAG_HIDDEN));
    assert(strcmp(
               fake_lvgl_label_text(fake_lvgl_child_at(face, 3U)),
               "Animation unavailable") == 0);
    assert(s_wallpaper_animation_release_frame_count == 1U);
    assert(s_wallpaper_animation_borrows == 0U);
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_destroy_count == 1U);
    assert(s_wallpaper_animation_free_count == 1U);
    wallpaper_controller_destroy();
    }
}

static void test_wallpaper_animation_stop_post_retries_after_queue_full(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 66U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    lv_obj_t *target = wallpaper_target(fake_lvgl_child_at(screen, 0U));
    wallpaper_tap(target, 220, 220);
    const uint32_t request_sequence =
        s_command_log[s_command_log_count - 1U].sequence;
    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    state.payload.wallpaper.playback_request_sequence = request_sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_controller_state(&state);

    s_wallpaper_animation_stopped_observable = false;
    s_command_post_result = ESP_FAIL;
    wallpaper_tap(target, 220, 220);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PLAYBACK_STOP] == 1U);

    s_command_post_result = ESP_OK;
    s_wallpaper_animation_stopped_observable = true;
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PLAYBACK_STOP] == 2U);
    assert(s_command_log[s_command_log_count - 1U].type ==
           APP_UI_CMD_WALLPAPER_PLAYBACK_STOP);
    assert(s_command_log[s_command_log_count - 1U]
               .payload.wallpaper_item.item_id == 20U);
    assert(s_wallpaper_animation_destroy_count == 1U);
    wallpaper_controller_destroy();
}

static void test_wallpaper_animation_preview_uses_monotonic_clock_and_closes_once(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 70U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    wallpaper_tap(target, 220, 220);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST] == 1U);
    const uint32_t request_sequence =
        s_command_log[s_command_log_count - 1U].sequence;
    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    state.payload.wallpaper.playback_request_sequence = request_sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_controller_state(&state);
    s_wallpaper_animation_frame_sequence = 1U;
    s_wallpaper_animation_frame_slot = 0U;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();
    const void *first =
        fake_lvgl_image_source(wallpaper_frame_visual(target));
    assert(first == &s_wallpaper_animation_frame_descriptors[1]);

    s_wallpaper_animation_frame_sequence = 2U;
    s_wallpaper_animation_frame_slot = 1U;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();
    assert(fake_lvgl_image_source(
               wallpaper_frame_visual(target)) == NULL);
    assert(lv_obj_has_flag(
        wallpaper_frame_visual(target), LV_OBJ_FLAG_HIDDEN));
    s_wallpaper_animation_now_us = 1000U;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_last_poll_us == 1000U);
    assert(fake_lvgl_image_source(
               wallpaper_frame_visual(target)) ==
           &s_wallpaper_animation_frame_descriptors[0]);
    assert(!lv_obj_has_flag(
        wallpaper_frame_visual(target), LV_OBJ_FLAG_HIDDEN));

    s_wallpaper_animation_frame_sequence = 3U;
    s_wallpaper_animation_frame_slot = 2U;
    s_wallpaper_animation_frame_ready = true;
    s_wallpaper_animation_now_us = 2000U;
    fake_lvgl_fire_timers();
    assert(fake_lvgl_image_source(
               wallpaper_frame_visual(target)) == NULL);
    assert(lv_obj_has_flag(
        wallpaper_frame_visual(target), LV_OBJ_FLAG_HIDDEN));
    assert(s_wallpaper_animation_release_frame_count == 3U);

    wallpaper_tap(target, 220, 220);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST] == 1U);
    assert(s_command_counts[APP_UI_CMD_HOLD_CANCEL] == 1U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_PLAYBACK_STOP] == 1U);
    wallpaper_tap(target, 220, 220);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST] == 2U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
}

static void test_wallpaper_animation_ignores_stale_denied_permission(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 80U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = wallpaper_target(
        fake_lvgl_child_at(screen, 0U));
    wallpaper_tap(target, 220, 220);
    const uint32_t request_sequence =
        s_command_log[s_command_log_count - 1U].sequence;
    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    state.payload.wallpaper.playback_request_sequence = request_sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_controller_state(&state);
    assert(s_wallpaper_animation_start_count == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);

    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 999U;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_DENIED;
    wallpaper_controller_state(&state);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_PLAYBACK_STOP] == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(s_wallpaper_animation_start_count == 1U);

    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 20U;
    state.payload.wallpaper.playback_request_sequence =
        request_sequence + 1U;
    wallpaper_controller_state(&state);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_PLAYBACK_STOP] == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
}

static void test_leave_requires_fresh_build_and_enter(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    assert(wallpaper_controller_visit_active());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    wallpaper_controller_leave();
    assert(!wallpaper_controller_visit_active());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    wallpaper_controller_destroy();
    lv_obj_delete(first);

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 2U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(second);
}

static void test_new_visit_build_reclaims_swipe(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(first);

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 3U);
    state.sequence = 461U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_surface_t *const surface = wallpaper_view_surface();
    assert(surface != NULL);
    reset_command_counts();
    wallpaper_press(surface->root, 200, 200);
    wallpaper_move(surface->root, 120, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    wallpaper_release(surface->root, 120, 200);
    assert(s_navigation_commit_log_count==1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(second);
}

static void test_wallpaper_cancel_post_failure_retries_before_move_ack(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t initial =
        wallpaper_carousel_message(100U, 0U, 3U);
    initial.sequence = 470U;
    wallpaper_controller_state(&initial);
    wallpaper_finish_cache_warm();
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 188, 200);
    wallpaper_release(target, 188, 200);
    s_command_post_result = ESP_FAIL;
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(s_command_log[s_command_log_count - 1U]
               .payload.wallpaper_select.item_id == 100U);

    reset_command_counts();
    s_command_post_result = ESP_OK;
    app_ui_msg_t ack = initial;
    ack.sequence = 471U;
    ack.payload.wallpaper.carousel.transition_active = 1U;
    ack.payload.wallpaper.carousel.transition_direction = 1;
    ack.payload.wallpaper.carousel.transition_target_item_id = 101U;
    ack.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    wallpaper_controller_state(&ack);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(s_command_log[s_command_log_count - 1U]
               .payload.wallpaper_select.item_id == 100U);

    app_ui_msg_t cancelled = initial;
    cancelled.sequence = 472U;
    wallpaper_controller_state(&cancelled);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 300, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 1U);
    wallpaper_controller_destroy();
    wallpaper_runtime_deinit(wallpaper_runtime_shared());
}

static void test_wallpaper_full_cache_warms_before_input(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 3U);
    wallpaper_controller_state(&state);

    assert(s_wallpaper_load_count == 0U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *status = fake_lvgl_child_at(face, 2U);
    lv_obj_t *detail = fake_lvgl_child_at(face, 3U);
    assert(fake_lvgl_image_source(current) != NULL);
    assert((fake_lvgl_flags(current) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert(fake_lvgl_bg_color(target) == lv_color_black());
    assert(fake_lvgl_bg_opa(target) == LV_OPA_COVER);
    assert(strcmp(
               fake_lvgl_label_text(status),
               "Loading wallpapers") == 0);
    assert(strcmp(
               fake_lvgl_label_text(detail),
               "Preparing images") == 0);
    assert((fake_lvgl_flags(status) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert((fake_lvgl_flags(detail) & LV_OBJ_FLAG_HIDDEN) == 0U);
    reset_command_counts();
    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 180, 220);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);

    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_live_images == 2U);
    assert(s_wallpaper_peak_live_images == 2U);
    assert((fake_lvgl_flags(current) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert((fake_lvgl_flags(status) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert((fake_lvgl_flags(detail) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert(strcmp(
               s_wallpaper_load_keys[0],
               "wp_00000003.bin") == 0);
    assert(strcmp(
               s_wallpaper_load_keys[1],
               "wp_00000001.bin") == 0);
    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
}

static void test_wallpaper_cache_accepts_hidden_builtin_custom_only_set(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_carousel_message(100U, 0U, 3U);
    wallpaper_controller_state(&state);

    assert(s_wallpaper_load_count == 0U);
    assert(s_wallpaper_release_count == 0U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_load_count == 3U);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 3U);
    assert(s_wallpaper_peak_live_images == 3U);

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    assert(fake_lvgl_image_source(current) != NULL);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(current) == 0);

    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
}

static void assert_wallpaper_invalid_cache_state(
    const app_ui_msg_t *state)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    wallpaper_controller_state(state);

    assert(s_wallpaper_load_count == 0U);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 0U);
    assert(fake_lvgl_pending_async_count() == 0U);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    assert(face != NULL);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    assert(fake_lvgl_image_source(current) == NULL);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_align_x(neighbor) == 0);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 3U)),
               "Wallpaper unavailable") == 0);
    assert(strlen(fake_lvgl_label_text(
               fake_lvgl_child_at(face, 3U))) <
           WALLPAPER_VIEW_DETAIL_BYTES);

    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
}

static void test_wallpaper_cache_rejects_invalid_identity_sets(void)
{
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    state.payload.wallpaper.carousel.current.valid = 0U;
    assert_wallpaper_invalid_cache_state(&state);

    state = wallpaper_full_cache_message(10U, 1U);
    state.payload.wallpaper.carousel.current.item.item_id = 999U;
    assert_wallpaper_invalid_cache_state(&state);

    state = wallpaper_full_cache_message(10U, 1U);
    state.payload.wallpaper.carousel.current.visible_index = 1U;
    assert_wallpaper_invalid_cache_state(&state);

}

static void test_wallpaper_cache_reuses_and_loads_only_added_item(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 2U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_load_count == 2U);

    ++state.sequence;
    wallpaper_controller_state(&state);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(s_wallpaper_load_count == 2U);

    state = wallpaper_full_cache_message(10U, 3U);
    state.sequence = 3U;
    wallpaper_controller_state(&state);
    assert(s_wallpaper_load_count == 2U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_load_count == 3U);
    assert(strcmp(
               s_wallpaper_load_keys[2],
               "wp_00000003.bin") == 0);
    wallpaper_controller_destroy();
}

static void test_wallpaper_cache_delete_retains_selected_survivor(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(21U, 3U);
    state.payload.wallpaper.carousel.selected_visible_index = 2U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_live_images == 3U);

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    const lv_image_dsc_t *selected_source =
        fake_lvgl_image_source(wallpaper_current_visual(target));
    assert(selected_source != NULL);
    const size_t releases_before = s_wallpaper_release_count;

    const app_ui_wallpaper_item_t selected_item =
        state.payload.wallpaper.carousel.current.item;
    const app_ui_wallpaper_item_t next_item =
        state.payload.wallpaper.carousel.next.item;
    app_ui_msg_t refreshed = wallpaper_full_cache_message(20U, 2U);
    refreshed.sequence = state.sequence + 1U;
    refreshed.payload.wallpaper.carousel.selected_item_id = 21U;
    refreshed.payload.wallpaper.carousel.transition_target_item_id = 21U;
    refreshed.payload.wallpaper.carousel.current.item = selected_item;
    refreshed.payload.wallpaper.carousel.next.item = next_item;
    wallpaper_controller_state(&refreshed);

    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) ==
           selected_source);
    assert(s_wallpaper_live_images == 2U);
    assert(s_wallpaper_release_count == releases_before + 1U);
    assert(fake_lvgl_pending_async_count() == 0U);
    wallpaper_controller_destroy();
}

static void test_wallpaper_cache_destroy_cancels_warmup_and_reentry_reloads(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 3U);
    wallpaper_controller_state(&state);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);

    wallpaper_controller_destroy();
    fake_lvgl_fire_timers();

    assert(s_wallpaper_load_count == 0U);
    assert(s_wallpaper_live_images == 0U);
    assert(!wallpaper_runtime_shared()->initialized);
    assert(!lv_obj_is_valid(target));
    assert(fake_lvgl_live_timer_count() == 0U);

    screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 2U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_live_images == 2U);
    assert(fake_lvgl_live_timer_count() == 0U);

    wallpaper_controller_destroy();
    assert(fake_lvgl_live_timer_count() == 0U);
    fake_lvgl_fire_timers();
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_release_count == 2U);
    assert(s_wallpaper_live_images == 0U);
}

static void test_wallpaper_real_horizontal_cached_event_chain(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_full_cache_message(21U, 3U);
    message.payload.wallpaper.carousel.selected_visible_index = 2U;
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_live_images == 3U);
    assert(s_wallpaper_peak_live_images == 3U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 189, 202);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    wallpaper_move(target, 188, 203);
    wallpaper_move(target, 150, 204);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    assert(fake_lvgl_align_x(current) == -50);
    message.payload.wallpaper.carousel.transition_active = 1U;
    message.payload.wallpaper.carousel.transition_direction = 1;
    message.payload.wallpaper.carousel.transition_target_item_id = 22U;
    message.payload.wallpaper.carousel.transition_target_visible_index = 3U;
    wallpaper_controller_state(&message);
    assert(wallpaper_target(face) == target);
    assert(lv_obj_is_valid(target));
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    assert(fake_lvgl_image_source(neighbor) != NULL);
    assert(fake_lvgl_align_x(neighbor) == 414);
    assert(s_wallpaper_live_images == 3U);

    wallpaper_move(target, 120, 204);
    wallpaper_release(target, 120, 204);
    assert(fake_lvgl_active_animation_count() == 2U);
    assert(fake_lvgl_all_animations_have_duration(
        WALLPAPER_VIEW_SETTLE_MS));
    assert(fake_lvgl_align_x(current) == -80);
    assert(fake_lvgl_align_x(neighbor) == 384);
    const uint32_t clean_count = fake_lvgl_clean_call_count();
    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING;
    message.payload.wallpaper.transfer_received_bytes = 1U;
    message.payload.wallpaper.transfer_total_bytes = 2U;
    wallpaper_controller_state(&message);
    assert(wallpaper_target(face) == target);
    assert(fake_lvgl_clean_call_count() == clean_count);
    assert(fake_lvgl_active_animation_count() == 2U);
    assert(fake_lvgl_all_animations_have_duration(
        WALLPAPER_VIEW_SETTLE_MS));
    assert(fake_lvgl_align_x(current) == -80);
    assert(fake_lvgl_align_x(neighbor) == 384);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);

    reset_command_counts();
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 0U);

    app_ui_msg_t selected = wallpaper_full_cache_message(22U, 3U);
    selected.sequence = message.sequence + 1U;
    wallpaper_controller_state(&selected);
    assert(s_wallpaper_live_images == 2U);
    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
}

static void test_wallpaper_cached_drag_has_no_loader_calls(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 3U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const size_t loads_before = s_wallpaper_load_count;
    const size_t releases_before = s_wallpaper_release_count;

    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 207, 220);
    assert(fake_lvgl_image_source(neighbor) != NULL);
    assert(fake_lvgl_align_x(current) == -13);
    wallpaper_move(target, 180, 220);
    assert(fake_lvgl_align_x(current) == -40);
    wallpaper_move(target, 124, 220);
    assert(fake_lvgl_align_x(current) == -96);
    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);
    assert(fake_lvgl_bg_color(target) == lv_color_black());
    assert(fake_lvgl_bg_opa(target) == LV_OPA_COVER);

    state.payload.wallpaper.carousel.transition_active = 1U;
    state.payload.wallpaper.carousel.transition_direction = 1;
    state.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    wallpaper_controller_state(&state);
    wallpaper_release(target, 124, 220);
    fake_lvgl_finish_animations();
    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);
    wallpaper_controller_destroy();
}

static void test_wallpaper_real_horizontal_cancel_and_new_gesture(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 3U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = wallpaper_target(face);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 188, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    message.payload.wallpaper.carousel.transition_active = 1U;
    message.payload.wallpaper.carousel.transition_direction = 1;
    message.payload.wallpaper.carousel.transition_target_item_id = 101U;
    message.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    wallpaper_controller_state(&message);
    wallpaper_move(target, 150, 200);
    fake_lvgl_set_point(150, 200);
    assert(lv_obj_send_event(
               target, LV_EVENT_CANCEL, NULL) == LV_RESULT_OK);
    assert(fake_lvgl_active_animation_count() == 2U);
    assert(fake_lvgl_all_animations_have_duration(
        WALLPAPER_VIEW_SETTLE_MS));
    assert(fake_lvgl_align_x(
               wallpaper_current_visual(target)) == -50);
    assert(fake_lvgl_align_x(
               wallpaper_neighbor_visual(target)) == 414);
    reset_command_counts();
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(s_command_log[0].payload.wallpaper_select.item_id == 100U);

    ++message.sequence;
    message.payload.wallpaper.carousel.transition_active = 0U;
    message.payload.wallpaper.carousel.transition_direction = 0;
    wallpaper_controller_state(&message);
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 188, 200);
    message.payload.wallpaper.carousel.transition_active = 1U;
    message.payload.wallpaper.carousel.transition_direction = 1;
    wallpaper_controller_state(&message);
    wallpaper_move(target, 110, 200);
    wallpaper_release(target, 110, 200);
    assert(fake_lvgl_active_animation_count() == 2U);
    reset_command_counts();
    wallpaper_press(target, 200, 200);
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(s_command_log[0].payload.wallpaper_select.item_id == 100U);
    wallpaper_move(target, 212, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 0U);
    ++message.sequence;
    message.payload.wallpaper.carousel.transition_active = 0U;
    message.payload.wallpaper.carousel.transition_direction = 0;
    wallpaper_controller_state(&message);
    wallpaper_release(target, 212, 200);
    fake_lvgl_finish_animations();
    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 212, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 1U);

    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
}

static void test_wallpaper_real_one_item_and_load_failure_rebound(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 1U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = wallpaper_target(face);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 100, 200);
    wallpaper_release(target, 100, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    assert(fake_lvgl_active_animation_count() == 1U);
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 0U);

    (void)snprintf(
        s_wallpaper_fail_key, sizeof(s_wallpaper_fail_key),
        "%s", "wp_00000002.bin");
    message = wallpaper_carousel_message(100U, 0U, 2U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 188, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    assert(fake_lvgl_align_x(
               wallpaper_current_visual(target)) == 0);
    assert(fake_lvgl_image_source(
               wallpaper_neighbor_visual(target)) == NULL);
    assert(fake_lvgl_align_x(
               wallpaper_neighbor_visual(target)) == 0);
    message.payload.wallpaper.carousel.transition_active = 1U;
    message.payload.wallpaper.carousel.transition_direction = 1;
    message.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    wallpaper_controller_state(&message);
    wallpaper_move(target, 100, 200);
    wallpaper_release(target, 100, 200);
    assert(s_wallpaper_live_images == 1U);
    assert(fake_lvgl_active_animation_count() == 1U);
    reset_command_counts();
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 0U);
    assert(fake_lvgl_align_x(
               wallpaper_current_visual(target)) == 0);
    assert(fake_lvgl_image_source(
               wallpaper_neighbor_visual(target)) == NULL);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 3U)),
               "Wallpaper unavailable") == 0);

    s_wallpaper_fail_key[0] = '\0';
    message.payload.wallpaper.carousel.transition_active = 0U;
    wallpaper_controller_state(&message);
    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 188, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    assert(fake_lvgl_align_x(
               wallpaper_current_visual(target)) == 0);
    assert(fake_lvgl_image_source(
               wallpaper_neighbor_visual(target)) == NULL);
    wallpaper_controller_destroy();
}

static void test_wallpaper_horizontal_requires_ready_admitted_neighbor(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    (void)snprintf(
        s_wallpaper_fail_key, sizeof(s_wallpaper_fail_key),
        "%s", "wp_00000001.bin");
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const size_t failed_loads = s_wallpaper_load_count;
    const size_t failed_releases = s_wallpaper_release_count;
    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 188, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(neighbor) == 0);
    state.payload.wallpaper.carousel.transition_active = 1U;
    state.payload.wallpaper.carousel.transition_direction = 1;
    state.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    wallpaper_controller_state(&state);
    wallpaper_move(target, 140, 200);
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(neighbor) == 0);
    wallpaper_release(target, 188, 200);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_x(current) == 0);
    assert(s_wallpaper_load_count == failed_loads);
    assert(s_wallpaper_release_count == failed_releases);
    wallpaper_controller_destroy();

    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    state = wallpaper_full_cache_message(10U, 1U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    face = fake_lvgl_child_at(screen, 0U);
    target = wallpaper_target(face);
    current = wallpaper_current_visual(target);
    neighbor = wallpaper_neighbor_visual(target);
    const size_t rejected_loads = s_wallpaper_load_count;
    const size_t rejected_releases = s_wallpaper_release_count;

    s_command_post_result = ESP_FAIL;
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 188, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    assert(fake_lvgl_align_x(
               wallpaper_current_visual(target)) == 0);
    assert(fake_lvgl_image_source(
               wallpaper_neighbor_visual(target)) == NULL);
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(neighbor) == 0);
    s_command_post_result = ESP_OK;
    wallpaper_release(target, 188, 200);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_x(current) == 0);
    assert(s_wallpaper_load_count == rejected_loads);
    assert(s_wallpaper_release_count == rejected_releases);
    wallpaper_controller_destroy();
}

static void test_wallpaper_authoritative_mismatch_rebounds_fail_closed(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 3U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const size_t loads_before = s_wallpaper_load_count;
    const size_t releases_before = s_wallpaper_release_count;

    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 180, 220);
    assert(fake_lvgl_image_source(neighbor) != NULL);
    assert(fake_lvgl_align_x(current) == -40);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);

    state.payload.wallpaper.carousel.transition_active = 1U;
    state.payload.wallpaper.carousel.transition_direction = -1;
    state.payload.wallpaper.carousel.transition_target_visible_index =
        state.payload.wallpaper.carousel.total_count;
    wallpaper_controller_state(&state);
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(neighbor) == 0);

    wallpaper_move(target, 124, 220);
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(neighbor) == 0);
    wallpaper_release(target, 124, 220);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(neighbor) == 0);
    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);
    wallpaper_controller_destroy();
}

static void test_wallpaper_ready_authoritative_mismatch_rebinds_from_cache(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 3U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const size_t loads_before = s_wallpaper_load_count;
    const size_t releases_before = s_wallpaper_release_count;

    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 180, 220);
    const void *provisional_source =
        fake_lvgl_image_source(neighbor);
    assert(provisional_source != NULL);
    assert(fake_lvgl_align_x(current) == -40);

    state.payload.wallpaper.carousel.transition_active = 1U;
    state.payload.wallpaper.carousel.transition_direction = 1;
    state.payload.wallpaper.carousel.transition_target_visible_index = 3U;
    wallpaper_controller_state(&state);
    const void *authoritative_source =
        fake_lvgl_image_source(neighbor);
    assert(authoritative_source != NULL);
    assert(authoritative_source != provisional_source);
    assert(fake_lvgl_align_x(current) == -40);
    assert(fake_lvgl_align_x(neighbor) == 424);
    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);

    assert(lv_obj_send_event(
               target, LV_EVENT_CANCEL, NULL) == LV_RESULT_OK);
    fake_lvgl_finish_animations();
    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);
    wallpaper_controller_destroy();
}

static void test_wallpaper_uncached_authoritative_identity_fails_closed(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 3U);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const size_t loads_before = s_wallpaper_load_count;
    const size_t releases_before = s_wallpaper_release_count;

    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 180, 220);
    assert(fake_lvgl_image_source(neighbor) != NULL);
    assert(fake_lvgl_align_x(current) == -40);

    (*wallpaper_test_item_at(&state, 1U)).item_id = 99U;
    (void)snprintf(
        (*wallpaper_test_item_at(&state, 1U)).blob_key,
        sizeof((*wallpaper_test_item_at(&state, 1U)).blob_key),
        "%s", "wp_00000099.bin");
    state.payload.wallpaper.carousel.transition_active = 1U;
    state.payload.wallpaper.carousel.transition_direction = 1;
    state.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    wallpaper_controller_state(&state);

    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(neighbor) == 0);
    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);
    wallpaper_controller_destroy();
}

static void test_wallpaper_cached_reverse_gesture_has_no_loader_calls(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(21U, 3U);
    state.payload.wallpaper.carousel.selected_visible_index = 2U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const size_t loads_before = s_wallpaper_load_count;
    const size_t releases_before = s_wallpaper_release_count;

    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 180, 220);
    const void *next_source = fake_lvgl_image_source(neighbor);
    assert(next_source != NULL);
    state.payload.wallpaper.carousel.transition_active = 1U;
    state.payload.wallpaper.carousel.transition_direction = 1;
    state.payload.wallpaper.carousel.transition_target_visible_index = 3U;
    wallpaper_controller_state(&state);
    assert(lv_obj_send_event(
               target, LV_EVENT_CANCEL, NULL) == LV_RESULT_OK);
    fake_lvgl_finish_animations();

    ++state.sequence;
    state.payload.wallpaper.carousel.transition_active = 0U;
    state.payload.wallpaper.carousel.transition_direction = 0;
    state.payload.wallpaper.carousel.transition_target_visible_index = 0U;
    wallpaper_controller_state(&state);
    reset_command_counts();
    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 260, 220);
    const void *previous_source = fake_lvgl_image_source(neighbor);
    assert(previous_source != NULL);
    assert(previous_source != next_source);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 1U);
    wallpaper_release(target, 260, 220);
    fake_lvgl_finish_animations();
    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);
    wallpaper_controller_destroy();
}

static void test_wallpaper_commit_keeps_target_visible_until_select_ack(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t initial =
        wallpaper_carousel_message(100U, 0U, 3U);
    initial.sequence = 100U;
    wallpaper_controller_state(&initial);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const void *previous_source =
        fake_lvgl_image_source(current);
    assert(previous_source != NULL);

    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 100, 220);
    const void *target_source =
        fake_lvgl_image_source(neighbor);
    assert(target_source != NULL);
    assert(target_source != previous_source);

    app_ui_msg_t transition = initial;
    transition.sequence = 101U;
    transition.payload.wallpaper.carousel.transition_active = 1U;
    transition.payload.wallpaper.carousel.transition_direction = 1;
    transition.payload.wallpaper.carousel.transition_target_item_id = 101U;
    transition.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    wallpaper_controller_state(&transition);

    wallpaper_release(target, 100, 220);
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(s_command_log[s_command_log_count - 1U]
               .payload.wallpaper_select.item_id == 101U);

    /*
     * The task has not acknowledged SELECT yet.  The settled target must
     * remain at x=0; replaying the deferred transition snapshot here would
     * put the previous image back at x=0 for one visible frame.
     */
    const bool target_is_visible =
        (fake_lvgl_image_source(current) == target_source &&
         fake_lvgl_align_x(current) == 0 &&
         (fake_lvgl_flags(current) & LV_OBJ_FLAG_HIDDEN) == 0U) ||
        (fake_lvgl_image_source(neighbor) == target_source &&
         fake_lvgl_align_x(neighbor) == 0 &&
         (fake_lvgl_flags(neighbor) & LV_OBJ_FLAG_HIDDEN) == 0U);
    const bool previous_is_visible =
        (fake_lvgl_image_source(current) == previous_source &&
         fake_lvgl_align_x(current) == 0 &&
         (fake_lvgl_flags(current) & LV_OBJ_FLAG_HIDDEN) == 0U) ||
        (fake_lvgl_image_source(neighbor) == previous_source &&
         fake_lvgl_align_x(neighbor) == 0 &&
         (fake_lvgl_flags(neighbor) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(target_is_visible);
    assert(!previous_is_visible);

    app_ui_msg_t selected =
        wallpaper_carousel_message(101U, 1U, 3U);
    selected.sequence = 102U;
    wallpaper_controller_state(&selected);
    assert(fake_lvgl_image_source(current) == target_source);
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    wallpaper_controller_destroy();
}

static void test_wallpaper_interaction_fence_defers_latest_cache_state(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t initial = wallpaper_full_cache_message(10U, 2U);
    initial.sequence = UINT32_MAX - 2U;
    wallpaper_controller_state(&initial);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 2U);

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const void *current_source = fake_lvgl_image_source(current);
    const uint32_t labels_before =
        fake_lvgl_label_set_text_count();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 120, 200);
    const void *neighbor_source =
        fake_lvgl_image_source(neighbor);
    assert(neighbor_source != NULL);
    assert(fake_lvgl_align_x(current) == -80);
    assert(fake_lvgl_align_x(neighbor) == 384);

    app_ui_msg_t ack = initial;
    ack.sequence = UINT32_MAX - 1U;
    ack.payload.wallpaper.carousel.transition_active = 1U;
    ack.payload.wallpaper.carousel.transition_direction = 1;
    ack.payload.wallpaper.carousel.transition_target_item_id = 20U;
    ack.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    wallpaper_controller_state(&ack);

    app_ui_msg_t upload = wallpaper_full_cache_message(10U, 3U);
    upload.sequence = UINT32_MAX;
    upload.payload.wallpaper.carousel.transition_active = 1U;
    upload.payload.wallpaper.carousel.transition_direction = 1;
    upload.payload.wallpaper.carousel.transition_target_item_id = 20U;
    upload.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    upload.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING;
    upload.payload.wallpaper.transfer_received_bytes = 1U;
    upload.payload.wallpaper.transfer_total_bytes = 2U;
    wallpaper_controller_state(&upload);

    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 2U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_label_set_text_count() == labels_before);
    assert(fake_lvgl_image_source(current) == current_source);
    assert(fake_lvgl_image_source(neighbor) == neighbor_source);
    assert(fake_lvgl_align_x(current) == -80);
    assert(fake_lvgl_align_x(neighbor) == 384);

    wallpaper_release(target, 120, 200);
    assert(fake_lvgl_active_animation_count() == 2U);
    app_ui_msg_t latest = wallpaper_full_cache_message(20U, 2U);
    latest.sequence = 0U;
    latest.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&latest, 2U)).item_id = 22U;
    (void)snprintf(
        (*wallpaper_test_item_at(&latest, 2U)).blob_key,
        sizeof((*wallpaper_test_item_at(&latest, 2U)).blob_key),
        "%s", "wp_00000003.bin");
    latest.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_ERROR;
    latest.payload.wallpaper.error_code =
        APP_UI_WALLPAPER_ERROR_TIMEOUT;
    wallpaper_controller_state(&latest);

    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 2U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_label_set_text_count() == labels_before);
    assert(fake_lvgl_image_source(current) == current_source);
    assert(fake_lvgl_image_source(neighbor) == neighbor_source);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);

    reset_command_counts();
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 0U);
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_release_count == 1U);
    assert(s_wallpaper_live_images == 1U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_load_count == 3U);
    assert(s_wallpaper_release_count == 1U);
    assert(s_wallpaper_live_images == 2U);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 3U)),
               "Transfer timed out") == 0);
    wallpaper_controller_destroy();
}

static void test_wallpaper_interaction_fence_preserves_delete_ack(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 200U;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    const uint32_t labels_before =
        fake_lvgl_label_set_text_count();

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    state.sequence = 201U;
    state.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    wallpaper_controller_state(&state);
    assert(fake_lvgl_label_set_text_count() == labels_before);
    assert(s_wallpaper_load_count == 1U);
    assert(s_wallpaper_release_count == 0U);
    assert(fake_lvgl_align_y(current) == 72);

    wallpaper_release(target, 200, 272);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 1U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);
    wallpaper_controller_destroy();
}

static void test_wallpaper_delete_pending_waits_for_real_settle(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t initial = wallpaper_full_cache_message(10U, 2U);
    initial.sequence = 220U;
    wallpaper_controller_state(&initial);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 2U);

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const void *current_source = fake_lvgl_image_source(current);
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 120, 200);
    const void *neighbor_source =
        fake_lvgl_image_source(neighbor);
    assert(neighbor_source != NULL);
    const uint32_t labels_before =
        fake_lvgl_label_set_text_count();

    app_ui_msg_t pressed_pending = initial;
    pressed_pending.sequence = 221U;
    pressed_pending.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_PENDING;
    wallpaper_controller_state(&pressed_pending);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(fake_lvgl_label_set_text_count() == labels_before);
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 2U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_image_source(current) == current_source);
    assert(fake_lvgl_image_source(neighbor) == neighbor_source);
    assert(fake_lvgl_align_x(current) == -80);
    assert(fake_lvgl_align_x(neighbor) == 384);

    wallpaper_release(target, 120, 200);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_active_animation_count() == 0U);
    app_ui_msg_t pending =
        wallpaper_full_cache_message(10U, 3U);
    pending.sequence = 222U;
    pending.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_PENDING;
    wallpaper_controller_state(&pending);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(fake_lvgl_label_set_text_count() == labels_before);
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 2U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_image_source(current) == current_source);
    assert(fake_lvgl_image_source(neighbor) == neighbor_source);
    assert(fake_lvgl_align_x(current) == -80);
    assert(fake_lvgl_align_x(neighbor) == 384);

    fake_lvgl_fire_timers();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 2U);
    app_ui_msg_t latest = wallpaper_full_cache_message(10U, 2U);
    latest.sequence = 223U;
    (*wallpaper_test_item_at(&latest, 2U)).item_id = 22U;
    (void)snprintf(
        (*wallpaper_test_item_at(&latest, 2U)).blob_key,
        sizeof((*wallpaper_test_item_at(&latest, 2U)).blob_key),
        "%s", "wp_00000003.bin");
    latest.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_PENDING;
    wallpaper_controller_state(&latest);
    assert(fake_lvgl_active_animation_count() == 2U);
    assert(fake_lvgl_label_set_text_count() == labels_before);
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 2U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_image_source(current) == current_source);
    assert(fake_lvgl_image_source(neighbor) == neighbor_source);
    assert(fake_lvgl_align_x(current) == -80);
    assert(fake_lvgl_align_x(neighbor) == 384);

    reset_command_counts();
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(s_command_log[0].payload.wallpaper_select.item_id ==
           10U);
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_release_count == 1U);
    assert(s_wallpaper_live_images == 1U);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_load_count == 3U);
    assert(s_wallpaper_release_count == 1U);
    assert(s_wallpaper_live_images == 2U);
    wallpaper_controller_destroy();
}

static void test_leave_rejects_state_until_fresh_visit(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    state.sequence = 500U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_controller_leave();
    ++state.sequence;
    wallpaper_controller_state(&state);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(!wallpaper_controller_visit_active());
    wallpaper_controller_destroy();
    lv_obj_delete(first);

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    ++state.sequence;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &snapshot));
    assert(snapshot.state_sequence == 502U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(second);
}

static void test_destroy_deinits_and_rejects_all_late_state(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    state.sequence = 400U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_live_images == 1U);

    wallpaper_controller_destroy();
    assert(!wallpaper_controller_visit_active());
    assert(!wallpaper_runtime_shared()->initialized);
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    assert(fake_lvgl_live_timer_count() == 0U);
    const size_t loads = s_wallpaper_load_count;
    const size_t releases = s_wallpaper_release_count;
    const size_t commands = s_command_log_count;

    state.sequence = 401U;
    wallpaper_controller_state(&state);
    assert(s_wallpaper_load_count == loads);
    assert(s_wallpaper_release_count == releases);
    assert(s_command_log_count == commands);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(!wallpaper_runtime_shared()->initialized);
    lv_obj_delete(screen);
}

static void test_direct_exit_reentry_requires_fresh_build_and_enter(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_pop_exit_count = 0U;
    s_pop_exit_result = ESP_OK;
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    state.sequence = 500U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();

    app_ui_msg_t exit_state = state;
    exit_state.sequence = 501U;
    exit_state.payload.wallpaper.page = 0U;
    wallpaper_controller_state(&exit_state);
    assert(s_pop_exit_count == 1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(!wallpaper_controller_visit_active());
    assert(!wallpaper_runtime_shared()->initialized);
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(first);

    const size_t commands_after_destroy = s_command_log_count;
    state.sequence = 502U;
    wallpaper_controller_state(&state);
    assert(s_command_log_count == commands_after_destroy);
    assert(fake_lvgl_pending_async_count() == 0U);

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    state.sequence = 503U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &snapshot));
    assert(snapshot.state_sequence == 503U);
    assert(snapshot.selected_item_id == 10U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(second);
}

static void test_wallpaper_cancel_is_queued_before_task_snapshot(void)
{
    for (uint8_t cancel_case = 0U;
         cancel_case < 2U; ++cancel_case) {
        fake_lvgl_reset();
        reset_command_counts();
        reset_wallpaper_image_fake();
        lv_obj_t *screen = lv_obj_create(NULL);
        build_and_enter_wallpaper_controller(screen);
        lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
        app_ui_msg_t message =
            wallpaper_carousel_message(100U, 0U, 3U);
        wallpaper_controller_state(&message);
        wallpaper_finish_cache_warm();
        lv_obj_t *target = wallpaper_target(face);

        reset_command_counts();
        wallpaper_press(target, 200, 200);
        wallpaper_move(target, 188, 200);
        assert(s_command_log_count == 3U);
        assert(s_command_log[2U].type ==
               APP_UI_CMD_WALLPAPER_NEXT_PAGE);
        if (cancel_case == 0U) {
            fake_lvgl_set_point(188, 200);
            assert(lv_obj_send_event(
                       target, LV_EVENT_CANCEL, NULL) ==
                   LV_RESULT_OK);
        } else {
            wallpaper_release(target, 188, 200);
        }
        assert(fake_lvgl_active_animation_count() == 2U);
        fake_lvgl_finish_animations();
        assert(s_command_log_count == 4U);
        assert(s_command_log[3U].type ==
               APP_UI_CMD_WALLPAPER_SELECT);
        assert(s_command_log[3U].payload.wallpaper_select.item_id ==
               100U);

        message.payload.wallpaper.carousel.transition_active = 1U;
        message.payload.wallpaper.carousel.transition_direction = 1;
        message.payload.wallpaper.carousel.transition_target_visible_index =
            1U;
        wallpaper_controller_state(&message);
        assert(s_wallpaper_live_images == 3U);
        message.payload.wallpaper.carousel.transition_active = 0U;
        message.payload.wallpaper.carousel.transition_direction = 0;
        wallpaper_controller_state(&message);
        assert(s_wallpaper_live_images == 3U);
        wallpaper_controller_destroy();
    }
}

static void test_wallpaper_commit_waits_for_task_snapshot(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 2U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = wallpaper_target(face);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 120, 200);
    wallpaper_release(target, 120, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_align_x(
               wallpaper_current_visual(target)) == -80);

    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_ERROR;
    message.payload.wallpaper.error_code =
        APP_UI_WALLPAPER_ERROR_TIMEOUT;
    wallpaper_controller_state(&message);
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_align_x(
               wallpaper_current_visual(target)) == -80);

    message.payload.wallpaper.carousel.transition_active = 1U;
    message.payload.wallpaper.carousel.transition_direction = 1;
    message.payload.wallpaper.carousel.transition_target_item_id = 101U;
    message.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    wallpaper_controller_state(&message);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 2U);
    assert(fake_lvgl_align_x(
               wallpaper_current_visual(target)) == -80);
    assert(fake_lvgl_align_x(
               wallpaper_neighbor_visual(target)) == 384);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    reset_command_counts();
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 0U);
    wallpaper_controller_destroy();
}

static void test_wallpaper_ack_timeout_rebounds_silent_transition(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 2U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = wallpaper_target(face);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 120, 200);
    wallpaper_release(target, 120, 200);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_active_animation_count() == 0U);
    reset_command_counts();
    fake_lvgl_fire_timers();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 2U);
    assert(fake_lvgl_align_x(
               wallpaper_current_visual(target)) == -80);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_x(
               wallpaper_current_visual(target)) == 0);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(s_command_log[0].payload.wallpaper_select.item_id ==
           100U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    wallpaper_controller_destroy();
}

static void test_wallpaper_ack_timer_lifecycle_is_idempotent(void)
{
    for (uint8_t lifecycle_case = 0U;
         lifecycle_case < 4U; ++lifecycle_case) {
        fake_lvgl_reset();
        reset_command_counts();
        reset_wallpaper_image_fake();
        lv_obj_t *screen = lv_obj_create(NULL);
        build_and_enter_wallpaper_controller(screen);
        lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
        app_ui_msg_t message =
            wallpaper_carousel_message(100U, 0U, 2U);
        wallpaper_controller_state(&message);
        wallpaper_finish_cache_warm();
        lv_obj_t *target = wallpaper_target(face);
        wallpaper_press(target, 200, 200);
        wallpaper_move(target, 120, 200);
        wallpaper_release(target, 120, 200);
        assert(fake_lvgl_live_timer_count() == 1U);
        reset_command_counts();

        if (lifecycle_case == 0U) {
            message.payload.wallpaper.delete_state =
                APP_UI_WALLPAPER_DELETE_PENDING;
            wallpaper_controller_state(&message);
            assert(fake_lvgl_align_x(
                       wallpaper_current_visual(target)) == -80);
            assert(s_command_counts[
                       APP_UI_CMD_WALLPAPER_SELECT] == 0U);
            assert(fake_lvgl_live_timer_count() == 1U);
            fake_lvgl_fire_timers();
            assert(fake_lvgl_active_animation_count() == 2U);
            fake_lvgl_finish_animations();
            assert(fake_lvgl_align_x(
                       wallpaper_current_visual(target)) == 0);
            assert(s_command_counts[
                       APP_UI_CMD_WALLPAPER_SELECT] == 1U);
        } else if (lifecycle_case == 1U) {
            wallpaper_press(target, 200, 200);
            assert(fake_lvgl_align_x(
                       wallpaper_current_visual(target)) == 0);
            assert(s_command_counts[
                       APP_UI_CMD_WALLPAPER_SELECT] == 1U);
        } else if (lifecycle_case == 2U) {
            assert(lv_obj_send_event(
                       target, LV_EVENT_CANCEL, NULL) ==
                   LV_RESULT_OK);
            assert(fake_lvgl_active_animation_count() == 2U);
            fake_lvgl_finish_animations();
            assert(fake_lvgl_align_x(
                       wallpaper_current_visual(target)) == 0);
            assert(s_command_counts[
                       APP_UI_CMD_WALLPAPER_SELECT] == 1U);
        } else {
            wallpaper_controller_leave();
        }
        assert(fake_lvgl_live_timer_count() == 0U);
        fake_lvgl_fire_timers();
        assert(fake_lvgl_live_timer_count() == 0U);
        wallpaper_controller_destroy();
    }
}

static void test_wallpaper_real_direction_reversal_rebounds(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 3U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const size_t loads_before = s_wallpaper_load_count;
    const size_t releases_before = s_wallpaper_release_count;

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 188, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    const void *next_source = fake_lvgl_image_source(neighbor);
    assert(next_source != NULL);

    wallpaper_move(target, 300, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 0U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    assert(wallpaper_runtime_shared()->pending_item_id == 101U);
    assert(wallpaper_runtime_shared()->pending_direction == 1);
    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);

    wallpaper_move(target, 320, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 0U);

    wallpaper_move(target, 100, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 0U);
    assert(wallpaper_runtime_shared()->pending_item_id == 101U);
    assert(wallpaper_runtime_shared()->pending_direction == 1);
    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);

    wallpaper_move(target, 80, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    wallpaper_release(target, 80, 200);
    fake_lvgl_finish_animations();
    wallpaper_controller_destroy();
}

static void test_wallpaper_real_vertical_delete_and_pending_precedence(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 2U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 271);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
    wallpaper_move(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    assert(fake_lvgl_align_y(current) == 72);
    wallpaper_release(target, 200, 272);
    assert(lv_obj_send_event(
               target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 0U);
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);

    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_ERROR;
    message.payload.wallpaper.error_code =
        APP_UI_WALLPAPER_ERROR_TIMEOUT;
    wallpaper_controller_state(&message);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);

    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_READY;
    message.payload.wallpaper.error_code =
        APP_UI_WALLPAPER_ERROR_NONE;
    wallpaper_controller_state(&message);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 1U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);
    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING;
    message.payload.wallpaper.transfer_received_bytes = 1U;
    message.payload.wallpaper.transfer_total_bytes = 2U;
    wallpaper_controller_state(&message);
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);
    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_READY;
    message.payload.wallpaper.transfer_received_bytes = 0U;
    message.payload.wallpaper.transfer_total_bytes = 0U;
    wallpaper_controller_state(&message);
    reset_command_counts();
    assert(lv_obj_send_event(
               target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);
    wallpaper_move(target, 200, 180);
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX - 20);
    wallpaper_release(target, 200, 180);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 0U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);

    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_CLOSED;
    wallpaper_controller_state(&message);
    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 170, 200);
    assert(fake_lvgl_align_x(current) == -30);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_PENDING;
    wallpaper_controller_state(&message);
    assert(fake_lvgl_align_x(current) == -30);
    assert(fake_lvgl_active_animation_count() == 0U);
    reset_command_counts();
    wallpaper_move(target, 100, 300);
    assert(fake_lvgl_align_x(current) == -30);
    wallpaper_release(target, 100, 300);
    assert(fake_lvgl_active_animation_count() == 2U);
    assert(lv_obj_send_event(
               target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 0U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_align_y(current) == 0);
    wallpaper_controller_destroy();
}

static void test_wallpaper_drag_trailing_click_preserves_reveal(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 2U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);

    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    wallpaper_controller_state(&message);
    wallpaper_release(target, 200, 272);
    assert(lv_obj_send_event(
               target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 0U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_release(target, 200, 200);
    assert(lv_obj_send_event(
               target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);

    wallpaper_controller_destroy();
}

static void test_wallpaper_carousel_initial_full_cache(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);

    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 3U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_load_count == 3U);
    assert(s_wallpaper_live_images == 3U);
    assert(s_wallpaper_peak_live_images == 3U);

    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
}

static void test_wallpaper_legacy_gesture_cannot_bypass_thresholds(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 2U);
    wallpaper_controller_state(&message);
    lv_obj_t *target = wallpaper_target(face);
    assert(fake_lvgl_event_count(
               target, LV_EVENT_GESTURE) == 0U);

    reset_command_counts();
    fake_lvgl_set_gesture_dir(LV_DIR_LEFT);
    assert(lv_obj_send_event(
               target, LV_EVENT_GESTURE, NULL) == LV_RESULT_OK);
    fake_lvgl_set_gesture_dir(LV_DIR_BOTTOM);
    assert(lv_obj_send_event(
               target, LV_EVENT_GESTURE, NULL) == LV_RESULT_OK);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
    wallpaper_controller_destroy();
}

static void test_wallpaper_layout_contract_is_round_safe(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 2U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();

    lv_obj_t *target = wallpaper_target(face);
    assert(fake_lvgl_width(face) == 358);
    assert(fake_lvgl_height(face) == 358);
    assert(fake_lvgl_width(target) == 358);
    assert(fake_lvgl_height(target) == 358);
    assert(fake_lvgl_width(wallpaper_current_visual(target)) == 358);
    assert(fake_lvgl_height(wallpaper_current_visual(target)) == 358);

    lv_obj_t *footer = fake_lvgl_child_at(face, 1U);
    lv_obj_t *status = fake_lvgl_child_at(face, 2U);
    lv_obj_t *detail = fake_lvgl_child_at(face, 3U);
    lv_obj_t *progress = fake_lvgl_child_at(face, 4U);
    lv_obj_t *delete_panel = fake_lvgl_child_at(face, 5U);
    assert((fake_lvgl_flags(footer) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert((fake_lvgl_flags(status) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert((fake_lvgl_flags(detail) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert((fake_lvgl_flags(progress) & LV_OBJ_FLAG_HIDDEN) != 0U);
    assert(fake_lvgl_align(progress) == LV_ALIGN_TOP_MID);
    assert(fake_lvgl_align_x(progress) == 130);
    assert(fake_lvgl_align_y(progress) == 84);
    assert(fake_lvgl_width(progress) == 32);
    assert(fake_lvgl_height(progress) == 32);
    assert(fake_lvgl_align(delete_panel) == LV_ALIGN_TOP_MID);
    assert(fake_lvgl_align_y(delete_panel) == 67);
    assert((fake_lvgl_flags(delete_panel) &
            LV_OBJ_FLAG_HIDDEN) != 0U);

    wallpaper_test_clear_carousel(&message);
    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_CLOSED;
    ++message.sequence;
    wallpaper_controller_state(&message);
    lv_obj_t *empty_icon = fake_lvgl_child_at(face, 6U);
    assert(fake_lvgl_align(empty_icon) == LV_ALIGN_CENTER);
    assert(fake_lvgl_align_x(empty_icon) == 0);
    assert(fake_lvgl_align_y(empty_icon) == -58);
    assert(fake_lvgl_width(empty_icon) == 84);
    assert(fake_lvgl_height(empty_icon) == 64);
    assert((fake_lvgl_flags(empty_icon) &
            LV_OBJ_FLAG_HIDDEN) == 0U);
    wallpaper_controller_destroy();
}

static void test_wallpaper_drag_direction_lock(void)
{
    wallpaper_view_drag_t drag = {0};
    wallpaper_view_drag_begin(&drag, 100, 100);
    assert(
        wallpaper_view_drag_update(&drag, 89, 102) ==
        WALLPAPER_VIEW_DRAG_UNDECIDED);
    assert(drag.offset == 0);
    assert(
        wallpaper_view_drag_update(&drag, 88, 103) ==
        WALLPAPER_VIEW_DRAG_HORIZONTAL);
    assert(drag.offset == -12);
    assert(drag.navigation_direction == 1);
    wallpaper_view_drag_begin(&drag, 100, 100);
    assert(
        wallpaper_view_drag_update(&drag, 96, 112) ==
        WALLPAPER_VIEW_DRAG_VERTICAL);
    assert(drag.offset == 12);
}

static void test_wallpaper_carousel_neighbor_complete_and_cancel(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);

    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 3U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    message.payload.wallpaper.carousel.transition_active = 1U;
    message.payload.wallpaper.carousel.transition_direction = 1;
    message.payload.wallpaper.carousel.transition_target_visible_index = 1U;
    wallpaper_controller_state(&message);
    assert(s_wallpaper_load_count == 3U);
    assert(s_wallpaper_live_images == 3U);
    assert(s_wallpaper_peak_live_images == 3U);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    const void *forward_source =
        fake_lvgl_image_source(neighbor);
    assert(fake_lvgl_image_source(current) != NULL);
    assert(forward_source != NULL);
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_align_x(neighbor) == 464);

    message = wallpaper_carousel_message(101U, 1U, 3U);
    message.sequence = 1U;
    wallpaper_controller_state(&message);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 3U);
    assert(fake_lvgl_image_source(current) == forward_source);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(current) == 0);

    message.payload.wallpaper.carousel.transition_active = 1U;
    message.payload.wallpaper.carousel.transition_direction = -1;
    message.payload.wallpaper.carousel.transition_target_visible_index = 0U;
    wallpaper_controller_state(&message);
    assert(s_wallpaper_load_count == 3U);
    assert(s_wallpaper_live_images == 3U);
    const void *reverse_source =
        fake_lvgl_image_source(neighbor);
    assert(reverse_source != NULL);
    assert(fake_lvgl_align_x(neighbor) == -464);
    message.payload.wallpaper.carousel.transition_active = 0U;
    message.payload.wallpaper.carousel.transition_direction = 0;
    wallpaper_controller_state(&message);
    assert(s_wallpaper_release_count == 0U);
    assert(s_wallpaper_live_images == 3U);
    assert(reverse_source != forward_source);
    assert(fake_lvgl_image_source(current) == forward_source);
    assert(fake_lvgl_image_source(neighbor) == NULL);
    assert(fake_lvgl_align_x(current) == 0);
    assert(fake_lvgl_pending_async_count() == 0U);

    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_peak_live_images == 3U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
}

static void test_wallpaper_carousel_repeated_wrap_stays_bounded(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);

    app_ui_msg_t message =
        wallpaper_full_cache_message(10U, 3U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    lv_obj_t *neighbor = wallpaper_neighbor_visual(target);
    for (size_t iteration = 0U; iteration < 12U; ++iteration) {
        const bool wrap_to_last =
            message.payload.wallpaper.carousel.selected_item_id == 10U;
        const uint32_t target_id = wrap_to_last ? 22U : 10U;
        const uint16_t target_index = wrap_to_last ? 3U : 0U;
        message.payload.wallpaper.carousel.transition_active = 1U;
        message.payload.wallpaper.carousel.transition_direction =
            wrap_to_last ? -1 : 1;
        message.payload.wallpaper.carousel.transition_target_item_id =
            target_id;
        message.payload.wallpaper.carousel.transition_target_visible_index =
            target_index;
        wallpaper_controller_state(&message);
        assert(s_wallpaper_live_images <= 3U);
        assert(s_wallpaper_peak_live_images <= 3U);
        const void *target_source =
            fake_lvgl_image_source(neighbor);
        assert(target_source != NULL);
        assert(fake_lvgl_align_x(current) == 0);
        assert(fake_lvgl_align_x(neighbor) ==
               (wrap_to_last ? -464 : 464));

        app_ui_msg_t selected =
            wallpaper_full_cache_message(target_id, 3U);
        selected.sequence = message.sequence + 1U;
        message = selected;
        wallpaper_controller_state(&message);
        wallpaper_finish_cache_warm();
        assert(s_wallpaper_live_images <= 3U);
        assert(s_wallpaper_peak_live_images <= 3U);
        assert(fake_lvgl_pending_async_count() == 0U);
        assert(fake_lvgl_image_source(current) == target_source);
        assert(fake_lvgl_image_source(neighbor) == NULL);
        assert(fake_lvgl_align_x(current) == 0);
    }
    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
}

static void test_carousel_release_and_fresh_visit_are_balanced(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    app_ui_msg_t state = wallpaper_carousel_message(100U, 0U, 3U);
    state.sequence = 510U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_live_images == 3U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(first);

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    state = wallpaper_carousel_message(200U, 0U, 1U);
    state.sequence = 511U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_live_images == 1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(second);
}

static lv_obj_t *wallpaper_delete_button(lv_obj_t *face)
{
    lv_obj_t *panel = fake_lvgl_child_at(face, 5U);
    assert(panel != NULL);
    lv_obj_t *button = fake_lvgl_child_at(panel, 0U);
    assert(button != NULL);
    return button;
}

static void test_wallpaper_delete_second_tap_only_and_busy_suppression(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 1U);

    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    lv_obj_t *target = fake_lvgl_child_at(face, 0U);
    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);

    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    ++message.sequence;
    wallpaper_controller_state(&message);
    wallpaper_release(target,200,272);
    fake_lvgl_finish_animations();
    lv_obj_t *button = wallpaper_delete_button(face);
    reset_command_counts();
    assert(lv_obj_send_event(
               button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_ARM] == 1U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE] == 0U);

    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_ARMED;
    ++message.sequence;
    wallpaper_controller_state(&message);
    button = wallpaper_delete_button(face);
    reset_command_counts();
    assert(lv_obj_send_event(
               button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE] == 1U);
    assert(s_command_log[0].payload.wallpaper_item.item_id == 100U);

    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_PENDING;
    ++message.sequence;
    wallpaper_controller_state(&message);
    button = wallpaper_delete_button(face);
    reset_command_counts();
    assert(lv_obj_send_event(
               button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE] == 0U);

    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_ARMED;
    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING;
    ++message.sequence;
    wallpaper_controller_state(&message);
    button = wallpaper_delete_button(face);
    reset_command_counts();
    assert(lv_obj_send_event(
               button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE] == 0U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_ARM] == 0U);

    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_live_images == 0U);
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
}

static void test_wallpaper_empty_compiled_swipe_and_hold_routes(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);

    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 1U);
    (*wallpaper_test_item_at(&message, 0U)).kind =
        APP_UI_WALLPAPER_ITEM_BUILT_IN;
    (*wallpaper_test_item_at(&message, 0U)).blob_key[0] = '\0';
    wallpaper_controller_state(&message);
    assert(s_wallpaper_load_count == 0U);
    assert(s_wallpaper_live_images == 0U);
    wallpaper_test_clear_carousel(&message);
    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_CLOSED;
    wallpaper_controller_state(&message);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 7U)),
               "No wallpapers") == 0);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 8U)),
               "Add from EEPaki") == 0);
    assert(s_wallpaper_live_images == 0U);

    wallpaper_controller_destroy();
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
}

static void test_wallpaper_status_progress_error_and_direct_exit(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    reset_exit_navigation_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 1U);

    message.payload.wallpaper.ble_lifecycle =
        APP_UI_WALLPAPER_BLE_ACTIVE;
    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_PAIRING;
    (void)snprintf(
        message.payload.wallpaper.passkey_text,
        sizeof(message.payload.wallpaper.passkey_text),
        "%s", "004207");
    wallpaper_controller_state(&message);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 2U)),
               "Loading wallpapers") == 0);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 3U)),
               "Preparing images") == 0);
    wallpaper_finish_cache_warm();
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 2U)),
               "") == 0);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 3U)),
               "") == 0);
    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING;
    message.payload.wallpaper.transfer_received_bytes = 1U;
    message.payload.wallpaper.transfer_total_bytes = 2U;
    ++message.sequence;
    wallpaper_controller_state(&message);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 3U)),
               "Transfer 50%") == 0);
    assert(fake_lvgl_arc_value(
               fake_lvgl_child_at(face, 4U)) == 50);
    message.payload.wallpaper.transfer_received_bytes = UINT32_MAX;
    message.payload.wallpaper.transfer_total_bytes = UINT32_MAX;
    ++message.sequence;
    wallpaper_controller_state(&message);
    assert(fake_lvgl_arc_value(
               fake_lvgl_child_at(face, 4U)) == 100);

    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_ERROR;
    message.payload.wallpaper.error_code =
        APP_UI_WALLPAPER_ERROR_FLASH_FULL;
    ++message.sequence;
    wallpaper_controller_state(&message);
    const char *error = fake_lvgl_label_text(
        fake_lvgl_child_at(face, 3U));
    assert(strcmp(error, "Storage full") == 0);
    assert(strlen(error) < WALLPAPER_VIEW_DETAIL_BYTES);

    lv_obj_t *target = fake_lvgl_child_at(face, 0U);
    assert_hold_lifecycle_once(target);
    message.payload.wallpaper.exit_requested = 1U;
    s_pop_exit_result = ESP_ERR_INVALID_STATE;
    ++message.sequence;
    wallpaper_controller_state(&message);
    assert(s_pop_exit_count == 1U);
    assert(s_root_exit_count == 0U);
    assert(s_wallpaper_live_images == 1U);
    assert(lv_obj_is_valid(target));

    s_pop_exit_result = ESP_ERR_NOT_FOUND;
    s_root_exit_result = ESP_OK;
    ++message.sequence;
    wallpaper_controller_state(&message);
    assert(s_pop_exit_count == 2U);
    assert(s_root_exit_count == 1U);
    assert(s_wallpaper_live_images == 1U);
    wallpaper_controller_state(&message);
    assert(s_pop_exit_count == 2U);
    assert(s_root_exit_count == 1U);
    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    reset_exit_navigation_fake();
}

static void test_wallpaper_missing_custom_has_bounded_local_error(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    (void)snprintf(
        s_wallpaper_fail_key, sizeof(s_wallpaper_fail_key),
        "%s", "wp_00000001.bin");
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 1U);

    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_live_images == 0U);
    assert((fake_lvgl_flags(
                fake_lvgl_child_at(face, 6U)) &
            LV_OBJ_FLAG_HIDDEN) == 0U);
    assert((fake_lvgl_flags(
                fake_lvgl_child_at(face, 3U)) &
            LV_OBJ_FLAG_HIDDEN) != 0U);
    assert(lv_obj_is_valid(wallpaper_target(face)));

    s_wallpaper_fail_key[0] = '\0';
    ++message.sequence;
    wallpaper_controller_state(&message);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(s_wallpaper_load_count == 1U);
    assert(s_wallpaper_live_images == 0U);
    wallpaper_controller_destroy();

    screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    wallpaper_controller_state(&message);
    assert(fake_lvgl_live_timer_count() == 1U);
    wallpaper_finish_cache_warm();
    assert(s_wallpaper_load_count == 2U);
    assert(s_wallpaper_live_images == 1U);
    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_successful_allocations ==
           s_wallpaper_successful_frees);
}

static void test_wallpaper_failed_selected_falls_forward_to_ready(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    (void)snprintf(
        s_wallpaper_fail_key, sizeof(s_wallpaper_fail_key),
        "%s", "wp_00000001.bin");
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t message =
        wallpaper_full_cache_message(20U, 3U);
    message.payload.wallpaper.carousel.selected_visible_index = 1U;
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *current = wallpaper_current_visual(target);
    assert(fake_lvgl_image_source(current) != NULL);
    assert((fake_lvgl_flags(current) & LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 0U);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 1U)),
               "Custom 2  3/4") == 0);
    message = wallpaper_full_cache_message(21U, 3U);
    message.sequence = 1U;
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 0U);

    reset_command_counts();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    wallpaper_controller_destroy();

    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    (void)snprintf(
        s_wallpaper_fail_key, sizeof(s_wallpaper_fail_key),
        "%s", "wp_00000001.bin");
    (void)snprintf(
        s_wallpaper_second_fail_key,
        sizeof(s_wallpaper_second_fail_key),
        "%s", "wp_00000002.bin");
    screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    message = wallpaper_full_cache_message(20U, 2U);
    message.payload.wallpaper.carousel.selected_visible_index = 1U;
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();

    face = fake_lvgl_child_at(screen, 0U);
    current = wallpaper_current_visual(wallpaper_target(face));
    assert(fake_lvgl_image_source(current) ==
           &wallpaper_asset_eepaki);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 0U);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 1U)),
               "EEPaki  1/3") == 0);

    reset_command_counts();
    target = wallpaper_target(face);
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    size_t reveal_index = 0U;
    while (reveal_index < s_command_log_count &&
           s_command_log[reveal_index].type !=
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL) {
        ++reveal_index;
    }
    assert(reveal_index < s_command_log_count);
    assert(s_command_log[reveal_index]
               .payload.wallpaper_item.item_id == 10U);
    wallpaper_controller_destroy();
}

static void assert_only_wallpaper_item_command(
    app_ui_command_type_t type, uint32_t item_id)
{
    assert(s_command_counts[type] == 1U);
    size_t command_index = 0U;
    while (command_index < s_command_log_count &&
           s_command_log[command_index].type != type) {
        ++command_index;
    }
    assert(command_index < s_command_log_count);
    assert(s_command_log[command_index]
               .payload.wallpaper_item.item_id == item_id);
}

static void test_wallpaper_deferred_failed_selection_deletes_visible_fallback(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    (void)snprintf(
        s_wallpaper_fail_key, sizeof(s_wallpaper_fail_key),
        "%s", "wp_00000001.bin");
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t message =
        wallpaper_full_cache_message(20U, 3U);
    message.payload.wallpaper.carousel.selected_visible_index = 1U;
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) != NULL);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 0U);

    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 240);
    ++message.sequence;
    wallpaper_controller_state(&message);

    reset_command_counts();
    wallpaper_move(target, 200, 272);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_REVEAL]==1U);
    assert_only_wallpaper_item_command(
        APP_UI_CMD_WALLPAPER_DELETE_REVEAL, 21U);

    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    ++message.sequence;
    wallpaper_controller_state(&message);
    lv_obj_t *button = wallpaper_delete_button(face);
    reset_command_counts();
    assert(lv_obj_send_event(
               button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_ARM]==1U);
    assert_only_wallpaper_item_command(
        APP_UI_CMD_WALLPAPER_DELETE_ARM, 21U);

    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_ARMED;
    ++message.sequence;
    wallpaper_controller_state(&message);
    reset_command_counts();
    assert(lv_obj_send_event(
               button, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE]==1U);
    assert_only_wallpaper_item_command(
        APP_UI_CMD_WALLPAPER_DELETE, 21U);

    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    ++message.sequence;
    wallpaper_controller_state(&message);
    reset_command_counts();
    assert(lv_obj_send_event(
               target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE]==0U);
    assert(lv_obj_send_event(
               target, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE]==1U);
    assert_only_wallpaper_item_command(
        APP_UI_CMD_WALLPAPER_DELETE_CLOSE, 21U);
    fake_lvgl_finish_animations();

    wallpaper_controller_destroy();
    release_wallpaper_runtime_for_test();
    assert(s_wallpaper_successful_allocations ==
           s_wallpaper_successful_frees);
}

static void test_wallpaper_all_visible_failures_render_empty(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_wallpaper_fail_all = true;
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t message =
        wallpaper_carousel_message(100U, 0U, 3U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *empty_icon = fake_lvgl_child_at(face, 6U);
    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) == NULL);
    assert((fake_lvgl_flags(empty_icon) &
            LV_OBJ_FLAG_HIDDEN) == 0U);
    assert((fake_lvgl_flags(
                fake_lvgl_child_at(face, 2U)) &
            LV_OBJ_FLAG_HIDDEN) != 0U);
    assert((fake_lvgl_flags(
                fake_lvgl_child_at(face, 3U)) &
            LV_OBJ_FLAG_HIDDEN) != 0U);
    assert((fake_lvgl_flags(
                fake_lvgl_child_at(face, 1U)) &
            LV_OBJ_FLAG_HIDDEN) != 0U);

    reset_command_counts();
    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 180, 220);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    wallpaper_controller_destroy();
}

static void test_wallpaper_selected_outside_cache_is_explicit_error(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t message =
        wallpaper_full_cache_message(999U, 3U);
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();

    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    lv_obj_t *status = fake_lvgl_child_at(face, 2U);
    lv_obj_t *detail = fake_lvgl_child_at(face, 3U);
    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) == NULL);
    assert((fake_lvgl_flags(status) &
            LV_OBJ_FLAG_HIDDEN) == 0U);
    assert((fake_lvgl_flags(detail) &
            LV_OBJ_FLAG_HIDDEN) == 0U);
    assert(strcmp(
               fake_lvgl_label_text(status), "Error") == 0);
    assert(strcmp(
               fake_lvgl_label_text(detail),
               "Wallpaper unavailable") == 0);
    assert((fake_lvgl_flags(
                fake_lvgl_child_at(face, 6U)) &
            LV_OBJ_FLAG_HIDDEN) != 0U);

    reset_command_counts();
    wallpaper_press(target, 220, 220);
    wallpaper_move(target, 180, 220);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    wallpaper_controller_destroy();
}

static app_ui_msg_t pomodoro_message(
    uint32_t remaining_seconds, uint8_t running, uint8_t phase)
{
    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_POMODORO, APP_UI_STATE_POMODORO);
    message.payload.pomodoro.duration_seconds = 1500U;
    message.payload.pomodoro.remaining_seconds = remaining_seconds;
    message.payload.pomodoro.focus_ordinal = 2U;
    message.payload.pomodoro.running = running;
    message.payload.pomodoro.phase = phase;
    return message;
}

static void assert_command_at(
    size_t index, app_ui_command_type_t type)
{
    assert(index < s_command_log_count);
    assert(s_command_log[index].type == type);
}

static lv_obj_t *pomodoro_surface(lv_obj_t *screen)
{
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    assert(face != NULL);
    lv_obj_t *surface = fake_lvgl_child_at(face, 0U);
    assert(surface != NULL);
    return surface;
}

static lv_obj_t *pomodoro_timer_hit(lv_obj_t *surface)
{
    lv_obj_t *timer_hit = fake_lvgl_child_at(surface, 3U);
    assert(timer_hit != NULL);
    return timer_hit;
}

static lv_obj_t *pomodoro_settings_panel(lv_obj_t *surface)
{
    lv_obj_t *overlay = fake_lvgl_child_at(surface, 14U);
    assert(overlay != NULL);
    lv_obj_t *panel = fake_lvgl_child_at(overlay, 0U);
    assert(panel != NULL);
    return panel;
}

static void pomodoro_settings_controls(
    lv_obj_t *surface, lv_obj_t **rollers,
    lv_obj_t **cancel, lv_obj_t **confirm)
{
    lv_obj_t *panel = pomodoro_settings_panel(surface);
    assert(rollers != NULL);
    assert(cancel != NULL);
    assert(confirm != NULL);
    for (size_t index = 0U; index < 4U; ++index) {
        rollers[index] = fake_lvgl_child_at(panel, 3U + index);
        assert(rollers[index] != NULL);
    }
    *cancel = fake_lvgl_child_at(panel, 7U);
    *confirm = fake_lvgl_child_at(panel, 8U);
    assert(*cancel != NULL);
    assert(*confirm != NULL);
}

static void pomodoro_select_seconds(
    lv_obj_t **rollers, uint32_t seconds)
{
    const uint32_t minutes = seconds / 60U;
    const uint32_t remaining_seconds = seconds % 60U;
    const uint32_t digits[4] = {
        minutes / 10U,
        minutes % 10U,
        remaining_seconds / 10U,
        remaining_seconds % 10U,
    };
    assert(minutes <= 99U);
    assert(fake_lvgl_roller_release(
               rollers[0], digits[0]) == LV_RESULT_OK);
    assert(fake_lvgl_roller_press_lost(
               rollers[1], digits[1]) == LV_RESULT_OK);
    assert(fake_lvgl_roller_release(
               rollers[2], digits[2]) == LV_RESULT_OK);
    assert(fake_lvgl_roller_press_lost(
               rollers[3], digits[3]) == LV_RESULT_OK);
}

static void assert_pomodoro_cancel_event(
    lv_obj_t *surface, lv_event_code_t event)
{
    reset_command_counts();
    assert(lv_obj_send_event(
               surface, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 1U);
    assert_command_at(0U, APP_UI_CMD_HOLD_BEGIN);
    assert(lv_obj_send_event(surface, event, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 2U);
    assert_command_at(1U, APP_UI_CMD_HOLD_CANCEL);
}

static void test_pomodoro_controller_owns_one_stable_view(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    reset_command_counts();
    reset_exit_navigation_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    const uint32_t before_build = fake_lvgl_live_object_count();
    pomodoro_controller_build(screen);
    lv_obj_t *surface = pomodoro_surface(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    assert(fake_lvgl_width(face) == 358);
    assert(fake_lvgl_height(face) == 358);
    assert(fake_lvgl_width(surface) == 358);
    assert(fake_lvgl_height(surface) == 358);
    const uint32_t built_objects = fake_lvgl_live_object_count();
    const uint32_t built_callbacks =
        fake_lvgl_registered_callback_count();
    assert(built_objects > before_build + 1U);
    assert(fake_lvgl_child_at(
               fake_lvgl_child_at(screen, 0U), 1U) == NULL);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_clean_call_count() == 0U);

    reset_command_counts();
    pomodoro_controller_enter();
    assert(s_command_log_count == 1U);
    assert_command_at(0U, APP_UI_CMD_REQUEST_STATE);
    assert(fake_lvgl_live_object_count() == built_objects);
    assert(fake_lvgl_registered_callback_count() ==
           built_callbacks);

    for (uint32_t index = 0U; index < 120U; ++index) {
        app_ui_msg_t message = pomodoro_message(
            1500U - index, (uint8_t)(index & 1U),
            (uint8_t)((index / 40U) % 3U));
        message.payload.pomodoro.hold_active =
            (uint8_t)((index % 3U) != 0U);
        message.payload.pomodoro.hold_percent =
            (uint8_t)(index % 101U);
        pomodoro_controller_state(&message);
        assert(fake_lvgl_live_object_count() == built_objects);
        assert(fake_lvgl_registered_callback_count() ==
               built_callbacks);
        assert(fake_lvgl_pending_async_count() == 0U);
        assert(fake_lvgl_clean_call_count() == 0U);
    }

    app_ui_msg_t identical = pomodoro_message(1381U, 1U, 2U);
    pomodoro_controller_state(&identical);
    pomodoro_controller_state(&identical);
    assert(fake_lvgl_live_object_count() == built_objects);
    assert(fake_lvgl_registered_callback_count() == built_callbacks);
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_clean_call_count() == 0U);

    reset_command_counts();
    app_ui_msg_t running = pomodoro_message(1200U, 1U, 1U);
    pomodoro_controller_state(&running);
    assert(lv_obj_send_event(
               pomodoro_timer_hit(surface), LV_EVENT_CLICKED,
               NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 2U);
    assert_command_at(0U, APP_UI_CMD_HOLD_CANCEL);
    assert_command_at(1U, APP_UI_CMD_POMODORO_PAUSE);
    assert(fake_lvgl_pending_async_count() == 0U);

    lv_obj_t *panel = pomodoro_settings_panel(surface);
    lv_obj_t *settings_overlay = fake_lvgl_child_at(surface, 14U);
    assert(fake_lvgl_width(settings_overlay) == 358);
    assert(fake_lvgl_height(settings_overlay) == 358);
    lv_obj_t *cancel = fake_lvgl_child_at(panel, 7U);
    assert(cancel != NULL);
    reset_command_counts();
    assert(lv_obj_send_event(cancel, LV_EVENT_CLICKED, NULL) ==
           LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_POMODORO_START] == 0U);
    assert(s_command_counts[APP_UI_CMD_POMODORO_PAUSE] == 0U);
    assert(s_command_counts[APP_UI_CMD_POMODORO_SET_DURATION] == 0U);

    app_ui_msg_t paused = pomodoro_message(1200U, 0U, 2U);
    pomodoro_controller_state(&paused);
    reset_command_counts();
    assert(lv_obj_send_event(
               pomodoro_timer_hit(surface), LV_EVENT_CLICKED,
               NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 1U);
    assert_command_at(0U, APP_UI_CMD_HOLD_CANCEL);

    panel = pomodoro_settings_panel(surface);
    lv_obj_t *roller_m1 = fake_lvgl_child_at(panel, 3U);
    lv_obj_t *roller_m2 = fake_lvgl_child_at(panel, 4U);
    lv_obj_t *roller_s1 = fake_lvgl_child_at(panel, 5U);
    lv_obj_t *roller_s2 = fake_lvgl_child_at(panel, 6U);
    lv_obj_t *confirm = fake_lvgl_child_at(panel, 8U);
    assert(roller_m1 != NULL && roller_m2 != NULL &&
           roller_s1 != NULL && roller_s2 != NULL &&
           confirm != NULL);
    assert(fake_lvgl_roller_release(roller_m1, 0U) == LV_RESULT_OK);
    assert(fake_lvgl_roller_release(roller_m2, 0U) == LV_RESULT_OK);
    assert(fake_lvgl_roller_release(roller_s1, 0U) == LV_RESULT_OK);
    assert(fake_lvgl_roller_release(roller_s2, 1U) == LV_RESULT_OK);
    reset_command_counts();
    assert(lv_obj_send_event(confirm, LV_EVENT_CLICKED, NULL) ==
           LV_RESULT_OK);
    assert(s_command_log_count == 1U);
    assert_command_at(0U, APP_UI_CMD_POMODORO_SET_DURATION);
    assert(s_command_log[0].payload.pomodoro_duration.phase == 2U);
    assert(s_command_log[0].payload.pomodoro_duration.seconds == 1U);
    assert(fake_lvgl_pending_async_count() == 0U);

    app_ui_msg_t exit_message = pomodoro_message(1200U, 0U, 2U);
    exit_message.payload.pomodoro.exit_requested = 1U;
    s_pop_exit_result = ESP_ERR_INVALID_STATE;
    pomodoro_controller_state(&exit_message);
    assert(s_pop_exit_count == 1U);
    assert(s_root_exit_count == 0U);
    s_pop_exit_result = ESP_ERR_NOT_FOUND;
    s_root_exit_result = ESP_OK;
    pomodoro_controller_state(&exit_message);
    assert(s_pop_exit_count == 2U);
    assert(s_root_exit_count == 1U);
    pomodoro_controller_state(&exit_message);
    assert(s_pop_exit_count == 2U);
    assert(s_root_exit_count == 1U);
    exit_message.payload.pomodoro.exit_requested = 0U;
    pomodoro_controller_state(&exit_message);
    exit_message.payload.pomodoro.exit_requested = 1U;
    pomodoro_controller_state(&exit_message);
    assert(s_pop_exit_count == 3U);
    assert(s_root_exit_count == 2U);

    reset_command_counts();
    pomodoro_controller_leave();
    assert(s_command_log_count == 1U);
    assert_command_at(0U, APP_UI_CMD_HOLD_CANCEL);
    assert(fake_lvgl_live_object_count() == built_objects);
    assert(fake_lvgl_pending_async_count() == 0U);

    reset_command_counts();
    pomodoro_controller_destroy();
    assert(s_command_log_count == 0U);
    assert(fake_lvgl_live_object_count() == before_build);
    assert(fake_lvgl_pending_async_count() == 0U);
    pomodoro_controller_destroy();
    assert(fake_lvgl_live_object_count() == before_build);

    lv_obj_t *screen_reentry = lv_obj_create(NULL);
    pomodoro_controller_build(screen_reentry);
    lv_obj_t *surface_reentry = pomodoro_surface(screen_reentry);
    assert(surface_reentry != surface);
    app_ui_msg_t reentry = pomodoro_message(1500U, 0U, 0U);
    pomodoro_controller_state(&reentry);
    assert(fake_lvgl_pending_async_count() == 0U);
    pomodoro_controller_destroy();
    fake_lvgl_reset();
    reset_exit_navigation_fake();
}

static void test_pomodoro_hold_and_settings_regression_matrix(void)
{
    static const struct {
        uint8_t phase;
        uint32_t seconds;
    } SETTINGS_CASES[] = {
        {0U, 1U},
        {1U, 1500U},
        {2U, 5999U},
    };
    lv_obj_t *rollers[4];
    lv_obj_t *cancel;
    lv_obj_t *confirm;

    fake_lvgl_reset();
    reset_command_counts();
    lv_obj_t *screen = lv_obj_create(NULL);
    pomodoro_controller_build(screen);
    lv_obj_t *surface = pomodoro_surface(screen);
    lv_obj_t *timer_hit = pomodoro_timer_hit(surface);

    assert(fake_lvgl_event_count(surface, LV_EVENT_PRESSED) == 1U);
    assert(fake_lvgl_event_count(surface, LV_EVENT_RELEASED) == 1U);
    assert(fake_lvgl_event_count(surface, LV_EVENT_PRESS_LOST) == 1U);
    assert(fake_lvgl_event_count(surface, LV_EVENT_INDEV_RESET) == 1U);
    assert(fake_lvgl_event_count(surface, LV_EVENT_CANCEL) == 1U);

    reset_command_counts();
    assert(lv_obj_send_event(
               surface, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(lv_obj_send_event(
               surface, LV_EVENT_RELEASED, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 2U);
    assert_command_at(0U, APP_UI_CMD_HOLD_BEGIN);
    assert_command_at(1U, APP_UI_CMD_HOLD_RELEASE);
    assert_pomodoro_cancel_event(surface, LV_EVENT_PRESS_LOST);
    assert_pomodoro_cancel_event(surface, LV_EVENT_INDEV_RESET);
    assert_pomodoro_cancel_event(surface, LV_EVENT_CANCEL);

    app_ui_msg_t running = pomodoro_message(1490U, 1U, 0U);
    pomodoro_controller_state(&running);
    reset_command_counts();
    assert(lv_obj_send_event(
               surface, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(lv_obj_send_event(
               timer_hit, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 3U);
    assert_command_at(0U, APP_UI_CMD_HOLD_BEGIN);
    assert_command_at(1U, APP_UI_CMD_HOLD_CANCEL);
    assert_command_at(2U, APP_UI_CMD_POMODORO_PAUSE);
    pomodoro_settings_controls(
        surface, rollers, &cancel, &confirm);
    reset_command_counts();
    assert(lv_obj_send_event(
               cancel, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_POMODORO_START] == 0U);
    assert(s_command_counts[APP_UI_CMD_POMODORO_RESUME] == 0U);
    assert(s_command_counts[APP_UI_CMD_POMODORO_SET_DURATION] == 0U);

    for (size_t index = 0U;
         index < sizeof(SETTINGS_CASES) / sizeof(SETTINGS_CASES[0]);
         ++index) {
        app_ui_msg_t paused = pomodoro_message(
            SETTINGS_CASES[index].seconds, 0U,
            SETTINGS_CASES[index].phase);
        paused.payload.pomodoro.duration_seconds =
            SETTINGS_CASES[index].seconds;
        pomodoro_controller_state(&paused);
        reset_command_counts();
        assert(lv_obj_send_event(
                   timer_hit, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
        assert(s_command_log_count == 1U);
        assert_command_at(0U, APP_UI_CMD_HOLD_CANCEL);
        pomodoro_settings_controls(
            surface, rollers, &cancel, &confirm);
        pomodoro_select_seconds(
            rollers, SETTINGS_CASES[index].seconds);
        reset_command_counts();
        assert(lv_obj_send_event(
                   confirm, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
        assert(s_command_log_count == 1U);
        assert_command_at(
            0U, APP_UI_CMD_POMODORO_SET_DURATION);
        assert(s_command_log[0].payload.pomodoro_duration.phase ==
               SETTINGS_CASES[index].phase);
        assert(s_command_log[0].payload.pomodoro_duration.seconds ==
               SETTINGS_CASES[index].seconds);
    }

    app_ui_msg_t paused = pomodoro_message(1200U, 0U, 1U);
    pomodoro_controller_state(&paused);
    reset_command_counts();
    assert(lv_obj_send_event(
               timer_hit, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_log_count == 1U);
    assert_command_at(0U, APP_UI_CMD_HOLD_CANCEL);
    pomodoro_settings_controls(
        surface, rollers, &cancel, &confirm);
    pomodoro_select_seconds(rollers, 5999U);
    reset_command_counts();
    assert(lv_obj_send_event(
               cancel, LV_EVENT_CLICKED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_POMODORO_START] == 0U);
    assert(s_command_counts[APP_UI_CMD_POMODORO_RESUME] == 0U);
    assert(s_command_counts[APP_UI_CMD_POMODORO_SET_DURATION] == 0U);

    reset_command_counts();
    pomodoro_controller_leave();
    assert(s_command_log_count == 1U);
    assert_command_at(0U, APP_UI_CMD_HOLD_CANCEL);
    reset_command_counts();
    pomodoro_controller_destroy();
    assert(s_command_log_count == 0U);
    fake_lvgl_reset();
}

static void test_pomodoro_destroy_has_no_deferred_view_access(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    lv_obj_t *screen = lv_obj_create(NULL);
    pomodoro_controller_build(screen);
    lv_obj_t *surface = pomodoro_surface(screen);
    app_ui_msg_t running = pomodoro_message(1499U, 1U, 0U);
    pomodoro_controller_state(&running);
    assert(lv_obj_send_event(
               pomodoro_timer_hit(surface), LV_EVENT_CLICKED,
               NULL) == LV_RESULT_OK);
    assert(fake_lvgl_pending_async_count() == 0U);
    pomodoro_controller_destroy();
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_registered_callback_count() == 0U);
    fake_lvgl_drain_async();
    assert(fake_lvgl_registered_callback_count() == 0U);
    fake_lvgl_reset();

    reset_command_counts();
    screen = lv_obj_create(NULL);
    pomodoro_controller_build(screen);
    app_ui_msg_t snapshot = pomodoro_message(1498U, 0U, 1U);
    pomodoro_controller_state(&snapshot);
    assert(fake_lvgl_pending_async_count() == 0U);
    pomodoro_controller_destroy();
    assert(fake_lvgl_pending_async_count() == 0U);
    assert(fake_lvgl_registered_callback_count() == 0U);
    fake_lvgl_drain_async();
    assert(fake_lvgl_registered_callback_count() == 0U);
    fake_lvgl_reset();
}

static void test_pomodoro_repeated_build_replaces_owned_view(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    lv_obj_t *first_screen = lv_obj_create(NULL);
    pomodoro_controller_build(first_screen);
    lv_obj_t *first_face = fake_lvgl_child_at(first_screen, 0U);
    lv_obj_t *first_surface = pomodoro_surface(first_screen);
    const uint32_t first_objects = fake_lvgl_live_object_count();
    const uint32_t first_callbacks =
        fake_lvgl_registered_callback_count();

    lv_obj_t *second_screen = lv_obj_create(NULL);
    pomodoro_controller_build(second_screen);
    lv_obj_t *second_surface = pomodoro_surface(second_screen);
    assert(second_surface != first_surface);
    assert(fake_lvgl_child_at(first_screen, 0U) == NULL);
    assert(!lv_obj_is_valid(first_face));
    assert(fake_lvgl_live_object_count() == first_objects + 1U);
    assert(fake_lvgl_registered_callback_count() ==
           first_callbacks);

    app_ui_msg_t snapshot = pomodoro_message(1497U, 0U, 0U);
    pomodoro_controller_state(&snapshot);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(second_surface, 4U)),
               "24:57") == 0);
    pomodoro_controller_destroy();
    fake_lvgl_reset();
}

static void test_pomodoro_outer_face_failure_is_retryable(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    lv_obj_t *screen = lv_obj_create(NULL);
    fake_lvgl_fail_create_after(0U);
    pomodoro_controller_build(screen);
    assert(fake_lvgl_child_at(screen, 0U) == NULL);
    assert(fake_lvgl_live_object_count() == 1U);
    assert(fake_lvgl_registered_callback_count() == 0U);

    app_ui_msg_t ignored = pomodoro_message(1496U, 1U, 0U);
    pomodoro_controller_state(&ignored);
    assert(fake_lvgl_live_object_count() == 1U);
    assert(fake_lvgl_registered_callback_count() == 0U);

    pomodoro_controller_destroy();
    pomodoro_controller_destroy();
    assert(fake_lvgl_live_object_count() == 1U);
    assert(fake_lvgl_registered_callback_count() == 0U);

    pomodoro_controller_build(screen);
    lv_obj_t *surface = pomodoro_surface(screen);
    assert(surface != NULL);
    pomodoro_controller_state(&ignored);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(surface, 4U)),
               "24:56") == 0);
    pomodoro_controller_destroy();
    fake_lvgl_reset();
}

static void test_pomodoro_inner_view_failure_is_retryable(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    lv_obj_t *screen = lv_obj_create(NULL);
    fake_lvgl_fail_create_after(1U);
    pomodoro_controller_build(screen);
    assert(fake_lvgl_child_at(screen, 0U) == NULL);
    assert(fake_lvgl_live_object_count() == 1U);
    assert(fake_lvgl_registered_callback_count() == 0U);

    app_ui_msg_t ignored = pomodoro_message(1495U, 1U, 0U);
    pomodoro_controller_state(&ignored);
    assert(fake_lvgl_live_object_count() == 1U);
    assert(fake_lvgl_registered_callback_count() == 0U);

    pomodoro_controller_destroy();
    assert(fake_lvgl_live_object_count() == 1U);
    pomodoro_controller_build(screen);
    lv_obj_t *surface = pomodoro_surface(screen);
    pomodoro_controller_state(&ignored);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(surface, 4U)),
               "24:55") == 0);
    pomodoro_controller_destroy();
    fake_lvgl_reset();
}

static void test_codex_bindings_and_gesture_do_not_accumulate(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    lv_obj_t *screen = lv_obj_create(NULL);
    codex_usage_controller_build(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    assert(face != NULL);

    for (uint8_t index = 0U; index < 6U; ++index) {
        app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
            APP_ID_CODEX_USAGE, APP_UI_STATE_CODEX_USAGE);
        message.payload.codex_usage.session_percent =
            (uint32_t)(40U + index);
        message.payload.codex_usage.weekly_percent = 20U;
        message.payload.codex_usage.has_today = 1U;
        (void)snprintf(message.payload.codex_usage.plan,
                       sizeof(message.payload.codex_usage.plan), "%s",
                       "Plus");
        (void)snprintf(message.payload.codex_usage.token_text,
                       sizeof(message.payload.codex_usage.token_text), "%s",
                       "1.2K");
        codex_usage_controller_state(&message);
    }

    assert_hold_lifecycle_once(face);
    assert(fake_lvgl_event_count(face, LV_EVENT_GESTURE) == 1U);
    reset_command_counts();
    fake_lvgl_set_gesture_dir(LV_DIR_LEFT);
    assert(lv_obj_send_event(face, LV_EVENT_GESTURE, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_CODEX_USAGE_NEXT_PAGE] == 1U);
    codex_usage_controller_destroy();
    fake_lvgl_reset();
}

static void test_codex_empty_stack_falls_back_once(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_exit_navigation_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    codex_usage_controller_build(screen);

    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_CODEX_USAGE, APP_UI_STATE_CODEX_USAGE);
    message.payload.codex_usage.exit_requested = 1U;
    s_pop_exit_result = ESP_ERR_INVALID_STATE;
    codex_usage_controller_state(&message);
    assert(s_pop_exit_count == 1U);
    assert(s_root_exit_count == 0U);
    message.payload.codex_usage.exit_requested = 0U;
    codex_usage_controller_state(&message);
    message.payload.codex_usage.exit_requested = 1U;
    s_pop_exit_result = ESP_ERR_NOT_FOUND;
    s_root_exit_result = ESP_OK;
    codex_usage_controller_state(&message);
    codex_usage_controller_state(&message);
    assert(s_pop_exit_count == 2U);
    assert(s_root_exit_count == 1U);

    message.payload.codex_usage.exit_requested = 0U;
    codex_usage_controller_state(&message);
    message.payload.codex_usage.exit_requested = 1U;
    codex_usage_controller_state(&message);
    assert(s_pop_exit_count == 3U);
    assert(s_root_exit_count == 2U);
    codex_usage_controller_destroy();
    reset_exit_navigation_fake();
}

static void assert_weather_cancel_event(
    lv_obj_t *face, lv_event_code_t event)
{
    reset_command_counts();
    assert(lv_obj_send_event(face, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_BEGIN] == 1U);
    assert(lv_obj_send_event(face, event, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_CANCEL] == 1U);
}

static void test_weather_hold_updates_are_in_place(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    s_weather_animation_start_count = 0U;
    reset_exit_navigation_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    weather_controller_build(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    assert(face != NULL);

    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_WEATHER, APP_UI_STATE_WEATHER);
    message.payload.weather.condition = 3U;
    message.payload.weather.theme = 2U;
    message.payload.weather.status = APP_UI_WEATHER_STATUS_READY;
    message.payload.weather.temperature_c = 21;
    message.payload.weather.humidity_percent = 64U;
    (void)snprintf(message.payload.weather.name,
                   sizeof(message.payload.weather.name), "%s", "Rain");
    (void)snprintf(message.payload.weather.description,
                   sizeof(message.payload.weather.description), "%s",
                   "Steady rain");
    (void)snprintf(message.payload.weather.metric,
                   sizeof(message.payload.weather.metric), "%s",
                   "Humidity 64%%");
    weather_controller_state(&message);

    for (uint8_t index = 0U; index < 6U; ++index) {
        message.payload.weather.hold_active = 1U;
        message.payload.weather.hold_percent =
            (uint8_t)((index + 1U) * 10U);
        weather_controller_state(&message);
    }

    assert(s_weather_animation_start_count == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_PRESSED) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_RELEASED) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_PRESS_LOST) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_INDEV_RESET) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_CANCEL) == 1U);

    reset_command_counts();
    assert(lv_obj_send_event(face, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_BEGIN] == 1U);
    assert(lv_obj_send_event(face, LV_EVENT_RELEASED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_RELEASE] == 1U);
    assert_weather_cancel_event(face, LV_EVENT_PRESS_LOST);
    assert_weather_cancel_event(face, LV_EVENT_INDEV_RESET);
    assert_weather_cancel_event(face, LV_EVENT_CANCEL);

    message.payload.weather.exit_requested = 1U;
    s_pop_exit_result = ESP_ERR_INVALID_STATE;
    weather_controller_state(&message);
    assert(s_pop_exit_count == 1U);
    assert(s_root_exit_count == 0U);
    message.payload.weather.exit_requested = 0U;
    weather_controller_state(&message);
    message.payload.weather.exit_requested = 1U;
    s_pop_exit_result = ESP_ERR_NOT_FOUND;
    s_root_exit_result = ESP_OK;
    weather_controller_state(&message);
    weather_controller_state(&message);
    assert(s_pop_exit_count == 2U);
    assert(s_root_exit_count == 1U);

    message.payload.weather.exit_requested = 0U;
    weather_controller_state(&message);
    message.payload.weather.exit_requested = 1U;
    weather_controller_state(&message);
    assert(s_pop_exit_count == 3U);
    assert(s_root_exit_count == 2U);

    reset_command_counts();
    weather_controller_leave();
    assert(s_command_counts[APP_UI_CMD_HOLD_CANCEL] == 1U);
    reset_command_counts();
    weather_controller_destroy();
    assert(s_command_counts[APP_UI_CMD_HOLD_CANCEL] == 0U);
    fake_lvgl_reset();
    reset_exit_navigation_fake();
}

static void test_weather_partial_overlay_failure_retries_cleanly(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    lv_obj_t *screen = lv_obj_create(NULL);
    weather_controller_build(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    assert(face != NULL);

    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_WEATHER, APP_UI_STATE_WEATHER);
    message.payload.weather.status = APP_UI_WEATHER_STATUS_ERROR;
    (void)snprintf(message.payload.weather.name,
                   sizeof(message.payload.weather.name), "%s",
                   "Weather unavailable");
    (void)snprintf(message.payload.weather.description,
                   sizeof(message.payload.weather.description), "%s",
                   "Try again later");

    fake_lvgl_fail_create_after(5U);
    weather_controller_state(&message);
    assert(fake_lvgl_child_at(face, 0U) == NULL);
    assert(fake_lvgl_event_count(face, LV_EVENT_PRESSED) == 0U);
    assert(fake_lvgl_event_count(face, LV_EVENT_RELEASED) == 0U);
    assert(fake_lvgl_event_count(face, LV_EVENT_PRESS_LOST) == 0U);
    assert(fake_lvgl_event_count(face, LV_EVENT_INDEV_RESET) == 0U);
    assert(fake_lvgl_event_count(face, LV_EVENT_CANCEL) == 0U);

    weather_controller_state(&message);
    assert(fake_lvgl_child_at(face, 0U) != NULL);
    assert(fake_lvgl_event_count(face, LV_EVENT_PRESSED) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_RELEASED) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_PRESS_LOST) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_INDEV_RESET) == 1U);
    assert(fake_lvgl_event_count(face, LV_EVENT_CANCEL) == 1U);

    weather_controller_destroy();
    fake_lvgl_reset();
}

#if 0 /* Task 7 replaces page-window business tests with catalog tests. */
static void initialize_wallpaper_delete_task(
    task_wallpaper_t *task, uint32_t item_id)
{
    task_wallpaper_init(task);
    const app_ui_command_t open = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    assert(task_wallpaper_handle_command(task, &open, 1U));
    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_START);
    assert(task_wallpaper_take_worker_command(task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);

    task_wallpaper_worker_result_t repository = {
        .session_epoch = task_wallpaper_session_epoch(task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 1U,
            .custom_capacity = 1U,
            .item_count = 1U,
            .items = {{
                .item_id = item_id,
                .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
                .available = 1U,
            }},
        },
    };
    assert(task_wallpaper_enqueue_worker_result(task, &repository));
    assert(task_wallpaper_tick(task, 2U));
    app_ui_msg_t ignored;
    assert(task_wallpaper_take_state(task, 2U, &ignored));
}

static app_ui_command_t wallpaper_delete_command(
    app_ui_command_type_t type, uint32_t item_id)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, type);
    command.payload.wallpaper_item.item_id = item_id;
    return command;
}

static bool wallpaper_delete_owner_active(
    const task_wallpaper_t *task)
{
    return task_wallpaper_io_owner(task) ==
           TASK_WALLPAPER_IO_OWNER_DELETE;
}

static void arm_wallpaper_delete(
    task_wallpaper_t *task, uint32_t item_id, uint64_t now_ms)
{
    app_ui_command_t command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE_REVEAL, item_id);
    assert(task_wallpaper_handle_command(
        task, &command, now_ms));
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE_ARM, item_id);
    assert(task_wallpaper_handle_command(
        task, &command, now_ms + 1U));
}

static void fill_wallpaper_worker_result_queue(
    task_wallpaper_t *task)
{
    const task_wallpaper_worker_result_t result = {
        .session_epoch = task_wallpaper_session_epoch(task),
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE,
            .status = APP_UI_WALLPAPER_BLE_STATUS_READY,
            .error_code = APP_UI_WALLPAPER_ERROR_NONE,
        },
    };
    for (size_t index = 0U;
         index < TASK_WALLPAPER_WORKER_RESULT_CAPACITY;
         ++index) {
        assert(task_wallpaper_enqueue_worker_result(task, &result));
    }
}

static void test_wallpaper_delete_reserves_two_result_slots(void)
{
    const uint32_t visible_item_id = UINT32_C(0x55667788);
    task_wallpaper_t task;
    initialize_wallpaper_delete_task(&task, visible_item_id);
    assert(task_wallpaper_configure_result_drain_limit(&task, 1U));
    arm_wallpaper_delete(&task, visible_item_id, 3U);
    app_ui_command_t command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, visible_item_id);
    assert(task_wallpaper_handle_command(&task, &command, 5U));
    fill_wallpaper_worker_result_queue(&task);

    const uint32_t delete_tail = atomic_load_explicit(
        &task.worker_command_queue.tail, memory_order_acquire);
    task_wallpaper_worker_command_t worker_command;
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(atomic_load_explicit(
               &task.worker_command_queue.tail,
               memory_order_acquire) == delete_tail);

    assert(task_wallpaper_tick(&task, 4U));
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(atomic_load_explicit(
               &task.worker_command_queue.tail,
               memory_order_acquire) == delete_tail);

    assert(task_wallpaper_tick(&task, 5U));
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(worker_command.item_id == visible_item_id);

    task_wallpaper_t closing;
    initialize_wallpaper_delete_task(&closing, visible_item_id);
    arm_wallpaper_delete(&closing, visible_item_id, 6U);
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, visible_item_id);
    assert(task_wallpaper_handle_command(&closing, &command, 8U));
    fill_wallpaper_worker_result_queue(&closing);
    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_CLOSE_APP);
    assert(!task_wallpaper_handle_command(&closing, &command, 7U));
    app_ui_msg_t state;
    assert(task_wallpaper_take_state(&closing, 7U, &state));
    assert(state.payload.wallpaper.delete_state ==
           APP_UI_WALLPAPER_DELETE_PENDING);
    assert(!task_wallpaper_take_worker_command(
        &closing, &worker_command));
}

static void test_wallpaper_terminal_transfer_reopens_delete(void)
{
    const uint32_t visible_item_id = UINT32_C(0x66778899);
    for (size_t terminal_case = 0U; terminal_case < 2U;
         ++terminal_case) {
        task_wallpaper_t task;
        initialize_wallpaper_delete_task(&task, visible_item_id);
        task_wallpaper_worker_result_t transfer = {
            .session_epoch = task_wallpaper_session_epoch(&task),
            .type = TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
            .payload.transfer = {
                .received_bytes = 50U,
                .total_bytes = 100U,
            },
        };
        assert(task_wallpaper_enqueue_worker_result(&task, &transfer));
        assert(task_wallpaper_tick(&task, 3U));
        app_ui_command_t command = wallpaper_delete_command(
            APP_UI_CMD_WALLPAPER_DELETE, visible_item_id);
        assert(!task_wallpaper_handle_command(&task, &command, 4U));

        transfer.payload.transfer.received_bytes = 0U;
        transfer.payload.transfer.total_bytes = 0U;
        assert(task_wallpaper_enqueue_worker_result(&task, &transfer));
        assert(task_wallpaper_tick(&task, 5U + terminal_case));
        app_ui_msg_t state;
        assert(task_wallpaper_take_state(
            &task, 5U + terminal_case, &state));
        assert(state.payload.wallpaper.transfer_received_bytes == 0U);
        assert(state.payload.wallpaper.transfer_total_bytes == 0U);
        assert(state.payload.wallpaper.ble_status ==
               APP_UI_WALLPAPER_BLE_STATUS_READY);
        arm_wallpaper_delete(
            &task, visible_item_id, 7U + terminal_case);
        assert(task_wallpaper_handle_command(
            &task, &command, 9U + terminal_case));
        task_wallpaper_worker_command_t worker_command;
        assert(task_wallpaper_take_worker_command(
            &task, &worker_command));
        assert(worker_command.type ==
               TASK_WALLPAPER_WORKER_DELETE_ITEM);
    }
}

static void test_wallpaper_delete_business_serialization(void)
{
    const uint32_t visible_item_id = UINT32_C(0x10203040);

    task_wallpaper_t transfer_started;
    initialize_wallpaper_delete_task(
        &transfer_started, visible_item_id);
    app_ui_command_t command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE_REVEAL, visible_item_id);
    assert(task_wallpaper_handle_command(
        &transfer_started, &command, 3U));
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE_ARM, visible_item_id);
    assert(task_wallpaper_handle_command(
        &transfer_started, &command, 4U));
    const task_wallpaper_worker_result_t transfer_begin = {
        .session_epoch =
            task_wallpaper_session_epoch(&transfer_started),
        .type = TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
        .payload.transfer = {
            .received_bytes = 0U,
            .total_bytes = 100U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &transfer_started, &transfer_begin));
    assert(task_wallpaper_tick(&transfer_started, 5U));
    app_ui_msg_t state;
    assert(task_wallpaper_take_state(
        &transfer_started, 5U, &state));
    assert(state.payload.wallpaper.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);
    task_wallpaper_worker_command_t worker_command;
    assert(!task_wallpaper_take_worker_command(
        &transfer_started, &worker_command));

    for (uint32_t received = 50U; received <= 100U; received += 50U) {
        task_wallpaper_t blocked;
        initialize_wallpaper_delete_task(&blocked, visible_item_id);
        const task_wallpaper_worker_result_t transfer = {
            .session_epoch = task_wallpaper_session_epoch(&blocked),
            .type = TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
            .payload.transfer = {
                .received_bytes = received,
                .total_bytes = 100U,
            },
        };
        assert(task_wallpaper_enqueue_worker_result(&blocked, &transfer));
        assert(task_wallpaper_tick(&blocked, 3U));
        const app_ui_command_t delete_command =
            wallpaper_delete_command(
                APP_UI_CMD_WALLPAPER_DELETE, visible_item_id);
        assert(!task_wallpaper_handle_command(
            &blocked, &delete_command, 4U));
        task_wallpaper_worker_command_t worker_command;
        assert(!task_wallpaper_take_worker_command(
            &blocked, &worker_command));
    }

    task_wallpaper_t stale;
    initialize_wallpaper_delete_task(&stale, visible_item_id);
    arm_wallpaper_delete(&stale, visible_item_id, 5U);
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, visible_item_id + 1U);
    assert(task_wallpaper_handle_command(&stale, &command, 7U));
    assert(task_wallpaper_take_state(&stale, 5U, &state));
    assert(state.payload.wallpaper.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(state.payload.wallpaper.error_code ==
           APP_UI_WALLPAPER_ERROR_DELETE_FAILED);
    assert(task_wallpaper_take_worker_command(
        &stale, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);

    task_wallpaper_t queue_full;
    initialize_wallpaper_delete_task(&queue_full, visible_item_id);
    arm_wallpaper_delete(&queue_full, visible_item_id, 6U);
    atomic_store_explicit(
        &queue_full.worker_command_queue.head, 6U,
        memory_order_release);
    atomic_store_explicit(
        &queue_full.worker_command_queue.tail, 0U,
        memory_order_release);
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, visible_item_id);
    assert(task_wallpaper_handle_command(
        &queue_full, &command, 6U));
    assert(task_wallpaper_take_state(&queue_full, 6U, &state));
    assert(state.payload.wallpaper.delete_state !=
           APP_UI_WALLPAPER_DELETE_PENDING);
    assert(state.payload.wallpaper.error_code ==
           APP_UI_WALLPAPER_ERROR_DELETE_FAILED);

    task_wallpaper_t pending;
    initialize_wallpaper_delete_task(&pending, visible_item_id);
    arm_wallpaper_delete(&pending, visible_item_id, 7U);
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, visible_item_id);
    assert(task_wallpaper_handle_command(&pending, &command, 9U));
    assert(task_wallpaper_take_worker_command(
        &pending, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(worker_command.item_id == visible_item_id);
    assert(task_wallpaper_take_state(&pending, 7U, &state));
    assert(state.payload.wallpaper.delete_state ==
           APP_UI_WALLPAPER_DELETE_PENDING);
    const uint32_t pending_head = atomic_load_explicit(
        &pending.worker_command_queue.head, memory_order_acquire);
    const app_ui_command_type_t duplicate_types[] = {
        APP_UI_CMD_WALLPAPER_DELETE_REVEAL,
        APP_UI_CMD_WALLPAPER_DELETE_ARM,
        APP_UI_CMD_WALLPAPER_DELETE_CLOSE,
        APP_UI_CMD_WALLPAPER_DELETE,
    };
    for (size_t index = 0U;
         index < sizeof(duplicate_types) / sizeof(duplicate_types[0]);
         ++index) {
        command = wallpaper_delete_command(
            duplicate_types[index], visible_item_id);
        assert(!task_wallpaper_handle_command(
            &pending, &command, 8U + index));
        assert(atomic_load_explicit(
                   &pending.worker_command_queue.head,
                   memory_order_acquire) == pending_head);
    }
    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_HOLD_BEGIN);
    assert(!task_wallpaper_handle_command(&pending, &command, 12U));
    assert(!pending.state.hold_active);
    const task_wallpaper_worker_result_t commit_during_delete = {
        .session_epoch = task_wallpaper_session_epoch(&pending),
        .type = TASK_WALLPAPER_RESULT_COMMIT_COMPLETE,
        .payload.commit = {.item_id = UINT32_C(0xfeedbeef)},
    };
    assert(task_wallpaper_enqueue_worker_result(
        &pending, &commit_during_delete));
    assert(!task_wallpaper_tick(&pending, 13U));
    assert(!task_wallpaper_take_worker_command(
        &pending, &worker_command));
    assert(wallpaper_delete_owner_active(&pending));

    const task_wallpaper_worker_result_t deleted = {
        .session_epoch = task_wallpaper_session_epoch(&pending),
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = visible_item_id,
            .result = TASK_WALLPAPER_DELETE_RESULT_OK,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&pending, &deleted));
    const task_wallpaper_worker_result_t empty_repository = {
        .session_epoch = task_wallpaper_session_epoch(&pending),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 0U,
            .custom_capacity = 1U,
            .page_offset = 0U,
            .item_count = 0U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &pending, &empty_repository));
    assert(task_wallpaper_tick(&pending, 20U));
    assert(!task_wallpaper_take_worker_command(
        &pending, &worker_command));
    assert(task_wallpaper_take_state(&pending, 20U, &state));
    assert(state.payload.wallpaper.carousel.total_count == 0U);
    assert(state.payload.wallpaper.carousel.total_count == 0U);
    assert(state.payload.wallpaper.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(!wallpaper_delete_owner_active(&pending));

    task_wallpaper_t failed;
    initialize_wallpaper_delete_task(&failed, visible_item_id);
    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_SELECT);
    command.payload.wallpaper_select.item_id = visible_item_id;
    assert(task_wallpaper_handle_command(&failed, &command, 21U));
    arm_wallpaper_delete(&failed, visible_item_id, 22U);
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, visible_item_id);
    assert(task_wallpaper_handle_command(&failed, &command, 24U));
    assert(task_wallpaper_take_worker_command(
        &failed, &worker_command));
    const task_wallpaper_worker_result_t failure = {
        .session_epoch = task_wallpaper_session_epoch(&failed),
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = visible_item_id,
            .result = TASK_WALLPAPER_DELETE_RESULT_NOT_FOUND,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&failed, &failure));
    assert(task_wallpaper_tick(&failed, 23U));
    assert(task_wallpaper_take_state(&failed, 23U, &state));
    assert(state.payload.wallpaper.carousel.selected_item_id == visible_item_id);
    assert(state.payload.wallpaper.carousel.total_count == 1U);
    assert((*wallpaper_test_item_at(&state, 0U)).item_id == visible_item_id);
    assert(state.payload.wallpaper.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(state.payload.wallpaper.error_code ==
           APP_UI_WALLPAPER_ERROR_DELETE_FAILED);
    assert(!wallpaper_delete_owner_active(&failed));
    assert(task_wallpaper_take_worker_command(
        &failed, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);
    const task_wallpaper_worker_result_t retained_after_failure = {
        .session_epoch = task_wallpaper_session_epoch(&failed),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 1U,
            .custom_capacity = 1U,
            .page_offset = 0U,
            .item_count = 1U,
            .items = {{
                .item_id = visible_item_id,
                .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
                .available = 1U,
            }},
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &failed, &retained_after_failure));
    assert(task_wallpaper_tick(&failed, 24U));
    assert(failed.state.focused_item_id == visible_item_id);
    arm_wallpaper_delete(&failed, visible_item_id, 25U);
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, visible_item_id);
    assert(task_wallpaper_handle_command(&failed, &command, 27U));
    assert(task_wallpaper_take_worker_command(
        &failed, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(worker_command.item_id == visible_item_id);

    task_wallpaper_t disconnected;
    initialize_wallpaper_delete_task(
        &disconnected, visible_item_id);
    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_SELECT);
    command.payload.wallpaper_select.item_id = visible_item_id;
    assert(task_wallpaper_handle_command(
        &disconnected, &command, 25U));
    const task_wallpaper_worker_result_t disconnected_status = {
        .session_epoch =
            task_wallpaper_session_epoch(&disconnected),
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE,
            .status = APP_UI_WALLPAPER_BLE_STATUS_ADVERTISING,
            .error_code = APP_UI_WALLPAPER_ERROR_NONE,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &disconnected, &disconnected_status));
    assert(task_wallpaper_tick(&disconnected, 26U));
    assert(task_wallpaper_take_state(
        &disconnected, 26U, &state));
    assert(state.payload.wallpaper.page ==
           WALLPAPER_PAGE_CAROUSEL);
    assert(state.payload.wallpaper.carousel.selected_item_id ==
           visible_item_id);
    assert(state.payload.wallpaper.carousel.total_count == 1U);
    assert(state.payload.wallpaper.carousel.total_count == 1U);
    assert((*wallpaper_test_item_at(&state, 0U)).item_id ==
           visible_item_id);
    assert(!task_wallpaper_take_worker_command(
        &disconnected, &worker_command));
}

static void initialize_wallpaper_carousel_window(
    task_wallpaper_t *task,
    const app_ui_wallpaper_item_t *items,
    uint16_t total_count, uint16_t page_offset,
    uint8_t item_count);

static void test_wallpaper_delete_confirmation_requires_committed_focus(void)
{
    const app_ui_wallpaper_item_t items[] = {
        {.item_id = 71U, .available = 1U},
        {.item_id = 72U, .available = 1U},
    };
    task_wallpaper_t task;
    initialize_wallpaper_carousel_window(
        &task, items, 2U, 0U, 2U);
    assert(task.state.focused_item_id == 71U);
    arm_wallpaper_delete(&task, 72U, 3U);

    app_ui_command_t command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, 72U);
    assert(task_wallpaper_handle_command(&task, &command, 5U));
    assert(!wallpaper_delete_owner_active(&task));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(task.state.error_code ==
           APP_UI_WALLPAPER_ERROR_DELETE_FAILED);

    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));
}

static void initialize_wallpaper_carousel_window(
    task_wallpaper_t *task,
    const app_ui_wallpaper_item_t *items,
    uint16_t total_count, uint16_t page_offset,
    uint8_t item_count)
{
    task_wallpaper_init(task);
    const app_ui_command_t open = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    assert(task_wallpaper_handle_command(task, &open, 1U));
    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_START);
    assert(task_wallpaper_take_worker_command(task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);

    task_wallpaper_worker_result_t repository = {
        .session_epoch = task_wallpaper_session_epoch(task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = total_count,
            .custom_capacity = 8U,
            .page_offset = page_offset,
            .item_count = item_count,
        },
    };
    memcpy(repository.payload.repository.items, items,
           (size_t)item_count * sizeof(items[0]));
    assert(task_wallpaper_enqueue_worker_result(task, &repository));
    assert(task_wallpaper_tick(task, 2U));
    app_ui_msg_t ignored;
    assert(task_wallpaper_take_state(task, 2U, &ignored));
}

static app_ui_msg_t take_wallpaper_task_state(
    task_wallpaper_t *task, uint64_t now_ms)
{
    assert(task != NULL);
    task->dirty = true;
    app_ui_msg_t message;
    assert(task_wallpaper_take_state(task, now_ms, &message));
    return message;
}

static void test_wallpaper_controller_rejects_cross_window_snapshots(void)
{
    app_ui_msg_t state =
        wallpaper_carousel_message(100U, 0U, 6U);
    assert(state.payload.wallpaper.carousel.total_count == 6U);
    assert(state.payload.wallpaper.carousel.total_count ==
           APP_UI_WALLPAPER_PAGE_ITEMS);
    assert_wallpaper_invalid_cache_state(&state);

    state = wallpaper_carousel_message(100U, 0U, 4U);
    state.payload.wallpaper.carousel.total_count = 2U;
    assert_wallpaper_invalid_cache_state(&state);

    state = wallpaper_carousel_message(101U, 1U, 2U);
    state.payload.wallpaper.page_offset = 1U;
    assert_wallpaper_invalid_cache_state(&state);
}

static void initialize_delete_reveal_task_and_view(
    task_wallpaper_t *task, lv_obj_t **target_out,
    lv_obj_t **current_out)
{
    static const app_ui_wallpaper_item_t items[] = {
        {.item_id = 70U, .available = 1U},
    };
    assert(task != NULL);
    assert(target_out != NULL);
    assert(current_out != NULL);
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    initialize_wallpaper_carousel_window(
        task, items, 1U, 0U, 1U);
    const app_ui_msg_t state =
        take_wallpaper_task_state(task, 3U);
    wallpaper_controller_state(&state);
    *target_out = wallpaper_target(face);
    *current_out =
        wallpaper_current_visual(*target_out);
    assert(fake_lvgl_image_source(*current_out) != NULL);
}

static task_wallpaper_worker_result_t wallpaper_ble_result(
    const task_wallpaper_t *task,
    app_ui_wallpaper_ble_status_t status,
    app_ui_wallpaper_error_t error)
{
    assert(task != NULL);
    return (task_wallpaper_worker_result_t){
        .session_epoch = task_wallpaper_session_epoch(task),
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE,
            .status = status,
            .error_code = error,
        },
    };
}

static app_ui_command_t logged_wallpaper_command(
    app_ui_command_type_t type)
{
    for (size_t index = 0U;
         index < s_command_log_count; ++index) {
        if (s_command_log[index].type == type) {
            return s_command_log[index];
        }
    }
    assert(false);
    return (app_ui_command_t){0};
}

static app_ui_command_t latest_logged_wallpaper_command(
    app_ui_command_type_t type)
{
    for (size_t index = s_command_log_count; index > 0U; --index) {
        if (s_command_log[index - 1U].type == type) {
            return s_command_log[index - 1U];
        }
    }
    assert(false);
    return (app_ui_command_t){0};
}

static void test_wallpaper_delete_reveal_post_failure_rebounds(void)
{
    task_wallpaper_t task;
    lv_obj_t *target;
    lv_obj_t *current;
    initialize_delete_reveal_task_and_view(
        &task, &target, &current);
    reset_command_counts();
    s_command_post_result = ESP_ERR_NO_MEM;

    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    wallpaper_release(target, 200, 272);
    assert(fake_lvgl_active_animation_count() == 1U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(task.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);

    s_command_post_result = ESP_OK;
    wallpaper_controller_destroy();
}

static void test_wallpaper_delete_reveal_admitted_drop_times_out(void)
{
    task_wallpaper_t task;
    lv_obj_t *target;
    lv_obj_t *current;
    initialize_delete_reveal_task_and_view(
        &task, &target, &current);
    reset_command_counts();

    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);

    const task_wallpaper_worker_result_t irrelevant =
        wallpaper_ble_result(
            &task, APP_UI_WALLPAPER_BLE_STATUS_ERROR,
            APP_UI_WALLPAPER_ERROR_TIMEOUT);
    assert(task_wallpaper_enqueue_worker_result(
        &task, &irrelevant));
    assert(task_wallpaper_tick(&task, 4U));
    app_ui_msg_t state =
        take_wallpaper_task_state(&task, 4U);
    wallpaper_controller_state(&state);
    assert(task.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);

    fake_lvgl_fire_timers();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 1U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);
    wallpaper_controller_destroy();
}

static void test_wallpaper_delete_reveal_authoritative_acknowledges(void)
{
    task_wallpaper_t task;
    lv_obj_t *target;
    lv_obj_t *current;
    initialize_delete_reveal_task_and_view(
        &task, &target, &current);
    reset_command_counts();

    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_active_animation_count() == 0U);
    const app_ui_command_t reveal =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL);
    assert(task_wallpaper_handle_command(
        &task, &reveal, 4U));
    assert(task.delete_state ==
           APP_UI_WALLPAPER_DELETE_REVEALED);
    const app_ui_msg_t state =
        take_wallpaper_task_state(&task, 4U);
    wallpaper_controller_state(&state);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 1U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);

    app_ui_command_t arm = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE_ARM, 70U);
    assert(task_wallpaper_handle_command(
        &task, &arm, 5U));
    const app_ui_msg_t armed_state =
        take_wallpaper_task_state(&task, 5U);
    wallpaper_controller_state(&armed_state);
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_destroy();
}

static void test_wallpaper_delete_ack_new_gesture_suppresses_late_success(void)
{
    task_wallpaper_t task;
    lv_obj_t *target;
    lv_obj_t *current;
    initialize_delete_reveal_task_and_view(
        &task, &target, &current);
    reset_command_counts();

    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    const app_ui_command_t reveal =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(fake_lvgl_live_timer_count() == 0U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
    const app_ui_command_t close =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE);

    wallpaper_press(target, 200, 200);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_align_y(current) == 0);
    reset_command_counts();
    wallpaper_move(target, 200, 240);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
    wallpaper_release(target, 200, 240);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);
    assert(task_wallpaper_handle_command(
        &task, &reveal, 4U));
    app_ui_msg_t state =
        take_wallpaper_task_state(&task, 4U);
    wallpaper_controller_state(&state);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 0U);
    assert(fake_lvgl_align_y(current) == 0);
    assert(fake_lvgl_live_timer_count() == 0U);

    assert(task_wallpaper_handle_command(
        &task, &close, 5U));
    state = take_wallpaper_task_state(&task, 5U);
    wallpaper_controller_state(&state);
    assert(fake_lvgl_align_y(current) == 0);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 0U);

    const task_wallpaper_worker_result_t late_closed =
        wallpaper_ble_result(
            &task, APP_UI_WALLPAPER_BLE_STATUS_ERROR,
            APP_UI_WALLPAPER_ERROR_TIMEOUT);
    assert(task_wallpaper_enqueue_worker_result(
        &task, &late_closed));
    assert(task_wallpaper_tick(&task, 6U));
    state = take_wallpaper_task_state(&task, 6U);
    wallpaper_controller_state(&state);
    assert(fake_lvgl_align_y(current) == 0);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 0U);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    const app_ui_command_t next_reveal =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL);
    assert(task_wallpaper_handle_command(
        &task, &next_reveal, 7U));
    state = take_wallpaper_task_state(&task, 7U);
    wallpaper_controller_state(&state);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);
    wallpaper_controller_destroy();
}

static void test_wallpaper_delete_drop_close_barrier_allows_next_generation(void)
{
    task_wallpaper_t task;
    lv_obj_t *target;
    lv_obj_t *current;
    initialize_delete_reveal_task_and_view(
        &task, &target, &current);
    reset_command_counts();

    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    const app_ui_command_t dropped_reveal =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL);
    (void)dropped_reveal;
    fake_lvgl_fire_timers();
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);

    const app_ui_command_t barrier =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE);
    assert(task_wallpaper_handle_command(
        &task, &barrier, 4U));
    assert(task.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);
    const uint32_t expected_close_sequence = task.sequence;
    app_ui_msg_t state =
        take_wallpaper_task_state(&task, 4U);
    assert(state.sequence == expected_close_sequence);
    assert(task.sequence == expected_close_sequence + 1U);
    wallpaper_controller_state(&state);
    assert(fake_lvgl_live_timer_count() == 0U);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    const app_ui_command_t next_reveal =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL);
    assert(task_wallpaper_handle_command(
        &task, &next_reveal, 5U));
    state = take_wallpaper_task_state(&task, 5U);
    wallpaper_controller_state(&state);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_destroy();
}

static void test_wallpaper_delete_close_retry_admits_and_waits_for_closed(void)
{
    task_wallpaper_t task;
    lv_obj_t *target;
    lv_obj_t *current;
    initialize_delete_reveal_task_and_view(
        &task, &target, &current);
    reset_command_counts();

    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    s_command_post_result = ESP_ERR_NO_MEM;
    fake_lvgl_fire_timers();
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);

    s_command_post_result = ESP_OK;
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 2U);
    assert(fake_lvgl_live_timer_count() == 0U);

    const app_ui_command_t close =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE);
    assert(task_wallpaper_handle_command(
        &task, &close, 4U));
    const app_ui_msg_t closed =
        take_wallpaper_task_state(&task, 4U);
    wallpaper_controller_state(&closed);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_align_y(current) == 0);
    wallpaper_controller_destroy();
}

static void test_wallpaper_delete_close_retry_exhaustion_stays_fail_closed(void)
{
    task_wallpaper_t task;
    lv_obj_t *target;
    lv_obj_t *current;
    initialize_delete_reveal_task_and_view(
        &task, &target, &current);
    reset_command_counts();

    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);

    s_command_post_result = ESP_ERR_NO_MEM;
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 2U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] ==
           WALLPAPER_VIEW_CLOSE_RETRY_LIMIT);
    assert(fake_lvgl_live_timer_count() == 0U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] ==
           WALLPAPER_VIEW_CLOSE_RETRY_LIMIT);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);

    app_ui_msg_t repeated_open =
        take_wallpaper_task_state(&task, 4U);
    repeated_open.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    wallpaper_controller_state(&repeated_open);
    repeated_open.sequence++;
    repeated_open.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_ARMED;
    wallpaper_controller_state(&repeated_open);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] ==
           WALLPAPER_VIEW_CLOSE_RETRY_LIMIT);
    assert(fake_lvgl_align_y(current) == 0);

    s_command_post_result = ESP_OK;
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 240);
    wallpaper_release(target, 200, 240);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] ==
           WALLPAPER_VIEW_CLOSE_RETRY_LIMIT + 1U);
    assert(fake_lvgl_live_timer_count() == 0U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);

    const app_ui_command_t close =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_CLOSE);
    assert(task_wallpaper_handle_command(
        &task, &close, 4U));
    app_ui_msg_t state =
        take_wallpaper_task_state(&task, 4U);
    wallpaper_controller_state(&state);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    const app_ui_command_t reveal =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL);
    assert(task_wallpaper_handle_command(
        &task, &reveal, 5U));
    state = take_wallpaper_task_state(&task, 5U);
    wallpaper_controller_state(&state);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) ==
           WALLPAPER_VIEW_DELETE_REVEAL_PX);
    wallpaper_controller_destroy();
}

static void test_wallpaper_delete_close_barrier_requires_strict_newer_closed(void)
{
    task_wallpaper_t task;
    lv_obj_t *target;
    lv_obj_t *current;
    initialize_delete_reveal_task_and_view(
        &task, &target, &current);
    reset_command_counts();

    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    const app_ui_command_t reveal =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL);
    fake_lvgl_fire_timers();
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
    assert(fake_lvgl_align_y(current) == 0);

    assert(task_wallpaper_handle_command(
        &task, &reveal, 4U));
    app_ui_msg_t old_open =
        take_wallpaper_task_state(&task, 4U);
    const uint32_t barrier_sequence =
        old_open.sequence - 1U;
    wallpaper_controller_state(&old_open);
    assert(fake_lvgl_align_y(current) == 0);

    app_ui_msg_t stale_closed = old_open;
    stale_closed.sequence = barrier_sequence - 1U;
    stale_closed.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_CLOSED;
    wallpaper_controller_state(&stale_closed);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);

    old_open.sequence = barrier_sequence - 1U;
    wallpaper_controller_state(&old_open);

    app_ui_msg_t equal_closed = stale_closed;
    equal_closed.sequence = barrier_sequence;
    wallpaper_controller_state(&equal_closed);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);

    old_open.sequence = barrier_sequence;
    old_open.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_ARMED;
    wallpaper_controller_state(&old_open);
    assert(fake_lvgl_align_y(current) == 0);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 0U);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);

    app_ui_msg_t fresh_closed = equal_closed;
    fresh_closed.sequence = barrier_sequence + 1U;
    wallpaper_controller_state(&fresh_closed);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    wallpaper_release(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    wallpaper_controller_destroy();
}

static void test_wallpaper_delete_close_retry_lifecycle_cleanup(void)
{
    for (uint8_t lifecycle_case = 0U;
         lifecycle_case < 6U; ++lifecycle_case) {
        task_wallpaper_t task;
        lv_obj_t *target;
        lv_obj_t *current;
        bool destroyed = false;
        initialize_delete_reveal_task_and_view(
            &task, &target, &current);
        reset_command_counts();
        wallpaper_press(target, 200, 200);
        wallpaper_move(target, 200, 272);
        wallpaper_release(target, 200, 272);
        s_command_post_result = ESP_ERR_NO_MEM;
        fake_lvgl_fire_timers();
        assert(fake_lvgl_live_timer_count() == 1U);
        assert(s_command_counts[
                   APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);

        if (lifecycle_case == 0U) {
            const app_ui_msg_t closed =
                take_wallpaper_task_state(&task, 4U);
            wallpaper_controller_state(&closed);
            assert(fake_lvgl_live_timer_count() == 0U);
        } else if (lifecycle_case == 1U) {
            app_ui_msg_t pending =
                take_wallpaper_task_state(&task, 4U);
            pending.payload.wallpaper.delete_state =
                APP_UI_WALLPAPER_DELETE_PENDING;
            wallpaper_controller_state(&pending);
            assert(fake_lvgl_live_timer_count() == 0U);
        } else if (lifecycle_case == 2U) {
            wallpaper_controller_leave();
            assert(fake_lvgl_live_timer_count() == 0U);
        } else if (lifecycle_case == 3U) {
            wallpaper_controller_destroy();
            destroyed = true;
            assert(fake_lvgl_live_timer_count() == 0U);
        } else if (lifecycle_case == 4U) {
            s_command_post_result = ESP_OK;
            assert(lv_obj_send_event(
                       target, LV_EVENT_CANCEL, NULL) ==
                   LV_RESULT_OK);
            assert(fake_lvgl_live_timer_count() == 0U);
            assert(s_command_counts[
                       APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 2U);
        } else {
            s_command_post_result = ESP_OK;
            wallpaper_press(target, 200, 200);
            assert(fake_lvgl_live_timer_count() == 0U);
            assert(s_command_counts[
                       APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 2U);
        }
        fake_lvgl_fire_timers();
        assert(fake_lvgl_live_timer_count() == 0U);
        if (!destroyed) {
            wallpaper_controller_destroy();
        }
    }
}

static void test_wallpaper_delete_ack_before_release_cancels_authoritative_open(void)
{
    for (uint8_t cancel_case = 0U;
         cancel_case < 2U; ++cancel_case) {
        task_wallpaper_t task;
        lv_obj_t *target;
        lv_obj_t *current;
        initialize_delete_reveal_task_and_view(
            &task, &target, &current);
        reset_command_counts();

        wallpaper_press(target, 200, 200);
        wallpaper_move(target, 200, 272);
        const app_ui_command_t reveal =
            logged_wallpaper_command(
                APP_UI_CMD_WALLPAPER_DELETE_REVEAL);
        assert(task_wallpaper_handle_command(
            &task, &reveal, 4U));
        app_ui_msg_t state =
            take_wallpaper_task_state(&task, 4U);
        wallpaper_controller_state(&state);
        assert(task.delete_state ==
               APP_UI_WALLPAPER_DELETE_REVEALED);
        assert(fake_lvgl_align_y(current) ==
               WALLPAPER_VIEW_DELETE_REVEAL_PX);
        assert(fake_lvgl_live_timer_count() == 0U);
        if (cancel_case == 1U) {
            const app_ui_command_t arm =
                wallpaper_delete_command(
                    APP_UI_CMD_WALLPAPER_DELETE_ARM,
                    70U);
            assert(task_wallpaper_handle_command(
                &task, &arm, 5U));
            state = take_wallpaper_task_state(
                &task, 5U);
            wallpaper_controller_state(&state);
            assert(task.delete_state ==
                   APP_UI_WALLPAPER_DELETE_ARMED);
        }
        reset_command_counts();

        if (cancel_case == 0U) {
            wallpaper_move(target, 200, 240);
            wallpaper_release(target, 200, 240);
        } else {
            assert(lv_obj_send_event(
                       target, LV_EVENT_CANCEL, NULL) ==
                   LV_RESULT_OK);
        }
        assert(s_command_counts[
                   APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
        const app_ui_command_t close =
            logged_wallpaper_command(
                APP_UI_CMD_WALLPAPER_DELETE_CLOSE);
        assert(fake_lvgl_live_timer_count() == 0U);
        assert(fake_lvgl_active_animation_count() == 1U);
        fake_lvgl_finish_animations();
        assert(fake_lvgl_align_y(current) == 0);

        assert(task_wallpaper_handle_command(
            &task, &close, 6U));
        state = take_wallpaper_task_state(&task, 6U);
        wallpaper_controller_state(&state);
        assert(task.delete_state ==
               APP_UI_WALLPAPER_DELETE_CLOSED);
        assert(fake_lvgl_align_y(current) == 0);
        assert(s_command_counts[
                   APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);

        const task_wallpaper_worker_result_t late_closed =
            wallpaper_ble_result(
                &task, APP_UI_WALLPAPER_BLE_STATUS_ERROR,
                APP_UI_WALLPAPER_ERROR_TIMEOUT);
        assert(task_wallpaper_enqueue_worker_result(
            &task, &late_closed));
        assert(task_wallpaper_tick(&task, 7U));
        state = take_wallpaper_task_state(&task, 7U);
        wallpaper_controller_state(&state);
        assert(s_command_counts[
                   APP_UI_CMD_WALLPAPER_DELETE_CLOSE] == 1U);
        assert(fake_lvgl_align_y(current) == 0);
        wallpaper_controller_destroy();
    }
}

static void test_wallpaper_delete_ack_lifecycle_cleanup_is_idempotent(void)
{
    for (uint8_t lifecycle_case = 0U;
         lifecycle_case < 3U; ++lifecycle_case) {
        task_wallpaper_t task;
        lv_obj_t *target;
        lv_obj_t *current;
        initialize_delete_reveal_task_and_view(
            &task, &target, &current);
        reset_command_counts();
        wallpaper_press(target, 200, 200);
        wallpaper_move(target, 200, 272);
        wallpaper_release(target, 200, 272);
        assert(fake_lvgl_live_timer_count() == 1U);

        if (lifecycle_case == 0U) {
            assert(lv_obj_send_event(
                       target, LV_EVENT_CANCEL, NULL) ==
                   LV_RESULT_OK);
            assert(fake_lvgl_live_timer_count() == 0U);
            assert(fake_lvgl_active_animation_count() == 1U);
            fake_lvgl_finish_animations();
            assert(fake_lvgl_align_y(current) == 0);
        } else if (lifecycle_case == 1U) {
            app_ui_msg_t pending =
                take_wallpaper_task_state(&task, 4U);
            pending.payload.wallpaper.delete_state =
                APP_UI_WALLPAPER_DELETE_PENDING;
            wallpaper_controller_state(&pending);
            assert(fake_lvgl_live_timer_count() == 0U);
            assert(fake_lvgl_active_animation_count() == 1U);
            assert(fake_lvgl_align_y(current) ==
                   WALLPAPER_VIEW_DELETE_REVEAL_PX);
            fake_lvgl_finish_animations();
            assert(fake_lvgl_align_y(current) == 0);
        } else {
            wallpaper_controller_leave();
            assert(fake_lvgl_live_timer_count() == 0U);
        }
        fake_lvgl_fire_timers();
        assert(fake_lvgl_live_timer_count() == 0U);
        wallpaper_controller_destroy();
    }
}

static void test_wallpaper_delete_reveal_transferring_rejects(void)
{
    task_wallpaper_t task;
    lv_obj_t *target;
    lv_obj_t *current;
    initialize_delete_reveal_task_and_view(
        &task, &target, &current);
    reset_command_counts();

    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 200, 272);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 1U);
    const app_ui_command_t reveal =
        logged_wallpaper_command(
            APP_UI_CMD_WALLPAPER_DELETE_REVEAL);
    wallpaper_release(target, 200, 272);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_active_animation_count() == 0U);
    const task_wallpaper_worker_result_t transferring =
        wallpaper_ble_result(
            &task,
            APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING,
            APP_UI_WALLPAPER_ERROR_NONE);
    assert(task_wallpaper_enqueue_worker_result(
        &task, &transferring));
    assert(task_wallpaper_tick(&task, 4U));
    app_ui_msg_t state =
        take_wallpaper_task_state(&task, 4U);
    wallpaper_controller_state(&state);
    assert(task.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake_lvgl_active_animation_count() == 1U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_align_y(current) == 0);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(!task_wallpaper_handle_command(
        &task, &reveal, 5U));
    assert(task.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);
    wallpaper_controller_destroy();
}

static void test_wallpaper_delete_failure_refresh_falls_back_first(void)
{
    const app_ui_wallpaper_item_t initial[] = {
        {.item_id = 81U, .available = 1U},
        {.item_id = 82U, .available = 1U},
    };
    task_wallpaper_t task;
    initialize_wallpaper_carousel_window(
        &task, initial, 2U, 0U, 2U);
    app_ui_command_t command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_SELECT, 82U);
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    arm_wallpaper_delete(&task, 82U, 4U);
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, 82U);
    assert(task_wallpaper_handle_command(&task, &command, 6U));

    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    const task_wallpaper_worker_result_t failure = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = 82U,
            .result = TASK_WALLPAPER_DELETE_RESULT_NOT_FOUND,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &failure));
    assert(task_wallpaper_tick(&task, 7U));
    assert(!wallpaper_delete_owner_active(&task));
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);

    const task_wallpaper_worker_result_t missing_focus = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 2U,
            .custom_capacity = 8U,
            .page_offset = 0U,
            .item_count = 2U,
            .items = {
                {.item_id = 91U, .available = 1U},
                {.item_id = 92U, .available = 1U},
            },
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &task, &missing_focus));
    assert(task_wallpaper_tick(&task, 8U));
    assert(task.state.focused_item_id == 91U);
    assert(task.state.focused_visible_index == 0U);
}

static void test_wallpaper_carousel_cross_window_commits_focus_atomically(void)
{
    const app_ui_wallpaper_item_t first_window[] = {
        {.item_id = 10U, .available = 1U},
        {.item_id = 20U, .available = 1U},
        {.item_id = 30U, .available = 1U},
        {.item_id = 40U, .available = 1U},
    };
    task_wallpaper_t task;
    initialize_wallpaper_carousel_window(
        &task, first_window, 6U, 0U, 4U);

    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_SELECT);
    command.payload.wallpaper_select.item_id = 40U;
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    command.type = APP_UI_CMD_WALLPAPER_DELETE_REVEAL;
    assert(task_wallpaper_handle_command(&task, &command, 4U));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_REVEALED);

    command.type = APP_UI_CMD_WALLPAPER_SELECT;
    command.payload.wallpaper_select.item_id = 40U;
    assert(task_wallpaper_handle_command(&task, &command, 5U));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(task.state.focused_item_id == 40U);
    assert(task.state.focused_visible_index == 3U);

    command.type = APP_UI_CMD_WALLPAPER_DELETE_REVEAL;
    assert(task_wallpaper_handle_command(&task, &command, 6U));
    command.type = APP_UI_CMD_WALLPAPER_NEXT_PAGE;
    assert(task_wallpaper_handle_command(&task, &command, 7U));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(task.state.focused_item_id == 40U);
    assert(task.state.focused_visible_index == 3U);
    assert(task.state.transition_target_visible_index == 4U);
    assert(task.state.transition_direction == 1);
    assert(task.state.transition_active);

    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);
    assert(worker_command.page_offset == 4U);

    const task_wallpaper_worker_result_t noncanonical_target = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 6U,
            .custom_capacity = 8U,
            .page_offset = 3U,
            .item_count = 3U,
            .items = {
                {.item_id = 40U, .available = 1U},
                {.item_id = 50U, .available = 1U},
                {.item_id = 60U, .available = 1U},
            },
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &task, &noncanonical_target));
    assert(task_wallpaper_tick(&task, 6U));
    assert(task.state.focused_item_id == 40U);
    assert(task.state.focused_visible_index == 3U);
    assert(task.state.page_offset == 0U);
    assert(task.state.transition_active);
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);
    assert(worker_command.page_offset == 4U);

    const task_wallpaper_worker_result_t missing_target = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 6U,
            .custom_capacity = 8U,
            .page_offset = 4U,
            .item_count = 0U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &task, &missing_target));
    assert(task_wallpaper_tick(&task, 6U));
    assert(task.state.focused_item_id == 40U);
    assert(task.state.focused_visible_index == 3U);
    assert(task.state.page_offset == 0U);
    assert(task.state.transition_active);
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);
    assert(worker_command.page_offset == 4U);

    const app_ui_wallpaper_item_t next_window[] = {
        {.item_id = 50U, .available = 1U},
        {.item_id = 60U, .available = 1U},
    };
    task_wallpaper_worker_result_t repository = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 6U,
            .custom_capacity = 8U,
            .page_offset = 4U,
            .item_count = 2U,
        },
    };
    memcpy(repository.payload.repository.items, next_window,
           sizeof(next_window));
    assert(task_wallpaper_enqueue_worker_result(&task, &repository));
    assert(task_wallpaper_tick(&task, 7U));
    assert(task.state.focused_item_id == 40U);
    assert(task.state.focused_visible_index == 3U);
    assert(task.state.transition_active);

    app_ui_msg_t state;
    assert(task_wallpaper_take_state(&task, 7U, &state));
    assert(state.payload.wallpaper.carousel.selected_item_id == 40U);
    assert(state.payload.wallpaper.carousel.selected_visible_index == 3U);
    assert(state.payload.wallpaper.carousel.transition_target_visible_index == 4U);
    assert(state.payload.wallpaper.carousel.transition_direction == 1);
    assert(state.payload.wallpaper.carousel.transition_active == 1U);
    assert(state.payload.wallpaper.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);

    command.type = APP_UI_CMD_WALLPAPER_SELECT;
    command.payload.wallpaper_select.item_id = 50U;
    assert(task_wallpaper_handle_command(&task, &command, 8U));
    assert(task.state.focused_item_id == 50U);
    assert(task.state.focused_visible_index == 4U);
    assert(!task.state.transition_active);

    command.type = APP_UI_CMD_WALLPAPER_NEXT_PAGE;
    assert(task_wallpaper_handle_command(&task, &command, 9U));
    command.type = APP_UI_CMD_WALLPAPER_SELECT;
    command.payload.wallpaper_select.item_id = 50U;
    assert(task_wallpaper_handle_command(&task, &command, 10U));
    assert(task.state.focused_item_id == 50U);
    assert(task.state.focused_visible_index == 4U);
    assert(!task.state.transition_active);
}

static void test_wallpaper_delete_gate_freezes_predelete_focus(void)
{
    const app_ui_wallpaper_item_t initial[] = {
        {.item_id = 101U, .available = 1U},
        {.item_id = 202U, .available = 1U},
        {.item_id = 303U, .available = 1U},
    };
    task_wallpaper_t task;
    initialize_wallpaper_carousel_window(
        &task, initial, 3U, 0U, 3U);
    assert(!wallpaper_delete_owner_active(&task));

    app_ui_command_t command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_SELECT, 202U);
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    arm_wallpaper_delete(&task, 202U, 4U);
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, 202U);
    assert(task_wallpaper_handle_command(&task, &command, 6U));
    assert(wallpaper_delete_owner_active(&task));
    assert(task.pending_delete_item_id == 202U);
    assert(task.state.delete_visible_index == 1U);

    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(worker_command.item_id == 202U);

    const task_wallpaper_worker_result_t wrong_delete_result = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = 303U,
            .result = TASK_WALLPAPER_DELETE_RESULT_OK,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &task, &wrong_delete_result));
    assert(!task_wallpaper_tick(&task, 7U));
    assert(wallpaper_delete_owner_active(&task));
    assert(task.pending_delete_item_id == 202U);
    assert(task.state.delete_visible_index == 1U);

    /*
     * Model a later business-state drift while the worker owns deletion.
     * Completion must use the index frozen at confirmation, not recapture
     * these mutable fields.
     */
    task.state.focused_item_id = 101U;
    task.state.focused_visible_index = 0U;
    const task_wallpaper_worker_result_t deleted = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = 202U,
            .result = TASK_WALLPAPER_DELETE_RESULT_OK,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &deleted));
    assert(!task_wallpaper_tick(&task, 8U));
    assert(wallpaper_delete_owner_active(&task));
    assert(task.state.delete_refresh_pending);
    assert(task.state.delete_visible_index == 1U);

    const task_wallpaper_worker_result_t refreshed = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 2U,
            .custom_capacity = 8U,
            .page_offset = 0U,
            .item_count = 2U,
            .items = {
                {.item_id = 101U, .available = 1U},
                {.item_id = 303U, .available = 1U},
            },
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &refreshed));
    assert(task_wallpaper_tick(&task, 9U));
    assert(!wallpaper_delete_owner_active(&task));
    assert(task.state.focused_item_id == 303U);
    assert(task.state.focused_visible_index == 1U);
}

static void test_wallpaper_delete_uses_predelete_index_and_blocks_conflicts(void)
{
    const app_ui_wallpaper_item_t initial[] = {
        {.item_id = 101U, .available = 1U},
        {.item_id = 202U, .available = 1U},
        {.item_id = 303U, .available = 1U},
    };
    task_wallpaper_t task;
    initialize_wallpaper_carousel_window(
        &task, initial, 3U, 0U, 3U);
    app_ui_command_t command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_SELECT, 202U);
    assert(task_wallpaper_handle_command(&task, &command, 3U));

    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, 202U);
    assert(!task_wallpaper_handle_command(&task, &command, 4U));
    task_wallpaper_worker_command_t worker_command;
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));

    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE_REVEAL, 202U);
    assert(task_wallpaper_handle_command(&task, &command, 5U));
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE_ARM, 202U);
    assert(task_wallpaper_handle_command(&task, &command, 6U));
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, 202U);
    assert(task_wallpaper_handle_command(&task, &command, 7U));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_PENDING);
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(worker_command.item_id == 202U);

    command.type = APP_UI_CMD_WALLPAPER_NEXT_PAGE;
    assert(!task_wallpaper_handle_command(&task, &command, 8U));
    assert(!task.state.transition_active);
    command.type = APP_UI_CMD_WALLPAPER_SELECT;
    command.payload.wallpaper_select.item_id = 101U;
    assert(!task_wallpaper_handle_command(&task, &command, 9U));
    assert(task.state.focused_item_id == 202U);
    assert(task.state.focused_visible_index == 1U);
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, 202U);
    assert(!task_wallpaper_handle_command(&task, &command, 10U));
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));

    const task_wallpaper_worker_result_t conflicting_transfer = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
        .payload.transfer = {
            .received_bytes = 1U,
            .total_bytes = 100U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &task, &conflicting_transfer));
    assert(!task_wallpaper_tick(&task, 11U));
    assert(task.state.transfer_received_bytes == 0U);
    assert(task.state.transfer_total_bytes == 0U);
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_PENDING);

    task_wallpaper_worker_result_t terminal_conflict =
        conflicting_transfer;
    terminal_conflict.payload.transfer.received_bytes = 0U;
    terminal_conflict.payload.transfer.total_bytes = 0U;
    terminal_conflict.payload.transfer.error_code =
        APP_UI_WALLPAPER_ERROR_FLASH_IO;
    assert(task_wallpaper_enqueue_worker_result(
        &task, &terminal_conflict));
    assert(!task_wallpaper_tick(&task, 12U));
    assert(task.state.error_code == APP_UI_WALLPAPER_ERROR_NONE);
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_PENDING);

    const task_wallpaper_worker_result_t deleted = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = 202U,
            .result = TASK_WALLPAPER_DELETE_RESULT_OK,
        },
    };
    const task_wallpaper_worker_result_t refreshed = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 2U,
            .custom_capacity = 8U,
            .page_offset = 0U,
            .item_count = 2U,
            .items = {
                {.item_id = 101U, .available = 1U},
                {.item_id = 303U, .available = 1U},
            },
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &deleted));
    assert(task_wallpaper_enqueue_worker_result(&task, &refreshed));
    assert(task_wallpaper_tick(&task, 13U));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(task.state.focused_item_id == 303U);
    assert(task.state.focused_visible_index == 1U);
    assert(task.state.total_count == 2U);
    assert(task.state.error_code == APP_UI_WALLPAPER_ERROR_NONE);

    task_wallpaper_t transfer_claimed;
    initialize_wallpaper_carousel_window(
        &transfer_claimed, initial, 3U, 0U, 3U);
    const task_wallpaper_worker_result_t transfer_status = {
        .session_epoch =
            task_wallpaper_session_epoch(&transfer_claimed),
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE,
            .status = APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &transfer_claimed, &transfer_status));
    assert(task_wallpaper_tick(&transfer_claimed, 13U));
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE_REVEAL, 101U);
    assert(!task_wallpaper_handle_command(
        &transfer_claimed, &command, 14U));
    assert(transfer_claimed.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);
}

static void test_wallpaper_delete_last_waits_for_previous_item_window(void)
{
    const app_ui_wallpaper_item_t last_window[] = {
        {.item_id = 500U, .available = 1U},
        {.item_id = 600U, .available = 1U},
    };
    task_wallpaper_t task;
    initialize_wallpaper_carousel_window(
        &task, last_window, 6U, 4U, 2U);
    app_ui_command_t command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_SELECT, 600U);
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    arm_wallpaper_delete(&task, 600U, 4U);
    command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, 600U);
    assert(task_wallpaper_handle_command(&task, &command, 6U));
    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    app_ui_msg_t state;
    assert(task_wallpaper_take_state(&task, 6U, &state));
    assert(state.payload.wallpaper.delete_state ==
           APP_UI_WALLPAPER_DELETE_PENDING);

    const task_wallpaper_worker_result_t deleted = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = 600U,
            .result = TASK_WALLPAPER_DELETE_RESULT_OK,
        },
    };
    const task_wallpaper_worker_result_t first_refresh = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 5U,
            .custom_capacity = 8U,
            .page_offset = 0U,
            .item_count = 4U,
            .items = {
                {.item_id = 100U, .available = 1U},
                {.item_id = 200U, .available = 1U},
                {.item_id = 300U, .available = 1U},
                {.item_id = 400U, .available = 1U},
            },
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &deleted));
    assert(task_wallpaper_enqueue_worker_result(
        &task, &first_refresh));
    assert(!task_wallpaper_tick(&task, 7U));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_PENDING);
    assert(task.state.focused_item_id == 600U);
    assert(task.state.focused_visible_index == 5U);
    assert(!task_wallpaper_take_state(&task, 7U, &state));
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);
    assert(worker_command.page_offset == 4U);

    const task_wallpaper_worker_result_t target_refresh = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 5U,
            .custom_capacity = 8U,
            .page_offset = 4U,
            .item_count = 1U,
            .items = {{
                .item_id = 500U,
                .available = 1U,
            }},
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &task, &target_refresh));
    assert(task_wallpaper_tick(&task, 8U));
    assert(task_wallpaper_take_state(&task, 8U, &state));
    assert(state.payload.wallpaper.delete_state ==
           APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(state.payload.wallpaper.carousel.selected_item_id == 500U);
    assert(state.payload.wallpaper.carousel.selected_visible_index == 4U);
    assert(state.payload.wallpaper.carousel.total_count == 5U);
}

static void test_wallpaper_close_waits_for_authoritative_delete_refresh(void)
{
    const app_ui_wallpaper_item_t item = {
        .item_id = 700U,
        .available = 1U,
    };
    task_wallpaper_t task;
    initialize_wallpaper_carousel_window(
        &task, &item, 1U, 0U, 1U);
    arm_wallpaper_delete(&task, 700U, 3U);
    app_ui_command_t command = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, 700U);
    assert(task_wallpaper_handle_command(&task, &command, 5U));
    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    const task_wallpaper_worker_result_t deleted = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = 700U,
            .result = TASK_WALLPAPER_DELETE_RESULT_OK,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &deleted));
    assert(!task_wallpaper_tick(&task, 6U));
    assert(task.state.delete_refresh_pending);

    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_CLOSE_APP);
    assert(!task_wallpaper_handle_command(&task, &command, 7U));
    assert(wallpaper_delete_owner_active(&task));
    assert(task.state.delete_refresh_pending);

    const task_wallpaper_worker_result_t empty_repository = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 0U,
            .custom_capacity = 1U,
            .page_offset = 0U,
            .item_count = 0U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(
        &task, &empty_repository));
    assert(task_wallpaper_tick(&task, 8U));
    assert(!wallpaper_delete_owner_active(&task));
    assert(!task.state.delete_refresh_pending);
    assert(task.state.delete_visible_index ==
           WALLPAPER_NO_VISIBLE_INDEX);
    assert(task_wallpaper_handle_command(&task, &command, 9U));
}

static void test_wallpaper_transfer_owner_wins_delete_confirmation(void)
{
    const uint32_t item_id = 800U;
    task_wallpaper_t task;
    initialize_wallpaper_delete_task(&task, item_id);
    arm_wallpaper_delete(&task, item_id, 3U);

    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_IDLE);
    assert(task_wallpaper_try_acquire_transfer(&task));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_TRANSFER);

    const app_ui_command_t confirm = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, item_id);
    assert(!task_wallpaper_handle_command(&task, &confirm, 5U));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_ARMED);
    assert(task.pending_delete_item_id == WALLPAPER_NO_ITEM_ID);
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_TRANSFER);
    task_wallpaper_worker_command_t worker_command;
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));
}

static void test_wallpaper_delete_owner_wins_transfer_acquisition(void)
{
    const uint32_t item_id = 801U;
    task_wallpaper_t task;
    initialize_wallpaper_delete_task(&task, item_id);
    arm_wallpaper_delete(&task, item_id, 3U);

    const app_ui_command_t confirm = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, item_id);
    assert(task_wallpaper_handle_command(&task, &confirm, 5U));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_PENDING);
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_DELETE);
    assert(!task_wallpaper_try_acquire_transfer(&task));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_DELETE);

    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(worker_command.item_id == item_id);
}

static void test_wallpaper_transfer_release_allows_delete_owner(void)
{
    const uint32_t item_id = 802U;
    task_wallpaper_t task;
    initialize_wallpaper_delete_task(&task, item_id);
    arm_wallpaper_delete(&task, item_id, 3U);
    assert(task_wallpaper_try_acquire_transfer(&task));

    const app_ui_command_t confirm = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, item_id);
    assert(!task_wallpaper_handle_command(&task, &confirm, 5U));
    assert(task_wallpaper_release_transfer(&task));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_IDLE);
    assert(task_wallpaper_handle_command(&task, &confirm, 6U));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_DELETE);

    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
}

static void test_wallpaper_delete_release_allows_transfer_owner(void)
{
    const uint32_t item_id = 803U;
    task_wallpaper_t task;
    initialize_wallpaper_delete_task(&task, item_id);
    arm_wallpaper_delete(&task, item_id, 3U);

    const app_ui_command_t confirm = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, item_id);
    assert(task_wallpaper_handle_command(&task, &confirm, 5U));
    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);

    const task_wallpaper_worker_result_t failed = {
        .session_epoch = task_wallpaper_session_epoch(&task),
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = item_id,
            .result = TASK_WALLPAPER_DELETE_RESULT_STORAGE_IO,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &failed));
    assert(task_wallpaper_tick(&task, 6U));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_IDLE);
    assert(task_wallpaper_try_acquire_transfer(&task));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_TRANSFER);
}

static void test_wallpaper_delete_owner_rejects_lifecycle_reservation(void)
{
    const uint32_t item_id = 900U;
    task_wallpaper_t task;
    initialize_wallpaper_delete_task(&task, item_id);
    arm_wallpaper_delete(&task, item_id, 3U);

    const app_ui_command_t confirm = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, item_id);
    assert(task_wallpaper_handle_command(&task, &confirm, 5U));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_DELETE);

    task_wallpaper_io_owner_t previous_owner =
        TASK_WALLPAPER_IO_OWNER_IDLE;
    assert(!task_wallpaper_try_acquire_lifecycle(
        &task, &previous_owner));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_DELETE);

    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(worker_command.item_id == item_id);
}

static void test_wallpaper_lifecycle_reservation_blocks_delete(void)
{
    const uint32_t item_id = 901U;
    task_wallpaper_t task;
    initialize_wallpaper_delete_task(&task, item_id);
    arm_wallpaper_delete(&task, item_id, 3U);

    task_wallpaper_io_owner_t previous_owner =
        TASK_WALLPAPER_IO_OWNER_DELETE;
    assert(task_wallpaper_try_acquire_lifecycle(
        &task, &previous_owner));
    assert(previous_owner == TASK_WALLPAPER_IO_OWNER_IDLE);
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_LIFECYCLE);

    previous_owner = TASK_WALLPAPER_IO_OWNER_DELETE;
    assert(!task_wallpaper_try_acquire_lifecycle(
        &task, &previous_owner));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_LIFECYCLE);

    const app_ui_command_t confirm = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, item_id);
    assert(!task_wallpaper_handle_command(&task, &confirm, 5U));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_ARMED);
    assert(task.pending_delete_item_id == WALLPAPER_NO_ITEM_ID);
    task_wallpaper_worker_command_t worker_command;
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));
}

static void test_wallpaper_lifecycle_promotion_survives_transfer_release(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);

    assert(task_wallpaper_try_acquire_transfer(&task));
    task_wallpaper_io_owner_t previous_owner =
        TASK_WALLPAPER_IO_OWNER_IDLE;
    assert(task_wallpaper_try_acquire_closed_lifecycle(
        &task, &previous_owner));
    assert(previous_owner == TASK_WALLPAPER_IO_OWNER_TRANSFER);
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_LIFECYCLE);

    assert(!task_wallpaper_release_transfer(&task));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_LIFECYCLE);

    const app_ui_command_t open = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    assert(!task_wallpaper_handle_command(&task, &open, 5U));
    assert(!task_wallpaper_try_acquire_transfer(&task));
    task_wallpaper_worker_command_t worker_command;
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));

    assert(task_wallpaper_release_lifecycle(&task));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_IDLE);
}

static void test_wallpaper_lifecycle_rollback_restores_idle_owner(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);

    task_wallpaper_io_owner_t previous_owner =
        TASK_WALLPAPER_IO_OWNER_DELETE;
    assert(task_wallpaper_try_acquire_lifecycle(
        &task, &previous_owner));
    assert(previous_owner == TASK_WALLPAPER_IO_OWNER_IDLE);
    assert(task_wallpaper_rollback_lifecycle(
        &task, previous_owner));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_IDLE);
}

static void test_wallpaper_lifecycle_rollback_restores_transfer_owner(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);

    assert(task_wallpaper_try_acquire_transfer(&task));
    task_wallpaper_io_owner_t previous_owner =
        TASK_WALLPAPER_IO_OWNER_IDLE;
    assert(task_wallpaper_try_acquire_lifecycle(
        &task, &previous_owner));
    assert(previous_owner == TASK_WALLPAPER_IO_OWNER_TRANSFER);
    assert(task_wallpaper_rollback_lifecycle(
        &task, previous_owner));
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_TRANSFER);
    assert(task_wallpaper_release_transfer(&task));
}

static void test_wallpaper_closed_lifecycle_admission_rolls_back_open_session(
    void)
{
    const uint32_t item_id = 904U;
    task_wallpaper_t task;
    initialize_wallpaper_delete_task(&task, item_id);
    assert(task_wallpaper_try_acquire_transfer(&task));
    const uint64_t session_epoch =
        task_wallpaper_session_epoch(&task);
    const uint32_t sequence = task.sequence;

    task_wallpaper_io_owner_t previous_owner =
        TASK_WALLPAPER_IO_OWNER_IDLE;
    assert(!task_wallpaper_try_acquire_closed_lifecycle(
        &task, &previous_owner));
    assert(previous_owner == TASK_WALLPAPER_IO_OWNER_TRANSFER);
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_TRANSFER);
    assert(atomic_load_explicit(
        &task.session_open, memory_order_acquire));
    assert(task_wallpaper_session_epoch(&task) == session_epoch);
    assert(task.sequence == sequence);
    task_wallpaper_worker_command_t worker_command;
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));
    assert(task_wallpaper_release_transfer(&task));
}

static void test_wallpaper_stopped_lifecycle_blocks_io_until_restart_release(
    void)
{
    const uint32_t item_id = 905U;
    task_wallpaper_t task;
    task_wallpaper_init(&task);

    task_wallpaper_io_owner_t previous_owner =
        TASK_WALLPAPER_IO_OWNER_DELETE;
    assert(task_wallpaper_try_acquire_closed_lifecycle(
        &task, &previous_owner));
    assert(previous_owner == TASK_WALLPAPER_IO_OWNER_IDLE);
    assert(!task_wallpaper_try_acquire_transfer(&task));

    const app_ui_command_t open = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    assert(!task_wallpaper_handle_command(&task, &open, 4U));
    assert(!atomic_load_explicit(
        &task.session_open, memory_order_acquire));

    const app_ui_command_t confirm = wallpaper_delete_command(
        APP_UI_CMD_WALLPAPER_DELETE, item_id);
    assert(!task_wallpaper_handle_command(&task, &confirm, 5U));
    assert(task.pending_delete_item_id == WALLPAPER_NO_ITEM_ID);
    task_wallpaper_worker_command_t worker_command;
    assert(!task_wallpaper_take_worker_command(
        &task, &worker_command));

    /*
     * This is the production release seam used by successful restart.
     * Worker call placement is verified by the architecture gate.
     */
    assert(task_wallpaper_release_lifecycle(&task));
    assert(task_wallpaper_try_acquire_transfer(&task));
    assert(task_wallpaper_release_transfer(&task));
    assert(task_wallpaper_handle_command(&task, &open, 6U));
    assert(atomic_load_explicit(
        &task.session_open, memory_order_acquire));
}

#endif

static void test_wallpaper_task_runtime_direction_reversal_fence(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    app_ui_command_t request = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    request.sequence = 1U;
    assert(task_wallpaper_handle_command(&task, &request, 1U));
    task_wallpaper_worker_command_t worker = {0};
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    app_ui_command_t open = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    open.sequence = 2U;
    assert(task_wallpaper_handle_command(&task, &open, 2U));
    const app_ui_msg_t fixture =
        wallpaper_carousel_message(100U, 0U, 3U);
    const task_wallpaper_worker_result_t catalog =
        normalized_fixture_result(&worker, &fixture);
    assert(task_wallpaper_enqueue_worker_result(&task, &catalog));
    assert(task_wallpaper_tick(&task, 3U));
    app_ui_msg_t state = {0};
    assert(task_wallpaper_take_state(&task, 3U, &state));

    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    const size_t loads_before = s_wallpaper_load_count;
    const size_t releases_before = s_wallpaper_release_count;
    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 188, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    app_ui_command_t next =
        s_command_log[s_command_log_count - 1U];
    assert(next.type == APP_UI_CMD_WALLPAPER_NEXT_PAGE);
    assert(task_wallpaper_handle_command(&task, &next, 4U));
    assert(task_wallpaper_take_state(&task, 4U, &state));
    assert(state.payload.wallpaper.carousel.transition_active == 1U);
    assert(state.payload.wallpaper.carousel.transition_direction == 1);
    wallpaper_controller_state(&state);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    const app_ui_command_t select =
        s_command_log[s_command_log_count - 1U];
    const uint32_t admitted_target =
        state.payload.wallpaper.carousel.transition_target_item_id;
    assert(select.type == APP_UI_CMD_WALLPAPER_SELECT);
    assert(select.payload.wallpaper_select.item_id == admitted_target);

    reset_command_counts();
    wallpaper_move(target, 300, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 0U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 0U);
    assert(wallpaper_runtime_shared()->pending_item_id ==
           admitted_target);
    assert(wallpaper_runtime_shared()->pending_direction == 1);
    assert(task.state.carousel.transition_active);
    assert(task.state.carousel.transition_direction == 1);
    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);

    assert(task_wallpaper_handle_command(&task, &select, 5U));
    assert(task.state.carousel.transition_active);
    task_wallpaper_worker_command_t refresh = {0};
    assert(task_wallpaper_take_worker_command(&task, &refresh));
    assert(refresh.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    app_ui_msg_t settled =
        wallpaper_carousel_message(admitted_target, 1U, 3U);
    settled.payload.wallpaper.carousel.catalog_revision =
        state.payload.wallpaper.carousel.catalog_revision + 1U;
    const task_wallpaper_worker_result_t final_catalog =
        normalized_fixture_result(&refresh, &settled);
    assert(task_wallpaper_enqueue_worker_result(
        &task, &final_catalog));
    assert(task_wallpaper_tick(&task, 6U));
    assert(task_wallpaper_take_state(&task, 6U, &state));
    assert(state.payload.wallpaper.carousel.transition_active == 0U);
    assert(state.payload.wallpaper.carousel.selected_item_id ==
           admitted_target);
    wallpaper_controller_state(&state);
    wallpaper_release(target, 300, 200);
    fake_lvgl_finish_animations();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_SELECT] == 0U);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 300, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 1U);
    wallpaper_controller_destroy();
}

#define TASK4_LEGACY_UNUSED(test) \
    static void test(void) __attribute__((unused))
TASK4_LEGACY_UNUSED(test_rebind_modal_closes_admitted_delete_reveal);
TASK4_LEGACY_UNUSED(test_rebind_modal_closes_authoritatively_open_delete);
TASK4_LEGACY_UNUSED(test_rebind_modal_closes_admitted_reveal_after_reverse_drag);
TASK4_LEGACY_UNUSED(test_rebind_move_cancel_retries_then_waits_for_idle);
TASK4_LEGACY_UNUSED(test_rebind_move_retry_preserves_select_posted);
TASK4_LEGACY_UNUSED(test_rebind_move_retry_accepts_authoritative_idle);
TASK4_LEGACY_UNUSED(test_rebind_delete_close_retries_and_rejects_late_revealed);
TASK4_LEGACY_UNUSED(test_rebind_move_cancel_retry_exhaustion_aborts_request);
TASK4_LEGACY_UNUSED(test_rebind_delete_close_retry_exhaustion_aborts_request);
TASK4_LEGACY_UNUSED(test_rebind_settlement_retry_lifecycle_rejects_late_timer);
TASK4_LEGACY_UNUSED(test_wallpaper_real_horizontal_cached_event_chain);
TASK4_LEGACY_UNUSED(test_wallpaper_cached_drag_has_no_loader_calls);
TASK4_LEGACY_UNUSED(test_wallpaper_real_horizontal_cancel_and_new_gesture);
TASK4_LEGACY_UNUSED(test_wallpaper_real_one_item_and_load_failure_rebound);
TASK4_LEGACY_UNUSED(test_wallpaper_horizontal_requires_ready_admitted_neighbor);
TASK4_LEGACY_UNUSED(test_wallpaper_authoritative_mismatch_rebounds_fail_closed);
TASK4_LEGACY_UNUSED(test_wallpaper_ready_authoritative_mismatch_rebinds_from_cache);
TASK4_LEGACY_UNUSED(test_wallpaper_uncached_authoritative_identity_fails_closed);
TASK4_LEGACY_UNUSED(test_wallpaper_cached_reverse_gesture_has_no_loader_calls);
TASK4_LEGACY_UNUSED(test_wallpaper_commit_keeps_target_visible_until_select_ack);
TASK4_LEGACY_UNUSED(test_wallpaper_interaction_fence_defers_latest_cache_state);
TASK4_LEGACY_UNUSED(test_wallpaper_interaction_fence_preserves_delete_ack);
TASK4_LEGACY_UNUSED(test_wallpaper_delete_pending_waits_for_real_settle);
TASK4_LEGACY_UNUSED(test_new_visit_build_reclaims_swipe);
TASK4_LEGACY_UNUSED(test_wallpaper_cancel_post_failure_retries_before_move_ack);
TASK4_LEGACY_UNUSED(test_wallpaper_cancel_is_queued_before_task_snapshot);
TASK4_LEGACY_UNUSED(test_wallpaper_commit_waits_for_task_snapshot);
TASK4_LEGACY_UNUSED(test_wallpaper_ack_timeout_rebounds_silent_transition);
TASK4_LEGACY_UNUSED(test_wallpaper_ack_timer_lifecycle_is_idempotent);
TASK4_LEGACY_UNUSED(test_wallpaper_real_direction_reversal_rebounds);
TASK4_LEGACY_UNUSED(test_wallpaper_task_runtime_direction_reversal_fence);
TASK4_LEGACY_UNUSED(test_wallpaper_task_runtime_repeated_swipes_reopen);
TASK4_LEGACY_UNUSED(test_wallpaper_task_runtime_press_during_commit_settle_reopens);
TASK4_LEGACY_UNUSED(test_wallpaper_real_vertical_delete_and_pending_precedence);
TASK4_LEGACY_UNUSED(test_wallpaper_drag_trailing_click_preserves_reveal);
TASK4_LEGACY_UNUSED(test_wallpaper_legacy_gesture_cannot_bypass_thresholds);
TASK4_LEGACY_UNUSED(test_wallpaper_carousel_neighbor_complete_and_cancel);
TASK4_LEGACY_UNUSED(test_wallpaper_carousel_repeated_wrap_stays_bounded);
#undef TASK4_LEGACY_UNUSED

typedef enum {
    WALLPAPER_REPEAT_ACK_BEFORE_RELEASE = 0,
    WALLPAPER_REPEAT_RELEASE_BEFORE_ACK,
    WALLPAPER_REPEAT_FINAL_BEFORE_RELEASE,
} wallpaper_repeat_order_t;

static void complete_wallpaper_repeat_transaction(
    task_wallpaper_t *task, lv_obj_t *target, int8_t direction,
    wallpaper_repeat_order_t order, uint64_t *now_ms)
{
    assert(task != NULL);
    assert(target != NULL);
    assert(direction == -1 || direction == 1);
    assert(now_ms != NULL);
    const app_ui_command_type_t move_type = direction > 0
        ? APP_UI_CMD_WALLPAPER_NEXT_PAGE
        : APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE;
    const app_ui_command_type_t opposite_type = direction > 0
        ? APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE
        : APP_UI_CMD_WALLPAPER_NEXT_PAGE;
    const int32_t release_x = direction > 0 ? 80 : 320;

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, release_x, 200);
    assert(s_command_counts[move_type] == 1U);
    assert(s_command_counts[opposite_type] == 0U);
    const app_ui_command_t move =
        s_command_log[s_command_log_count - 1U];
    assert(move.type == move_type);
    if (order == WALLPAPER_REPEAT_RELEASE_BEFORE_ACK) {
        wallpaper_release(target, release_x, 200);
        assert(wallpaper_view_interaction_active());
    }

    assert(task_wallpaper_handle_command(task, &move, ++*now_ms));
    app_ui_msg_t state = {0};
    assert(task_wallpaper_take_state(task, *now_ms, &state));
    assert(state.payload.wallpaper.carousel.transition_active == 1U);
    assert(state.payload.wallpaper.carousel.transition_direction ==
           direction);
    const uint32_t admitted_target =
        state.payload.wallpaper.carousel.transition_target_item_id;
    const uint16_t admitted_index =
        state.payload.wallpaper.carousel.transition_target_visible_index;
    wallpaper_controller_state(&state);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    const app_ui_command_t select =
        s_command_log[s_command_log_count - 1U];
    assert(select.type == APP_UI_CMD_WALLPAPER_SELECT);
    assert(select.payload.wallpaper_select.item_id == admitted_target);

    if (order == WALLPAPER_REPEAT_ACK_BEFORE_RELEASE) {
        wallpaper_release(target, release_x, 200);
    }
    assert(task_wallpaper_handle_command(task, &select, ++*now_ms));
    task_wallpaper_worker_command_t refresh = {0};
    assert(task_wallpaper_take_worker_command(task, &refresh));
    assert(refresh.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    assert(refresh.item_id == admitted_target);
    assert(refresh.selected_visible_index == admitted_index);
    app_ui_msg_t settled = wallpaper_carousel_message(
        admitted_target, admitted_index, 3U);
    settled.payload.wallpaper.carousel.catalog_revision =
        state.payload.wallpaper.carousel.catalog_revision + 1U;
    const task_wallpaper_worker_result_t final_catalog =
        normalized_fixture_result(&refresh, &settled);
    assert(task_wallpaper_enqueue_worker_result(task, &final_catalog));
    assert(task_wallpaper_tick(task, ++*now_ms));
    assert(task_wallpaper_take_state(task, *now_ms, &state));
    assert(state.payload.wallpaper.carousel.transition_active == 0U);
    assert(state.payload.wallpaper.carousel.selected_item_id ==
           admitted_target);
    wallpaper_controller_state(&state);

    if (order == WALLPAPER_REPEAT_FINAL_BEFORE_RELEASE) {
        assert(wallpaper_view_interaction_active());
        assert(wallpaper_runtime_shared()->transaction_phase ==
               WALLPAPER_TRANSACTION_SELECT_POSTED);
        wallpaper_release(target, release_x, 200);
        assert(fake_lvgl_active_animation_count() == 2U);
    }
    fake_lvgl_finish_animations();
    assert(s_command_counts[move_type] == 1U);
    assert(s_command_counts[opposite_type] == 0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    assert(!wallpaper_view_interaction_active());
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
}

static void test_wallpaper_task_runtime_repeated_swipes_reopen(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    app_ui_command_t request = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    request.sequence = 1U;
    assert(task_wallpaper_handle_command(&task, &request, 1U));
    task_wallpaper_worker_command_t worker = {0};
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    app_ui_command_t open = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    open.sequence = 2U;
    assert(task_wallpaper_handle_command(&task, &open, 2U));
    const app_ui_msg_t fixture =
        wallpaper_carousel_message(100U, 0U, 3U);
    const task_wallpaper_worker_result_t catalog =
        normalized_fixture_result(&worker, &fixture);
    assert(task_wallpaper_enqueue_worker_result(&task, &catalog));
    assert(task_wallpaper_tick(&task, 3U));
    app_ui_msg_t state = {0};
    assert(task_wallpaper_take_state(&task, 3U, &state));

    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *const face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *const target = wallpaper_target(face);
    const size_t loads_before = s_wallpaper_load_count;
    const size_t releases_before = s_wallpaper_release_count;
    uint64_t now_ms = 3U;

    complete_wallpaper_repeat_transaction(
        &task, target, 1, WALLPAPER_REPEAT_ACK_BEFORE_RELEASE,
        &now_ms);
    complete_wallpaper_repeat_transaction(
        &task, target, -1, WALLPAPER_REPEAT_RELEASE_BEFORE_ACK,
        &now_ms);
    complete_wallpaper_repeat_transaction(
        &task, target, 1, WALLPAPER_REPEAT_FINAL_BEFORE_RELEASE,
        &now_ms);

    assert(s_wallpaper_load_count == loads_before);
    assert(s_wallpaper_release_count == releases_before);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void run_wallpaper_press_during_commit_settle_order(
    wallpaper_repeat_order_t order, bool replay_states,
    bool fire_timer_before_press)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    app_ui_command_t request = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    request.sequence = 1U;
    assert(task_wallpaper_handle_command(&task, &request, 1U));
    task_wallpaper_worker_command_t worker = {0};
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    app_ui_command_t open = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    open.sequence = 2U;
    assert(task_wallpaper_handle_command(&task, &open, 2U));
    const app_ui_msg_t fixture =
        wallpaper_carousel_message(100U, 0U, 3U);
    const task_wallpaper_worker_result_t catalog =
        normalized_fixture_result(&worker, &fixture);
    assert(task_wallpaper_enqueue_worker_result(&task, &catalog));
    assert(task_wallpaper_tick(&task, 3U));
    app_ui_msg_t state = {0};
    assert(task_wallpaper_take_state(&task, 3U, &state));

    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *const face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *const target = wallpaper_target(face);

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    wallpaper_move(target, 80, 200);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_NEXT_PAGE] == 1U);
    const app_ui_command_t move =
        s_command_log[s_command_log_count - 1U];
    if (order == WALLPAPER_REPEAT_RELEASE_BEFORE_ACK) {
        wallpaper_release(target, 80, 200);
        assert(wallpaper_view_interaction_active());
    }
    assert(task_wallpaper_handle_command(&task, &move, 4U));
    assert(task_wallpaper_take_state(&task, 4U, &state));
    const app_ui_msg_t active = state;
    wallpaper_controller_state(&state);
    if (replay_states) {
        wallpaper_controller_state(&active);
    }
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 1U);
    const app_ui_command_t select =
        s_command_log[s_command_log_count - 1U];
    assert(select.type == APP_UI_CMD_WALLPAPER_SELECT);
    const uint32_t admitted_target =
        select.payload.wallpaper_select.item_id;
    if (order == WALLPAPER_REPEAT_ACK_BEFORE_RELEASE) {
        wallpaper_release(target, 80, 200);
    }

    assert(task_wallpaper_handle_command(&task, &select, 5U));
    task_wallpaper_worker_command_t refresh = {0};
    assert(task_wallpaper_take_worker_command(&task, &refresh));
    app_ui_msg_t settled = wallpaper_carousel_message(
        admitted_target, refresh.selected_visible_index, 3U);
    settled.payload.wallpaper.carousel.catalog_revision =
        state.payload.wallpaper.carousel.catalog_revision + 1U;
    const task_wallpaper_worker_result_t final_catalog =
        normalized_fixture_result(&refresh, &settled);
    assert(task_wallpaper_enqueue_worker_result(&task, &final_catalog));
    assert(task_wallpaper_tick(&task, 6U));
    assert(task_wallpaper_take_state(&task, 6U, &state));
    wallpaper_controller_state(&state);
    if (replay_states) {
        wallpaper_controller_state(&state);
        wallpaper_controller_state(&active);
    }
    if (order == WALLPAPER_REPEAT_FINAL_BEFORE_RELEASE) {
        wallpaper_release(target, 80, 200);
    }
    assert(fake_lvgl_active_animation_count() == 2U);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_SELECT_POSTED);
    assert(fake_lvgl_capture_active_animation_callbacks() == 1U);
    if (fire_timer_before_press) {
        fake_lvgl_fire_timers();
        assert(fake_lvgl_active_animation_count() == 2U);
    }

    reset_command_counts();
    wallpaper_press(target, 200, 200);
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           WALLPAPER_TRANSACTION_IDLE);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_SELECT] == 0U);
    const size_t commands_before_late_callback = s_command_log_count;
    const wallpaper_transaction_phase_t phase_before_late_callback =
        wallpaper_runtime_shared()->transaction_phase;
    const bool interaction_before_late_callback =
        wallpaper_view_interaction_active();
    fake_lvgl_fire_captured_animation_callbacks();
    assert(s_command_log_count == commands_before_late_callback);
    assert(wallpaper_runtime_shared()->transaction_phase ==
           phase_before_late_callback);
    assert(wallpaper_view_interaction_active() ==
           interaction_before_late_callback);
    wallpaper_move(target, 320, 200);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE] == 1U);

    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_wallpaper_task_runtime_press_during_commit_settle_reopens(void)
{
    for (wallpaper_repeat_order_t order =
             WALLPAPER_REPEAT_ACK_BEFORE_RELEASE;
         order <= WALLPAPER_REPEAT_FINAL_BEFORE_RELEASE;
         order = (wallpaper_repeat_order_t)(order + 1)) {
        for (uint8_t replay_states = 0U; replay_states <= 1U;
             ++replay_states) {
            for (uint8_t fire_timer = 0U; fire_timer <= 1U;
                 ++fire_timer) {
                run_wallpaper_press_during_commit_settle_order(
                    order, replay_states != 0U, fire_timer != 0U);
            }
        }
    }
}

static void test_management_destroy_without_build_is_idempotent(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    wallpaper_controller_destroy();
    wallpaper_controller_destroy();
    assert(s_command_log_count == 0U);
    assert(!wallpaper_runtime_shared()->initialized);
}

static void test_wallpaper_visit_is_deferred_and_retries_catalog_three_times(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_catalog_post_failures_remaining = 2U;
    assert(!wallpaper_controller_visit_active());
    app_ui_msg_t inactive = wallpaper_carousel_message(10U, 1U, 3U);
    wallpaper_controller_state(&inactive);
    assert(s_wallpaper_load_count == 0U);
    assert(s_wallpaper_animation_start_count == 0U);
    assert(wallpaper_view_surface() == NULL);

    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 2U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 3U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_wallpaper_catalog_exhaustion_keeps_shell_inert(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_catalog_post_failures_remaining = 3U;
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 3U);
    assert(fake_lvgl_find_descendant_by_text(
               screen, "Catalog unavailable") != NULL);
    assert(s_wallpaper_load_count == 0U);
    assert(s_wallpaper_animation_start_count == 0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_RADIO_START] == 0U);
    assert(s_command_counts[APP_UI_CMD_OPEN_APP] == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_catalog_timer_create_failure_is_terminal_for_visit(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_catalog_post_failures_remaining = 1U;
    fake_lvgl_fail_next_timer_create();
    lv_obj_t *const failed = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(failed);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_find_descendant_by_text(
               failed, "Catalog unavailable") != NULL);
    const uint32_t unavailable_labels =
        fake_lvgl_label_set_text_count();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(s_command_counts[APP_UI_CMD_OPEN_APP] == 0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_RADIO_START] == 0U);

    wallpaper_controller_enter();
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 3U);
    state.sequence = 700U;
    wallpaper_controller_state(&state);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_label_set_text_count() == unavailable_labels);
    assert(s_wallpaper_load_count == 0U);
    assert(s_wallpaper_animation_start_count == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(s_command_counts[APP_UI_CMD_OPEN_APP] == 0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_RADIO_START] == 0U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(failed);

    reset_command_counts();
    lv_obj_t *const fresh = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(fresh);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(s_command_counts[APP_UI_CMD_OPEN_APP] == 1U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_RADIO_START] == 1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(fresh);
}

static void test_wallpaper_old_catalog_callback_cannot_mutate_new_visit(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_catalog_post_failures_remaining = 1U;
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_capture_next_deleted_timer();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(first);

    reset_command_counts();
    s_catalog_post_failures_remaining = 1U;
    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 2U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(second);
}

static void test_catalog_retry_identity_is_not_reused_by_third_visit(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_catalog_post_failures_remaining = 1U;
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_capture_next_deleted_timer();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(first);

    reset_command_counts();
    s_catalog_post_failures_remaining = 1U;
    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    assert(fake_lvgl_live_timer_count() == 1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(second);

    reset_command_counts();
    s_catalog_post_failures_remaining = 1U;
    lv_obj_t *const third = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(third);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 2U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(third);
}

static void test_catalog_visit_token_wrap_rejects_old_callback(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    wallpaper_controller_test_seed_visit_token(6U);
    s_catalog_post_failures_remaining = 1U;
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_capture_next_deleted_timer();
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(first);

    reset_command_counts();
    wallpaper_controller_test_seed_visit_token(
        (uint64_t)UINT32_MAX + 7U);
    s_catalog_post_failures_remaining = 1U;
    lv_obj_t *const wrapped = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(wrapped);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 2U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(wrapped);
}

static void test_catalog_first_success_has_no_duplicate_after_back(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_leave();
    fake_lvgl_fire_timers();
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
}

static void test_failed_build_posts_nothing_and_reentry_is_fresh(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    fake_lvgl_fail_create_after(1U);
    lv_obj_t *const failed = lv_obj_create(NULL);
    wallpaper_controller_build(failed);
    assert(!wallpaper_controller_visit_active());
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_destroy();

    lv_obj_t *const fresh = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(fresh);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_CATALOG_REQUEST] == 1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(s_wallpaper_release_count == s_wallpaper_load_count);
    lv_obj_delete(fresh);
    lv_obj_delete(failed);
}

static void test_old_destroy_cannot_release_successor_visit(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const first = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(first);
    wallpaper_controller_leave();

    lv_obj_t *const second = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(second);
    wallpaper_surface_t *const successor = wallpaper_view_surface();
    assert(successor != NULL);
    assert(wallpaper_controller_visit_active());
    wallpaper_controller_destroy();
    assert(wallpaper_controller_visit_active());
    assert(wallpaper_view_surface() == successor);

    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    wallpaper_controller_destroy();
    assert(!wallpaper_controller_visit_active());
    assert(wallpaper_view_surface() == NULL);
    assert(fake_lvgl_live_timer_count() == 0U);
    lv_obj_delete(second);
    lv_obj_delete(first);
}

static void test_failed_build_allows_fresh_visit_only(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    lv_obj_t *const failed = lv_obj_create(NULL);
    fake_lvgl_fail_create_after(0U);
    wallpaper_controller_build(failed);
    assert(!wallpaper_controller_visit_active());
    assert(s_command_log_count == 0U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_controller_destroy();
    lv_obj_delete(failed);

    lv_obj_t *const fresh = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(fresh);
    app_ui_msg_t state = wallpaper_carousel_message(300U, 0U, 3U);
    state.sequence = 530U;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &snapshot));
    assert(snapshot.state_sequence == 530U);
    assert(snapshot.selected_item_id == 300U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(s_wallpaper_load_count == s_wallpaper_release_count);
    lv_obj_delete(fresh);
}

typedef struct {
    uint64_t session_epoch;
    uint64_t internal_token;
    uint32_t gesture_id;
    uint32_t presentation_generation;
} view_navigation_animation_capture_t;

typedef struct {
    int16_t drag_x;
    wallpaper_navigation_preview_result_t preview;
    bool fail_animation_start;
    bool second_press;
    bool cancel;
    uint32_t release_calls;
    uint32_t queued_calls;
    uint32_t terminal_calls;
    wallpaper_navigation_presentation_result_t terminal;
    wallpaper_navigation_preempt_reason_t preempt_reason;
} view_navigation_case_t;

static const view_navigation_case_t k_view_cases[] = {
    {79, WALLPAPER_NAV_PREVIEW_READY, false, false, false, 0, 0, 0, 0,
     WALLPAPER_NAV_PREEMPT_SETTINGS},
    {80, WALLPAPER_NAV_PREVIEW_READY, false, false, false, 1, 0, 1,
     WALLPAPER_NAV_PRESENTATION_COMPLETED,WALLPAPER_NAV_PREEMPT_SETTINGS},
    {80, WALLPAPER_NAV_PREVIEW_DEFERRED, false, false, false, 1, 1, 1,
     WALLPAPER_NAV_PRESENTATION_COMPLETED,WALLPAPER_NAV_PREEMPT_SETTINGS},
    {80, WALLPAPER_NAV_PREVIEW_DEFERRED, true, false, false, 1, 1, 0, 0,
     WALLPAPER_NAV_PREEMPT_SETTINGS},
    {80, WALLPAPER_NAV_PREVIEW_READY, false, true, false, 1, 0, 1,
     WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED,
     WALLPAPER_NAV_PREEMPT_SETTINGS},
    {80, WALLPAPER_NAV_PREVIEW_READY, false, false, true, 1, 0, 1,
     WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED,
     WALLPAPER_NAV_PREEMPT_SETTINGS},
    {80, WALLPAPER_NAV_PREVIEW_READY, false, false, true, 1, 0, 1,
     WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED,
     WALLPAPER_NAV_PREEMPT_REBIND_MODAL},
    {80, WALLPAPER_NAV_PREVIEW_READY, false, false, true, 1, 0, 1,
     WALLPAPER_NAV_PRESENTATION_PREEMPTED,
     WALLPAPER_NAV_PREEMPT_DELETE},
    {80, WALLPAPER_NAV_PREVIEW_READY, false, false, true, 1, 0, 1,
     WALLPAPER_NAV_PRESENTATION_PREEMPTED,
     WALLPAPER_NAV_PREEMPT_LEAVE},
};

typedef struct {
    const view_navigation_case_t *test;
    lv_image_dsc_t current_descriptor;
    lv_image_dsc_t target_descriptor;
    uint64_t session;
    uint32_t gesture;
    uint32_t presentation;
    uint32_t release_calls;
    uint32_t queued_calls;
    uint32_t terminal_calls;
    wallpaper_navigation_presentation_result_t terminal;
} view_navigation_log_t;

static wallpaper_navigation_preview_result_t view_case_preview(
    uint32_t gesture, int8_t direction,
    wallpaper_navigation_preview_t *preview, void *context)
{
    view_navigation_log_t *log = context;
    log->gesture = gesture;
    memset(preview, 0, sizeof(*preview));
    preview->result = log->test->preview;
    preview->session_epoch = 7U;
    preview->selection_generation = 9U;
    preview->neighbor.descriptor =
        log->test->preview == WALLPAPER_NAV_PREVIEW_READY
            ? &log->target_descriptor : NULL;
    preview->neighbor.item_id = 20U;
    preview->neighbor.visible_index = 1U;
    preview->neighbor.catalog_revision = 3U;
    preview->neighbor.direction = direction;
    return preview->result;
}

static wallpaper_navigation_release_result_t view_case_release(
    uint32_t gesture, int8_t direction,
    const wallpaper_navigation_preview_t *preview,
    uint32_t presentation, uint64_t release_ms, void *context)
{
    view_navigation_log_t *log = context;
    (void)direction;
    assert(release_ms == 1234U);
    assert(gesture == log->gesture && gesture != 0U && presentation != 0U);
    assert(preview->session_epoch == 7U);
    ++log->release_calls;
    log->session = preview->session_epoch;
    log->presentation = presentation;
    return preview->result == WALLPAPER_NAV_PREVIEW_DEFERRED
        ? WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED
        : WALLPAPER_NAV_RELEASE_SUBMITTED_READY;
}

static void view_case_terminal(
    uint64_t session, uint32_t gesture,
    uint32_t presentation,
    wallpaper_navigation_presentation_result_t result,
    void *context)
{
    view_navigation_log_t *log = context;
    assert(session == log->session && gesture == log->gesture &&
           presentation == log->presentation);
    ++log->terminal_calls;
    log->terminal = result;
}

static void no_op_animation(void *variable, int32_t value)
{
    (void)variable;
    (void)value;
}

static void occupy_all_fake_animation_slots(void)
{
    static int variables[64];
    for (size_t index = 0U; index < 64U; ++index) {
        lv_anim_t animation;
        lv_anim_init(&animation);
        lv_anim_set_var(&animation, &variables[index]);
        lv_anim_set_exec_cb(&animation, no_op_animation);
        lv_anim_set_values(&animation, 0, 1);
        lv_anim_set_duration(&animation, 1000U);
        if (lv_anim_start(&animation) == NULL) {
            break;
        }
    }
}

static void run_view_navigation_case(
    const view_navigation_case_t *test,
    int lock_px, int elastic_px, int commit_px, int settle_ms)
{
    fake_lvgl_reset();
    view_navigation_log_t log = {.test = test};
    fake_lvgl_set_tick(1234U);
    lv_obj_t *screen = lv_obj_create(NULL);
    wallpaper_view_callbacks_t callbacks = {
        .navigation_preview = view_case_preview,
        .navigation_release = view_case_release,
        .navigation_presentation_terminal = view_case_terminal,
        .context = &log,
    };
    wallpaper_view_render_data_t data = {
        .current_image = &log.current_descriptor,
        .current_item_id = 10U,
        .focused_index = 0U,
        .total_count = 3U,
        .input_enabled = true,
    };
    assert(wallpaper_view_render_carousel(screen, &data, &callbacks));
    lv_obj_t *root = wallpaper_view_surface()->root;
    wallpaper_press(root, 200, 200);
    wallpaper_move(root, 200 - lock_px, 200);
    wallpaper_move(root, 200 - test->drag_x, 200);
    if (test->preview == WALLPAPER_NAV_PREVIEW_DEFERRED) {
        assert(abs((int)lv_obj_get_x(wallpaper_current_visual(root))) <=
               elastic_px);
        assert(lv_obj_get_x(wallpaper_current_visual(root)) != 0);
    }
    wallpaper_release(root, 200 - test->drag_x, 200);
    assert(log.release_calls == test->release_calls);
    if (test->preview == WALLPAPER_NAV_PREVIEW_DEFERRED &&
        test->drag_x >= commit_px) {
        wallpaper_view_navigation_presentation_t presentation = {
            .session_epoch = 7U,
            .gesture_id = log.gesture,
            .presentation_generation = log.presentation,
            .target = {
                .descriptor = &log.target_descriptor,
                .item_id = 20U,
                .catalog_revision = 3U,
                .cache_generation = 4U,
                .visible_index = 1U,
                .direction = 1,
            },
        };
        if (test->fail_animation_start) {
            occupy_all_fake_animation_slots();
        }
        ++log.queued_calls;
        const bool queued = wallpaper_view_present_queued(&presentation);
        assert(queued != test->fail_animation_start);
    }
    if (!test->fail_animation_start &&
        (test->second_press || test->cancel)) {
        assert(fake_lvgl_capture_active_animation_callbacks_with_user_data(
                   sizeof(view_navigation_animation_capture_t)) >= 1U);
    }
    if (test->second_press) {
        wallpaper_press(root, 200, 200);
    }
    if (test->cancel) {
        assert(wallpaper_view_cancel_navigation_presentation(
                   test->preempt_reason) == test->terminal);
    }
    if (!test->fail_animation_start && !test->second_press && !test->cancel &&
        test->drag_x >= commit_px) {
        assert(fake_lvgl_all_animations_have_duration((uint32_t)settle_ms));
        assert(fake_lvgl_capture_active_animation_callbacks_with_user_data(
                   sizeof(view_navigation_animation_capture_t)) >= 1U);
        fake_lvgl_finish_animations();
    }
    assert(log.terminal_calls == test->terminal_calls);
    assert(log.queued_calls == test->queued_calls);
    if (test->terminal_calls != 0U) {
        assert(log.terminal == test->terminal);
    }
    assert(lv_obj_get_x(wallpaper_current_visual(root)) == 0);
    const bool promoted =
        test->terminal_calls != 0U &&
        (test->terminal == WALLPAPER_NAV_PRESENTATION_COMPLETED ||
         test->terminal ==
             WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED);
    assert(fake_lvgl_image_source(wallpaper_current_visual(root)) ==
           (promoted ? (const void *)&log.target_descriptor
                     : (const void *)&log.current_descriptor));
    fake_lvgl_fire_captured_animation_callbacks();
    assert(log.terminal_calls == test->terminal_calls);
    assert(fake_lvgl_image_source(wallpaper_current_visual(root)) ==
           (promoted ? (const void *)&log.target_descriptor
                     : (const void *)&log.current_descriptor));
    wallpaper_view_stop();
    lv_obj_delete(screen);
}

static void test_wallpaper_view_navigation_matrix(void)
{
    for (size_t index = 0U;
         index < sizeof(k_view_cases) / sizeof(k_view_cases[0]); ++index) {
        run_view_navigation_case(
            &k_view_cases[index], 12, 40, 80, 220);
    }
}

typedef struct {
    lv_obj_t *root;
    lv_image_dsc_t current_descriptor;
    lv_image_dsc_t first_target_descriptor;
    lv_image_dsc_t second_target_descriptor;
    wallpaper_view_navigation_presentation_t reentrant_presentation;
    uint64_t sessions[4];
    uint32_t gestures[4];
    uint32_t presentations[4];
    wallpaper_navigation_presentation_result_t terminals[4];
    const void *interaction_sources[4];
    uint32_t terminal_calls;
    uint32_t interaction_calls;
    bool reenter_on_first_terminal;
    bool reentrant_result;
} view_navigation_lifecycle_log_t;

static wallpaper_view_navigation_presentation_t view_direct_presentation(
    uint64_t session_epoch, uint32_t gesture_id,
    uint32_t presentation_generation,
    const lv_image_dsc_t *descriptor, uint32_t item_id)
{
    return (wallpaper_view_navigation_presentation_t){
        .session_epoch = session_epoch,
        .gesture_id = gesture_id,
        .presentation_generation = presentation_generation,
        .target = {
            .descriptor = descriptor,
            .item_id = item_id,
            .catalog_revision = 31U,
            .cache_generation = 41U,
            .visible_index = (uint16_t)(item_id - 20U),
            .direction = 1,
        },
    };
}

static void view_lifecycle_interaction_complete(void *context)
{
    view_navigation_lifecycle_log_t *log = context;
    assert(log->interaction_calls < 4U);
    log->interaction_sources[log->interaction_calls++] =
        fake_lvgl_image_source(wallpaper_current_visual(log->root));
}

static void view_lifecycle_terminal(
    uint64_t session_epoch, uint32_t gesture_id,
    uint32_t presentation_generation,
    wallpaper_navigation_presentation_result_t result,
    void *context)
{
    view_navigation_lifecycle_log_t *log = context;
    const uint32_t index = log->terminal_calls++;
    assert(index < 4U);
    log->sessions[index] = session_epoch;
    log->gestures[index] = gesture_id;
    log->presentations[index] = presentation_generation;
    log->terminals[index] = result;
    if (log->reenter_on_first_terminal && index == 0U) {
        log->reentrant_result = wallpaper_view_present_queued(
            &log->reentrant_presentation);
    }
}

static void render_direct_navigation_view(
    lv_obj_t *screen, view_navigation_lifecycle_log_t *log,
    wallpaper_view_callbacks_t *callbacks)
{
    *callbacks = (wallpaper_view_callbacks_t){
        .navigation_presentation_terminal = view_lifecycle_terminal,
        .interaction_complete = view_lifecycle_interaction_complete,
        .context = log,
    };
    const wallpaper_view_render_data_t data = {
        .current_image = &log->current_descriptor,
        .current_item_id = 10U,
        .focused_index = 0U,
        .total_count = 3U,
        .input_enabled = true,
    };
    assert(wallpaper_view_render_carousel(screen, &data, callbacks));
    log->root = wallpaper_view_surface()->root;
}

static void test_failed_queued_presentation_retires_identity(void)
{
    fake_lvgl_reset();
    lv_obj_t *screen = lv_obj_create(NULL);
    view_navigation_lifecycle_log_t log = {0};
    wallpaper_view_callbacks_t callbacks;
    render_direct_navigation_view(screen, &log, &callbacks);
    const wallpaper_view_navigation_presentation_t failed =
        view_direct_presentation(
            101U, 201U, 301U, &log.first_target_descriptor, 20U);
    fake_lvgl_capture_deleted_animation_callbacks_with_user_data(
        sizeof(view_navigation_animation_capture_t));
    fake_lvgl_fail_animation_start_after(1U);
    assert(!wallpaper_view_present_queued(&failed));
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(!wallpaper_view_interaction_active());
    assert(log.interaction_calls == 1U);
    assert(log.interaction_sources[0] == &log.current_descriptor);
    assert(log.terminal_calls == 0U);
    assert(fake_lvgl_image_source(wallpaper_current_visual(log.root)) ==
           &log.current_descriptor);
    assert(wallpaper_view_cancel_navigation_presentation(
               WALLPAPER_NAV_PREEMPT_SETTINGS) ==
           WALLPAPER_NAV_PRESENTATION_PREEMPTED);
    assert(log.interaction_calls == 1U);
    assert(log.terminal_calls == 0U);
    assert(!wallpaper_view_present_queued(&failed));
    assert(fake_lvgl_captured_animation_callback_count() == 1U);
    fake_lvgl_fire_captured_animation_callbacks();
    assert(log.interaction_calls == 1U);
    assert(log.terminal_calls == 0U);
    assert(!wallpaper_view_interaction_active());
    assert(fake_lvgl_image_source(wallpaper_current_visual(log.root)) ==
           &log.current_descriptor);
    wallpaper_view_stop();
    lv_obj_delete(screen);
}

static void test_navigation_tuple_replay_and_uint32_wrap_are_fenced(void)
{
    fake_lvgl_reset();
    lv_obj_t *screen = lv_obj_create(NULL);
    view_navigation_lifecycle_log_t log = {0};
    wallpaper_view_callbacks_t callbacks;
    render_direct_navigation_view(screen, &log, &callbacks);
    const wallpaper_view_navigation_presentation_t before_wrap =
        view_direct_presentation(
            UINT64_MAX, UINT32_MAX, UINT32_MAX,
            &log.first_target_descriptor, 20U);
    assert(wallpaper_view_present_queued(&before_wrap));
    assert(fake_lvgl_capture_active_animation_callbacks_with_user_data(
               sizeof(view_navigation_animation_capture_t)) == 1U);
    fake_lvgl_finish_animations();
    assert(log.terminal_calls == 1U);
    assert(log.sessions[0] == UINT64_MAX);
    assert(log.gestures[0] == UINT32_MAX);
    assert(log.presentations[0] == UINT32_MAX);
    assert(log.terminals[0] == WALLPAPER_NAV_PRESENTATION_COMPLETED);
    assert(fake_lvgl_image_source(wallpaper_current_visual(log.root)) ==
           &log.first_target_descriptor);
    assert(!wallpaper_view_present_queued(&before_wrap));

    const wallpaper_view_navigation_presentation_t after_wrap =
        view_direct_presentation(
            UINT64_MAX, 1U, 1U,
            &log.second_target_descriptor, 21U);
    assert(wallpaper_view_present_queued(&after_wrap));
    fake_lvgl_finish_animations();
    assert(log.terminal_calls == 2U);
    assert(log.sessions[1] == UINT64_MAX);
    assert(log.gestures[1] == 1U);
    assert(log.presentations[1] == 1U);
    assert(log.terminals[1] == WALLPAPER_NAV_PRESENTATION_COMPLETED);
    assert(fake_lvgl_image_source(wallpaper_current_visual(log.root)) ==
           &log.second_target_descriptor);
    assert(!wallpaper_view_present_queued(&after_wrap));

    assert(wallpaper_view_present_queued(&before_wrap));
    fake_lvgl_fire_captured_animation_callbacks();
    assert(log.terminal_calls == 2U);
    assert(wallpaper_view_interaction_active());
    assert(fake_lvgl_image_source(wallpaper_current_visual(log.root)) ==
           &log.second_target_descriptor);
    assert(fake_lvgl_image_source(wallpaper_neighbor_visual(log.root)) ==
           &log.first_target_descriptor);
    fake_lvgl_finish_animations();
    assert(log.terminal_calls == 3U);
    assert(log.sessions[2] == UINT64_MAX);
    assert(log.gestures[2] == UINT32_MAX);
    assert(log.presentations[2] == UINT32_MAX);
    assert(log.terminals[2] == WALLPAPER_NAV_PRESENTATION_COMPLETED);
    assert(fake_lvgl_image_source(wallpaper_current_visual(log.root)) ==
           &log.first_target_descriptor);
    wallpaper_view_stop();
    lv_obj_delete(screen);
}

typedef struct {
    uint64_t first_session;
    uint32_t first_gesture;
    uint32_t first_presentation;
    uint64_t second_session;
    uint32_t second_gesture;
    uint32_t second_presentation;
} view_navigation_tuple_fence_case_t;

static const view_navigation_tuple_fence_case_t
    k_view_navigation_tuple_fence_cases[] = {
        {801U, 901U, 1001U, 802U, 901U, 1001U},
        {811U, 911U, 1011U, 811U, 912U, 1011U},
        {821U, 921U, 1021U, 821U, 921U, 1022U},
    };

static void test_navigation_callback_compares_each_tuple_field(void)
{
    for (size_t index = 0U;
         index < sizeof(k_view_navigation_tuple_fence_cases) /
                     sizeof(k_view_navigation_tuple_fence_cases[0]);
         ++index) {
        fake_lvgl_reset();
        lv_obj_t *screen = lv_obj_create(NULL);
        view_navigation_lifecycle_log_t log = {0};
        wallpaper_view_callbacks_t callbacks;
        render_direct_navigation_view(screen, &log, &callbacks);
        const view_navigation_tuple_fence_case_t *test =
            &k_view_navigation_tuple_fence_cases[index];
        const wallpaper_view_navigation_presentation_t first =
            view_direct_presentation(
                test->first_session, test->first_gesture,
                test->first_presentation,
                &log.first_target_descriptor, 20U);
        const wallpaper_view_navigation_presentation_t second =
            view_direct_presentation(
                test->second_session, test->second_gesture,
                test->second_presentation,
                &log.second_target_descriptor, 21U);
        assert(wallpaper_view_present_queued(&first));
        assert(fake_lvgl_capture_active_animation_callbacks_with_user_data(
                   sizeof(view_navigation_animation_capture_t)) == 1U);
        fake_lvgl_finish_animations();
        assert(log.terminal_calls == 1U);
        assert(wallpaper_view_present_queued(&second));
        fake_lvgl_fire_captured_animation_callbacks();
        assert(log.terminal_calls == 1U);
        assert(wallpaper_view_interaction_active());
        assert(fake_lvgl_image_source(
                   wallpaper_current_visual(log.root)) ==
               &log.first_target_descriptor);
        fake_lvgl_finish_animations();
        assert(log.terminal_calls == 2U);
        assert(fake_lvgl_image_source(
                   wallpaper_current_visual(log.root)) ==
               &log.second_target_descriptor);
        wallpaper_view_stop();
        lv_obj_delete(screen);
    }
}

static void test_terminal_callback_reentry_preserves_new_presentation(void)
{
    fake_lvgl_reset();
    lv_obj_t *screen = lv_obj_create(NULL);
    view_navigation_lifecycle_log_t log = {
        .reenter_on_first_terminal = true,
    };
    wallpaper_view_callbacks_t callbacks;
    render_direct_navigation_view(screen, &log, &callbacks);
    const wallpaper_view_navigation_presentation_t first =
        view_direct_presentation(
            501U, 601U, 701U,
            &log.first_target_descriptor, 20U);
    log.reentrant_presentation = view_direct_presentation(
        502U, 602U, 702U,
        &log.second_target_descriptor, 21U);
    assert(wallpaper_view_present_queued(&first));
    assert(fake_lvgl_capture_active_animation_callbacks_with_user_data(
               sizeof(view_navigation_animation_capture_t)) == 1U);
    fake_lvgl_fire_captured_animation_callbacks();
    assert(log.terminal_calls == 1U);
    assert(log.interaction_calls == 1U);
    assert(log.interaction_sources[0] == &log.first_target_descriptor);
    assert(log.reentrant_result);
    assert(wallpaper_view_interaction_active());
    assert(fake_lvgl_active_animation_count() == 2U);
    assert(fake_lvgl_image_source(wallpaper_current_visual(log.root)) ==
           &log.first_target_descriptor);
    assert(fake_lvgl_image_source(wallpaper_neighbor_visual(log.root)) ==
           &log.second_target_descriptor);
    fake_lvgl_finish_animations();
    assert(log.terminal_calls == 2U);
    assert(log.interaction_calls == 2U);
    assert(log.interaction_sources[1] == &log.second_target_descriptor);
    assert(!wallpaper_view_interaction_active());
    assert(fake_lvgl_image_source(wallpaper_current_visual(log.root)) ==
           &log.second_target_descriptor);
    wallpaper_view_stop();
    lv_obj_delete(screen);
}

typedef struct {
    lv_obj_t *root;
    lv_image_dsc_t current_descriptor;
    lv_image_dsc_t first_target_descriptor;
    lv_image_dsc_t second_target_descriptor;
    uint64_t session_epoch;
    uint32_t gestures[2];
    uint32_t presentations[2];
    uint64_t terminal_sessions[2];
    uint32_t terminal_gestures[2];
    uint32_t terminal_presentations[2];
    wallpaper_navigation_presentation_result_t terminals[2];
    uint32_t release_calls;
    uint32_t terminal_calls;
} view_deferred_fifo_log_t;

static wallpaper_navigation_preview_result_t view_deferred_fifo_preview(
    uint32_t gesture_id, int8_t direction,
    wallpaper_navigation_preview_t *preview, void *context)
{
    view_deferred_fifo_log_t *log = context;
    assert(log->release_calls < 2U);
    assert(direction == 1);
    *preview = (wallpaper_navigation_preview_t){
        .result = WALLPAPER_NAV_PREVIEW_DEFERRED,
        .neighbor = {
            .item_id = 20U + log->release_calls,
            .catalog_revision = 31U,
            .cache_generation = 41U,
            .visible_index = (uint16_t)(1U + log->release_calls),
            .direction = direction,
        },
        .session_epoch = log->session_epoch,
        .selection_generation = 51U,
    };
    (void)gesture_id;
    return WALLPAPER_NAV_PREVIEW_DEFERRED;
}

static wallpaper_navigation_release_result_t view_deferred_fifo_release(
    uint32_t gesture_id, int8_t direction,
    const wallpaper_navigation_preview_t *preview,
    uint32_t presentation_generation, uint64_t release_ms,
    void *context)
{
    view_deferred_fifo_log_t *log = context;
    assert(log->release_calls < 2U);
    assert(direction == 1);
    assert(preview != NULL);
    assert(preview->result == WALLPAPER_NAV_PREVIEW_DEFERRED);
    assert(preview->session_epoch == log->session_epoch);
    assert(gesture_id != 0U);
    assert(presentation_generation != 0U);
    assert(release_ms == 1234U);
    const uint32_t index = log->release_calls++;
    log->gestures[index] = gesture_id;
    log->presentations[index] = presentation_generation;
    return WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED;
}

static void view_deferred_fifo_terminal(
    uint64_t session_epoch, uint32_t gesture_id,
    uint32_t presentation_generation,
    wallpaper_navigation_presentation_result_t result,
    void *context)
{
    view_deferred_fifo_log_t *log = context;
    assert(log->terminal_calls < 2U);
    const uint32_t index = log->terminal_calls++;
    log->terminal_sessions[index] = session_epoch;
    log->terminal_gestures[index] = gesture_id;
    log->terminal_presentations[index] = presentation_generation;
    log->terminals[index] = result;
}

static void render_deferred_fifo_view(
    lv_obj_t *screen, view_deferred_fifo_log_t *log,
    wallpaper_view_callbacks_t *callbacks)
{
    *callbacks = (wallpaper_view_callbacks_t){
        .navigation_preview = view_deferred_fifo_preview,
        .navigation_release = view_deferred_fifo_release,
        .navigation_presentation_terminal = view_deferred_fifo_terminal,
        .context = log,
    };
    const wallpaper_view_render_data_t data = {
        .current_image = &log->current_descriptor,
        .current_item_id = 10U,
        .focused_index = 0U,
        .total_count = 3U,
        .input_enabled = true,
    };
    assert(wallpaper_view_render_carousel(screen, &data, callbacks));
    log->root = wallpaper_view_surface()->root;
}

static void release_deferred_gesture(
    view_deferred_fifo_log_t *log, bool press_first)
{
    if (press_first) {
        wallpaper_press(log->root, 200, 200);
    }
    wallpaper_move(log->root, 188, 200);
    wallpaper_move(log->root, 120, 200);
    wallpaper_release(log->root, 120, 200);
}

static void run_deferred_fifo_order_case(bool interrupt_first_recenter)
{
    fake_lvgl_reset();
    fake_lvgl_set_tick(1234U);
    lv_obj_t *screen = lv_obj_create(NULL);
    view_deferred_fifo_log_t log = {
        .session_epoch = interrupt_first_recenter ? 9102U : 9101U,
    };
    wallpaper_view_callbacks_t callbacks;
    render_deferred_fifo_view(screen, &log, &callbacks);

    release_deferred_gesture(&log, true);
    assert(log.release_calls == 1U);
    assert(log.terminal_calls == 0U);
    if (interrupt_first_recenter) {
        assert(fake_lvgl_capture_active_animation_callbacks() == 1U);
        wallpaper_press(log.root, 200, 200);
        release_deferred_gesture(&log, false);
    } else {
        fake_lvgl_finish_animations();
        assert(lv_obj_get_x(wallpaper_current_visual(log.root)) == 0);
        release_deferred_gesture(&log, true);
    }
    assert(log.release_calls == 2U);
    fake_lvgl_finish_animations();
    assert(log.terminal_calls == 0U);
    assert(lv_obj_get_x(wallpaper_current_visual(log.root)) == 0);

    const wallpaper_view_navigation_presentation_t first =
        view_direct_presentation(
            log.session_epoch, log.gestures[0], log.presentations[0],
            &log.first_target_descriptor, 20U);
    const wallpaper_view_navigation_presentation_t second =
        view_direct_presentation(
            log.session_epoch, log.gestures[1], log.presentations[1],
            &log.second_target_descriptor, 21U);

    assert(wallpaper_view_present_queued(&first));
    if (interrupt_first_recenter) {
        fake_lvgl_fire_captured_animation_callbacks();
        assert(log.terminal_calls == 0U);
        assert(wallpaper_view_interaction_active());
        assert(fake_lvgl_image_source(
                   wallpaper_current_visual(log.root)) ==
               &log.current_descriptor);
        assert(fake_lvgl_image_source(
                   wallpaper_neighbor_visual(log.root)) ==
               &log.first_target_descriptor);
    }
    fake_lvgl_finish_animations();
    assert(log.terminal_calls == 1U);
    assert(log.terminal_sessions[0] == log.session_epoch);
    assert(log.terminal_gestures[0] == log.gestures[0]);
    assert(log.terminal_presentations[0] == log.presentations[0]);
    assert(log.terminals[0] == WALLPAPER_NAV_PRESENTATION_COMPLETED);
    assert(fake_lvgl_image_source(wallpaper_current_visual(log.root)) ==
           &log.first_target_descriptor);

    assert(wallpaper_view_present_queued(&second));
    fake_lvgl_finish_animations();
    assert(log.terminal_calls == 2U);
    assert(log.terminal_sessions[1] == log.session_epoch);
    assert(log.terminal_gestures[1] == log.gestures[1]);
    assert(log.terminal_presentations[1] == log.presentations[1]);
    assert(log.terminals[1] == WALLPAPER_NAV_PRESENTATION_COMPLETED);
    assert(fake_lvgl_image_source(wallpaper_current_visual(log.root)) ==
           &log.second_target_descriptor);
    wallpaper_view_stop();
    lv_obj_delete(screen);
}

static void test_deferred_fifo_order_after_recenter_completion(void)
{
    run_deferred_fifo_order_case(false);
}

static void test_deferred_fifo_order_after_recenter_interruption(void)
{
    run_deferred_fifo_order_case(true);
}

static task_wallpaper_t s_wallpaper_task;
static uint64_t s_navigation_now_ms;
static uint8_t s_enqueue_failures_remaining;
static esp_err_t s_enqueue_failure = ESP_ERR_NO_MEM;
static app_ui_msg_t s_navigation_last_message;
static uint16_t s_fixture_total;
static bool s_fixture_holds_finals;
static bool s_fixture_delays_cache_warm;
static bool s_held_worker_valid;
static task_wallpaper_worker_command_t s_held_worker;
static lv_obj_t *s_fixture_screen;

int64_t esp_timer_get_time(void)
{
    return (int64_t)(s_navigation_now_ms * 1000U);
}

static void navigation_fixture_reset(bool reset_lvgl) {
    if(reset_lvgl) fake_lvgl_reset();
    reset_command_counts(); reset_wallpaper_image_fake();
    memset(&s_wallpaper_task,0,sizeof(s_wallpaper_task));
    memset(s_navigation_lane,0,sizeof(s_navigation_lane));
    memset(s_navigation_commit_log,0,sizeof(s_navigation_commit_log));
    memset(&s_navigation_last_message,0,sizeof(s_navigation_last_message));
    memset(&s_held_worker,0,sizeof(s_held_worker));
    s_navigation_head=0U; s_navigation_count=0U; s_navigation_now_ms=0U;
    s_navigation_commit_log_count=0U;
    s_enqueue_failures_remaining=0U; s_enqueue_failure=ESP_ERR_NO_MEM;
    s_fixture_total=0U; s_fixture_holds_finals=false;
    s_fixture_delays_cache_warm=false;
    s_held_worker_valid=false; s_fixture_screen=NULL;
}
static void navigation_fill_slot(app_ui_wallpaper_slot_t *slot,
    uint32_t item_id,uint16_t visible_index) {
    memset(slot,0,sizeof(*slot)); slot->valid=1U;
    slot->visible_index=visible_index; slot->item.item_id=item_id;
    slot->item.kind=APP_UI_WALLPAPER_ITEM_CUSTOM;
    slot->item.media_kind=APP_UI_WALLPAPER_MEDIA_STATIC;
    slot->item.available=1U; slot->item.frame_count=1U;
    slot->item.byte_length=BSP_WALLPAPER_RGB565_BYTES;
    (void)snprintf(slot->item.blob_key,sizeof(slot->item.blob_key),
        "wp_%08u.bin",(unsigned)item_id);
}
esp_err_t app_wallpaper_navigation_enqueue(const app_ui_command_t *command) {
    if (command == NULL) return ESP_ERR_INVALID_ARG;
    assert(command->type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN ||
           command->type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END ||
           command->type == APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT ||
           command->type == APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS);
    if (s_enqueue_failures_remaining != 0U) {
        --s_enqueue_failures_remaining; return s_enqueue_failure;
    }
    if (s_navigation_count == 8U) return ESP_ERR_NO_MEM;
    if(command->type==APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT) {
        assert(s_navigation_commit_log_count<
               sizeof(s_navigation_commit_log)/sizeof(s_navigation_commit_log[0]));
        s_navigation_commit_log[s_navigation_commit_log_count++]=
            command->payload.wallpaper_navigation;
    }
    s_navigation_lane[(s_navigation_head + s_navigation_count) % 8U] = *command;
    ++s_navigation_count;
    return ESP_OK;
}
static void navigation_pump_lane_to_task(uint64_t now_ms) {
    s_navigation_now_ms = now_ms;
    while (s_navigation_count != 0U) {
        const app_ui_command_t command = s_navigation_lane[s_navigation_head];
        s_navigation_head = (uint8_t)((s_navigation_head + 1U) % 8U);
        --s_navigation_count;
        assert(task_wallpaper_handle_command(&s_wallpaper_task, &command, now_ms));
    }
}
static void navigation_publish_task_state(void) {
    app_ui_msg_t message;
    while (task_wallpaper_take_state(&s_wallpaper_task, s_navigation_now_ms, &message)) {
        s_navigation_last_message = message;
        wallpaper_runtime_state(wallpaper_runtime_shared(), &message);
        wallpaper_controller_state(&message);
    }
}
static void fixture_projection_message(app_ui_msg_t *message,
    uint16_t total, uint16_t selected) {
    memset(message,0,sizeof(*message)); message->version=APP_UI_MSG_VERSION;
    message->size=sizeof(*message); message->app_id=APP_ID_WALLPAPER;
    app_ui_wallpaper_carousel_state_t *c=&message->payload.wallpaper.carousel;
    c->catalog_revision=1U; c->total_count=total;
    const uint16_t p=(uint16_t)((selected+total-1U)%total);
    const uint16_t n=(uint16_t)((selected+1U)%total);
    navigation_fill_slot(&c->previous,100U+p,p);
    navigation_fill_slot(&c->current,100U+selected,selected);
    navigation_fill_slot(&c->next,100U+n,n); c->selected_item_id=100U+selected;
    c->selected_visible_index=selected;
}
static void fixture_open_internal(
    uint16_t total,uint32_t fail_item_id,bool reset_lvgl) {
    assert(total>=1U); navigation_fixture_reset(reset_lvgl); s_fixture_total=total;
    if(fail_item_id!=0U) {
        (void)snprintf(s_wallpaper_fail_key,sizeof(s_wallpaper_fail_key),
            "wp_%08u.bin",(unsigned)fail_item_id);
    }
    task_wallpaper_init(&s_wallpaper_task);
    s_fixture_screen=lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(s_fixture_screen);
    app_ui_command_t open=APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER,APP_UI_CMD_OPEN_APP);
    open.sequence=1U; s_navigation_now_ms=1U;
    assert(task_wallpaper_handle_command(&s_wallpaper_task,&open,1U));
    navigation_publish_task_state();
    assert(s_navigation_last_message.payload.wallpaper.page==
           (uint8_t)WALLPAPER_PAGE_CAROUSEL);
    app_ui_command_t request=APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER,APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    request.sequence=2U; s_navigation_now_ms=2U;
    assert(task_wallpaper_handle_command(&s_wallpaper_task,&request,2U));
    task_wallpaper_worker_command_t load={0};
    assert(task_wallpaper_take_worker_command(&s_wallpaper_task,&load));
    app_ui_msg_t projection; fixture_projection_message(&projection,total,0U);
    task_wallpaper_worker_result_t result=normalized_fixture_result(&load,&projection);
    assert(task_wallpaper_enqueue_worker_result(&s_wallpaper_task,&result));
    assert(task_wallpaper_tick(&s_wallpaper_task,3U)); s_navigation_now_ms=3U;
    navigation_publish_task_state(); wallpaper_finish_cache_warm();
    wallpaper_navigation_session_closer_tick(4U);
    navigation_pump_lane_to_task(4U); navigation_publish_task_state();
    wallpaper_controller_navigation_snapshot_t ready;
    assert(wallpaper_controller_navigation_snapshot(&ready));
    assert(ready.visit_mode==WALLPAPER_NAVIGATION_VISIT_READY&&ready.input_enabled);
}
static void fixture_open(uint16_t total) {
    fixture_open_internal(total,0U,true);
}
static void fixture_open_preserving_stale_callbacks(uint16_t total) {
    fixture_open_internal(total,0U,false);
}
static void fixture_open_with_materialization_failure(
    uint16_t total,uint32_t fail_item_id) {
    fixture_open_internal(total,fail_item_id,true);
}
static wallpaper_navigation_release_result_t release(int8_t direction,uint64_t now_ms) {
    s_navigation_now_ms=now_ms; wallpaper_surface_t *surface=wallpaper_view_surface();
    const int32_t end_x=direction>0?120:280;
    wallpaper_press(surface->root,200,200);
    wallpaper_move(surface->root,direction>0?188:212,200);
    wallpaper_move(surface->root,end_x,200); wallpaper_release(surface->root,end_x,200);
    wallpaper_controller_navigation_tick(now_ms);
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    return (wallpaper_navigation_release_result_t)s.last_release_result;
}
static wallpaper_navigation_release_result_t release_after_interrupt_cache_warm(
    int8_t direction,uint64_t now_ms) {
    s_navigation_now_ms=now_ms; wallpaper_surface_t *surface=wallpaper_view_surface();
    const int32_t end_x=direction>0?120:280;
    wallpaper_press(surface->root,200,200);
    wallpaper_finish_cache_warm();
    wallpaper_move(surface->root,direction>0?188:212,200);
    wallpaper_move(surface->root,end_x,200); wallpaper_release(surface->root,end_x,200);
    wallpaper_controller_navigation_tick(now_ms);
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    return (wallpaper_navigation_release_result_t)s.last_release_result;
}
static void deliver_worker_final(
    const task_wallpaper_worker_command_t *load,uint64_t now_ms) {
    app_ui_msg_t projection; fixture_projection_message(&projection,s_fixture_total,
        load->selected_visible_index);
    projection.payload.wallpaper.carousel.catalog_revision++;
    task_wallpaper_worker_result_t result=normalized_fixture_result(load,&projection);
    assert(task_wallpaper_enqueue_worker_result(&s_wallpaper_task,&result));
    assert(task_wallpaper_tick(&s_wallpaper_task,now_ms));
    navigation_publish_task_state();
    if(!s_fixture_delays_cache_warm) wallpaper_finish_cache_warm();
    wallpaper_controller_navigation_tick(now_ms);
}
static void finish_worker(uint64_t now_ms) {
    s_navigation_now_ms=now_ms; navigation_pump_lane_to_task(now_ms);
    navigation_publish_task_state();
    task_wallpaper_worker_command_t load={0};
    assert(task_wallpaper_take_worker_command(&s_wallpaper_task,&load));
    if(s_fixture_holds_finals) {
        assert(!s_held_worker_valid); s_held_worker=load;
        s_held_worker_valid=true; return;
    }
    deliver_worker_final(&load,now_ms);
}
static void hold_worker_finals(void) { s_fixture_holds_finals=true; }
static void release_worker_finals_in_order(void) {
    s_fixture_holds_finals=false;
    if(s_held_worker_valid) {
        const task_wallpaper_worker_command_t held=s_held_worker;
        s_held_worker_valid=false; deliver_worker_final(&held,++s_navigation_now_ms);
        if(fake_lvgl_active_animation_count()!=0U) {
            fake_lvgl_finish_animations(); wallpaper_finish_cache_warm();
        }
    }
    for(uint32_t guard=0;guard<256U;++guard) {
        wallpaper_controller_navigation_snapshot_t s;
        assert(wallpaper_controller_navigation_snapshot(&s));
        if(s.phase==WALLPAPER_NAV_HEAD_IDLE&&s.fifo_count==0U) return;
        ++s_navigation_now_ms; wallpaper_controller_navigation_tick(s_navigation_now_ms);
        if(s.phase==WALLPAPER_NAV_HEAD_POSTING||s.phase==WALLPAPER_NAV_HEAD_ADMISSION||
           s.phase==WALLPAPER_NAV_HEAD_PROJECTION) finish_worker(++s_navigation_now_ms);
        if(fake_lvgl_active_animation_count()!=0U) {
            fake_lvgl_finish_animations(); wallpaper_finish_cache_warm();
        }
    }
    assert(!"navigation model did not converge");
}
static void finish_all_navigation(uint64_t deadline_ms) {
    release_worker_finals_in_order();
    wallpaper_controller_navigation_tick(deadline_ms);
    if(fake_lvgl_active_animation_count()!=0U) fake_lvgl_finish_animations();
}
static void fixture_close(void) {
    wallpaper_controller_leave();
    wallpaper_navigation_session_closer_tick(++s_navigation_now_ms);
    navigation_pump_lane_to_task(s_navigation_now_ms);navigation_publish_task_state();
    wallpaper_navigation_session_closer_tick(++s_navigation_now_ms);
    wallpaper_controller_destroy();
    if(s_fixture_screen!=NULL) lv_obj_delete(s_fixture_screen);
    s_fixture_screen=NULL;
}

static void test_navigation_new_visit_build_reclaims_commit(void) {
    for(uint8_t visit=0U;visit<2U;++visit) {
        fixture_open(3);
        const size_t commits_before=s_navigation_commit_log_count;
        assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
        assert(s_navigation_commit_log_count==commits_before+1U);
        assert(s_navigation_commit_log[commits_before].direction==1);
        assert(s_navigation_commit_log[commits_before].target_item_id==101U);
        fixture_close();
    }
}

static void test_navigation_one_item_and_load_failure_rebound(void) {
    fixture_open(1);
    wallpaper_surface_t *surface=wallpaper_view_surface();
    const void *authoritative=fake_lvgl_image_source(surface->current_image);
    const size_t commits_before=s_navigation_commit_log_count;
    wallpaper_press(surface->root,200,200);
    wallpaper_move(surface->root,120,200);
    wallpaper_release(surface->root,120,200);
    wallpaper_controller_navigation_tick(10U);
    assert(s_navigation_commit_log_count==commits_before);
    fake_lvgl_finish_animations();
    wallpaper_controller_navigation_snapshot_t state;
    assert(wallpaper_controller_navigation_snapshot(&state));
    assert(state.phase==WALLPAPER_NAV_HEAD_IDLE&&state.fifo_count==0U);
    assert(fake_lvgl_image_source(surface->current_image)==authoritative);
    fixture_close();

    fixture_open_with_materialization_failure(2,101U);
    surface=wallpaper_view_surface();
    authoritative=fake_lvgl_image_source(surface->current_image);
    assert(authoritative!=NULL);
    assert(fake_lvgl_find_descendant_by_text(
        s_fixture_screen,"Wallpaper unavailable")!=NULL);
    const size_t failed_load_count=s_wallpaper_load_count;
    const size_t failed_commit_count=s_navigation_commit_log_count;
    wallpaper_press(surface->root,200,200);
    wallpaper_move(surface->root,120,200);
    wallpaper_release(surface->root,120,200);
    wallpaper_controller_navigation_tick(10U);
    fake_lvgl_finish_animations();
    assert(s_navigation_commit_log_count==failed_commit_count);
    assert(fake_lvgl_image_source(surface->current_image)==authoritative);
    assert(fake_lvgl_find_descendant_by_text(
        s_fixture_screen,"Wallpaper unavailable")!=NULL);
    s_wallpaper_fail_key[0]='\0';
    wallpaper_press(surface->root,200,200);
    wallpaper_move(surface->root,120,200);
    wallpaper_release(surface->root,120,200);
    wallpaper_controller_navigation_tick(20U);
    fake_lvgl_finish_animations();
    assert(s_wallpaper_load_count==failed_load_count);
    assert(s_navigation_commit_log_count==failed_commit_count);
    assert(fake_lvgl_image_source(surface->current_image)==authoritative);
    assert(fake_lvgl_find_descendant_by_text(
        s_fixture_screen,"Wallpaper unavailable")!=NULL);
    fixture_close();
}

static void test_navigation_rebind_settlement_retry_lifecycle(void) {
    ui_wallpaper_rebind_modal_reset();
    fixture_open(3);
    (void)modal_settings_sensor();
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
    wallpaper_runtime_neighbor_t promoted={0};
    assert(wallpaper_runtime_resolve_item(
        wallpaper_runtime_shared(),101U,&promoted)==
        WALLPAPER_RUNTIME_NEIGHBOR_READY);
    app_ui_msg_t modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    wallpaper_controller_navigation_snapshot_t navigation;
    assert(wallpaper_controller_navigation_snapshot(&navigation));
    assert(navigation.active.presentation_terminal_seen==1U&&
           navigation.active.presentation_result==
               WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           promoted.descriptor);
    fixture_close();
    ui_wallpaper_rebind_modal_reset();
    ui_global_settings_sheet_deinit();
    fixture_open_preserving_stale_callbacks(3);
    wallpaper_surface_t *fresh_surface=wallpaper_view_surface();
    const void *fresh_authoritative=
        fake_lvgl_image_source(fresh_surface->current_image);
    assert(fresh_authoritative!=NULL);
    fake_lvgl_fire_captured_animation_callbacks();
    assert(fake_lvgl_image_source(fresh_surface->current_image)==
           fresh_authoritative);
    assert(wallpaper_controller_navigation_snapshot(&navigation));
    assert(navigation.phase==WALLPAPER_NAV_HEAD_IDLE&&
           navigation.fifo_count==0U&&navigation.input_enabled);
    fixture_close();

    ui_wallpaper_rebind_modal_reset();
    fixture_open(3);
    (void)modal_settings_sensor();
    wallpaper_surface_t *old_surface=wallpaper_view_surface();
    wallpaper_press(old_surface->root,180,150);
    wallpaper_move(old_surface->root,180,222);
    s_command_post_result=ESP_FAIL;
    modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(fake_lvgl_live_timer_count()==1U);
    assert(fake_lvgl_live_timer_period_ms()==20U);
    fake_lvgl_capture_next_deleted_timer();
    fixture_close();
    ui_wallpaper_rebind_modal_reset();
    ui_global_settings_sheet_deinit();

    fixture_open_preserving_stale_callbacks(3);
    lv_obj_t *fresh_sensor=modal_settings_sensor();
    fresh_surface=wallpaper_view_surface();
    wallpaper_press(fresh_surface->root,180,150);
    wallpaper_move(fresh_surface->root,180,222);
    s_command_post_result=ESP_FAIL;
    app_ui_msg_t fresh_modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&fresh_modal);
    ui_wallpaper_rebind_modal_state(&fresh_modal);
    assert(fake_lvgl_live_timer_count()==1U);
    const uint32_t close_count=
        s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE];
    fresh_authoritative=
        fake_lvgl_image_source(fresh_surface->current_image);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(modal_settings_blocked(fresh_sensor));
    fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
    assert(fake_lvgl_live_timer_count()==1U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE]==close_count);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(modal_settings_blocked(fresh_sensor));
    assert(fake_lvgl_image_source(fresh_surface->current_image)==
           fresh_authoritative);
    app_ui_msg_t revealed=fresh_modal;
    ++revealed.sequence;
    revealed.payload.wallpaper.delete_state=
        APP_UI_WALLPAPER_DELETE_REVEALED;
    wallpaper_controller_state(&revealed);
    ui_wallpaper_rebind_modal_state(&revealed);
    assert(fake_lvgl_live_timer_count()==1U);
    s_command_post_result=ESP_OK;
    fake_lvgl_fire_timers();
    assert(fake_lvgl_live_timer_count()==0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE]==close_count+1U);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(modal_settings_blocked(fresh_sensor));
    ui_wallpaper_rebind_modal_reset();
    fixture_close();
}

static void test_navigation_rebind_destroy_only_retry_lifecycle(void) {
    ui_wallpaper_rebind_modal_reset();
    fixture_open(3);
    lv_obj_t *old_sensor=modal_settings_sensor();
    wallpaper_surface_t *old_surface=wallpaper_view_surface();
    wallpaper_press(old_surface->root,180,150);
    wallpaper_move(old_surface->root,180,222);
    s_command_post_result=ESP_FAIL;
    app_ui_msg_t old_modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&old_modal);
    ui_wallpaper_rebind_modal_state(&old_modal);
    assert(fake_lvgl_live_timer_count()==1U);
    assert(fake_lvgl_live_timer_period_ms()==20U);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(modal_settings_blocked(old_sensor));
    fake_lvgl_capture_next_deleted_timer();

    wallpaper_controller_destroy();
    assert(fake_lvgl_live_timer_count()==0U);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(old_sensor));
    lv_obj_delete(s_fixture_screen);
    s_fixture_screen=NULL;
    ui_wallpaper_rebind_modal_reset();
    ui_global_settings_sheet_deinit();

    fixture_open_preserving_stale_callbacks(3);
    lv_obj_t *fresh_sensor=modal_settings_sensor();
    wallpaper_surface_t *fresh_surface=wallpaper_view_surface();
    wallpaper_press(fresh_surface->root,180,150);
    wallpaper_move(fresh_surface->root,180,222);
    s_command_post_result=ESP_FAIL;
    app_ui_msg_t fresh_modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&fresh_modal);
    ui_wallpaper_rebind_modal_state(&fresh_modal);
    assert(fake_lvgl_live_timer_count()==1U);
    assert(fake_lvgl_live_timer_period_ms()==20U);
    const uint32_t close_count=
        s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE];
    const void *fresh_cover=
        fake_lvgl_image_source(fresh_surface->current_image);
    assert(fresh_cover!=NULL);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(modal_settings_blocked(fresh_sensor));

    fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
    assert(fake_lvgl_live_timer_count()==1U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE]==close_count);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(modal_settings_blocked(fresh_sensor));
    assert(fake_lvgl_image_source(fresh_surface->current_image)==fresh_cover);

    s_command_post_result=ESP_OK;
    fake_lvgl_fire_timers();
    assert(fake_lvgl_live_timer_count()==0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE]==close_count+1U);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(modal_settings_blocked(fresh_sensor));
    assert(fake_lvgl_image_source(fresh_surface->current_image)==fresh_cover);
    ui_wallpaper_rebind_modal_reset();
    fixture_close();
}

static void test_navigation_rapid_preview_chain_matches_commit_targets(void) {
    const int8_t second_directions[] = {+1,-1};
    for(size_t case_index=0U;case_index<2U;++case_index) {
        fixture_open(3); hold_worker_finals();
        const int8_t second_direction=second_directions[case_index];
        const uint32_t expected_target=second_direction>0?102U:100U;
        wallpaper_runtime_neighbor_t expected={0};
        assert(wallpaper_runtime_resolve_item(
            wallpaper_runtime_shared(),expected_target,&expected)==
            WALLPAPER_RUNTIME_NEIGHBOR_READY);
        assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
        assert(release(second_direction,11U)==WALLPAPER_NAV_RELEASE_QUEUED_READY);
        wallpaper_controller_navigation_snapshot_t queued;
        assert(wallpaper_controller_navigation_snapshot(&queued));
        assert(queued.fifo_count==1U);
        const wallpaper_navigation_intent_t *intent=&queued.fifo[queued.fifo_head];
        assert(intent->anchor_item_id==101U&&intent->anchor_visible_index==1U);
        assert(intent->direction==second_direction);
        fake_lvgl_finish_animations();
        assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
               expected.descriptor);

        finish_worker(12U);
        assert(s_held_worker_valid);
        const task_wallpaper_worker_command_t held=s_held_worker;
        s_held_worker_valid=false; s_fixture_holds_finals=false;
        deliver_worker_final(&held,13U);
        assert(s_navigation_count==1U);
        const app_ui_command_t *second_commit=&s_navigation_lane[s_navigation_head];
        assert(second_commit->type==APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT);
        assert(second_commit->payload.wallpaper_navigation.source_item_id==101U);
        assert(second_commit->payload.wallpaper_navigation.target_item_id==
               expected_target);
        assert(second_commit->payload.wallpaper_navigation.direction==
               second_direction);
        finish_all_navigation(100U); fixture_close();
    }
}

static void test_navigation_presentation_replacement_precedes_matching_receipt(void) {
    const uint8_t reasons[] = {
        APP_UI_WALLPAPER_SELECTION_RESERVE_EVICTION,
        APP_UI_WALLPAPER_SELECTION_FACTORY_RESET,
    };
    for(size_t case_index=0U;case_index<2U;++case_index) {
        fixture_open(4);
        assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
        finish_worker(12U);
        wallpaper_controller_navigation_snapshot_t before,after;
        assert(wallpaper_controller_navigation_snapshot(&before));
        assert(before.phase==WALLPAPER_NAV_HEAD_PRESENTATION&&
               before.fifo_count==0U);
        app_ui_msg_t replacement=s_navigation_last_message;
        ++replacement.sequence;
        app_ui_wallpaper_committed_selection_t *selection=
            &replacement.payload.wallpaper.navigation.selection;
        ++selection->generation;
        selection->reason=reasons[case_index];
        selection->item_id=900U+(uint32_t)case_index;
        selection->visible_index=0U;
        replacement.payload.wallpaper.carousel.current.item.item_id=
            selection->item_id;
        replacement.payload.wallpaper.carousel.current.visible_index=0U;
        wallpaper_runtime_state(wallpaper_runtime_shared(),&replacement);
        wallpaper_controller_state(&replacement);
        assert(wallpaper_controller_navigation_snapshot(&after));
        assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
        assert(after.anchor_item_id==selection->item_id);
        assert(after.active_request_sequence==0U);
        fake_lvgl_finish_animations();
        assert(wallpaper_controller_navigation_snapshot(&after));
        assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
        fixture_close();
    }
}

static void test_navigation_synchronous_post_failure_rolls_back_release(void) {
    fixture_open(3);
    wallpaper_controller_navigation_snapshot_t before,after;
    assert(wallpaper_controller_navigation_snapshot(&before));
    const void *authoritative=fake_lvgl_image_source(
        wallpaper_view_surface()->current_image);
    assert(authoritative!=NULL);
    s_enqueue_failure=ESP_ERR_INVALID_STATE;
    s_enqueue_failures_remaining=1U;
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_REJECTED_BLOCKED);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
    assert(after.submitted==before.submitted);
    assert(after.rejected==before.rejected+1U);
    fake_lvgl_finish_animations();
    assert(fake_lvgl_active_animation_count()==0U);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           authoritative);
    fixture_close();
}

static void test_navigation_retry_exhaustion_rolls_back_active_settle(void) {
    fixture_open(3);
    wallpaper_controller_navigation_snapshot_t before,after;
    assert(wallpaper_controller_navigation_snapshot(&before));
    const void *authoritative=fake_lvgl_image_source(
        wallpaper_view_surface()->current_image);
    s_enqueue_failure=ESP_ERR_NO_MEM;
    s_enqueue_failures_remaining=3U;
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
    wallpaper_controller_navigation_tick(29U);
    wallpaper_controller_navigation_tick(30U);
    wallpaper_controller_navigation_tick(49U);
    wallpaper_controller_navigation_tick(50U);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
    assert(after.rejected==before.rejected+1U);
    assert(after.presented==before.presented);
    assert(!wallpaper_view_interaction_active());
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           authoritative);
    const uint32_t presented=after.presented;
    fake_lvgl_fire_captured_animation_callbacks();
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.presented==presented);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           authoritative);
    fixture_close();
}

static void test_navigation_deferred_descriptor_preserves_commit_direction(void) {
    fixture_open(4);
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    assert(release(+1,11U)==WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED);
    fake_lvgl_finish_animations();
    s_fixture_delays_cache_warm=true;
    finish_worker(12U);
    wallpaper_controller_navigation_snapshot_t waiting;
    assert(wallpaper_controller_navigation_snapshot(&waiting));
    assert(waiting.phase==WALLPAPER_NAV_HEAD_IDLE&&waiting.fifo_count==1U);

    wallpaper_finish_cache_warm();
    s_fixture_delays_cache_warm=false;
    wallpaper_controller_navigation_tick(13U);
    assert(s_navigation_count==1U);
    const app_ui_command_t *commit=&s_navigation_lane[s_navigation_head];
    assert(commit->type==APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT);
    assert(commit->payload.wallpaper_navigation.source_item_id==101U);
    assert(commit->payload.wallpaper_navigation.target_item_id==102U);
    assert(commit->payload.wallpaper_navigation.direction==1);
    wallpaper_runtime_neighbor_t expected={0};
    assert(wallpaper_runtime_resolve_item(
        wallpaper_runtime_shared(),102U,&expected)==
        WALLPAPER_RUNTIME_NEIGHBOR_READY);

    finish_worker(14U);
    assert(wallpaper_controller_navigation_snapshot(&waiting));
    assert(waiting.phase==WALLPAPER_NAV_HEAD_PRESENTATION);
    assert(fake_lvgl_active_animation_count()!=0U);
    fake_lvgl_finish_animations();
    assert(wallpaper_controller_navigation_snapshot(&waiting));
    assert(waiting.phase==WALLPAPER_NAV_HEAD_IDLE&&waiting.fifo_count==0U);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           expected.descriptor);
    fixture_close();
}

static void deliver_controller_replacement(
    uint8_t reason,uint32_t item,uint16_t index,bool increment_generation);

static void test_navigation_external_replacement_invalidates_idle_fifo_and_stale_release(void) {
    fixture_open(4);
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    assert(release(+1,11U)==WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED);
    fake_lvgl_finish_animations();
    s_fixture_delays_cache_warm=true;
    finish_worker(12U);
    wallpaper_controller_navigation_snapshot_t before,after;
    assert(wallpaper_controller_navigation_snapshot(&before));
    assert(before.phase==WALLPAPER_NAV_HEAD_IDLE&&before.fifo_count==1U);

    wallpaper_surface_t *surface=wallpaper_view_surface();
    wallpaper_press(surface->root,200,200);
    wallpaper_move(surface->root,180,200);
    wallpaper_move(surface->root,160,200);
    deliver_controller_replacement(
        APP_UI_WALLPAPER_SELECTION_RESERVE_EVICTION,900U,0U,true);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
    assert(after.anchor_item_id==900U);
    assert(after.rejected==before.rejected+1U);
    const uint8_t lane_count=s_navigation_count;
    wallpaper_move(surface->root,120,200);
    wallpaper_release(surface->root,120,200);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.last_release_result==before.last_release_result);
    assert(after.fifo_count==0U&&s_navigation_count==lane_count);
    s_fixture_delays_cache_warm=false;
    fixture_close();
}

static void test_navigation_deferred_preview_marks_local_anchor_unresolved(void) {
    fixture_open(4);
    hold_worker_finals();
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    assert(release(+1,11U)==WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED);
    assert(release(-1,12U)==WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED);
    wallpaper_controller_navigation_snapshot_t queued;
    assert(wallpaper_controller_navigation_snapshot(&queued));
    assert(queued.fifo_count==2U);
    const uint8_t third_index=(uint8_t)(
        (queued.fifo_head+1U)%WALLPAPER_NAVIGATION_QUEUE_CAPACITY);
    assert(queued.fifo[third_index].preview_result==
           WALLPAPER_NAV_PREVIEW_DEFERRED);
    assert(queued.fifo[third_index].direction==-1);
    fake_lvgl_finish_animations();
    release_worker_finals_in_order();
    assert(s_navigation_commit_log_count==3U);
    assert(s_navigation_commit_log[0].target_item_id==101U);
    assert(s_navigation_commit_log[1].target_item_id==102U);
    assert(s_navigation_commit_log[2].target_item_id==101U);
    wallpaper_runtime_neighbor_t expected={0};
    assert(wallpaper_runtime_resolve_item(
        wallpaper_runtime_shared(),101U,&expected)==
        WALLPAPER_RUNTIME_NEIGHBOR_READY);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           expected.descriptor);
    fixture_close();
}

static void test_navigation_modal_preempt_keeps_visual_and_anchor_coherent(void) {
    fixture_open(3);
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    wallpaper_runtime_neighbor_t promoted={0};
    assert(wallpaper_runtime_resolve_item(
        wallpaper_runtime_shared(),101U,&promoted)==
        WALLPAPER_RUNTIME_NEIGHBOR_READY);
    wallpaper_controller_preempt_navigation(WALLPAPER_NAV_PREEMPT_SETTINGS);
    wallpaper_controller_set_settings_obscured(true);
    wallpaper_controller_navigation_snapshot_t preempted;
    assert(wallpaper_controller_navigation_snapshot(&preempted));
    assert(preempted.phase==WALLPAPER_NAV_HEAD_ADMISSION);
    assert(preempted.active.presentation_terminal_seen==1U);
    assert(preempted.active.presentation_result==
           WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           promoted.descriptor);
    wallpaper_controller_set_settings_obscured(false);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           promoted.descriptor);
    wallpaper_runtime_neighbor_t next={0};
    assert(wallpaper_runtime_resolve_item(
        wallpaper_runtime_shared(),102U,&next)==
        WALLPAPER_RUNTIME_NEIGHBOR_READY);
    s_navigation_now_ms=11U;
    wallpaper_surface_t *surface=wallpaper_view_surface();
    wallpaper_press(surface->root,200,200);
    wallpaper_move(surface->root,188,200);
    assert(fake_lvgl_image_source(surface->incoming_image)==next.descriptor);
    wallpaper_move(surface->root,120,200);
    wallpaper_release(surface->root,120,200);
    wallpaper_controller_navigation_tick(s_navigation_now_ms);
    wallpaper_controller_navigation_snapshot_t after_release;
    assert(wallpaper_controller_navigation_snapshot(&after_release));
    const wallpaper_navigation_release_result_t queued_result=
        (wallpaper_navigation_release_result_t)after_release.last_release_result;
    assert(queued_result==WALLPAPER_NAV_RELEASE_QUEUED_READY||
           queued_result==WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED);
    assert(wallpaper_controller_navigation_snapshot(&preempted));
    assert(preempted.input_enabled&&preempted.fifo_count==1U);
    const wallpaper_navigation_intent_t *queued_intent=
        &preempted.fifo[preempted.fifo_head];
    assert(queued_intent->anchor_item_id==101U&&queued_intent->direction==1);
    finish_worker(12U);
    wallpaper_controller_navigation_snapshot_t settled;
    assert(wallpaper_controller_navigation_snapshot(&settled));
    assert(settled.phase==WALLPAPER_NAV_HEAD_ADMISSION);
    wallpaper_runtime_neighbor_t selected={0};
    assert(wallpaper_runtime_resolve_item(
        wallpaper_runtime_shared(),101U,&selected)==
        WALLPAPER_RUNTIME_NEIGHBOR_READY);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           selected.descriptor);
    assert(settled.active.intent.anchor_item_id==101U);
    finish_all_navigation(100U);
    fixture_close();
}

static void test_navigation_rebind_promotes_committed_settle_and_next_preview(void) {
    ui_wallpaper_rebind_modal_reset();
    fixture_open(3);
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    wallpaper_runtime_neighbor_t promoted={0};
    assert(wallpaper_runtime_resolve_item(
        wallpaper_runtime_shared(),101U,&promoted)==
        WALLPAPER_RUNTIME_NEIGHBOR_READY);
    app_ui_msg_t modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    wallpaper_controller_navigation_snapshot_t state;
    assert(wallpaper_controller_navigation_snapshot(&state));
    assert(state.phase==WALLPAPER_NAV_HEAD_ADMISSION&&
           state.active.presentation_terminal_seen==1U&&
           state.active.presentation_result==
               WALLPAPER_NAV_PRESENTATION_INTERRUPTED_PROMOTED);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           promoted.descriptor);

    app_ui_msg_t closed=modal;
    ++closed.sequence;
    closed.payload.wallpaper.rebind_state=APP_UI_WALLPAPER_REBIND_IDLE;
    closed.payload.wallpaper.rebind_seconds_remaining=0U;
    closed.payload.wallpaper.passkey_text[0]='\0';
    wallpaper_controller_state(&closed);
    ui_wallpaper_rebind_modal_state(&closed);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           promoted.descriptor);
    wallpaper_runtime_neighbor_t next={0};
    assert(wallpaper_runtime_resolve_item(
        wallpaper_runtime_shared(),102U,&next)==
        WALLPAPER_RUNTIME_NEIGHBOR_READY);
    s_navigation_now_ms=11U;
    wallpaper_surface_t *surface=wallpaper_view_surface();
    wallpaper_press(surface->root,200,200);
    wallpaper_move(surface->root,188,200);
    assert(fake_lvgl_image_source(surface->incoming_image)==next.descriptor);
    wallpaper_move(surface->root,120,200);
    wallpaper_release(surface->root,120,200);
    wallpaper_controller_navigation_tick(s_navigation_now_ms);
    assert(wallpaper_controller_navigation_snapshot(&state));
    const wallpaper_navigation_release_result_t queued=
        (wallpaper_navigation_release_result_t)state.last_release_result;
    assert(queued==WALLPAPER_NAV_RELEASE_QUEUED_READY||
           queued==WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED);
    assert(wallpaper_controller_navigation_snapshot(&state));
    assert(state.fifo_count==1U&&state.input_enabled&&
           state.fifo[state.fifo_head].anchor_item_id==101U);
    assert(s_navigation_count==1U&&
           s_navigation_lane[s_navigation_head].type==
               APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT);
    ui_wallpaper_rebind_modal_reset();
    fixture_close();
}

static void deliver_matching_replacement(
    const wallpaper_controller_navigation_snapshot_t *before,
    uint8_t reason,uint32_t item,uint16_t index) {
    app_ui_msg_t replacement=s_navigation_last_message;
    ++replacement.sequence;
    app_ui_wallpaper_navigation_state_t *navigation=
        &replacement.payload.wallpaper.navigation;
    ++navigation->selection.generation;
    navigation->selection.reason=reason;
    navigation->selection.item_id=item;
    navigation->selection.visible_index=index;
    navigation->receipt.session_epoch=before->active_session_epoch;
    navigation->receipt.request_sequence=before->active_request_sequence;
    navigation->receipt.payload_digest=before->active_payload_digest;
    navigation->receipt.result=APP_UI_WALLPAPER_NAV_APPLIED;
    navigation->projection.navigation_request_sequence=0U;
    ++navigation->projection.generation;
    navigation->projection.status=APP_UI_WALLPAPER_PROJECTION_READY;
    replacement.payload.wallpaper.carousel.current.item.item_id=item;
    replacement.payload.wallpaper.carousel.current.visible_index=index;
    wallpaper_runtime_state(wallpaper_runtime_shared(),&replacement);
    wallpaper_controller_state(&replacement);
    s_navigation_last_message=replacement;
}

static void test_navigation_replacement_retires_post_retry_before_receipt(void) {
    fixture_open(4);
    s_enqueue_failure=ESP_ERR_NO_MEM;
    s_enqueue_failures_remaining=1U;
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    const wallpaper_navigation_release_result_t queued=release(+1,11U);
    assert(queued==WALLPAPER_NAV_RELEASE_QUEUED_READY||
           queued==WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED);
    wallpaper_controller_navigation_snapshot_t before,after;
    assert(wallpaper_controller_navigation_snapshot(&before));
    assert(before.phase==WALLPAPER_NAV_HEAD_POSTING&&before.fifo_count==1U);
    deliver_matching_replacement(
        &before,APP_UI_WALLPAPER_SELECTION_RESERVE_EVICTION,900U,0U);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
    assert(after.anchor_item_id==900U&&after.active_request_sequence==0U);
    assert(after.rejected==before.rejected+2U);
    assert(after.task_applied==before.task_applied&&
           after.task_degraded==before.task_degraded);
    const uint8_t lane_count=s_navigation_count;
    wallpaper_controller_navigation_tick(30U);
    assert(s_navigation_count==lane_count);
    fixture_close();
}

static void test_navigation_replacement_retires_uncertain_status_before_receipt(void) {
    fixture_open(4);
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    wallpaper_controller_navigation_tick(510U);
    wallpaper_controller_navigation_snapshot_t before,after;
    assert(wallpaper_controller_navigation_snapshot(&before));
    assert(before.phase==WALLPAPER_NAV_HEAD_UNCERTAIN&&
           before.active_query_nonce!=0U);
    deliver_matching_replacement(
        &before,APP_UI_WALLPAPER_SELECTION_FACTORY_RESET,100U,0U);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
    assert(after.anchor_item_id==100U&&after.active_query_nonce==0U);
    assert(after.rejected==before.rejected+1U);
    assert(after.task_applied==before.task_applied&&
           after.task_degraded==before.task_degraded);
    const uint32_t presented=after.presented;
    navigation_publish_task_state();
    wallpaper_controller_navigation_tick(1010U);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.presented==presented);
    fixture_close();
}

static void test_navigation_queue_deadline_uses_controller_64_bit_clock(void) {
    const uint64_t base = (1ULL << 32U) + 100U;
    fixture_open(4);
    fake_lvgl_set_tick(5U);
    assert(release(+1, base) == WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    assert(release(+1, base + 1U) == WALLPAPER_NAV_RELEASE_QUEUED_DEFERRED);
    fake_lvgl_finish_animations();
    s_fixture_delays_cache_warm = true;
    finish_worker(base + 2U);
    wallpaper_controller_navigation_snapshot_t waiting;
    assert(wallpaper_controller_navigation_snapshot(&waiting));
    assert(waiting.phase == WALLPAPER_NAV_HEAD_IDLE && waiting.fifo_count == 1U);

    wallpaper_controller_navigation_tick(base + 10000U);
    assert(wallpaper_controller_navigation_snapshot(&waiting));
    assert(waiting.phase == WALLPAPER_NAV_HEAD_IDLE && waiting.fifo_count == 1U);
    wallpaper_controller_navigation_tick(base + 10001U);
    assert(wallpaper_controller_navigation_snapshot(&waiting));
    assert(waiting.phase == WALLPAPER_NAV_HEAD_IDLE && waiting.fifo_count == 0U);
    assert(!wallpaper_view_interaction_active());
    s_fixture_delays_cache_warm = false;
    fixture_close();
}

static void test_navigation_queued_ready_cache_expiry_rolls_back_cover(void) {
    fixture_open(3);
    wallpaper_controller_navigation_snapshot_t before,after;
    assert(wallpaper_controller_navigation_snapshot(&before));
    wallpaper_runtime_neighbor_t authoritative={0};
    assert(wallpaper_runtime_resolve_item(
        wallpaper_runtime_shared(),101U,&authoritative)==
        WALLPAPER_RUNTIME_NEIGHBOR_READY);
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    assert(release(-1,11U)==WALLPAPER_NAV_RELEASE_QUEUED_READY);
    assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
    wallpaper_runtime_t *runtime=wallpaper_runtime_shared();
    bool expired=false;
    for(size_t index=0U;index<WALLPAPER_RUNTIME_CACHE_SLOTS;++index) {
        wallpaper_cache_entry_t *entry=&runtime->image_cache.entries[index];
        if(entry->item_id==100U) {
            entry->state=WALLPAPER_CACHE_FAILED;
            entry->descriptor=NULL;
            expired=true;
        }
    }
    assert(expired);
    finish_worker(12U);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
    assert(after.rejected==before.rejected+1U);
    assert(after.presented==before.presented+1U);
    assert(!wallpaper_view_interaction_active());
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           authoritative.descriptor);
    const uint32_t presented=after.presented;
    fake_lvgl_fire_captured_animation_callbacks();
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.presented==presented&&after.phase==WALLPAPER_NAV_HEAD_IDLE);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           authoritative.descriptor);
    fixture_close();
}

static void test_navigation_two_contact_topological_orders(void) {
    for (uint8_t second = 0; second < 3; ++second)
    for (uint8_t animation = 0; animation < 4; ++animation)
    for (uint8_t duplicate = 0; duplicate < 3; ++duplicate) {
        fixture_open(4); wallpaper_controller_navigation_snapshot_t before,after;
        assert(wallpaper_controller_navigation_snapshot(&before));
        assert(release(+1,0)!=WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        if(animation==0) {
            assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
            fake_lvgl_finish_animations();
        }
        if(second==0) assert(release(-1,1)!=WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        navigation_pump_lane_to_task(2); navigation_publish_task_state();
        if(animation==1) {
            assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
            fake_lvgl_finish_animations();
        }
        if(second==1) assert(release(-1,3)!=WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        if(animation==3)
            assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
        finish_worker(5);
        if(animation==2) {
            assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
            fake_lvgl_finish_animations();
            wallpaper_finish_cache_warm();
        }
        if(second==2) {
            const wallpaper_navigation_release_result_t result = animation==3
                ? release_after_interrupt_cache_warm(-1,6)
                : release(-1,6);
            assert(result!=WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        }
        if(duplicate==1) wallpaper_controller_state(&s_navigation_last_message);
        if(duplicate==2) {
            app_ui_msg_t stale=s_navigation_last_message;
            if(stale.sequence!=0U) --stale.sequence;
            wallpaper_controller_state(&stale);
        }
        finish_all_navigation(20);
        assert(wallpaper_controller_navigation_snapshot(&after));
        assert(after.qualified-before.qualified==2U);
        assert(after.task_applied-before.task_applied==2U);
        assert(after.presented-before.presented==2U);
        assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
        if(animation==3) {
            const uint32_t presented=after.presented;
            fake_lvgl_fire_captured_animation_callbacks();
            assert(wallpaper_controller_navigation_snapshot(&after));
            assert(after.presented==presented&&after.phase==WALLPAPER_NAV_HEAD_IDLE);
        }
        fixture_close();
    }
}
static void test_navigation_catalog_size_matrix_twenty_releases(void) {
    const uint8_t totals[] = {2,3,4,7}, holds[] = {1,2,3,20};
    for (size_t t=0;t<4;++t) for (uint8_t alternating=0;alternating<2;++alternating)
    for (size_t h=0;h<4;++h) {
        fixture_open(totals[t]); uint16_t model=0;
        uint16_t expected_targets[20]={0};
        int8_t expected_directions[20]={0};
        wallpaper_controller_navigation_snapshot_t before,after;
        assert(wallpaper_controller_navigation_snapshot(&before));
        for (uint32_t g=1;g<=20;++g) {
            const int8_t d = alternating && !(g&1U) ? -1 : +1;
            const uint64_t release_ms=(uint64_t)g*10U;
            if(g==holds[h]) hold_worker_finals();
            release(d,release_ms);
            model=(uint16_t)((model+totals[t]+d)%totals[t]);
            expected_targets[g-1U]=model;
            expected_directions[g-1U]=d;
            wallpaper_controller_navigation_snapshot_t cadence;
            assert(wallpaper_controller_navigation_snapshot(&cadence));
            if(!s_held_worker_valid&&
               (cadence.phase==WALLPAPER_NAV_HEAD_POSTING||
                cadence.phase==WALLPAPER_NAV_HEAD_ADMISSION||
                cadence.phase==WALLPAPER_NAV_HEAD_PROJECTION))
                finish_worker(release_ms+1U);
            if(!s_fixture_holds_finals&&fake_lvgl_active_animation_count()!=0U) {
                fake_lvgl_finish_animations(); wallpaper_finish_cache_warm();
            }
            if(g<holds[h]) {
                assert(wallpaper_controller_navigation_snapshot(&cadence));
                assert(cadence.phase==WALLPAPER_NAV_HEAD_IDLE&&cadence.fifo_count==0U);
            } else if(g==holds[h]) {
                assert(s_fixture_holds_finals&&s_held_worker_valid);
            }
        }
        release_worker_finals_in_order(); finish_all_navigation(2000);
        assert(wallpaper_controller_navigation_snapshot(&after));
        assert(s_navigation_last_message.payload.wallpaper.navigation.selection.visible_index==model);
        assert(after.task_applied-before.task_applied==20U);
        assert(s_navigation_commit_log_count==20U);
        uint16_t source=0U;
        for(uint32_t g=0U;g<20U;++g) {
            const app_ui_wallpaper_navigation_command_t *commit=
                &s_navigation_commit_log[g];
            assert(commit->source_item_id==100U+source);
            assert(commit->target_item_id==100U+expected_targets[g]);
            assert(commit->direction==expected_directions[g]);
            source=expected_targets[g];
        }
        assert(after.task_degraded==before.task_degraded);
        assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&after.fifo_count==0U);
        assert(after.input_enabled&&lv_obj_get_x(
            wallpaper_view_surface()->current_image)==0);
        fixture_close();
    }
}
static void test_navigation_capacity_thirty_three_and_rejects_thirty_four(void) {
    uint32_t previous_process_gesture_id=0U;
    bool previous_process_gesture_valid=false;
    for (uint8_t alternating=0;alternating<2;++alternating) {
        fixture_open(7); hold_worker_finals();
        wallpaper_controller_navigation_snapshot_t before;
        assert(wallpaper_controller_navigation_snapshot(&before));
        if(previous_process_gesture_valid)
            assert(before.last_gesture_id==previous_process_gesture_id);
        uint32_t previous_gesture_id=before.last_gesture_id;
        for (uint32_t g=1;g<=33;++g) {
            const int8_t direction=alternating && !(g&1U) ? -1 : +1;
            assert(release(direction,g)!=WALLPAPER_NAV_RELEASE_REJECTED_FULL);
            wallpaper_controller_navigation_snapshot_t accepted;
            assert(wallpaper_controller_navigation_snapshot(&accepted));
            assert((uint32_t)(accepted.last_gesture_id-previous_gesture_id)==1U);
            previous_gesture_id=accepted.last_gesture_id;
            if(g==1U) {
                assert(accepted.active.intent.direction==direction);
            } else {
                const uint8_t index=(uint8_t)(
                    (accepted.fifo_tail+WALLPAPER_NAVIGATION_QUEUE_CAPACITY-1U)%
                    WALLPAPER_NAVIGATION_QUEUE_CAPACITY);
                assert(accepted.fifo[index].gesture_id==accepted.last_gesture_id);
                assert(accepted.fifo[index].direction==direction);
            }
        }
        const uint8_t lane_before_reject=s_navigation_count;
        assert(release(+1, 34) == WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        wallpaper_controller_navigation_snapshot_t s;
        assert(wallpaper_controller_navigation_snapshot(&s));
        assert(s.phase != WALLPAPER_NAV_HEAD_IDLE && s.fifo_count == 32U);
        assert((uint32_t)(s.last_gesture_id-previous_gesture_id)==1U);
        assert((uint32_t)(s.last_gesture_id-before.last_gesture_id)==34U&&
               s.rejected-before.rejected==1U);
        assert(s_navigation_count==lane_before_reject);
        assert(s.presented==before.presented);
        assert(s_navigation_count<=8U);
        release_worker_finals_in_order(); finish_all_navigation(4000);
        assert(wallpaper_controller_navigation_snapshot(&s));
        assert(s.task_applied-before.task_applied==33U);
        assert(s_navigation_commit_log_count==33U);
        uint16_t model=0U;
        for(uint32_t g=1U;g<=33U;++g) {
            const int8_t direction=alternating && !(g&1U) ? -1 : +1;
            const uint16_t target=(uint16_t)((model+7U+direction)%7U);
            assert(s_navigation_commit_log[g-1U].source_item_id==100U+model);
            assert(s_navigation_commit_log[g-1U].target_item_id==100U+target);
            assert(s_navigation_commit_log[g-1U].direction==direction);
            model=target;
        }
        assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&s.fifo_count==0U);
        previous_process_gesture_id=s.last_gesture_id;
        previous_process_gesture_valid=true;
        fixture_close();
    }
}
static void run_post_attempt_case(uint8_t success_attempt,
    esp_err_t final_result,bool expect_reject) {
    fixture_open(3); wallpaper_controller_navigation_snapshot_t before,s;
    assert(wallpaper_controller_navigation_snapshot(&before));
    s_enqueue_failure=ESP_ERR_NO_MEM;
    s_enqueue_failures_remaining=expect_reject?3U:(uint8_t)(success_attempt-1U);
    (void)release(+1,10U);
    wallpaper_controller_navigation_tick(29U);
    wallpaper_controller_navigation_tick(30U);
    wallpaper_controller_navigation_tick(49U);
    wallpaper_controller_navigation_tick(50U);
    assert(wallpaper_controller_navigation_snapshot(&s));
    if(expect_reject) {
        assert(final_result==ESP_ERR_NO_MEM&&s.phase==WALLPAPER_NAV_HEAD_IDLE);
        assert(s.rejected==before.rejected+1U&&s.active_request_sequence==0U);
    } else {
        assert(s.phase==WALLPAPER_NAV_HEAD_ADMISSION&&s.active_request_sequence!=0U);
        finish_worker(51U); fake_lvgl_finish_animations();
    }
    fixture_close();
}
static void run_deadline_edge(uint64_t edge,bool receipt_before_tick) {
    const uint64_t base=10U;
    fixture_open(3); (void)release(+1,base);
    if(receipt_before_tick) {
        navigation_pump_lane_to_task(base+edge); navigation_publish_task_state();
        wallpaper_controller_navigation_tick(base+edge);
    } else {
        wallpaper_controller_navigation_tick(base+edge);
    }
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    if(edge<500U) assert(s.phase==WALLPAPER_NAV_HEAD_ADMISSION);
    else if(receipt_before_tick) assert(s.phase==WALLPAPER_NAV_HEAD_PROJECTION);
    else assert(s.phase==WALLPAPER_NAV_HEAD_UNCERTAIN);
    fixture_close();
}
static void run_status_case(app_ui_wallpaper_navigation_query_result_t result,
    wallpaper_navigation_visit_mode_t expected_mode) {
    fixture_open(3);
    const void *authoritative=fake_lvgl_image_source(
        wallpaper_view_surface()->current_image);
    (void)release(+1,10U);
    if(result==APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED)
        assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
    wallpaper_controller_navigation_tick(510U);
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.phase==WALLPAPER_NAV_HEAD_UNCERTAIN&&s.active_query_nonce!=0U);
    app_ui_msg_t answer=s_navigation_last_message; ++answer.sequence;
    app_ui_wallpaper_navigation_state_t *n=&answer.payload.wallpaper.navigation;
    n->query=(app_ui_wallpaper_navigation_query_state_t){
        .session_epoch=s.active_session_epoch,.query_nonce=s.active_query_nonce,
        .request_sequence=s.active_request_sequence,
        .requested_digest=s.active_payload_digest,
        .canonical_digest=s.active_payload_digest,.result=(uint8_t)result};
    if(result==APP_UI_WALLPAPER_NAV_QUERY_MATCH)
        n->receipt=(app_ui_wallpaper_navigation_receipt_t){
            .session_epoch=s.active_session_epoch,
            .request_sequence=s.active_request_sequence,
            .payload_digest=s.active_payload_digest,
            .result=APP_UI_WALLPAPER_NAV_ACCEPTED,.projecting=1U};
    wallpaper_controller_state(&answer);
    assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.visit_mode==expected_mode);
    if(result==APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED) {
        assert(s.phase==WALLPAPER_NAV_HEAD_IDLE);
        assert(!wallpaper_view_interaction_active());
        assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
               authoritative);
        const uint32_t presented=s.presented;
        fake_lvgl_fire_captured_animation_callbacks();
        assert(wallpaper_controller_navigation_snapshot(&s));
        assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&s.presented==presented);
        assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
               authoritative);
    }
    if(result==APP_UI_WALLPAPER_NAV_QUERY_DIGEST_CONFLICT||
       result==APP_UI_WALLPAPER_NAV_QUERY_SESSION_MISMATCH)
        assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&
               s.visit_mode==WALLPAPER_NAVIGATION_FENCED_UNCERTAIN);
    fixture_close();
}
static void run_status_exhaustion_case(void) {
    fixture_open(3); (void)release(+1,10U);
    s_enqueue_failure=ESP_ERR_NO_MEM; s_enqueue_failures_remaining=3U;
    wallpaper_controller_navigation_tick(510U);
    wallpaper_controller_navigation_tick(530U);
    wallpaper_controller_navigation_tick(550U);
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&
           s.visit_mode==WALLPAPER_NAVIGATION_FENCED_UNCERTAIN);
    fixture_close();
}
static void run_status_real_task_attempt_case(uint8_t success_attempt) {
    assert(success_attempt==2U||success_attempt==3U);
    fixture_open(3); (void)release(+1,10U);
    s_enqueue_failure=ESP_ERR_NO_MEM;
    s_enqueue_failures_remaining=(uint8_t)(success_attempt-1U);
    wallpaper_controller_navigation_tick(510U);
    wallpaper_controller_navigation_tick(530U);
    if(success_attempt==3U) wallpaper_controller_navigation_tick(550U);
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.phase==WALLPAPER_NAV_HEAD_UNCERTAIN);
    assert(s.active.status_post_attempts==success_attempt);
    assert(s_navigation_count==2U);
    assert(s_navigation_lane[(s_navigation_head+1U)%8U].type==
           APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS);
    navigation_pump_lane_to_task(560U);
    navigation_publish_task_state();
    assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.phase==WALLPAPER_NAV_HEAD_PROJECTION);
    assert(s.visit_mode==WALLPAPER_NAVIGATION_VISIT_READY);
    fixture_close();
}
static void run_second_500ms_timeout_case(void) {
    fixture_open(3); (void)release(+1,10U);
    wallpaper_controller_navigation_tick(510U);
    wallpaper_controller_navigation_tick(1010U);
    wallpaper_controller_navigation_snapshot_t s;
    assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&
           s.visit_mode==WALLPAPER_NAVIGATION_FENCED_UNCERTAIN);
    fixture_close();
}
static void run_presentation_deadline_edge(uint64_t edge,bool expect_timeout) {
    fixture_open(3); (void)release(+1,10U); finish_worker(12U);
    wallpaper_controller_navigation_snapshot_t before,s;
    assert(wallpaper_controller_navigation_snapshot(&before));
    if(expect_timeout)
        assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
    wallpaper_controller_navigation_tick(12U+edge);
    assert(wallpaper_controller_navigation_snapshot(&s));
    if(expect_timeout) {
        assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&
            s.presented==before.presented+1U);
        const uint32_t presented=s.presented;
        fake_lvgl_fire_captured_animation_callbacks();
        assert(wallpaper_controller_navigation_snapshot(&s));
        assert(s.phase==WALLPAPER_NAV_HEAD_IDLE&&s.presented==presented);
    }
    else assert(s.phase==WALLPAPER_NAV_HEAD_PRESENTATION);
    fixture_close();
}
static void run_preempt_case(wallpaper_navigation_preempt_reason_t reason,
    wallpaper_navigation_head_phase_t phase) {
    fixture_open(3);
    if(phase==WALLPAPER_NAV_HEAD_POSTING) {
        s_enqueue_failures_remaining=1U; (void)release(+1,10U);
        assert(release(-1,11U)==WALLPAPER_NAV_RELEASE_QUEUED_READY);
    } else {
        (void)release(+1,10U);
        if(phase==WALLPAPER_NAV_HEAD_PROJECTION||
           phase==WALLPAPER_NAV_HEAD_PRESENTATION) {
            navigation_pump_lane_to_task(12U); navigation_publish_task_state();
        }
        if(phase==WALLPAPER_NAV_HEAD_ADMISSION||
           phase==WALLPAPER_NAV_HEAD_PROJECTION||
           phase==WALLPAPER_NAV_HEAD_UNCERTAIN)
            assert(release(-1,11U)!=WALLPAPER_NAV_RELEASE_REJECTED_FULL);
        if(phase==WALLPAPER_NAV_HEAD_PRESENTATION) finish_worker(13U);
        if(phase==WALLPAPER_NAV_HEAD_UNCERTAIN) {
            assert(s_navigation_count==1U);
            wallpaper_controller_navigation_tick(510U);
        }
    }
    wallpaper_controller_navigation_snapshot_t before,after;
    assert(wallpaper_controller_navigation_snapshot(&before));
    assert(before.phase==phase);
    if(phase==WALLPAPER_NAV_HEAD_POSTING||
       phase==WALLPAPER_NAV_HEAD_ADMISSION||
       phase==WALLPAPER_NAV_HEAD_PROJECTION)
        assert(before.fifo_count==1U);
    else assert(before.fifo_count==0U);
    wallpaper_controller_preempt_navigation(reason);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.fifo_count==0U&&after.input_enabled==0U);
    if(phase==WALLPAPER_NAV_HEAD_POSTING)
        assert(after.phase==WALLPAPER_NAV_HEAD_IDLE&&
               after.rejected==before.rejected+before.fifo_count+1U);
    else assert(after.rejected==before.rejected+before.fifo_count);
    if(phase==WALLPAPER_NAV_HEAD_ADMISSION||phase==WALLPAPER_NAV_HEAD_PROJECTION||
       phase==WALLPAPER_NAV_HEAD_UNCERTAIN) {
        assert(after.submitted==before.submitted);
        if(reason==WALLPAPER_NAV_PREEMPT_LEAVE)
            assert(after.phase==WALLPAPER_NAV_HEAD_IDLE);
        else {
            assert(after.phase==before.phase);
            assert(after.active.presentation_terminal_seen==1U);
            assert(after.active.presentation_result==
                   (before.active.presentation_terminal_seen
                    ? before.active.presentation_result
                    : WALLPAPER_NAV_PRESENTATION_PREEMPTED));
        }
    }
    if(phase==WALLPAPER_NAV_HEAD_PRESENTATION) {
        assert(after.presented==before.presented+1U);
        assert(after.phase==WALLPAPER_NAV_HEAD_IDLE);
    }
    fixture_close();
}
static void deliver_controller_replacement(uint8_t reason,uint32_t item,
    uint16_t index,bool increment_generation) {
    app_ui_msg_t m=s_navigation_last_message; ++m.sequence;
    app_ui_wallpaper_committed_selection_t *selection=
        &m.payload.wallpaper.navigation.selection;
    if(increment_generation) ++selection->generation;
    selection->item_id=item; selection->visible_index=index; selection->reason=reason;
    m.payload.wallpaper.navigation.projection.status=APP_UI_WALLPAPER_PROJECTION_READY;
    m.payload.wallpaper.carousel.current.item.item_id=item;
    m.payload.wallpaper.carousel.current.visible_index=index;
    wallpaper_runtime_state(wallpaper_runtime_shared(),&m);
    wallpaper_controller_state(&m); s_navigation_last_message=m;
}
static void run_identity_survives_revision_case(void) {
    fixture_open(4); const uint32_t generation=
        s_navigation_last_message.payload.wallpaper.navigation.selection.generation;
    ++s_navigation_last_message.payload.wallpaper.carousel.catalog_revision;
    wallpaper_controller_state(&s_navigation_last_message);
    assert(s_navigation_last_message.payload.wallpaper.navigation.selection.generation==generation);
    fixture_close();
}
static void run_identity_survives_reorder_case(void) {
    fixture_open(4); const uint32_t generation=
        s_navigation_last_message.payload.wallpaper.navigation.selection.generation;
    deliver_controller_replacement(APP_UI_WALLPAPER_SELECTION_REORDER,100U,2U,false);
    assert(s_navigation_last_message.payload.wallpaper.navigation.selection.generation==generation);
    fixture_close();
}
static void run_reserve_replacement_case(void) {
    fixture_open(4); (void)release(+1,0U); (void)release(+1,1U);
    const uint32_t generation=s_navigation_last_message.payload.wallpaper.navigation.selection.generation;
    deliver_controller_replacement(APP_UI_WALLPAPER_SELECTION_RESERVE_EVICTION,900U,0U,true);
    wallpaper_controller_navigation_snapshot_t s; assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.fifo_count==0U&&s.anchor_item_id==900U&&
           s_navigation_last_message.payload.wallpaper.navigation.selection.generation==generation+1U);
    fixture_close();
}
static void run_factory_reset_replacement_case(void) {
    fixture_open(4); (void)release(+1,0U);
    deliver_controller_replacement(APP_UI_WALLPAPER_SELECTION_FACTORY_RESET,100U,0U,true);
    wallpaper_controller_navigation_snapshot_t s; assert(wallpaper_controller_navigation_snapshot(&s));
    assert(s.fifo_count==0U&&s.anchor_item_id==100U); fixture_close();
}
static void run_leave_begin_end_reentry_case(void) {
    fixture_open(3);
    wallpaper_controller_navigation_snapshot_t session_a;
    assert(wallpaper_controller_navigation_snapshot(&session_a));
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    assert(s_navigation_count==1U);
    assert(s_navigation_lane[s_navigation_head].type==
           APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT);
    assert(s_navigation_lane[s_navigation_head].payload.wallpaper_navigation.
           session_epoch==session_a.active_session_epoch);
    wallpaper_controller_leave();
    assert(s_navigation_count>=2U);
    wallpaper_controller_destroy(); lv_obj_delete(s_fixture_screen); s_fixture_screen=NULL;
    s_fixture_screen=lv_obj_create(NULL); build_and_enter_wallpaper_controller(s_fixture_screen);
    wallpaper_navigation_session_closer_tick(++s_navigation_now_ms);
    bool saw_commit=false,saw_end_after_commit=false,saw_begin_after_end=false;
    for(uint8_t i=0;i<s_navigation_count;++i) {
        const app_ui_command_t *command=
            &s_navigation_lane[(s_navigation_head+i)%8U];
        const app_ui_command_type_t type=command->type;
        if(type==APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT&&
           command->payload.wallpaper_navigation.session_epoch==
               session_a.active_session_epoch) saw_commit=true;
        if(type==APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END&&saw_commit)
            saw_end_after_commit=true;
        if(type==APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN&&
           saw_end_after_commit) saw_begin_after_end=true;
    }
    assert(saw_commit&&saw_end_after_commit&&saw_begin_after_end);
    fixture_close();
}
static void run_late_old_session_callback_case(void) {
    fixture_open(3); const app_ui_msg_t old=s_navigation_last_message;
    wallpaper_controller_leave(); wallpaper_controller_destroy();
    lv_obj_delete(s_fixture_screen); s_fixture_screen=lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(s_fixture_screen);
    wallpaper_navigation_session_closer_tick(++s_navigation_now_ms);
    navigation_pump_lane_to_task(++s_navigation_now_ms); navigation_publish_task_state();
    wallpaper_controller_navigation_snapshot_t before,after;
    assert(wallpaper_controller_navigation_snapshot(&before));
    wallpaper_controller_state(&old);
    assert(wallpaper_controller_navigation_snapshot(&after));
    assert(after.active_session_epoch==before.active_session_epoch&&
           after.task_applied==before.task_applied);
    fixture_close();
}
static void test_navigation_deadline_and_uncertainty_matrix(void) {
    run_post_attempt_case(1, ESP_OK, false); run_post_attempt_case(2, ESP_OK, false);
    run_post_attempt_case(3, ESP_OK, false); run_post_attempt_case(3, ESP_ERR_NO_MEM, true);
    run_deadline_edge(499, false); run_deadline_edge(500, true);
    run_deadline_edge(500, false);
    run_status_case(APP_UI_WALLPAPER_NAV_QUERY_MATCH, WALLPAPER_NAVIGATION_VISIT_READY);
    run_status_case(APP_UI_WALLPAPER_NAV_QUERY_NOT_HANDLED, WALLPAPER_NAVIGATION_VISIT_READY);
    run_status_case(APP_UI_WALLPAPER_NAV_QUERY_DIGEST_CONFLICT, WALLPAPER_NAVIGATION_FENCED_UNCERTAIN);
    run_status_case(APP_UI_WALLPAPER_NAV_QUERY_SESSION_MISMATCH, WALLPAPER_NAVIGATION_FENCED_UNCERTAIN);
    run_status_real_task_attempt_case(2U);
    run_status_real_task_attempt_case(3U);
    run_status_exhaustion_case(); run_second_500ms_timeout_case();
    run_presentation_deadline_edge(499, false); run_presentation_deadline_edge(500, true);
}
static void test_navigation_preemption_invalidation_and_reentry_matrix(void) {
    const wallpaper_navigation_preempt_reason_t p[] = {
        WALLPAPER_NAV_PREEMPT_SETTINGS, WALLPAPER_NAV_PREEMPT_REBIND_MODAL,
        WALLPAPER_NAV_PREEMPT_DELETE, WALLPAPER_NAV_PREEMPT_LEAVE };
    for (size_t i=0;i<4;++i) for (int phase=WALLPAPER_NAV_HEAD_POSTING;
         phase<=WALLPAPER_NAV_HEAD_UNCERTAIN;++phase)
        run_preempt_case(p[i], (wallpaper_navigation_head_phase_t)phase);
    run_identity_survives_revision_case(); run_identity_survives_reorder_case();
    run_reserve_replacement_case(); run_factory_reset_replacement_case();
    run_leave_begin_end_reentry_case(); run_late_old_session_callback_case();
}

static void run_task4_navigation_production_model(void) {
    test_navigation_new_visit_build_reclaims_commit();
    test_navigation_one_item_and_load_failure_rebound();
    test_navigation_rebind_settlement_retry_lifecycle();
    test_navigation_rebind_destroy_only_retry_lifecycle();
    test_navigation_rapid_preview_chain_matches_commit_targets();
    test_navigation_presentation_replacement_precedes_matching_receipt();
    test_navigation_synchronous_post_failure_rolls_back_release();
    test_navigation_retry_exhaustion_rolls_back_active_settle();
    test_navigation_deferred_descriptor_preserves_commit_direction();
    test_navigation_external_replacement_invalidates_idle_fifo_and_stale_release();
    test_navigation_deferred_preview_marks_local_anchor_unresolved();
    test_navigation_modal_preempt_keeps_visual_and_anchor_coherent();
    test_navigation_rebind_promotes_committed_settle_and_next_preview();
    test_navigation_replacement_retires_post_retry_before_receipt();
    test_navigation_replacement_retires_uncertain_status_before_receipt();
    test_navigation_queue_deadline_uses_controller_64_bit_clock();
    test_navigation_queued_ready_cache_expiry_rolls_back_cover();
    test_navigation_two_contact_topological_orders();
    test_navigation_catalog_size_matrix_twenty_releases();
    test_navigation_capacity_thirty_three_and_rejects_thirty_four();
    test_navigation_deadline_and_uncertainty_matrix();
    test_navigation_preemption_invalidation_and_reentry_matrix();
}

static int run_navigation_trace_capture_fixture(const char *mode) {
    wallpaper_navigation_session_closer_init();
    fixture_open(4);
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    if(strcmp(mode,"animation-first")==0) {
        fake_lvgl_finish_animations();
        wallpaper_controller_navigation_snapshot_t early;
        assert(wallpaper_controller_navigation_snapshot(&early));
        assert(early.phase==WALLPAPER_NAV_HEAD_ADMISSION&&
               early.active.presentation_terminal_seen==1U);
        finish_worker(12U);
    } else if(strcmp(mode,"worker-first")==0) {
        finish_worker(12U);
        fake_lvgl_finish_animations();
    } else if(strcmp(mode,"later-local-reject")==0) {
        fake_lvgl_finish_animations();
        wallpaper_controller_navigation_snapshot_t active;
        assert(wallpaper_controller_navigation_snapshot(&active));
        deliver_matching_replacement(
            &active,APP_UI_WALLPAPER_SELECTION_FACTORY_RESET,100U,0U);
        s_navigation_head=s_navigation_count=0U;
    } else {
        assert(!"unknown trace capture mode");
    }
    wallpaper_controller_navigation_snapshot_t final;
    assert(wallpaper_controller_navigation_snapshot(&final));
    assert(final.phase==WALLPAPER_NAV_HEAD_IDLE&&final.fifo_count==0U);
    if(strcmp(mode,"later-local-reject")==0)
        assert(final.task_applied==0U&&final.presented==0U&&final.rejected==1U);
    else assert(final.task_applied==1U&&final.presented==1U);
    fixture_close();
    return 0;
}

typedef enum {
    TASK4_LEGACY_TEST_ENABLED=0,
    TASK4_LEGACY_TEST_MIGRATED,
    TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,
} task4_legacy_test_disposition_kind_t;
typedef struct {
    const char *test_name;
    task4_legacy_test_disposition_kind_t disposition;
    const char *legacy_test;
    const char *evidence;
} task4_legacy_test_disposition_t;

static const task4_legacy_test_disposition_t s_task4_legacy_dispositions[]
    __attribute__((unused)) = {
    {"rebind closes admitted delete reveal",TASK4_LEGACY_TEST_MIGRATED,"test_rebind_modal_closes_admitted_delete_reveal","test_navigation_preemption_invalidation_and_reentry_matrix"},
    {"rebind closes authoritative delete",TASK4_LEGACY_TEST_MIGRATED,"test_rebind_modal_closes_authoritatively_open_delete","test_navigation_preemption_invalidation_and_reentry_matrix"},
    {"rebind reverse reveal",TASK4_LEGACY_TEST_MIGRATED,"test_rebind_modal_closes_admitted_reveal_after_reverse_drag","test_navigation_preemption_invalidation_and_reentry_matrix"},
    {"rebind cancel retry idle",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_rebind_move_cancel_retries_then_waits_for_idle","APP_UI_CMD_WALLPAPER_SELECT"},
    {"rebind select retry",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_rebind_move_retry_preserves_select_posted","APP_UI_CMD_WALLPAPER_SELECT"},
    {"rebind authoritative idle",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_rebind_move_retry_accepts_authoritative_idle","APP_UI_CMD_WALLPAPER_SELECT"},
    {"rebind delete close retry",TASK4_LEGACY_TEST_MIGRATED,"test_rebind_delete_close_retries_and_rejects_late_revealed","test_navigation_preemption_invalidation_and_reentry_matrix"},
    {"rebind move exhaustion",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_rebind_move_cancel_retry_exhaustion_aborts_request","APP_UI_CMD_WALLPAPER_SELECT"},
    {"rebind close exhaustion",TASK4_LEGACY_TEST_MIGRATED,"test_rebind_delete_close_retry_exhaustion_aborts_request","test_navigation_preemption_invalidation_and_reentry_matrix"},
    {"rebind stale settlement timer",TASK4_LEGACY_TEST_MIGRATED,"test_rebind_settlement_retry_lifecycle_rejects_late_timer","test_navigation_rebind_destroy_only_retry_lifecycle"},
    {"cached event chain",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_real_horizontal_cached_event_chain","APP_UI_CMD_WALLPAPER_NEXT_PAGE"},
    {"cached drag loader",TASK4_LEGACY_TEST_MIGRATED,"test_wallpaper_cached_drag_has_no_loader_calls","test_navigation_rapid_preview_chain_matches_commit_targets"},
    {"cancel then gesture",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_real_horizontal_cancel_and_new_gesture","APP_UI_CMD_WALLPAPER_NEXT_PAGE"},
    {"one item rebound",TASK4_LEGACY_TEST_MIGRATED,"test_wallpaper_real_one_item_and_load_failure_rebound","test_navigation_one_item_and_load_failure_rebound"},
    {"ready neighbor admission",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_horizontal_requires_ready_admitted_neighbor","APP_UI_CMD_WALLPAPER_NEXT_PAGE"},
    {"authoritative mismatch",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_authoritative_mismatch_rebounds_fail_closed","APP_UI_CMD_WALLPAPER_NEXT_PAGE"},
    {"ready mismatch rebind",TASK4_LEGACY_TEST_MIGRATED,"test_wallpaper_ready_authoritative_mismatch_rebinds_from_cache","test_navigation_queued_ready_cache_expiry_rolls_back_cover"},
    {"uncached identity",TASK4_LEGACY_TEST_MIGRATED,"test_wallpaper_uncached_authoritative_identity_fails_closed","test_navigation_queued_ready_cache_expiry_rolls_back_cover"},
    {"cached reverse loader",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_cached_reverse_gesture_has_no_loader_calls","APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE"},
    {"commit target until select",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_commit_keeps_target_visible_until_select_ack","APP_UI_CMD_WALLPAPER_SELECT"},
    {"interaction cache fence",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_interaction_fence_defers_latest_cache_state","APP_UI_CMD_WALLPAPER_SELECT"},
    {"interaction delete fence",TASK4_LEGACY_TEST_MIGRATED,"test_wallpaper_interaction_fence_preserves_delete_ack","test_wallpaper_delete_second_tap_only_and_busy_suppression"},
    {"delete waits settle",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_delete_pending_waits_for_real_settle","APP_UI_CMD_WALLPAPER_SELECT"},
    {"new visit swipe",TASK4_LEGACY_TEST_MIGRATED,"test_new_visit_build_reclaims_swipe","test_navigation_new_visit_build_reclaims_commit"},
    {"cancel post retry",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_cancel_post_failure_retries_before_move_ack","APP_UI_CMD_WALLPAPER_SELECT"},
    {"cancel ordering",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_cancel_is_queued_before_task_snapshot","APP_UI_CMD_WALLPAPER_NEXT_PAGE"},
    {"commit snapshot wait",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_commit_waits_for_task_snapshot","APP_UI_CMD_WALLPAPER_SELECT"},
    {"ack timeout",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_ack_timeout_rebounds_silent_transition","APP_UI_CMD_WALLPAPER_SELECT"},
    {"ack lifecycle",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_ack_timer_lifecycle_is_idempotent","APP_UI_CMD_WALLPAPER_SELECT"},
    {"direction reversal",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_real_direction_reversal_rebounds","APP_UI_CMD_WALLPAPER_NEXT_PAGE"},
    {"task reversal fence",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_task_runtime_direction_reversal_fence","APP_UI_CMD_WALLPAPER_NEXT_PAGE"},
    {"task repeated swipes",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_task_runtime_repeated_swipes_reopen","APP_UI_CMD_WALLPAPER_NEXT_PAGE"},
    {"press during settle",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_task_runtime_press_during_commit_settle_reopens","APP_UI_CMD_WALLPAPER_NEXT_PAGE"},
    {"vertical delete precedence",TASK4_LEGACY_TEST_TASK5_POSITIVE_DEPENDENCY,"test_wallpaper_real_vertical_delete_and_pending_precedence","APP_UI_CMD_WALLPAPER_NEXT_PAGE"},
    {"trailing click reveal",TASK4_LEGACY_TEST_MIGRATED,"test_wallpaper_drag_trailing_click_preserves_reveal","test_wallpaper_delete_second_tap_only_and_busy_suppression"},
    {"initial full cache",TASK4_LEGACY_TEST_ENABLED,"test_wallpaper_carousel_initial_full_cache","test_wallpaper_carousel_initial_full_cache"},
    {"legacy gesture threshold",TASK4_LEGACY_TEST_MIGRATED,"test_wallpaper_legacy_gesture_cannot_bypass_thresholds","test_wallpaper_view_navigation_matrix"},
    {"neighbor complete cancel",TASK4_LEGACY_TEST_MIGRATED,"test_wallpaper_carousel_neighbor_complete_and_cancel","test_navigation_rapid_preview_chain_matches_commit_targets"},
    {"repeated wrap bounded",TASK4_LEGACY_TEST_MIGRATED,"test_wallpaper_carousel_repeated_wrap_stays_bounded","test_navigation_catalog_size_matrix_twenty_releases"},
    {"release fresh visit balance",TASK4_LEGACY_TEST_ENABLED,"test_carousel_release_and_fresh_visit_are_balanced","test_carousel_release_and_fresh_visit_are_balanced"},
    {"deferred fallback delete",TASK4_LEGACY_TEST_ENABLED,"test_wallpaper_deferred_failed_selection_deletes_visible_fallback","test_wallpaper_deferred_failed_selection_deletes_visible_fallback"},
};

int main(void)
{
    const char *trace_capture_mode=getenv("EEBADGE_NAV_TRACE_CAPTURE_ONLY");
    if(trace_capture_mode!=NULL)
        return run_navigation_trace_capture_fixture(trace_capture_mode);
    wallpaper_navigation_session_closer_init();
    run_task4_navigation_production_model();
#if 0 /* Page-window/delete controller cases are superseded by v11 tests. */
    test_wallpaper_controller_rejects_cross_window_snapshots();
    test_wallpaper_delete_reveal_post_failure_rebounds();
    test_wallpaper_delete_reveal_admitted_drop_times_out();
    test_wallpaper_delete_reveal_authoritative_acknowledges();
    test_wallpaper_delete_close_retry_admits_and_waits_for_closed();
    test_wallpaper_delete_close_retry_exhaustion_stays_fail_closed();
    test_wallpaper_delete_close_barrier_requires_strict_newer_closed();
    test_wallpaper_delete_close_retry_lifecycle_cleanup();
    test_wallpaper_delete_drop_close_barrier_allows_next_generation();
    test_wallpaper_delete_ack_new_gesture_suppresses_late_success();
    test_wallpaper_delete_ack_before_release_cancels_authoritative_open();
    test_wallpaper_delete_ack_lifecycle_cleanup_is_idempotent();
    test_wallpaper_delete_reveal_transferring_rejects();
#endif
    test_wallpaper_drag_direction_lock();
    test_wallpaper_non_top_down_owns_delete();
    test_rebind_modal_settles_admitted_horizontal_move();
    test_wallpaper_carousel_initial_full_cache();
    test_carousel_release_and_fresh_visit_are_balanced();
    test_wallpaper_deferred_failed_selection_deletes_visible_fallback();
    test_wallpaper_three_slot_cache_yields_between_images();
    test_management_warm_waits_for_home_transition_destroy();
    test_wallpaper_animation_gallery_uses_cover_without_player();
    test_wallpaper_animation_preview_waits_for_matching_permission();
    test_wallpaper_leave_never_keeps_radio_stop_timer();
    test_settings_round_trip_preserves_pending_wallpaper_move();
    test_wallpaper_animation_native_frame_retirement_is_exactly_once();
    test_wallpaper_animation_stopped_borrow_releases_before_destroy();
    test_failed_build_after_preview_has_no_runtime_access();
    test_wallpaper_animation_retire_timer_has_single_owner();
    test_wallpaper_animation_rejects_unaccepted_frame_tokens();
    test_wallpaper_animation_five_preview_cycles_balance_tokens();
    test_wallpaper_animation_start_failure_restores_cover();
    test_wallpaper_animation_stop_post_retries_after_queue_full();
    test_wallpaper_animation_terminal_failures_restore_cover();
    test_wallpaper_animation_preview_uses_monotonic_clock_and_closes_once();
    test_wallpaper_animation_ignores_stale_denied_permission();
    test_wallpaper_full_cache_warms_before_input();
    test_wallpaper_cache_accepts_hidden_builtin_custom_only_set();
    test_wallpaper_cache_rejects_invalid_identity_sets();
    test_wallpaper_cache_reuses_and_loads_only_added_item();
    test_wallpaper_cache_delete_retains_selected_survivor();
    test_wallpaper_cache_destroy_cancels_warmup_and_reentry_reloads();
    test_leave_rejects_state_until_fresh_visit();
    test_leave_requires_fresh_build_and_enter();
    test_destroy_deinits_and_rejects_all_late_state();
    test_direct_exit_reentry_requires_fresh_build_and_enter();
    test_wallpaper_view_navigation_matrix();
    test_failed_queued_presentation_retires_identity();
    test_navigation_tuple_replay_and_uint32_wrap_are_fenced();
    test_navigation_callback_compares_each_tuple_field();
    test_terminal_callback_reentry_preserves_new_presentation();
    test_deferred_fifo_order_after_recenter_interruption();
    test_deferred_fifo_order_after_recenter_completion();
    test_wallpaper_layout_contract_is_round_safe();
    test_wallpaper_delete_second_tap_only_and_busy_suppression();
    test_wallpaper_empty_compiled_swipe_and_hold_routes();
    test_wallpaper_status_progress_error_and_direct_exit();
    test_wallpaper_missing_custom_has_bounded_local_error();
    test_wallpaper_failed_selected_falls_forward_to_ready();
    test_wallpaper_all_visible_failures_render_empty();
    test_wallpaper_selected_outside_cache_is_explicit_error();
    test_management_destroy_without_build_is_idempotent();
    test_failed_build_allows_fresh_visit_only();
    test_wallpaper_visit_is_deferred_and_retries_catalog_three_times();
    test_wallpaper_catalog_exhaustion_keeps_shell_inert();
    test_catalog_timer_create_failure_is_terminal_for_visit();
    test_wallpaper_old_catalog_callback_cannot_mutate_new_visit();
    test_catalog_retry_identity_is_not_reused_by_third_visit();
    test_catalog_visit_token_wrap_rejects_old_callback();
    test_catalog_first_success_has_no_duplicate_after_back();
    test_failed_build_posts_nothing_and_reentry_is_fresh();
    test_old_destroy_cannot_release_successor_visit();
    test_pomodoro_controller_owns_one_stable_view();
    test_pomodoro_hold_and_settings_regression_matrix();
    test_pomodoro_destroy_has_no_deferred_view_access();
    test_pomodoro_repeated_build_replaces_owned_view();
    test_pomodoro_outer_face_failure_is_retryable();
    test_pomodoro_inner_view_failure_is_retryable();
    test_codex_bindings_and_gesture_do_not_accumulate();
    test_codex_empty_stack_falls_back_once();
    test_weather_partial_overlay_failure_retries_cleanly();
    test_weather_hold_updates_are_in_place();
#if 0 /* Covered by Task 7 catalog/domain focused tests. */
    test_wallpaper_delete_reserves_two_result_slots();
    test_wallpaper_terminal_transfer_reopens_delete();
    test_wallpaper_delete_business_serialization();
    test_wallpaper_delete_confirmation_requires_committed_focus();
    test_wallpaper_delete_failure_refresh_falls_back_first();
    test_wallpaper_carousel_cross_window_commits_focus_atomically();
    test_wallpaper_delete_gate_freezes_predelete_focus();
    test_wallpaper_delete_uses_predelete_index_and_blocks_conflicts();
    test_wallpaper_delete_last_waits_for_previous_item_window();
    test_wallpaper_close_waits_for_authoritative_delete_refresh();
    test_wallpaper_transfer_owner_wins_delete_confirmation();
    test_wallpaper_delete_owner_wins_transfer_acquisition();
    test_wallpaper_transfer_release_allows_delete_owner();
    test_wallpaper_delete_release_allows_transfer_owner();
    test_wallpaper_delete_owner_rejects_lifecycle_reservation();
    test_wallpaper_lifecycle_reservation_blocks_delete();
    test_wallpaper_lifecycle_promotion_survives_transfer_release();
    test_wallpaper_lifecycle_rollback_restores_idle_owner();
    test_wallpaper_lifecycle_rollback_restores_transfer_owner();
    test_wallpaper_closed_lifecycle_admission_rolls_back_open_session();
    test_wallpaper_stopped_lifecycle_blocks_io_until_restart_release();
#endif
    assert(s_wallpaper_observed_peak_live_images <= 3U);
    assert(s_wallpaper_successful_allocations ==
           s_wallpaper_successful_frees);
    printf(
        "EEBADGE_APP_INTERACTION_BINDINGS_OK apps=4 "
        "wallpaper_peak=%u wallpaper_alloc=%u "
        "wallpaper_free=%u gesture=12px/220ms\n",
        (unsigned)s_wallpaper_observed_peak_live_images,
        (unsigned)s_wallpaper_successful_allocations,
        (unsigned)s_wallpaper_successful_frees);
    return 0;
}

#endif
