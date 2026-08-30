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

#else

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_bridge.h"
#include "bsp_wallpaper_image.h"
#include "eebadge/wallpaper_animation_player.h"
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
    APP_UI_CMD_WALLPAPER_CORRUPT == 24,
    "Corrupt wallpaper command must use the frozen pointer-free value");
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
_Static_assert(sizeof(wallpaper_state_t) == 440U,
               "Wallpaper domain carousel ABI must remain value-only");
_Static_assert(offsetof(wallpaper_state_t, navigation) == 320U,
               "Wallpaper navigation state must append to the domain ABI");
_Static_assert(offsetof(wallpaper_state_t, page) == 0U,
               "Wallpaper domain page offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, carousel) == 4U,
               "Wallpaper domain carousel offset must remain stable");
_Static_assert(
    offsetof(wallpaper_state_t, delete_visible_index) == 280U,
    "Wallpaper domain delete index offset must remain stable");
_Static_assert(
    offsetof(wallpaper_state_t, transfer_received_bytes) == 284U,
    "Wallpaper domain transfer offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, custom_capacity) == 292U,
               "Wallpaper domain capacity offset must remain stable");
_Static_assert(offsetof(wallpaper_state_t, hold_elapsed_ms) == 308U,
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
struct wallpaper_animation_player {
    bool stopped;
    bool destroy_requested;
    bool freed;
};
static struct wallpaper_animation_player s_animation_player;
static size_t s_wallpaper_animation_start_count;
static size_t s_wallpaper_animation_release_frame_count;
static bool s_wallpaper_animation_frame_ready;
static uint32_t s_wallpaper_animation_frame_sequence;
static uint8_t s_wallpaper_animation_frame_slot;
static uint8_t s_wallpaper_animation_frame_pixels[2];
static uint32_t s_wallpaper_animation_generation;
static uint32_t s_wallpaper_animation_frame_generation;
static bool s_wallpaper_animation_frame_pixels_null;
static size_t s_wallpaper_animation_borrows;
static bool s_wallpaper_animation_start_fails;
static wallpaper_animation_failure_t s_wallpaper_animation_start_failure;
static wallpaper_animation_failure_t s_wallpaper_animation_cover_failure;
static bool s_wallpaper_animation_stopped_observable;
typedef enum {
    WALLPAPER_TERMINAL_NONE = 0,
    WALLPAPER_TERMINAL_READ,
    WALLPAPER_TERMINAL_CRC,
    WALLPAPER_TERMINAL_FORMAT,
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

esp_err_t wallpaper_animation_cover_load(
    const char *blob_key, wallpaper_animation_cover_t *cover,
    wallpaper_animation_failure_t *failure)
{
    ++s_wallpaper_animation_cover_load_count;
    if (failure != NULL) {
        *failure = WALLPAPER_ANIMATION_FAILURE_NONE;
    }
    if (s_wallpaper_animation_cover_failure !=
        WALLPAPER_ANIMATION_FAILURE_NONE) {
        if (failure != NULL) {
            *failure = s_wallpaper_animation_cover_failure;
        }
        return ESP_FAIL;
    }
    bsp_wallpaper_image_t image = {0};
    const esp_err_t result = bsp_wallpaper_image_load_rgb565(
        blob_key, &image);
    if (result == ESP_OK) {
        cover->pixels = image.pixels;
        cover->bytes = image.bytes;
    } else if (failure != NULL) {
        *failure = WALLPAPER_ANIMATION_FAILURE_READ;
    }
    return result;
}

void wallpaper_animation_cover_release(wallpaper_animation_cover_t *cover)
{
    if (cover == NULL) {
        return;
    }
    bsp_wallpaper_image_t image = {
        .pixels = cover->pixels,
        .bytes = cover->bytes,
    };
    bsp_wallpaper_image_release(&image);
    memset(cover, 0, sizeof(*cover));
}

esp_err_t wallpaper_animation_player_start(
    const char *blob_key, uint32_t generation,
    wallpaper_animation_player_t **player,
    wallpaper_animation_failure_t *failure)
{
    assert(blob_key != NULL);
    assert(generation != 0U);
    assert(player != NULL);
    ++s_wallpaper_animation_start_count;
    if (failure != NULL) {
        *failure = WALLPAPER_ANIMATION_FAILURE_NONE;
    }
    if (s_wallpaper_animation_start_fails) {
        if (failure != NULL) {
            *failure = s_wallpaper_animation_start_failure;
        }
        *player = NULL;
        return ESP_FAIL;
    }
    s_animation_player = (struct wallpaper_animation_player){0};
    s_wallpaper_animation_generation = generation;
    *player = &s_animation_player;
    return ESP_OK;
}

bool wallpaper_animation_player_poll(
    wallpaper_animation_player_t *player, uint64_t now_us,
    wallpaper_animation_player_frame_t *frame)
{
    assert(player == &s_animation_player);
    assert(!s_animation_player.freed);
    s_wallpaper_animation_last_poll_us = now_us;
    if (!s_wallpaper_animation_frame_ready || frame == NULL ||
        now_us < s_wallpaper_animation_next_due_us) {
        return false;
    }
    *frame = (wallpaper_animation_player_frame_t){
        .pixels = s_wallpaper_animation_frame_pixels_null
                      ? NULL
                      : &s_wallpaper_animation_frame_pixels[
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

void wallpaper_animation_player_release(
    wallpaper_animation_player_t *player,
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

void wallpaper_animation_player_request_stop(
    wallpaper_animation_player_t *player)
{
    assert(player == &s_animation_player);
    s_animation_player.stopped = true;
}

bool wallpaper_animation_player_take_stopped(
    wallpaper_animation_player_t *player,
    wallpaper_animation_player_diagnostics_t *diagnostics)
{
    assert(player == &s_animation_player);
    if (diagnostics != NULL) {
        *diagnostics = (wallpaper_animation_player_diagnostics_t){0};
        if (s_wallpaper_animation_terminal_failure ==
            WALLPAPER_TERMINAL_READ) {
            diagnostics->read_failures = 1U;
        } else if (s_wallpaper_animation_terminal_failure ==
                   WALLPAPER_TERMINAL_CRC) {
            diagnostics->crc_failures = 1U;
        } else if (s_wallpaper_animation_terminal_failure ==
                   WALLPAPER_TERMINAL_FORMAT) {
            diagnostics->format_failures = 1U;
        }
    }
    return s_animation_player.stopped &&
           s_wallpaper_animation_stopped_observable;
}

void wallpaper_animation_player_destroy(
    wallpaper_animation_player_t *player)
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
    s_wallpaper_animation_frame_pixels_null = false;
    s_wallpaper_animation_borrows = 0U;
    s_wallpaper_animation_start_fails = false;
    s_wallpaper_animation_start_failure =
        WALLPAPER_ANIMATION_FAILURE_NONE;
    s_wallpaper_animation_cover_failure =
        WALLPAPER_ANIMATION_FAILURE_NONE;
    s_wallpaper_animation_stopped_observable = true;
    s_wallpaper_animation_terminal_failure = WALLPAPER_TERMINAL_NONE;
    s_wallpaper_animation_now_us = 0U;
    s_wallpaper_animation_next_due_us = 0U;
    s_wallpaper_animation_last_poll_us = 0U;
    s_animation_player = (struct wallpaper_animation_player){0};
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
    message.payload.wallpaper.navigation.projection =
        (app_ui_wallpaper_projection_state_t){
            .generation = 1U,
            .catalog_revision = 1U,
            .current_item_id = selected_item_id,
            .current_visible_index = focused_index,
            .status = APP_UI_WALLPAPER_PROJECTION_READY,
        };
    if (total_count == 0U) {
        carousel->selected_visible_index = UINT16_MAX;
        message.payload.wallpaper.navigation.projection.current_visible_index =
            UINT16_MAX;
        return message;
    }
    focused_index = (uint16_t)(focused_index % total_count);
    carousel->total_count = total_count;
    carousel->selected_item_id = selected_item_id;
    carousel->selected_visible_index = focused_index;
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
    assert(s_navigation_commit_log_count == 0U);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_DELETE_REVEAL] == 0U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    lv_obj_delete(screen);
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
    const lv_image_dsc_t *first_raw =
        fake_lvgl_image_source(wallpaper_frame_visual(target));
    assert(first_raw != NULL);
    assert(first_raw->header.magic == LV_IMAGE_HEADER_MAGIC);
    assert(first_raw->header.cf == LV_COLOR_FORMAT_RGB565);
    assert(first_raw->header.w == 466U && first_raw->header.h == 466U);
    assert(first_raw->header.stride == 932U);
    assert(first_raw->data_size == 434312U);
    assert(first_raw->data == &s_wallpaper_animation_frame_pixels[1]);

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
    assert(s_wallpaper_animation_release_frame_count == 0U);
    assert(s_wallpaper_animation_borrows == 1U);
    assert(wallpaper_runtime_preview_snapshot(runtime, &preview));
    assert(preview.outstanding_frames == 1U);
    fake_lvgl_complete_draw(wallpaper_frame_visual(target));
    assert(s_wallpaper_animation_release_frame_count == 0U);
    assert(s_wallpaper_animation_borrows == 1U);

    s_wallpaper_animation_frame_sequence = 2U;
    s_wallpaper_animation_frame_slot = 1U;
    s_wallpaper_animation_frame_ready = true;
    s_wallpaper_animation_now_us = 1000U;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_frame_ready);
    assert(s_wallpaper_animation_borrows == 1U);
    assert(wallpaper_runtime_preview_snapshot(runtime, &preview));
    assert(preview.outstanding_frames == 1U);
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
    assert(!s_wallpaper_animation_frame_ready);
    assert(s_wallpaper_animation_borrows == 1U);
    assert(s_wallpaper_animation_release_frame_count == 1U);
    assert(wallpaper_runtime_preview_snapshot(runtime, &preview));
    assert(preview.outstanding_frames == 1U);
    const lv_image_dsc_t *second_raw =
        fake_lvgl_image_source(wallpaper_frame_visual(target));
    assert(second_raw != NULL);
    assert(second_raw->data == &s_wallpaper_animation_frame_pixels[0]);
    fake_lvgl_fire_timers();
    assert(wallpaper_runtime_preview_snapshot(
        runtime, &preview));
    assert(preview.outstanding_frames == 1U);
    assert(s_wallpaper_animation_release_frame_count == 1U);
    assert(s_wallpaper_animation_borrows == 1U);
    fake_lvgl_complete_draw(wallpaper_frame_visual(target));
    assert(s_wallpaper_animation_release_frame_count == 1U);
    assert(s_wallpaper_animation_borrows == 1U);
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
    assert(fake_lvgl_timer_delete_count() == deletes + 1U);
    wallpaper_controller_leave();
    wallpaper_controller_destroy();
    assert(fake_lvgl_timer_delete_count() == deletes + 1U);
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
    s_wallpaper_animation_frame_pixels_null = true;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_release_frame_count == 2U);
    assert(s_wallpaper_animation_borrows == 0U);

    lv_obj_t *const retired_current = wallpaper_current_visual(target);
    wallpaper_view_stop();
    s_wallpaper_animation_now_us = 2000U;
    s_wallpaper_animation_frame_sequence = 3U;
    s_wallpaper_animation_frame_slot = 2U;
    s_wallpaper_animation_frame_pixels_null = false;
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


static void test_wallpaper_animation_cover_failures_use_builtin_fallback(void)
{
    const wallpaper_animation_failure_t failures[] = {
        WALLPAPER_ANIMATION_FAILURE_READ,
        WALLPAPER_ANIMATION_FAILURE_CRC,
        WALLPAPER_ANIMATION_FAILURE_FORMAT,
    };
    for (size_t failure_index = 0U;
         failure_index < sizeof(failures) / sizeof(failures[0]);
         ++failure_index) {
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_wallpaper_animation_cover_failure = failures[failure_index];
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
    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) ==
           &wallpaper_asset_eepaki);
    const uint32_t corrupt_commands =
        failures[failure_index] == WALLPAPER_ANIMATION_FAILURE_READ
            ? 0U : 1U;
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_CORRUPT] ==
           corrupt_commands);
    assert(s_wallpaper_animation_start_count == 0U);
    wallpaper_controller_destroy();
    }
}

static void test_wallpaper_animation_start_failures_use_builtin_fallback(void)
{
    const wallpaper_animation_failure_t failures[] = {
        WALLPAPER_ANIMATION_FAILURE_READ,
        WALLPAPER_ANIMATION_FAILURE_CRC,
        WALLPAPER_ANIMATION_FAILURE_FORMAT,
    };
    for (size_t failure_index = 0U;
         failure_index < sizeof(failures) / sizeof(failures[0]);
         ++failure_index) {
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_wallpaper_animation_start_fails = true;
    s_wallpaper_animation_start_failure = failures[failure_index];
    lv_obj_t *screen = lv_obj_create(NULL);
    build_and_enter_wallpaper_controller(screen);
    app_ui_msg_t state = wallpaper_full_cache_message(20U, 1U);
    state.sequence = 60U + failure_index;
    state.payload.wallpaper.carousel.selected_visible_index = 1U;
    (*wallpaper_test_item_at(&state, 1U)).media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_controller_state(&state);
    wallpaper_finish_cache_warm();
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *target = wallpaper_target(face);
    const void *cover =
        fake_lvgl_image_source(wallpaper_current_visual(target));
    assert(cover != NULL && cover != &wallpaper_asset_eepaki);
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
               wallpaper_current_visual(target)) ==
           &wallpaper_asset_eepaki);
    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) != cover);
    const uint32_t corrupt_commands =
        failures[failure_index] == WALLPAPER_ANIMATION_FAILURE_READ
            ? 0U : 1U;
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_CORRUPT] ==
           corrupt_commands);
    assert(strcmp(
               fake_lvgl_label_text(fake_lvgl_child_at(face, 3U)),
               "Animation unavailable") == 0);
    wallpaper_controller_destroy();
    assert(s_wallpaper_animation_borrows == 0U);
    }
}

static void test_wallpaper_animation_terminal_failures_use_builtin_fallback(void)
{
    for (wallpaper_terminal_failure_t failure = WALLPAPER_TERMINAL_READ;
         failure <= WALLPAPER_TERMINAL_FORMAT; ++failure) {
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
    const uint32_t corrupt_commands =
        failure == WALLPAPER_TERMINAL_READ ? 0U : 1U;
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_CORRUPT] ==
           corrupt_commands);
    if (corrupt_commands != 0U) {
        bool saw_item = false;
        for (size_t index = 0U; index < s_command_log_count; ++index) {
            if (s_command_log[index].type ==
                    APP_UI_CMD_WALLPAPER_CORRUPT) {
                assert(s_command_log[index].payload.wallpaper_item.item_id ==
                       20U);
                saw_item = true;
            }
        }
        assert(saw_item);
    }
    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) ==
           &wallpaper_asset_eepaki);
    assert(fake_lvgl_image_source(
               wallpaper_current_visual(target)) != cover);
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
    assert(first != NULL);
    assert(((const lv_image_dsc_t *)first)->data ==
           &s_wallpaper_animation_frame_pixels[1]);

    s_wallpaper_animation_frame_sequence = 2U;
    s_wallpaper_animation_frame_slot = 1U;
    s_wallpaper_animation_frame_ready = true;
    fake_lvgl_fire_timers();
    assert(fake_lvgl_image_source(
               wallpaper_frame_visual(target)) == first);
    assert(!lv_obj_has_flag(
        wallpaper_frame_visual(target), LV_OBJ_FLAG_HIDDEN));
    assert(s_wallpaper_animation_frame_ready);
    assert(s_wallpaper_animation_release_frame_count == 0U);
    s_wallpaper_animation_now_us = 1000U;
    fake_lvgl_fire_timers();
    assert(s_wallpaper_animation_last_poll_us == 1000U);
    assert(((const lv_image_dsc_t *)fake_lvgl_image_source(
               wallpaper_frame_visual(target)))->data ==
           &s_wallpaper_animation_frame_pixels[0]);
    assert(!lv_obj_has_flag(
        wallpaper_frame_visual(target), LV_OBJ_FLAG_HIDDEN));
    assert(s_wallpaper_animation_release_frame_count == 1U);

    s_wallpaper_animation_frame_sequence = 3U;
    s_wallpaper_animation_frame_slot = 2U;
    s_wallpaper_animation_frame_ready = true;
    s_wallpaper_animation_now_us = 2000U;
    fake_lvgl_fire_timers();
    assert(((const lv_image_dsc_t *)fake_lvgl_image_source(
               wallpaper_frame_visual(target)))->data ==
           &s_wallpaper_animation_frame_pixels[1]);
    assert(!lv_obj_has_flag(
        wallpaper_frame_visual(target), LV_OBJ_FLAG_HIDDEN));
    assert(s_wallpaper_animation_release_frame_count == 2U);
    assert(s_wallpaper_animation_borrows == 1U);

    wallpaper_tap(target, 220, 220);
    assert(s_command_counts[
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST] == 1U);
    assert(s_command_counts[APP_UI_CMD_HOLD_CANCEL] == 1U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_PLAYBACK_STOP] == 1U);
    assert(s_wallpaper_animation_release_frame_count == 3U);
    assert(s_wallpaper_animation_borrows == 0U);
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
    assert(s_navigation_commit_log_count == 0U);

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
    assert((fake_lvgl_flags(footer) & LV_OBJ_FLAG_HIDDEN) != 0U);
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
    assert(s_navigation_commit_log_count == 0U);
    assert(strcmp(
               fake_lvgl_label_text(
                   fake_lvgl_child_at(face, 1U)),
               "Custom 2  3/4") == 0);
    message = wallpaper_full_cache_message(21U, 3U);
    message.sequence = 1U;
    wallpaper_controller_state(&message);
    wallpaper_finish_cache_warm();
    assert(s_navigation_commit_log_count == 0U);

    reset_command_counts();
    assert(s_navigation_commit_log_count == 0U);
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
    assert(s_navigation_commit_log_count == 0U);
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
    assert(s_navigation_commit_log_count == 0U);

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
    assert(s_navigation_commit_log_count == 0U);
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
    assert(s_navigation_commit_log_count == 0U);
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

static void prepare_corrupt_command_task(
    task_wallpaper_t *task, uint8_t item_kind)
{
    task_wallpaper_init(task);
    atomic_store_explicit(
        &task->catalog_open, true, memory_order_release);
    atomic_store_explicit(
        &task->catalog_epoch, 1U, memory_order_release);
    task->state.carousel.total_count = 1U;
    task->state.carousel.selected_item_id = 10U;
    task->state.carousel.selected_visible_index = 0U;
    task->state.carousel.current.valid = 1U;
    task->state.carousel.current.visible_index = 0U;
    task->state.carousel.current.item.item_id = 10U;
    task->state.carousel.current.item.kind = item_kind;
    task->state.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    task->state.carousel.current.item.available = 1U;
    task->delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
}

static app_ui_command_t corrupt_command(uint32_t item_id)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CORRUPT);
    command.sequence = 77U;
    command.payload.wallpaper_item.item_id = item_id;
    return command;
}

static void test_corrupt_command_uses_async_delete_owner_without_confirmation(void)
{
    task_wallpaper_t task = {0};
    prepare_corrupt_command_task(&task, APP_UI_WALLPAPER_ITEM_CUSTOM);
    const app_ui_command_t command = corrupt_command(10U);
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(task_wallpaper_handle_command(&task, &command, 100U));
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_PENDING);
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_DELETE);
    task_wallpaper_worker_command_t worker = {0};
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(worker.item_id == 10U);
    assert(worker.selected_visible_index == 0U);

    memset(&task, 0, sizeof(task));
    prepare_corrupt_command_task(&task, APP_UI_WALLPAPER_ITEM_CUSTOM);
    task.state.carousel.total_count = 2U;
    task.state.carousel.previous.valid = 1U;
    task.state.carousel.previous.visible_index = 1U;
    task.state.carousel.previous.item.item_id = 9U;
    task.state.carousel.previous.item.kind =
        APP_UI_WALLPAPER_ITEM_CUSTOM;
    task.state.carousel.previous.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    task.state.carousel.previous.item.available = 1U;
    app_ui_command_t ordinary_neighbor = corrupt_command(9U);
    ordinary_neighbor.type = APP_UI_CMD_WALLPAPER_DELETE;
    task.delete_state = APP_UI_WALLPAPER_DELETE_ARMED;
    assert(!task_wallpaper_handle_command(
        &task, &ordinary_neighbor, 99U));
    assert(!task_wallpaper_take_worker_command(&task, &worker));
    task.delete_state = APP_UI_WALLPAPER_DELETE_CLOSED;
    const app_ui_command_t neighbor = corrupt_command(9U);
    assert(task_wallpaper_handle_command(&task, &neighbor, 100U));
    assert(task.state.carousel.selected_item_id == 10U);
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(worker.item_id == 9U);
    assert(worker.selected_visible_index == 1U);
    const uint64_t delete_catalog_epoch = worker.catalog_epoch;
    assert(!task_wallpaper_handle_command(&task, &neighbor, 101U));
    assert(!task_wallpaper_take_worker_command(&task, &worker));
    const task_wallpaper_worker_result_t deleted = {
        .catalog_epoch = delete_catalog_epoch,
        .type = TASK_WALLPAPER_RESULT_DELETE_ITEM,
        .payload.delete_item = {
            .item_id = 9U,
            .result = TASK_WALLPAPER_DELETE_RESULT_OK,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &deleted));
    assert(task_wallpaper_tick(&task, 102U));
    assert(task.state.carousel.selected_item_id == 10U);
    task_wallpaper_worker_command_t refresh = {0};
    assert(task_wallpaper_take_worker_command(&task, &refresh));
    assert(refresh.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    app_ui_msg_t projection = {0};
    projection.payload.wallpaper.carousel.catalog_revision = 2U;
    projection.payload.wallpaper.carousel.total_count = 1U;
    projection.payload.wallpaper.carousel.selected_item_id = 10U;
    projection.payload.wallpaper.carousel.selected_visible_index = 0U;
    projection.payload.wallpaper.carousel.current =
        task.state.carousel.current;
    projection.payload.wallpaper.carousel.current.visible_index = 0U;
    projection.payload.wallpaper.carousel.previous =
        projection.payload.wallpaper.carousel.current;
    projection.payload.wallpaper.carousel.next =
        projection.payload.wallpaper.carousel.current;
    const task_wallpaper_worker_result_t normalized =
        normalized_fixture_result(&refresh, &projection);
    assert(task_wallpaper_enqueue_worker_result(&task, &normalized));
    assert(task_wallpaper_tick(&task, 103U));
    assert(task.state.carousel.selected_item_id == 10U);
    assert(task.delete_state == APP_UI_WALLPAPER_DELETE_CLOSED);
    assert(task_wallpaper_io_owner(&task) ==
           TASK_WALLPAPER_IO_OWNER_IDLE);
    assert(!task_wallpaper_take_worker_command(&task, &worker));

    enum { IGNORE_CASES = 7 };
    for (unsigned test_case = 0U; test_case < IGNORE_CASES; ++test_case) {
        memset(&task, 0, sizeof(task));
        prepare_corrupt_command_task(
            &task, test_case == 1U
                ? APP_UI_WALLPAPER_ITEM_BUILT_IN
                : APP_UI_WALLPAPER_ITEM_CUSTOM);
        app_ui_command_t ignored = corrupt_command(
            test_case == 0U ? 0U : (test_case == 2U ? 11U : 10U));
        if (test_case == 3U) {
            atomic_store_explicit(
                &task.io_owner, TASK_WALLPAPER_IO_OWNER_TRANSFER,
                memory_order_release);
        } else if (test_case == 4U) {
            atomic_store_explicit(
                &task.io_owner, TASK_WALLPAPER_IO_OWNER_LIFECYCLE,
                memory_order_release);
        } else if (test_case == 5U) {
            task.state.rebind_state = APP_UI_WALLPAPER_REBIND_ARMED;
        } else if (test_case == 6U) {
            atomic_store_explicit(
                &task.io_owner, TASK_WALLPAPER_IO_OWNER_DELETE,
                memory_order_release);
            task.delete_state = APP_UI_WALLPAPER_DELETE_PENDING;
        }
        assert(!task_wallpaper_handle_command(&task, &ignored, 101U));
        assert(!task_wallpaper_take_worker_command(&task, &worker));
    }
}

static const app_ui_command_t *last_corrupt_command(void)
{
    for (size_t index = s_command_log_count; index > 0U; --index) {
        if (s_command_log[index - 1U].type ==
            APP_UI_CMD_WALLPAPER_CORRUPT) {
            return &s_command_log[index - 1U];
        }
    }
    return NULL;
}

static void test_neighbor_corrupt_retries_after_task_owner_release(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    reset_wallpaper_image_fake();
    s_wallpaper_animation_cover_failure =
        WALLPAPER_ANIMATION_FAILURE_CRC;
    wallpaper_runtime_t runtime = {0};
    assert(wallpaper_runtime_init(&runtime, NULL));
    app_ui_msg_t state = wallpaper_full_cache_message(10U, 1U);
    state.sequence = 200U;
    app_ui_wallpaper_item_t *neighbor =
        wallpaper_test_item_at(&state, 1U);
    neighbor->media_kind = APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_runtime_state(&runtime, &state);
    while (fake_lvgl_live_timer_count() != 0U) {
        fake_lvgl_fire_timers();
    }
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_CORRUPT] == 1U);
    const app_ui_command_t *corrupt = last_corrupt_command();
    assert(corrupt != NULL);
    assert(corrupt->payload.wallpaper_item.item_id == 20U);

    task_wallpaper_t task = {0};
    prepare_corrupt_command_task(
        &task, APP_UI_WALLPAPER_ITEM_BUILT_IN);
    task.state.carousel.total_count = 2U;
    task.state.carousel.previous.valid = 1U;
    task.state.carousel.previous.visible_index = 1U;
    task.state.carousel.previous.item = *neighbor;
    atomic_store_explicit(
        &task.io_owner, TASK_WALLPAPER_IO_OWNER_TRANSFER,
        memory_order_release);
    assert(!task_wallpaper_handle_command(&task, corrupt, 201U));
    task_wallpaper_worker_command_t worker = {0};
    assert(!task_wallpaper_take_worker_command(&task, &worker));
    assert(task_wallpaper_release_transfer(&task));

    ++state.sequence;
    wallpaper_runtime_state(&runtime, &state);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_CORRUPT] == 2U);
    corrupt = last_corrupt_command();
    assert(corrupt != NULL);
    assert(task_wallpaper_handle_command(&task, corrupt, 202U));
    assert(task_wallpaper_take_worker_command(&task, &worker));
    assert(worker.type == TASK_WALLPAPER_WORKER_DELETE_ITEM);
    assert(worker.item_id == 20U);
    wallpaper_runtime_state(&runtime, &state);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_CORRUPT] == 2U);
    assert(!task_wallpaper_take_worker_command(&task, &worker));

    app_ui_msg_t removed = wallpaper_full_cache_message(10U, 0U);
    removed.sequence = state.sequence + 1U;
    wallpaper_runtime_state(&runtime, &removed);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_CORRUPT] == 2U);
    wallpaper_runtime_deinit(&runtime);
    reset_wallpaper_image_fake();
}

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
        s_fixture_screen,"Wallpaper unavailable")==NULL);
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
        s_fixture_screen,"Wallpaper unavailable")==NULL);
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
        s_fixture_screen,"Wallpaper unavailable")==NULL);
    fixture_close();
}

static void test_navigation_rebind_settlement_retry_lifecycle(void) {
    ui_wallpaper_rebind_modal_reset();
    fixture_open(3);
    lv_obj_t *settings_sensor=modal_settings_sensor();
    assert(release(+1,10U)==WALLPAPER_NAV_RELEASE_SUBMITTED_READY);
    assert(fake_lvgl_capture_active_animation_callbacks()!=0U);
    wallpaper_controller_navigation_snapshot_t before_modal;
    assert(wallpaper_controller_navigation_snapshot(&before_modal));
    const void *const image_before_modal=
        fake_lvgl_image_source(wallpaper_view_surface()->current_image);
    app_ui_msg_t modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    wallpaper_controller_navigation_snapshot_t navigation;
    assert(wallpaper_controller_navigation_snapshot(&navigation));
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(settings_sensor));
    assert(navigation.phase==before_modal.phase&&
           navigation.active_request_sequence==
               before_modal.active_request_sequence&&
           navigation.active.presentation_terminal_seen==
               before_modal.active.presentation_terminal_seen&&
           navigation.active.presentation_result==
               before_modal.active.presentation_result);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           image_before_modal);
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
    assert(!wallpaper_controller_prepare_modal_preemption());
    assert(fake_lvgl_live_timer_count()==1U);
    modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    assert(fake_lvgl_live_timer_count()==1U);
    assert(fake_lvgl_live_timer_period_ms()==20U);
    assert(ui_wallpaper_rebind_modal_visible());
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
    assert(!wallpaper_controller_prepare_modal_preemption());
    assert(fake_lvgl_live_timer_count()==1U);
    app_ui_msg_t fresh_modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&fresh_modal);
    ui_wallpaper_rebind_modal_state(&fresh_modal);
    assert(fake_lvgl_live_timer_count()==1U);
    const uint32_t close_count=
        s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE];
    fresh_authoritative=
        fake_lvgl_image_source(fresh_surface->current_image);
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(fresh_sensor));
    fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
    assert(fake_lvgl_live_timer_count()==1U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE]==close_count);
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(fresh_sensor));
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
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(fresh_sensor));
    ui_wallpaper_rebind_modal_reset();
    assert(!ui_wallpaper_rebind_modal_visible());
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
    assert(!wallpaper_controller_prepare_modal_preemption());
    assert(fake_lvgl_live_timer_count()==1U);
    app_ui_msg_t old_modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&old_modal);
    ui_wallpaper_rebind_modal_state(&old_modal);
    assert(fake_lvgl_live_timer_count()==1U);
    assert(fake_lvgl_live_timer_period_ms()==20U);
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(old_sensor));
    fake_lvgl_capture_next_deleted_timer();

    wallpaper_controller_destroy();
    assert(fake_lvgl_live_timer_count()==0U);
    ui_wallpaper_rebind_modal_reset();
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
    assert(!wallpaper_controller_prepare_modal_preemption());
    assert(fake_lvgl_live_timer_count()==1U);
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
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(fresh_sensor));

    fake_lvgl_replay_last_deleted_timer_on_only_live_timer();
    assert(fake_lvgl_live_timer_count()==1U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE]==close_count);
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(fresh_sensor));
    assert(fake_lvgl_image_source(fresh_surface->current_image)==fresh_cover);

    s_command_post_result=ESP_OK;
    fake_lvgl_fire_timers();
    assert(fake_lvgl_live_timer_count()==0U);
    assert(s_command_counts[APP_UI_CMD_WALLPAPER_DELETE_CLOSE]==close_count+1U);
    assert(ui_wallpaper_rebind_modal_visible());
    assert(!modal_settings_blocked(fresh_sensor));
    assert(fake_lvgl_image_source(fresh_surface->current_image)==fresh_cover);
    ui_wallpaper_rebind_modal_reset();
    assert(!ui_wallpaper_rebind_modal_visible());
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
    wallpaper_controller_navigation_snapshot_t before_modal;
    assert(wallpaper_controller_navigation_snapshot(&before_modal));
    const void *const image_before_modal=
        fake_lvgl_image_source(wallpaper_view_surface()->current_image);
    app_ui_msg_t modal=armed_rebind_state(
        s_navigation_last_message,s_navigation_last_message.sequence+1U);
    wallpaper_controller_state(&modal);
    ui_wallpaper_rebind_modal_state(&modal);
    wallpaper_controller_navigation_snapshot_t state;
    assert(wallpaper_controller_navigation_snapshot(&state));
    assert(ui_wallpaper_rebind_modal_visible());
    assert(state.phase==before_modal.phase&&
           state.active_request_sequence==
               before_modal.active_request_sequence&&
           state.active.presentation_terminal_seen==
               before_modal.active.presentation_terminal_seen&&
           state.active.presentation_result==
               before_modal.active.presentation_result);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           image_before_modal);

    app_ui_msg_t closed=modal;
    ++closed.sequence;
    closed.payload.wallpaper.rebind_state=APP_UI_WALLPAPER_REBIND_IDLE;
    closed.payload.wallpaper.rebind_seconds_remaining=0U;
    closed.payload.wallpaper.passkey_text[0]='\0';
    wallpaper_controller_state(&closed);
    ui_wallpaper_rebind_modal_state(&closed);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(wallpaper_controller_navigation_snapshot(&state));
    assert(state.phase==before_modal.phase&&
           state.active.presentation_terminal_seen==
               before_modal.active.presentation_terminal_seen);
    assert(fake_lvgl_image_source(wallpaper_view_surface()->current_image)==
           image_before_modal);
    fake_lvgl_finish_animations();
    assert(wallpaper_controller_navigation_snapshot(&state));
    assert(state.phase==WALLPAPER_NAV_HEAD_ADMISSION&&
           state.active.presentation_terminal_seen==1U&&
           state.active.presentation_result==
               WALLPAPER_NAV_PRESENTATION_COMPLETED);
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


int main(void)
{
    const char *trace_capture_mode=getenv("EEBADGE_NAV_TRACE_CAPTURE_ONLY");
    if(trace_capture_mode!=NULL)
        return run_navigation_trace_capture_fixture(trace_capture_mode);
    wallpaper_navigation_session_closer_init();
    test_corrupt_command_uses_async_delete_owner_without_confirmation();
    test_neighbor_corrupt_retries_after_task_owner_release();
    run_task4_navigation_production_model();
    test_wallpaper_drag_direction_lock();
    test_wallpaper_non_top_down_owns_delete();
    test_wallpaper_carousel_initial_full_cache();
    test_wallpaper_deferred_failed_selection_deletes_visible_fallback();
    test_wallpaper_three_slot_cache_yields_between_images();
    test_management_warm_waits_for_home_transition_destroy();
    test_wallpaper_animation_gallery_uses_cover_without_player();
    test_wallpaper_animation_preview_waits_for_matching_permission();
    test_wallpaper_leave_never_keeps_radio_stop_timer();
    test_wallpaper_animation_native_frame_retirement_is_exactly_once();
    test_wallpaper_animation_stopped_borrow_releases_before_destroy();
    test_failed_build_after_preview_has_no_runtime_access();
    test_wallpaper_animation_retire_timer_has_single_owner();
    test_wallpaper_animation_rejects_unaccepted_frame_tokens();
    test_wallpaper_animation_five_preview_cycles_balance_tokens();
    test_wallpaper_animation_cover_failures_use_builtin_fallback();
    test_wallpaper_animation_start_failures_use_builtin_fallback();
    test_wallpaper_animation_stop_post_retries_after_queue_full();
    test_wallpaper_animation_terminal_failures_use_builtin_fallback();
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
