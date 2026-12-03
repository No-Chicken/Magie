/*
 * EEDB USB 调试桥（仅开发固件）：让电脑点屏幕、按键、注入手柄与姿态、截屏、读控件树、
 * 启停应用。协议与安全规则见 tools/docs/EEDB.md。
 *
 * 一个任务独占 USB 读取：按外层帧头分派给 EEOT（OTA 接收窗口打开时才处理）或 EEDB，
 * 所以安装窗口期间调试命令照常可用。请求一律定长校验；没有内存、NVS、密钥或 Flash 写入类命令。
 * 需要 LVGL 的操作经 app_debug 交给 ui 层执行。
 */
#include "sdkconfig.h"
#if CONFIG_MAGIE_EEDB
#include "svc_eedb.h"
#include "../svc_eedb_frame.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_bridge.h"
#include "app_debug.h"
#ifdef MAGIE_BLE_HIL
#include "ble_hil_identity.h"
#include "ble_ota.h"
#endif
#include "bsp_button.h"
#include "bsp_display.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "svc_accessory.h"
#include "svc_apps.h"
#include "svc_apps_text.h"
#include "svc_mic_record.h"
#include "svc_crashlog.h"
#include "esp_mac.h"
#include "svc_ota_transport.h"

static const char *TAG = "eedb";

#define RATE_PER_SECOND 50
#define IDLE_RELEASE_US 2000000
#define CAPTURE_TTL_US  5000000
#define GESTURE_STEP_MS 20      /* 不快于 LVGL indev 读取周期，队列不会积压 */
#define KEY_TAP_MS      100
#define KEY_GAP_MS      100
#define KEY_LONG_MS     1300    /* 长于 app_button 的 1000 ms 长按阈值 */

static int32_t s_width, s_height;
static svc_eedb_rx_t s_rx;
typedef struct {
    uint8_t tx[SVC_EEDB_FRAME_MAX];
    char text[SVC_EEDB_DATA_MAX];
} reply_buffers_t;
static reply_buffers_t *s_buffers;
static uint16_t *s_capture;
static uint32_t s_capture_size;
static int64_t s_capture_used_us, s_last_frame_us, s_rate_window_us;
static int64_t s_mic_used_us;
static unsigned s_rate_count;
/* 注入后仍处于按住 / 覆盖状态的输入，链路空闲时统一松开。 */
static bool s_touch_down, s_key_down[BSP_BUTTON_COUNT], s_pad_on, s_motion_on;

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static int16_t geti16(const uint8_t *p) { return (int16_t)get16(p); }
static uint32_t get32(const uint8_t *p) { return get16(p) | (uint32_t)get16(p + 2) << 16; }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }
static void sleep_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) ? pdMS_TO_TICKS(ms) : 1); }

static void reply(const svc_eedb_req_t *req, uint16_t status, const void *data, size_t length)
{
    uint8_t short_frame[SVC_EEDB_FRAME_MAX - SVC_EEDB_DATA_MAX];
    uint8_t *tx = s_buffers ? s_buffers->tx : short_frame;
    size_t capacity = s_buffers ? sizeof(s_buffers->tx) : sizeof(short_frame);
    size_t n = svc_eedb_encode(req->type, req->seq, status, data, length, tx, capacity);
    if (!n) n = svc_eedb_encode(req->type, req->seq, SVC_EEDB_FAILED, NULL, 0, tx, capacity);
    /* 驱动整块入队；日志是另外的写入，不会插进帧中间。 */
    size_t sent = 0;
    int64_t deadline = esp_timer_get_time() + 1000000;
    while (sent < n && esp_timer_get_time() < deadline) {
        int w = usb_serial_jtag_write_bytes(tx + sent, n - sent, pdMS_TO_TICKS(50));
        if (w > 0) sent += (size_t)w;
    }
}

static void reply_text(const svc_eedb_req_t *req, int n)
{
    if (n < 0 || (size_t)n >= sizeof(s_buffers->text)) reply(req, SVC_EEDB_FAILED, NULL, 0);
    else reply(req, SVC_EEDB_OK, s_buffers->text, (size_t)n);
}

static bool on_screen(int x, int y) { return x >= 0 && y >= 0 && x < s_width && y < s_height; }

static uint16_t touch(bool pressed, int x, int y)
{
    const app_debug_touch_t point = {pressed, (int16_t)x, (int16_t)y};
    if (app_debug_touch_push(&point) != ESP_OK) return SVC_EEDB_BUSY;
    s_touch_down = pressed;
    return SVC_EEDB_OK;
}

static uint16_t swipe(int x1, int y1, int x2, int y2, unsigned ms)
{
    unsigned steps = ms / GESTURE_STEP_MS;
    if (steps < 2) steps = 2;
    uint16_t status = touch(true, x1, y1);
    for (unsigned i = 1; status == SVC_EEDB_OK && i <= steps; i++) {
        sleep_ms(GESTURE_STEP_MS);
        status = touch(true, x1 + (x2 - x1) * (int)i / (int)steps, y1 + (y2 - y1) * (int)i / (int)steps);
    }
    sleep_ms(GESTURE_STEP_MS);
    uint16_t up = touch(false, x2, y2);
    return status == SVC_EEDB_OK ? up : status;
}

static void key_hold(bsp_button_id_t id, uint32_t ms)
{
    bsp_button_inject(id, true);
    s_key_down[id] = true;
    sleep_ms(ms);
    bsp_button_inject(id, false);
    s_key_down[id] = false;
}

static uint16_t do_key(const uint8_t *p)
{
    if (p[0] != 1 && p[0] != 2) return SVC_EEDB_BAD_ARG;
    bsp_button_id_t id = p[0] == 1 ? BSP_BUTTON_USER : BSP_BUTTON_POWER;
    switch (p[1]) {
    case 0: bsp_button_inject(id, true); s_key_down[id] = true; return SVC_EEDB_OK;
    case 1: bsp_button_inject(id, false); s_key_down[id] = false; return SVC_EEDB_OK;
    case 2: key_hold(id, KEY_TAP_MS); return SVC_EEDB_OK;
    case 3:
        key_hold(id, KEY_TAP_MS);
        sleep_ms(KEY_GAP_MS);
        key_hold(id, KEY_TAP_MS);
        return SVC_EEDB_OK;
    case 4:
        /* 电源键的长按由 PMIC 硬件处理，软件注入没有意义。 */
        if (id == BSP_BUTTON_POWER) return SVC_EEDB_BAD_ARG;
        key_hold(id, KEY_LONG_MS);
        return SVC_EEDB_OK;
    default: return SVC_EEDB_BAD_ARG;
    }
}

static uint16_t do_gamepad(const uint8_t *p)
{
    uint32_t buttons = get32(p);
    if ((buttons & 0x00FF0000u) || p[10] > 1) return SVC_EEDB_BAD_ARG;
    int32_t sticks = (int32_t)(p[4] | (uint32_t)p[5] << 8 | (uint32_t)p[6] << 16 | (uint32_t)p[7] << 24);
    int32_t arg = p[8] | p[9] << 8 | p[10] << 16;
    if (svc_apps_gamepad(buttons, sticks, arg) != ESP_OK) return SVC_EEDB_FAILED;
    s_pad_on = p[10] != 0;
    return SVC_EEDB_OK;
}

static uint16_t do_motion(const uint8_t *p)
{
    if (p[0] > 1) return SVC_EEDB_BAD_ARG;
    if (svc_apps_motion_override(p[0], geti16(p + 1), geti16(p + 3), geti16(p + 5)) != ESP_OK) return SVC_EEDB_BAD_ARG;
    s_motion_on = p[0];
    return SVC_EEDB_OK;
}

static void capture_free(void)
{
    heap_caps_free(s_capture);
    s_capture = NULL;
    s_capture_size = 0;
}

static void do_capture(const svc_eedb_req_t *req)
{
    unsigned scale = req->payload[0];
    const app_debug_ui_t *ui = app_debug_ui_get();
    svc_apps_connection_t link;
    if (scale != 1 && scale != 2) { reply(req, SVC_EEDB_BAD_ARG, NULL, 0); return; }
    if (!ui || !ui->capture) { reply(req, SVC_EEDB_NOT_SUPPORTED, NULL, 0); return; }
    /* BLE 配对码显示期间不截屏。 */
    if (svc_apps_connection_get(&link) == ESP_OK && link.passkey_visible) {
        capture_free();
        reply(req, SVC_EEDB_PRIVATE, NULL, 0);
        return;
    }
    if (!s_capture) s_capture = heap_caps_aligned_alloc(64, (size_t)s_width * s_height * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_capture) { reply(req, SVC_EEDB_FAILED, NULL, 0); return; }
    /* 子应用直出不经 LVGL 合成：暂时切回画布路径，截完恢复。 */
    bool restore_direct = false;
    if (bsp_display_direct_active_get()) {
        bsp_display_direct_enabled_set(false);
        restore_direct = true;
        for (int i = 0; i < 50 && bsp_display_direct_active_get(); i++) sleep_ms(10);
        sleep_ms(120);
    }
    esp_err_t err = ui->capture(s_capture, s_width, s_height);
    if (restore_direct) bsp_display_direct_enabled_set(true);
    if (err != ESP_OK) {
        capture_free();
        reply(req, err == ESP_ERR_NOT_ALLOWED ? SVC_EEDB_PRIVATE : SVC_EEDB_FAILED, NULL, 0);
        return;
    }
    int32_t w = s_width / (int32_t)scale, h = s_height / (int32_t)scale;
    if (scale == 2)
        for (int32_t y = 0; y < h; y++)
            for (int32_t x = 0; x < w; x++) s_capture[y * w + x] = s_capture[(2 * y) * s_width + 2 * x];
    s_capture_size = (uint32_t)(w * h * 2);
    s_capture_used_us = esp_timer_get_time();
    uint8_t out[9];
    put16(out, (uint16_t)w);
    put16(out + 2, (uint16_t)h);
    put32(out + 4, s_capture_size);
    out[8] = 0;   /* RGB565 小端 */
    reply(req, SVC_EEDB_OK, out, sizeof(out));
}

static void do_read(const svc_eedb_req_t *req)
{
    uint32_t offset = get32(req->payload);
    uint32_t length = get16(req->payload + 4);
    if (!s_capture) { reply(req, SVC_EEDB_NOT_FOUND, NULL, 0); return; }
    if (!length || length > SVC_EEDB_DATA_MAX || offset > s_capture_size || length > s_capture_size - offset) {
        reply(req, SVC_EEDB_BAD_ARG, NULL, 0);
        return;
    }
    s_capture_used_us = esp_timer_get_time();
    reply(req, SVC_EEDB_OK, (const uint8_t *)s_capture + offset, length);
}

/* app_id 定长 64 字节、0 结尾；字符集交给 svc_apps 按目录精确匹配。 */
static bool find_app(const uint8_t *p, tinyrt_package_id_t *id)
{
    if (!memchr(p, 0, SVC_EEDB_APP_ID_LEN) || !p[0]) return false;
    svc_apps_snapshot_t *s = svc_apps_snapshot_alloc();
    bool found = false;
    if (s && svc_apps_snapshot_get(s) == ESP_OK)
        for (uint32_t i = 0; i < s->count && !found; i++)
            if (!strcmp((const char *)p, s->apps[i].app.id.app_id)) {
                *id = s->apps[i].app.id;
                found = true;
            }
    svc_apps_snapshot_free(s);
    return found;
}

static int app_list_json(void)
{
    svc_apps_snapshot_t *s = svc_apps_snapshot_alloc();
    if (!s || svc_apps_snapshot_get(s) != ESP_OK) { svc_apps_snapshot_free(s); return -1; }
    int n = snprintf(s_buffers->text, sizeof(s_buffers->text), "{\"state\":%d,\"session\":%lu,\"apps\":[", s->state, (unsigned long)s->session);
    for (uint32_t i = 0; i < s->count && n > 0 && (size_t)n < sizeof(s_buffers->text); i++)
        n += snprintf(s_buffers->text + n, sizeof(s_buffers->text) - n, "%s{\"id\":\"%s\",\"version\":%lu,\"size\":%lu,\"backend\":%d,\"fallback\":%d}",
                      i ? "," : "", s->apps[i].app.id.app_id, (unsigned long)s->apps[i].app.id.version,
                      (unsigned long)s->apps[i].app.package_size, s->apps[i].execution_kind, s->apps[i].fallback_reason);
    if (n > 0 && (size_t)n < sizeof(s_buffers->text)) n += snprintf(s_buffers->text + n, sizeof(s_buffers->text) - n, "]}");
    svc_apps_snapshot_free(s);
    return n;
}

static int status_json(void)
{
    svc_apps_status_t apps = {0};
    app_battery_t battery = {.percent = -1};
    svc_accessory_stats_t acc = {0};
    char page[48] = "";
    const app_debug_ui_t *ui = app_debug_ui_get();
    (void)svc_apps_status_get(&apps);
    (void)app_snapshot_battery_get(&battery);
    esp_err_t acc_err = svc_accessory_stats_get(&acc);
    if (ui && ui->page) (void)ui->page(page, sizeof(page));
    return snprintf(s_buffers->text, sizeof(s_buffers->text),
        "{\"page\":\"%s\",\"app_state\":%d,\"session\":%lu,\"battery\":%d,\"heap\":%lu,\"psram\":%lu,\"heap_largest\":%lu,\"psram_largest\":%lu,"
        "\"held\":{\"touch\":%d,\"key1\":%d,\"power\":%d,\"gamepad\":%d,\"motion\":%d},"
        "\"accessory\":{\"available\":%d,\"phase\":%lu,\"crc_err\":%lu,\"len_err\":%lu,\"rate_drop\":%lu},"
        "\"rx_dropped\":%lu}",
        page, apps.state, (unsigned long)apps.session, battery.percent,
        (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
        (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT), (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT),
        s_touch_down, s_key_down[BSP_BUTTON_USER], s_key_down[BSP_BUTTON_POWER], s_pad_on, s_motion_on,
        acc_err == ESP_OK, (unsigned long)acc.phase, (unsigned long)acc.crc_err, (unsigned long)acc.len_err,
        (unsigned long)acc.rate_drop, (unsigned long)s_rx.dropped);
}

static void handle(const svc_eedb_req_t *req)
{
    const uint8_t *p = req->payload;
    int64_t now = esp_timer_get_time();
    if (now - s_rate_window_us >= 1000000) { s_rate_window_us = now; s_rate_count = 0; }
    if (++s_rate_count > RATE_PER_SECOND) { reply(req, SVC_EEDB_RATE_LIMIT, NULL, 0); return; }
    int expected = svc_eedb_request_size(req->type);
    if (expected < 0) { reply(req, SVC_EEDB_NOT_SUPPORTED, NULL, 0); return; }
    if ((uint32_t)expected != req->length) { reply(req, SVC_EEDB_BAD_LEN, NULL, 0); return; }
    if (!s_buffers) {
        /* 仅调试响应需要这块内存。EEOT 读入和短错误帧在分配失败时仍可用。 */
        s_buffers = heap_caps_malloc_prefer(sizeof(*s_buffers), 2,
                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!s_buffers) { reply(req, SVC_EEDB_BUSY, NULL, 0); return; }
    }
    const app_debug_ui_t *ui = app_debug_ui_get();
    uint16_t status = SVC_EEDB_OK;
    switch (req->type) {
    case SVC_EEDB_HELLO: {
        uint8_t serial[6];  /* ESP_MAC_EFUSE_FACTORY 为原始 48 位，不含 EUI-64 的扩展。 */
        if (esp_read_mac(serial, ESP_MAC_EFUSE_FACTORY) != ESP_OK) { status = SVC_EEDB_FAILED; break; }
#ifdef MAGIE_BLE_HIL
        uint8_t address[6];
        if (ble_hil_identity_address(address) != ESP_OK) { status = SVC_EEDB_FAILED; break; }
        char hil_field[sizeof(",\"hil_ble_address\":\"00:00:00:00:00:00\"")];
        snprintf(hil_field, sizeof(hil_field), ",\"hil_ble_address\":\"%02X:%02X:%02X:%02X:%02X:%02X\"",
                 address[0], address[1], address[2], address[3], address[4], address[5]);
#else
        const char *hil_field = "";
#endif
        reply_text(req, snprintf(s_buffers->text, sizeof(s_buffers->text),
            "{\"proto\":%u,\"firmware\":\"%s\",\"width\":%ld,\"height\":%ld,\"data_max\":%u,"
            "\"serial\":\"%02x%02x%02x%02x%02x%02x\"%s}",
            SVC_EEDB_VERSION, esp_app_get_description()->version, (long)s_width, (long)s_height, SVC_EEDB_DATA_MAX,
            serial[0],serial[1],serial[2],serial[3],serial[4],serial[5],hil_field));
        return;
    }
#ifdef MAGIE_BLE_HIL
    case SVC_EEDB_HIL_PUBLIC_CHALLENGE: {
        uint8_t challenge[16];
        if (!ble_ota_hil_display_challenge(challenge)) { status = SVC_EEDB_NOT_FOUND; break; }
        reply(req, SVC_EEDB_OK, challenge, sizeof(challenge));
        return;
    }
#endif
    case SVC_EEDB_MIC_START: {
        int gain = (int8_t)p[4];
        if (!get32(p) || gain < -1 || gain > 42 || p[5] > 1) { status = SVC_EEDB_BAD_ARG; break; }
        int applied = svc_apps_mic_record_start(get32(p), gain, p[5] != 0);
        if (applied < 0) { status = SVC_EEDB_BUSY; break; }
        s_mic_used_us = now;
        uint8_t actual = (uint8_t)applied;
        reply(req, SVC_EEDB_OK, &actual, 1);
        return;
    }
    case SVC_EEDB_MIC_READ: {
        uint32_t lost;
        bool done;
        int32_t bytes = svc_apps_mic_record_read(s_buffers->text + 5, sizeof(s_buffers->text) - 5, &lost, &done);
        if (bytes < 0) { status = SVC_EEDB_NOT_FOUND; break; }
        put32((uint8_t *)s_buffers->text, lost);
        s_buffers->text[4] = done;
        s_mic_used_us = now;
        reply(req, SVC_EEDB_OK, s_buffers->text, 5 + (size_t)bytes);
        memset(s_buffers->text, 0, 5 + (size_t)bytes);
        memset(s_buffers->tx, 0, sizeof(s_buffers->tx));
        return;
    }
    case SVC_EEDB_MIC_CLOSE:
        svc_apps_mic_record_close();
        s_mic_used_us = 0;
        break;
    case SVC_EEDB_STATUS: reply_text(req, status_json()); return;
    case SVC_EEDB_CRASHLOG: {
        size_t length;
        esp_err_t err = svc_crashlog_read(s_buffers->text, sizeof(s_buffers->text), &length);
        if (err != ESP_OK) {
            status = err == ESP_ERR_NOT_FOUND ? SVC_EEDB_NOT_FOUND : SVC_EEDB_FAILED;
            break;
        }
        reply(req, SVC_EEDB_OK, s_buffers->text, length);
        return;
    }
    case SVC_EEDB_REBOOT:
        reply(req, SVC_EEDB_OK, NULL, 0);
        sleep_ms(100);
        esp_restart();
        return;
    case SVC_EEDB_TOUCH: {
        int x = geti16(p + 1), y = geti16(p + 3);
        status = p[0] > 2 || !on_screen(x, y) ? SVC_EEDB_BAD_ARG : touch(p[0] != 2, x, y);
        break;
    }
    case SVC_EEDB_TAP: {
        int x = geti16(p), y = geti16(p + 2);
        unsigned hold = get16(p + 4) ? get16(p + 4) : 60;
        if (!on_screen(x, y) || hold > 3000) { status = SVC_EEDB_BAD_ARG; break; }
        status = touch(true, x, y);
        sleep_ms(hold);
        if (status == SVC_EEDB_OK) status = touch(false, x, y);
        break;
    }
    case SVC_EEDB_SWIPE: {
        int x1 = geti16(p), y1 = geti16(p + 2), x2 = geti16(p + 4), y2 = geti16(p + 6);
        unsigned ms = get16(p + 8);
        status = !on_screen(x1, y1) || !on_screen(x2, y2) || ms < 50 || ms > 3000 ? SVC_EEDB_BAD_ARG
                                                                                    : swipe(x1, y1, x2, y2, ms);
        break;
    }
    case SVC_EEDB_KEY: status = do_key(p); break;
    case SVC_EEDB_GAMEPAD: status = do_gamepad(p); break;
    case SVC_EEDB_MOTION: status = do_motion(p); break;
    case SVC_EEDB_TEXT_FOCUS: {
        svc_apps_usb_focus_t focus;
        if (!svc_apps_text_usb_focus(&focus)) { status = SVC_EEDB_NOT_FOUND; break; }
        uint8_t *out = (uint8_t *)s_buffers->text;
        size_t n = svc_eedb_focus_payload(out, focus.token, focus.flags, focus.max, focus.hint,
                                         focus.hint_len, focus.value, focus.len);
        reply(req, SVC_EEDB_OK, out, n);
        return;
    }
    case SVC_EEDB_TEXT_COMMIT: {
        uint8_t result = svc_apps_text_usb_commit(get32(p), p + 6, get16(p + 4));
        status = result == ACC_TEXT_OK ? SVC_EEDB_OK :
                 result == ACC_TEXT_BUSY ? SVC_EEDB_BUSY : SVC_EEDB_BAD_ARG;
        break;
    }
    case SVC_EEDB_CAPTURE: do_capture(req); return;
    case SVC_EEDB_READ: do_read(req); return;
    case SVC_EEDB_RELEASE: capture_free(); break;
    case SVC_EEDB_UI_TREE: {
        if (!p[0] || p[0] > 64) { status = SVC_EEDB_BAD_ARG; break; }
        if (!ui || !ui->ui_tree) { status = SVC_EEDB_NOT_SUPPORTED; break; }
        size_t n = 0;
        esp_err_t err = ui->ui_tree(s_buffers->text, sizeof(s_buffers->text), p[0], &n);
        if (err == ESP_OK) reply(req, SVC_EEDB_OK, s_buffers->text, n);
        else reply(req, err == ESP_ERR_NOT_ALLOWED ? SVC_EEDB_PRIVATE : SVC_EEDB_FAILED, NULL, 0);
        return;
    }
    case SVC_EEDB_UI_PAGE: {
        char page[48] = "";
        if (!ui || !ui->page || ui->page(page, sizeof(page)) != ESP_OK) { status = SVC_EEDB_FAILED; break; }
        reply_text(req, snprintf(s_buffers->text, sizeof(s_buffers->text), "{\"page\":\"%s\"}", page));
        return;
    }
    case SVC_EEDB_APP_LIST: reply_text(req, app_list_json()); return;
    case SVC_EEDB_APP_LAUNCH: {
        tinyrt_package_id_t id;
        uint32_t session = 0;
        if (!find_app(p, &id)) { status = SVC_EEDB_NOT_FOUND; break; }
        if (svc_apps_launch(&id, &session) != ESP_OK) { status = SVC_EEDB_FAILED; break; }
        uint8_t out[4];
        put32(out, session);
        reply(req, SVC_EEDB_OK, out, sizeof(out));
        return;
    }
    case SVC_EEDB_APP_STOP: svc_apps_stop(0); break;
    case SVC_EEDB_APP_REMOVE: {
        tinyrt_package_id_t id;
        uint32_t request = 0;
        if (!find_app(p, &id)) status = SVC_EEDB_NOT_FOUND;
        else if (svc_apps_uninstall(&id, &request) != ESP_OK) status = SVC_EEDB_BUSY;
        break;
    }
    default: status = SVC_EEDB_NOT_SUPPORTED; break;
    }
    reply(req, status, NULL, 0);
}

/* 链路空闲时松开所有仍在按住的注入，并回收过期的截屏缓冲。 */
static void housekeeping(void)
{
    int64_t now = esp_timer_get_time();
    if (s_capture && now - s_capture_used_us > CAPTURE_TTL_US) capture_free();
    if (s_mic_used_us && now - s_mic_used_us > IDLE_RELEASE_US) {
        svc_apps_mic_record_close();
        s_mic_used_us = 0;
    }
    if (!s_last_frame_us || now - s_last_frame_us < IDLE_RELEASE_US) return;
    if (s_touch_down) {
        app_debug_touch_clear();
        (void)touch(false, 0, 0);
    }
    for (int i = 0; i < BSP_BUTTON_COUNT; i++)
        if (s_key_down[i]) { bsp_button_inject((bsp_button_id_t)i, false); s_key_down[i] = false; }
    if (s_pad_on && svc_apps_gamepad(0, 0, 0) == ESP_OK) s_pad_on = false;
    if (s_motion_on && svc_apps_motion_override(false, 0, 0, 0) == ESP_OK) s_motion_on = false;
}

static void dispatch(const svc_eedb_req_t *req)
{
    s_last_frame_us = esp_timer_get_time();
    app_debug_host_seen();
    handle(req);
    s_last_frame_us = esp_timer_get_time();
}

static void eedb_task(void *arg)
{
    (void)arg;
    uint8_t incoming[512];
    int64_t last_input = 0;
    for (;;) {
        int n = usb_serial_jtag_read_bytes(incoming, sizeof(incoming), pdMS_TO_TICKS(20));
        if (n < 0) n = 0;
        if (s_rx.used && esp_timer_get_time() - last_input > 5000000) svc_eedb_rx_reset(&s_rx);
        if (n) {
            svc_eedb_receive(&s_rx, incoming, (size_t)n, OTA_WIRE_MAX, dispatch, svc_ota_usb_ingest);
            volatile uint8_t *p = incoming;
            for (int i = 0; i < n; ++i) p[i] = 0;
            last_input = esp_timer_get_time();
        }
        svc_ota_usb_ingest(NULL, 0, false);
        housekeeping();
    }
}

esp_err_t svc_eedb_start(int32_t width, int32_t height)
{
    if (width <= 0 || height <= 0) return ESP_ERR_INVALID_ARG;
    s_width = width;
    s_height = height;
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
        /* 发送缓冲容得下一整块 4 KiB 截屏数据帧。 */
        config.tx_buffer_size = 8192;
        config.rx_buffer_size = 4096;
        esp_err_t err = usb_serial_jtag_driver_install(&config);
        if (err != ESP_OK) return err;
        usb_serial_jtag_vfs_use_driver();
    }
    /* OTA 安装的 FINISH 在本任务里同步验签，栈预算沿用 USB 接收任务的 12 KiB。 */
    if (xTaskCreate(eedb_task, "eedb", 12288, NULL, 3, NULL) != pdPASS) return ESP_ERR_NO_MEM;
    ESP_LOGW(TAG, "EEDB debug bridge enabled (development firmware)");
    return ESP_OK;
}
#endif
