#include "ui_modal.h"
#include "ui_helpers.h"
#include "ui_icons.h"

lv_obj_t *ui_modal_overlay_create(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(root, 192, 0);
    lv_obj_set_style_text_color(root, lv_color_white(), 0);
    ui_apply_font(root, UI_FONT_ROLE_BODY);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    return root;
}

static lv_obj_t *modal_button(lv_obj_t *root, lv_i18n_key_t key,
    uint32_t color, int x, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *button = ui_button(root, key, cb, user_data);
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button, 140, 56);
    lv_obj_align(button, LV_ALIGN_BOTTOM_MID, x, -64);
    lv_obj_set_style_radius(button, 28, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    ui_disable_transition(button, 0);
    lv_obj_t *label = lv_obj_get_child(button, 0);
    ui_apply_font(label, UI_FONT_ROLE_CAPTION);
    ui_i18n_tag(label, key, UI_FONT_ROLE_CAPTION);
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(label);
    return button;
}

ui_modal_buttons_t ui_modal_buttons_create(lv_obj_t *root,
    lv_i18n_key_t primary_key, uint32_t primary_color,
    lv_event_cb_t primary_cb, lv_event_cb_t cancel_cb, void *user_data,
    bool primary_on_left)
{
    ui_modal_buttons_t widgets;
    widgets.primary = modal_button(root, primary_key, primary_color,
        primary_on_left ? -78 : 78, primary_cb, user_data);
    widgets.cancel = modal_button(root, LV_I18N_TRANSFER_CANCEL,
        UI_MODAL_CANCEL_COLOR, primary_on_left ? 78 : -78, cancel_cb, user_data);
    return widgets;
}

ui_modal_t ui_modal_settings_confirm_create(lv_obj_t *parent,
    lv_i18n_key_t title_key, const char *name, lv_i18n_key_t detail_key,
    lv_i18n_key_t primary_key, lv_event_cb_t primary_cb,
    lv_event_cb_t cancel_cb, void *user_data)
{
    ui_modal_t w = ui_modal_confirm_create(parent, title_key, name, detail_key,
        primary_key, 0xA53E48, primary_cb, cancel_cb, user_data);
    lv_obj_set_style_bg_color(w.root, lv_color_hex(0x101418), 0);
    lv_obj_set_style_bg_opa(w.root, LV_OPA_COVER, 0);
    lv_obj_t *symbol = lv_label_create(w.root);
    lv_label_set_text(symbol, UI_ICON_WARNING);
    lv_obj_set_style_text_font(symbol, &ui_font_settings60, 0);
    lv_obj_set_style_text_color(symbol, lv_color_hex(0xE6C274), 0);
    lv_obj_align(symbol, LV_ALIGN_TOP_MID, 0, 79);
    ui_apply_font(w.title, UI_FONT_ROLE_MENU_ITEM);
    ui_i18n_tag(w.title, title_key, UI_FONT_ROLE_MENU_ITEM);
    lv_obj_set_size(w.title, 350, 42);
    lv_obj_align(w.title, LV_ALIGN_TOP_MID, 0, 158);
    lv_obj_set_size(w.name, 300, 36);
    lv_obj_align(w.name, LV_ALIGN_TOP_MID, 0, 205);
    if (!name) lv_obj_add_flag(w.name, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(w.detail, 320);
    lv_obj_set_style_text_color(w.detail, lv_color_hex(0x999FA9), 0);
    lv_obj_align(w.detail, LV_ALIGN_TOP_MID, 0, name ? 252 : 219);
    lv_obj_t *buttons[] = {w.cancel, w.primary};
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_set_size(buttons[i], 140, 58);
        lv_obj_align(buttons[i], LV_ALIGN_TOP_MID, i ? 78 : -78, 316);
        lv_obj_set_style_radius(buttons[i], 22, 0);
        lv_obj_set_style_bg_color(buttons[i], lv_color_hex(i ? 0xA53E48 : UI_MODAL_CANCEL_COLOR), 0);
        lv_obj_set_style_bg_color(buttons[i], lv_color_hex(0x4A4E55), LV_STATE_PRESSED);
        lv_obj_t *label = lv_obj_get_child(buttons[i], 0);
        ui_apply_font(label, UI_FONT_ROLE_BODY);
        ui_i18n_tag(label, i ? primary_key : LV_I18N_TRANSFER_CANCEL, UI_FONT_ROLE_BODY);
        lv_obj_center(label);
    }
    return w;
}

ui_modal_t ui_modal_confirm_create(lv_obj_t *parent,
    lv_i18n_key_t title_key, const char *name, lv_i18n_key_t detail_key,
    lv_i18n_key_t primary_key, uint32_t primary_color,
    lv_event_cb_t primary_cb, lv_event_cb_t cancel_cb, void *user_data)
{
    ui_modal_t widgets = {0};
    widgets.root = widgets.panel = ui_modal_overlay_create(parent);
    widgets.title = ui_i18n_label(widgets.root, title_key);
    lv_obj_set_size(widgets.title, 300, 54);
    lv_obj_align(widgets.title, LV_ALIGN_TOP_MID, 0, 126);
    lv_obj_set_style_text_align(widgets.title, LV_TEXT_ALIGN_CENTER, 0);
    widgets.name = ui_label(widgets.root, name ? name : "");
    lv_obj_set_size(widgets.name, 294, 54);
    lv_obj_align(widgets.name, LV_ALIGN_TOP_MID, 0, 190);
    lv_obj_set_style_text_align(widgets.name, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(widgets.name, LV_LABEL_LONG_MODE_DOTS);
    widgets.detail = ui_i18n_label(widgets.root, detail_key);
    ui_apply_font(widgets.detail, UI_FONT_ROLE_CAPTION);
    ui_i18n_tag(widgets.detail, detail_key, UI_FONT_ROLE_CAPTION);
    lv_obj_set_width(widgets.detail, 292);
    lv_obj_align(widgets.detail, LV_ALIGN_TOP_MID, 0, 252);
    lv_obj_set_style_text_align(widgets.detail, LV_TEXT_ALIGN_CENTER, 0);
    ui_modal_buttons_t buttons = ui_modal_buttons_create(widgets.root,
        primary_key, primary_color, primary_cb, cancel_cb, user_data, false);
    widgets.primary = buttons.primary;
    widgets.cancel = buttons.cancel;
    return widgets;
}
