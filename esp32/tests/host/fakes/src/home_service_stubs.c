/* Home/Panel 保持生产代码，仅替代桌面不存在的素材分区、PMIC、亮度/音量硬件。 */
#include "ui_wallpaper.h"
#include "svc_assets.h"
#include "svc_settings.h"
#include "svc_device_info.h"
#include "svc_power.h"
#include "svc_hwtest.h"
#include "ui_asset_picker.h"

/* Picker 自己的真实 LVGL/素材测试在 asset_picker_tests；本测试专测 Home 路由。 */
static bool picker_active;
bool ui_asset_picker_active(void) { return picker_active; }
void ui_asset_picker_open(asset_kind_t kind, uint16_t index, void (*close_cb)(uint16_t, bool))
{ (void)kind; (void)index; (void)close_cb; picker_active = true; }
void ui_asset_picker_close(void) { picker_active = false; }
void ui_asset_picker_destroy(void) { picker_active = false; }
void ui_asset_picker_assets_changed(void) { }

uint16_t test_wallpaper_count;
const lv_image_dsc_t *test_wallpapers[3];
static uint16_t saved_wallpaper;
uint16_t svc_settings_wallpaper_index_get(void) { return saved_wallpaper; }
esp_err_t svc_settings_wallpaper_index_set(uint16_t index) { saved_wallpaper = index; return ESP_OK; }
uint16_t ui_wallpaper_load(void) { return test_wallpaper_count; }
uint16_t ui_wallpaper_invalidate(void) { return test_wallpaper_count; }
const lv_image_dsc_t *ui_wallpaper_at(uint16_t index)
{
    return index < test_wallpaper_count ? test_wallpapers[index] : NULL;
}
void ui_wallpaper_prefetch(uint16_t index) { (void)index; }
esp_err_t svc_assets_delete_nth_of_kind(asset_kind_t kind, uint16_t index)
{ (void)kind; (void)index; return ESP_ERR_NOT_FOUND; }
static int brightness=80, volume=50;
static svc_settings_action_t actions[SVC_GESTURE_COUNT]={0,1,2};
bool test_action_save_fails;
static bool charge_screen = true;
static int lock_timeout = 120;
static bool screen_off;
bool svc_settings_screen_off_get(void) { return screen_off; }
esp_err_t svc_settings_screen_off_set(bool enabled)
{
    if (test_action_save_fails) return ESP_FAIL;
    screen_off=enabled;
    return ESP_OK;
}
int svc_settings_lock_timeout_get(void) { return lock_timeout; }
esp_err_t svc_settings_lock_timeout_set(int seconds) {
    if (seconds && seconds!=30 && seconds!=60 && seconds!=120 && seconds!=300) return ESP_ERR_INVALID_ARG;
    if (test_action_save_fails) return ESP_FAIL;
    lock_timeout=seconds; return ESP_OK;
}
static bool low_power;
bool svc_power_low_power_get(void) { return low_power; }
esp_err_t test_power_mode_error;
esp_err_t svc_power_low_power_set(bool enabled) {
    if (test_power_mode_error != ESP_OK) return test_power_mode_error;
    low_power=enabled; return ESP_OK;
}
bool test_power_sleep_ready, test_power_touch_pending;
void svc_power_sleep_ready_set(bool ready) { test_power_sleep_ready=ready; }
bool test_power_screen_off;
void svc_power_screen_off_set(bool off) { test_power_screen_off=off; }
bool svc_power_touch_wake_take(void) {
    bool pending=test_power_touch_pending;
    test_power_touch_pending=false;
    return pending;
}
void svc_power_wake(void) { test_power_sleep_ready=false; }
bool svc_settings_charge_screen_get(void) { return charge_screen; }
esp_err_t svc_settings_charge_screen_set(bool enabled) { charge_screen=enabled; return ESP_OK; }

svc_settings_action_t svc_settings_action_get(svc_settings_gesture_t gesture) { return actions[gesture]; }
esp_err_t svc_settings_action_set(svc_settings_gesture_t gesture, svc_settings_action_t action)
{
    if (test_action_save_fails) return ESP_FAIL;
    for (unsigned i=0;i<SVC_GESTURE_COUNT;i++)
        if (i!=(unsigned)gesture && action!=SVC_ACTION_NONE && actions[i]==action) actions[i]=SVC_ACTION_NONE;
    actions[gesture]=action; return ESP_OK;
}
esp_err_t svc_settings_actions_clear(void)
{
    if (test_action_save_fails) return ESP_FAIL;
    for (unsigned i=0;i<SVC_GESTURE_COUNT;i++) actions[i]=SVC_ACTION_NONE;
    return ESP_OK;
}
int svc_settings_brightness_get(void) { return brightness; }
int svc_settings_volume_get(void) { return volume; }
esp_err_t svc_settings_brightness_set(int percent) { brightness=percent; return ESP_OK; }
esp_err_t svc_settings_volume_set(int percent) { volume=percent; return ESP_OK; }
svc_battery_t test_battery_snapshot = {.percent=-1,.usb_present=true,.stage="USB"};
esp_err_t svc_power_battery_get(svc_battery_t *out)
{
    *out=test_battery_snapshot;
    return ESP_OK;
}

/* Controlled UI-only TinyRT service double; no Wasm/BLE/Flash execution. */
#include "svc_apps.h"
#include "app_frame.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static svc_apps_snapshot_t sim_apps;
static svc_apps_connection_t sim_connection;
static svc_apps_receive_status_t sim_receive;
static esp_err_t sim_close_error;
static unsigned sim_receive_close_calls;
unsigned simulator_apps_receive_close_count(void){return sim_receive_close_calls;}
esp_err_t sim_repair_error;
unsigned sim_repair_calls;
static uint32_t sim_sequence, sim_counter, sim_launches, sim_stops, sim_session_counter;
static svc_apps_uninstall_status_t sim_uninstall;
static tinyrt_package_id_t sim_uninstall_id;
static uint32_t sim_uninstall_sequence;
static unsigned sim_uninstall_calls;
esp_err_t sim_uninstall_error;
static tinyrt_frame_t sim_override;
static bool have_override;
static unsigned sim_input_kinds[6];
unsigned simulator_apps_input_count(unsigned kind){return kind<6?sim_input_kinds[kind]:0;}
static uint32_t sim_edge_owner, sim_guest_exit;
static bool sim_key_owned;
void simulator_apps_take_edge(uint32_t session){sim_edge_owner=session;}
bool svc_apps_edge_owned(uint32_t session){return session && sim_edge_owner==session;}
void simulator_apps_take_key(bool value){sim_key_owned=value;}
bool svc_apps_user_key_owned(void){return sim_key_owned;}
void simulator_apps_guest_exit(uint32_t session){svc_apps_stop(session);sim_guest_exit=session;}
esp_err_t svc_apps_input(uint32_t session,int32_t kind,int32_t x,int32_t y){
    if(kind<1||kind>5)return ESP_ERR_INVALID_ARG;
    sim_input_kinds[kind]++;
    return kind==1?svc_apps_touch(session,x,y):ESP_OK;
}
void simulator_apps_frame_set(const tinyrt_frame_t *frame) {
    have_override=frame!=NULL;
    if(frame) sim_override=*frame;
    sim_sequence++;
}
static void apps_prepare(void) {
    if (sim_apps.ready) return;
    sim_apps.ready=true;sim_apps.state=SVC_APPS_READY;sim_apps.count=2;
    strcpy(sim_apps.apps[0].app.id.app_id,"test.fixture.primary");sim_apps.apps[0].app.id.version=1;strcpy(sim_apps.apps[0].title,"Test App 01");
    strcpy(sim_apps.apps[1].app.id.app_id,"test.fixture.secondary");sim_apps.apps[1].app.id.version=1;strcpy(sim_apps.apps[1].title,"Test App 02");
}
esp_err_t svc_apps_init(int32_t w,int32_t h){(void)w;(void)h;apps_prepare();return ESP_OK;}
static unsigned snapshot_live,snapshot_calls,snapshot_fail_at;
unsigned simulator_apps_snapshot_live(void){return snapshot_live;}
void simulator_apps_snapshot_fail(unsigned nth){snapshot_calls=0;snapshot_fail_at=nth;}
svc_apps_snapshot_t *svc_apps_snapshot_alloc(void){
    if(++snapshot_calls==snapshot_fail_at)return NULL;
    svc_apps_snapshot_t *p=calloc(1,sizeof(*p));if(p)snapshot_live++;return p;
}
void svc_apps_snapshot_free(svc_apps_snapshot_t*p){if(p){if(!snapshot_live)abort();snapshot_live--;}free(p);}
void simulator_apps_notice_set(svc_apps_notice_t notice){sim_apps.notice=notice;}
static bool snapshot_unavailable;
void simulator_apps_snapshot_unavailable(bool value){snapshot_unavailable=value;}
esp_err_t svc_apps_snapshot_get(svc_apps_snapshot_t*out){
    if(snapshot_unavailable){memset(out,0,sizeof(*out));return ESP_OK;}
    apps_prepare();*out=sim_apps;return ESP_OK;
}
esp_err_t svc_apps_status_get(svc_apps_status_t*out){apps_prepare();*out=(svc_apps_status_t){.ready=sim_apps.ready,.state=sim_apps.state,.session=sim_apps.session,.error=sim_apps.error,.fallback_reason=sim_apps.fallback_reason,.notice=sim_apps.notice,.exited_session=sim_guest_exit};return ESP_OK;}
void simulator_apps_quarantine(void){sim_apps.state=SVC_APPS_FAILED;sim_apps.notice=SVC_APPS_NOTICE_QUARANTINED;strcpy(sim_apps.error_text,"private native error: test sentinel");}
esp_err_t svc_apps_uninstall(const tinyrt_package_id_t *id, uint32_t *request_id) {
    if (sim_uninstall_error) return sim_uninstall_error;
    if (sim_uninstall.pending) return ESP_ERR_INVALID_STATE;
    sim_uninstall_id=*id;sim_uninstall_calls++;
    sim_uninstall=(svc_apps_uninstall_status_t){.request_id=++sim_uninstall_sequence,.pending=true};
    *request_id=sim_uninstall.request_id;return ESP_OK;
}
esp_err_t svc_apps_uninstall_status_get(svc_apps_uninstall_status_t *out) {*out=sim_uninstall;return ESP_OK;}
unsigned simulator_apps_uninstall_count(void) {return sim_uninstall_calls;}
void simulator_apps_uninstall_status_set(svc_apps_uninstall_status_t value) {sim_uninstall=value;}
void simulator_apps_uninstall_complete(tinyrt_status_t result) {
    if(result==TINYRT_OK) {
        for(unsigned i=0;i<sim_apps.count;i++) if(!memcmp(&sim_apps.apps[i].app.id,&sim_uninstall_id,sizeof(sim_uninstall_id))) {
            memmove(&sim_apps.apps[i],&sim_apps.apps[i+1],(sim_apps.count-i-1)*sizeof(sim_apps.apps[0]));
            memset(&sim_apps.apps[--sim_apps.count],0,sizeof(sim_apps.apps[0]));break;
        }
    }
    sim_uninstall.pending=false;sim_uninstall.result=result;
}
void simulator_apps_version_set(unsigned index,uint32_t version) {sim_apps.apps[index].app.id.version=version;}
void simulator_apps_state_set(svc_apps_state_t state){sim_apps.state=state;}
esp_err_t svc_apps_launch(const tinyrt_package_id_t*id,uint32_t*session){(void)id;apps_prepare();sim_apps.state=SVC_APPS_RUNNING;sim_apps.session=++sim_session_counter;*session=sim_apps.session;sim_sequence=1;sim_launches++;return ESP_OK;}
void svc_apps_stop(uint32_t session){if(!session||session==sim_apps.session){sim_apps.state=SVC_APPS_READY;sim_apps.session=0;sim_stops++;}}
esp_err_t svc_apps_touch(uint32_t session,int32_t x,int32_t y){(void)x;(void)y;if(session!=sim_apps.session||sim_apps.state!=SVC_APPS_RUNNING)return ESP_ERR_INVALID_STATE;sim_counter++;sim_sequence++;return ESP_OK;}
esp_err_t svc_apps_frame_get(uint32_t session,uint32_t after,tinyrt_frame_t*out,uint32_t*sequence){if(session!=sim_apps.session||sim_apps.state!=SVC_APPS_RUNNING||after==sim_sequence)return ESP_ERR_NOT_FOUND;if(have_override){*out=sim_override;*sequence=sim_sequence;return ESP_OK;}memset(out,0,sizeof(*out));out->count=4;out->commands[0]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_CLEAR,.rgb=0x102a43};out->commands[1]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_RECT,.x=40,.y=130,.w=386,.h=200,.rgb=0x176b87};out->commands[2]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_TEXT,.x=75,.y=80,.rgb=0xffffff};strcpy(out->commands[2].text,"COUNTER");out->commands[3]=(tinyrt_draw_command_t){.kind=TINYRT_DRAW_TEXT,.x=220,.y=210,.rgb=0xffffff};snprintf(out->commands[3].text,64,"%u",sim_counter);*sequence=sim_sequence;return ESP_OK;}
esp_err_t sim_pairing_open_error;
esp_err_t svc_apps_pairing_open(void){return sim_pairing_open_error;}
static tinyrt_frame_t sim_borrowed_frame;
static svc_apps_frame_lease_t sim_borrowed;
static uint32_t sim_frame_token;
esp_err_t svc_apps_frame_acquire(uint32_t session,uint32_t after,svc_apps_frame_lease_t *lease){
    if(!lease)return ESP_ERR_INVALID_ARG;
    if(session!=sim_apps.session)return ESP_ERR_NOT_FOUND;
    if(sim_borrowed.frame)return ESP_ERR_INVALID_STATE;
    uint32_t sequence;
    esp_err_t result=svc_apps_frame_get(session,after,&sim_borrowed_frame,&sequence);
    if(result==ESP_OK){
        if(++sim_frame_token==0)++sim_frame_token;
        sim_borrowed=(svc_apps_frame_lease_t){.frame=&sim_borrowed_frame,.session=session,
                                               .sequence=sequence,.token=sim_frame_token};
        *lease=sim_borrowed;
    }
    return result;
}
esp_err_t svc_apps_frame_release(svc_apps_frame_lease_t *lease){
    if(!lease)return ESP_ERR_INVALID_ARG;
    if(!sim_borrowed.frame||lease->frame!=sim_borrowed.frame||lease->session!=sim_borrowed.session||
       lease->sequence!=sim_borrowed.sequence||lease->token!=sim_borrowed.token)return ESP_ERR_INVALID_STATE;
    sim_borrowed=(svc_apps_frame_lease_t){0};
    *lease=(svc_apps_frame_lease_t){0};
    return ESP_OK;
}
void app_frame_notification_clear(void){}
esp_err_t svc_apps_connection_get(svc_apps_connection_t*out){*out=sim_connection;return ESP_OK;}
unsigned simulator_apps_launch_count(void){return sim_launches;}
unsigned simulator_apps_stop_count(void){return sim_stops;}
unsigned simulator_apps_counter(void){return sim_counter;}
esp_err_t svc_apps_receive_open(void) {
    extern esp_err_t sim_apps_open_error;
    if(sim_apps_open_error)return sim_apps_open_error;
    memset(&sim_receive,0,sizeof(sim_receive));sim_receive.listening=true;
    sim_receive.state=SVC_APPS_RECEIVE_WAITING;return ESP_OK;
}
esp_err_t svc_apps_receive_close(void) {
    sim_receive_close_calls++;
    if(sim_close_error)return sim_close_error;
    sim_receive.listening=false;
    bool bonded=sim_connection.bonded;
    sim_connection=(svc_apps_connection_t){.bonded=bonded};return ESP_OK;
}
esp_err_t svc_apps_receive_close_idle(void) {
    if(sim_receive.state==SVC_APPS_RECEIVE_DATA || sim_receive.state==SVC_APPS_RECEIVE_VERIFYING) return ESP_ERR_INVALID_STATE;
    return svc_apps_receive_close();
}

esp_err_t svc_apps_receive_status_get(svc_apps_receive_status_t *out) {*out=sim_receive;return ESP_OK;}
void simulator_apps_receive_set(svc_apps_receive_status_t value,svc_apps_connection_t connection) {
    sim_receive=value;sim_connection=connection;
}
void simulator_apps_catalog_set(unsigned count) {
    apps_prepare();sim_apps.count=count>TINYRT_STORE_MAX_APPS?TINYRT_STORE_MAX_APPS:count;sim_apps.state=SVC_APPS_READY;
    memset(sim_apps.apps,0,sizeof(sim_apps.apps));
    snprintf(sim_apps.apps[0].app.id.app_id,32,"demo.sky-hop");sim_apps.apps[0].app.id.version=3;
    snprintf(sim_apps.apps[0].title,64,"Flappy Bird");
    snprintf(sim_apps.apps[1].app.id.app_id,32,"test.fixture.second");sim_apps.apps[1].app.id.version=1;
    snprintf(sim_apps.apps[1].title,64,"Test App 02");
    for(unsigned i=2;i<sim_apps.count;i++) {
        snprintf(sim_apps.apps[i].app.id.app_id,32,"test.fixture.extra.%02u",i);
        sim_apps.apps[i].app.id.version=1;
        snprintf(sim_apps.apps[i].title,64,"Test App %02u",i+1);
    }
}
void simulator_apps_chinese_title_set(unsigned index, const char *title) {
    snprintf(sim_apps.apps[index].localized_titles[0], 64, "%s", title);
}
static app_font_t *fixture_font;
static tinyrt_package_id_t fixture_font_id;
static bool fixture_font_pending;
void simulator_apps_title_font_pending(bool pending) { fixture_font_pending = pending; }
struct svc_apps_title_font { app_font_t *font; };
void simulator_apps_title_font_set(const tinyrt_package_id_t *id, app_font_t *font)
{
    app_font_retain(font);
    app_font_release(fixture_font);
    fixture_font=font;
    if(id) fixture_font_id=*id;
}
svc_apps_title_font_t *svc_apps_title_font_request(const tinyrt_package_id_t *id)
{
    svc_apps_title_font_t *request=calloc(1,sizeof(*request));
    if(request && !memcmp(id,&fixture_font_id,sizeof(*id))){
        request->font=fixture_font;
        app_font_retain(request->font);
    }
    return request;
}
esp_err_t svc_apps_title_font_status_get(const svc_apps_title_font_t *request,bool *pending,
                                        const struct app_font **font)
{
    if(!request || !pending || !font)return ESP_ERR_INVALID_ARG;
    *pending=fixture_font_pending;*font=*pending ? NULL : request->font;return ESP_OK;
}
void svc_apps_title_font_release(svc_apps_title_font_t *request)
{
    if(request){app_font_release(request->font);free(request);}
}
void simulator_apps_close_error(esp_err_t error) {sim_close_error=error;}
esp_err_t sim_apps_open_error;

#define svc_apps_cover_request sim_cover_request
#define svc_apps_cover_status_get sim_cover_status_get
#define svc_apps_cover_release sim_cover_release
#include "../../../../tools/simulator/simulator_app_covers.h"
#undef svc_apps_cover_request
#undef svc_apps_cover_status_get
#undef svc_apps_cover_release
/* Test-only asynchronous outcomes and ownership accounting around real preview pixels. */
static struct { svc_apps_cover_t *handle; char id[32]; } cover_live[32];
static unsigned cover_live_count, cover_flappy_requests[2];
static char cover_delayed_id[32];
static uint16_t cover_delayed_edge;
static int cover_delayed_mode;
unsigned simulator_cover_live(void) { return cover_live_count; }
unsigned simulator_cover_flappy_requests(uint16_t edge) { return cover_flappy_requests[edge==210]; }
void simulator_cover_outcome(const char *id,uint16_t edge,int mode)
{
    snprintf(cover_delayed_id,sizeof(cover_delayed_id),"%s",id?id:"");
    cover_delayed_edge=edge;cover_delayed_mode=mode;
}
svc_apps_cover_t *svc_apps_cover_request(const tinyrt_package_id_t *id,uint16_t edge)
{
    if(cover_delayed_mode==3 && edge==cover_delayed_edge && !strcmp(id->app_id,cover_delayed_id))return NULL;
    svc_apps_cover_t *c=sim_cover_request(id,edge);
    if(!c)return NULL;
    if(!strcmp(id->app_id,"demo.sky-hop"))cover_flappy_requests[edge==210]++;
    for(unsigned i=0;i<32;i++)if(!cover_live[i].handle){
        cover_live[i].handle=c;snprintf(cover_live[i].id,32,"%s",id->app_id);cover_live_count++;return c;
    }
    fprintf(stderr,"FAIL cover ownership table exhausted: %u live handles\n",cover_live_count);
    abort();
}
esp_err_t svc_apps_cover_status_get(const svc_apps_cover_t *c,svc_apps_cover_status_t *out)
{
    esp_err_t e=sim_cover_status_get(c,out);if(e!=ESP_OK)return e;
    for(unsigned i=0;i<32;i++)if(cover_live[i].handle==c && c->edge==cover_delayed_edge &&
                               !strcmp(cover_live[i].id,cover_delayed_id)){
        out->pending=cover_delayed_mode==1;
        if(cover_delayed_mode==2){out->result=TINYRT_CORRUPT;out->pixels=NULL;}
    }
    return e;
}
void svc_apps_cover_release(svc_apps_cover_t *c)
{
    if(!c)return;
    for(unsigned i=0;i<32;i++)if(cover_live[i].handle==c){
        cover_live[i].handle=NULL;cover_live_count--;sim_cover_release(c);return;
    }
    abort();
}
void simulator_apps_title_set(unsigned index,const char *title)
{
    apps_prepare();if(index<sim_apps.count && title)snprintf(sim_apps.apps[index].title,sizeof(sim_apps.apps[index].title),"%s",title);
}

/* 桌面服务替身，模块版本只用于页面回归，不代表板上构建信息。 */
const svc_device_info_t *svc_device_info_get(void)
{
    static const svc_device_info_t info = {
        .firmware_version="0.0.1", .tinyrt_version="0.0.1",
        .sdk_version="0.0.1", .esp_idf_version="v6.1", .lvgl_version="9.5.0",
        .firmware_build="simulator"
    };
    return &info;
}

static unsigned sim_scratch_active;
unsigned simulator_scratch_active(void){return sim_scratch_active;}
void *app_frame_scratch_alloc_rows(uint32_t stride,uint32_t *rows) { *rows=16;void *p=malloc((size_t)stride*16);if(p)sim_scratch_active++;return p; }

void app_frame_scratch_free(void *p){if(p)sim_scratch_active--;free(p);}

esp_err_t svc_apps_pairing_close(void)
{
    sim_connection=(svc_apps_connection_t){.bonded=sim_connection.bonded};
    return ESP_OK;
}
esp_err_t svc_apps_pairing_begin(bool replace) {
    (void)replace;sim_repair_calls++;
    if(sim_repair_error)return sim_repair_error;
    sim_connection=(svc_apps_connection_t){.pairing_open=true};return ESP_OK;
}
esp_err_t svc_apps_pairing_forget(void) {
    sim_repair_calls++;
    if(sim_repair_error)return sim_repair_error;
    sim_connection=(svc_apps_connection_t){0};return ESP_OK;
}

static bool hwtest_mic;
bool test_hwtest_pogo_low;
esp_err_t test_hwtest_pogo_begin_error;
unsigned test_hwtest_imu_reads;
esp_err_t svc_hwtest_speaker_beep(void) { return ESP_OK; }
esp_err_t svc_hwtest_mic_start(void) { hwtest_mic = true; return ESP_OK; }
void svc_hwtest_mic_stop(void) { hwtest_mic = false; }
bool svc_hwtest_mic_running(void) { return hwtest_mic; }
int svc_hwtest_mic_level(void) { return hwtest_mic ? 37 : -1; }
esp_err_t svc_hwtest_imu_get(int32_t accel_mg[3]) { test_hwtest_imu_reads++; accel_mg[0] = 12; accel_mg[1] = -20; accel_mg[2] = 1003; return ESP_OK; }
esp_err_t svc_hwtest_haptic_pulse(void) { return ESP_OK; }
esp_err_t svc_hwtest_pogo_begin(void) { return test_hwtest_pogo_begin_error; }
esp_err_t svc_hwtest_pogo_tx_low(bool low) { test_hwtest_pogo_low = low; return ESP_OK; }
bool svc_hwtest_pogo_rx_high(void) { return false; }
void svc_hwtest_stop_all(void) { hwtest_mic = test_hwtest_pogo_low = false; }
