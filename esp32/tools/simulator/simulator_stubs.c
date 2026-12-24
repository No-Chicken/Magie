/* 桌面平台替身；生产 UI 和公共服务头保持同源。无硬件写操作。 */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "app_bridge.h"
#include "svc_settings.h"
#include "svc_device_info.h"
#include "svc_power.h"
#include "svc_hwtest.h"
#include "svc_ota.h"
#include "svc_apps.h"
#include "svc_apps_mic.h"
#include "svc_assets.h"
#include "gif_player.h"
#include "bsp_display.h"
#include "simulator_stubs.h"
#include "esp_timer.h"
#include "simulator_fixtures.h"
#include "device_versions.h"

esp_event_base_t APP_EVENTS = "APP_EVENTS";
static esp_event_handler_t event_handler;
static void *event_arg;
static int brightness = 100, volume = 50;
static char language[3] = "zh";
static svc_settings_action_t actions[SVC_GESTURE_COUNT]={0,1,2};
svc_settings_action_t svc_settings_action_get(svc_settings_gesture_t gesture) { return actions[gesture]; }
esp_err_t svc_settings_action_set(svc_settings_gesture_t gesture, svc_settings_action_t action)
{
    if ((unsigned)gesture>=SVC_GESTURE_COUNT || (unsigned)action>=SVC_ACTION_COUNT) return ESP_ERR_INVALID_ARG;
    for (unsigned i=0;i<SVC_GESTURE_COUNT;i++)
        if (i!=(unsigned)gesture && action!=SVC_ACTION_NONE && actions[i]==action) actions[i]=SVC_ACTION_NONE;
    actions[gesture]=action; return ESP_OK;
}
static asset_store_t directory;
static svc_ota_status_t ota;
static bool charge_screen = true;
static int lock_timeout = 120;
static bool screen_off;
bool svc_settings_screen_off_get(void) { return screen_off; }
esp_err_t svc_settings_screen_off_set(bool enabled) { screen_off=enabled; return ESP_OK; }
static uint16_t wallpaper_index;
static bool low_power;
uint16_t svc_settings_wallpaper_index_get(void) { return wallpaper_index; }
esp_err_t svc_settings_wallpaper_index_set(uint16_t index) { wallpaper_index=index; return ESP_OK; }
int svc_settings_lock_timeout_get(void) { return lock_timeout; }
esp_err_t svc_settings_lock_timeout_set(int seconds) {
    if (seconds && seconds!=30 && seconds!=60 && seconds!=120 && seconds!=300) return ESP_ERR_INVALID_ARG;
    lock_timeout=seconds; return ESP_OK;
}
bool svc_power_low_power_get(void) { return low_power; }
esp_err_t svc_power_low_power_set(bool enabled) { low_power=enabled; return ESP_OK; }
esp_err_t svc_power_management_init(void) { return ESP_OK; }
void svc_power_screen_off_set(bool off) { (void)off; }
void svc_power_sleep_ready_set(bool ready) { (void)ready; }
void svc_power_wake(void) { }
bool svc_power_touch_wake_take(void) { return false; }
bool svc_settings_charge_screen_get(void) { return charge_screen; }
esp_err_t svc_settings_charge_screen_set(bool enabled) { charge_screen=enabled; return ESP_OK; }


int64_t esp_timer_get_time(void) { return (int64_t)lv_tick_get() * 1000; }
esp_err_t bsp_display_lock(uint32_t timeout_ms) { (void)timeout_ms; return ESP_OK; }
void bsp_display_unlock(void) { }
esp_err_t app_event_handler_register(app_event_id_t id, esp_event_handler_t handler, void *arg)
{ (void)id; event_handler = handler; event_arg = arg; return ESP_OK; }
esp_err_t app_event_post(app_event_id_t id, const void *data, size_t size)
{ (void)size; if (event_handler) event_handler(event_arg, APP_EVENTS, id, (void *)data); return ESP_OK; }
esp_err_t app_snapshot_battery_get(app_battery_t *out)
{ *out = (app_battery_t){.percent = 80, .timestamp_ms = lv_tick_get()}; return ESP_OK; }
esp_err_t svc_settings_actions_clear(void)
{
    for (unsigned i=0;i<SVC_GESTURE_COUNT;i++) actions[i]=SVC_ACTION_NONE;
    return ESP_OK;
}
int svc_settings_brightness_get(void) { return brightness; }
esp_err_t svc_settings_brightness_startup_apply(int progress)
{
    return progress >= 0 && progress <= 100 ? ESP_OK : ESP_ERR_INVALID_ARG;
}
int svc_settings_volume_get(void) { return volume; }
esp_err_t svc_settings_brightness_set(int value)
{ brightness = value < 5 ? 5 : value > 100 ? 100 : value; return ESP_OK; }
esp_err_t svc_settings_volume_set(int value)
{ volume = value < 0 ? 0 : value > 100 ? 100 : value; return ESP_OK; }
const char *svc_settings_language_get(void) { return language; }
esp_err_t svc_settings_language_set(const char *code)
{
    if (!code || (strcmp(code,"zh") && strcmp(code,"en") && strcmp(code,"ja") && strcmp(code,"ko"))) return ESP_ERR_INVALID_ARG;
    memcpy(language, code, sizeof(language)); return ESP_OK;
}
esp_err_t svc_settings_reset(void)
{
    for(unsigned i=0;i<SVC_GESTURE_COUNT;i++) actions[i]=(svc_settings_action_t)i;
    charge_screen=true; screen_off=false; lock_timeout=120; brightness=100; volume=50; memcpy(language,"en",3); return ESP_OK;
}
esp_err_t svc_power_battery_get(svc_battery_t *out)
{ *out = (svc_battery_t){.percent=80,.millivolts=3900,.battery_present=true,.stage="Battery"}; return ESP_OK; }
void svc_power_off(void) { exit(0); }
esp_err_t svc_ota_enable(bool firmware)
{
    (void)firmware;
    ota = (svc_ota_status_t){.state=SVC_OTA_STATE_WAITING};
    return ESP_OK;
}
esp_err_t svc_ota_disable(void) { memset(&ota, 0, sizeof(ota)); return ESP_OK; }
esp_err_t svc_ota_close_idle(void) {return svc_ota_disable();}
esp_err_t svc_ota_status_get(svc_ota_status_t *out) { *out = ota; return ESP_OK; }
static svc_apps_connection_t apps_connection;
void simulator_set_ota_channel(int channel) {ota.transport=(svc_transfer_channel_t)channel;}
void simulator_set_bluetooth_connected(bool connected) { ota.connected=connected;apps_connection.connected=apps_connection.authenticated=connected; }
void simulator_set_ota_status(int state, unsigned received, unsigned total, int error)
{
    ota.state=state;ota.received=received;ota.total=total;ota.err=error;
    ota.started_us=esp_timer_get_time();
}
esp_err_t svc_ota_reboot(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t svc_assets_status_get(svc_assets_status_t *out)
{ memset(out, 0, sizeof(*out)); return ESP_OK; }
/* 目录只放一张静态壁纸（assets/demopic1.png），不放 GIF。 */
#define SIM_WALLPAPER_OFFSET 0x1000u
static void directory_init(void)
{
    if (directory.count) return;
    directory.count=1;
    directory.slots[0]=(asset_slot_t){.offset=SIM_WALLPAPER_OFFSET,
        .length=SIMULATOR_WALLPAPER_EDGE*SIMULATOR_WALLPAPER_EDGE*2,.kind=ASSET_KIND_IMAGE};
    snprintf(directory.slots[0].name,sizeof(directory.slots[0].name),"demopic1");
}
esp_err_t svc_assets_directory_get(asset_store_t *out) { directory_init(); *out = directory; return ESP_OK; }
esp_err_t svc_assets_delete_slot(const asset_slot_t *slot) { (void)slot; return ESP_ERR_NOT_FOUND; }
esp_err_t svc_assets_delete_nth_of_kind(asset_kind_t kind, uint16_t index)
{ (void)kind; (void)index; return ESP_ERR_NOT_FOUND; }
const asset_store_t *asset_store_get(void) { directory_init(); return &directory; }
uint16_t asset_store_count_of_kind(const asset_store_t *store, asset_kind_t kind)
{
    uint16_t count=0;
    for (uint16_t i=0;store && i<store->count;i++) if (store->slots[i].kind==kind) count++;
    return count;
}
const asset_slot_t *asset_store_nth_of_kind(const asset_store_t *store, asset_kind_t kind, uint16_t n)
{
    for (uint16_t i=0;store && i<store->count;i++)
        if (store->slots[i].kind==kind && n--==0) return &store->slots[i];
    return NULL;
}
esp_err_t gif_player_open(gif_player_t *p, uint32_t offset)
{
    memset(p, 0, sizeof(*p));
    if (offset!=SIM_WALLPAPER_OFFSET) return ESP_ERR_NOT_FOUND;
    p->bank.frames=1;p->bank.width=p->bank.height=SIMULATOR_WALLPAPER_EDGE;
    p->bank.stride=SIMULATOR_WALLPAPER_EDGE*2;p->bank.frame_bytes=sizeof(simulator_wallpaper);
    p->frame_buf=malloc(sizeof(simulator_wallpaper));
    return p->frame_buf ? ESP_OK : ESP_ERR_NO_MEM;
}
void gif_player_close(gif_player_t *p) { if (p) { free(p->frame_buf); memset(p, 0, sizeof(*p)); } }
esp_err_t gif_player_decode_next(gif_player_t *p, uint16_t *delay)
{
    if (!p || !p->frame_buf) return ESP_ERR_NOT_FOUND;
    memcpy(p->frame_buf,simulator_wallpaper,sizeof(simulator_wallpaper));
    if (delay) *delay=0;
    return ESP_OK;
}
void gif_player_rewind(gif_player_t *p) { (void)p; }
uint32_t gif_bank_loop_ms(const gif_bank_t *p) { (void)p; return 0; }

/* 桌面目录为示例元数据，不加载 Wasm、不执行实际蓝牙传输。 */
esp_err_t svc_apps_init(int32_t width, int32_t height)
{ return width > 0 && height > 0 ? ESP_OK : ESP_ERR_INVALID_ARG; }
svc_apps_snapshot_t *svc_apps_snapshot_alloc(void){return calloc(1,sizeof(svc_apps_snapshot_t));}
void svc_apps_snapshot_free(svc_apps_snapshot_t *value){free(value);}
esp_err_t svc_apps_snapshot_get(svc_apps_snapshot_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out)); out->ready = true; out->state = SVC_APPS_READY;out->count=1;
    snprintf(out->apps[0].app.id.app_id,32,"puff");
    out->apps[0].app.id.version=5;
    snprintf(out->apps[0].title,64,"Puff");
    return ESP_OK;
}
esp_err_t svc_apps_status_get(svc_apps_status_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    *out = (svc_apps_status_t){.ready=true,.state=SVC_APPS_READY}; return ESP_OK;
}
esp_err_t svc_apps_uninstall(const tinyrt_package_id_t *id, uint32_t *request_id)
{ return id && request_id ? ESP_ERR_NOT_FOUND : ESP_ERR_INVALID_ARG; }
esp_err_t svc_apps_uninstall_status_get(svc_apps_uninstall_status_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    *out = (svc_apps_uninstall_status_t){0}; return ESP_OK;
}
esp_err_t svc_apps_launch(const tinyrt_package_id_t *id, uint32_t *session)
{ (void)id; (void)session; return ESP_ERR_NOT_FOUND; }
void svc_apps_stop(uint32_t session) { (void)session; }
esp_err_t svc_apps_touch(uint32_t session, int32_t x, int32_t y)
{ (void)session; (void)x; (void)y; return ESP_ERR_INVALID_STATE; }
esp_err_t svc_apps_input(uint32_t session,int32_t kind,int32_t x,int32_t y)
{ (void)session; (void)kind; (void)x; (void)y; return ESP_ERR_INVALID_STATE; }
esp_err_t svc_apps_frame_get(uint32_t session, uint32_t after, tinyrt_frame_t *out, uint32_t *sequence)
{ (void)session; (void)after; (void)out; (void)sequence; return ESP_ERR_NOT_FOUND; }
esp_err_t svc_apps_frame_acquire(uint32_t session,uint32_t after,svc_apps_frame_lease_t *lease)
{ (void)session; (void)after; (void)lease; return ESP_ERR_NOT_FOUND; }
esp_err_t svc_apps_frame_release(svc_apps_frame_lease_t *lease)
{ (void)lease; return ESP_ERR_INVALID_STATE; }
void app_frame_notification_clear(void){}
esp_err_t svc_apps_pairing_open(void)
{  return ESP_OK; }
esp_err_t svc_apps_connection_get(svc_apps_connection_t *out)
{ if (!out) return ESP_ERR_INVALID_ARG; *out = apps_connection; return ESP_OK; }
static svc_apps_receive_status_t apps_receive;
esp_err_t svc_apps_receive_open(void)
{ apps_receive=(svc_apps_receive_status_t){.listening=true,.state=SVC_APPS_RECEIVE_WAITING};return ESP_OK; }
esp_err_t svc_apps_receive_close(void)
{ apps_receive.listening=false;return ESP_OK; }
esp_err_t svc_apps_receive_close_idle(void) {return svc_apps_receive_close();}

esp_err_t svc_apps_receive_status_get(svc_apps_receive_status_t *out)
{ if(!out)return ESP_ERR_INVALID_ARG;*out=apps_receive;return ESP_OK; }
tinyrt_frame_t *app_frame_alloc(void) { return calloc(1,sizeof(tinyrt_frame_t)); }
void *app_frame_scratch_alloc_rows(uint32_t stride, uint32_t *rows)
{ *rows=16; return malloc((size_t)stride * *rows); }
void app_frame_scratch_free(void *pixels) { free(pixels); }

#define SIMULATOR_COVER_APP_ID "puff"
#include "simulator_app_covers.h"

/* The metadata-only simulator catalog has no installed package bytes. */
svc_apps_title_font_t *svc_apps_title_font_request(const tinyrt_package_id_t *id)
{ (void)id; return NULL; }
esp_err_t svc_apps_title_font_status_get(const svc_apps_title_font_t *request, bool *pending,
                                         const struct app_font **font)
{ (void)request; (void)pending; (void)font; return ESP_ERR_INVALID_ARG; }
void svc_apps_title_font_release(svc_apps_title_font_t *request) { (void)request; }

bool svc_apps_user_key_owned(void){return false;}
bool svc_apps_edge_owned(uint32_t session){(void)session;return false;}

/* 版本号来自当前源码，构建标识属于桌面仿真。 */
const svc_device_info_t *svc_device_info_get(void)
{
    static const svc_device_info_t info = {
        .firmware_version=SVC_BUILT_FIRMWARE_VERSION, .tinyrt_version=SVC_BUILT_TINYRT_VERSION,
        .sdk_version=SVC_BUILT_SDK_VERSION, .esp_idf_version="v6.1", .lvgl_version=SVC_BUILT_LVGL_VERSION,
        .firmware_build="simulator"
    };
    return &info;
}

/* 配对只改本进程显示状态；截图脚本用 simulator_set_pairing 注入中间态。 */
esp_err_t svc_apps_pairing_close(void) {apps_connection.pairing_open=apps_connection.passkey_visible=false;return ESP_OK;}
esp_err_t svc_apps_pairing_begin(bool replace)
{
    if(replace)apps_connection.bonded=false;
    apps_connection.pairing_open=true;return ESP_OK;
}
esp_err_t svc_apps_pairing_forget(void)
{
    apps_connection=(svc_apps_connection_t){0};return ESP_OK;
}
void simulator_set_pairing(bool bonded,bool pairing_open,bool passkey_visible,bool authenticated)
{
    apps_connection.bonded=bonded;apps_connection.pairing_open=pairing_open;
    apps_connection.passkey_visible=passkey_visible;apps_connection.passkey=passkey_visible?246810:0;
    apps_connection.connected=apps_connection.authenticated=authenticated;
}

void svc_apps_brightness_poll(void) {}
bool svc_apps_screen_idle_allowed(int battery_pct, bool powered) { (void)battery_pct; (void)powered; return true; }
bool svc_apps_mic_requested(void) { return false; }
void svc_apps_mic_indicator_visible(void) {}
void svc_apps_mic_screen_block(bool blocked) { (void)blocked; }
void svc_apps_mic_force_close(void) {}

static bool sim_hwtest_mic;
esp_err_t svc_hwtest_speaker_beep(void) { return ESP_OK; }
esp_err_t svc_hwtest_mic_start(void) { sim_hwtest_mic = true; return ESP_OK; }
void svc_hwtest_mic_stop(void) { sim_hwtest_mic = false; }
bool svc_hwtest_mic_running(void) { return sim_hwtest_mic; }
int svc_hwtest_mic_level(void) { return sim_hwtest_mic ? 37 : -1; }
esp_err_t svc_hwtest_imu_get(int32_t accel_mg[3]) { accel_mg[0] = 12; accel_mg[1] = -20; accel_mg[2] = 1003; return ESP_OK; }
esp_err_t svc_hwtest_haptic_pulse(void) { return ESP_OK; }
esp_err_t svc_hwtest_pogo_begin(void) { return ESP_OK; }
esp_err_t svc_hwtest_pogo_tx_low(bool low) { (void)low; return ESP_OK; }
bool svc_hwtest_pogo_rx_high(void) { return false; }
void svc_hwtest_stop_all(void) { sim_hwtest_mic = false; }
