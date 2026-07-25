#include "wallpaper_view.h"

#include <stddef.h>
#include <stdint.h>

#include "ui_fonts.h"
#include "wallpaper_assets.h"

static const lv_image_dsc_t *const s_images[] = {
    &wallpaper_asset_aurora,
    &wallpaper_asset_sunset,
    &wallpaper_asset_ocean,
    &wallpaper_asset_bloom,
};
static lv_obj_t *s_hold_arc;
static lv_obj_t *s_hold_target;
static const wallpaper_view_callbacks_t *s_hold_callbacks;

static void style_photo_tile(lv_obj_t *tile, lv_color_t color,
                             lv_opa_t opacity)
{
    lv_obj_remove_flag(
        tile, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(tile, 14, 0);
    lv_obj_set_style_bg_color(tile, color, 0);
    lv_obj_set_style_bg_opa(tile, opacity, 0);
    lv_obj_set_style_border_color(tile, lv_color_white(), 0);
    lv_obj_set_style_border_width(tile, 4, 0);
    lv_obj_set_style_border_opa(tile, opacity, 0);
    lv_obj_set_style_pad_all(tile, 0, 0);
}

static void select_cb(lv_event_t *event)
{
    const wallpaper_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    const uintptr_t value =
        (uintptr_t)lv_obj_get_user_data(lv_event_get_current_target(event));
    if (callbacks != NULL && callbacks->select != NULL && value > 0U) {
        callbacks->select((uint8_t)(value - 1U), callbacks->context);
    }
}

static void hold_event_cb(lv_event_t *event)
{
    const wallpaper_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    if (callbacks == NULL) {
        return;
    }
    switch (lv_event_get_code(event)) {
        case LV_EVENT_PRESSED:
            callbacks->hold_begin(callbacks->context);
            break;
        case LV_EVENT_RELEASED:
            callbacks->hold_release(callbacks->context);
            break;
        default:
            callbacks->hold_cancel(callbacks->context);
            break;
    }
}

static void register_hold_events(
    lv_obj_t *target, const wallpaper_view_callbacks_t *callbacks)
{
    (void)lv_obj_remove_event_cb_with_user_data(
        target, hold_event_cb, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_PRESSED, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_RELEASED, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_PRESS_LOST, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_INDEV_RESET, (void *)callbacks);
    lv_obj_add_event_cb(
        target, hold_event_cb, LV_EVENT_CANCEL, (void *)callbacks);
}

static void remember_hold_target(
    lv_obj_t *target, const wallpaper_view_callbacks_t *callbacks)
{
    s_hold_target = target;
    s_hold_callbacks = callbacks;
}

static void unregister_hold_target(void)
{
    if (s_hold_target != NULL && s_hold_callbacks != NULL &&
        lv_obj_is_valid(s_hold_target)) {
        (void)lv_obj_remove_event_cb_with_user_data(
            s_hold_target, hold_event_cb, (void *)s_hold_callbacks);
    }
    s_hold_target = NULL;
    s_hold_callbacks = NULL;
}

static bool create_hold_arc(lv_obj_t *parent)
{
    s_hold_arc = lv_arc_create(parent);
    if (s_hold_arc == NULL) {
        return false;
    }
    lv_obj_set_size(s_hold_arc, 420, 420);
    lv_obj_center(s_hold_arc);
    lv_obj_remove_flag(s_hold_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(
        s_hold_arc, NULL, LV_PART_KNOB | LV_STATE_ANY);
    lv_arc_set_range(s_hold_arc, 0, 100);
    lv_arc_set_rotation(s_hold_arc, 270);
    lv_arc_set_value(s_hold_arc, 0);
    lv_obj_set_style_arc_opa(
        s_hold_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(
        s_hold_arc, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        s_hold_arc, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(
        s_hold_arc, true, LV_PART_INDICATOR);
    lv_obj_add_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
    return true;
}

bool wallpaper_view_render_icon(lv_obj_t *parent)
{
    if (parent == NULL) {
        return false;
    }
    lv_obj_t *back_tile = lv_obj_create(parent);
    if (back_tile == NULL) {
        return false;
    }
    lv_obj_set_size(back_tile, 92, 72);
    lv_obj_align(back_tile, LV_ALIGN_CENTER, -10, -10);
    style_photo_tile(
        back_tile, lv_color_hex(0x8CB9FF), LV_OPA_60);

    lv_obj_t *front_tile = lv_obj_create(parent);
    if (front_tile == NULL) {
        lv_obj_delete(back_tile);
        return false;
    }
    lv_obj_set_size(front_tile, 92, 72);
    lv_obj_align(front_tile, LV_ALIGN_CENTER, 10, 10);
    style_photo_tile(
        front_tile, lv_color_hex(0x355DA8), LV_OPA_COVER);
    return true;
}

bool wallpaper_view_render_gallery(lv_obj_t *parent,
                                   const wallpaper_view_callbacks_t *callbacks)
{
    if (parent == NULL || callbacks == NULL) {
        return false;
    }
    lv_obj_t *title = lv_label_create(parent);
    lv_label_set_text(title, "Wallpaper");
    lv_obj_set_style_text_font(title, UI_FONT_22, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 42);

    static const int16_t centers[4][2] = {
        {155, 174}, {311, 174}, {155, 326}, {311, 326},
    };
    for (uint8_t index = 0U; index < 4U; ++index) {
        lv_obj_t *card = lv_obj_create(parent);
        lv_obj_set_size(card, 136, 136);
        lv_obj_set_pos(card, centers[index][0] - 68, centers[index][1] - 68);
        lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(card, 22, 0);
        lv_obj_set_style_clip_corner(card, true, 0);
        lv_obj_set_style_border_width(card, 0, 0);
        lv_obj_set_style_pad_all(card, 0, 0);
        lv_obj_set_user_data(card, (void *)(uintptr_t)(index + 1U));
        lv_obj_add_event_cb(card, select_cb, LV_EVENT_CLICKED, (void *)callbacks);
        register_hold_events(card, callbacks);

        lv_obj_t *image = lv_image_create(card);
        lv_image_set_src(image, s_images[index]);
        lv_obj_set_size(image, 136, 136);
        lv_image_set_inner_align(image, LV_IMAGE_ALIGN_COVER);
        lv_obj_center(image);
        lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    }
    register_hold_events(parent, callbacks);
    remember_hold_target(parent, callbacks);
    return create_hold_arc(parent);
}

bool wallpaper_view_render_fullscreen(
    lv_obj_t *parent, uint8_t selected_index,
    const wallpaper_view_callbacks_t *callbacks)
{
    if (parent == NULL || callbacks == NULL || selected_index >= 4U) {
        return false;
    }
    lv_obj_t *image = lv_image_create(parent);
    lv_image_set_src(image, s_images[selected_index]);
    lv_obj_set_size(image, 464, 464);
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_COVER);
    lv_obj_center(image);
    lv_obj_add_flag(image, LV_OBJ_FLAG_CLICKABLE);
    register_hold_events(image, callbacks);
    remember_hold_target(image, callbacks);
    return create_hold_arc(parent);
}

void wallpaper_view_set_hold_progress(bool active, uint8_t percent)
{
    if (s_hold_arc == NULL || !lv_obj_is_valid(s_hold_arc)) {
        return;
    }
    if (percent > 100U) {
        percent = 100U;
    }
    lv_arc_set_value(s_hold_arc, percent);
    if (active) {
        lv_obj_remove_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_hold_arc);
    } else {
        lv_obj_add_flag(s_hold_arc, LV_OBJ_FLAG_HIDDEN);
    }
}

void wallpaper_view_stop(void)
{
    unregister_hold_target();
    s_hold_arc = NULL;
}
