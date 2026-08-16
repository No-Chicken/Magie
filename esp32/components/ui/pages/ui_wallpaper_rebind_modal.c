#include "ui_wallpaper_rebind_modal.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lvgl.h"
#include "gesture_router.h"
#include "ui_global_settings_bridge.h"
#include "ui_global_settings_sheet.h"
#include "ui_metrics.h"

#define REBIND_MODAL_MOVE_CANCEL_PX \
    GESTURE_ROUTER_DIRECTION_LOCK_PX

static lv_obj_t *s_overlay;
static lv_obj_t *s_code;
static lv_obj_t *s_countdown;
static lv_point_t s_press_point;
static bool s_pressed;
static bool s_cancelled;
static uint32_t s_command_sequence;
static uint32_t s_state_sequence;
static bool s_state_seen;
static bool s_preemption_waiting;
static bool s_preemption_aborted;

static bool valid(const lv_obj_t *object)
{
    return object != NULL && lv_obj_is_valid(object);
}

static bool passkey_valid(const char passkey[APP_UI_WALLPAPER_PASSKEY_BYTES])
{
    if (passkey == NULL ||
        passkey[APP_UI_WALLPAPER_PASSKEY_BYTES - 1U] != '\0') {
        return false;
    }
    for (size_t index = 0U;
         index < APP_UI_WALLPAPER_PASSKEY_BYTES - 1U; ++index) {
        if (passkey[index] < '0' || passkey[index] > '9') {
            return false;
        }
    }
    return true;
}

static bool message_valid(const app_ui_msg_t *message)
{
    return message != NULL && message->version == APP_UI_MSG_VERSION &&
           message->size == sizeof(*message) &&
           message->app_id == APP_ID_WALLPAPER &&
           message->type == APP_UI_STATE_WALLPAPER;
}

static bool state_visible(const app_ui_wallpaper_state_t *state)
{
    if (state == NULL) {
        return false;
    }
    if (state->rebind_state != APP_UI_WALLPAPER_REBIND_ARMED &&
        state->rebind_state != APP_UI_WALLPAPER_REBIND_PAIRING) {
        return false;
    }
    return state->rebind_seconds_remaining >= 1U &&
           state->rebind_seconds_remaining <= 30U &&
           passkey_valid(state->passkey_text);
}

static void post_hold(app_ui_command_type_t type)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, type);
    ++s_command_sequence;
    if (s_command_sequence == 0U) {
        ++s_command_sequence;
    }
    command.sequence = s_command_sequence;
    (void)app_ui_command_post(&command);
}

static void cancel_hold(void)
{
    if (!s_pressed || s_cancelled) {
        return;
    }
    post_hold(APP_UI_CMD_HOLD_CANCEL);
    s_cancelled = true;
}

static void reset_hold(bool notify_cancel)
{
    if (notify_cancel) {
        cancel_hold();
    }
    s_press_point = (lv_point_t){0};
    s_pressed = false;
    s_cancelled = false;
}

static void overlay_event_cb(lv_event_t *event)
{
    if (event == NULL) {
        return;
    }
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        if (s_pressed) {
            return;
        }
        lv_indev_get_point(lv_indev_active(), &s_press_point);
        s_pressed = true;
        s_cancelled = false;
        post_hold(APP_UI_CMD_HOLD_BEGIN);
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        if (!s_pressed || s_cancelled) {
            return;
        }
        lv_point_t point = {0};
        lv_indev_get_point(lv_indev_active(), &point);
        const int32_t dx = point.x - s_press_point.x;
        const int32_t dy = point.y - s_press_point.y;
        if (dx >= REBIND_MODAL_MOVE_CANCEL_PX ||
            dx <= -REBIND_MODAL_MOVE_CANCEL_PX ||
            dy >= REBIND_MODAL_MOVE_CANCEL_PX ||
            dy <= -REBIND_MODAL_MOVE_CANCEL_PX) {
            cancel_hold();
        }
        return;
    }
    if (code == LV_EVENT_RELEASED) {
        if (!s_pressed) {
            return;
        }
        if (!s_cancelled) {
            post_hold(APP_UI_CMD_HOLD_RELEASE);
        }
        reset_hold(false);
        return;
    }
    if (code == LV_EVENT_PRESS_LOST || code == LV_EVENT_INDEV_RESET ||
        code == LV_EVENT_CANCEL || code == LV_EVENT_DELETE) {
        reset_hold(code != LV_EVENT_DELETE);
    }
}

static lv_obj_t *create_label(
    lv_obj_t *parent, const char *text, int32_t y, lv_color_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    if (label == NULL) {
        return NULL;
    }
    lv_obj_set_width(label, 320);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_text(label, text);
    return label;
}

static void destroy_modal(void)
{
    reset_hold(true);
    if (valid(s_overlay)) {
        lv_obj_delete(s_overlay);
    }
    s_overlay = NULL;
    s_code = NULL;
    s_countdown = NULL;
}

static bool create_modal(void)
{
    if (valid(s_overlay)) {
        return true;
    }
    destroy_modal();
    s_overlay = lv_obj_create(lv_layer_top());
    if (s_overlay == NULL) {
        return false;
    }
    lv_obj_set_size(
        s_overlay, ui_metrics_width(), ui_metrics_height());
    lv_obj_center(s_overlay);
    lv_obj_remove_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_80, 0);
    lv_obj_set_style_border_width(s_overlay, 0, 0);
    lv_obj_set_style_pad_all(s_overlay, 0, 0);
    lv_obj_add_event_cb(s_overlay, overlay_event_cb, LV_EVENT_ALL, NULL);

    lv_obj_t *pane = lv_obj_create(s_overlay);
    if (pane == NULL) {
        destroy_modal();
        return false;
    }
    lv_obj_set_size(pane, 360, 250);
    lv_obj_center(pane);
    lv_obj_remove_flag(pane, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(pane, 28, 0);
    lv_obj_set_style_bg_color(pane, lv_color_hex(0x121B2E), 0);
    lv_obj_set_style_bg_opa(pane, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pane, 0, 0);
    lv_obj_set_style_pad_all(pane, 0, 0);

    if (create_label(pane, "Pair new device", 28, lv_color_white()) == NULL) {
        destroy_modal();
        return false;
    }
    s_code = create_label(pane, "", 84, lv_color_hex(0x8CB9FF));
    s_countdown = create_label(pane, "", 132, lv_color_white());
    if (s_code == NULL || s_countdown == NULL ||
        create_label(pane, "Confirm this code on your phone", 174,
                     lv_color_hex(0xB9C5DC)) == NULL) {
        destroy_modal();
        return false;
    }
    lv_obj_move_foreground(s_overlay);
    return true;
}

static void wallpaper_preemption_aborted(void *context)
{
    (void)context;
    if (!s_preemption_waiting) {
        return;
    }
    s_preemption_waiting = false;
    s_preemption_aborted = true;
    ui_global_settings_bridge_set_wallpaper_modal_abort_callback(
        NULL, NULL);
    destroy_modal();
    ui_global_settings_sheet_set_modal_blocked(false);
}

void ui_wallpaper_rebind_modal_state(const app_ui_msg_t *message)
{
    if (!message_valid(message) ||
        (s_state_seen &&
         (int32_t)(message->sequence - s_state_sequence) <= 0)) {
        return;
    }
    s_state_sequence = message->sequence;
    s_state_seen = true;
    const app_ui_wallpaper_state_t *state = &message->payload.wallpaper;
    if (!state_visible(state)) {
        s_preemption_waiting = false;
        s_preemption_aborted = false;
        ui_global_settings_bridge_set_wallpaper_modal_abort_callback(
            NULL, NULL);
        destroy_modal();
        ui_global_settings_sheet_set_modal_blocked(false);
        return;
    }
    if (s_preemption_aborted) {
        ui_global_settings_sheet_set_modal_blocked(false);
        return;
    }
    if (!valid(s_overlay)) {
        s_preemption_waiting = true;
        ui_global_settings_bridge_set_wallpaper_modal_abort_callback(
            wallpaper_preemption_aborted, NULL);
        if (s_preemption_aborted) {
            return;
        }
    }
    ui_global_settings_sheet_set_modal_blocked(true);
    if (!valid(s_overlay) &&
        !ui_global_settings_bridge_prepare_wallpaper_modal()) {
        return;
    }
    s_preemption_waiting = false;
    ui_global_settings_bridge_set_wallpaper_modal_abort_callback(
        NULL, NULL);
    if (!create_modal()) {
        ui_global_settings_sheet_set_modal_blocked(false);
        return;
    }
    char countdown[8];
    (void)snprintf(countdown, sizeof(countdown), "%us",
                   (unsigned)state->rebind_seconds_remaining);
    lv_label_set_text(s_code, state->passkey_text);
    lv_label_set_text(s_countdown, countdown);
    lv_obj_move_foreground(s_overlay);
}

void ui_wallpaper_rebind_modal_reset(void)
{
    s_preemption_waiting = false;
    s_preemption_aborted = false;
    ui_global_settings_bridge_set_wallpaper_modal_abort_callback(
        NULL, NULL);
    destroy_modal();
    ui_global_settings_sheet_set_modal_blocked(false);
    s_state_sequence = 0U;
    s_state_seen = false;
}

bool ui_wallpaper_rebind_modal_visible(void)
{
    return valid(s_overlay);
}
