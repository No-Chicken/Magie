/* Desktop builds always retain the Canvas renderer, even with native records. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "apps/ui_app_present.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
int main(void)
{
    lv_init();lv_display_t *d=lv_display_create(466,466);CHECK(d);
    lv_obj_t *canvas=lv_canvas_create(lv_screen_active());lv_obj_t *back=lv_button_create(lv_screen_active());
    static tinyrt_frame_t frame;frame.count=1;frame.commands[0].kind=TINYRT_DRAW_RASTER;
    frame.gfx_bytes=8;frame.gfx_scale=1;
    CHECK(!ui_app_present_frame(canvas,back,&frame,466,466,true));
    lv_obj_add_state(back,LV_STATE_PRESSED);
    CHECK(!ui_app_present_frame(canvas,back,&frame,466,466,false));ui_app_present_stop(canvas);
    lv_obj_delete(back);lv_obj_delete(canvas);lv_display_delete(d);lv_deinit();
    puts("PASS non-device presentation always falls back to Canvas");return 0;
}
