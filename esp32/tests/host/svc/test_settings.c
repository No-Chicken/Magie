/* 原样链接生产设置服务，替身只替代平台依赖。 */
#include "svc_settings.h"
#include "svc_settings_internal.h"
#include "fake_settings.h"
#include "nvs.h"
#include <string.h>
static void reboot_service(void)
{
    /* 测试专属冷启动：保留假 NVS，但令真实 svc_init 重读持久化值。 */
    svc_settings_ready=false;
    CHECK(svc_init()==ESP_OK);
    CHECK(lock_depth==0);
}
static void test_wallpaper_index(void)
{
    CHECK(svc_settings_wallpaper_index_get() == 0);
    int before = commits;
    CHECK(svc_settings_wallpaper_index_set(257) == ESP_OK && commits == before + 1);
    reboot_service();
    CHECK(svc_settings_wallpaper_index_get() == 257);
    before = commits;
    CHECK(svc_settings_wallpaper_index_set(257) == ESP_OK && commits == before);
    commit_error = ESP_FAIL;
    CHECK(svc_settings_wallpaper_index_set(2) == ESP_FAIL);
    CHECK(svc_settings_wallpaper_index_get() == 257);
    commit_error = ESP_OK;
    CHECK(svc_settings_wallpaper_index_set(2) == ESP_OK);
    CHECK(svc_settings_reset() == ESP_OK);
    reboot_service();
    CHECK(svc_settings_wallpaper_index_get() == 2);
    stored_wallpaper_index = -1;
    reboot_service();
    CHECK(svc_settings_wallpaper_index_get() == 0);
    stored_wallpaper_index = UINT16_MAX + 1;
    reboot_service();
    CHECK(svc_settings_wallpaper_index_get() == 0);
}
static void test_screen_off(void)
{
    CHECK(!svc_settings_screen_off_get());
    CHECK(svc_settings_screen_off_set(true)==ESP_OK);
    reboot_service(); CHECK(svc_settings_screen_off_get() && !svc_settings_charge_screen_get());
    int before=commits;
    CHECK(svc_settings_screen_off_set(true)==ESP_OK && before==commits);
    for (int failure=0;failure<3;failure++) {
        open_error=failure==0?ESP_FAIL:0;
        set_error=failure==1?ESP_FAIL:0;
        commit_error=failure==2?ESP_FAIL:0;
        CHECK(svc_settings_screen_off_set(false)==ESP_FAIL && svc_settings_screen_off_get());
    }
    open_error=set_error=commit_error=0;
    CHECK(svc_settings_reset()==ESP_OK);
    reboot_service(); CHECK(!svc_settings_screen_off_get());
    stored_screen_off=-1; reboot_service(); CHECK(!svc_settings_screen_off_get());
}

int main(void)
{
    fake_settings_reset();
    CHECK(svc_settings_lock_timeout_get()==120);
    CHECK(svc_settings_lock_timeout_set(30)==ESP_ERR_INVALID_STATE);
    CHECK(svc_settings_screen_off_set(true)==ESP_ERR_INVALID_STATE);
    reboot_service();
    test_screen_off();
    const int durations[]={30,60,120,0,300};
    for(unsigned i=0;i<5;i++) {
        CHECK(svc_settings_lock_timeout_set(durations[i])==ESP_OK);
        reboot_service(); CHECK(svc_settings_lock_timeout_get()==durations[i]);
    }
    CHECK(svc_settings_lock_timeout_set(-1)==ESP_ERR_INVALID_ARG);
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
    CHECK(!svc_settings_charge_screen_get());
    CHECK(svc_settings_charge_screen_set(true)==ESP_OK);
    reboot_service(); CHECK(svc_settings_charge_screen_get());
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
    stored_charge_screen=99; reboot_service(); CHECK(!svc_settings_charge_screen_get());
    CHECK(svc_settings_charge_screen_set(false)==ESP_OK);
    CHECK(svc_settings_reset()==ESP_OK && !svc_settings_charge_screen_get());
    stored_brightness=37; stored_volume=64; reboot_service();

    /* 历史介质偏好不再读取或写入；恢复出厂仍需拒绝正在传输。 */
    stored_transport=2;reboot_service();
    ota_state=SVC_OTA_STATE_RECEIVING;
    CHECK(svc_settings_reset()==ESP_ERR_INVALID_STATE);
    ota_state=SVC_OTA_STATE_IDLE;CHECK(svc_settings_reset()==ESP_OK);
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
    fake_settings_fire_timer();
    reboot_service();
    CHECK(svc_settings_brightness_get()==25 && svc_settings_volume_get()==50);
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
    CHECK(svc_settings_brightness_get()==25 && svc_settings_volume_get()==50);
    CHECK(!strcmp(svc_settings_language_get(),"en"));
    before_clear=commits;
    CHECK(svc_settings_actions_clear()==ESP_OK && commits==before_clear);
    CHECK(svc_settings_language_set("ko")==ESP_OK);
    brightness_error=ESP_FAIL;
    CHECK(svc_settings_reset()==ESP_OK); /* 保存已成功，硬件暂时失败不能谎报整个恢复失败。 */
    CHECK(!strcmp(svc_settings_language_get(),"en") && !strcmp(stored,"en"));
    CHECK(svc_settings_brightness_get()==25 && svc_settings_volume_get()==50);
    brightness_error=ESP_OK;
    test_wallpaper_index();
    svc_settings_ready=false;
    CHECK(!svc_settings_charge_screen_get());
    CHECK(svc_settings_charge_screen_set(false)==ESP_ERR_INVALID_STATE);
    CHECK(svc_settings_language_set("zh")==ESP_ERR_INVALID_STATE);
    CHECK(!strcmp(svc_settings_language_get(),"en"));
    CHECK(svc_settings_reset()==ESP_ERR_INVALID_STATE);
    CHECK(svc_settings_actions_clear()==ESP_ERR_INVALID_STATE);
    puts("PASS transport and four languages: defaults, NVS failures, receiving guard and cold-start readback");
    return 0;
}
