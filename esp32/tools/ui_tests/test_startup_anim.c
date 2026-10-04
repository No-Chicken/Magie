#include <stdio.h>
#include <stdlib.h>
#include "lvgl.h"
#include "lv_lib_animation.h"

#define CHECK(expr) do { if(!(expr)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#expr);exit(1); } } while(0)
static int progress, completions;
static void progress_changed(int value) { CHECK(value>=progress && value<=100); progress=value; }
static void completed(void) { completions++; }
static void flush(lv_display_t *display,const lv_area_t *area,uint8_t *pixels)
{ (void)area;(void)pixels;lv_display_flush_ready(display); }
static void advance(unsigned ms)
{ for(unsigned i=0;i<ms;i+=10) { lv_tick_inc(10);lv_timer_handler(); } }

int main(void)
{
    lv_init();
    lv_display_t *display=lv_display_create(32,32);
    static uint8_t pixels[32*32*4];
    lv_display_set_buffers(display,pixels,NULL,sizeof(pixels),LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display,flush);
    lv_obj_t *obj=lv_obj_create(lv_screen_active());
    CHECK(lv_lib_anim_startup_with_progress(obj,completed,progress_changed));
    CHECK(progress==0 && completions==0);
    advance(300);
    CHECK(progress>0 && progress<100 && completions==0);
    advance(400);
    CHECK(progress==100 && completions==1);
    progress=0;
    CHECK(lv_lib_anim_startup_with_progress(obj,completed,progress_changed));
    lv_lib_anim_startup_cancel(obj);
    advance(700);
    CHECK(progress==0 && completions==1);
    CHECK(!lv_lib_anim_startup_with_progress(NULL,completed,progress_changed));
    lv_obj_delete(obj);
    lv_display_delete(display);
    puts("STARTUP_ANIM PASS initial zero, smooth progress, completion and cancellation");
    return 0;
}
