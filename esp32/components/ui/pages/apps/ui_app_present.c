#include "ui_app_present.h"
#include "ui_app_draw.h"
#include "app_frame.h"
#include "bsp_display.h"
#include "app_perf.h"
#include <string.h>

#if defined(ESP_PLATFORM) || defined(UI_APP_PRESENT_TEST)
static lv_obj_t *owner;
static lv_display_t *owner_display;
static bool visible_children(lv_obj_t *root)
{
    for(uint32_t i=0;i<lv_obj_get_child_count(root);i++)
        if(!lv_obj_has_flag(lv_obj_get_child(root,(int32_t)i),LV_OBJ_FLAG_HIDDEN))return true;
    return false;
}
static void draw_back(lv_display_t *display,lv_obj_t *back,uint16_t *pixels,
                       uint32_t width,uint32_t stride,uint32_t y,uint32_t rows)
{
    lv_draw_buf_t buf;
    lv_draw_buf_init(&buf,width,rows,LV_COLOR_FORMAT_RGB565,stride,pixels,stride*rows);
    lv_layer_t layer;lv_layer_init(&layer);
    layer.draw_buf=&buf;layer.color_format=LV_COLOR_FORMAT_RGB565;
    layer.buf_area=(lv_area_t){0,(int32_t)y,(int32_t)width-1,(int32_t)(y+rows)-1};
    layer._clip_area=layer.buf_area;layer.phy_clip_area=layer.buf_area;
    lv_obj_redraw(&layer,back);layer.all_tasks_added=true;
    while(layer.draw_task_head){
        lv_draw_dispatch_wait_for_request();
        if(!lv_draw_dispatch_layer(display,&layer)){
            lv_draw_wait_for_finish();lv_draw_dispatch_request();
        }
    }
}
void ui_app_present_stop(lv_obj_t *canvas)
{
    if(owner && (!canvas || owner==canvas)) {
        if(bsp_display_direct_end(owner_display)==ESP_OK) {owner=NULL;owner_display=NULL;}
    }
}
bool ui_app_present_frame(lv_obj_t *canvas,lv_obj_t *back,const tinyrt_frame_t *frame,
                          int32_t width,int32_t height,bool force_full)
{
    if(!canvas || !back || !frame || width<=0 || height<=0 || (width&1) || (height&1))return false;
    lv_display_t *display=lv_obj_get_display(canvas);
    if(!bsp_display_direct_enabled_get() || !frame->gfx_bytes || frame->gfx_flags || !frame->count ||
       frame->commands[0].kind!=TINYRT_DRAW_RASTER ||
       lv_display_get_screen_loading(display) ||
       visible_children(lv_display_get_layer_top(display)) ||
       visible_children(lv_display_get_layer_sys(display))) {
        ui_app_present_stop(canvas);return false;
    }
    lv_obj_t *screen=lv_obj_get_parent(canvas);
    for(uint32_t i=0;i<lv_obj_get_child_count(screen);i++) {
        lv_obj_t *child=lv_obj_get_child(screen,(int32_t)i);
        if(child!=canvas && child!=back && !lv_obj_has_flag(child,LV_OBJ_FLAG_HIDDEN)) {
            ui_app_present_stop(canvas);return false;
        }
    }
    int32_t first=0,last=height;
    if(!force_full && owner==canvas && frame->damage_count) {
        first=height;last=0;
        for(uint32_t i=0;i<frame->damage_count;i++) {
            const tinyrt_gfx_damage_t *d=&frame->damage[i];
            first=LV_MIN(first,d->y);last=LV_MAX(last,d->y+d->h);
        }
        first=LV_MAX(0,first)&~1;last=LV_MIN(height,(last+1)&~1);
        if(first>=last)return true;
    }
    uint32_t rows=16;
    uint32_t stride=lv_draw_buf_width_to_stride((uint32_t)width,LV_COLOR_FORMAT_RGB565);
    uint16_t *pixels=app_frame_scratch_alloc_rows(stride,&rows);
    if(!pixels || rows>16 || rows<2 || (rows&1) || !bsp_display_direct_buffer_supported(pixels)) {
        app_frame_scratch_free(pixels);ui_app_present_stop(canvas);return false;
    }
    if(owner && owner!=canvas)ui_app_present_stop(NULL);
    if(owner && owner!=canvas) {app_frame_scratch_free(pixels);return false;}
    if(!owner) {
        if(bsp_display_direct_begin(display)!=ESP_OK) {
            app_frame_scratch_free(pixels);return false;
        }
        owner=canvas;owner_display=display;first=0;last=height;
    }
    bool ok=true;
    int64_t raster_us=0,transfer_us=0;
    for(int32_t y=first;y<last;y+=(int32_t)rows) {
        uint32_t count=(uint32_t)LV_MIN((int32_t)rows,last-y);
        int64_t started=app_perf_now();
        if(!ui_app_draw_native_strip(frame,pixels,stride/2,(uint32_t)width,
                                      (uint32_t)height,(uint32_t)y,count,display)) {ok=false;break;}
        draw_back(display,back,pixels,(uint32_t)width,stride,(uint32_t)y,count);
        /* LVGL 字形层有行对齐要求；面板窗口需要紧凑像素。向前压紧只移除
         * 每行 padding，不覆盖尚未读取的下一行。 */
        if(stride!=(uint32_t)width*2)
            for(uint32_t row=1;row<count;row++)
                memmove((uint8_t *)pixels+(size_t)row*(uint32_t)width*2,
                        (uint8_t *)pixels+(size_t)row*stride,(size_t)width*2);
        lv_draw_sw_rgb565_swap(pixels,(uint32_t)width*count);
        raster_us+=app_perf_now()-started;started=app_perf_now();
        if(bsp_display_direct_blit(display,y,(int)count,pixels,y+(int32_t)count==last)!=ESP_OK) {
            ok=false;break;
        }
        transfer_us+=app_perf_now()-started;
    }
    app_frame_scratch_free(pixels);
    app_perf_sample(APP_PERF_DIRECT_RASTER,app_perf_now()-raster_us,0);
    app_perf_sample(APP_PERF_DIRECT_TRANSFER,app_perf_now()-transfer_us,(uint32_t)(last-first)*(uint32_t)width*2);
    if(!ok)ui_app_present_stop(canvas);
    return ok;
}
#else
bool ui_app_present_frame(lv_obj_t *canvas,lv_obj_t *back,const tinyrt_frame_t *frame,
                          int32_t width,int32_t height,bool force_full)
{
    (void)canvas;(void)back;(void)frame;(void)width;(void)height;(void)force_full;
    return false;
}
void ui_app_present_stop(lv_obj_t *canvas) { (void)canvas; }
#endif
