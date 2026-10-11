#include "test_navigation.h"
/* Screenshot scenarios use the production hall and actual pointer events. */
#include "lvgl.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "src/draw/lv_draw_buf_private.h"
#include "lv_lib_pm.h"
#include "apps/ui_page_apps.h"
#include "home/ui_page_home.h"
#include "lv_i18n.h"
#include "ui_notify.h"
#include "menu/ui_menu_host.h"
#include "menu/views/ui_menu_views.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void simulator_apps_catalog_set(unsigned count);
void simulator_apps_title_set(unsigned index,const char *title);
void test_pointer_tap(int x,int y);
void test_pointer_down(int x,int y);
void test_pointer_up(int x,int y);
void test_round_snapshot(const char *path);
unsigned simulator_apps_launch_count(void);
unsigned simulator_cover_live(void);
unsigned simulator_cover_flappy_requests(uint16_t edge);
void simulator_cover_outcome(const char *id,uint16_t edge,int mode);
#define CHECK(v) do {if(!(v)){fprintf(stderr,"FAIL hall visuals %d: %s\n",__LINE__,#v);exit(1);}}while(0)
static void advance(unsigned ms)
{
    for(unsigned i=0;i<ms;i+=10){lv_tick_inc(10);lv_timer_handler();}
}
static lv_obj_t *label(lv_obj_t *obj,const char *text)
{
    if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN))return NULL;
    if(lv_obj_check_type(obj,&lv_label_class)&&!strcmp(lv_label_get_text(obj),text))return obj;
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++){
        lv_obj_t *found=label(lv_obj_get_child(obj,i),text);if(found)return found;
    }
    return NULL;
}
static void capture(const char *state,const char *lang)
{
    char path[200];snprintf(path,sizeof(path),"build/ui_tests/hall_%s_%s.bmp",state,lang);
    test_round_snapshot(path);
}
static lv_obj_t *center_card(lv_obj_t *obj)
{
    if(lv_obj_get_width(obj)==210 && lv_obj_get_height(obj)==210 && lv_obj_get_y(obj)==116) return obj;
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++){
        lv_obj_t *found=center_card(lv_obj_get_child(obj,i));if(found)return found;
    }
    return NULL;
}
static void check_baked_card(lv_obj_t *card)
{
    CHECK(card && lv_obj_get_style_radius(card,0)==0);
    CHECK(!lv_obj_get_style_clip_corner(card,0));
    CHECK(lv_obj_get_style_bg_opa(card,0)==LV_OPA_TRANSP);
    lv_obj_t *image=lv_obj_get_child(card,0);
    const lv_image_dsc_t *cover=lv_image_get_src(image);
    CHECK(cover && !lv_obj_has_flag(image,LV_OBJ_FLAG_HIDDEN));
    CHECK(cover->header.cf==LV_COLOR_FORMAT_RGB565);
    CHECK(cover->header.w==210 && cover->header.h==210);
    /* 全局大厅底色 #101418；烘焙后左上角必须与背景一致。 */
    uint16_t corner;memcpy(&corner,cover->data,sizeof(corner));
    CHECK(corner==lv_color_to_u16(lv_color_hex(0x101418)));
    CHECK(lv_obj_has_flag(lv_obj_get_child(card,1),LV_OBJ_FLAG_HIDDEN));
}
typedef struct { unsigned images,transforms; } draw_counts_t;
static void count_image_tasks(lv_event_t *event)
{
    lv_draw_task_t *task=lv_event_get_draw_task(event);
    if(lv_draw_task_get_type(task)!=LV_DRAW_TASK_TYPE_IMAGE)return;
    const lv_draw_image_dsc_t *dsc=lv_draw_task_get_draw_dsc(task);
    draw_counts_t *counts=lv_event_get_user_data(event);counts->images++;
    if(dsc->rotation || dsc->scale_x!=256 || dsc->scale_y!=256)counts->transforms++;
}
static void compare_side_draws(lv_obj_t *image,const lv_image_dsc_t *large)
{
    const void *native=lv_image_get_src(image);
    draw_counts_t counts={0};
    lv_obj_add_flag(image,LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
    lv_obj_add_event_cb(image,count_image_tasks,LV_EVENT_DRAW_TASK_ADDED,&counts);
    /* Reproduce the old retained 210px source, then redraw the native-size cache. */
    lv_image_set_src(image,large);lv_image_set_scale(image,150*256/210);
    lv_obj_invalidate(image);lv_refr_now(NULL);
    unsigned old_transforms=counts.transforms;CHECK(old_transforms>0);
    counts=(draw_counts_t){0};
    lv_image_set_src(image,native);lv_image_set_scale(image,256);
    lv_obj_invalidate(image);lv_refr_now(NULL);
    CHECK(counts.images>0 && counts.transforms==0);
    printf("PASS side redraw image transform tasks: %u -> %u (native image tasks=%u)\n",
           old_transforms,counts.transforms,counts.images);
    lv_obj_remove_event_cb(image,count_image_tasks);
    lv_obj_remove_flag(image,LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
    lv_image_cache_drop(large);
}
static void test_cover_cache(void)
{
    CHECK(simulator_cover_live()==0);
    simulator_apps_catalog_set(6);
    for(unsigned failure=0;failure<2;failure++) {
        ui_menu_apps_focus("test.fixture.second");
        simulator_cover_outcome("demo.sky-hop",210,1);
        CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300);
        test_pointer_tap(66,220);advance(300);
        CHECK(label(lv_screen_active(),"Flappy Bird"));
        lv_obj_t *image=lv_obj_get_child(center_card(lv_screen_active()),0);
        const lv_image_dsc_t *cover=lv_image_get_src(image);
        CHECK(cover && cover->header.w==150); /* Pending upgrade keeps visible fallback. */
        unsigned small=simulator_cover_flappy_requests(150),large=simulator_cover_flappy_requests(210);
        simulator_cover_outcome("demo.sky-hop",210,failure?2:0);advance(300);
        cover=lv_image_get_src(image);
        CHECK(cover && cover->header.w==(failure?150:210));
        for(unsigned i=0;i<4;i++) {
            test_pointer_tap(398,220);advance(300);
            cover=lv_image_get_src(image);
            CHECK(cover && cover->header.w==150 && lv_image_get_scale_x(image)==256);
            test_pointer_tap(66,220);advance(300);
            CHECK(label(lv_screen_active(),"Flappy Bird"));
        }
        CHECK(simulator_cover_flappy_requests(150)==small && simulator_cover_flappy_requests(210)==large);
        CHECK(test_goto_without_animation("home")==ESP_OK);advance(300);
        CHECK(simulator_cover_live()==0);
    }
    /* Page teardown also releases a still-pending request. */
    simulator_cover_outcome("demo.sky-hop",210,1);ui_menu_apps_focus("demo.sky-hop");
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300);
    CHECK(test_goto_without_animation("home")==ESP_OK);advance(300);
    CHECK(simulator_cover_live()==0);simulator_cover_outcome(NULL,0,0);
    puts("PASS cover cache: native 150px sides/scale256, 8 return trips without repeat size requests, pending/failure fallback and zero live handles after teardown");
}
static lv_draw_buf_malloc_cb_t saved_buffer_malloc;
static void *reject_cover_buffer(size_t bytes, lv_color_format_t format)
{
    if (format==LV_COLOR_FORMAT_RGB565 && bytes>=150u*150u*2u) return NULL;
    return saved_buffer_malloc(bytes,format);
}
static void test_cover_allocation_failure(void)
{
    simulator_apps_catalog_set(0);ui_menu_apps_focus(NULL);
    lv_draw_buf_handlers_t *handlers=lv_draw_buf_get_handlers();
    saved_buffer_malloc=handlers->buf_malloc_cb;
    handlers->buf_malloc_cb=reject_cover_buffer;
    CHECK(test_goto_without_animation("apps")==ESP_OK);
    handlers->buf_malloc_cb=saved_buffer_malloc;advance(100);
    lv_obj_t *card=center_card(lv_screen_active());CHECK(card);
    CHECK(!lv_obj_has_flag(lv_obj_get_child(card,1),LV_OBJ_FLAG_HIDDEN));
    CHECK(lv_obj_get_style_bg_opa(card,0)>LV_OPA_TRANSP);
    CHECK(test_goto_without_animation("home")==ESP_OK);advance(300);
    CHECK(simulator_cover_live()==0);
    puts("PASS cover buffer allocation failure keeps the add card visible and exits cleanly");
}
void test_apps_hall_visuals(void)
{
    const lv_i18n_lang_t languages[]={LV_I18N_LANG_EN,LV_I18N_LANG_ZH};
    const char *names[]={"en","zh"};
    lv_lib_pm_init();
    CHECK(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_apps_list)==ESP_OK);
    for(unsigned language=0;language<2;language++){
        lv_i18n_set_lang(languages[language]);
        simulator_apps_catalog_set(6);
        ui_menu_apps_focus("demo.sky-hop");
        CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300);
        CHECK(label(lv_screen_active(),"Flappy Bird"));
        check_baked_card(center_card(lv_screen_active()));
        unsigned launches=simulator_apps_launch_count();
        /* Real movement from the cover must cancel tap, even for a diagonal. */
        test_pointer_down(220,220);test_pointer_down(280,280);test_pointer_up(280,280);advance(300);
        CHECK(label(lv_screen_active(),"Flappy Bird") && simulator_apps_launch_count()==launches);
        const int starts[][2]={{233,220},{233,82},{80,330}};
        for(unsigned i=0;i<3;i++){
            test_pointer_down(starts[i][0],starts[i][1]);
            test_pointer_down(starts[i][0],starts[i][1]+70);
            test_pointer_up(starts[i][0],starts[i][1]+70);advance(300);
            if(strcmp(lv_lib_pm_current(),"home")) fprintf(stderr,"Down start %u returned %s\n",i,lv_lib_pm_current());
            CHECK(!strcmp(lv_lib_pm_current(),"home"));
            CHECK(simulator_apps_launch_count()==launches);
            CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300);
        }
        test_pointer_down(233,220);test_pointer_down(90,220);test_pointer_down(233,220);
        test_pointer_up(233,220);advance(300);
        CHECK(label(lv_screen_active(),"Flappy Bird") && simulator_apps_launch_count()==launches);
        test_pointer_down(233,220);test_pointer_down(213,220);test_pointer_up(213,220);advance(300);
        CHECK(label(lv_screen_active(),"Flappy Bird") && simulator_apps_launch_count()==launches);
        /* Follow the actual card through the drag and snap, keeping its content. */
        lv_obj_t *card=center_card(lv_screen_active());CHECK(card);
        lv_obj_t *image=lv_obj_get_child(card,0);
        const void *source=lv_image_get_src(image);
        lv_image_dsc_t original_cover=*(const lv_image_dsc_t *)source;
        test_pointer_down(260,220);test_pointer_down(200,220);
        CHECK(lv_obj_get_x(card)<128 && lv_image_get_src(image)==source);
        CHECK(simulator_apps_launch_count()==launches);
        if(!language) capture("swipe_00",names[language]);
        test_pointer_up(200,220);
        for(unsigned i=1;i<=9;i++){
            advance(20);
            if(!language){char state[32];snprintf(state,sizeof(state),"swipe_%02u",i);capture(state,names[language]);}
        }
        advance(300);
        CHECK(label(lv_screen_active(),"Test App 02") && simulator_apps_launch_count()==launches);
        /* The former center now has a native-size side cover, without a transform. */
        const lv_image_dsc_t *side_cover=lv_image_get_src(image);
        CHECK(side_cover && side_cover->header.w==150 && lv_image_get_scale_x(image)==256);
        compare_side_draws(image,&original_cover);
        card=center_card(lv_screen_active());CHECK(card);
        const lv_image_dsc_t *cover=lv_image_get_src(lv_obj_get_child(card,0));
        CHECK(cover && cover->header.w==210 && lv_obj_get_style_opa(card,0)==LV_OPA_COVER);
        test_pointer_tap(66,220);advance(300);CHECK(label(lv_screen_active(),"Flappy Bird"));
        capture("normal",names[language]);
        /* Partial neighbors switch by pointer; no accidental guest launch. */
        /* 列表不循环：首张向左无邻居，点击左侧/右拖都停在原处。 */
        test_pointer_tap(66,220);advance(300);CHECK(label(lv_screen_active(),"Flappy Bird"));
        test_pointer_down(200,220);test_pointer_down(380,220);test_pointer_up(380,220);advance(300);
        CHECK(label(lv_screen_active(),"Flappy Bird") && simulator_apps_launch_count()==launches);
        test_pointer_tap(398,220);advance(300);
        CHECK(label(lv_screen_active(),"Test App 02"));
        for(unsigned i=0;i<5;i++)test_pointer_tap(398,220);
        CHECK(label(lv_screen_active(),_(LV_I18N_APPS_ADD)));
        check_baked_card(center_card(lv_screen_active()));
        /* 添加卡在末尾：不回到第一张，也不显示删除按钮。 */
        CHECK(!label(lv_screen_active(),_(LV_I18N_ASSET_DELETE)));
        test_pointer_tap(398,220);advance(300);CHECK(label(lv_screen_active(),_(LV_I18N_APPS_ADD)));
        test_pointer_down(300,220);test_pointer_down(100,220);test_pointer_up(100,220);advance(300);
        CHECK(label(lv_screen_active(),_(LV_I18N_APPS_ADD)));
        capture("add",names[language]);
        for(unsigned i=0;i<6;i++)test_pointer_tap(66,220);
        advance(300);CHECK(label(lv_screen_active(),"Flappy Bird"));
        /* 长按封面不再删除；删除只走底部按钮。 */
        test_pointer_down(233,230);advance(700);test_pointer_up(233,230);advance(100);
        CHECK(!label(lv_screen_active(),_(LV_I18N_APPS_DELETE_CONFIRM)));
        CHECK(!label(lv_screen_active(),_(LV_I18N_APPS_OPEN_HINT)));
        lv_obj_t *button=label(lv_screen_active(),_(LV_I18N_ASSET_DELETE));CHECK(button);
        lv_area_t ba;lv_obj_get_coords(lv_obj_get_parent(button),&ba);
        CHECK(ba.x2-ba.x1+1==160 && ba.y2-ba.y1+1==52 && ba.y1>=326);
        test_pointer_tap((ba.x1+ba.x2)/2,(ba.y1+ba.y2)/2);advance(100);
        CHECK(label(lv_screen_active(),_(LV_I18N_APPS_DELETE_CONFIRM)));
        lv_obj_t *cancel=label(lv_screen_active(),_(LV_I18N_TRANSFER_CANCEL));
        /* 弹窗内的“删除”，不是底部按钮。 */
        lv_obj_t *dialog=lv_obj_get_parent(label(lv_screen_active(),_(LV_I18N_APPS_DELETE_CONFIRM)));
        lv_obj_t *remove=label(dialog,_(LV_I18N_ASSET_DELETE));
        CHECK(cancel&&remove);
        lv_area_t ca,ra;lv_obj_get_coords(lv_obj_get_parent(cancel),&ca);lv_obj_get_coords(lv_obj_get_parent(remove),&ra);
        CHECK(ca.x2-ca.x1==ra.x2-ra.x1 && ca.y2-ca.y1==ra.y2-ra.y1 && ra.x1-ca.x2-1==16);
        capture("delete",names[language]);
        test_pointer_tap(155,374);advance(200);
        const char *title=language?"蓝牙传输应用安装和管理设置":"Flappy Bird Game With A Very Long Application Title";
        simulator_apps_title_set(0,title);advance(300);
        lv_obj_t *heading=label(lv_screen_active(),title);CHECK(heading);
        CHECK(lv_label_get_long_mode(heading)==LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
        capture("longtitle",names[language]);advance(2500);capture("longtitle_phase2",names[language]);
        CHECK(test_goto_without_animation("home")==ESP_OK);advance(300);
    }
    test_cover_cache();
    /* A completed cover should appear without waiting for the catalog poll. */
    for(unsigned mode=1;mode<=3;mode+=2) {
        simulator_apps_catalog_set(6);ui_menu_apps_focus("demo.sky-hop");
        simulator_cover_outcome("demo.sky-hop",210,mode);
        CHECK(test_goto_without_animation("apps")==ESP_OK);advance(10);
        lv_obj_t *image=lv_obj_get_child(center_card(lv_screen_active()),0);
        check_baked_card(center_card(lv_screen_active())); /* 等待封面也显示烘焙占位图。 */
        simulator_cover_outcome(NULL,0,0);advance(mode==3?250:50);
        CHECK(!lv_obj_has_flag(image,LV_OBJ_FLAG_HIDDEN) && lv_image_get_src(image));
        CHECK(test_goto_without_animation("home")==ESP_OK);advance(300);CHECK(simulator_cover_live()==0);
    }
    puts("PASS hall covers become visible promptly after completion or temporary queue rejection");
    puts("PASS hall EN/ZH previews, pointer drag/snap/reverse, diagonal cancels tap, cover/title/empty down return, 210px center, non-looping ends, delete button (no hold), equal buttons/gap, live marquee");
    test_cover_allocation_failure();
}
