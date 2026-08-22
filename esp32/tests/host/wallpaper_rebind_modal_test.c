#include <assert.h>
#include <stdbool.h>
#include <stdio.h>

#include "lvgl.h"
#include "ui_wallpaper_rebind_modal.h"

static app_ui_command_t s_commands[4];
static size_t s_command_count;
static esp_err_t s_post_result;

esp_err_t app_ui_command_post(const app_ui_command_t *command)
{
    assert(command != NULL);
    assert(s_command_count < 4U);
    s_commands[s_command_count++] = *command;
    return s_post_result;
}

static app_ui_msg_t pairing_state(
    uint8_t rebind_state, const char *passkey, uint8_t seconds,
    uint32_t sequence)
{
    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    message.sequence = sequence;
    message.payload.wallpaper.rebind_state = rebind_state;
    message.payload.wallpaper.rebind_seconds_remaining = seconds;
    if (passkey != NULL) {
        (void)snprintf(
            message.payload.wallpaper.passkey_text,
            sizeof(message.payload.wallpaper.passkey_text),
            "%s", passkey);
    }
    return message;
}

static void reset_fixture(void)
{
    ui_wallpaper_rebind_modal_reset();
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    s_command_count = 0U;
    s_post_result = ESP_OK;
}

static lv_obj_t *show_popup(uint32_t sequence)
{
    app_ui_msg_t state = pairing_state(
        APP_UI_WALLPAPER_REBIND_ARMED, "123456", 30U, sequence);
    ui_wallpaper_rebind_modal_state(&state);
    assert(ui_wallpaper_rebind_modal_visible());
    lv_obj_t *top = lv_layer_top();
    assert(fake_lvgl_child_count(top) == 1U);
    lv_obj_t *overlay = fake_lvgl_child_at(top, 0U);
    assert(overlay != NULL);
    return overlay;
}

static void test_popup_is_compact_nonblocking_and_validated(void)
{
    reset_fixture();
    lv_obj_t *ordinary_screen = lv_obj_create(NULL);
    lv_screen_load(ordinary_screen);
    lv_obj_t *overlay = show_popup(20U);
    assert(fake_lvgl_width(overlay) == 360);
    assert(fake_lvgl_height(overlay) == 400);
    assert((fake_lvgl_flags(overlay) & LV_OBJ_FLAG_CLICKABLE) == 0U);
    assert(fake_lvgl_is_top_child(overlay));
    lv_obj_t *pane = fake_lvgl_child_at(overlay, 0U);
    assert(pane != NULL);
    assert(fake_lvgl_width(pane) == 328);
    assert(fake_lvgl_height(pane) == 184);
    assert(fake_lvgl_find_descendant_by_text(overlay, "123456") != NULL);
    assert(fake_lvgl_find_descendant_by_text(overlay, "30s") != NULL);
    assert(fake_lvgl_find_descendant_by_text(overlay, "X") != NULL);

    app_ui_msg_t unrelated = APP_UI_MSG_INITIALIZER(
        APP_ID_SYSTEM, APP_UI_STATE_BATTERY);
    unrelated.sequence = 21U;
    ui_wallpaper_rebind_modal_state(&unrelated);
    assert(ui_wallpaper_rebind_modal_visible());

    app_ui_msg_t invalid = pairing_state(
        APP_UI_WALLPAPER_REBIND_PAIRING, "12x456", 20U, 21U);
    ui_wallpaper_rebind_modal_state(&invalid);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(fake_lvgl_child_count(lv_layer_top()) == 0U);
}

static void test_close_posts_cancel_hides_and_waits_for_terminal(void)
{
    reset_fixture();
    lv_obj_t *overlay = show_popup(40U);
    lv_obj_t *pane = fake_lvgl_child_at(overlay, 0U);
    lv_obj_t *close = fake_lvgl_child_at(pane, 0U);
    assert(close != NULL);
    assert(lv_obj_send_event(close, LV_EVENT_CLICKED, NULL) ==
           LV_RESULT_OK);
    assert(s_command_count == 1U);
    assert(s_commands[0].app_id == APP_ID_WALLPAPER);
    assert(s_commands[0].type == APP_UI_CMD_WALLPAPER_REBIND_CANCEL);
    assert(s_commands[0].sequence != 0U);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert((fake_lvgl_flags(overlay) & LV_OBJ_FLAG_HIDDEN) != 0U);

    app_ui_msg_t still_pairing = pairing_state(
        APP_UI_WALLPAPER_REBIND_PAIRING, "123456", 29U, 41U);
    ui_wallpaper_rebind_modal_state(&still_pairing);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(s_command_count == 1U);

    app_ui_msg_t terminal = pairing_state(
        APP_UI_WALLPAPER_REBIND_TERMINAL, "", 0U, 42U);
    ui_wallpaper_rebind_modal_state(&terminal);
    assert(fake_lvgl_child_count(lv_layer_top()) == 0U);

    (void)show_popup(43U);
    assert(ui_wallpaper_rebind_modal_visible());
}

static void test_failed_cancel_post_keeps_popup_visible(void)
{
    reset_fixture();
    lv_obj_t *overlay = show_popup(60U);
    lv_obj_t *pane = fake_lvgl_child_at(overlay, 0U);
    lv_obj_t *close = fake_lvgl_child_at(pane, 0U);
    s_post_result = ESP_FAIL;
    assert(lv_obj_send_event(close, LV_EVENT_CLICKED, NULL) ==
           LV_RESULT_OK);
    assert(s_command_count == 1U);
    assert(ui_wallpaper_rebind_modal_visible());
    assert((fake_lvgl_flags(overlay) & LV_OBJ_FLAG_HIDDEN) == 0U);
}

int main(void)
{
    test_popup_is_compact_nonblocking_and_validated();
    test_close_posts_cancel_hides_and_waits_for_terminal();
    test_failed_cancel_post_keeps_popup_visible();
    puts("EEBADGE_REBIND_POPUP_OK compact=1 cancel=typed disconnect=worker");
    return 0;
}
