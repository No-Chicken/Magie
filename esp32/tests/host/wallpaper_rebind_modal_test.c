#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "lvgl.h"
#include "ui_global_settings_bridge.h"
#include "ui_wallpaper_rebind_modal.h"

static app_ui_command_t s_commands[8];
static size_t s_command_count;
static bool s_settings_modal_blocked;
static uint32_t s_wallpaper_preemptions;
static bool s_wallpaper_preemption_ready;
static void (*s_wallpaper_preemption_abort_callback)(void *context);
static void *s_wallpaper_preemption_abort_context;

bool ui_global_settings_bridge_prepare_wallpaper_modal(void)
{
    ++s_wallpaper_preemptions;
    return s_wallpaper_preemption_ready;
}

void ui_global_settings_bridge_set_wallpaper_modal_abort_callback(
    void (*callback)(void *context), void *context)
{
    s_wallpaper_preemption_abort_callback = callback;
    s_wallpaper_preemption_abort_context = context;
}

void ui_global_settings_sheet_set_modal_blocked(bool blocked)
{
    s_settings_modal_blocked = blocked;
}

esp_err_t app_ui_command_post(const app_ui_command_t *command)
{
    assert(command != NULL);
    assert(s_command_count < 8U);
    s_commands[s_command_count++] = *command;
    return ESP_OK;
}

static app_ui_msg_t pairing_state(
    uint8_t rebind_state, const char *passkey, uint8_t seconds)
{
    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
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
    s_settings_modal_blocked = false;
    s_wallpaper_preemptions = 0U;
    s_wallpaper_preemption_ready = false;
    s_wallpaper_preemption_abort_callback = NULL;
    s_wallpaper_preemption_abort_context = NULL;
}

static void test_modal_waits_for_wallpaper_preemption(void)
{
    reset_fixture();
    lv_obj_t *ordinary_screen = lv_obj_create(NULL);
    lv_screen_load(ordinary_screen);
    app_ui_msg_t state = pairing_state(
        APP_UI_WALLPAPER_REBIND_ARMED, "123456", 30U);
    state.sequence = 20U;
    ui_wallpaper_rebind_modal_state(&state);
    assert(s_wallpaper_preemptions == 1U);
    assert(!ui_wallpaper_rebind_modal_visible());
    ui_wallpaper_rebind_modal_state(&state);
    assert(s_wallpaper_preemptions == 1U);
    assert(!ui_wallpaper_rebind_modal_visible());

    s_wallpaper_preemption_ready = true;
    app_ui_msg_t newer_visible_state = state;
    newer_visible_state.sequence = state.sequence + 1U;
    ui_wallpaper_rebind_modal_state(&newer_visible_state);
    assert(s_wallpaper_preemptions == 2U);
    assert(ui_wallpaper_rebind_modal_visible());

    app_ui_msg_t unrelated = APP_UI_MSG_INITIALIZER(
        APP_ID_SYSTEM, APP_UI_STATE_BATTERY);
    unrelated.sequence = newer_visible_state.sequence + 1U;
    ui_wallpaper_rebind_modal_state(&unrelated);
    app_ui_msg_t stale = state;
    ui_wallpaper_rebind_modal_state(&stale);
    assert(s_wallpaper_preemptions == 2U);

    app_ui_msg_t invalid = pairing_state(
        APP_UI_WALLPAPER_REBIND_PAIRING, "12x456", 20U);
    invalid.sequence = newer_visible_state.sequence + 1U;
    ui_wallpaper_rebind_modal_state(&invalid);
    assert(s_wallpaper_preemptions == 2U);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(!s_settings_modal_blocked);

    app_ui_msg_t terminal = pairing_state(
        APP_UI_WALLPAPER_REBIND_TERMINAL, "", 0U);
    terminal.sequence = invalid.sequence + 1U;
    ui_wallpaper_rebind_modal_state(&terminal);
    assert(s_wallpaper_preemptions == 2U);
    ui_wallpaper_rebind_modal_reset();
}

static void test_modal_abort_terminates_current_presentation(void)
{
    reset_fixture();
    lv_obj_t *ordinary_screen = lv_obj_create(NULL);
    lv_screen_load(ordinary_screen);
    app_ui_msg_t state = pairing_state(
        APP_UI_WALLPAPER_REBIND_ARMED, "123456", 30U);
    state.sequence = 40U;
    ui_wallpaper_rebind_modal_state(&state);
    assert(s_wallpaper_preemptions == 1U);
    assert(s_settings_modal_blocked);
    assert(s_wallpaper_preemption_abort_callback != NULL);

    void (*const abort_callback)(void *context) =
        s_wallpaper_preemption_abort_callback;
    void *const abort_context =
        s_wallpaper_preemption_abort_context;
    abort_callback(abort_context);
    assert(!s_settings_modal_blocked);
    assert(!ui_wallpaper_rebind_modal_visible());
    assert(s_wallpaper_preemption_abort_callback == NULL);

    app_ui_msg_t repeated = state;
    repeated.sequence++;
    s_wallpaper_preemption_ready = true;
    ui_wallpaper_rebind_modal_state(&repeated);
    assert(s_wallpaper_preemptions == 1U);
    assert(!s_settings_modal_blocked);
    assert(!ui_wallpaper_rebind_modal_visible());

    app_ui_msg_t terminal = pairing_state(
        APP_UI_WALLPAPER_REBIND_TERMINAL, "", 0U);
    terminal.sequence = repeated.sequence + 1U;
    ui_wallpaper_rebind_modal_state(&terminal);
    app_ui_msg_t next = state;
    next.sequence = terminal.sequence + 1U;
    ui_wallpaper_rebind_modal_state(&next);
    assert(s_wallpaper_preemptions == 2U);
    assert(s_settings_modal_blocked);
    assert(ui_wallpaper_rebind_modal_visible());
    ui_wallpaper_rebind_modal_reset();
}

static void test_modal_is_global_validated_and_command_only(void)
{
    reset_fixture();
    s_wallpaper_preemption_ready = true;
    lv_obj_t *ordinary_screen = lv_obj_create(NULL);
    lv_screen_load(ordinary_screen);
    app_ui_msg_t state = pairing_state(
        APP_UI_WALLPAPER_REBIND_ARMED, "123456", 30U);
    state.sequence = 20U;
    ui_wallpaper_rebind_modal_state(&state);
    assert(s_settings_modal_blocked);

    lv_obj_t *top = lv_layer_top();
    assert(top != NULL);
    assert(fake_lvgl_child_count(top) == 1U);
    lv_obj_t *overlay = fake_lvgl_child_at(top, 0U);
    assert(overlay != NULL);
    assert(fake_lvgl_width(overlay) == 360);
    assert(fake_lvgl_height(overlay) == 400);
    assert((fake_lvgl_flags(overlay) & LV_OBJ_FLAG_CLICKABLE) != 0U);
    assert(fake_lvgl_is_top_child(overlay));
    assert(fake_lvgl_find_descendant_by_text(overlay, "123456") != NULL);
    assert(fake_lvgl_find_descendant_by_text(overlay, "30s") != NULL);

    app_ui_msg_t unrelated = APP_UI_MSG_INITIALIZER(
        APP_ID_SYSTEM, APP_UI_STATE_BATTERY);
    unrelated.sequence = 21U;
    ui_wallpaper_rebind_modal_state(&unrelated);
    assert(fake_lvgl_child_count(top) == 1U);

    app_ui_msg_t stale_terminal = pairing_state(
        APP_UI_WALLPAPER_REBIND_TERMINAL, "", 0U);
    stale_terminal.sequence = 19U;
    ui_wallpaper_rebind_modal_state(&stale_terminal);
    assert(fake_lvgl_child_count(top) == 1U);

    assert(lv_obj_send_event(overlay, LV_EVENT_PRESSED, NULL) ==
           LV_RESULT_OK);
    assert(lv_obj_send_event(overlay, LV_EVENT_RELEASED, NULL) ==
           LV_RESULT_OK);
    assert(s_command_count == 2U);
    assert(s_commands[0].type == APP_UI_CMD_HOLD_BEGIN);
    assert(s_commands[1].type == APP_UI_CMD_HOLD_RELEASE);

    state = pairing_state(
        APP_UI_WALLPAPER_REBIND_PAIRING, "12x456", 20U);
    state.sequence = 21U;
    ui_wallpaper_rebind_modal_state(&state);
    assert(fake_lvgl_child_count(top) == 0U);
    assert(!s_settings_modal_blocked);

    state = pairing_state(
        APP_UI_WALLPAPER_REBIND_PAIRING, "654321", 0U);
    state.sequence = 22U;
    ui_wallpaper_rebind_modal_state(&state);
    assert(fake_lvgl_child_count(top) == 0U);

    state = pairing_state(
        APP_UI_WALLPAPER_REBIND_PAIRING, "654321", 12U);
    state.sequence = 23U;
    ui_wallpaper_rebind_modal_state(&state);
    overlay = fake_lvgl_child_at(top, 0U);
    assert(overlay != NULL);
    assert(s_settings_modal_blocked);
    fake_lvgl_set_point(1, 1);
    (void)lv_obj_send_event(overlay, LV_EVENT_PRESSED, NULL);
    fake_lvgl_set_point(12, 1);
    (void)lv_obj_send_event(overlay, LV_EVENT_PRESSING, NULL);
    (void)lv_obj_send_event(overlay, LV_EVENT_RELEASED, NULL);
    assert(s_commands[s_command_count - 1U].type ==
           APP_UI_CMD_HOLD_RELEASE);

    fake_lvgl_set_point(1, 1);
    (void)lv_obj_send_event(overlay, LV_EVENT_PRESSED, NULL);
    fake_lvgl_set_point(13, 1);
    (void)lv_obj_send_event(overlay, LV_EVENT_PRESSING, NULL);
    (void)lv_obj_send_event(overlay, LV_EVENT_RELEASED, NULL);
    assert(s_commands[s_command_count - 1U].type ==
           APP_UI_CMD_HOLD_CANCEL);

    fake_lvgl_set_point(1, 1);
    (void)lv_obj_send_event(overlay, LV_EVENT_PRESSED, NULL);
    fake_lvgl_set_point(30, 1);
    (void)lv_obj_send_event(overlay, LV_EVENT_PRESSING, NULL);
    (void)lv_obj_send_event(overlay, LV_EVENT_RELEASED, NULL);
    assert(s_commands[s_command_count - 1U].type ==
           APP_UI_CMD_HOLD_CANCEL);

    state = pairing_state(
        APP_UI_WALLPAPER_REBIND_TERMINAL, "", 0U);
    state.sequence = 24U;
    ui_wallpaper_rebind_modal_state(&state);
    assert(fake_lvgl_child_count(top) == 0U);
    assert(!s_settings_modal_blocked);
    ui_wallpaper_rebind_modal_reset();
}

int main(void)
{
    test_modal_waits_for_wallpaper_preemption();
    test_modal_abort_terminates_current_presentation();
    test_modal_is_global_validated_and_command_only();
    puts("EEBADGE_REBIND_MODAL_OK parent=layer_top typed=only hold=commands");
    return 0;
}
