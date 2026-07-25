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

static void select_cb(lv_event_t *event)
{
    const wallpaper_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    const uintptr_t value =
        (uintptr_t)lv_obj_get_user_data(lv_event_get_current_target(event));
    if (callbacks != NULL && callbacks->select != NULL && value > 0U) {
        callbacks->select((uint8_t)(value - 1U), callbacks->context);
    }
}

static void close_cb(lv_event_t *event)
{
    const wallpaper_view_callbacks_t *callbacks = lv_event_get_user_data(event);
    if (callbacks != NULL && callbacks->close != NULL) {
        callbacks->close(callbacks->context);
    }
}

bool wallpaper_view_render_icon(lv_obj_t *parent)
{
    if (parent == NULL) {
        return false;
    }
    lv_obj_t *image = lv_image_create(parent);
    lv_image_set_src(image, s_images[0]);
    lv_obj_set_size(image, 150, 150);
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_COVER);
    lv_obj_center(image);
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

        lv_obj_t *image = lv_image_create(card);
        lv_image_set_src(image, s_images[index]);
        lv_obj_set_size(image, 136, 136);
        lv_image_set_inner_align(image, LV_IMAGE_ALIGN_COVER);
        lv_obj_center(image);
        lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_add_event_cb(parent, close_cb, LV_EVENT_LONG_PRESSED,
                        (void *)callbacks);
    return true;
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
    lv_obj_add_event_cb(image, close_cb, LV_EVENT_LONG_PRESSED,
                        (void *)callbacks);
    return true;
}
