#include "svc_apps_device.h"
#include "tinyrt_port_network.h"
#include <string.h>
int32_t tinyrt_port_https_get(const char *url, uint32_t len) {(void)url; (void)len; return -2;}
int32_t tinyrt_port_https_read(void *dst, uint32_t cap) {(void)dst; (void)cap; return -1;}
void tinyrt_port_https_cancel(void) {}
void tinyrt_port_wifi_reset(void) {}
int32_t tinyrt_port_wifi_status(void) { return 0; }
int32_t tinyrt_port_wifi_configure(const char *s, uint32_t n, const char *p, uint32_t m)
{ (void)s; (void)n; (void)p; (void)m; return 0; }
int32_t tinyrt_port_http_request(uint32_t m, const char *u, uint32_t n, const char *h, uint32_t hn,
                                 const void *b, uint32_t bn, uint32_t t, uint32_t i)
{ (void)m; (void)u; (void)n; (void)h; (void)hn; (void)b; (void)bn; (void)t; (void)i; return -2; }
int32_t tinyrt_port_http_write(int32_t h, const void *d, uint32_t n) { (void)h; (void)d; (void)n; return -1; }
int32_t tinyrt_port_http_status(int32_t h) { (void)h; return -1; }
int32_t tinyrt_port_http_read(int32_t h, void *d, uint32_t c) { (void)h; (void)d; (void)c; return -1; }
int32_t tinyrt_port_http_header(int32_t h, const char *n, uint32_t nl, void *d, uint32_t c)
{ (void)h; (void)n; (void)nl; (void)d; (void)c; return -1; }
void tinyrt_port_http_close(int32_t h) { (void)h; }
int32_t tinyrt_port_ws_open(const char *u, uint32_t n, const char *h, uint32_t hn, uint32_t t)
{ (void)u; (void)n; (void)h; (void)hn; (void)t; return -2; }
int32_t tinyrt_port_ws_state(int32_t h) { (void)h; return 0; }
int32_t tinyrt_port_ws_send(int32_t h, uint32_t t, const void *d, uint32_t n) { (void)h; (void)t; (void)d; (void)n; return -1; }
int32_t tinyrt_port_ws_recv(int32_t h, void *d, uint32_t c, uint32_t *t) { (void)h; (void)d; (void)c; (void)t; return -1; }
void tinyrt_port_ws_close(int32_t h) { (void)h; }
int32_t tinyrt_port_sock_open(uint32_t t, const char *h, uint32_t n, uint32_t p, uint32_t ms)
{ (void)t; (void)h; (void)n; (void)p; (void)ms; return -2; }
int32_t tinyrt_port_sock_state(int32_t h) { (void)h; return 0; }
int32_t tinyrt_port_sock_send(int32_t h, const void *d, uint32_t n) { (void)h; (void)d; (void)n; return -1; }
int32_t tinyrt_port_sock_recv(int32_t h, void *d, uint32_t c) { (void)h; (void)d; (void)c; return -1; }
void tinyrt_port_sock_close(int32_t h) { (void)h; }
int32_t tinyrt_port_wifi_mac(uint8_t mac[6]) { (void)mac; return -2; }
static char peer_app[33];
static uint32_t peer_opened;
void tinyrt_port_peer_set_app(const char *id, size_t n) { memcpy(peer_app, id, n); peer_app[n] = 0; }
int32_t tinyrt_port_peer_open(uint32_t c, uint32_t f) { (void)c; (void)f; ++peer_opened; return 0; }
int32_t tinyrt_port_peer_send(uint32_t p, const void *d, uint32_t n) { (void)p; (void)d; (void)n; return -2; }
int32_t tinyrt_port_peer_recv(uint32_t *p, int32_t *r, void *d, uint32_t c) { (void)p; (void)r; (void)d; (void)c; return -3; }
int32_t tinyrt_port_peer_pair(uint32_t p, uint32_t c) { (void)p; (void)c; return -2; }
void tinyrt_port_peer_close(void) { peer_opened = 0; }
#include "svc_apps.h"
#include "svc_apps_imu.h"
#include "svc_apps_audio.h"
#include "svc_apps_mic_internal.h"
int32_t svc_apps_mic_close(void) { return 0; }
int32_t svc_apps_mic_open(uint32_t r,uint32_t f) { (void)r;(void)f;return -2; }
int32_t svc_apps_mic_read(void *d,uint32_t n) { (void)d;(void)n;return -2; }
int32_t svc_apps_mic_features(void *d,uint32_t n) { (void)d;(void)n;return -2; }
int32_t svc_apps_mic_gain(int32_t db) { (void)db;return -2; }
#include "svc_accessory.h"
#include "svc_accessory_text.h"
#include "svc_link.h"
#include "svc_link_protocol.h"
#include "svc_apps_text.h"
int32_t svc_link_open(uint32_t flags) { (void)flags; return -2; }
int32_t svc_link_status(void) { return 0; }
void svc_link_close(void) {}
static unsigned wireless_focus_calls;
static bool wireless_auto_open;
static uint8_t wireless_focus_flags;
int svc_accessory_set_prompt(const acc_prompt_t *prompt) { (void)prompt; return 0; }
int svc_link_set_prompt(const acc_prompt_t *prompt) { (void)prompt; return 0; }
int svc_accessory_focus(const acc_focus_meta_t *m, const uint8_t *t, uint16_t n, int16_t c) { (void)m; (void)t; (void)n; (void)c; return -2; }
void svc_accessory_text_set(uint16_t r, const uint8_t *t, uint16_t n, int16_t c) { (void)r; (void)t; (void)n; (void)c; }
void svc_accessory_blur(uint16_t r) { (void)r; }
int32_t svc_link_focus(const acc_focus_meta_t *m, const uint8_t *t, uint16_t n, int16_t c, bool auto_open)
{ (void)t; (void)n; (void)c; ++wireless_focus_calls; wireless_focus_flags=m->flags; wireless_auto_open=auto_open; return -2; }
void svc_link_text_set(uint16_t r, const uint8_t *t, uint16_t n, int16_t c) { (void)r; (void)t; (void)n; (void)c; }
void svc_link_blur(uint16_t r) { (void)r; }
/* Type-C 编辑端：0 已握手并协商 FOCUS，-2 不在线。 */
static int usb_focus_result = -2, usb_focus_calls, usb_blur_calls, usb_set_calls;
int svc_usb_input_set_prompt(const acc_prompt_t *prompt) { (void)prompt; return 0; }
int svc_usb_input_focus(const acc_focus_meta_t *m, const uint8_t *t, uint16_t n, int16_t c)
{ (void)m; (void)t; (void)n; (void)c; ++usb_focus_calls; return usb_focus_result; }
void svc_usb_input_text_set(uint16_t r, const uint8_t *t, uint16_t n, int16_t c) { (void)r; (void)t; (void)n; (void)c; ++usb_set_calls; }
void svc_usb_input_blur(uint16_t r) { (void)r; ++usb_blur_calls; }
#include "svc_power.h"
#include "svc_settings.h"
#include "svc_time.h"
#include "app_bridge.h"
#include "esp_timer.h"
#include <assert.h>

static int64_t monotonic_us;
static struct tm local;
static bool valid, low_power;
static int offset_minutes, panel_brightness, brightness_writes;
static esp_err_t time_status, battery_status, brightness_status;
static app_battery_t battery;

int64_t esp_timer_get_time(void) { return monotonic_us; }
esp_err_t svc_time_get(struct tm *out) { *out=local; return time_status; }
bool svc_time_is_valid(void) { return valid; }
int svc_time_utc_offset_minutes(void) { return offset_minutes; }
esp_err_t app_snapshot_battery_get(app_battery_t *out) { *out=battery; return battery_status; }
bool svc_power_low_power_get(void) { return low_power; }
int svc_power_battery_warn_percent_get(void) { return 10; }
int svc_settings_brightness_get(void) { return 5; }
const char *svc_settings_language_get(void) { return "en"; }
int svc_settings_volume_get(void) { return 50; }
esp_err_t svc_settings_brightness_transient(int percent) {
    if (brightness_status!=ESP_OK) return brightness_status;
    panel_brightness=percent;
    ++brightness_writes;
    return ESP_OK;
}

int32_t tinyrt_port_opus_enc_open(uint32_t ms, uint32_t rate, uint32_t complexity) {
    (void)ms; (void)rate; (void)complexity; return -2;
}
int32_t tinyrt_port_opus_encode(const void *pcm, uint32_t n, void *packet, uint32_t cap) {
    (void)pcm; (void)n; (void)packet; (void)cap; return -2;
}
int32_t tinyrt_port_opus_enc_close(void) { return 0; }
int32_t tinyrt_port_opus_dec_open(void) { return -2; }
int32_t tinyrt_port_opus_decode(const void *packet, uint32_t n, void *pcm, uint32_t cap) {
    (void)packet; (void)n; (void)pcm; (void)cap; return -2;
}
int32_t tinyrt_port_opus_dec_close(void) { return 0; }

/* Other members of the registered table are exercised by their own tests. */
int32_t svc_apps_imu_config(uint32_t hz,uint32_t mask) { (void)hz;(void)mask;return -2; }
int32_t svc_apps_imu_read(int32_t out[7]) { (void)out;return -2; }
void svc_apps_imu_reset(void) {}
int32_t svc_apps_audio_write(const void *src,uint32_t n) { (void)src;(void)n;return -2; }
int32_t svc_apps_audio_tone(uint32_t hz,uint32_t ms) { (void)hz;(void)ms;return -2; }
int32_t svc_apps_audio_queue_free(void) { return -2; }
int32_t svc_apps_haptic_pattern(const uint16_t *steps,uint32_t n) { (void)steps;(void)n;return -2; }
int32_t svc_accessory_guest_send(uint32_t type,const void *src,uint32_t n) { (void)type;(void)src;(void)n;return -2; }
int32_t svc_accessory_guest_read(void *dst,uint32_t n) { (void)dst;(void)n;return -2; }

static void test_time(void) {
    int32_t out[9]={0};
    local=(struct tm){.tm_year=126,.tm_mon=10,.tm_mday=10,.tm_wday=2,.tm_yday=313,
                      .tm_hour=23,.tm_min=59,.tm_sec=59};
    offset_minutes=330;
    assert(svc_apps_device_api.time_local(out)==-2 && out[8]==0);
    assert(!svc_apps_minute_changed());
    valid=true;
    assert(svc_apps_device_api.time_local(out)==0 && out[0]==2026 && out[1]==11 &&
           out[2]==10 && out[3]==23 && out[4]==59 && out[5]==59 && out[6]==2 &&
           out[7]==330 && out[8]==1);
    monotonic_us+=200000;
    assert(!svc_apps_minute_changed());
    local.tm_yday++;local.tm_hour=0;local.tm_min=0;
    assert(!svc_apps_minute_changed());
    monotonic_us+=200000;
    assert(svc_apps_minute_changed());
    monotonic_us+=200000;
    assert(!svc_apps_minute_changed());
    valid=false;monotonic_us+=200000;
    assert(!svc_apps_minute_changed());
    valid=true;local.tm_min=15;monotonic_us+=200000;
    assert(!svc_apps_minute_changed());
    time_status=ESP_FAIL;
    assert(svc_apps_device_api.time_local(out)==-2 && out[8]==0);
}

static void test_battery(void) {
    int32_t out[4]={0};
    monotonic_us=16000000;
    battery=(app_battery_t){.percent=83,.millivolts=4140,.charging=true,.timestamp_ms=1000};
    assert(svc_apps_device_api.battery_info(out)==0 && out[0]==83 && out[1]==1 &&
           out[2]==0 && out[3]==4140);
    monotonic_us+=1000;
    assert(svc_apps_device_api.battery_info(out)==-2);
    battery.timestamp_ms=16001;battery.percent=-1;
    assert(svc_apps_device_api.battery_info(out)==-2);
    battery.percent=100;battery_status=ESP_FAIL;
    assert(svc_apps_device_api.battery_info(out)==-2);
}

static void test_screen(void) {
    assert(svc_apps_device_api.display_brightness(55)==0 && brightness_writes==0);
    svc_apps_brightness_poll();
    assert(panel_brightness==55);
    assert(svc_apps_device_api.display_brightness(55)==0 && brightness_writes==1);
    low_power=true;
    assert(svc_apps_device_api.display_brightness(75)==-2 && panel_brightness==55);
    low_power=false;
    assert(svc_apps_device_api.screen_keep_on(1)==0);
    assert(!svc_apps_screen_idle_allowed(60,false));
    assert(svc_apps_screen_idle_allowed(10,false));
    assert(!svc_apps_screen_idle_allowed(5,true));
    assert(svc_apps_device_api.screen_keep_on(0)==0 && svc_apps_screen_idle_allowed(60,false));
    brightness_status=ESP_FAIL;
    svc_apps_device_reset();
    svc_apps_brightness_poll();
    assert(panel_brightness==55);
    brightness_status=ESP_OK;
    svc_apps_brightness_poll();
    assert(panel_brightness==5 && brightness_writes==2);
    assert(!svc_apps_screen_idle_allowed(60,false));
}

int main(void) {
    test_time(); test_battery(); test_screen();
    svc_apps_text_session(true);
    /* 没有 USB 编辑端时自动打开 BLE 窗口。 */
    assert(svc_apps_device_api.text_focus(0, 32, NULL, 0, NULL, 0, -1) == -2);
    assert(wireless_focus_calls == 1 && wireless_auto_open);
    svc_apps_device_api.text_blur();
    assert(svc_apps_device_api.text_focus(ACC_FOCUS_SECRET, 32, "key", 3, NULL, 0, -1) == -2);
    assert(wireless_focus_calls == 2 && wireless_auto_open && wireless_focus_flags == ACC_FOCUS_SECRET);
    svc_apps_device_api.text_blur();
    /* 焦点、改值与退出同样镜像到 Type-C 会话。 */
    assert(usb_focus_calls == 2 && usb_blur_calls == 2);
    usb_focus_result = 0;
    assert(svc_apps_device_api.text_focus(0, 32, NULL, 0, NULL, 0, -1) == 0 && usb_focus_calls == 3);
    assert(wireless_focus_calls == 3 && !wireless_auto_open);
    assert(svc_apps_device_api.text_set("ab", 2, -1) == 0 && usb_set_calls == 1);
    svc_apps_device_api.text_blur();
    assert(usb_blur_calls == 3);
    /* Level 13：会话登记 app_id，直连回调接到 ESP-NOW 端口。 */
    tinyrt_package_id_t id = {0};
    memcpy(id.app_id, "rune-raid", 9);
    svc_apps_device_set_app(&id);
    assert(!strcmp(peer_app, "rune-raid"));
    assert(svc_apps_device_api.peer_send && svc_apps_device_api.peer_recv && svc_apps_device_api.peer_pair);
    assert(svc_apps_device_api.peer_open(0, 0) == 0 && peer_opened == 1);
    svc_apps_device_api.peer_close();
    assert(peer_opened == 0);
    return 0;
}
int32_t svc_apps_guest_exit(void) { return -1; }
