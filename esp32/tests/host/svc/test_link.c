#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "svc_link.h"
#include "svc_link_protocol.h"
#include "svc_accessory_text.h"
#include "svc_apps_text.h"
#include "svc_transfer_internal.h"
#include "tinyrt_store.h"
#include "acc_host_session.h"
#include "ble_acc.h"
#include "esp_timer.h"
#include "freertos/semphr.h"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

static ble_acc_ops_t ops;
static int opened, closed, status, sent, delivered;
static esp_err_t close_result;
static bool armed, bonded, timer_active;
static int64_t now, due;
static esp_timer_create_args_t timer_args;
static uint8_t last_type;
static acc_focus_meta_t last_focus;
static uint16_t set_total, set_length;
static uint8_t set_flags;

/* 锁替身检测重复获取。stop 内同步触发断连，检查停机等待期间没有持协议锁。 */
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return calloc(1, sizeof(bool)); }
BaseType_t xSemaphoreTake(SemaphoreHandle_t lock, TickType_t wait) {
    (void)wait; CHECK(!*(bool *)lock); *(bool *)lock = true; return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t lock) {
    CHECK(*(bool *)lock); *(bool *)lock = false; return pdTRUE;
}
void vSemaphoreDelete(SemaphoreHandle_t lock) { free(lock); }
int64_t esp_timer_get_time(void) { return now; }
esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *timer) {
    timer_args = *args; *timer = &timer_args; return ESP_OK;
}
esp_err_t esp_timer_start_once(esp_timer_handle_t t, uint64_t delay) {
    CHECK(t == &timer_args && !timer_active); timer_active = true; due = now + (int64_t)delay; return ESP_OK;
}
esp_err_t esp_timer_stop(esp_timer_handle_t t) {
    CHECK(t == &timer_args);
    if (!timer_active) return ESP_ERR_INVALID_STATE;
    timer_active = false; return ESP_OK;
}
esp_err_t esp_timer_delete(esp_timer_handle_t t) { (void)t; return ESP_OK; }
esp_err_t ble_acc_configure(const ble_acc_ops_t *o) { ops = *o; return ESP_OK; }
bool ble_acc_arm(bool on) { armed = on; return false; }
int ble_acc_send(const uint8_t *p, size_t n) {
    acc_frame_t f = {0}; CHECK(armed && acc_frame_decode(p, n, &f) == 0); last_type = f.type; ++sent;
    if (f.type == ACC_MSG_TEXT_FOCUS) CHECK(acc_focus_meta_unpack(f.payload, f.len, &last_focus));
    if (f.type == ACC_MSG_TEXT_SET) {
        acc_focus_chunk_t c;
        CHECK(acc_focus_chunk_unpack(f.payload, f.len, &c));
        set_total = c.total; set_length = c.len; set_flags = c.flags;
    }
    return 0;
}
bool ble_acc_has_bond(void) { return bonded; }
esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks) {
    for (unsigned i = 0; i < BLE_OTA_TARGET_COUNT; i++) CHECK(!sinks[i]);
    ++opened; return ESP_OK;
}
esp_err_t ble_ota_stop(void) {
    CHECK(!armed);
    ops.on_link(ops.ctx, false);
    ++closed; return close_result;
}
uint32_t esp_random(void) { abort(); }
uint32_t esp_crc32_le(uint32_t crc, const uint8_t *p, uint32_t n) {
    (void)crc; (void)p; (void)n; abort();
}
void ble_ota_pause_advertising(bool pause) { (void)pause; }
static int mgmt_calls;
static uint32_t epoch(void) { return 1; }
static void invalidate(void) {}
static bool is_write(uint8_t op) { return op == 0x14; }
static uint16_t management(uint32_t e, uint8_t op, const uint8_t *data, uint16_t size,
                           uint8_t *reply, uint16_t *reply_len, bool *reserve) {
    (void)e; (void)data; (void)size; (void)reply; (void)reserve;
    CHECK(op == 0x10); ++mgmt_calls; *reply_len = 0; return TINYRT_OK;
}
static uint16_t query_management(uint8_t opcode) {
    uint8_t reply[4]; uint16_t n = sizeof(reply);
    return svc_transfer_management(SVC_TRANSFER_BLE, opcode, NULL, 0, reply, &n);
}
void svc_accessory_on_gamepad(void *ctx, const acc_gamepad_t *pad, bool up) { (void)ctx; (void)pad; (void)up; }
void svc_accessory_on_home(void *ctx) { (void)ctx; }
void svc_apps_link_changed(int32_t s) { status = s; }
uint8_t svc_apps_text_edit(uint8_t source, uint16_t focus_id, const uint8_t *text, uint16_t len, int16_t caret, uint8_t flags, uint16_t *rev)
{ (void)source; (void)focus_id; (void)text; (void)len; (void)caret; (void)flags; (void)rev; return ACC_TEXT_BUSY; }
uint8_t svc_apps_text_push(uint8_t source, uint8_t field, const uint8_t *text, uint8_t len) {
    CHECK(source == 1 && field == 0 && len == 1 && text[0] == 'a');
    ++delivered; return ACC_TEXT_OK;
}
static void advance(int64_t us) {
    now += us;
    if (timer_active && now >= due) {
        timer_active = false;
        timer_args.callback(timer_args.arg);
    }
    svc_link_poll();
}
static void feed(uint8_t type, const uint8_t *p, uint8_t len) {
    uint8_t frame[ACC_FRAME_MAX];
    size_t n = acc_frame_encode(type, 1, p, len, frame);
    CHECK(n); ops.on_frame(ops.ctx, frame, n);
}
int main(void) {
    CHECK(svc_link_start() == ESP_OK && !armed && !opened);
    svc_link_set_session(1);
    CHECK(svc_link_open(2) == -1 && svc_link_open(1) == -2 && !opened);
    static const svc_transfer_management_ops_t manager = {.epoch=epoch, .invalidate=invalidate,
        .mutates=is_write, .request=management};
    svc_transfer_register_management(&manager);
    bonded = true;
    acc_focus_meta_t focus = {.rev=1, .state=1, .max=32};
    CHECK(svc_link_focus(&focus, (const uint8_t *)"net", 3, -1, false) == -2 && !opened);
    const ble_ota_sink_t *pairing[BLE_OTA_TARGET_COUNT] = {0};
    CHECK(svc_transfer_open(pairing) == ESP_OK);
    CHECK(svc_link_open(1) == -2 && opened == 1);
    svc_link_close();
    CHECK(!closed && !armed);
    CHECK(query_management(0x10) == TINYRT_OK && mgmt_calls == 1);
    CHECK(svc_transfer_close() == ESP_OK && closed == 1);
    CHECK(svc_link_open(1) == 0 && svc_link_open(1) == 0 && opened == 2 && armed);
    CHECK(query_management(0x10) == TINYRT_BUSY && mgmt_calls == 1);
    CHECK(query_management(0x14) == TINYRT_BUSY && mgmt_calls == 1);
    for (uint8_t target = 0; target < BLE_OTA_TARGET_COUNT; ++target) {
        uint32_t session = 0;
        CHECK(svc_transfer_begin(SVC_TRANSFER_BLE, target, 1, &session) == ESP_ERR_NOT_SUPPORTED && !session);
    }
    CHECK(status == 1 && timer_active);
    ops.on_link(ops.ctx, true);
    CHECK(status == 2 && !timer_active);
    uint8_t hello[ACC_HELLO_FIXED + ACC_HELLO_NAME_MAX];
    uint8_t n = acc_hello_pack(&(acc_hello_t){.caps=ACC_CAP_TEXT | ACC_CAP_FOCUS}, hello);
    CHECK(svc_link_set_prompt(&(acc_prompt_t){.max=8, .label_len=1, .label="x"}) == 0);
    feed(ACC_MSG_HELLO, hello, n);
    CHECK(status == 3 && sent == 4 && last_type == ACC_MSG_TEXT_SET);
    CHECK(last_focus.flags == 0 && last_focus.rev == 1 && set_flags == 0 && set_length == 3);
    focus.rev = 2; focus.flags = ACC_FOCUS_SECRET;
    CHECK(svc_link_focus(&focus, NULL, 0, -1, false) == 0 && opened == 2);
    svc_link_text_set(3, (const uint8_t *)"value", 5, -1);
    CHECK(last_focus.rev == 2 && last_focus.flags == ACC_FOCUS_SECRET && set_flags == ACC_SET_MASKED &&
          set_length == 0 && set_total == 5);
    ops.on_link(ops.ctx, false);
    ops.on_link(ops.ctx, true);
    feed(ACC_MSG_HELLO, hello, n);
    CHECK(status == 3 && last_type == ACC_MSG_TEXT_SET && last_focus.rev == 2 &&
          last_focus.flags == ACC_FOCUS_SECRET && set_flags == ACC_SET_MASKED && set_length == 0 && set_total == 5);
    const uint8_t chunk[] = {1, 0, 1, 0, 'a'};
    feed(ACC_MSG_INPUT_TEXT, chunk, sizeof(chunk));
    CHECK(delivered == 1 && last_type == ACC_MSG_TEXT_ACK);
    advance(121000000);
    CHECK(closed == 1 && svc_link_status() == 3);
    ops.on_link(ops.ctx, false);
    CHECK(status == 1);
    /* 上一轮到期通知在新的计时周期才被消费。 */
    timer_args.callback(timer_args.arg);
    advance(119000000);
    CHECK(closed == 1);
    advance(1000000);
    CHECK(closed == 2 && status == 0);
    svc_link_close();
    CHECK(closed == 2);
    CHECK(svc_link_open(1) == 0);
    svc_link_end_session(2);
    CHECK(armed && closed == 2);
    close_result = ESP_FAIL;
    svc_link_end_session(1);
    CHECK(!armed && closed == 3 && svc_link_open(1) < 0);
    feed(ACC_MSG_INPUT_TEXT, chunk, sizeof(chunk));
    CHECK(delivered == 1);
    svc_link_set_session(2);
    CHECK(svc_link_open(1) == -2);
    close_result = ESP_OK;
    /* 失败关闭已被系统清理后，worker 的迟到重试不能关闭新配对窗口。 */
    CHECK(svc_transfer_close() == ESP_OK && closed == 4);
    CHECK(svc_transfer_open(pairing) == ESP_OK);
    advance(2000000);
    CHECK(closed == 4 && query_management(0x10) == TINYRT_OK && mgmt_calls == 2);
    CHECK(svc_transfer_close() == ESP_OK && closed == 5);
    CHECK(svc_link_open(1) == 0);
    close_result = ESP_FAIL;
    svc_link_end_session(0);
    CHECK(!armed && closed == 6);
    close_result = ESP_OK;
    advance(999999);
    CHECK(closed == 6);
    advance(1);
    CHECK(closed == 7);
    puts("PASS input window ownership, authenticated protocol, idle timeout, stale callback, stop retry and session fence");
}
