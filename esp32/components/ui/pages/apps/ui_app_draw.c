#include "ui_app_draw.h"
#include "ui_fonts.h"
#include <string.h>

static const lv_font_t *text_font(int32_t px)
{
    ui_font_role_t role = px == 18 ? UI_FONT_ROLE_CAPTION :
                          px == 36 ? UI_FONT_ROLE_TITLE :
                          px == 48 ? UI_FONT_ROLE_MENU_TITLE : UI_FONT_ROLE_BODY;
    return ui_font_get(role)->font;
}

static bool valid_rgb565(const tinyrt_draw_command_t *c, const tinyrt_frame_t *frame,
                         int32_t width, int32_t height)
{
    bool scaled=c->kind==TINYRT_DRAW_RGB565_SCALED;
    int32_t sw=scaled?c->source_w:c->w,sh=scaled?c->source_h:c->h;
    return (scaled || c->kind==TINYRT_DRAW_RGB565) &&
           sw >= 1 && sw <= 256 && sh >= 1 && sh <= 240 && c->w>=1 && c->h>=1 &&
           c->x >= 0 && c->y >= 0 && c->x <= width-c->w && c->y <= height-c->h &&
           frame->pixel_bytes == (uint32_t)sw*(uint32_t)sh*2u;
}

/* 在 Host 按目标像素精确取最近邻，避免 Guest 生成更大的帧或 Q8 缩放
 * 的尺寸舍入。写入前完成已有绘制任务，随后重新建层保留控件叠加顺序。 */
static void scaled_pixels(lv_obj_t *canvas,const tinyrt_frame_t *frame,
                          const tinyrt_draw_command_t *c,const lv_area_t *region)
{
    lv_draw_buf_t *buf=lv_canvas_get_draw_buf(canvas);
    if (!buf || buf->header.cf!=LV_COLOR_FORMAT_RGB565 || buf->header.w<(uint32_t)(c->x+c->w) ||
        buf->header.h<(uint32_t)(c->y+c->h)) return;
    lv_area_t area={c->x,c->y,c->x+c->w-1,c->y+c->h-1};
    if (region) {
        area.x1=LV_MAX(area.x1,region->x1);area.x2=LV_MIN(area.x2,region->x2);
        area.y1=LV_MAX(area.y1,region->y1);area.y2=LV_MIN(area.y2,region->y2);
    }
    if (area.x1>area.x2 || area.y1>area.y2) return;
    uint16_t columns[466];
    if (area.x2-area.x1>=466) return;
    for (int32_t x=area.x1;x<=area.x2;++x)
        columns[x-area.x1]=(uint16_t)((x-c->x)*c->source_w/c->w);
    int32_t previous_source_y=-1;
    const uint8_t *previous_row=NULL;
    size_t row_bytes=(size_t)(area.x2-area.x1+1)*2;
    for (int32_t y=area.y1;y<=area.y2;++y) {
        int32_t source_y=(y-c->y)*c->source_h/c->h;
        const uint8_t *source=frame->pixels+source_y*c->source_w*2;
        uint8_t *dest=(uint8_t *)lv_draw_buf_goto_xy(buf,(uint32_t)area.x1,(uint32_t)y);
        /* 最近邻放大时相邻目标行经常相同；复用已展开的行，减少图源读取与逐像素索引。
         * 首行仍按原始缩放坐标计算，裁剪区域外的像素不参与复制。 */
        if(source_y==previous_source_y) memcpy(dest,previous_row,row_bytes);
        else {
            for (int32_t x=area.x1;x<=area.x2;++x) {
                unsigned index=(unsigned)columns[x-area.x1]*2;
                unsigned out=(unsigned)(x-area.x1)*2;
                dest[out]=source[index];dest[out+1]=source[index+1];
            }
        }
        previous_source_y=source_y;previous_row=dest;
    }
    lv_draw_buf_flush_cache(buf,&area);
}

static uint32_t covered_prefix(const tinyrt_frame_t *frame, int32_t width, int32_t height,
                               const lv_area_t *region, const lv_area_t *buffer)
{
    if (!region || region->x1 > region->x2 || region->y1 > region->y2 ||
        region->x1 < 0 || region->y1 < 0 || region->x2 >= width || region->y2 >= height ||
        region->x1 < buffer->x1 || region->y1 < buffer->y1 ||
        region->x2 > buffer->x2 || region->y2 > buffer->y2) return 0;
    uint32_t first = 0;
    int32_t image_width = 0, image_height = 0;
    for (uint32_t i = 0; i < frame->count; i++) {
        const tinyrt_draw_command_t *c = &frame->commands[i];
        if (!valid_rgb565(c, frame, width, height)) continue;
        /* 队列中的图像共用描述符；不同尺寸仍完整重放，保持原有行为。 */
        if (image_width && (c->w != image_width || c->h != image_height)) return 0;
        image_width = c->w;
        image_height = c->h;
        if (region->x1 >= c->x && region->y1 >= c->y &&
            region->x2 <= c->x+c->w-1 && region->y2 <= c->y+c->h-1) first = i;
    }
    /* RGB565 无 alpha，默认图像绘制不变换且完全不透明。
     * 最后一个覆盖区域的图像可消去前序命令，后续叠加仍按原序绘制。 */
    return first;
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
    uint32_t first = covered_prefix(frame, width, height, region, &layer.buf_area);
    if (region) {
        layer._clip_area = *region;
        layer.phy_clip_area = *region;
    }
    for (uint32_t i = first; i < frame->count; i++) {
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
        } else if (c->kind == TINYRT_DRAW_RGB565_SCALED) {
            if (!valid_rgb565(c,frame,width,height)) continue;
            lv_display_t *display=lv_obj_get_display(canvas);
            lv_display_enable_invalidation(display,false);
            lv_canvas_finish_layer(canvas,&layer);
            lv_display_enable_invalidation(display,true);
            scaled_pixels(canvas,frame,c,region);
            lv_canvas_init_layer(canvas,&layer);
            if (region) {layer._clip_area=*region;layer.phy_clip_area=*region;}
        } else if (c->kind == TINYRT_DRAW_RGB565) {
            if (!valid_rgb565(c, frame, width, height)) continue;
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
