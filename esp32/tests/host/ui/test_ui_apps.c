#include "svc_settings.h"
#include "apps/ui_app_draw.h"
#include "tinyrt_gfx.h"
#include "test_navigation.h"
/* Real production UI navigation and idle handlers; service is the host double. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "lv_lib_pm.h"
#include "svc_apps.h"
#include "home/ui_page_home.h"
#include "system/ui_page_charge.h"
#include "apps/ui_page_apps.h"
#include "apps/ui_app_draw.h"
#include "ui_input.h"
#include "ui_icons.h"
#include "common/ui_transfer_layout.h"
#include "lv_i18n.h"
#include "ui_notify.h"
#include "menu/views/ui_menu_views.h"

void test_dispatch_charger(bool usb, bool charging);
void test_dispatch_charger_pending(bool usb, bool charging);
void test_dispatch_button(unsigned kind);
void test_poll_ui(void);
void test_dispatch_frame_ready(void);
unsigned simulator_apps_launch_count(void);
unsigned simulator_apps_stop_count(void);
unsigned simulator_apps_counter(void);
unsigned simulator_apps_input_count(unsigned kind);
void simulator_apps_take_edge(uint32_t session);
void simulator_apps_take_key(bool value);
void simulator_apps_guest_exit(uint32_t session);
void test_pointer_tap(int x, int y);
void test_pointer_hold(int x,int y,unsigned ms);
void test_pointer_down(int x,int y);
void test_pointer_up(int x,int y);
void simulator_apps_title_set(unsigned index,const char *title);
void test_pointer_swipe(int from_x,int to_x,int y);
void test_round_snapshot(const char *path);
void simulator_apps_frame_set(const tinyrt_frame_t *frame);
void simulator_apps_catalog_set(unsigned count);
void simulator_apps_receive_set(svc_apps_receive_status_t,svc_apps_connection_t);
void simulator_apps_close_error(esp_err_t error);
extern esp_err_t sim_apps_open_error;
extern esp_err_t sim_repair_error;
extern unsigned sim_repair_calls;
extern esp_err_t sim_uninstall_error;
unsigned simulator_apps_uninstall_count(void);
void simulator_apps_uninstall_status_set(svc_apps_uninstall_status_t value);
void simulator_apps_uninstall_complete(tinyrt_status_t result);
void simulator_apps_version_set(unsigned index,uint32_t version);
unsigned simulator_apps_snapshot_live(void);
void simulator_apps_snapshot_fail(unsigned nth);
void simulator_apps_notice_set(svc_apps_notice_t notice);
void simulator_apps_state_set(svc_apps_state_t state);
void simulator_apps_quarantine(void);
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

static void advance(unsigned ms, bool poll)
{
    for (unsigned i=0;i<ms;i+=10) {
        lv_tick_inc(10);
        lv_timer_handler();
        if (poll && i%50==0) test_poll_ui();
    }
}
static void expect_page(const char *name)
{
    CHECK(lv_lib_pm_current()!=NULL);
    if (strcmp(lv_lib_pm_current(),name))
        fprintf(stderr,"Expected page %s, actual %s; stop calls %u\n",name,lv_lib_pm_current(),simulator_apps_stop_count());
    CHECK(!strcmp(lv_lib_pm_current(),name));
}
static void expect_running(uint32_t session, unsigned stops)
{
    svc_apps_snapshot_t snapshot;
    CHECK(svc_apps_snapshot_get(&snapshot)==ESP_OK);
    CHECK(snapshot.state==SVC_APPS_RUNNING && snapshot.session==session);
    CHECK(simulator_apps_stop_count()==stops);
}
static uint32_t app_canvas_crc(void)
{
    lv_obj_t *canvas=lv_obj_get_child(lv_screen_active(),0);
    CHECK(lv_obj_check_type(canvas,&lv_canvas_class));
    const lv_draw_buf_t *buffer=lv_canvas_get_draw_buf(canvas);CHECK(buffer);
    uint32_t crc=UINT32_MAX;
    for(size_t i=0;i<(size_t)buffer->header.h*buffer->header.stride;i++) {
        crc^=buffer->data[i];
        for(unsigned bit=0;bit<8;bit++)crc=(crc>>1)^(0xedb88320u & (0u-(crc&1u)));
    }
    return ~crc;
}
static void expect_app_input_frame(uint32_t session, unsigned stops)
{
    expect_page("app");expect_running(session,stops);
    uint32_t before=app_canvas_crc();
    unsigned presses=simulator_apps_input_count(3), releases=simulator_apps_input_count(1);
    unsigned touches=simulator_apps_counter();
    test_pointer_tap(233,220);test_dispatch_frame_ready();advance(100,true);
    expect_page("app");expect_running(session,stops);
    CHECK(simulator_apps_input_count(3)==presses+1 && simulator_apps_input_count(1)==releases+1);
    CHECK(simulator_apps_counter()==touches+1);
    CHECK(app_canvas_crc()!=before); /* Production canvas consumed a new guest frame. */
}
static bool has_text(lv_obj_t *obj,const char *text)
{
    if(lv_obj_check_type(obj,&lv_label_class) && !strcmp(lv_label_get_text(obj),text)) return true;
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++) if(has_text(lv_obj_get_child(obj,i),text)) return true;
    return false;
}
typedef struct { unsigned pixels, outside; } app_flush_stats_t;
static void app_flush_area(lv_event_t *event)
{
    app_flush_stats_t *stats=lv_event_get_user_data(event);
    const lv_area_t *area=lv_event_get_param(event);
    stats->pixels+=(unsigned)(area->x2-area->x1+1)*(unsigned)(area->y2-area->y1+1);
    if(area->x1<105||area->x2>360||area->y1<95||area->y2>334)stats->outside++;
}
static void test_app_bitmap_damage(void)
{
    /* Repeated NES frames must not repaint the static controls/full display.
     * Exercise the real page timer, canvas renderer and LVGL display flush. */
    static tinyrt_frame_t frame;
    memset(&frame,0,sizeof(frame));frame.count=5;frame.pixel_bytes=256*240*2;
    frame.commands[0]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_CLEAR,.rgb=0x0b1520};
    frame.commands[1]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_RGB565,.x=105,.y=95,.w=256,.h=240};
    frame.commands[2]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_RECT,.x=120,.y=120,.w=10,.h=10,.rgb=0xff0000};
    frame.commands[3]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_ROUND_RECT,.x=213,.y=347,.w=40,.h=36,.radius=8,.rgb=0x263c50};
    frame.commands[4]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_TEXT_BOX,.x=213,.y=347,.w=40,.h=36,.font_px=18,.align=1,.rgb=0xffffff};
    memcpy(frame.commands[4].text,"UP",3);
    simulator_apps_frame_set(&frame);
    svc_apps_snapshot_t state;CHECK(svc_apps_snapshot_get(&state)==ESP_OK);
    uint32_t session;CHECK(svc_apps_launch(&state.apps[0].app.id,&session)==ESP_OK);
    test_poll_ui();advance(500,true);expect_page("app");
    unsigned presses=simulator_apps_input_count(3),releases=simulator_apps_input_count(1);
    simulator_apps_take_edge(session);
    test_pointer_down(450,233);
    CHECK(simulator_apps_input_count(3)==presses+1);
    test_pointer_up(450,233);
    unsigned owned_moves=simulator_apps_input_count(4);
    test_pointer_swipe(450,340,233);
    expect_page("app");
    CHECK(simulator_apps_input_count(4)>owned_moves && simulator_apps_input_count(1)==releases+2);
    simulator_apps_take_edge(0);
    presses=simulator_apps_input_count(3);releases=simulator_apps_input_count(1);
    test_pointer_tap(233,220);advance(100,false);
    CHECK(simulator_apps_input_count(3)==presses+1&&simulator_apps_input_count(1)==releases+1);
    /* The former host button area now belongs to the application. */
    test_pointer_tap(233,50);advance(100,false);expect_page("app");
    CHECK(simulator_apps_input_count(3)==presses+2&&simulator_apps_input_count(1)==releases+2);
    /* Edge taps still work; short claimed swipes cancel without a Guest tap. */
    unsigned edge_presses=simulator_apps_input_count(3),edge_releases=simulator_apps_input_count(1);
    test_pointer_tap(450,233);advance(100,false);expect_page("app");
    CHECK(simulator_apps_input_count(3)==edge_presses+1&&simulator_apps_input_count(1)==edge_releases+1);
    test_pointer_swipe(450,420,233);advance(100,false);expect_page("app");
    CHECK(simulator_apps_input_count(3)==edge_presses+1&&simulator_apps_input_count(1)==edge_releases+1);
    test_pointer_down(450,233);advance(500,false);expect_page("app");
    CHECK(simulator_apps_input_count(3)==edge_presses+2); /* Hold reaches Guest before release. */
    test_pointer_up(450,233);advance(100,false);
    CHECK(simulator_apps_input_count(1)==edge_releases+2);
    unsigned moves=simulator_apps_input_count(4);
    test_pointer_swipe(170,270,220);advance(100,false);expect_page("app");
    CHECK(simulator_apps_input_count(4)>moves);
    lv_obj_t *canvas=lv_obj_get_child(lv_screen_active(),0);CHECK(lv_obj_check_type(canvas,&lv_canvas_class));
    lv_draw_buf_t *actual=lv_canvas_get_draw_buf(canvas);CHECK(actual);
    lv_draw_buf_t *expected=lv_draw_buf_create(466,466,LV_COLOR_FORMAT_RGB565,LV_STRIDE_AUTO);CHECK(expected);
    lv_obj_t *reference=lv_canvas_create(NULL);CHECK(reference);lv_canvas_set_draw_buf(reference,expected);
    app_flush_stats_t stats={0};
    lv_display_add_event_cb(lv_display_get_default(),app_flush_area,LV_EVENT_FLUSH_START,&stats);
    for(unsigned i=0;i<frame.pixel_bytes;i+=2){frame.pixels[i]=0xe0;frame.pixels[i+1]=0x07;}
    /* Normal redraw is event driven, before the 50 ms fallback can expire. */
    simulator_apps_frame_set(&frame);test_dispatch_frame_ready();advance(20,false);
    printf("APP bitmap refresh: %u pixels, %u flushes outside bitmap\n",stats.pixels,stats.outside);
    CHECK(stats.pixels==256u*240u&&stats.outside==0);
    ui_app_draw_frame(reference,&frame,466,466);
    CHECK(actual->header.stride==expected->header.stride);
    CHECK(!memcmp(actual->data,expected->data,466u*actual->header.stride));
    test_round_snapshot("build/ui_tests/apps_bitmap_partial.bmp");
    /* A changed control or moved image must fall back to a complete redraw. */
    memcpy(frame.commands[4].text,"DN",3);frame.commands[1].x=106;
    simulator_apps_frame_set(&frame);advance(100,false);
    ui_app_draw_frame(reference,&frame,466,466);
    CHECK(!memcmp(actual->data,expected->data,466u*actual->header.stride));
    /* A new session clears the same live canvas; matching commands from the
     * previous session must not suppress its first complete frame. */
    test_pointer_down(450,233); /* Pending old-session edge gesture. */
    CHECK(svc_apps_launch(&state.apps[0].app.id,&session)==ESP_OK);
    unsigned replacement_presses=simulator_apps_input_count(3);
    test_poll_ui();advance(100,false);expect_page("app");
    CHECK(simulator_apps_input_count(3)==replacement_presses);
    test_pointer_up(340,233);advance(100,false);expect_page("app");
    CHECK(simulator_apps_input_count(3)==replacement_presses);
    CHECK(!memcmp(actual->data,expected->data,466u*actual->header.stride));
    lv_display_remove_event_cb_with_user_data(lv_display_get_default(),app_flush_area,&stats);
    lv_obj_delete(reference);lv_draw_buf_destroy(expected);
    test_pointer_swipe(450,340,233);advance(300,true);expect_page("apps");
    CHECK(svc_apps_launch(&state.apps[0].app.id,&session)==ESP_OK);
    test_poll_ui();advance(350,true);expect_page("app");
    simulator_apps_guest_exit(session);advance(350,true);expect_page("apps");
    for(unsigned own_key=0;own_key<2;own_key++) {
        CHECK(svc_apps_launch(&state.apps[0].app.id,&session)==ESP_OK);
        test_poll_ui();advance(350,true);expect_page("app");
        simulator_apps_take_edge(session);simulator_apps_take_key(own_key!=0);
        ui_input_key(UI_NOTIFY_KEY_LONG);advance(350,true);expect_page("apps");
    }
    simulator_apps_take_key(false);
    simulator_apps_frame_set(NULL);
    puts("PASS bitmap-only damage, overlays, changed controls/image position and session replacement match full redraw");
}
static lv_obj_t *visible_label(lv_obj_t *obj,const char *text)
{
    if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN))return NULL;
    if(lv_obj_check_type(obj,&lv_label_class)&&!strcmp(lv_label_get_text(obj),text))return obj;
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++) {
        lv_obj_t *found=visible_label(lv_obj_get_child(obj,i),text);
        if(found)return found;
    }
    return NULL;
}
#define visible_text(obj,text) (visible_label((obj),(text))!=NULL)
static void open_add_card(void)
{
    for (unsigned i=0; i<=TINYRT_STORE_MAX_APPS && !visible_text(lv_screen_active(),_(LV_I18N_APPS_ADD)); i++)
        test_pointer_swipe(350,130,238);
    CHECK(visible_text(lv_screen_active(),_(LV_I18N_APPS_ADD)));
    test_pointer_tap(233,230);
}
static void test_hall_notice(void)
{
    /* 大厅本身不显示故障提示；运行页显示结构化提示且不泄露私有错误文本。 */
    const char *blocked_page="This version is disabled.\nUpdate or delete the app.";
    test_pointer_tap(233,235);advance(500,true);expect_page("app");
    simulator_apps_quarantine();advance(100,false);
    CHECK(visible_text(lv_screen_active(),blocked_page));
    CHECK(!has_text(lv_screen_active(),"private native error: test sentinel"));
    advance(1800,true);expect_page("apps");
    simulator_apps_notice_set(SVC_APPS_NOTICE_NONE);advance(250,false);
    puts("PASS running-page quarantine notice and private error exclusion");
}
static void test_hall_delete(void)
{
    /* Actual pointer events exercise the production page, including its modal. */
    unsigned requests=simulator_apps_uninstall_count();
    simulator_apps_catalog_set(16);advance(300,false);
    for(unsigned i=0;i<7;i++){test_pointer_swipe(350,130,238);advance(160,false);}
    CHECK(has_text(lv_screen_active(),"Test App 08"));
    /* 长按封面不再删除；底部“删除”按钮打开确认框。 */
    test_pointer_hold(233,230,700);advance(200,false);
    CHECK(!visible_text(lv_screen_active(),"Delete app?"));
    expect_page("apps");
    test_pointer_tap(233,364);advance(200,false);
    CHECK(visible_text(lv_screen_active(),"Delete app?"));
    CHECK(visible_text(lv_screen_active(),"App and saved data will be deleted."));
    test_round_snapshot("build/ui_tests/apps_delete_confirm.bmp");
    const lv_i18n_lang_t languages[]={LV_I18N_LANG_ZH,LV_I18N_LANG_JA,LV_I18N_LANG_KO,LV_I18N_LANG_EN};
    const char *language_names[]={"zh","ja","ko","en"};
    for(unsigned i=0;i<4;i++) {
        lv_i18n_set_lang(languages[i]);lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED,NULL);advance(200,false);
        lv_obj_t *heading=visible_label(lv_screen_active(),_(LV_I18N_APPS_DELETE_CONFIRM));CHECK(heading);
        lv_obj_t *title=visible_label(lv_obj_get_parent(heading),"Test App 08");CHECK(title);
        lv_obj_t *detail=visible_label(lv_obj_get_parent(heading),_(LV_I18N_APPS_DELETE_DATA));CHECK(detail);
        lv_area_t h,t,d;lv_obj_get_coords(heading,&h);lv_obj_get_coords(title,&t);lv_obj_get_coords(detail,&d);
        CHECK(h.y2<t.y1&&t.y2<d.y1&&d.y2<304);
        char screenshot[128];snprintf(screenshot,sizeof(screenshot),"build/ui_tests/apps_delete_%s.bmp",language_names[i]);
        test_round_snapshot(screenshot);
    }
    test_pointer_tap(155,345);advance(200,false);
    CHECK(!visible_text(lv_screen_active(),"Delete app?"));
    CHECK(simulator_apps_uninstall_count()==requests);

    test_pointer_tap(233,364);advance(200,false);
    simulator_apps_version_set(7,2);advance(300,false);
    test_pointer_tap(311,345);advance(200,false);
    CHECK(simulator_apps_uninstall_count()==requests);
    /* 确认时身份已变（版本更新）：不删除，关闭弹窗，需重新选择。 */
    CHECK(!visible_text(lv_screen_active(),"Delete app?"));
    test_pointer_tap(233,364);advance(200,false);
    sim_uninstall_error=ESP_FAIL;
    test_pointer_tap(311,345);advance(200,false);
    CHECK(simulator_apps_uninstall_count()==requests);
    CHECK(visible_text(lv_screen_active(),"Could not delete · Try again"));
    sim_uninstall_error=ESP_OK;
    test_pointer_tap(311,345);advance(200,false);
    CHECK(simulator_apps_uninstall_count()==requests+1);
    CHECK(visible_text(lv_screen_active(),"Deleting..."));
    test_round_snapshot("build/ui_tests/apps_delete_pending.bmp");
    svc_apps_uninstall_status_t pending;CHECK(svc_apps_uninstall_status_get(&pending)==ESP_OK&&pending.pending);
    test_pointer_tap(311,345);test_pointer_tap(155,345);test_pointer_swipe(350,130,238);test_pointer_tap(233,230);
    advance(300,false);expect_page("apps");
    CHECK(simulator_apps_uninstall_count()==requests+1);
    simulator_apps_uninstall_status_set((svc_apps_uninstall_status_t){.request_id=pending.request_id+1,.pending=false,.result=TINYRT_OK});
    advance(300,false);CHECK(visible_text(lv_screen_active(),"Deleting..."));
    simulator_apps_uninstall_status_set(pending);
    simulator_apps_uninstall_complete(TINYRT_IO_ERROR);advance(300,false);
    CHECK(visible_text(lv_screen_active(),"Could not delete · Try again"));
    test_round_snapshot("build/ui_tests/apps_delete_failed.bmp");
    test_pointer_tap(311,345);advance(200,false);
    CHECK(simulator_apps_uninstall_count()==requests+2);
    simulator_apps_uninstall_complete(TINYRT_OK);advance(300,false);
    CHECK(!visible_text(lv_screen_active(),"Delete app?"));
    CHECK(has_text(lv_screen_active(),"Test App 09"));

    for(unsigned i=0;i<7;i++){test_pointer_swipe(350,130,238);advance(160,false);}
    CHECK(has_text(lv_screen_active(),"Test App 16"));
    test_pointer_tap(233,364);advance(200,false);test_pointer_tap(311,345);advance(200,false);
    simulator_apps_uninstall_complete(TINYRT_OK);advance(300,false);
    CHECK(has_text(lv_screen_active(),"Add an app"));
    simulator_apps_catalog_set(1);advance(300,false);
    test_pointer_swipe(130,350,238);advance(300,false);CHECK(has_text(lv_screen_active(),"Flappy Bird"));
    test_pointer_tap(233,364);advance(200,false);test_pointer_tap(311,345);advance(200,false);
    simulator_apps_uninstall_complete(TINYRT_OK);advance(300,false);
    CHECK(visible_text(lv_screen_active(),"Add an app")&&!visible_text(lv_screen_active(),"Delete"));
    requests=simulator_apps_uninstall_count();
    test_pointer_tap(233,364);advance(200,false);CHECK(simulator_apps_uninstall_count()==requests);

    /* An accepted worker request outlives the page; stale completion cannot touch it. */
    simulator_apps_catalog_set(2);advance(300,false);
    if(visible_text(lv_screen_active(),"Add an app")) {test_pointer_swipe(130,350,238);advance(300,false);}
    test_pointer_tap(233,364);advance(200,false);test_pointer_tap(311,345);advance(200,false);
    CHECK(test_goto_without_animation("home")==ESP_OK);advance(300,false);
    simulator_apps_uninstall_complete(TINYRT_OK);advance(300,false);expect_page("home");
    simulator_apps_catalog_set(2);
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300,false);
    /* 页面重建后不残留确认框；焦点停在离开前选中的应用。 */
    CHECK(!visible_text(lv_screen_active(),"Delete app?"));
    CHECK(visible_text(lv_screen_active(),"Flappy Bird")||visible_text(lv_screen_active(),"Test App 02"));
    puts("PASS delete confirmation/cancel, stale identity, queue/worker failure retry, pending token, middle/last/only removal and retired page");
}
unsigned simulator_scratch_active(void);
void simulator_management_watch(lv_obj_t *,esp_err_t);
unsigned simulator_management_children(void);
unsigned simulator_management_opens(void);
unsigned simulator_management_closes(void);
bool simulator_management_owned(void);
void test_apps_hall(void)
{
    lv_i18n_set_lang(LV_I18N_LANG_EN);
    CHECK(!strcmp(_(LV_I18N_MENU_GAMES),"App Hall"));
    lv_lib_pm_init();
    CHECK(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_pairing)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_charge)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_apps_list)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_apps)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_app_install)==ESP_OK);
    CHECK(simulator_apps_snapshot_live()==0);
    lv_obj_t *scratch=lv_obj_create(NULL);
    /* A rebuilt canvas receives a complete scene with only bottom-row damage. */
    lv_obj_t *canvas=lv_canvas_create(scratch);
    lv_draw_buf_t *pixels=lv_draw_buf_create(4,4,LV_COLOR_FORMAT_RGB565,LV_STRIDE_AUTO);
    CHECK(pixels!=NULL);lv_canvas_set_draw_buf(canvas,pixels);
    tinyrt_frame_t *raster=calloc(1,sizeof(*raster));CHECK(raster!=NULL);
    const uint8_t clear_red[8]={TINYRT_GFX_CLEAR,0,8,0,0,0xf8,0,0};
    memcpy(raster->gfx_records,clear_red,8);raster->gfx_bytes=8;raster->gfx_scale=1;
    raster->damage_count=1;raster->damage[0]=(tinyrt_gfx_damage_t){0,3,4,1};
    CHECK(ui_app_draw_native_frame(canvas,raster,4,4,true,NULL));
    for(unsigned y=0;y<4;y++)for(unsigned x=0;x<4;x++)
        CHECK(((uint16_t *)lv_draw_buf_goto_xy(pixels,0,y))[x]==0xf800);
    raster->gfx_records[4]=0xe0;raster->gfx_records[5]=7;
    raster->damage[0]=(tinyrt_gfx_damage_t){1,3,2,1};
    CHECK(ui_app_draw_native_frame(canvas,raster,4,4,false,NULL));
    for(unsigned y=0;y<4;y++)for(unsigned x=0;x<4;x++)
        CHECK(((uint16_t *)lv_draw_buf_goto_xy(pixels,0,y))[x]==
              ((y==3 && x>=1 && x<=2)?0x07e0:0xf800));
    CHECK(simulator_scratch_active()==0);
    raster->gfx_records[0]=255;
    CHECK(!ui_app_draw_native_frame(canvas,raster,4,4,false,NULL));
    CHECK(simulator_scratch_active()==0);
    free(raster);lv_obj_delete(canvas);lv_draw_buf_destroy(pixels);

    for(unsigned nth=1;nth<=2;nth++) {
        simulator_apps_snapshot_fail(nth);
        CHECK(ui_menu_games_view.build(scratch)==ESP_ERR_NO_MEM);
        CHECK(simulator_apps_snapshot_live()==0);
        ui_menu_games_view.destroy();CHECK(simulator_apps_snapshot_live()==0);
    }
    simulator_apps_snapshot_fail(0);
    for(unsigned attempt=0;attempt<2;attempt++) {
        unsigned opens=simulator_management_opens(),closes=simulator_management_closes();
        simulator_management_watch(scratch,attempt?ESP_ERR_NO_MEM:ESP_OK);
        CHECK(ui_menu_games_view.build(scratch)==ESP_OK);
        CHECK(simulator_management_opens()==opens+1 && simulator_management_children()==0);
        CHECK(simulator_management_owned()==(attempt==0));
        ui_menu_games_view.destroy();
        CHECK(simulator_management_closes()==closes+1);
        CHECK(!simulator_management_owned() && simulator_apps_snapshot_live()==0);
        lv_obj_clean(scratch);
    }
    simulator_management_watch(NULL,ESP_OK);
    lv_obj_delete(scratch);
    for(unsigned i=0;i<12;i++) {
        CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300,false);
        CHECK(simulator_apps_snapshot_live()==2);
        CHECK(test_goto_without_animation("home")==ESP_OK);advance(300,false);
        CHECK(simulator_apps_snapshot_live()==0);
    }
    puts("PASS hall snapshot allocation failures and 12 entry/exit lifetimes");
    simulator_apps_catalog_set(2);
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300,false);
    test_hall_notice();
    simulator_apps_catalog_set(0);
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(350,false);
    CHECK(has_text(lv_screen_active(),"Add an app"));
    CHECK(!has_text(lv_screen_active(),"0 / 16"));
    test_round_snapshot("build/ui_tests/apps_empty.bmp");
    test_pointer_tap(233,230);advance(500,false);expect_page("app_install");
    svc_apps_receive_status_t rx;CHECK(svc_apps_receive_status_get(&rx)==ESP_OK && rx.listening);
    CHECK(has_text(lv_screen_active(),_(LV_I18N_WAIT_APPS)));
    test_round_snapshot("build/ui_tests/apps_waiting.bmp");
    advance(200,false);test_round_snapshot("build/ui_tests/apps_waiting_phase2.bmp");
    test_dispatch_charger(true,true);advance(16000,true);expect_page("app_install");
    ui_input_key(UI_NOTIFY_KEY_DOUBLE);advance(300,true);expect_page("app_install");
    simulator_apps_close_error(ESP_FAIL);ui_input_key(UI_NOTIFY_KEY_SHORT);advance(500,true);
    expect_page("app_install");CHECK(ui_page_apps_busy());
    CHECK(has_text(lv_screen_active(),_(LV_I18N_APPS_CLOSE_FAILED)));
    simulator_apps_close_error(ESP_OK);test_pointer_tap(155,374);advance(500,false);expect_page("apps");
    CHECK(!ui_page_apps_busy());
    test_dispatch_charger(false,false);
    /* 停在“添加”卡时目录新增应用（无焦点）仍停在添加卡；有焦点时选中该应用。 */
    simulator_apps_catalog_set(2);advance(300,false);
    CHECK(visible_text(lv_screen_active(),"Add an app"));
    ui_menu_apps_focus("demo.sky-hop");
    simulator_apps_catalog_set(16);advance(300,false);
    CHECK(visible_text(lv_screen_active(),"Flappy Bird"));
    for(unsigned i=1;i<16;i++) {
        test_pointer_swipe(350,130,238);advance(300,false);
        CHECK(!has_text(lv_screen_active(),"Add an app") || i==15);
    }
    CHECK(has_text(lv_screen_active(),"Test App 16"));
    test_round_snapshot("build/ui_tests/apps_sixteen.bmp");
    test_pointer_swipe(350,130,238);advance(300,false);
    CHECK(has_text(lv_screen_active(),"Add an app"));
    test_round_snapshot("build/ui_tests/apps_add_card.bmp");
    lv_i18n_set_lang(LV_I18N_LANG_ZH);lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED,NULL);advance(300,false);
    test_round_snapshot("build/ui_tests/apps_add_card_zh.bmp");
    lv_i18n_set_lang(LV_I18N_LANG_EN);lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED,NULL);advance(300,false);
    /* 列表不循环：添加卡右侧无邻居，第一张左侧无邻居。 */
    test_pointer_swipe(350,130,238);advance(300,false);
    CHECK(visible_text(lv_screen_active(),"Add an app"));
    for(unsigned i=0;i<16;i++){test_pointer_swipe(130,350,238);advance(300,false);}
    CHECK(visible_text(lv_screen_active(),"Flappy Bird"));
    test_pointer_swipe(130,350,238);advance(300,false);CHECK(visible_text(lv_screen_active(),"Flappy Bird"));
    test_hall_delete();
    simulator_apps_catalog_set(2);advance(300,false);
    test_pointer_swipe(130,350,238);advance(300,false);CHECK(visible_text(lv_screen_active(),"Flappy Bird"));
    test_round_snapshot("build/ui_tests/apps_hall.bmp");
    lv_i18n_set_lang(LV_I18N_LANG_ZH);lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED,NULL);advance(200,false);
    CHECK(!visible_text(lv_screen_active(),"应用大厅"));test_round_snapshot("build/ui_tests/apps_hall_zh.bmp");
    lv_i18n_set_lang(LV_I18N_LANG_EN);lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED,NULL);advance(200,false);
    const char *long_titles[] = {
        "Flappy Bird Game With A Very Long Application Title",
        "蓝牙传输应用安装和管理设置"
    };
    for (unsigned i=0; i<2; i++) {
        lv_i18n_set_lang(i?LV_I18N_LANG_ZH:LV_I18N_LANG_EN);
        simulator_apps_title_set(0,long_titles[i]);advance(300,false);
        lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED,NULL);
        lv_obj_t *title=visible_label(lv_screen_active(),long_titles[i]);CHECK(title);
        CHECK(lv_label_get_long_mode(title)==LV_LABEL_LONG_MODE_DOTS);
        CHECK(lv_obj_get_width(title)==280);
        advance(2400,false);
        test_round_snapshot(i?"build/ui_tests/apps_long_title_zh.bmp":"build/ui_tests/apps_long_title_en.bmp");
    }
    simulator_apps_title_set(0,"Flappy Bird");lv_i18n_set_lang(LV_I18N_LANG_EN);
    lv_lib_pm_notify(UI_NOTIFY_LANG_CHANGED,NULL);advance(300,false);
    unsigned launches=simulator_apps_launch_count();
    test_pointer_swipe(285,160,235);advance(300,false);
    CHECK(has_text(lv_screen_active(),"Test App 02") && simulator_apps_launch_count()==launches);
    test_pointer_swipe(160,285,235);advance(300,false);
    CHECK(has_text(lv_screen_active(),"Flappy Bird") && simulator_apps_launch_count()==launches);
    test_pointer_tap(233,235);advance(900,true);expect_page("app");
    test_pointer_swipe(450,340,233);advance(500,true);expect_page("apps");
    open_add_card();advance(500,false);expect_page("app_install");
    memset(&rx,0,sizeof(rx));rx.listening=true;rx.state=SVC_APPS_RECEIVE_WAITING;
    svc_apps_connection_t connection={.bonded=true,.connected=true,.authenticated=true};
    simulator_apps_receive_set(rx,connection);advance(200,false);
    /* 已配对时等待页不提供配对入口；解除配对只在设置里。 */
    CHECK(!visible_text(lv_screen_active(),_(LV_I18N_PAIR_TITLE)));
    connection=(svc_apps_connection_t){0};
    simulator_apps_receive_set(rx,connection);advance(200,false);
    CHECK(visible_text(lv_screen_active(),_(LV_I18N_PAIR_TITLE)));
    unsigned repairs=sim_repair_calls;
    test_pointer_tap(311,374);advance(500,false);expect_page("pairing");
    CHECK(sim_repair_calls==repairs);
    connection=(svc_apps_connection_t){.bonded=true};
    simulator_apps_receive_set(rx,connection);advance(300,false);
    CHECK(visible_text(lv_screen_active(),_(LV_I18N_PAIR_FORGET)));
    test_pointer_tap(311,374);advance(200,false);
    CHECK(has_text(lv_screen_active(),_(LV_I18N_PAIR_FORGET_CONFIRM)));
    test_round_snapshot("build/ui_tests/settings_pair_forget.bmp");
    test_pointer_tap(155,345);advance(200,false);CHECK(sim_repair_calls==repairs);
    test_pointer_tap(311,374);advance(200,false);
    test_pointer_tap(311,345);advance(200,false);CHECK(sim_repair_calls==repairs+1);
    svc_apps_connection_t after;svc_apps_connection_get(&after);
    CHECK(!after.bonded && !after.pairing_open);
    advance(300,false);
    CHECK(visible_text(lv_screen_active(),_(LV_I18N_PAIR_UNBOUND)) && visible_text(lv_screen_active(),_(LV_I18N_PAIR_BEGIN)));
    CHECK(test_goto_without_animation("app_install")==ESP_OK);advance(300,false);
    connection=(svc_apps_connection_t){.passkey_visible=true,.passkey=123456};
    simulator_apps_receive_set(rx,connection);advance(200,false);
    CHECK(has_text(lv_screen_active(),"123456"));
    lv_obj_t *code=visible_label(lv_screen_active(),"123456");
    lv_obj_t *scope=lv_obj_get_child(lv_screen_active(),0);
    lv_area_t code_area,title_area,hint_area;
    lv_obj_get_coords(code,&code_area);
    lv_obj_get_coords(visible_label(lv_screen_active(),_(LV_I18N_APPS_PAIR_CODE)),&title_area);
    lv_obj_get_coords(visible_label(lv_screen_active(),_(LV_I18N_APPS_CODE_HINT)),&hint_area);
    CHECK(title_area.y2<code_area.y1&&code_area.y2<hint_area.y1);
    CHECK(!strcmp(lv_label_get_text(scope),UI_ICON_SEARCH));
    CHECK(lv_obj_get_style_transform_rotation(scope,0)==0);
    test_round_snapshot("build/ui_tests/apps_pairing.bmp");
    rx.state=SVC_APPS_RECEIVE_DATA;rx.total=100;rx.received=44;
    connection=(svc_apps_connection_t){.connected=true,.authenticated=true};
    simulator_apps_receive_set(rx,connection);advance(200,false);
    CHECK(visible_text(lv_screen_active(),_(LV_I18N_APPS_KEEP_OPEN)));
    CHECK(has_text(lv_screen_active(),"44%"));test_round_snapshot("build/ui_tests/apps_receiving.bmp");
    advance(200,false);test_round_snapshot("build/ui_tests/apps_receiving_phase2.bmp");
    rx.state=SVC_APPS_RECEIVE_VERIFYING;rx.received=100;
    simulator_apps_receive_set(rx,connection);advance(200,false);
    CHECK(has_text(lv_screen_active(),"Checking package") && !has_text(lv_screen_active(),"App installed"));
    rx.state=SVC_APPS_RECEIVE_FAILED;rx.error=TINYRT_NO_SPACE;
    simulator_apps_receive_set(rx,connection);advance(200,false);
    CHECK(has_text(lv_screen_active(),"App storage is full"));CHECK(!has_text(lv_screen_active(),"100%"));test_round_snapshot("build/ui_tests/apps_failed.bmp");
    /* A retry on the same receive screen replaces failure with its new transfer. */
    rx.state=SVC_APPS_RECEIVE_SUCCESS;rx.error=TINYRT_OK;
    memcpy(rx.app.app_id,"demo.sky-hop",sizeof("demo.sky-hop"));rx.app.version=3;
    simulator_apps_catalog_set(1);simulator_apps_receive_set(rx,connection);advance(3000,false);
    expect_page("app_install");CHECK(has_text(lv_screen_active(),"App installed"));
    CHECK(visible_text(lv_screen_active(),_(LV_I18N_APPS_RETURN_HINT)));
    test_round_snapshot("build/ui_tests/apps_success.bmp");
    /* Long pairing/transfer is activity: automatic return must not immediately
     * fall through the global USB idle-charge policy. */
    test_dispatch_charger(true,true);advance(16000,true);expect_page("app_install");
    connection.connected=false;simulator_apps_receive_set(rx,connection);advance(6000,true);
    expect_page("app_install"); /* FINISH without QUERY must leave recovery possible. */
    rx.queried=true;simulator_apps_receive_set(rx,connection);advance(700,true);
    expect_page("apps");CHECK(has_text(lv_screen_active(),"Flappy Bird"));
    test_dispatch_charger(false,false);
    CHECK(svc_apps_receive_status_get(&rx)==ESP_OK && !rx.listening);
    open_add_card();advance(400,false);
    rx=(svc_apps_receive_status_t){.listening=true,.transport=SVC_TRANSFER_USB,
        .state=SVC_APPS_RECEIVE_SUCCESS,.received=100,.total=100,.queried=true};
    simulator_apps_receive_set(rx,(svc_apps_connection_t){.connected=true});advance(46000,false);
    expect_page("app_install");
    rx.acknowledged=true;simulator_apps_receive_set(rx,(svc_apps_connection_t){.connected=true});advance(300,false);
    expect_page("apps");
    CHECK(svc_apps_receive_status_get(&rx)==ESP_OK && !rx.listening);
    open_add_card();advance(400,false);
    /* USB staging erase can exceed 45 seconds before the first DATA block. */
    rx.state=SVC_APPS_RECEIVE_DATA;rx.received=0;rx.total=4000000;rx.acknowledged=false;
    simulator_apps_receive_set(rx,(svc_apps_connection_t){.connected=true});advance(200,false);
    advance(60000,false);expect_page("app_install");
    CHECK(!has_text(lv_screen_active(),_(LV_I18N_APPS_TIMEOUT)));
    /* Once DATA advances, retain the original 45-second stall deadline. */
    rx.received=20;simulator_apps_receive_set(rx,(svc_apps_connection_t){.connected=true});advance(200,false);
    advance(45100,false);CHECK(has_text(lv_screen_active(),_(LV_I18N_APPS_TIMEOUT)));
    test_pointer_tap(233,374);advance(500,false);expect_page("apps");
    open_add_card();advance(400,false);CHECK(svc_apps_receive_status_get(&rx)==ESP_OK);
    rx.transport=SVC_TRANSFER_USB;rx.state=SVC_APPS_RECEIVE_DATA;rx.received=0;rx.total=4000000;
    simulator_apps_receive_set(rx,(svc_apps_connection_t){.connected=true});advance(200,false);
    advance(120100,false);CHECK(has_text(lv_screen_active(),_(LV_I18N_APPS_TIMEOUT)));
    test_pointer_tap(233,374);advance(500,false);expect_page("apps");
    sim_apps_open_error=ESP_ERR_INVALID_STATE;
    open_add_card();advance(3500,false);expect_page("app_install");
    CHECK(has_text(lv_screen_active(),_(LV_I18N_APPS_UNAVAILABLE)));
    CHECK(!has_text(lv_screen_active(),_(LV_I18N_APPS_INSTALLED)));
    test_pointer_tap(233,374);advance(500,false);expect_page("apps");
    sim_apps_open_error=ESP_OK;
    open_add_card();advance(500,false);advance(120100,false);
    expect_page("app_install");CHECK(has_text(lv_screen_active(),_(LV_I18N_WAIT_APPS)));
    CHECK(svc_apps_receive_status_get(&rx)==ESP_OK && rx.listening);
    test_pointer_tap(155,374);advance(500,false);expect_page("apps");
    for(unsigned i=0;i<8;i++) {
        open_add_card();advance(400,false);expect_page("app_install");
        ui_input_key(UI_NOTIFY_KEY_SHORT);advance(400,false);expect_page("apps");
        CHECK(!ui_page_apps_busy());
    }
    simulator_apps_catalog_set(2);
    CHECK(test_goto_without_animation("home")==ESP_OK);advance(300,false);
    ui_page_home.destroy();lv_obj_clean(lv_screen_active());
    puts("PASS hall swipe/tap, add, pairing/progress/failure/success, ACK grace, timeout, cancel retry, charge isolation and reentry");
}
void test_apps_idle_charge(void)
{
    lv_lib_pm_init();
    CHECK(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_pairing)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_charge)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_apps_list)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_apps)==ESP_OK);
    CHECK(test_goto_without_animation("home")==ESP_OK);
    advance(300,false);
    test_dispatch_charger(false,false);
    CHECK(svc_settings_charge_screen_set(false)==ESP_OK);
    test_dispatch_charger(true,true);
    advance(300,false); expect_page("home");
    advance(16000,false); test_poll_ui(); expect_page("home");
    test_dispatch_charger(false,false);
    CHECK(svc_settings_charge_screen_set(true)==ESP_OK);
    lv_display_trigger_activity(NULL);
    for(unsigned origin=0;origin<2;origin++) {
        /* USB has already been present and LVGL has been idle before BLE launch. */
        test_dispatch_charger(true,true);
        advance(17000,true);advance(300,false);
        expect_page("charge");
        if (origin) CHECK(test_goto_without_animation("home")==ESP_OK);
        advance(16000,false);
        CHECK(lv_display_get_inactive_time(NULL)>=15000);
        svc_apps_snapshot_t snapshot;
        CHECK(svc_apps_snapshot_get(&snapshot)==ESP_OK);
        unsigned stops=simulator_apps_stop_count();
        uint32_t session;
        CHECK(svc_apps_launch(&snapshot.apps[0].app.id,&session)==ESP_OK);
        unsigned launches=simulator_apps_launch_count();
        test_poll_ui();
        expect_page("app"); /* No intermediate hall or fallback cover. */
        advance(300,false);
        test_poll_ui();
        expect_page("app");
        advance(300,false);
        test_poll_ui(); /* Before the fix this enters charge and stops the session. */
        expect_page("app");
        expect_running(session,stops);
        advance(30000,true);
        expect_page("app");
        expect_running(session,stops);
        CHECK(lv_display_get_inactive_time(NULL)>=45000);

        /* Both real charging edges preserve the live guest and its input/frame path. */
        test_dispatch_charger(false,false);
        expect_page("app");
        expect_running(session,stops);
        uint32_t before_charge=app_canvas_crc();
        test_dispatch_charger(true,true);
        expect_page("app");expect_running(session,stops);
        CHECK(app_canvas_crc()==before_charge);
        expect_app_input_frame(session,stops);
        test_dispatch_charger(false,false);
        expect_app_input_frame(session,stops);
        test_pointer_swipe(450,340,233);advance(500,true);
        expect_page("apps");
        CHECK(svc_apps_snapshot_get(&snapshot)==ESP_OK && snapshot.state==SVC_APPS_READY && !snapshot.session);
        CHECK(simulator_apps_launch_count()==launches);
        CHECK(simulator_apps_stop_count()==stops+1);
    }
    /* svc_apps_launch publishes a new session before its worker changes READY
     * to STARTING. Direct launch from home must also survive a charging event
     * queued during the single app transition. */
    for(unsigned stage=0;stage<3;stage++) {
        test_dispatch_charger(false,false);advance(300,false);
        CHECK(test_goto_without_animation(stage==2?"home":"apps")==ESP_OK);
        advance(300,false);
        svc_apps_snapshot_t snapshot;CHECK(svc_apps_snapshot_get(&snapshot)==ESP_OK);
        uint32_t session;unsigned stops=simulator_apps_stop_count();
        CHECK(svc_apps_launch(&snapshot.apps[0].app.id,&session)==ESP_OK);
        if(stage<2)simulator_apps_state_set(stage?SVC_APPS_STARTING:SVC_APPS_READY);
        else {test_poll_ui();expect_page("app");CHECK(lv_display_get_screen_loading(NULL));}
        test_dispatch_charger_pending(true,true);test_poll_ui();
        if(stage==0) {
            expect_page("apps");
            CHECK(svc_apps_snapshot_get(&snapshot)==ESP_OK && snapshot.session==session && snapshot.state==SVC_APPS_READY);
            CHECK(simulator_apps_stop_count()==stops);
            advance(16000,true);expect_page("apps");
            CHECK(simulator_apps_stop_count()==stops);
        }
        if(stage==2){advance(300,false);test_poll_ui();}
        simulator_apps_state_set(SVC_APPS_RUNNING);test_poll_ui();advance(500,true);
        expect_app_input_frame(session,stops);
        test_dispatch_charger(false,false);expect_running(session,stops);
        test_pointer_swipe(450,340,233);advance(500,true);expect_page("apps");
        CHECK(simulator_apps_stop_count()==stops+1);
    }
    puts("PASS charge edges preserve session/canvas CRC, input changes frames; READY/STARTING/animated pending launches survive");
    /* A failed queued launch can retain its session token in the service.
     * It must not suppress an otherwise idle hall's next charging edge. */
    test_dispatch_charger(false,false);advance(300,false);
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300,false);
    svc_apps_snapshot_t pending;CHECK(svc_apps_snapshot_get(&pending)==ESP_OK);
    uint32_t failed_session;unsigned failed_stops=simulator_apps_stop_count();
    CHECK(svc_apps_launch(&pending.apps[0].app.id,&failed_session)==ESP_OK);
    simulator_apps_state_set(SVC_APPS_READY);
    test_dispatch_charger(true,true);expect_page("apps");
    simulator_apps_state_set(SVC_APPS_FAILED);
    advance(16000,true);expect_page("charge");
    CHECK(simulator_apps_stop_count()==failed_stops);
    test_dispatch_charger(false,false);advance(300,false);expect_page("home");
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300,false);
    test_dispatch_charger(true,true);expect_page("apps");advance(17000,true);expect_page("charge");
    svc_apps_stop(failed_session);advance(300,false);
    test_dispatch_charger(false,false);advance(300,false);expect_page("home");
    CHECK(test_goto_without_animation("apps")==ESP_OK);advance(300,false);
    /* Stop during READY also clears the reservation before worker execution. */
    CHECK(svc_apps_launch(&pending.apps[0].app.id,&failed_session)==ESP_OK);
    simulator_apps_state_set(SVC_APPS_READY);
    test_dispatch_charger(true,true);expect_page("apps");
    svc_apps_stop(failed_session);
    test_dispatch_charger(false,false);test_dispatch_charger(true,true);expect_page("apps");advance(17000,true);expect_page("charge");
    advance(300,false);test_dispatch_charger(false,false);advance(300,false);expect_page("home");
    puts("PASS failed/stopped pending launch releases charging protection; idle hall still enters charge");
    /* The persistent on-screen return must work independently of guest input.
     * Repeated entry/exit also exposes callbacks retaining retired canvases. */
    test_dispatch_charger(false,false);
    advance(300,false);
    CHECK(test_goto_without_animation("apps")==ESP_OK);
    advance(300,false);
    for (unsigned i=0;i<12;i++) {
        svc_apps_snapshot_t snapshot;
        CHECK(svc_apps_snapshot_get(&snapshot)==ESP_OK);
        uint32_t session;
        CHECK(svc_apps_launch(&snapshot.apps[0].app.id,&session)==ESP_OK);
        test_poll_ui(); advance(300,true);
        expect_page("app");
        unsigned stops=simulator_apps_stop_count(), touches=simulator_apps_counter();
        if (i%2==0) test_pointer_swipe(i%4==0?450:16,i%4==0?340:126,233);
        else {
            test_dispatch_button(0);
            /* The event-loop task has a small stack: it must only enqueue.
             * Real page teardown/rebuild must wait for the LVGL owner. */
            expect_page("app");
            CHECK(simulator_apps_stop_count()==stops);
            test_dispatch_button(0);
            expect_page("app");
        }
        advance(1000,true);
        expect_page("apps");
        CHECK(simulator_apps_stop_count()==stops+1);
        CHECK(simulator_apps_counter()==touches);
        CHECK(svc_apps_snapshot_get(&snapshot)==ESP_OK && snapshot.state==SVC_APPS_READY);
    }
    puts("PASS host return and deferred physical key stop once, no stale return/touch/restart, 12 reentries");
    test_app_bitmap_damage();
    const char *frames=getenv("TINYRT_PREVIEW_FRAMES");
    if(frames && *frames) {
        const char *names[]={"ready","running","break","restored"};
        for(unsigned i=0;i<4;i++) {
            char path[1024];
            snprintf(path,sizeof(path),"%s/%s.bin",frames,names[i]);
            FILE *f=fopen(path,"rb");CHECK(f!=NULL);
            tinyrt_frame_t frame;
            CHECK(fread(&frame,1,sizeof(frame),f)==sizeof(frame));CHECK(fgetc(f)==EOF);fclose(f);
            CHECK(frame.count>0 && frame.count<=TINYRT_FRAME_MAX_COMMANDS);
            simulator_apps_frame_set(&frame);
            svc_apps_snapshot_t state;CHECK(svc_apps_snapshot_get(&state)==ESP_OK);
            uint32_t session;CHECK(svc_apps_launch(&state.apps[0].app.id,&session)==ESP_OK);
            test_poll_ui();advance(350,true);expect_page("app");
            snprintf(path,sizeof(path),"%s/%s.bmp",frames,names[i]);
            test_round_snapshot(path);
            test_pointer_swipe(450,340,233);advance(300,true);expect_page("apps");
        }
        simulator_apps_frame_set(NULL);
        puts("PASS actual guest frames captured with production renderer and host return on round 466 aperture");
    }
    /* With no pending/live session, ordinary apps-list idle still charges. */
    test_dispatch_charger(true,true);
    advance(300,false);
    CHECK(test_goto_without_animation("apps")==ESP_OK);
    /* The return/key scenarios above are real activity; establish idle anew. */
    advance(16000,false);
    CHECK(lv_display_get_inactive_time(NULL)>=15000);
    test_poll_ui();
    expect_page("charge");
    advance(300,false);
    test_dispatch_charger(false,false);
    advance(300,false);
    expect_page("home");
    ui_page_home.destroy();
    lv_obj_clean(lv_screen_active());
    puts("PASS app launch from charge/home survives existing and 30s idle; charging preserves guest; apps-list idle preserved");
}

/* Focused production-layout evidence, independent of hall navigation. */
void test_apps_transfer_visuals(void)
{
    lv_lib_pm_init();
    CHECK(lv_lib_pm_register(&ui_page_home)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_pairing)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_apps_list)==ESP_OK);
    CHECK(lv_lib_pm_register(&ui_page_app_install)==ESP_OK);
    const lv_i18n_lang_t langs[]={LV_I18N_LANG_ZH,LV_I18N_LANG_EN};
    const char *names[]={"zh","en"};
    for(unsigned language=0;language<2;language++) {
        lv_i18n_set_lang(langs[language]);
        CHECK(test_goto_without_animation("app_install")==ESP_OK);
        advance(350,false);
        svc_apps_receive_status_t rx={.listening=true,.state=SVC_APPS_RECEIVE_WAITING};
        svc_apps_connection_t connection={0};
        simulator_apps_receive_set(rx,connection);advance(200,false);
        lv_obj_t *screen=lv_screen_active(), *icon=lv_obj_get_child(screen,0);
        CHECK(lv_color_to_u32(lv_obj_get_style_bg_color(screen,0))==lv_color_to_u32(lv_color_hex(0x101418)));
        lv_point_t before={lv_obj_get_x(icon),lv_obj_get_y(icon)};
        char path[128];
#define CAPTURE(state) do { snprintf(path,sizeof(path),"build/ui_tests/%s_%s.bmp",state,names[language]);test_round_snapshot(path); } while(0)
        CAPTURE("apps_waiting");advance(200,false);CAPTURE("apps_waiting_phase2");
        CHECK(before.x!=lv_obj_get_x(icon)||before.y!=lv_obj_get_y(icon));
        CHECK(!strcmp(lv_label_get_text(icon),UI_ICON_SEARCH));
        connection=(svc_apps_connection_t){.passkey_visible=true,.passkey=123456};
        simulator_apps_receive_set(rx,connection);advance(200,false);
        lv_obj_t *code=visible_label(screen,"123456");CHECK(code);
        CHECK(ui_transfer_private_visible(screen));
        CHECK(lv_obj_get_style_text_font(code,0)==&ui_font_pairing64);
        lv_area_t title_area,code_area,hint_area;
        lv_obj_get_coords(visible_label(screen,_(LV_I18N_APPS_PAIR_CODE)),&title_area);
        lv_obj_get_coords(code,&code_area);
        lv_obj_get_coords(visible_label(screen,_(LV_I18N_APPS_CODE_HINT)),&hint_area);
        CHECK(title_area.y2<code_area.y1&&code_area.y2<hint_area.y1);
        before=(lv_point_t){lv_obj_get_x(icon),lv_obj_get_y(icon)};
        advance(200,false);CHECK(before.x==lv_obj_get_x(icon)&&before.y==lv_obj_get_y(icon));
        CHECK(lv_obj_get_style_transform_rotation(icon,0)==0);
        CAPTURE("apps_pairing");
        connection=(svc_apps_connection_t){.bonded=true,.connected=true,.authenticated=true};
        simulator_apps_receive_set(rx,connection);
        /* BLE 已完成而配对码仍在当前帧时，调试桥仍需拒绝取图。 */
        CHECK(ui_transfer_private_visible(screen));
        advance(200,false);
        CHECK(!ui_transfer_private_visible(screen));
        lv_obj_t *cancel=lv_obj_get_child(screen,5);
        CHECK(!visible_text(screen,_(LV_I18N_PAIR_TITLE)));
        lv_area_t a;lv_obj_get_coords(cancel,&a);
        CHECK(lv_obj_get_width(cancel)==140&&lv_obj_get_height(cancel)==56);
        CHECK(a.x1==(466-140)/2);
        CAPTURE("apps_bound_waiting");
        rx.state=SVC_APPS_RECEIVE_DATA;rx.total=100;rx.received=44;
        simulator_apps_receive_set(rx,connection);advance(200,false);
        CHECK(!strcmp(lv_label_get_text(icon),UI_ICON_APP_INSTALL));
        CHECK(lv_color_to_u32(lv_obj_get_style_text_color(icon,0))==lv_color_to_u32(lv_color_hex(0x389bff)));
        int rotation=lv_obj_get_style_transform_rotation(icon,0);
        CAPTURE("apps_receiving");advance(200,false);CAPTURE("apps_receiving_phase2");
        CHECK(rotation!=lv_obj_get_style_transform_rotation(icon,0));
        rx.state=SVC_APPS_RECEIVE_FAILED;rx.received=100;rx.error=TINYRT_NO_SPACE;
        simulator_apps_receive_set(rx,connection);advance(200,false);
        CHECK(!visible_text(screen,"100%"));
        CHECK(lv_obj_has_flag(lv_obj_get_child(screen,2),LV_OBJ_FLAG_HIDDEN));
        CAPTURE("apps_failed");
        rx.state=SVC_APPS_RECEIVE_SUCCESS;rx.error=TINYRT_OK;
        simulator_apps_receive_set(rx,connection);advance(200,false);CAPTURE("apps_success");
        CHECK(test_goto_without_animation("home")==ESP_OK);advance(300,false);
#undef CAPTURE
    }
    ui_page_home.destroy();lv_obj_clean(lv_screen_active());
    puts("PASS transfer shared color/cancel geometry, 64px pairing spacing/static scope, orbit/spin, equal repair gap and failed progress zh/en");
}
