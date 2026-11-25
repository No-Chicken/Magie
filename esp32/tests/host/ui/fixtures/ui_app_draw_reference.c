/* Frozen full-replay renderer from 01d5f5d0f6e19aa5bc138fe7aa9ec5fca7fe1df0.
 * Keep independent of production prefix selection for pixel equivalence. */
#include "lvgl.h"
#include "tinyrt_runtime.h"
#define ui_app_draw_frame reference_draw_frame
#define ui_app_draw_frame_region reference_draw_frame_region
void reference_draw_frame_region(lv_obj_t *canvas, const tinyrt_frame_t *frame,
                                 int32_t width, int32_t height, const lv_area_t *region);
#include "ui_fonts.h"

static const lv_font_t *text_font(int32_t px)
{
    ui_font_role_t role = px == 18 ? UI_FONT_ROLE_CAPTION :
                          px == 36 ? UI_FONT_ROLE_TITLE :
                          px == 48 ? UI_FONT_ROLE_MENU_TITLE : UI_FONT_ROLE_BODY;
    return ui_font_get(role)->font;
}

void ui_app_draw_frame(lv_obj_t *canvas, const tinyrt_frame_t *frame,
                       int32_t width, int32_t height)
{
    ui_app_draw_frame_region(canvas, frame, width, height, NULL);
}

void ui_app_draw_frame_region(lv_obj_t *canvas, const tinyrt_frame_t *frame,
                              int32_t width, int32_t height, const lv_area_t *region)
{
    lv_layer_t layer;
    /* LVGL queues draw tasks until finish_layer: keep descriptor alive throughout. */
    lv_image_dsc_t image = {0};
    lv_canvas_init_layer(canvas, &layer);
    if (region) {
        layer._clip_area = *region;
        layer.phy_clip_area = *region;
    }
    for (uint32_t i = 0; i < frame->count; i++) {
        const tinyrt_draw_command_t *c = &frame->commands[i];
        if (c->kind == TINYRT_DRAW_CLEAR || c->kind == TINYRT_DRAW_RECT ||
            c->kind == TINYRT_DRAW_ROUND_RECT) {
            if (c->kind != TINYRT_DRAW_CLEAR && (c->w <= 0 || c->h <= 0)) continue;
            lv_draw_rect_dsc_t d;
            lv_draw_rect_dsc_init(&d);
            d.bg_color = lv_color_hex(c->rgb);
            d.bg_opa = LV_OPA_COVER;
            if (c->kind == TINYRT_DRAW_ROUND_RECT) d.radius = c->radius;
            lv_area_t area = c->kind == TINYRT_DRAW_CLEAR
                ? (lv_area_t){0, 0, width - 1, height - 1}
                : (lv_area_t){c->x, c->y, c->x + c->w - 1, c->y + c->h - 1};
            lv_draw_rect(&layer, &d, &area);
        } else if (c->kind == TINYRT_DRAW_RGB565) {
            if (c->w < 1 || c->w > 256 || c->h < 1 || c->h > 240 ||
                c->x < 0 || c->y < 0 || c->x > width-c->w || c->y > height-c->h ||
                frame->pixel_bytes != (uint32_t)c->w*(uint32_t)c->h*2u) continue;
            image.header.magic = LV_IMAGE_HEADER_MAGIC;
            image.header.cf = LV_COLOR_FORMAT_RGB565;
            image.header.w = (uint32_t)c->w;
            image.header.h = (uint32_t)c->h;
            image.header.stride = (uint32_t)c->w*2;
            image.data_size = frame->pixel_bytes;
            image.data = frame->pixels;
            lv_draw_image_dsc_t d;
            lv_draw_image_dsc_init(&d);
            d.src = &image;
            lv_area_t area = {c->x,c->y,c->x+c->w-1,c->y+c->h-1};
            lv_draw_image(&layer,&d,&area);
        } else if (c->kind == TINYRT_DRAW_ARC) {
            if (c->start_angle == c->end_angle) continue;
            lv_draw_arc_dsc_t d;
            lv_draw_arc_dsc_init(&d);
            d.center = (lv_point_t){c->x, c->y};
            d.radius = (uint16_t)c->radius;
            d.width = c->thickness;
            d.start_angle = c->start_angle;
            d.end_angle = c->end_angle;
            d.color = lv_color_hex(c->rgb);
            d.opa = LV_OPA_COVER;
            d.rounded = false;
            lv_draw_arc(&layer, &d);
        } else if (c->kind == TINYRT_DRAW_TEXT || c->kind == TINYRT_DRAW_TEXT_BOX) {
            lv_draw_label_dsc_t d;
            lv_draw_label_dsc_init(&d);
            d.color = lv_color_hex(c->rgb);
            d.font = text_font(c->kind == TINYRT_DRAW_TEXT_BOX ? c->font_px : 24);
            d.text = c->text;
            d.text_local = 1;
            lv_area_t area = {c->x, c->y, width - 1, height - 1};
            lv_area_t old_clip = layer._clip_area;
            if (c->kind == TINYRT_DRAW_TEXT_BOX) {
                lv_area_t box = {c->x, c->y, c->x + c->w - 1, c->y + c->h - 1};
                lv_area_t clip = {LV_MAX(old_clip.x1, box.x1), LV_MAX(old_clip.y1, box.y1),
                                  LV_MIN(old_clip.x2, box.x2), LV_MIN(old_clip.y2, box.y2)};
                if (clip.x1 > clip.x2 || clip.y1 > clip.y2) continue;
                layer._clip_area = clip;
                /* Single line. Alignment uses measured glyph advances, not a
                 * guessed character width; the box clips even tall glyphs. */
                lv_point_t size;
                lv_text_get_size(&size, c->text, d.font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
                int32_t x = c->x;
                if (c->align == 1) x += (c->w - size.x) / 2;
                else if (c->align == 2) x += c->w - size.x;
                int32_t y = c->y + (c->h - (int32_t)d.font->line_height) / 2;
                area = (lv_area_t){x, y, x + size.x - 1, y + (int32_t)d.font->line_height - 1};
                d.flag = LV_TEXT_FLAG_EXPAND;
            }
            lv_draw_label(&layer, &d, &area);
            layer._clip_area = old_clip;
        }
    }
    if (!region) {
        lv_canvas_finish_layer(canvas, &layer);
        return;
    }
    /* finish_layer 默认使整个 Canvas 失效。绘制同步结束后只提交实际区域，
     * 避免每个 NES 帧都重新传输静态控件和圆屏剩余部分。 */
    lv_display_t *display = lv_obj_get_display(canvas);
    lv_display_enable_invalidation(display, false);
    lv_canvas_finish_layer(canvas, &layer);
    lv_display_enable_invalidation(display, true);
    lv_area_t coords;
    lv_obj_get_coords(canvas, &coords);
    lv_area_t dirty = {coords.x1 + region->x1, coords.y1 + region->y1,
                       coords.x1 + region->x2, coords.y1 + region->y2};
    lv_obj_invalidate_area(canvas, &dirty);
}
