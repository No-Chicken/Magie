#include "ui_app_present.h"
#include "ui_app_draw.h"
#include "app_frame.h"
#include "bsp_display.h"
#include "app_perf.h"
#include <string.h>
#include "src/core/lv_obj_draw_private.h"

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
                       uint32_t width,uint32_t stride,uint32_t x,uint32_t y,
                       uint32_t region_width,uint32_t rows)
{
    lv_area_t coords;lv_obj_get_coords(back,&coords);
    int32_t extra=lv_obj_get_ext_draw_size(back);
    if(coords.x2+extra<(int32_t)x || coords.x1-extra>=(int32_t)(x+region_width) ||
       coords.y2+extra<(int32_t)y || coords.y1-extra>=(int32_t)(y+rows))return;
    lv_draw_buf_t buf;
    lv_draw_buf_init(&buf,width,rows,LV_COLOR_FORMAT_RGB565,stride,pixels,stride*rows);
    lv_layer_t layer;lv_layer_init(&layer);
    layer.draw_buf=&buf;layer.color_format=LV_COLOR_FORMAT_RGB565;
    layer.buf_area=(lv_area_t){0,(int32_t)y,(int32_t)width-1,(int32_t)(y+rows)-1};
    layer._clip_area=(lv_area_t){(int32_t)x,(int32_t)y,(int32_t)(x+region_width)-1,(int32_t)(y+rows)-1};
    layer.phy_clip_area=layer._clip_area;
    lv_obj_redraw(&layer,back);layer.all_tasks_added=true;
    while(layer.draw_task_head){
        lv_draw_dispatch_wait_for_request();
        if(!lv_draw_dispatch_layer(display,&layer)){
            lv_draw_wait_for_finish();lv_draw_dispatch_request();
        }
    }
}
/* 圆内每行的范围取条带中最宽的一行，再向外对齐偶数列。
 * 覆盖全部可见像素；条带包络略多画圆外像素，不依赖浮点或 sqrt。 */
static bool strip_columns(bool round,int32_t width,int32_t height,int32_t y,int32_t rows,
                           int32_t dirty_first,int32_t dirty_last,int32_t *first,int32_t *last)
{
    int32_t edge=0;
    if(round && width==height) {
        int32_t a=2*y-height,b=2*(y+rows)-height;
        int32_t dy=(a<=0&&b>=0)?0:LV_MIN(a<0?-a:a,b<0?-b:b);
        while(edge<width/2) {
            int32_t dx=2*(edge+1)-width;
            if(dx*dx+dy*dy<=width*width)break;
            edge++;
        }
        edge&=~1;
    }
    *first=LV_MAX(edge,dirty_first);*last=LV_MIN(width-edge,dirty_last);
    return *first<*last;
}
/* 重叠 memmove 再独立换序在 S3 上实测约 32 ms/帧。按两个像素向前读写，
 * 同时交换字节序；输出始终在输入之前，不会覆盖尚未读取的像素。
 * 显式 builtin 避免工程的 -fno-builtin-memcpy 生成逐对函数调用。
 * 单独函数限制热循环的栈溢出，保持 C 别名规则和对齐的字读写。 */
#ifdef __GNUC__
__attribute__((noinline))
#endif
static void pack_pixels(uint16_t *pixels,uint32_t stride,uint32_t x,uint32_t columns,uint32_t rows)
{
    uint8_t *output=(uint8_t *)pixels;
    if(((uintptr_t)pixels&3u)||(stride&3u)||(x&1u)||(columns&1u)) {
        for(uint32_t row=0;row<rows;row++)
            memmove(output+(size_t)row*columns*2,output+(size_t)row*stride+x*2,(size_t)columns*2);
        lv_draw_sw_rgb565_swap(pixels,columns*rows);return;
    }
    for(uint32_t row=0;row<rows;row++) {
        const uint8_t *input=(const uint8_t *)pixels+(size_t)row*stride+x*2;
        for(uint32_t pair=0;pair<columns/2;pair++) {
            uint32_t value;
#ifdef __GNUC__
            __builtin_memcpy(&value,__builtin_assume_aligned(input,4),4);
#else
            memcpy(&value,input,4);
#endif
#if defined(__XTENSA__) && defined(__GNUC__)
            /* Xtensa 工具链会把 C 换序表达式改成 __bswapsi2 调用。
             * 用寄存器操作交换每个 RGB565 的字节，避免每两像素一次调用。 */
            uint32_t shifted;
            __asm__("srli %1, %0, 8\n\t"
                    "and %1, %1, %2\n\t"
                    "and %0, %0, %2\n\t"
                    "slli %0, %0, 8\n\t"
                    "or %0, %0, %1"
                    : "+&r"(value), "=&r"(shifted) : "r"(0x00ff00ffu));
#else
            value=((value&0x00ff00ffu)<<8)|((value&0xff00ff00u)>>8);
#endif
#ifdef __GNUC__
            __builtin_memcpy(__builtin_assume_aligned(output,4),&value,4);
#else
            memcpy(output,&value,4);
#endif
            input+=4;output+=4;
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
    int32_t first=0,last=height,left=0,right=width;
    if(!force_full && owner==canvas && frame->damage_count) {
        first=height;last=0;left=width;right=0;
        for(uint32_t i=0;i<frame->damage_count;i++) {
            const tinyrt_gfx_damage_t *d=&frame->damage[i];
            first=LV_MIN(first,d->y);last=LV_MAX(last,d->y+d->h);
            left=LV_MIN(left,d->x);right=LV_MAX(right,d->x+d->w);
        }
        first=LV_MAX(0,first)&~1;last=LV_MIN(height,(last+1)&~1);
        left=LV_MAX(0,left)&~1;right=LV_MIN(width,(right+1)&~1);
        if(first>=last||left>=right)return true;
    }
    uint32_t stride=lv_draw_buf_width_to_stride((uint32_t)width,LV_COLOR_FORMAT_RGB565);
    if(owner && owner!=canvas)ui_app_present_stop(NULL);
    if(owner && owner!=canvas)return false;
    if(!owner) {
        if(bsp_display_direct_begin(display)!=ESP_OK) {
            return false;
        }
        owner=canvas;owner_display=display;first=0;last=height;left=0;right=width;
    }
    void *buffers[2]={0};uint32_t bytes=0;
    if(bsp_display_direct_buffers_get(display,&buffers[0],&buffers[1],&bytes)!=ESP_OK ||
       !buffers[0]||!buffers[1]||buffers[0]==buffers[1]||
       !bsp_display_direct_buffer_supported(buffers[0])||!bsp_display_direct_buffer_supported(buffers[1])) {
        ui_app_present_stop(canvas);return false;
    }
    uint32_t rows=LV_MIN(32u,bytes/stride)&~1u;
    if(rows<2) {ui_app_present_stop(canvas);return false;}
    /* app_frame_acquire() 的不可变帧租约覆盖全部条带；只校验一次，
     * 退出本函数后调用方才释放帧及其资源快照。 */
    tinyrt_gfx_render_context_t prepared;
    if(tinyrt_gfx_render_context_begin(&prepared,frame,(uint32_t)width,(uint32_t)height)!=TINYRT_OK) {
        ui_app_present_stop(canvas);return false;
    }
    bool round=bsp_display_direct_round_get(display);
    int32_t last_visible=-1;
    for(int32_t y=first;y<last;y+=(int32_t)rows) {
        int32_t x0,x1,count=LV_MIN((int32_t)rows,last-y);
        if(strip_columns(round,width,height,y,count,left,right,&x0,&x1))last_visible=y;
    }
    bool ok=true;
    int64_t raster_us=0,transfer_us=0,core_us=0,hud_us=0,pack_us=0;uint32_t sent_bytes=0,index=0;
    for(int32_t y=first;y<last;y+=(int32_t)rows) {
        uint32_t count=(uint32_t)LV_MIN((int32_t)rows,last-y);
        int32_t x0,x1;
        if(!strip_columns(round,width,height,y,(int32_t)count,left,right,&x0,&x1))continue;
        uint32_t columns=(uint32_t)(x1-x0);
        uint16_t *pixels=buffers[index];
        int64_t started=app_perf_now();
        if(!ui_app_draw_native_prepared_region(&prepared,pixels,stride/2,
                                      (uint32_t)x0,(uint32_t)y,columns,count,display)) {ok=false;break;}
        int64_t phase=app_perf_now();core_us+=phase-started;
        draw_back(display,back,pixels,(uint32_t)width,stride,(uint32_t)x0,(uint32_t)y,columns,count);
        int64_t packed=app_perf_now();hud_us+=packed-phase;
        /* LVGL 字形层有行对齐要求；面板窗口需要紧凑像素。向前压紧只移除
         * 每行 padding，不覆盖尚未读取的下一行。 */
        pack_pixels(pixels,stride,(uint32_t)x0,columns,count);
        pack_us+=app_perf_now()-packed;
        raster_us+=app_perf_now()-started;started=app_perf_now();
        /* 先画另一块，再等待上一块完成；绝不写正在 DMA 读取的缓冲。 */
        if(bsp_display_direct_wait(display)!=ESP_OK) {ok=false;break;}
        transfer_us+=app_perf_now()-started;
        if(bsp_display_direct_submit(display,x0,y,(int)columns,(int)count,pixels,y==last_visible)!=ESP_OK) {
            ok=false;break;
        }
        sent_bytes+=columns*count*2;index^=1;
    }
    int64_t started=app_perf_now();
    if(bsp_display_direct_wait(display)!=ESP_OK)ok=false;
    transfer_us+=app_perf_now()-started;
    app_perf_sample(APP_PERF_DIRECT_RASTER,app_perf_now()-raster_us,0);
    app_perf_sample(APP_PERF_DIRECT_TRANSFER,app_perf_now()-transfer_us,sent_bytes);
    app_perf_sample(APP_PERF_DIRECT_CORE,app_perf_now()-core_us,0);
    app_perf_sample(APP_PERF_DIRECT_HUD,app_perf_now()-hud_us,0);
    app_perf_sample(APP_PERF_DIRECT_PACK,app_perf_now()-pack_us,sent_bytes);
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
