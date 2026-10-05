/* Real LVGL/core pixels with deferred DMA reads; no hardware access. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "apps/ui_app_present.h"
#include "apps/ui_app_draw.h"
#include "app_frame.h"
#include "bsp_display.h"
#include "tinyrt_gfx.h"
#include "src/draw/lv_draw_buf_private.h"

#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);exit(1);} } while(0)
static uint16_t panel[466*466];
static unsigned begin_calls,end_calls,blits,last_calls,chosen_rows=16,allocations,frees,overlaps,sent_pixels;
static int fail_begin,fail_end,fail_alloc,fail_blit,unsupported_buffer,owner;
static bool direct_enabled=true;
static int first_y,last_y;
static void *scratch;
static size_t scratch_bytes;
static uint32_t scratch_stride,stride_alignment;
static lv_draw_buf_width_to_stride_cb_t original_stride;
static uint8_t borrowed[2][960*32+32];
static bool round_display;
static struct {const uint8_t *data;int x,y,w,rows;uint32_t hash,other_hash;} pending;
static uint32_t checksum(const uint8_t *p,size_t bytes)
{uint32_t h=2166136261u;while(bytes--)h=(h^*p++)*16777619u;return h;}
static uint32_t aligned_stride(uint32_t width,lv_color_format_t format)
{
    uint32_t stride=original_stride(width,format);
    return (stride+stride_alignment-1)/stride_alignment*stride_alignment;
}
void *app_frame_scratch_alloc_rows(uint32_t stride,uint32_t *rows)
{
    if(fail_alloc)return NULL;
    CHECK(!scratch);*rows=chosen_rows;scratch_stride=stride;scratch_bytes=(size_t)stride*chosen_rows;
    scratch=malloc(scratch_bytes+32);CHECK(scratch);memset(scratch,0xcd,scratch_bytes+32);
    allocations++;return scratch;
}
void app_frame_scratch_free(void *p)
{
    if(!p)return;CHECK(p==scratch);
    for(size_t i=scratch_bytes;i<scratch_bytes+32;i++)CHECK(((const uint8_t *)p)[i]==0xcd);
    memset(p,0xa5,scratch_bytes);
    free(p);scratch=NULL;frees++;
}
esp_err_t bsp_display_direct_begin(lv_display_t *d)
{CHECK(d);begin_calls++;if(fail_begin)return ESP_FAIL;owner=1;return ESP_OK;}
esp_err_t bsp_display_direct_end(lv_display_t *d)
{CHECK(d);CHECK(!pending.data);end_calls++;if(fail_end)return ESP_FAIL;owner=0;return ESP_OK;}
bool bsp_display_direct_buffer_supported(const void *p)
{return (p==scratch||p==borrowed[0]||p==borrowed[1])&&!unsupported_buffer;}
bool bsp_display_direct_enabled_get(void){return direct_enabled;}
bool bsp_display_direct_round_get(lv_display_t *d){CHECK(d);return round_display;}
esp_err_t bsp_display_direct_buffers_get(lv_display_t *d,void **a,void **b,uint32_t *bytes)
{
    CHECK(d&&owner);if(fail_alloc)return ESP_FAIL;
    scratch_stride=lv_draw_buf_width_to_stride(466,LV_COLOR_FORMAT_RGB565);
    *bytes=scratch_stride*chosen_rows;*a=borrowed[0];*b=borrowed[1];
    memset(borrowed,0xcd,sizeof(borrowed));return ESP_OK;
}
esp_err_t bsp_display_direct_submit(lv_display_t *d,int x,int y,int w,int rows,const void *pixels,bool last)
{
    CHECK(d&&owner&&!pending.data&&pixels);CHECK(x>=0&&w>0&&x+w<=466);
    CHECK(y>=0&&rows>0&&y+rows<=466&&!(x&1)&&!(w&1)&&!(y&1)&&!(rows&1));
    CHECK((unsigned)rows<=chosen_rows);CHECK(pixels==borrowed[0]||pixels==borrowed[1]);
    if(fail_blit&&blits==1)return ESP_FAIL;
    if(!blits)first_y=y;last_y=y+rows;blits++;sent_pixels+=(unsigned)(w*rows);if(last)last_calls++;
    const uint8_t *other=pixels==borrowed[0]?borrowed[1]:borrowed[0];
    pending.data=pixels;pending.x=x;pending.y=y;pending.w=w;pending.rows=rows;
    pending.hash=checksum(pixels,(size_t)rows*w*2);
    pending.other_hash=checksum(other,(size_t)scratch_stride*chosen_rows);return ESP_OK;
}
esp_err_t bsp_display_direct_wait(lv_display_t *d)
{
    CHECK(d);if(!pending.data)return ESP_OK;
    CHECK(pending.hash==checksum(pending.data,(size_t)pending.rows*pending.w*2));
    const uint8_t *other=pending.data==borrowed[0]?borrowed[1]:borrowed[0];
    if(pending.other_hash!=checksum(other,(size_t)scratch_stride*chosen_rows))overlaps++;
    for(int r=0;r<pending.rows;r++)for(int x=0;x<pending.w;x++) {
        unsigned at=(unsigned)(r*pending.w+x)*2;
        panel[(pending.y+r)*466+pending.x+x]=(uint16_t)((uint16_t)pending.data[at]<<8|pending.data[at+1]);
    }
    for(unsigned b=0;b<2;b++)for(size_t i=(size_t)scratch_stride*chosen_rows;i<sizeof(borrowed[b]);i++)
        CHECK(borrowed[b][i]==0xcd);
    pending.data=NULL;return ESP_OK;
}
esp_err_t bsp_display_direct_blit(lv_display_t *d,int y,int rows,const void *pixels,bool last)
{
    CHECK(d&&owner&&pixels);CHECK(y>=0&&rows>0&&y+rows<=466);
    CHECK(!(y&1)&&!(rows&1));CHECK((unsigned)rows<=chosen_rows);
    if(fail_blit && blits==1)return ESP_FAIL;
    if(!blits)first_y=y;last_y=y+rows;blits++;if(last)last_calls++;
    /* Completion is synchronous: source is captured before the caller can reuse it. */
    const uint8_t *p=pixels;
    for(int r=0;r<rows;r++)for(int x=0;x<466;x++){
        unsigned at=(unsigned)(r*466+x)*2;
        panel[(y+r)*466+x]=(uint16_t)((uint16_t)p[at]<<8|p[at+1]);
    }
    return ESP_OK;
}
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *p)
{(void)a;(void)p;lv_display_flush_ready(d);}
static void reset_probe(void)
{CHECK(!pending.data);begin_calls=end_calls=blits=last_calls=overlaps=sent_pixels=0;first_y=last_y=-1;fail_begin=fail_end=fail_alloc=fail_blit=unsupported_buffer=0;}
static void records(tinyrt_frame_t *f,uint16_t color)
{
    memset(f,0,sizeof(*f));f->count=1;f->commands[0].kind=TINYRT_DRAW_RASTER;
    f->gfx_scale=1;
    struct {uint16_t op,size;uint32_t color;} c={TINYRT_GFX_CLEAR,8,color};
    tinyrt_gfx_rect_t r={TINYRT_GFX_RECT,sizeof(r),21,19,98,77,0xf800,255};
    memcpy(f->gfx_records,&c,sizeof(c));memcpy(f->gfx_records+sizeof(c),&r,sizeof(r));
    f->gfx_bytes=sizeof(c)+sizeof(r);
    f->commands[f->count++]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_TEXT_BOX,
        .x=133,.y=126,.w=200,.h=36,.font_px=24,.align=1,.rgb=0xffffff};
    strcpy(f->commands[1].text,"OCEAN");
}
static void overlay(lv_display_t *display,lv_draw_buf_t *buf,lv_obj_t *back)
{
    lv_layer_t layer;lv_layer_init(&layer);layer.draw_buf=buf;
    layer.color_format=LV_COLOR_FORMAT_RGB565;
    layer.buf_area=(lv_area_t){0,0,465,465};layer._clip_area=layer.buf_area;
    layer.phy_clip_area=layer.buf_area;lv_obj_redraw(&layer,back);layer.all_tasks_added=true;
    while(layer.draw_task_head){lv_draw_dispatch_wait_for_request();
        if(!lv_draw_dispatch_layer(display,&layer)){lv_draw_wait_for_finish();lv_draw_dispatch_request();}}
}
static void equal_canvas(lv_draw_buf_t *buf)
{
    for(unsigned y=0;y<466;y++)for(unsigned x=0;x<466;x++){
        const uint8_t *p=(const uint8_t *)buf->data+y*buf->header.stride+x*2;
        CHECK(panel[y*466+x]==(uint16_t)(p[0]|(uint16_t)p[1]<<8));
    }
}
int main(int argc,char **argv)
{
    lv_init();
    if(argc>1){stride_alignment=(uint32_t)atoi(argv[1]);CHECK(stride_alignment==32||stride_alignment==64);
        lv_draw_buf_handlers_t *handlers=lv_draw_buf_get_handlers();
        original_stride=handlers->width_to_stride_cb;handlers->width_to_stride_cb=aligned_stride;
        CHECK(lv_draw_buf_width_to_stride(466,LV_COLOR_FORMAT_RGB565)==960);
    }
    lv_display_t *d=lv_display_create(466,466);CHECK(d);
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);
    static uint8_t display_pixels[960*16];
    lv_display_set_buffers(d,display_pixels,NULL,sizeof(display_pixels),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,flush);lv_obj_t *screen=lv_screen_active();
    lv_obj_set_style_pad_all(screen,0,0);lv_obj_set_style_border_width(screen,0,0);
    lv_obj_t *canvas=lv_canvas_create(screen);lv_obj_set_pos(canvas,0,0);
    lv_draw_buf_t *buf=lv_draw_buf_create(466,466,LV_COLOR_FORMAT_RGB565,LV_STRIDE_AUTO);CHECK(buf);
    lv_canvas_set_draw_buf(canvas,buf);
    lv_obj_t *back=lv_button_create(screen);lv_obj_set_pos(back,4,4);lv_obj_set_size(back,60,50);
    lv_obj_set_style_bg_color(back,lv_color_hex(0x12ab56),0);lv_obj_set_style_bg_opa(back,LV_OPA_COVER,0);
    lv_obj_update_layout(screen);static tinyrt_frame_t f;records(&f,0x001f);
    for(chosen_rows=8;chosen_rows<=32;chosen_rows*=2){
        reset_probe();memset(panel,0,sizeof(panel));
        unsigned before_allocations=allocations;
        CHECK(ui_app_present_frame(canvas,back,&f,466,466,true));
        CHECK(begin_calls==1&&last_calls==1&&first_y==0&&last_y==466);
        CHECK(scratch_stride==lv_draw_buf_width_to_stride(466,LV_COLOR_FORMAT_RGB565));
        CHECK(!scratch&&allocations==frees);
        CHECK(allocations==before_allocations&&overlaps>0&&!pending.data);
        CHECK(ui_app_draw_native_frame(canvas,&f,466,466,true));overlay(d,buf,back);equal_canvas(buf);
        ui_app_present_stop(canvas);CHECK(!owner);
    }
    /* Circular strips retain every visible pixel, including boundary cells. */
    chosen_rows=32;round_display=true;records(&f,0x001f);
    reset_probe();memset(panel,0x33,sizeof(panel));
    CHECK(ui_app_present_frame(canvas,back,&f,466,466,true));
    CHECK(sent_pixels<466u*466u*86u/100u&&last_calls==1&&overlaps>0);
    CHECK(panel[0]==0x3333&&panel[465*466+465]==0x3333);
    CHECK(ui_app_draw_native_frame(canvas,&f,466,466,true));overlay(d,buf,back);
    for(int y=0;y<466;y++)for(int x=0;x<466;x++) {
        int a=2*x-466,b=a+2,dx=a<=0&&b>=0?0:(abs(a)<abs(b)?abs(a):abs(b));
        a=2*y-466;b=a+2;int dy=a<=0&&b>=0?0:(abs(a)<abs(b)?abs(a):abs(b));
        if(dx*dx+dy*dy<=466*466) {
            const uint8_t *p=(const uint8_t *)buf->data+y*buf->header.stride+x*2;
            CHECK(panel[y*466+x]==(uint16_t)(p[0]|(uint16_t)p[1]<<8));
        }
    }
    ui_app_present_stop(canvas);round_display=false;
    /* Odd damage coordinates round outward on both axes, retaining outside pixels. */
    reset_probe();chosen_rows=8;records(&f,0x07e0);
    CHECK(ui_app_present_frame(canvas,back,&f,466,466,true));reset_probe();
    f.damage_count=1;f.damage[0]=(tinyrt_gfx_damage_t){101,127,7,3};
    memset(panel,0x33,sizeof(panel));CHECK(ui_app_present_frame(canvas,back,&f,466,466,false));
    CHECK(first_y==126&&last_y==130&&last_calls==1);
    CHECK(panel[125*466]==0x3333&&panel[130*466]==0x3333);
    CHECK(panel[126*466+100]==0x07e0&&panel[129*466+107]==0x07e0);
    CHECK(panel[126*466+99]==0x3333&&panel[129*466+108]==0x3333);
    ui_app_present_stop(canvas);
    reset_probe();f.gfx_flags=TINYRT_GFX_KEEP_PREVIOUS;
    CHECK(!ui_app_present_frame(canvas,back,&f,466,466,false));CHECK(!begin_calls);
    f.gfx_flags=0;f.commands[0].kind=TINYRT_DRAW_CLEAR;
    CHECK(!ui_app_present_frame(canvas,back,&f,466,466,false));CHECK(!begin_calls);
    records(&f,0x001f);
    reset_probe();CHECK(ui_app_present_frame(canvas,back,&f,466,466,true));
    direct_enabled=false;reset_probe();CHECK(!ui_app_present_frame(canvas,back,&f,466,466,false));
    CHECK(end_calls==1&&!owner&&!blits);direct_enabled=true;
    /* Same-screen unknown widgets must reject direct presentation, including after entry. */
    reset_probe();CHECK(ui_app_present_frame(canvas,back,&f,466,466,true));
    lv_obj_t *unknown=lv_obj_create(screen);lv_obj_set_size(unknown,30,30);
    reset_probe();CHECK(!ui_app_present_frame(canvas,back,&f,466,466,false));
    CHECK(end_calls==1&&!owner&&!blits);lv_obj_add_flag(unknown,LV_OBJ_FLAG_HIDDEN);
    reset_probe();CHECK(ui_app_present_frame(canvas,back,&f,466,466,false));
    CHECK(first_y==0&&last_y==466);lv_obj_delete(unknown);ui_app_present_stop(canvas);
    /* A new modal ends an existing direct owner; stale Canvas needs full reconstruction. */
    reset_probe();CHECK(ui_app_present_frame(canvas,back,&f,466,466,true));
    lv_obj_t *modal=lv_obj_create(lv_layer_top());lv_obj_set_size(modal,60,60);
    reset_probe();CHECK(!ui_app_present_frame(canvas,back,&f,466,466,true));CHECK(!begin_calls);
    CHECK(end_calls==1&&!owner&&!scratch);
    memset(buf->data,0xa5,(size_t)buf->header.stride*466);
    CHECK(ui_app_draw_native_frame(canvas,&f,466,466,true));
    CHECK(*(const uint16_t *)((const uint8_t *)buf->data+465*buf->header.stride)==0x001f);
    lv_obj_delete(modal);
    /* Host pressed state reuses the same Guest frame, with caller-requested full redraw. */
    lv_obj_set_style_bg_color(back,lv_color_hex(0xab1256),LV_STATE_PRESSED);
    lv_obj_add_state(back,LV_STATE_PRESSED);lv_obj_update_layout(screen);
    reset_probe();CHECK(ui_app_present_frame(canvas,back,&f,466,466,true));
    CHECK(ui_app_draw_native_frame(canvas,&f,466,466,true));overlay(d,buf,back);equal_canvas(buf);
    ui_app_present_stop(canvas);lv_obj_remove_state(back,LV_STATE_PRESSED);
    reset_probe();fail_begin=1;CHECK(!ui_app_present_frame(canvas,back,&f,466,466,true));CHECK(!owner&&!scratch);
    reset_probe();fail_alloc=1;CHECK(!ui_app_present_frame(canvas,back,&f,466,466,true));CHECK(!owner&&!scratch);
    reset_probe();unsupported_buffer=1;CHECK(!ui_app_present_frame(canvas,back,&f,466,466,true));CHECK(!owner&&!scratch&&!blits);
    reset_probe();fail_blit=1;CHECK(!ui_app_present_frame(canvas,back,&f,466,466,true));CHECK(end_calls==1&&!owner&&!scratch);
    /* Failure after one completed strip cannot retain or reuse its source pointer. */
    CHECK(allocations==frees&&blits==1);
    reset_probe();CHECK(ui_app_present_frame(canvas,back,&f,466,466,false));
    CHECK(first_y==0&&last_y==466&&last_calls==1);ui_app_present_stop(canvas);
    reset_probe();CHECK(ui_app_present_frame(canvas,back,&f,466,466,true));
    fail_end=1;ui_app_present_stop(canvas);CHECK(owner&&end_calls==1);
    fail_end=0;ui_app_present_stop(canvas);CHECK(!owner&&end_calls==2);
    /* Failed end must not dereference a deleted owner or submit a new canvas. */
    reset_probe();CHECK(ui_app_present_frame(canvas,back,&f,466,466,true));
    lv_obj_t *replacement=lv_canvas_create(screen);lv_canvas_set_draw_buf(replacement,buf);
    lv_obj_add_flag(replacement,LV_OBJ_FLAG_HIDDEN);
    fail_end=1;ui_app_present_stop(canvas);CHECK(owner);
    lv_obj_delete(canvas);canvas=replacement;lv_obj_remove_flag(canvas,LV_OBJ_FLAG_HIDDEN);
    reset_probe();fail_end=1;CHECK(!ui_app_present_frame(canvas,back,&f,466,466,true));
    CHECK(owner&&!scratch&&!begin_calls&&!blits&&end_calls==1);
    fail_end=0;CHECK(ui_app_present_frame(canvas,back,&f,466,466,true));
    CHECK(first_y==0&&last_y==466);ui_app_present_stop(canvas);CHECK(!owner);
    ui_app_present_stop(canvas);CHECK(!owner);
    lv_obj_delete(back);lv_obj_delete(canvas);lv_draw_buf_destroy(buf);lv_display_delete(d);lv_deinit();
    printf("PASS borrowed 8/16/32 rows, DMA overlap/source lifetime, circular pixels/HUD, horizontal damage, stride %u, fallback cleanup\n",stride_alignment);return 0;
}
