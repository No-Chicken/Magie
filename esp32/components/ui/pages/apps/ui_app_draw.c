#include "ui_app_draw.h"
#include "ui_app_draw_rows.h"
#include "ui_fonts.h"
#include "app_perf.h"
#include "app_frame.h"
#include "tinyrt_gfx.h"
#include <string.h>
#include <stdlib.h>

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

/* Canvas 与独占条带共用 Host 字形回调，所有 LVGL 绘制都在 UI 线程。 */
static void native_text(void *ctx,uint16_t *pixels,uint32_t stride,uint32_t width,
                        uint32_t height,uint32_t y,uint32_t rows,
                        const tinyrt_gfx_text_t *text,const char *value,
                        const tinyrt_gfx_damage_t *clip,uint32_t scale)
{
    (void)height;
    char owned_text[64];
    uint32_t length=LV_MIN(text->length,63u);
    memcpy(owned_text,value,length);owned_text[length]=0;
    value=owned_text;
    lv_draw_buf_t buf;
    lv_draw_buf_init(&buf,width,rows,LV_COLOR_FORMAT_RGB565,stride*2,pixels,stride*2*rows);
    lv_layer_t layer;
    lv_layer_init(&layer);
    layer.color_format=LV_COLOR_FORMAT_RGB565;
    layer.draw_buf=&buf;
    layer.buf_area=(lv_area_t){0,(int32_t)y,(int32_t)width-1,(int32_t)(y+rows)-1};
    layer._clip_area=(lv_area_t){clip->x,clip->y,clip->x+clip->w-1,clip->y+clip->h-1};
    lv_area_t box={text->x*(int32_t)scale,text->y*(int32_t)scale,
                   (text->x+text->w)*(int32_t)scale-1,(text->y+text->h)*(int32_t)scale-1};
    /* 旧 TEXT 不裁掉字体行高；TEXT_BOX 和新文本记录严格裁剪到指定框。 */
    if(text->align&0x80000000u)box.y2=(int32_t)(y+rows)-1;
    layer._clip_area.x1=LV_MAX(layer._clip_area.x1,LV_MAX(box.x1,0));
    layer._clip_area.x2=LV_MIN(layer._clip_area.x2,LV_MIN(box.x2,(int32_t)width-1));
    layer._clip_area.y1=LV_MAX(layer._clip_area.y1,LV_MAX(box.y1,(int32_t)y));
    layer._clip_area.y2=LV_MIN(layer._clip_area.y2,LV_MIN(box.y2,(int32_t)(y+rows)-1));
    if(layer._clip_area.x1>layer._clip_area.x2 || layer._clip_area.y1>layer._clip_area.y2)return;
    layer.phy_clip_area=layer._clip_area;
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font=text_font((int32_t)(text->font_px*scale));
    uint32_t color=text->color;
    d.color=(color&0x80000000u) ? lv_color_hex(color&0xffffffu) :
        lv_color_make((uint8_t)(((color>>11)&31)*255/31),
                          (uint8_t)(((color>>5)&63)*255/63),(uint8_t)((color&31)*255/31));
    d.text=value;d.text_local=1;d.flag=LV_TEXT_FLAG_EXPAND;
    lv_point_t size;
    lv_text_get_size(&size,value,d.font,0,0,LV_COORD_MAX,LV_TEXT_FLAG_EXPAND);
    int32_t x=text->x*(int32_t)scale,w=text->w*(int32_t)scale;
    uint32_t align=text->align&0x7fffffffu;
    if(align==1)x+=(w-size.x)/2;else if(align==2)x+=w-size.x;
    int32_t ty=text->y*(int32_t)scale+(text->h*(int32_t)scale-(int32_t)d.font->line_height)/2;
    if(text->align&0x80000000u)ty=text->y*(int32_t)scale;
    lv_area_t area={x,ty,x+size.x-1,ty+(int32_t)d.font->line_height-1};
    lv_draw_label(&layer,&d,&area);
    layer.all_tasks_added=true;
    while(layer.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        if(!lv_draw_dispatch_layer((lv_display_t *)ctx,&layer)) {
            lv_draw_wait_for_finish();lv_draw_dispatch_request();
        }
    }
}
bool ui_app_draw_native_frame(lv_obj_t *canvas,const tinyrt_frame_t *frame,int32_t width,int32_t height,bool force_full)
{
    lv_draw_buf_t *buf=lv_canvas_get_draw_buf(canvas);
    if(!buf || buf->header.cf!=LV_COLOR_FORMAT_RGB565)return false;
    lv_area_t dirty={0,0,width-1,height-1};
    if(frame->damage_count && !force_full) {
        dirty=(lv_area_t){width,height,-1,-1};
        for(uint32_t i=0;i<frame->damage_count;i++) {
            const tinyrt_gfx_damage_t *d=&frame->damage[i];
            dirty.x1=LV_MIN(dirty.x1,d->x);dirty.y1=LV_MIN(dirty.y1,d->y);
            dirty.x2=LV_MAX(dirty.x2,d->x+d->w-1);dirty.y2=LV_MAX(dirty.y2,d->y+d->h-1);
        }
        dirty.x1=LV_MAX(dirty.x1,0);dirty.y1=LV_MAX(dirty.y1,0);
        dirty.x2=LV_MIN(dirty.x2,width-1);dirty.y2=LV_MIN(dirty.y2,height-1);
    }
    if(dirty.x1>dirty.x2 || dirty.y1>dirty.y2)return false;
    uint32_t region_width=(uint32_t)(dirty.x2-dirty.x1+1);
    int64_t started=app_perf_now();
    uint32_t strip_rows=32;
    uint8_t *strip=app_frame_scratch_alloc_rows(buf->header.stride,&strip_rows);

    int32_t first_changed=height,last_changed=-1;
    uint32_t changed_rows=0;
    /* 完整记录从条带底图重放，再逐行比较最终像素。默认 clear 不会把
     * 未变化的行标成 dirty；透明增量则使用原画布作为底图。 */
    for(int32_t y=dirty.y1;y<=dirty.y2;y+=(int32_t)strip_rows) {
        uint32_t rows=(uint32_t)LV_MIN((int32_t)strip_rows,dirty.y2-y+1);
        uint8_t *pixels=lv_draw_buf_goto_xy(buf,0,(uint32_t)y);
        uint8_t *target=strip ? strip : pixels;
        if(strip && (frame->gfx_flags&TINYRT_GFX_KEEP_PREVIOUS))
            for(uint32_t row=0;row<rows;row++)
                memcpy(strip+(size_t)row*buf->header.stride+(size_t)dirty.x1*2,
                       pixels+(size_t)row*buf->header.stride+(size_t)dirty.x1*2,(size_t)region_width*2);
        if(tinyrt_gfx_render_region(frame,(uint16_t *)target,buf->header.stride/2,(uint32_t)width,
                                  (uint32_t)height,(uint32_t)dirty.x1,(uint32_t)y,region_width,rows,
                                  native_text,lv_obj_get_display(canvas))) {
            app_frame_scratch_free(strip);return false;
        }
        if(!strip) {
            first_changed=LV_MIN(first_changed,y);last_changed=y+(int32_t)rows-1;
            changed_rows+=rows;continue;
        }
        uint8_t changed[32];
        changed_rows+=ui_app_draw_commit_region_rows(pixels,strip,buf->header.stride,(uint32_t)dirty.x1,region_width,rows,changed);
        for(uint32_t row=0;row<rows;row++) {
            if(!changed[row])continue;
            first_changed=LV_MIN(first_changed,y+(int32_t)row);
            last_changed=y+(int32_t)row;
        }
    }
    app_frame_scratch_free(strip);
    app_perf_sample(APP_PERF_NATIVE_STRIP,started,changed_rows*region_width*2);
    if(last_changed<0)return true;
    dirty.y1=first_changed;dirty.y2=last_changed;
    lv_draw_buf_flush_cache(buf,&dirty);
    lv_area_t coords;lv_obj_get_coords(canvas,&coords);
    dirty.x1+=coords.x1;dirty.x2+=coords.x1;dirty.y1+=coords.y1;dirty.y2+=coords.y1;
    lv_obj_invalidate_area(canvas,&dirty);
    return true;
}

bool ui_app_draw_native_strip(const tinyrt_frame_t *frame,uint16_t *pixels,uint32_t stride,
                              uint32_t width,uint32_t height,uint32_t y,uint32_t rows,
                              lv_display_t *display)
{
    return tinyrt_gfx_render_region(frame,pixels,stride,width,height,0,y,width,rows,
                                    native_text,display)==TINYRT_OK;
}
bool ui_app_draw_native_region(const tinyrt_frame_t *frame,uint16_t *pixels,uint32_t stride,
                               uint32_t width,uint32_t height,uint32_t x,uint32_t y,
                               uint32_t region_width,uint32_t rows,lv_display_t *display)
{
    return tinyrt_gfx_render_region(frame,pixels,stride,width,height,x,y,region_width,rows,
                                    native_text,display)==TINYRT_OK;
}
bool ui_app_draw_native_prepared_region(const tinyrt_gfx_render_context_t *prepared,
    uint16_t *pixels,uint32_t stride,uint32_t x,uint32_t y,uint32_t width,uint32_t rows,
    lv_display_t *display)
{
    return tinyrt_gfx_render_context_region(prepared,pixels,stride,x,y,width,rows,
                                           native_text,display)==TINYRT_OK;
}

void ui_app_draw_frame(lv_obj_t *canvas, const tinyrt_frame_t *frame,
                       int32_t width, int32_t height)
{
    ui_app_draw_frame_region(canvas, frame, width, height, NULL);
}

void ui_app_draw_frame_region(lv_obj_t *canvas, const tinyrt_frame_t *frame,
                              int32_t width, int32_t height, const lv_area_t *region)
{
    if(frame->gfx_bytes) { (void)ui_app_draw_native_frame(canvas,frame,width,height,false); return; }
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
