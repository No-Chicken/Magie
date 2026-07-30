#include "ui_helpers.h"
#include "ui_fonts.h"

void ui_style_screen(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x101418), 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(screen, UI_FONT_DEFAULT, 0);
}

lv_obj_t *ui_title(lv_obj_t *parent, lv_i18n_key_t key)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, lv_i18n_get(key));
    lv_obj_set_style_text_font(label, UI_FONT_DEFAULT, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0xFFFFFF), 0);
    return label;
}

lv_obj_t *ui_label(lv_obj_t *parent, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, UI_FONT_DEFAULT, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0xFFFFFF), 0);
    return label;
}

lv_obj_t *ui_button(lv_obj_t *parent, lv_i18n_key_t key, lv_event_cb_t cb, void *user)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 160, 56);
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);
    }
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, lv_i18n_get(key));
    lv_obj_set_style_text_font(label, UI_FONT_DEFAULT, 0);
    lv_obj_center(label);
    return btn;
}
