/* 编译真实 svc_settings 实现；仅替代桌面不存在的 NVS/RTOS/BSP。 */
#define _CRT_SECURE_NO_WARNINGS
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "svc_settings.h"
#include "svc_ota.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); exit(1); } } while(0)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define ESP_ERR_NVS_NO_FREE_PAGES 0x110d
#define ESP_ERR_NVS_NEW_VERSION_FOUND 0x1110
#define ESP_ERR_NVS_REMOVE_FAILED 0x1108
#define NVS_READONLY 0
#define NVS_READWRITE 1
#define portMAX_DELAY 0xffffffff
#define ESP_TIMER_TASK 0
typedef int nvs_handle_t;
typedef void *SemaphoreHandle_t;
typedef void *esp_timer_handle_t;
typedef struct { void (*callback)(void *); const char *name; int dispatch_method; } esp_timer_create_args_t;
static int lock_depth, commits, open_error, set_error, commit_error;
static char stored[16];
static bool have_stored, write_then_fail;
static int stored_brightness=37, stored_volume=64;
static int32_t stored_actions;
static bool have_actions;
static int32_t stored_transport;
static bool have_transport;
static int32_t stored_charge_screen;
static bool have_charge_screen;
static int32_t stored_lock_timeout;
static bool have_lock_timeout;
static svc_ota_state_t ota_state;
static esp_err_t svc_ota_status_get(svc_ota_status_t *out) { CHECK(lock_depth==0); memset(out,0,sizeof(*out)); out->state=ota_state; return ESP_OK; }
static SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
static void vSemaphoreDelete(SemaphoreHandle_t h) { (void)h; }
static void xSemaphoreTake(SemaphoreHandle_t h, unsigned timeout) { (void)h; (void)timeout; CHECK(lock_depth==0); lock_depth++; }
static void xSemaphoreGive(SemaphoreHandle_t h) { (void)h; CHECK(lock_depth==1); lock_depth--; }
static esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out) { (void)args; *out=(void *)2; return ESP_OK; }
static esp_err_t esp_timer_stop(esp_timer_handle_t h) { (void)h; return ESP_OK; }
static esp_err_t esp_timer_start_once(esp_timer_handle_t h, uint64_t us) { (void)h; (void)us; return ESP_OK; }
static esp_err_t nvs_flash_init(void) { return ESP_OK; }
static esp_err_t nvs_flash_erase(void) { CHECK(false); return ESP_FAIL; }
static esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *out)
{
    CHECK(!strcmp(name,"eebadge")); (void)mode; *out=1; return open_error;
}
static void nvs_close(nvs_handle_t h) { (void)h; }
static esp_err_t nvs_get_i32(nvs_handle_t h, const char *key, int32_t *out)
{
    (void)h;
    if(!strcmp(key,"brightness")) *out=stored_brightness;
    else if(!strcmp(key,"volume")) *out=stored_volume;
    else if(!strcmp(key,"interactions") && have_actions) *out=stored_actions;
    else if(!strcmp(key,"transport") && have_transport) *out=stored_transport;
    else if(!strcmp(key,"charge_screen") && have_charge_screen) *out=stored_charge_screen;
    else if(!strcmp(key,"lock_timeout") && have_lock_timeout) *out=stored_lock_timeout;
    else return ESP_ERR_NOT_FOUND;
    return ESP_OK;
}
static esp_err_t nvs_set_i32(nvs_handle_t h, const char *key, int32_t value)
{
    (void)h;
    if(set_error) return set_error;
    if(!strcmp(key,"brightness")) stored_brightness=value;
    else if(!strcmp(key,"volume")) stored_volume=value;
    else if(!strcmp(key,"interactions")) { stored_actions=value; have_actions=true; }
    else if(!strcmp(key,"transport")) { stored_transport=value; have_transport=true; }
    else if(!strcmp(key,"charge_screen")) { stored_charge_screen=value; have_charge_screen=true; }
    else if(!strcmp(key,"lock_timeout")) { stored_lock_timeout=value; have_lock_timeout=true; }
    else CHECK(false);
    return ESP_OK;
}
static esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *out, size_t *size)
{
    (void)h; CHECK(!strcmp(key,"language"));
    if(!have_stored) return ESP_ERR_NOT_FOUND;
    if(*size < strlen(stored)+1) return ESP_ERR_INVALID_ARG;
    strcpy(out,stored); *size=strlen(stored)+1; return ESP_OK;
}
static esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *value)
{
    (void)h; CHECK(!strcmp(key,"language"));
    if(set_error && !write_then_fail) return set_error;
    /* IDF 的 set_string 直接写入；commit 不是可回滚事务的边界。 */
    CHECK(strlen(value)<sizeof(stored)); strcpy(stored,value); have_stored=true;
    return set_error;
}
static esp_err_t nvs_commit(nvs_handle_t h)
{
    (void)h; commits++;
    if(commit_error) return commit_error;
    return ESP_OK;
}
static esp_err_t bsp_display_lock(unsigned timeout) { (void)timeout; return ESP_OK; }
static void bsp_display_unlock(void) {}
static esp_err_t brightness_error;
static int applied_brightness, boot_confirmations;
static esp_err_t bsp_display_brightness_set(int value) { if(!brightness_error) applied_brightness=value; return brightness_error; }
static esp_err_t bsp_audio_set_volume(int value) { (void)value; return ESP_OK; }
static esp_err_t svc_ota_mark_valid(void) { boot_confirmations++; return ESP_OK; }
static esp_err_t svc_time_init(void) { return ESP_OK; }
#include "settings_under_test.h"

static void reboot_service(void)
{
    /* 测试专属冷启动：保留假 NVS，但令真实 svc_init 重读持久化值。 */
    s_ready=false;
    CHECK(svc_init()==ESP_OK);
    CHECK(lock_depth==0);
}
int main(void)
{
    CHECK(svc_settings_lock_timeout_get()==120);
    CHECK(svc_settings_lock_timeout_set(30)==ESP_ERR_INVALID_STATE);
    reboot_service();
    const int durations[]={30,60,120,300};
    for(unsigned i=0;i<4;i++) {
        CHECK(svc_settings_lock_timeout_set(durations[i])==ESP_OK);
        reboot_service(); CHECK(svc_settings_lock_timeout_get()==durations[i]);
    }
    CHECK(svc_settings_lock_timeout_set(0)==ESP_ERR_INVALID_ARG);
    CHECK(svc_settings_lock_timeout_set(31)==ESP_ERR_INVALID_ARG);
    commit_error=ESP_FAIL;
    CHECK(svc_settings_lock_timeout_set(30)==ESP_FAIL);
    CHECK(svc_settings_lock_timeout_get()==300);
    commit_error=0;
    stored_lock_timeout=99; reboot_service();
    CHECK(svc_settings_lock_timeout_get()==120);
    CHECK(svc_settings_lock_timeout_set(30)==ESP_OK);
    CHECK(svc_settings_reset()==ESP_OK);
    reboot_service(); CHECK(svc_settings_lock_timeout_get()==120);
    CHECK(svc_init()==ESP_OK);
    CHECK(svc_settings_charge_screen_get());
    CHECK(svc_settings_charge_screen_set(false)==ESP_OK);
    reboot_service(); CHECK(!svc_settings_charge_screen_get());
    int charge_commits=commits;
    CHECK(svc_settings_charge_screen_set(false)==ESP_OK && commits==charge_commits);
    for(int failure=0;failure<3;failure++) {
        open_error=failure==0?ESP_FAIL:0; set_error=failure==1?ESP_FAIL:0; commit_error=failure==2?ESP_FAIL:0;
        CHECK(svc_settings_charge_screen_set(true)==ESP_FAIL);
        CHECK(!svc_settings_charge_screen_get());
    }
    open_error=set_error=commit_error=0;
    stored_charge_screen=99; reboot_service(); CHECK(svc_settings_charge_screen_get());
    CHECK(svc_settings_charge_screen_set(false)==ESP_OK);
    CHECK(svc_settings_reset()==ESP_OK && svc_settings_charge_screen_get());
    stored_brightness=37; stored_volume=64; reboot_service();

    CHECK(svc_settings_transfer_get()==SVC_TRANSFER_BLE);
    CHECK(svc_settings_transfer_set(SVC_TRANSFER_COUNT)==ESP_ERR_INVALID_ARG);
    CHECK(svc_settings_transfer_set((svc_transfer_channel_t)1)==ESP_ERR_INVALID_ARG);
    CHECK(svc_settings_transfer_set(SVC_TRANSFER_USB)==ESP_OK);
    reboot_service(); CHECK(svc_settings_transfer_get()==SVC_TRANSFER_USB);
    int transport_commits=commits;
    CHECK(svc_settings_transfer_set(SVC_TRANSFER_USB)==ESP_OK && commits==transport_commits);
    for(int failure=0;failure<3;failure++) {
        open_error=failure==0?ESP_FAIL:0; set_error=failure==1?ESP_FAIL:0; commit_error=failure==2?ESP_FAIL:0;
        CHECK(svc_settings_transfer_set(SVC_TRANSFER_BLE)==ESP_FAIL);
        CHECK(svc_settings_transfer_get()==SVC_TRANSFER_USB);
    }
    open_error=set_error=commit_error=0;
    stored_transport=99; reboot_service(); CHECK(svc_settings_transfer_get()==SVC_TRANSFER_BLE);
    stored_transport=1; reboot_service(); CHECK(svc_settings_transfer_get()==SVC_TRANSFER_BLE);
    CHECK(svc_settings_transfer_set(SVC_TRANSFER_USB)==ESP_OK);
    reboot_service(); CHECK(svc_settings_transfer_get()==SVC_TRANSFER_USB);
    ota_state=SVC_OTA_STATE_RECEIVING;
    CHECK(svc_settings_transfer_set(SVC_TRANSFER_BLE)==ESP_ERR_INVALID_STATE);
    CHECK(svc_settings_reset()==ESP_ERR_INVALID_STATE);
    ota_state=SVC_OTA_STATE_IDLE;
    CHECK(svc_settings_reset()==ESP_OK && svc_settings_transfer_get()==SVC_TRANSFER_BLE);
    stored_brightness=37; stored_volume=64; boot_confirmations=0; reboot_service();
    CHECK(applied_brightness==0 && boot_confirmations==0);
    int startup_commits=commits;
    CHECK(svc_settings_brightness_startup_apply(0)==ESP_OK && applied_brightness==0);
    CHECK(svc_settings_brightness_startup_apply(50)==ESP_OK && applied_brightness==18);
    CHECK(svc_settings_brightness_get()==37 && stored_brightness==37 && commits==startup_commits);
    brightness_error=ESP_FAIL;
    CHECK(svc_settings_brightness_startup_apply(100)==ESP_FAIL && boot_confirmations==0);
    brightness_error=ESP_OK;
    CHECK(svc_settings_brightness_startup_apply(100)==ESP_OK && applied_brightness==37 && boot_confirmations==1);
    CHECK(svc_settings_brightness_startup_apply(-1)==ESP_ERR_INVALID_ARG);
    CHECK(svc_settings_brightness_startup_apply(101)==ESP_ERR_INVALID_ARG);
    for(int i=0;i<SVC_GESTURE_COUNT;i++) CHECK(svc_settings_action_get(i)==i);
    CHECK(svc_settings_action_set(SVC_GESTURE_KEY_DOUBLE,SVC_ACTION_LOCK_SCREEN)==ESP_OK);
    CHECK(svc_settings_action_get(SVC_GESTURE_KEY_LONG)==SVC_ACTION_NONE); /* 未绑定的持久化 ID */
    reboot_service(); CHECK(svc_settings_action_get(SVC_GESTURE_KEY_DOUBLE)==SVC_ACTION_LOCK_SCREEN);
    CHECK(svc_settings_action_get(SVC_GESTURE_KEY_LONG)==SVC_ACTION_NONE);
    int action_commits=commits;
    CHECK(svc_settings_action_set(SVC_GESTURE_KEY_DOUBLE,SVC_ACTION_LOCK_SCREEN)==ESP_OK && commits==action_commits);
    CHECK(svc_settings_action_set(SVC_GESTURE_COUNT,SVC_ACTION_LOCK_SCREEN)==ESP_ERR_INVALID_ARG);
    CHECK(svc_settings_action_set(SVC_GESTURE_KEY_DOUBLE,SVC_ACTION_COUNT)==ESP_ERR_INVALID_ARG);
    open_error=ESP_FAIL;
    CHECK(svc_settings_action_set(SVC_GESTURE_KEY_LONG,SVC_ACTION_SHOW_GIF)==ESP_FAIL); open_error=0;
    set_error=ESP_FAIL;
    CHECK(svc_settings_action_set(SVC_GESTURE_KEY_LONG,SVC_ACTION_SHOW_GIF)==ESP_FAIL); set_error=0;
    commit_error=ESP_FAIL;
    CHECK(svc_settings_action_set(SVC_GESTURE_KEY_LONG,SVC_ACTION_SHOW_GIF)==ESP_FAIL); commit_error=0;
    CHECK(svc_settings_action_get(SVC_GESTURE_KEY_LONG)==SVC_ACTION_NONE);
    CHECK(svc_settings_action_get(SVC_GESTURE_HOME_HOLD)==SVC_ACTION_SHOW_GIF);
    stored_actions=0x040100; reboot_service();
    for(int i=0;i<SVC_GESTURE_COUNT;i++) CHECK(svc_settings_action_get(i)==i);
    CHECK(svc_settings_action_set(SVC_GESTURE_HOME_HOLD,SVC_ACTION_DELETE_IMAGE)==ESP_OK);
    CHECK(svc_settings_action_get(SVC_GESTURE_KEY_DOUBLE)==SVC_ACTION_NONE);
    reboot_service();
    CHECK(svc_settings_action_get(SVC_GESTURE_KEY_DOUBLE)==SVC_ACTION_NONE);
    CHECK(svc_settings_action_set(SVC_GESTURE_HOME_HOLD,SVC_ACTION_NONE)==ESP_OK);
    reboot_service();
    CHECK(svc_settings_action_get(SVC_GESTURE_HOME_HOLD)==SVC_ACTION_NONE);
    stored_actions=0x010101; reboot_service();
    CHECK(svc_settings_action_get(0)==SVC_ACTION_LOCK_SCREEN);
    CHECK(svc_settings_action_get(1)==SVC_ACTION_NONE && svc_settings_action_get(2)==SVC_ACTION_NONE);
    CHECK(!strcmp(svc_settings_language_get(),"en"));
    CHECK(svc_settings_brightness_get()==37 && svc_settings_volume_get()==64);
    CHECK(svc_settings_language_set("zh")==ESP_OK);
    CHECK(have_stored && !strcmp(stored,"zh"));
    reboot_service(); CHECK(!strcmp(svc_settings_language_get(),"zh"));
    CHECK(svc_settings_language_set("ja")==ESP_OK);
    reboot_service(); CHECK(!strcmp(svc_settings_language_get(),"ja"));
    CHECK(svc_settings_language_set("ko")==ESP_OK);
    reboot_service(); CHECK(!strcmp(svc_settings_language_get(),"ko"));
    CHECK(svc_settings_language_set("en")==ESP_OK);
    reboot_service(); CHECK(!strcmp(svc_settings_language_get(),"en"));
    int before=commits;
    CHECK(svc_settings_language_set("en")==ESP_OK && commits==before);
    CHECK(svc_settings_language_set(NULL)==ESP_ERR_INVALID_ARG);
    CHECK(svc_settings_language_set("unknown")==ESP_ERR_INVALID_ARG && commits==before);
    open_error=ESP_FAIL;
    CHECK(svc_settings_language_set("zh")==ESP_FAIL); open_error=0;
    set_error=ESP_FAIL;
    CHECK(svc_settings_language_set("zh")==ESP_FAIL); set_error=0;
    CHECK(!strcmp(svc_settings_language_get(),"en") && !strcmp(stored,"en"));
    commit_error=ESP_FAIL;
    CHECK(svc_settings_language_set("zh")==ESP_FAIL); commit_error=0;
    CHECK(!strcmp(svc_settings_language_get(),"en") && !strcmp(stored,"zh"));
    reboot_service(); CHECK(!strcmp(svc_settings_language_get(),"zh"));
    CHECK(svc_settings_language_set("en")==ESP_OK);
    set_error=ESP_ERR_NVS_REMOVE_FAILED; write_then_fail=true;
    CHECK(svc_settings_language_set("ja")==ESP_ERR_NVS_REMOVE_FAILED);
    CHECK(!strcmp(svc_settings_language_get(),"en") && !strcmp(stored,"ja"));
    set_error=0; write_then_fail=false;
    reboot_service(); CHECK(!strcmp(svc_settings_language_get(),"ja"));
    CHECK(lock_depth==0);
    CHECK(svc_settings_language_set("zh")==ESP_OK);
    reboot_service(); CHECK(!strcmp(svc_settings_language_get(),"zh"));
    strcpy(stored,"xx"); reboot_service(); CHECK(!strcmp(svc_settings_language_get(),"en"));
    strcpy(stored,"too-long-code"); reboot_service(); CHECK(!strcmp(svc_settings_language_get(),"en"));
    have_stored=false; reboot_service(); CHECK(!strcmp(svc_settings_language_get(),"en"));
    CHECK(stored_brightness==37 && stored_volume==64);
    CHECK(svc_settings_language_set("ko")==ESP_OK);
    open_error=ESP_FAIL;
    CHECK(svc_settings_reset()==ESP_FAIL); open_error=0;
    CHECK(svc_settings_brightness_get()==37 && svc_settings_volume_get()==64);
    CHECK(!strcmp(svc_settings_language_get(),"ko"));
    set_error=ESP_FAIL;
    CHECK(svc_settings_reset()==ESP_FAIL); set_error=0;
    CHECK(svc_settings_brightness_get()==37 && svc_settings_volume_get()==64);
    commit_error=ESP_FAIL;
    CHECK(svc_settings_reset()==ESP_FAIL); commit_error=0;
    CHECK(!strcmp(svc_settings_language_get(),"ko"));
    CHECK(svc_settings_brightness_set(20)==ESP_OK);
    CHECK(svc_settings_volume_set(10)==ESP_OK);
    CHECK(svc_settings_reset()==ESP_OK);
    persist_cb(NULL);
    reboot_service();
    CHECK(svc_settings_brightness_get()==100 && svc_settings_volume_get()==50);
    for(int i=0;i<SVC_GESTURE_COUNT;i++) CHECK(svc_settings_action_get(i)==i);
    CHECK(!strcmp(svc_settings_language_get(),"en"));
    for (int failure=0;failure<3;failure++) {
        open_error=failure==0?ESP_FAIL:0;
        set_error=failure==1?ESP_FAIL:0;
        commit_error=failure==2?ESP_FAIL:0;
        CHECK(svc_settings_actions_clear()==ESP_FAIL);
        for(int i=0;i<SVC_GESTURE_COUNT;i++) CHECK(svc_settings_action_get(i)==i);
    }
    open_error=set_error=commit_error=0;
    int before_clear=commits;
    CHECK(svc_settings_actions_clear()==ESP_OK && commits==before_clear+1);
    reboot_service();
    for(int i=0;i<SVC_GESTURE_COUNT;i++) CHECK(svc_settings_action_get(i)==SVC_ACTION_NONE);
    CHECK(svc_settings_brightness_get()==100 && svc_settings_volume_get()==50);
    CHECK(!strcmp(svc_settings_language_get(),"en"));
    before_clear=commits;
    CHECK(svc_settings_actions_clear()==ESP_OK && commits==before_clear);
    CHECK(svc_settings_language_set("ko")==ESP_OK);
    brightness_error=ESP_FAIL;
    CHECK(svc_settings_reset()==ESP_OK); /* 保存已成功，硬件暂时失败不能谎报整个恢复失败。 */
    CHECK(!strcmp(svc_settings_language_get(),"en") && !strcmp(stored,"en"));
    CHECK(svc_settings_brightness_get()==100 && svc_settings_volume_get()==50);
    brightness_error=ESP_OK;
    s_ready=false;
    CHECK(svc_settings_transfer_get()==SVC_TRANSFER_BLE);
    CHECK(svc_settings_transfer_set(SVC_TRANSFER_USB)==ESP_ERR_INVALID_STATE);
    CHECK(svc_settings_charge_screen_get());
    CHECK(svc_settings_charge_screen_set(false)==ESP_ERR_INVALID_STATE);
    CHECK(svc_settings_language_set("zh")==ESP_ERR_INVALID_STATE);
    CHECK(!strcmp(svc_settings_language_get(),"en"));
    CHECK(svc_settings_reset()==ESP_ERR_INVALID_STATE);
    CHECK(svc_settings_actions_clear()==ESP_ERR_INVALID_STATE);
    puts("PASS transport and four languages: defaults, NVS failures, receiving guard and cold-start readback");
    return 0;
}
