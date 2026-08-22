#include "ui_wallpaper_rebind_modal.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "lvgl.h"
#include "ui_metrics.h"

static lv_obj_t *s_overlay;
static lv_obj_t *s_code;
static lv_obj_t *s_countdown;
static uint32_t s_command_sequence;
static uint32_t s_state_sequence;
static bool s_state_seen;
static bool s_dismissed;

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
    if (state == NULL ||
        (state->rebind_state != APP_UI_WALLPAPER_REBIND_ARMED &&
         state->rebind_state != APP_UI_WALLPAPER_REBIND_PAIRING)) {
        return false;
    }
    return state->rebind_seconds_remaining >= 1U &&
           state->rebind_seconds_remaining <= 30U &&
           passkey_valid(state->passkey_text);
}

static lv_obj_t *create_label(
    lv_obj_t *parent, const char *text, int32_t y, lv_color_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    if (label == NULL) {
        return NULL;
    }
    lv_obj_set_width(label, 260);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_text(label, text);
    return label;
}

static void destroy_popup(void)
{
    if (valid(s_overlay)) {
        lv_obj_delete(s_overlay);
    }
    s_overlay = NULL;
    s_code = NULL;
    s_countdown = NULL;
}

static bool post_cancel(void)
{
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_REBIND_CANCEL);
    ++s_command_sequence;
    if (s_command_sequence == 0U) {
        ++s_command_sequence;
    }
    command.sequence = s_command_sequence;
    return app_ui_command_post(&command) == ESP_OK;
}

static void close_event_cb(lv_event_t *event)
{
    if (event == NULL || lv_event_get_code(event) != LV_EVENT_CLICKED ||
        s_dismissed || !post_cancel()) {
        return;
    }
    s_dismissed = true;
    if (valid(s_overlay)) {
        lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
    }
}

static bool create_popup(void)
{
    if (valid(s_overlay)) {
        return true;
    }
    destroy_popup();
    s_overlay = lv_obj_create(lv_layer_top());
    if (s_overlay == NULL) {
        return false;
    }
    lv_obj_set_size(s_overlay, ui_metrics_width(), ui_metrics_height());
    lv_obj_center(s_overlay);
    lv_obj_remove_flag(
        s_overlay, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(s_overlay, 0, 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_overlay, 0, 0);
    lv_obj_set_style_pad_all(s_overlay, 0, 0);

    lv_obj_t *pane = lv_obj_create(s_overlay);
    if (pane == NULL) {
        destroy_popup();
        return false;
    }
    lv_obj_set_size(pane, 328, 184);
    lv_obj_align(pane, LV_ALIGN_TOP_MID, 0, 42);
    lv_obj_remove_flag(pane, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(pane, 22, 0);
    lv_obj_set_style_bg_color(pane, lv_color_hex(0x121B2E), 0);
    lv_obj_set_style_bg_opa(pane, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(pane, lv_color_hex(0x405274), 0);
    lv_obj_set_style_border_width(pane, 1, 0);
    lv_obj_set_style_pad_all(pane, 0, 0);

    lv_obj_t *close = lv_button_create(pane);
    if (close == NULL) {
        destroy_popup();
        return false;
    }
    lv_obj_set_size(close, 42, 42);
    lv_obj_align(close, LV_ALIGN_TOP_MID, 135, 8);
    lv_obj_set_style_radius(close, 21, 0);
    lv_obj_set_style_bg_color(close, lv_color_hex(0x26334B), 0);
    lv_obj_set_style_bg_opa(close, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(close, 0, 0);
    lv_obj_add_event_cb(close, close_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *close_label = lv_label_create(close);
    if (close_label == NULL) {
        destroy_popup();
        return false;
    }
    lv_label_set_text(close_label, "X");
    lv_obj_set_style_text_color(close_label, lv_color_white(), 0);
    lv_obj_center(close_label);

    if (create_label(pane, "Pair new device", 24, lv_color_white()) ==
        NULL) {
        destroy_popup();
        return false;
    }
    s_code = create_label(pane, "", 68, lv_color_hex(0x8CB9FF));
    s_countdown = create_label(pane, "", 108, lv_color_white());
    if (s_code == NULL || s_countdown == NULL ||
        create_label(pane, "Confirm on your phone", 142,
                     lv_color_hex(0xB9C5DC)) == NULL) {
        destroy_popup();
        return false;
    }
    lv_obj_move_foreground(s_overlay);
    return true;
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
        destroy_popup();
        s_dismissed = false;
        return;
    }
    if (s_dismissed || !create_popup()) {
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
    destroy_popup();
    s_state_sequence = 0U;
    s_state_seen = false;
    s_dismissed = false;
}

bool ui_wallpaper_rebind_modal_visible(void)
{
    return valid(s_overlay) && !s_dismissed;
}
