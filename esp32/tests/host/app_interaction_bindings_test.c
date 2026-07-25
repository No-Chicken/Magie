#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_events.h"
#include "codex_usage_controller.h"
#include "lv_lib_pm.h"
#include "pomodoro_animation.h"
#include "pomodoro_controller.h"
#include "wallpaper_assets.h"
#include "wallpaper_controller.h"

const lv_font_t eepaki_font_12 = {.line_height = 12U};
const lv_font_t eepaki_font_16 = {.line_height = 16U};
const lv_font_t eepaki_font_18 = {.line_height = 18U};
const lv_font_t eepaki_font_20 = {.line_height = 20U};
const lv_font_t eepaki_font_22 = {.line_height = 22U};
const lv_font_t eepaki_font_28 = {.line_height = 28U};
const lv_font_t eepaki_font_36 = {.line_height = 36U};
const lv_font_t eepaki_font_38 = {.line_height = 38U};
const lv_font_t eepaki_font_58 = {.line_height = 58U};

const lv_image_dsc_t wallpaper_asset_aurora = {0};
const lv_image_dsc_t wallpaper_asset_sunset = {0};
const lv_image_dsc_t wallpaper_asset_ocean = {0};
const lv_image_dsc_t wallpaper_asset_bloom = {0};

static uint32_t s_command_counts[APP_UI_CMD_COUNT];

esp_err_t app_ui_command_post(const app_ui_command_t *command)
{
    assert(command != NULL);
    assert(command->type > APP_UI_CMD_NONE);
    assert(command->type < APP_UI_CMD_COUNT);
    ++s_command_counts[command->type];
    return ESP_OK;
}

esp_err_t pm_goto_direct(const char *name)
{
    assert(name != NULL);
    return ESP_OK;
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
    memset(s_command_counts, 0, sizeof(s_command_counts));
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
    assert(lv_obj_send_event(face, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_BEGIN] == 1U);
    assert(lv_obj_send_event(face, LV_EVENT_RELEASED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_RELEASE] == 1U);

    reset_command_counts();
    assert(lv_obj_send_event(face, LV_EVENT_PRESSED, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_BEGIN] == 1U);
    assert(lv_obj_send_event(face, LV_EVENT_CANCEL, NULL) == LV_RESULT_OK);
    assert(s_command_counts[APP_UI_CMD_HOLD_CANCEL] == 1U);
}

static void test_wallpaper_bindings_do_not_accumulate(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    lv_obj_t *screen = lv_obj_create(NULL);
    wallpaper_controller_build(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    assert(face != NULL);

    for (uint8_t index = 0U; index < 6U; ++index) {
        app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
            APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
        message.payload.wallpaper.page = 1U;
        message.payload.wallpaper.selected_index = UINT8_MAX;
        message.payload.wallpaper.count = (uint8_t)(3U + (index & 1U));
        wallpaper_controller_state(&message);
    }

    assert_hold_lifecycle_once(face);
    wallpaper_controller_destroy();
    fake_lvgl_reset();
}

static void test_pomodoro_bindings_do_not_accumulate(void)
{
    fake_lvgl_reset();
    reset_command_counts();
    lv_obj_t *screen = lv_obj_create(NULL);
    pomodoro_controller_build(screen);
    lv_obj_t *face = fake_lvgl_child_at(screen, 0U);
    assert(face != NULL);

    for (uint8_t index = 0U; index < 6U; ++index) {
        app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
            APP_ID_POMODORO, APP_UI_STATE_POMODORO);
        message.payload.pomodoro.duration_seconds = 1500U;
        message.payload.pomodoro.remaining_seconds =
            (uint32_t)(1500U - index);
        message.payload.pomodoro.focus_ordinal = 1U;
        pomodoro_controller_state(&message);
    }

    assert_hold_lifecycle_once(face);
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

int main(void)
{
    test_wallpaper_bindings_do_not_accumulate();
    test_pomodoro_bindings_do_not_accumulate();
    test_codex_bindings_and_gesture_do_not_accumulate();
    puts("EEBADGE_APP_INTERACTION_BINDINGS_OK apps=3 rerenders=6");
    return 0;
}
