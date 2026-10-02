/* Screenshot scenarios use the production hall and actual pointer events. */
#include "lvgl.h"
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
        ui_menu_apps_focus("demo.pomodoro");
        CHECK(lv_lib_pm_goto_dir("apps",LV_LIB_PM_DIR_NONE)==ESP_OK);advance(300);
        CHECK(label(lv_screen_active(),"Pomodoro"));
        unsigned launches=simulator_apps_launch_count();
        /* Real movement from the cover must cancel tap, even for a diagonal. */
        test_pointer_down(220,220);test_pointer_down(280,280);test_pointer_up(280,280);advance(300);
        CHECK(label(lv_screen_active(),"Pomodoro") && simulator_apps_launch_count()==launches);
        const int starts[][2]={{233,220},{233,82},{80,330}};
        for(unsigned i=0;i<3;i++){
            test_pointer_down(starts[i][0],starts[i][1]);
            test_pointer_down(starts[i][0],starts[i][1]+70);
            test_pointer_up(starts[i][0],starts[i][1]+70);advance(300);
            if(strcmp(lv_lib_pm_current(),"home")) fprintf(stderr,"Down start %u returned %s\n",i,lv_lib_pm_current());
            CHECK(!strcmp(lv_lib_pm_current(),"home"));
            CHECK(simulator_apps_launch_count()==launches);
            CHECK(lv_lib_pm_goto_dir("apps",LV_LIB_PM_DIR_NONE)==ESP_OK);advance(300);
        }
        test_pointer_down(233,220);test_pointer_down(90,220);test_pointer_down(233,220);
        test_pointer_up(233,220);advance(300);
        CHECK(label(lv_screen_active(),"Pomodoro") && simulator_apps_launch_count()==launches);
        test_pointer_down(233,220);test_pointer_down(213,220);test_pointer_up(213,220);advance(300);
        CHECK(label(lv_screen_active(),"Pomodoro") && simulator_apps_launch_count()==launches);
        /* Follow the actual card through the drag and snap, keeping its content. */
        lv_obj_t *card=center_card(lv_screen_active());CHECK(card);
        lv_obj_t *image=lv_obj_get_child(card,0);
        const void *source=lv_image_get_src(image);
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
        CHECK(label(lv_screen_active(),"Counter") && simulator_apps_launch_count()==launches);
        card=center_card(lv_screen_active());CHECK(card);
        const lv_image_dsc_t *cover=lv_image_get_src(lv_obj_get_child(card,0));
        CHECK(cover && cover->header.w==210 && lv_obj_get_style_opa(card,0)==LV_OPA_COVER);
        test_pointer_tap(66,220);advance(300);CHECK(label(lv_screen_active(),"Pomodoro"));
        capture("normal",names[language]);
        /* Partial neighbors switch by pointer; no accidental guest launch. */
        test_pointer_tap(398,220);advance(300);
        CHECK(label(lv_screen_active(),"Counter"));
        for(unsigned i=0;i<5;i++)test_pointer_tap(398,220);
        CHECK(label(lv_screen_active(),_(LV_I18N_APPS_ADD)));
        capture("add",names[language]);
        test_pointer_down(233,230);advance(650);test_pointer_up(233,230);advance(100);
        CHECK(!label(lv_screen_active(),_(LV_I18N_APPS_DELETE_CONFIRM)));
        test_pointer_tap(398,220);advance(300);
        test_pointer_down(233,230);advance(540);
        CHECK(!label(lv_screen_active(),_(LV_I18N_APPS_DELETE_CONFIRM)));
        advance(80);test_pointer_up(233,230);advance(100);
        CHECK(label(lv_screen_active(),_(LV_I18N_APPS_DELETE_CONFIRM)));
        lv_obj_t *cancel=label(lv_screen_active(),_(LV_I18N_TRANSFER_CANCEL));
        lv_obj_t *remove=label(lv_screen_active(),_(LV_I18N_ASSET_DELETE));CHECK(cancel&&remove);
        lv_area_t ca,ra;lv_obj_get_coords(lv_obj_get_parent(cancel),&ca);lv_obj_get_coords(lv_obj_get_parent(remove),&ra);
        CHECK(ca.x2-ca.x1==ra.x2-ra.x1 && ca.y2-ca.y1==ra.y2-ra.y1 && ra.x1-ca.x2-1==16);
        capture("delete",names[language]);
        test_pointer_tap(155,374);advance(200);
        const char *title=language?"蓝牙传输应用安装和管理设置":"Pomodoro Focus Timer With A Very Long Application Title";
        simulator_apps_title_set(0,title);advance(300);
        lv_obj_t *heading=label(lv_screen_active(),title);CHECK(heading);
        CHECK(lv_label_get_long_mode(heading)==LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
        capture("longtitle",names[language]);advance(2500);capture("longtitle_phase2",names[language]);
        CHECK(lv_lib_pm_goto_dir("home",LV_LIB_PM_DIR_NONE)==ESP_OK);advance(300);
    }
    puts("PASS hall EN/ZH previews, pointer drag/snap/reverse, diagonal cancels tap, cover/title/empty down return, 210px center, 600ms hold, equal buttons/gap, live marquee");
}
