#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "lv_i18n.h"

#define UI_MODAL_CANCEL_COLOR 0x34373Cu
#define UI_MODAL_DANGER_COLOR 0x924737u
#define UI_MODAL_PRIMARY_COLOR 0x389BFFu

typedef struct {
    lv_obj_t *primary;
    lv_obj_t *cancel;
} ui_modal_buttons_t;

typedef struct {
    lv_obj_t *root;
    lv_obj_t *panel; /* Content is placed directly on the Home-style overlay. */
    lv_obj_t *title;
    lv_obj_t *name;
    lv_obj_t *detail;
    lv_obj_t *primary;
    lv_obj_t *cancel;
} ui_modal_t;

/* The caller owns the widgets and callbacks. No service action or automatic
 * close is performed here. Pass a screen or layer, never a clipped card. */
lv_obj_t *ui_modal_overlay_create(lv_obj_t *parent);
ui_modal_buttons_t ui_modal_buttons_create(lv_obj_t *root,
    lv_i18n_key_t primary_key, uint32_t primary_color,
    lv_event_cb_t primary_cb, lv_event_cb_t cancel_cb, void *user_data,
    bool primary_on_left);
ui_modal_t ui_modal_confirm_create(lv_obj_t *parent,
    lv_i18n_key_t title_key, const char *name, lv_i18n_key_t detail_key,
    lv_i18n_key_t primary_key, uint32_t primary_color,
    lv_event_cb_t primary_cb, lv_event_cb_t cancel_cb, void *user_data);

/* 与恢复出厂设置一致的实色确认页；name 为 NULL 时不占用名称行。 */
ui_modal_t ui_modal_settings_confirm_create(lv_obj_t *parent,
    lv_i18n_key_t title_key, const char *name, lv_i18n_key_t detail_key,
    lv_i18n_key_t primary_key, lv_event_cb_t primary_cb,
    lv_event_cb_t cancel_cb, void *user_data);
