#include "test_navigation.h"
#include "lvgl.h"
#include "lv_i18n.h"
#include "apps/ui_page_apps.h"

#include "home/ui_page_home.h"
#include "menu/views/ui_menu_views.h"
#include "ui_input.h"
#include "ui_notify.h"
#include "svc_apps.h"
#include "app_font.h"
#include "ui_fonts.h"
#include "lv_lib_sheet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void simulator_apps_catalog_set(unsigned count);
void simulator_apps_snapshot_unavailable(bool value);
void simulator_apps_chinese_title_set(unsigned index,const char *title);
void simulator_apps_title_font_set(const tinyrt_package_id_t *id, app_font_t *font);
void simulator_apps_title_font_pending(bool pending);
unsigned simulator_apps_launch_count(void);
unsigned simulator_cover_live(void);
void test_pointer_down(int x,int y);
void test_pointer_up(int x,int y);
void test_round_snapshot(const char *path);
void test_poll_ui(void);
#define CHECK(v) do{if(!(v)){fprintf(stderr,"FAIL hall %d: %s\n",__LINE__,#v);exit(1);}}while(0)
/* A packaged 28px title face (schema 2, family 0); the hall draws it unscaled. */
static void set_fixture_title_font(void)
{
    static const uint32_t codepoints[] = {'A', 0x62df, 0x6a21, 0x6ce2, 0x6d6a};
    enum { COUNT=5, UNICODE=64, GLYPHS=UNICODE+4*COUNT, BITMAP=GLYPHS+12*COUNT, SIZE=BITMAP+2*COUNT };
    uint8_t *data;
    app_font_t *font=app_font_alloc(SIZE,&data);CHECK(font);
    memset(data,0,SIZE);memcpy(data,"TRFNT001",8);
    data[8]=2;data[10]=4;data[12]=32;data[16]=1;data[20]=32;
    data[32]=28;data[34]=34;data[36]=8;data[40]=COUNT;
    data[44]=UNICODE;data[48]=GLYPHS;data[52]=BITMAP;data[56]=2*COUNT;
    for(unsigned i=0;i<COUNT;i++){
        data[UNICODE+i*4]=(uint8_t)codepoints[i];data[UNICODE+i*4+1]=(uint8_t)(codepoints[i]>>8);
        uint8_t *glyph=&data[GLYPHS+i*12];
        unsigned advance=(i==0 ? 13u : 28u)*16u;
        glyph[0]=(uint8_t)(BITMAP+2*i);glyph[4]=(uint8_t)advance;glyph[5]=(uint8_t)(advance>>8);
        glyph[6]=3;glyph[7]=1;data[BITMAP+2*i]=0x0f; /* alpha 0, 15, 0 */
        if (i==4) { glyph[8]=(uint8_t)-3;glyph[9]=(uint8_t)-2; }
    }
    tinyrt_package_id_t id={.app_id="test.fixture.second",.version=1};
    simulator_apps_title_font_set(&id,font);app_font_release(font);
}
static void advance(unsigned ms){for(unsigned i=0;i<ms;i+=10){lv_tick_inc(10);lv_timer_handler();}}
static bool has_handle(lv_obj_t *obj){
    if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN))return false;
    if(lv_obj_get_width(obj)==64 && lv_obj_get_height(obj)==6 &&
       lv_color_eq(lv_obj_get_style_bg_color(obj,0),lv_color_white()))return true;
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++)if(has_handle(lv_obj_get_child(obj,i)))return true;
    return false;
}
static lv_obj_t *hall_root(lv_obj_t *obj){
    if(lv_obj_check_type(obj,&lv_image_class) && lv_obj_get_width(obj)==210 &&
       lv_obj_get_height(obj)==210)return lv_obj_get_parent(obj);
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++){
        lv_obj_t *found=hall_root(lv_obj_get_child(obj,i));if(found)return found;
    }
    return NULL;
}
static lv_obj_t *visible_label(lv_obj_t *obj,const char *text){
    if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN))return NULL;
    if(lv_obj_check_type(obj,&lv_label_class) && !strcmp(lv_label_get_text(obj),text))return obj;
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++){
        lv_obj_t *found=visible_label(lv_obj_get_child(obj,i),text);if(found)return found;
    }
    return NULL;
}
static void tap(int x,int y){test_pointer_down(x,y);advance(30);test_pointer_up(x,y);advance(100);}
static void check(lv_obj_t *root){
    CHECK(!lv_obj_has_flag(root,LV_OBJ_FLAG_SCROLLABLE));
    CHECK(lv_obj_get_scroll_x(root)==0 && lv_obj_get_scroll_y(root)==0);
    unsigned images=0;
    for(unsigned i=0;i<lv_obj_get_child_count(root);i++){
        lv_obj_t *obj=lv_obj_get_child(root,i);
        if(!lv_obj_check_type(obj,&lv_image_class))continue;
        if(lv_obj_get_height(obj)==38){CHECK(lv_obj_get_y(obj)==395);continue;}
        images++;CHECK(lv_obj_get_width(obj)==210 && lv_obj_get_height(obj)==210);
        CHECK(lv_image_get_scale_x(obj)==256 && lv_image_get_scale_y(obj)==256);
        CHECK(lv_obj_get_style_image_opa(obj,0)==255);
    }
    CHECK(images==3);
}
static void probe_build(lv_obj_t *screen){(void)screen;}
static const lv_lib_pm_page_t probe_page={.name="probe",.build=probe_build};
static uint16_t center_pixel(lv_obj_t *tile){
    const lv_image_dsc_t *cover=lv_image_get_src(tile);
    CHECK(cover && cover->header.w==210 && cover->header.h==210);
    uint16_t pixel;memcpy(&pixel,cover->data+105*cover->header.stride+105*2,sizeof(pixel));
    return pixel;
}
void test_apps_hall_initial_catalog(void){
    lv_i18n_init(LV_I18N_LANG_ZH);
    lv_lib_pm_init();lv_lib_pm_register(&ui_page_home);lv_lib_pm_register(&ui_page_apps_list);
    simulator_apps_catalog_set(2);
    simulator_apps_chinese_title_set(1,"波浪模拟");
    set_fixture_title_font();
    simulator_apps_title_font_pending(true);
    ui_menu_apps_focus("test.fixture.second");
    simulator_apps_snapshot_unavailable(true);
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(120);
    lv_obj_t *root=hall_root(lv_screen_active());CHECK(root);
    lv_obj_t *center=lv_obj_get_child(root,1);
    CHECK(lv_obj_has_flag(lv_obj_get_child(root,0),LV_OBJ_FLAG_HIDDEN));
    CHECK(lv_obj_has_flag(lv_obj_get_child(root,2),LV_OBJ_FLAG_HIDDEN));
    CHECK(!lv_obj_has_flag(center,LV_OBJ_FLAG_HIDDEN) && visible_label(root,_(LV_I18N_APPS_ADD)));
    CHECK(center_pixel(center)==lv_color_to_u16(lv_color_white()));
    simulator_apps_snapshot_unavailable(false);advance(120);
    CHECK(visible_label(root,_(LV_I18N_ASSET_DELETE)) && !visible_label(root,"Test App 02"));
    /* Leave this card during a slow font read, then select it again. */
    test_pointer_down(130,220);advance(30);test_pointer_down(350,220);advance(30);
    test_pointer_up(350,220);advance(300);
    CHECK(visible_label(root,"Flappy Bird")); /* A legacy package has only its default title. */
    simulator_apps_title_font_pending(false);advance(80);
    CHECK(visible_label(root,"Flappy Bird") && !visible_label(root,"波浪模拟"));
    simulator_apps_title_font_pending(true);
    test_pointer_down(350,220);advance(30);test_pointer_down(130,220);advance(30);
    test_pointer_up(130,220);advance(300);
    CHECK(!visible_label(root,"Test App 02") && !visible_label(root,"Flappy Bird"));
    simulator_apps_title_font_pending(false);advance(80);
    lv_obj_t *label=visible_label(root,"波浪模拟");CHECK(label);
    const lv_font_t *face=lv_obj_get_style_text_font(label,0);
    lv_font_glyph_dsc_t g;
    const lv_font_t *menu_font = ui_font_get(UI_FONT_ROLE_MENU_ITEM)->font;
    CHECK(face->line_height == menu_font->line_height && face->base_line == menu_font->base_line);
    CHECK(lv_font_get_glyph_dsc(face,&g,'A',0) && g.resolved_font==face && g.adv_w==13);
    CHECK(lv_font_get_glyph_dsc(face,&g,0x6ce2,0) && g.adv_w==28 && g.box_w==3 && g.box_h==1);
    lv_draw_buf_t *ink=lv_draw_buf_create(g.box_w,g.box_h,LV_COLOR_FORMAT_A8,LV_STRIDE_AUTO);CHECK(ink);
    CHECK(lv_font_get_glyph_bitmap(&g,ink)==ink && ink->data[0]==0 && ink->data[1]==255 && ink->data[2]==0);
    lv_draw_buf_destroy(ink);
    CHECK(lv_font_get_glyph_dsc(face,&g,0x6d6a,0) && g.adv_w==28 && g.ofs_x==-3 && g.ofs_y==-2);
    CHECK(lv_font_get_glyph_dsc(face,&g,'Z',0) && g.resolved_font==menu_font);
    lv_font_glyph_dsc_t system_g;
    CHECK(lv_font_get_glyph_dsc(menu_font,&system_g,'Z',0) && g.adv_w==system_g.adv_w &&
          g.box_w==system_g.box_w && g.box_h==system_g.box_h && g.ofs_y==system_g.ofs_y);
    simulator_apps_title_font_set(NULL,NULL);
    simulator_apps_chinese_title_set(1,"龘");advance(120);
    CHECK(visible_label(root,"Test App 02")); /* Neither font covers this translation. */
    CHECK(center_pixel(center)==lv_color_to_u16(lv_color_hex(0xd0d5dc))); /* Synthetic cover centre. */
    CHECK(test_goto_without_animation("home")==ESP_OK);advance(300);
    ui_menu_apps_focus(NULL);
    puts("PASS unavailable hall catalog and restored selection");
}
void test_apps_hall_carousel(void){
    lv_i18n_init(LV_I18N_LANG_ZH);
    lv_lib_pm_init();lv_lib_pm_register(&ui_page_home);lv_lib_pm_register(&ui_page_apps_list);lv_lib_pm_register(&ui_page_app_install);lv_lib_pm_register(&ui_page_apps);
    simulator_apps_catalog_set(1);
    for(unsigned cycle=0;cycle<3;cycle++) {
        CHECK(test_goto_without_animation("apps")==ESP_OK);advance(400);
        svc_apps_snapshot_t state;CHECK(svc_apps_snapshot_get(&state)==ESP_OK);
        uint32_t session;CHECK(svc_apps_launch(&state.apps[0].app.id,&session)==ESP_OK);
        test_poll_ui();advance(400);CHECK(!strcmp(lv_lib_pm_current(),"app"));
        test_pointer_down(233,50);advance(30);test_pointer_up(233,50);advance(400);
        CHECK(!strcmp(lv_lib_pm_current(),"apps"));
        CHECK(has_handle(lv_screen_active()));
    }
    test_round_snapshot("build/ui_tests/hall_after_game_exit.bmp");
    lv_obj_t *return_screen=lv_screen_active(),*return_sheet=lv_obj_get_child(return_screen,0);
    CHECK(lv_obj_get_scroll_y(return_sheet)==932);
    test_pointer_down(233,26);advance(30);test_pointer_down(233,90);advance(40);
    CHECK(lv_screen_active()==return_screen && lv_obj_get_x(return_screen)==0);
    CHECK(lv_obj_get_scroll_y(return_sheet)<932 && lv_obj_get_scroll_y(return_sheet)>466);
    test_round_snapshot("build/ui_tests/hall_drag_partial.bmp");
    test_pointer_down(233,26);advance(40);test_pointer_up(233,26);advance(700);
    CHECK(lv_obj_get_scroll_y(return_sheet)==932 && has_handle(return_screen));
    test_pointer_down(233,26);advance(30);
    for(int y=46;y<=386;y+=20){
        test_pointer_down(233,y);advance(20);
        char frame[128];snprintf(frame,sizeof(frame),"build/ui_tests/hall_drag_%02d.bmp",(y-46)/20);
        test_round_snapshot(frame);
    }
    test_pointer_up(233,386);advance(700);
    CHECK(lv_screen_active()==return_screen && lv_obj_get_x(return_screen)==0);
    CHECK(lv_lib_sheet_is_home(return_sheet));
    test_round_snapshot("build/ui_tests/hall_drag_home.bmp");
    /* 收回抽屉后 push 再 pop（GIF、关机确认同路径）必须回首页而不是大厅。 */
    CHECK(!strcmp(lv_lib_pm_current(),"home"));
    CHECK(lv_lib_pm_register(&probe_page)==ESP_OK);
    CHECK(lv_lib_pm_push("probe")==ESP_OK);advance(400);
    lv_lib_pm_pop();advance(400);
    CHECK(!strcmp(lv_lib_pm_current(),"home"));
    CHECK(lv_lib_sheet_is_home(lv_obj_get_child(lv_screen_active(),0)));
    simulator_apps_catalog_set(1);CHECK(test_goto_without_animation("apps")==ESP_OK);advance(400);
    lv_obj_t *root=hall_root(lv_screen_active());CHECK(root);check(root);
    bool flappy=false;
    for(unsigned i=0;i<lv_obj_get_child_count(root);i++){
        lv_obj_t *obj=lv_obj_get_child(root,i);
        if(lv_obj_check_type(obj,&lv_label_class) && !strcmp(lv_label_get_text(obj),"Flappy Bird"))flappy=true;
    }
    CHECK(flappy);
    unsigned launches=simulator_apps_launch_count();
    test_pointer_down(233,220);advance(30);test_pointer_up(233,220);advance(100);
    CHECK(simulator_apps_launch_count()==launches+1);
    test_pointer_down(233,220);advance(30);test_pointer_up(233,220);advance(100);
    CHECK(simulator_apps_launch_count()==launches+1); /* One launch until navigation. */
    CHECK(test_goto_without_animation("home")==ESP_OK);advance(100);
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(400);
    root=hall_root(lv_screen_active());CHECK(root);check(root);launches=simulator_apps_launch_count();
    test_pointer_down(233,220);advance(700);test_pointer_up(233,220);advance(100);
    CHECK(simulator_apps_launch_count()==launches && !ui_menu_apps_modal_active());
    /* 不循环：首张向右拖只回弹；删除走底部灰色按钮并弹出确认框。 */
    test_pointer_down(130,220);advance(30);test_pointer_down(350,220);advance(30);
    test_pointer_up(350,220);advance(300);
    CHECK(visible_label(root,"Flappy Bird") && simulator_apps_launch_count()==launches);
    lv_obj_t *remove=visible_label(root,_(LV_I18N_ASSET_DELETE));CHECK(remove);
    lv_obj_t *button=lv_obj_get_parent(remove);
    lv_area_t area;lv_obj_get_coords(button,&area);
    CHECK(area.x2-area.x1+1==128 && area.y2-area.y1+1==48 && area.y1>=326 && area.y2<395);
    CHECK(lv_color_eq(lv_obj_get_style_bg_color(button,0),lv_color_hex(0x33373d)));
    tap((area.x1+area.x2)/2,(area.y1+area.y2)/2);
    CHECK(ui_menu_apps_modal_active() && visible_label(root,_(LV_I18N_APPS_DELETE_CONFIRM)));
    test_round_snapshot("build/ui_tests/hall_delete_confirm.bmp");
    CHECK(ui_menu_apps_back() && !ui_menu_apps_modal_active());
    CHECK(!visible_label(root,_(LV_I18N_APPS_DELETE_CONFIRM)));
    CHECK(simulator_apps_launch_count()==launches);
    lv_obj_t *image=lv_obj_get_child(root,0);
    const lv_image_dsc_t *cover=lv_image_get_src(image);CHECK(cover);
    uint16_t round_corner;memcpy(&round_corner,cover->data,2);
    CHECK(round_corner==lv_color_to_u16(lv_color_hex(0x101418)));
    test_round_snapshot("build/ui_tests/hall_round.bmp");
    for(unsigned n=0;n<4;n++){
        simulator_apps_catalog_set(n?6:1);
        if(n==1){simulator_apps_chinese_title_set(1,"波浪模拟");set_fixture_title_font();}
        advance(300);
        test_pointer_down(350,220);advance(30);
        test_pointer_down(260,220);advance(30);check(root);
        test_pointer_down(130,220);advance(30);check(root);
        test_pointer_up(130,220);advance(300);check(root);
        CHECK(hall_root(lv_screen_active())==root && lv_obj_get_x(root)==0 && lv_obj_get_y(root)==0);
        if(n==1) {
            CHECK(visible_label(root,"波浪模拟"));
            simulator_apps_title_font_set(NULL,NULL);
            lv_i18n_set_lang(LV_I18N_LANG_JA);
            lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED,NULL);
            CHECK(visible_label(root,"Test App 02")); /* Missing Japanese slot uses the header title. */
            lv_i18n_set_lang(LV_I18N_LANG_ZH);
            lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED,NULL);
            CHECK(visible_label(root,"波浪模拟"));
        }
        if(n==0){
            bool add_title=false,position=false;
            for(unsigned i=0;i<lv_obj_get_child_count(root);i++){
                lv_obj_t *obj=lv_obj_get_child(root,i);
                if(lv_obj_check_type(obj,&lv_label_class) && !strcmp(lv_label_get_text(obj),_(LV_I18N_APPS_ADD)))add_title=true;
                if(lv_obj_check_type(obj,&lv_image_class) && lv_obj_get_height(obj)==38){
                    const lv_image_dsc_t *dsc=lv_image_get_src(obj);CHECK(dsc);
                    uint16_t left,right;memcpy(&left,dsc->data+28*dsc->header.stride+74*2,2);
                    memcpy(&right,dsc->data+28*dsc->header.stride+154*2,2);
                    position=left==lv_color_to_u16(lv_color_hex(0x33373d)) &&
                             right==lv_color_to_u16(lv_color_hex(0x389bff));
                }
            }
            CHECK(add_title && position);
            /* 末尾“添加”卡：无删除按钮，继续左拖不会绕回第一张。 */
            CHECK(!visible_label(root,_(LV_I18N_ASSET_DELETE)));
            test_pointer_down(350,220);advance(30);test_pointer_down(130,220);advance(30);
            test_pointer_up(130,220);advance(300);
            CHECK(visible_label(root,_(LV_I18N_APPS_ADD)));
        }
    }
    simulator_apps_catalog_set(0);advance(300);check(root);
    lv_obj_t *progress=NULL;
    for(unsigned i=0;i<lv_obj_get_child_count(root);i++){
        lv_obj_t *obj=lv_obj_get_child(root,i);
        if(lv_obj_check_type(obj,&lv_image_class) && lv_obj_get_height(obj)==38)progress=obj;
    }
    CHECK(progress && lv_obj_get_y(progress)>326);
    test_round_snapshot("build/ui_tests/hall_add.bmp");
    test_pointer_down(233,220);advance(30);test_pointer_up(233,220);advance(350);
    CHECK(!strcmp(lv_lib_pm_current(),"app_install"));
    CHECK(test_goto_without_animation("home")==ESP_OK);advance(300);CHECK(simulator_cover_live()==0);
    for(unsigned i=0;i<12;i++){
        simulator_apps_catalog_set(6);CHECK(test_goto_without_animation("apps")==ESP_OK);advance(80);
        CHECK(test_goto_without_animation("home")==ESP_OK);advance(80);CHECK(simulator_cover_live()==0);
    }
    puts("PASS hall: app tap launch, duplicate suppression, fixed opaque images, install catalog change, swipe isolation, no hold launch, non-looping ends, delete button and confirm, progress, empty add entry, cleanup");
}
