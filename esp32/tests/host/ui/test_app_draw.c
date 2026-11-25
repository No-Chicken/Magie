/* Production LVGL renderer: verify clipping and primitives with actual pixels. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "lvgl.h"
#include "apps/ui_app_draw.h"
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);exit(1);} } while(0)
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *p)
{(void)a;(void)p;lv_display_flush_ready(d);}
static uint32_t pixel(lv_draw_buf_t *b,int x,int y)
{uint8_t*p=b->data+y*b->header.stride+3*x;return ((uint32_t)p[2]<<16)|((uint32_t)p[1]<<8)|p[0];}
static uint16_t pixel565(lv_draw_buf_t *b,int x,int y)
{uint8_t*p=b->data+y*b->header.stride+2*x;return (uint16_t)(p[0]|((uint16_t)p[1]<<8));}
static void scaled_full_frame(lv_obj_t *canvas,lv_draw_buf_t *b)
{
    static tinyrt_frame_t f;
    const int sizes[][2]={{233,233},{256,240},{3,2}};
    lv_area_t all={0,0,465,465};
    for(unsigned test=0;test<3;test++) {
        int sw=sizes[test][0],sh=sizes[test][1];
        f.count=2;f.pixel_bytes=(uint32_t)sw*sh*2;
        f.commands[0]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_CLEAR,.rgb=0};
        f.commands[1]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_RGB565_SCALED,.w=466,.h=466,.source_w=sw,.source_h=sh};
        for(int i=0;i<sw*sh;i++) {uint16_t value=(uint16_t)(i*37+0x1321);f.pixels[i*2]=(uint8_t)value;f.pixels[i*2+1]=(uint8_t)(value>>8);}
        clock_t started=clock();
        for(int repeat=0;repeat<120;repeat++)ui_app_draw_frame_region(canvas,&f,466,466,&all,NULL);
        printf("SCALE_HOST src=%dx%d repeats=120 elapsed_ms=%.3f (not device FPS)\n",sw,sh,1000.0*(clock()-started)/CLOCKS_PER_SEC);
        for(int y=0;y<466;y++)for(int x=0;x<466;x++)
            CHECK(pixel565(b,x,y)==(uint16_t)(((y*sh/466)*sw+x*sw/466)*37+0x1321));
    }
}
static lv_draw_buf_t *scaled_boundary_and_order(lv_obj_t *canvas)
{
    lv_draw_buf_t *b=lv_draw_buf_create(466,466,LV_COLOR_FORMAT_RGB565,LV_STRIDE_AUTO);CHECK(b);
    lv_canvas_set_draw_buf(canvas,b);
    static tinyrt_frame_t f;f.count=4;f.pixel_bytes=12;
    f.commands[0]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_CLEAR,.rgb=0};
    f.commands[1]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_RECT,.x=460,.y=462,.w=6,.h=4,.rgb=0xff0000};
    f.commands[2]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_RGB565_SCALED,.x=461,.y=463,.w=5,.h=3,.source_w=3,.source_h=2};
    f.commands[3]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_RECT,.x=463,.y=464,.w=1,.h=1,.rgb=0xffff00};
    const uint8_t source[]={0x00,0xf8,0xe0,0x07,0x1f,0x00,0xff,0x07,0x1f,0xf8,0xff,0xff};
    memcpy(f.pixels,source,sizeof(source));
    ui_app_draw_frame(canvas,&f,466,466);
    /* Uneven enlargement reaches the last display pixel; queued rectangles
     * before and after the direct pixel write retain their drawing order. */
    CHECK(pixel565(b,460,463)==0xf800&&pixel565(b,461,462)==0xf800);
    CHECK(pixel565(b,461,463)==0xf800&&pixel565(b,462,463)==0xf800);
    CHECK(pixel565(b,463,463)==0x07e0&&pixel565(b,464,463)==0x07e0&&pixel565(b,465,463)==0x001f);
    CHECK(pixel565(b,463,464)==0xffe0&&pixel565(b,465,464)==0x001f);
    CHECK(pixel565(b,461,465)==0x07ff&&pixel565(b,463,465)==0xf81f&&pixel565(b,465,465)==0xffff);
    /* A clipped redraw keeps the original scale origin. The image may skip
     * its covered prefix, but its later overlay must still be drawn. */
    const uint8_t replacement[]={0x1f,0x00,0xff,0xff,0x00,0xf8,0xe0,0x07,0x10,0x84,0xe0,0xff};
    memcpy(f.pixels,replacement,sizeof(replacement));
    lv_area_t clip={462,464,464,465};
    ui_app_draw_frame_region(canvas,&f,466,466,&clip,NULL);
    CHECK(pixel565(b,462,464)==0x001f&&pixel565(b,464,464)==0xffff);
    CHECK(pixel565(b,462,465)==0x07e0&&pixel565(b,464,465)==0x8410);
    CHECK(pixel565(b,463,464)==0xffe0);
    CHECK(pixel565(b,461,465)==0x07ff&&pixel565(b,465,465)==0xffff&&pixel565(b,464,463)==0x07e0);
    f.pixel_bytes=11;ui_app_draw_frame(canvas,&f,466,466);
    CHECK(pixel565(b,465,465)==0xf800); /* Invalid source is rejected. */
    f.count=3;f.pixel_bytes=4;
    f.commands[1]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_RGB565,.x=230,.y=230,.w=1,.h=1};
    f.commands[2]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_RGB565,.x=231,.y=230,.w=1,.h=1,.pixel_offset=2};
    memcpy(f.pixels,(const uint8_t[]){0x00,0xf8,0x1f,0x00},4);
    ui_app_draw_frame(canvas,&f,466,466);
    CHECK(pixel565(b,230,230)==0xf800 && pixel565(b,231,230)==0x001f);
    return b;
}
int main(void)
{
    lv_init();
    lv_display_t *display=lv_display_create(466,466);CHECK(display);
    static uint8_t display_buffer[466*16*4];
    lv_display_set_buffers(display,display_buffer,NULL,sizeof(display_buffer),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display,flush);
    lv_draw_buf_t *b=lv_draw_buf_create(466,466,LV_COLOR_FORMAT_RGB888,LV_STRIDE_AUTO);CHECK(b);
    lv_obj_t *canvas=lv_canvas_create(lv_screen_active());lv_canvas_set_draw_buf(canvas,b);
    static tinyrt_frame_t f;f.count=3;
    f.commands[0]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_CLEAR,.rgb=0};
    f.commands[1]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_ROUND_RECT,.x=60,.y=90,.w=100,.h=60,.radius=25,.rgb=0xffffff};
    f.commands[2]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_ARC,.x=300,.y=220,.radius=75,.thickness=8,.start_angle=0,.end_angle=360,.rgb=0xffaa66};
    ui_app_draw_frame(canvas,&f,466,466);
    CHECK(pixel(b,60,90)==0);CHECK(pixel(b,110,95)==0xffffff);CHECK(pixel(b,65,120)==0xffffff);
    CHECK(pixel(b,300,220)==0);CHECK(pixel(b,371,220)==0xffaa66);CHECK(pixel(b,300,149)==0xffaa66);
    f.count=2;
    f.commands[1]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_TEXT_BOX,.x=190,.y=200,.w=70,.h=22,.font_px=48,.align=1,.rgb=0xffffff};
    strcpy(f.commands[1].text,"25:00");
    ui_app_draw_frame(canvas,&f,466,466);
    unsigned lit=0;
    for(int y=0;y<466;y++)for(int x=0;x<466;x++) {
        uint32_t p=pixel(b,x,y);
        if(x<190||x>=260||y<200||y>=222)CHECK(p==0);
        else if(p)lit++;
    }
    CHECK(lit>50);
    f.commands[1]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_ARC,.x=233,.y=233,.radius=60,.thickness=6,.start_angle=90,.end_angle=90,.rgb=0xffffff};
    ui_app_draw_frame(canvas,&f,466,466);
    for(int y=0;y<466;y++)for(int x=0;x<466;x++)CHECK(pixel(b,x,y)==0);
    f.commands[1]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_RGB565,.x=105,.y=90,.w=2,.h=2};
    const uint8_t pixels[]={0x00,0xf8,0xe0,0x07,0x1f,0x00,0xff,0xff};
    memcpy(f.pixels,pixels,sizeof(pixels));f.pixel_bytes=sizeof(pixels);
    ui_app_draw_frame(canvas,&f,466,466);
    CHECK(pixel(b,105,90)==0xff0000);CHECK(pixel(b,106,90)==0x00ff00);
    CHECK(pixel(b,105,91)==0x0000ff);CHECK(pixel(b,106,91)==0xffffff);
    CHECK(pixel(b,104,90)==0&&pixel(b,107,91)==0);
    /* The frame owns the pixels, and LVGL must finish before its source dies. */
    memset(f.pixels,0,sizeof(pixels));CHECK(pixel(b,105,90)==0xff0000);
    f.pixel_bytes=7;ui_app_draw_frame(canvas,&f,466,466);CHECK(pixel(b,105,90)==0);
    lv_draw_buf_t *scaled=scaled_boundary_and_order(canvas);
    scaled_full_frame(canvas,scaled);
    lv_obj_delete(canvas);lv_draw_buf_destroy(scaled);lv_draw_buf_destroy(b);lv_display_delete(display);lv_deinit();
    puts("PASS round rect corners, full/empty arc, true-font text box clipping, scaled RGB565 edge/clip/order");return 0;
}
