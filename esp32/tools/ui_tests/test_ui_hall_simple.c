#include "test_navigation.h"
#include "lvgl.h"
#include "lv_i18n.h"
#include "apps/ui_page_apps.h"

#include "home/ui_page_home.h"
#include "menu/views/ui_menu_views.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void simulator_apps_catalog_set(unsigned count);
unsigned simulator_apps_launch_count(void);
unsigned simulator_cover_live(void);
void test_pointer_down(int x,int y);
void test_pointer_up(int x,int y);
void test_round_snapshot(const char *path);
#if CONFIG_TINYRT_HALL_SIMPLE
void ui_menu_apps_simple_round(bool rounded);
#define CHECK(v) do{if(!(v)){fprintf(stderr,"FAIL simple hall %d: %s\n",__LINE__,#v);exit(1);}}while(0)
static void advance(unsigned ms){for(unsigned i=0;i<ms;i+=10){lv_tick_inc(10);lv_timer_handler();}}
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
void test_apps_hall_simple(void){
    lv_i18n_init(LV_I18N_LANG_ZH);
    lv_lib_pm_init();lv_lib_pm_register(&ui_page_home);lv_lib_pm_register(&ui_page_apps_list);lv_lib_pm_register(&ui_page_app_install);
    simulator_apps_catalog_set(1);CHECK(test_goto_without_animation("apps")==ESP_OK);advance(400);
    lv_obj_t *root=lv_screen_active();check(root);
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
    root=lv_screen_active();check(root);launches=simulator_apps_launch_count();
    test_pointer_down(233,220);advance(700);test_pointer_up(233,220);advance(100);
    CHECK(simulator_apps_launch_count()==launches && !ui_menu_apps_modal_active());
    lv_obj_t *image=lv_obj_get_child(root,0);
    const lv_image_dsc_t *cover=lv_image_get_src(image);CHECK(cover);
    uint16_t round_corner;memcpy(&round_corner,cover->data,2);
    CHECK(round_corner==lv_color_to_u16(lv_color_hex(0x101418)));
    test_round_snapshot("build/ui_tests/simple_round.bmp");
    ui_menu_apps_simple_round(false);advance(100);
    cover=lv_image_get_src(image);CHECK(cover);
    uint16_t square_corner;memcpy(&square_corner,cover->data,2);CHECK(square_corner!=round_corner);
    test_round_snapshot("build/ui_tests/simple_square.bmp");
    for(unsigned n=0;n<4;n++){
        simulator_apps_catalog_set(n?6:1);advance(300);
        test_pointer_down(350,220);advance(30);
        test_pointer_down(260,220);advance(30);check(root);
        test_pointer_down(130,220);advance(30);check(root);
        test_pointer_up(130,220);advance(300);check(root);
        CHECK(lv_screen_active()==root && lv_obj_get_x(root)==0 && lv_obj_get_y(root)==0);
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
        }
    }
    simulator_apps_catalog_set(0);advance(300);check(root);
    lv_obj_t *progress=NULL;
    for(unsigned i=0;i<lv_obj_get_child_count(root);i++){
        lv_obj_t *obj=lv_obj_get_child(root,i);
        if(lv_obj_check_type(obj,&lv_image_class) && lv_obj_get_height(obj)==38)progress=obj;
    }
    CHECK(progress && lv_obj_get_y(progress)>326);
    ui_menu_apps_simple_round(true);advance(100);
    test_round_snapshot("build/ui_tests/simple_add.bmp");
    test_pointer_down(233,220);advance(30);test_pointer_up(233,220);advance(350);
    CHECK(!strcmp(lv_lib_pm_current(),"app_install"));
    CHECK(test_goto_without_animation("home")==ESP_OK);advance(300);CHECK(simulator_cover_live()==0);
    for(unsigned i=0;i<12;i++){
        simulator_apps_catalog_set(6);CHECK(test_goto_without_animation("apps")==ESP_OK);advance(80);
        CHECK(test_goto_without_animation("home")==ESP_OK);advance(80);CHECK(simulator_cover_live()==0);
    }
    puts("PASS simple hall: app tap launch, duplicate suppression, fixed opaque images, install catalog change, swipe isolation, no hold launch, progress, empty add entry, cleanup");
}
#else
void test_apps_hall_simple(void){fprintf(stderr,"Configure EEBADGE_HALL_SIMPLE=ON\n");exit(1);}
#endif
