/* Type-C 有线输入：EEOT ACC 请求进入真实 acc_host，出站帧由应答捎带。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "svc_usb_input.h"
#include "svc_accessory.h"
#include "svc_accessory_text.h"
#include "svc_apps_text.h"
#include "svc_ota_transport.h"
#include "acc_host_session.h"
#include "esp_timer.h"
#include "freertos/semphr.h"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

static int64_t now = 1000000;
static int pads, homes, texts, edits, listen_calls;
static acc_gamepad_t last_pad;
static bool last_connected;
static uint8_t last_text[ACC_FOCUS_TEXT_MAX];
static uint16_t last_text_len;

/* 锁替身检测重入：应用 worker 与 USB 任务的调用都不能在持锁时回到本模块。 */
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return calloc(1, sizeof(bool)); }
BaseType_t xSemaphoreTake(SemaphoreHandle_t lock, TickType_t wait) {
    (void)wait; CHECK(!*(bool *)lock); *(bool *)lock = true; return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t lock) {
    CHECK(*(bool *)lock); *(bool *)lock = false; return pdTRUE;
}
void vSemaphoreDelete(SemaphoreHandle_t lock) { free(lock); }
int64_t esp_timer_get_time(void) { return now; }

/* svc_ota_usb 持接收锁回调 listen；这里直接转发。 */
esp_err_t svc_ota_usb_input(bool on) { ++listen_calls; svc_usb_input_listen(on); return ESP_OK; }
static bool sof = true;
bool usb_serial_jtag_is_connected(void) { return sof; }
void svc_accessory_on_gamepad(void *ctx, const acc_gamepad_t *pad, bool connected) {
    (void)ctx; last_pad = *pad; last_connected = connected; ++pads;
}
void svc_accessory_on_home(void *ctx) { (void)ctx; ++homes; }
uint8_t svc_apps_text_push(uint8_t source, uint8_t field, const uint8_t *text, uint8_t len) {
    CHECK(source == SVC_TEXT_SOURCE_USB);
    (void)field; memcpy(last_text, text, len); last_text_len = len; ++texts; return ACC_TEXT_OK;
}
uint8_t svc_apps_text_edit(uint8_t source, uint16_t focus_id, const uint8_t *text, uint16_t len, int16_t caret,
                           uint8_t flags, uint16_t *rev) {
    CHECK(source == SVC_TEXT_SOURCE_USB);
    (void)focus_id; (void)caret; (void)flags;
    memcpy(last_text, text, len); last_text_len = len; *rev = (uint16_t)(focus_id + 1); ++edits;
    return ACC_TEXT_OK;
}

typedef struct {
    uint32_t status;
    unsigned pending, count;
    uint8_t types[16];
    acc_frame_t frames[16];
    uint8_t raw[300];
} reply_t;

static uint8_t seq;

static reply_t request_raw(const uint8_t *frame, size_t n, size_t capacity) {
    static reply_t r;
    memset(&r, 0, sizeof(r));
    size_t len = svc_usb_input_request(frame, n, r.raw, capacity);
    CHECK(len >= SVC_USB_INPUT_REPLY_HEADER && len <= capacity);
    r.status = r.raw[0] | (uint32_t)r.raw[1] << 8 | (uint32_t)r.raw[2] << 16 | (uint32_t)r.raw[3] << 24;
    r.pending = r.raw[4];
    for (size_t at = SVC_USB_INPUT_REPLY_HEADER; at < len;) {
        size_t size = 4u + r.raw[at + 3] + 2u;
        CHECK(at + size <= len && r.count < 16);
        CHECK(acc_frame_decode(r.raw + at, size, &r.frames[r.count]) == 0);
        r.types[r.count] = r.frames[r.count].type;
        ++r.count;
        at += size;
    }
    return r;
}
static reply_t send_msg(uint8_t type, const void *payload, uint8_t len) {
    uint8_t frame[ACC_FRAME_MAX];
    size_t n = acc_frame_encode(type, seq++, payload, len, frame);
    CHECK(n);
    return request_raw(frame, n, 4 + 254);
}
static reply_t poll(void) { return request_raw(NULL, 0, 4 + 254); }
static void advance(int64_t ms) {
    for (int64_t i = 0; i < ms; i += 10) { now += 10000; svc_usb_input_tick(); }
}
static bool has(const reply_t *r, uint8_t type) {
    for (unsigned i = 0; i < r->count; ++i) if (r->types[i] == type) return true;
    return false;
}
static reply_t hello(uint8_t caps) {
    uint8_t p[ACC_HELLO_FIXED + ACC_HELLO_NAME_MAX];
    uint8_t n = acc_hello_pack(&(acc_hello_t){.caps = caps, .name_len = 3, .name = "web"}, p);
    return send_msg(ACC_MSG_HELLO, p, n);
}

int main(void) {
    /* 未初始化与未进入输入模式：只回状态，不碰会话。 */
    reply_t r = poll();
    CHECK(r.status == ESP_ERR_INVALID_STATE && r.count == 0);
    CHECK(svc_usb_input_init() == ESP_OK && svc_usb_input_init() == ESP_OK);
    r = hello(ACC_CAP_GAMEPAD);
    CHECK(r.status == ESP_ERR_INVALID_STATE && r.count == 0 && !svc_usb_input_active());

    /* 应用 init 先发布字段，之后才进入输入模式。 */
    CHECK(svc_usb_input_set_prompt(&(acc_prompt_t){.field = 1, .flags = ACC_PROMPT_SECRET, .max = 64,
                                                   .label_len = 3, .label = "Key"}) == 0);
    acc_focus_meta_t focus = {.rev = 7, .state = 1, .max = 32, .hint_len = 4, .hint = "SSID"};
    CHECK(svc_usb_input_focus(&focus, (const uint8_t *)"lab", 3, 3) == -2);
    /* 只插充电器（没有 SOF）不进输入模式；连上电脑后下一次轮询进入。 */
    sof = false;
    svc_usb_input_session(true);
    now += 100000; svc_usb_input_poll();
    CHECK(listen_calls == 0);
    sof = true;
    now += 100000; svc_usb_input_poll();
    CHECK(listen_calls == 1);

    /* 长度越界整帧拒收。 */
    const uint8_t junk[3] = {1, 2, 3};
    r = request_raw(junk, sizeof(junk), 4 + 254);
    CHECK(r.status == ESP_ERR_INVALID_SIZE && r.count == 0);

    /* 在位 10 ms 后等待握手；握手前的输入只换来限频的 BYE(REHELLO)。 */
    advance(20);
    uint8_t pad[ACC_GAMEPAD_SIZE];
    acc_gamepad_pack(&(acc_gamepad_t){.buttons = ACC_BTN_A}, pad);
    r = send_msg(ACC_MSG_INPUT_GAMEPAD, pad, sizeof(pad));
    CHECK(r.status == ESP_OK && r.count == 1 && r.types[0] == ACC_MSG_BYE && r.frames[0].payload[0] == ACC_BYE_REHELLO);
    CHECK(pads == 0);

    /* 握手：WELCOME 在最前，随后重放字段、焦点和当前值。 */
    r = hello(ACC_CAP_GAMEPAD | ACC_CAP_TEXT | ACC_CAP_FOCUS);
    CHECK(r.status == ESP_OK && r.count >= 1 && r.types[0] == ACC_MSG_WELCOME && r.frames[0].payload[0] == ACC_WELCOME_OK);
    CHECK(has(&r, ACC_MSG_TEXT_PROMPT) && has(&r, ACC_MSG_TEXT_FOCUS) && has(&r, ACC_MSG_TEXT_SET) && r.pending == 0);
    CHECK(svc_usb_input_active() && pads == 1 && last_connected);

    /* 手柄：状态变化投递一次，心跳不重复投递；HOME 由吧唧保留。 */
    acc_gamepad_pack(&(acc_gamepad_t){.buttons = ACC_BTN_A | ACC_BTN_RIGHT, .lx = 127}, pad);
    r = send_msg(ACC_MSG_INPUT_GAMEPAD, pad, sizeof(pad));
    CHECK(r.status == ESP_OK && pads == 2 && last_pad.buttons == (ACC_BTN_A | ACC_BTN_RIGHT) && last_pad.lx == 127);
    r = send_msg(ACC_MSG_INPUT_GAMEPAD, pad, sizeof(pad));
    CHECK(pads == 2);
    acc_gamepad_pack(&(acc_gamepad_t){.buttons = ACC_BTN_HOME}, pad);
    r = send_msg(ACC_MSG_INPUT_GAMEPAD, pad, sizeof(pad));
    CHECK(homes == 1 && pads == 3 && last_pad.buttons == 0);

    /* 表单文字：来源 2，回 TEXT_ACK。 */
    const uint8_t chunk[] = {9, 1, 4, 0, 'p', 'a', 's', 's'};
    r = send_msg(ACC_MSG_INPUT_TEXT, chunk, sizeof(chunk));
    CHECK(texts == 1 && last_text_len == 4 && !memcmp(last_text, "pass", 4));
    CHECK(r.count == 1 && r.types[0] == ACC_MSG_TEXT_ACK && r.frames[0].payload[2] == ACC_TEXT_OK);

    /* 焦点：会话在线时直接推送；编辑回 EDIT_ACK。 */
    focus.rev = 8;
    CHECK(svc_usb_input_focus(&focus, (const uint8_t *)"home", 4, -1) == 0);
    r = poll();
    CHECK(r.count == 2 && r.types[0] == ACC_MSG_TEXT_FOCUS && r.types[1] == ACC_MSG_TEXT_SET);
    uint8_t edit[ACC_PAYLOAD_MAX];
    edit[0] = 8; edit[1] = 0;
    uint8_t n = acc_focus_chunk_pack(&(acc_focus_chunk_t){.seq = 1, .flags = ACC_EDIT_COMMIT, .caret = 2,
        .total = 2, .offset = 0, .len = 2, .data = (const uint8_t *)"ok"}, edit + 2);
    r = send_msg(ACC_MSG_TEXT_EDIT, edit, (uint8_t)(n + 2));
    CHECK(edits == 1 && last_text_len == 2 && r.count == 1 && r.types[0] == ACC_MSG_EDIT_ACK && r.frames[0].payload[4] == ACC_TEXT_OK);

    /* SECRET 焦点只同步长度。 */
    focus.rev = 10; focus.flags = ACC_FOCUS_SECRET;
    CHECK(svc_usb_input_focus(&focus, (const uint8_t *)"hunter2", 7, -1) == 0);
    r = poll();
    CHECK(r.count == 2 && r.types[1] == ACC_MSG_TEXT_SET);
    acc_focus_chunk_t set;
    CHECK(acc_focus_chunk_unpack(r.frames[1].payload, r.frames[1].len, &set));
    CHECK(set.flags == ACC_SET_MASKED && set.total == 7 && set.len == 0);
    svc_usb_input_blur(11);
    r = poll();
    CHECK(r.count == 1 && r.types[0] == ACC_MSG_TEXT_FOCUS);

    /* 心跳：主机每 100 ms 发 NOP，吧唧每 200 ms 排一帧 HOST_STATE。 */
    for (int i = 0; i < 4; ++i) {
        advance(100);
        r = send_msg(ACC_MSG_NOP, NULL, 0);
    }
    CHECK(svc_usb_input_active());
    r = poll();
    advance(200);
    r = send_msg(ACC_MSG_NOP, NULL, 0);
    CHECK(r.count == 1 && r.types[0] == ACC_MSG_HOST_STATE);

    /* 应答放不下时留在队列里，pending 告诉主机继续取。 */
    for (uint8_t field = 0; field < ACC_TEXT_FIELDS; ++field)
        CHECK(svc_usb_input_set_prompt(&(acc_prompt_t){.field = field, .max = 32, .label_len = 31,
            .label = {"abcdefghijklmnopqrstuvwxyz01234"}}) == 0);
    r = request_raw(NULL, 0, SVC_USB_INPUT_REPLY_HEADER + ACC_FRAME_MAX);
    CHECK(r.count == 1 && r.pending == 3);
    r = poll();
    CHECK(r.count == 3 && r.pending == 0);

    /* 新会话丢掉旧会话没取走的帧，WELCOME 仍在最前。 */
    advance(200);
    r = send_msg(ACC_MSG_NOP, NULL, 0);
    advance(200);
    r = hello(ACC_CAP_GAMEPAD);
    CHECK(r.types[0] == ACC_MSG_WELCOME && !has(&r, ACC_MSG_HOST_STATE));
    acc_gamepad_pack(&(acc_gamepad_t){.buttons = ACC_BTN_B}, pad);
    r = send_msg(ACC_MSG_INPUT_GAMEPAD, pad, sizeof(pad));
    CHECK(last_pad.buttons == ACC_BTN_B && last_connected);

    /* 主机关掉串口：350 ms 后松开全部按键并清空队列，之后的输入要求重新握手。 */
    int before = pads;
    advance(400);
    CHECK(!svc_usb_input_active() && pads == before + 1 && !last_connected && last_pad.buttons == 0);
    r = poll();
    CHECK(r.status == ESP_OK && r.count == 0);
    r = send_msg(ACC_MSG_INPUT_GAMEPAD, pad, sizeof(pad));
    CHECK(r.count == 1 && r.types[0] == ACC_MSG_BYE && last_pad.buttons == 0);

    /* 应用退出：先松开按键，字段与焦点随会话清除，主机收到 INVALID_STATE。 */
    r = hello(ACC_CAP_GAMEPAD | ACC_CAP_TEXT);
    r = send_msg(ACC_MSG_INPUT_GAMEPAD, pad, sizeof(pad));
    before = pads;
    svc_usb_input_session(false);
    svc_usb_input_clear_prompts();
    CHECK(pads == before + 1 && !last_connected && !svc_usb_input_active());
    r = hello(ACC_CAP_GAMEPAD | ACC_CAP_TEXT);
    CHECK(r.status == ESP_ERR_INVALID_STATE && r.count == 0);

    /* 下一个应用：上一个应用的字段不会重放。 */
    svc_usb_input_session(true);
    advance(20);
    r = hello(ACC_CAP_TEXT);
    CHECK(r.count == 1 && r.types[0] == ACC_MSG_WELCOME);
    svc_usb_input_stats_t stats;
    CHECK(svc_usb_input_stats_get(&stats) == ESP_OK && stats.phase == ACC_HOST_ACTIVE && stats.queue_drop == 0);
    puts("PASS USB ACC handshake, piggybacked replies, gamepad, form and focus text, timeout, session reset");
    return 0;
}
