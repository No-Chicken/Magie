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
#include "weather_animation.h"
#include "weather_controller.h"
#include "weather_paper_assets.h"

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

static uint32_t s_command_counts[APP_UI_CMD_COUNT];
static uint32_t s_weather_animation_start_count;
static uint32_t s_direct_exit_count;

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
    assert(strcmp(name, "launcher") == 0);
    ++s_direct_exit_count;
    return ESP_OK;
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
    s_direct_exit_count = 0U;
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
    weather_controller_state(&message);
    weather_controller_state(&message);
    assert(s_direct_exit_count == 1U);

    message.payload.weather.exit_requested = 0U;
    weather_controller_state(&message);
    message.payload.weather.exit_requested = 1U;
    weather_controller_state(&message);
    assert(s_direct_exit_count == 2U);

    reset_command_counts();
    weather_controller_leave();
    assert(s_command_counts[APP_UI_CMD_HOLD_CANCEL] == 1U);
    reset_command_counts();
    weather_controller_destroy();
    assert(s_command_counts[APP_UI_CMD_HOLD_CANCEL] == 1U);
    fake_lvgl_reset();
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

int main(void)
{
    test_wallpaper_bindings_do_not_accumulate();
    test_pomodoro_bindings_do_not_accumulate();
    test_codex_bindings_and_gesture_do_not_accumulate();
    test_weather_partial_overlay_failure_retries_cleanly();
    test_weather_hold_updates_are_in_place();
    puts("EEBADGE_APP_INTERACTION_BINDINGS_OK apps=4 rerenders=6");
    return 0;
}
