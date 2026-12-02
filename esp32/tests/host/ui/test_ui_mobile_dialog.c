#include "test_navigation.h"
#include "lvgl.h"
#include "ui_apps_mobile_dialog.h"
#include "ui_input.h"
#include "lv_lib_pm.h"
#include "lv_i18n.h"
#include "svc_apps.h"
#include "home/ui_page_home.h"
#include "system/ui_page_charge.h"
#include "apps/ui_page_apps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void test_poll_ui(void);
void test_overlay_snapshot(const char *path);
void test_pointer_tap(int x,int y);
void test_dispatch_charger(bool usb,bool charging);
void simulator_apps_mobile_set(svc_apps_mobile_request_t);
unsigned simulator_apps_receive_close_count(void);
void simulator_apps_receive_set(svc_apps_receive_status_t,svc_apps_connection_t);
unsigned simulator_apps_mobile_responses(void);
uint32_t simulator_apps_mobile_responded_token(void);
bool simulator_apps_mobile_responded_allow(void);
#define CHECK(v) do{if(!(v)){fprintf(stderr,"FAIL remote dialog %d: %s\n",__LINE__,#v);exit(1);}}while(0)
static void advance(unsigned ms){for(unsigned i=0;i<ms;i+=10){lv_tick_inc(10);lv_timer_handler();}}
static svc_apps_mobile_request_t request(uint32_t token,svc_apps_mobile_kind_t kind)
{
    svc_apps_mobile_request_t value={.token=token,.kind=kind,.state=SVC_APPS_MOBILE_WAITING};
    snprintf(value.title,sizeof(value.title),"Flappy Bird");return value;
}
static bool text(lv_obj_t *obj,const char *value)
{
    if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN))return false;
    if(lv_obj_check_type(obj,&lv_label_class)&&!strcmp(lv_label_get_text(obj),value))return true;
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++)if(text(lv_obj_get_child(obj,i),value))return true;
    return false;
}
void test_apps_mobile_dialog(void)
{
    lv_i18n_set_lang(LV_I18N_LANG_EN);lv_lib_pm_init();
    CHECK(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_charge)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_apps_list)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_app_install)==ESP_OK);
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300);
    unsigned replies=simulator_apps_mobile_responses();
    svc_apps_mobile_request_t value=request(501,SVC_APPS_MOBILE_DELETE);
    snprintf(value.localized_titles[0],sizeof(value.localized_titles[0]),"波浪模拟");
    simulator_apps_mobile_set(value);test_poll_ui();
    CHECK(ui_apps_mobile_dialog_active());CHECK(text(lv_layer_top(),_(LV_I18N_APPS_REMOTE_DELETE)));
    CHECK(text(lv_layer_top(),"Flappy Bird"));
    lv_i18n_set_lang(LV_I18N_LANG_ZH);test_poll_ui();
    CHECK(text(lv_layer_top(),"Flappy Bird")); /* Legacy package, no glyphs for the translated title. */
    lv_i18n_set_lang(LV_I18N_LANG_EN);test_poll_ui();
    CHECK(text(lv_layer_top(),"Flappy Bird"));
    test_dispatch_charger(true,true);CHECK(!strcmp(lv_lib_pm_current(),"apps"));
    ui_input_key(UI_NOTIFY_KEY_LONG);CHECK(ui_apps_mobile_dialog_active());
    lv_obj_update_layout(lv_layer_top());
    test_pointer_tap(311,345);CHECK(simulator_apps_mobile_responses()==replies+1);
    CHECK(simulator_apps_mobile_responded_token()==501&&simulator_apps_mobile_responded_allow());
    ui_input_key(UI_NOTIFY_KEY_SHORT);CHECK(ui_apps_mobile_dialog_active());
    test_pointer_tap(311,345);CHECK(simulator_apps_mobile_responses()==replies+1);
    value.state=SVC_APPS_MOBILE_DONE;value.result=TINYRT_OK;simulator_apps_mobile_set(value);test_poll_ui();advance(100);
    CHECK(!ui_apps_mobile_dialog_active());test_dispatch_charger(false,false);
    value=request(502,SVC_APPS_MOBILE_DELETE);simulator_apps_mobile_set(value);test_poll_ui();
    CHECK(ui_apps_mobile_dialog_active());value.state=SVC_APPS_MOBILE_TIMED_OUT;simulator_apps_mobile_set(value);test_poll_ui();advance(100);
    CHECK(!ui_apps_mobile_dialog_active());CHECK(simulator_apps_mobile_responses()==replies+1);
    value=request(503,SVC_APPS_MOBILE_DELETE);simulator_apps_mobile_set(value);test_poll_ui();
    value=request(504,SVC_APPS_MOBILE_DELETE);simulator_apps_mobile_set(value);
    test_pointer_tap(311,345);CHECK(simulator_apps_mobile_responses()==replies+1);
    test_poll_ui();CHECK(ui_apps_mobile_dialog_active());
    ui_input_key(UI_NOTIFY_KEY_SHORT);advance(100);
    CHECK(!ui_apps_mobile_dialog_active());CHECK(simulator_apps_mobile_responded_token()==504&&!simulator_apps_mobile_responded_allow());
    value=request(505,SVC_APPS_MOBILE_DELETE);simulator_apps_mobile_set(value);test_poll_ui();test_pointer_tap(311,345);
    value.state=SVC_APPS_MOBILE_DONE;value.result=TINYRT_IO_ERROR;simulator_apps_mobile_set(value);test_poll_ui();
    CHECK(ui_apps_mobile_dialog_active()&&text(lv_layer_top(),_(LV_I18N_APPS_DELETE_FAILED)));
    test_pointer_tap(155,345);advance(100);CHECK(!ui_apps_mobile_dialog_active());
    value=request(506,SVC_APPS_MOBILE_INSTALL);simulator_apps_mobile_set(value);test_poll_ui();
    CHECK(text(lv_layer_top(),_(LV_I18N_APPS_REMOTE_INSTALL)));test_pointer_tap(311,345);
    CHECK(!strcmp(lv_lib_pm_current(),"apps"));
    value.state=SVC_APPS_MOBILE_DONE;value.result=TINYRT_OK;simulator_apps_mobile_set(value);test_poll_ui();advance(350);
    CHECK(!ui_apps_mobile_dialog_active());CHECK(!strcmp(lv_lib_pm_current(),"app_install"));
    /* A disconnected sender can obtain a fresh grant while the receive page
     * remains open. Rebuilding this same page would close that new grant. */
    svc_apps_receive_status_t receiving;
    CHECK(svc_apps_receive_status_get(&receiving)==ESP_OK && receiving.listening);
    simulator_apps_receive_set(receiving,(svc_apps_connection_t){.bonded=true});advance(300);
    unsigned closes=simulator_apps_receive_close_count();
    value=request(507,SVC_APPS_MOBILE_INSTALL);value.permissions_known=true;value.permissions=0x341;
    simulator_apps_mobile_set(value);test_poll_ui();
    CHECK(ui_apps_mobile_dialog_active() && !strcmp(lv_lib_pm_current(),"app_install"));
    test_pointer_tap(311,345);CHECK(simulator_apps_mobile_responded_token()==507);
    value.state=SVC_APPS_MOBILE_DONE;value.result=TINYRT_OK;
    simulator_apps_mobile_set(value);test_poll_ui();advance(350);
    CHECK(!ui_apps_mobile_dialog_active() && !strcmp(lv_lib_pm_current(),"app_install"));
    CHECK(simulator_apps_receive_close_count()==closes);
    CHECK(svc_apps_receive_status_get(&receiving)==ESP_OK && receiving.listening);
    puts("PASS reconnect installation confirmation preserves existing receive page and does not close its fresh grant");
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300);
    const lv_i18n_lang_t languages[]={LV_I18N_LANG_EN,LV_I18N_LANG_ZH};
    const char *names[]={"en","zh"};
    for(unsigned language=0;language<2;language++)for(unsigned kind=1;kind<=2;kind++){
        lv_i18n_set_lang(languages[language]);
        value=request(600+language*10+kind,(svc_apps_mobile_kind_t)kind);
        simulator_apps_mobile_set(value);test_poll_ui();advance(100);
        char path[200];snprintf(path,sizeof(path),"build/ui_tests/mobile_%s_%s.bmp",kind==1?"delete":"install",names[language]);
        test_overlay_snapshot(path);
        if(kind==1){
            test_pointer_tap(311,345);value.state=SVC_APPS_MOBILE_DONE;value.result=TINYRT_IO_ERROR;
            simulator_apps_mobile_set(value);test_poll_ui();advance(100);
            snprintf(path,sizeof(path),"build/ui_tests/mobile_failed_%s.bmp",names[language]);test_overlay_snapshot(path);
        }
        ui_apps_mobile_dialog_back();advance(100);
    }
    puts("PASS remote delete/install exact-token pointer confirmation, charging/key protection, timeout, stale replacement, cancel, failure and delayed install entry");
}
