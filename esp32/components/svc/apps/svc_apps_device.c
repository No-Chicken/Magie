#include "svc_apps_device.h"
#include "svc_apps_imu.h"
#include "tinyrt_port_network.h"
#include "tinyrt_port_opus.h"
#include "svc_apps_audio.h"
#include "svc_apps_mic_internal.h"
#include "svc_apps_state.h"
#include "svc_accessory.h"
#include "svc_accessory_text.h"
#include "svc_apps_text.h"
#include "svc_link.h"
#include "svc_link_protocol.h"
#include "svc_usb_input.h"
#include "svc_apps.h"
#include "svc_settings.h"
#include "svc_time.h"
#include "svc_power.h"
#include "app_bridge.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <string.h>

/* Guest owner publishes the newest request; only the UI task writes the panel. */
static int s_brightness;
static atomic_int s_pending_brightness;
enum { RESTORE_BRIGHTNESS = -1 };
static atomic_int s_keep_on;
static bool s_minute_seen;
static int64_t s_minute, s_next_check;
static const app_font_t *s_font;

static int32_t local_time(int32_t out[9])
{
    struct tm now={0};
    out[8]=0;
    if(svc_time_get(&now)!=ESP_OK) return -2;
    out[0]=now.tm_year+1900;out[1]=now.tm_mon+1;out[2]=now.tm_mday;
    out[3]=now.tm_hour;out[4]=now.tm_min;out[5]=now.tm_sec;
    out[6]=now.tm_wday;out[7]=svc_time_utc_offset_minutes();out[8]=svc_time_is_valid();
    return out[8]?0:-2;
}

static int32_t battery(int32_t out[4])
{
    app_battery_t sample;
    if(app_snapshot_battery_get(&sample)!=ESP_OK || sample.percent<0 ||
       (uint32_t)(esp_timer_get_time()/1000)-sample.timestamp_ms>15000u) return -2;
    out[0]=sample.percent;out[1]=sample.charging;out[2]=sample.full;out[3]=sample.millivolts;
    return 0;
}

static void sys_state(uint32_t out[3])
{
    const char *language = svc_settings_language_get();
    if (!language) language = "en";
    out[0] = strcmp(language, "zh") == 0 ? 1u :
             strcmp(language, "ja") == 0 ? 2u : strcmp(language, "ko") == 0 ? 3u : 0u;
    out[1] = (uint32_t)svc_settings_volume_get();
    int32_t sample[4];
    out[2] = battery(sample) == 0 && sample[1] ? 1u : 0u;
}

static int32_t text_measure(const char *text, uint32_t length, uint32_t font_px,
                            uint32_t max_w, int32_t out[3])
{
    return app_font_measure(s_font, text, length, font_px, max_w, out);
}

void svc_apps_device_set_font(const app_font_t *font)
{
    s_font = font;
}

void svc_apps_device_set_app(const tinyrt_package_id_t *id)
{
    tinyrt_port_peer_set_app(id->app_id, strnlen(id->app_id, sizeof(id->app_id)));
}

static int32_t brightness(int32_t percent)
{
    if(svc_power_low_power_get()) return -2;
    if (s_brightness != percent) {
        s_brightness = percent;
        atomic_store(&s_pending_brightness, percent);
    }
    return 0;
}

void svc_apps_brightness_poll(void)
{
    int requested = atomic_exchange(&s_pending_brightness, 0);
    if (!requested) return;
    int level = requested == RESTORE_BRIGHTNESS ? svc_settings_brightness_get() : requested;
    if (svc_settings_brightness_transient(level) != ESP_OK) {
        int idle = 0;
        atomic_compare_exchange_strong(&s_pending_brightness, &idle, requested);
    }
}

static int32_t keep_on(int32_t on)
{
    atomic_store(&s_keep_on,on?1:-1);
    return 0;
}

bool svc_apps_screen_idle_allowed(int battery_pct,bool powered)
{
    int requested=atomic_load(&s_keep_on);
    return requested<0 || (requested>0 && !powered && battery_pct>=0 &&
                           battery_pct<=svc_power_battery_warn_percent_get());
}

bool svc_apps_minute_changed(void)
{
    int64_t monotonic=esp_timer_get_time();
    if(monotonic<s_next_check) return false;
    s_next_check=monotonic+200000;
    struct tm local={0};
    if(!svc_time_is_valid() || svc_time_get(&local)!=ESP_OK) {s_minute_seen=false;return false;}
    int64_t minute=(((int64_t)local.tm_year*366+local.tm_yday)*24+local.tm_hour)*60+local.tm_min;
    bool changed=s_minute_seen && minute!=s_minute;
    s_minute=minute;s_minute_seen=true;
    return changed;
}

void svc_apps_device_reset(void)
{
    s_font = NULL;
    svc_apps_imu_reset();
    if (s_brightness) {
        s_brightness = 0;
        atomic_store(&s_pending_brightness, RESTORE_BRIGHTNESS);
    }
    atomic_store(&s_keep_on,0);
    s_minute_seen=false;s_next_check=0;
}

int32_t svc_apps_text_prompt(uint32_t field, uint32_t flags, uint32_t max,
                             const char *label, uint32_t length)
{
    if (field >= ACC_TEXT_FIELDS || flags > ACC_PROMPT_SECRET || max > ACC_TEXT_MAX ||
        length > ACC_PROMPT_LABEL_MAX || (length && !label)) return -1;
    acc_prompt_t prompt = {.field=field, .flags=flags, .max=max, .label_len=length};
    if (length) memcpy(prompt.label, label, length);
    int wired = svc_accessory_set_prompt(&prompt);
    int usb = svc_usb_input_set_prompt(&prompt);
    int wireless = svc_link_set_prompt(&prompt);
    if (wired == -1 || usb == -1 || wireless == -1) return -1;
    return wired == 0 || usb == 0 || wireless == 0 ? 0 : -2;
}

/* Level 9 焦点：状态在 svc_apps_text，内容镜像到 pogo、USB 与 BLE 三个会话。 */
static int32_t text_focus(uint32_t flags, uint32_t max, const char *hint, uint32_t hint_len,
                          const char *text, uint32_t len, int32_t caret)
{
    uint16_t rev;
    if (hint_len > ACC_FOCUS_HINT_MAX || svc_apps_text_focus_state(flags, max, text, len, caret, &rev)) return -1;
    acc_focus_meta_t meta = {.rev = rev, .max = (uint16_t)max, .state = 1, .flags = (uint8_t)flags,
                             .hint_len = (uint8_t)hint_len};
    if (hint_len) memcpy(meta.hint, hint, hint_len);
    int16_t at = (int16_t)(caret < 0 ? -1 : caret);
    int wired = svc_accessory_focus(&meta, (const uint8_t *)text, (uint16_t)len, at);
    int usb = svc_usb_input_focus(&meta, (const uint8_t *)text, (uint16_t)len, at);
    /* 数据线上已有 ACC 编辑端时不再自动打开 BLE 窗口。 */
    int32_t wireless = svc_link_focus(&meta, (const uint8_t *)text, (uint16_t)len, at, usb != 0);
    return wired == 0 || usb == 0 || wireless == 0 ? 0 : -2;
}

static int32_t text_blur(void)
{
    int32_t rev = svc_apps_text_blur_state();
    if (rev < 0) return 0;
    svc_accessory_blur((uint16_t)rev);
    svc_usb_input_blur((uint16_t)rev);
    svc_link_blur((uint16_t)rev);
    return 0;
}

static int32_t text_set(const char *text, uint32_t len, int32_t caret)
{
    uint16_t rev;
    int32_t result = svc_apps_text_set_state(text, len, caret, &rev);
    if (result) return result;
    int16_t at = (int16_t)(caret < 0 ? -1 : caret);
    svc_accessory_text_set(rev, (const uint8_t *)text, (uint16_t)len, at);
    svc_usb_input_text_set(rev, (const uint8_t *)text, (uint16_t)len, at);
    svc_link_text_set(rev, (const uint8_t *)text, (uint16_t)len, at);
    return 0;
}

static int32_t close_link(void)
{
    svc_link_close();
    return 0;
}

const tinyrt_device_api_t svc_apps_device_api={
    .mic_open=svc_apps_mic_open,.mic_close=svc_apps_mic_close,.mic_read=svc_apps_mic_read,
    .mic_features=svc_apps_mic_features,.mic_gain=svc_apps_mic_gain,
    .imu_config=svc_apps_imu_config,.imu_read=svc_apps_imu_read,.time_local=local_time,
    .audio_write=svc_apps_audio_write,.audio_tone=svc_apps_audio_tone,.audio_queue_free=svc_apps_audio_queue_free,
    .haptic_pattern=svc_apps_haptic_pattern,.acc_send=svc_accessory_guest_send,.acc_read=svc_accessory_guest_read,
    .battery_info=battery,.display_brightness=brightness,.screen_keep_on=keep_on,
    .wifi_configure=tinyrt_port_wifi_configure,.wifi_status=tinyrt_port_wifi_status,
    .wifi_reset=tinyrt_port_wifi_reset,
    .link_open=svc_link_open,.link_status=svc_link_status,.link_close=close_link,
    .text_prompt=svc_apps_text_prompt,.text_read=svc_apps_text_read,
    .text_focus=text_focus,.text_blur=text_blur,.text_set=text_set,.text_value=svc_apps_text_value,
    .https_get=tinyrt_port_https_get,.https_read=tinyrt_port_https_read,.https_cancel=tinyrt_port_https_cancel,
    .http_request=tinyrt_port_http_request,.http_write=tinyrt_port_http_write,.http_status=tinyrt_port_http_status,
    .http_read=tinyrt_port_http_read,.http_header=tinyrt_port_http_header,.http_close=tinyrt_port_http_close,
    .ws_open=tinyrt_port_ws_open,.ws_state=tinyrt_port_ws_state,.ws_send=tinyrt_port_ws_send,
    .ws_recv=tinyrt_port_ws_recv,.ws_close=tinyrt_port_ws_close,
    .sock_open=tinyrt_port_sock_open,.sock_state=tinyrt_port_sock_state,.sock_send=tinyrt_port_sock_send,
    .sock_recv=tinyrt_port_sock_recv,.sock_close=tinyrt_port_sock_close,.wifi_mac=tinyrt_port_wifi_mac,
    .opus_enc_open=tinyrt_port_opus_enc_open,.opus_encode=tinyrt_port_opus_encode,
    .opus_enc_close=tinyrt_port_opus_enc_close,.opus_dec_open=tinyrt_port_opus_dec_open,
    .opus_decode=tinyrt_port_opus_decode,.opus_dec_close=tinyrt_port_opus_dec_close,
    .text_measure=text_measure,.sys_state=sys_state,.app_exit=svc_apps_guest_exit,
    .peer_open=tinyrt_port_peer_open,.peer_send=tinyrt_port_peer_send,.peer_recv=tinyrt_port_peer_recv,
    .peer_pair=tinyrt_port_peer_pair,.peer_close=tinyrt_port_peer_close,
};
