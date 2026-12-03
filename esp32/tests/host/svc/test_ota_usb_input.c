/* 真实 svc_ota_usb.c + svc_ota_wire.c + svc_usb_input.c（发布版接收路径）：
 * 0. 按需启动：只插充电器不建驱动和任务；连电脑后用小栈任务；输入结束、接收页关闭后任务退出、驱动卸载；
 * 1. 排队的输入帧只跟 ACC 应答走，传输请求的应答与没有输入会话时逐字节相同；
 * 2. 输入期拒收 START，并在 BYE、350 ms 无帧、应用退出后立即解除。 */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "svc_ota_wire.h"
#include "svc_usb_input.h"
#include "svc_accessory.h"
#include "svc_accessory_text.h"
#include "svc_apps_text.h"
#include "svc_apps_receiver.h"
#include "svc_transfer_internal.h"
#include "acc_host_session.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

static int64_t now = 1000000;
static uint8_t out[8192];
static size_t out_used;
static unsigned begins, aborts;

/* 平台替身。接收任务由 run_task 单步驱动：读 USB 时让出（还锁后跳回），vTaskDelete 表示任务退出。 */
static SemaphoreHandle_t held;
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return calloc(1, sizeof(bool)); }
BaseType_t xSemaphoreTake(SemaphoreHandle_t lock, TickType_t wait) {
    (void)wait; CHECK(!*(bool *)lock); *(bool *)lock = true; held = lock; return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t lock) {
    CHECK(*(bool *)lock); *(bool *)lock = false; if (held == lock) held = NULL; return pdTRUE;
}
void vSemaphoreDelete(SemaphoreHandle_t lock) { free(lock); }
typedef struct { unsigned stack; bool alive; } fake_task_t;
static fake_task_t tasks[16];
static unsigned task_count;
static int current = -1;
static void (*task_fn)(void *);
static jmp_buf task_jump;
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, void *handle) {
    (void)name; (void)arg; (void)prio; CHECK(task_count < 16);
    tasks[task_count] = (fake_task_t){stack, true}; task_fn = fn;
    *(TaskHandle_t *)handle = (TaskHandle_t)(uintptr_t)(++task_count); return pdPASS;
}
TaskHandle_t xTaskGetCurrentTaskHandle(void) { CHECK(current >= 0); return (TaskHandle_t)(uintptr_t)(current + 1); }
void vTaskDelete(TaskHandle_t task) { CHECK(!task && current >= 0 && !held); tasks[current].alive = false; longjmp(task_jump, 2); }
void vTaskDelay(unsigned ticks) { (void)ticks; }
/* 1 = 任务还在读 USB，2 = 任务已退出。 */
static int run_task(unsigned i) {
    CHECK(i < task_count && tasks[i].alive);
    current = (int)i;
    int r = setjmp(task_jump);
    if (!r) task_fn(NULL);
    current = -1;
    return r;
}
static unsigned alive_tasks(void) {
    unsigned n = 0;
    for (unsigned i = 0; i < task_count; ++i) n += tasks[i].alive;
    return n;
}
static void run_all(void) { for (unsigned i = 0; i < task_count; ++i) if (tasks[i].alive) (void)run_task(i); }
int64_t esp_timer_get_time(void) { return now; }
uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *data, uint32_t length) {
    crc = ~crc;
    while (length--) {
        crc ^= *data++;
        for (unsigned i = 0; i < 8; i++) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320U : 0);
    }
    return ~crc;
}
static bool installed, sof = true;
static unsigned installs, uninstalls;
esp_err_t usb_serial_jtag_driver_install(usb_serial_jtag_driver_config_t *c) {
    CHECK(!installed && c->rx_buffer_size == 4096); installed = true; ++installs; return ESP_OK;
}
esp_err_t usb_serial_jtag_driver_uninstall(void) { CHECK(installed); installed = false; ++uninstalls; return ESP_OK; }
bool usb_serial_jtag_is_driver_installed(void) { return installed; }
int usb_serial_jtag_read_bytes(void *b, uint32_t n, TickType_t t) {
    (void)b; (void)n; (void)t;
    CHECK(current >= 0 && held && installed);
    *(bool *)held = false; held = NULL;
    longjmp(task_jump, 1);
}
int usb_serial_jtag_write_bytes(const void *src, size_t size, TickType_t ticks) {
    (void)ticks; CHECK(out_used + size <= sizeof(out));
    memcpy(out + out_used, src, size); out_used += size; return (int)size;
}
bool usb_serial_jtag_is_connected(void) { return sof; }
void usb_serial_jtag_vfs_use_driver(void) {}

/* 传输与应用替身：START 只在开头和输入期结束后被受理。 */
static svc_ota_status_t core = {.transport = SVC_TRANSFER_USB};
esp_err_t svc_ota_status_get(svc_ota_status_t *s) { *s = core; return ESP_OK; }
esp_err_t svc_transfer_begin(svc_transfer_channel_t c, uint8_t target, uint32_t total, uint32_t *session) {
    (void)c; (void)target; (void)total; ++begins; *session = 77; return ESP_OK;
}
esp_err_t svc_transfer_write(svc_transfer_channel_t c, uint32_t s, uint32_t o, const void *d, size_t n) {
    (void)c; (void)s; (void)o; (void)d; (void)n; return ESP_OK;
}
esp_err_t svc_transfer_finish(svc_transfer_channel_t c, uint32_t s) { (void)c; (void)s; return ESP_OK; }
esp_err_t svc_transfer_abort(svc_transfer_channel_t c, uint32_t s) { (void)c; (void)s; ++aborts; return ESP_OK; }
esp_err_t svc_transfer_erase(svc_transfer_channel_t c, uint8_t t) { (void)c; (void)t; return ESP_OK; }
void svc_ota_transport_connected(svc_transfer_channel_t c, bool up) { (void)c; (void)up; }
void svc_transfer_expire(void) {}
void svc_transfer_disconnected(svc_transfer_channel_t c) { (void)c; }
uint16_t svc_transfer_management(svc_transfer_channel_t c, uint8_t op, const uint8_t *d, uint16_t n, uint8_t *r, uint16_t *rn) {
    (void)c; (void)op; (void)d; (void)n; (void)r; *rn = 0; return 0;
}
bool svc_apps_owns_ble(void) { return false; }
esp_err_t svc_apps_receive_confirm(const tinyrt_app_info_t *app) { (void)app; return ESP_OK; }
size_t svc_device_info_json(char *data, size_t capacity) {
    static const char json[] = "{\"schema\":1}";
    if (capacity <= sizeof(json)) return 0;
    memcpy(data, json, sizeof(json)); return sizeof(json) - 1;
}
void svc_accessory_on_gamepad(void *ctx, const acc_gamepad_t *pad, bool connected) { (void)ctx; (void)pad; (void)connected; }
void svc_accessory_on_home(void *ctx) { (void)ctx; }
uint8_t svc_apps_text_push(uint8_t s, uint8_t f, const uint8_t *t, uint8_t n) { (void)s; (void)f; (void)t; (void)n; return ACC_TEXT_OK; }
uint8_t svc_apps_text_edit(uint8_t s, uint16_t id, const uint8_t *t, uint16_t n, int16_t c, uint8_t f, uint16_t *rev) {
    (void)s; (void)t; (void)n; (void)c; (void)f; *rev = (uint16_t)(id + 1); return ACC_TEXT_OK;
}

/* 主机侧：编码一帧 EEOT，送进接收器，取回本次写出的全部字节。 */
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t get32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static size_t exchange(uint8_t type, uint32_t seq, const void *payload, uint32_t length, uint8_t *reply, size_t cap) {
    uint8_t frame[14 + 256 + 4];
    memcpy(frame, "EEOT", 4); frame[4] = 1; frame[5] = type; put32(frame + 6, seq); put32(frame + 10, length);
    if (length) memcpy(frame + 14, payload, length);
    put32(frame + 14 + length, esp_rom_crc32_le(0, frame + 4, 10 + length));
    out_used = 0;
    svc_ota_usb_ingest(frame, (int)(14 + length + 4));
    CHECK(out_used <= cap);
    memcpy(reply, out, out_used);
    return out_used;
}
static void advance(int64_t ms) {
    for (int64_t i = 0; i < ms; i += 10) { now += 10000; out_used = 0; svc_ota_usb_ingest(NULL, 0); CHECK(out_used == 0); }
}
/* ACC 请求；返回 status，frames 为捎带的内帧类型。 */
static uint32_t acc(const uint8_t *inner, size_t n, uint8_t *types, unsigned *count) {
    static uint32_t seq = 1000;
    uint8_t r[400];
    size_t got = exchange(OTA_ACC, ++seq, inner, (uint32_t)n, r, sizeof(r));
    CHECK(got >= 14 + 5 + 4 && r[5] == (OTA_ACC | 0x80) && get32(r + 6) == seq);
    uint32_t len = get32(r + 10);
    *count = 0;
    for (size_t at = 14 + 5; at < 14 + len;) { types[(*count)++] = r[at + 1]; at += 4u + r[at + 3] + 2u; }
    return get32(r + 14);
}
static uint8_t seq8;
static uint32_t acc_msg(uint8_t type, const void *payload, uint8_t len, uint8_t *types, unsigned *count) {
    uint8_t inner[ACC_FRAME_MAX];
    size_t n = acc_frame_encode(type, seq8++, payload, len, inner);
    CHECK(n);
    return acc(inner, n, types, count);
}
static void handshake(void) {
    uint8_t hello[ACC_HELLO_FIXED + ACC_HELLO_NAME_MAX], types[16];
    unsigned count;
    uint8_t n = acc_hello_pack(&(acc_hello_t){.caps = ACC_CAP_GAMEPAD | ACC_CAP_TEXT | ACC_CAP_FOCUS}, hello);
    CHECK(acc_msg(ACC_MSG_HELLO, hello, n, types, &count) == ESP_OK && count >= 1 && types[0] == ACC_MSG_WELCOME);
    CHECK(svc_usb_input_active());
}
static uint32_t start_status(uint32_t seq) {
    uint8_t start[9] = {0}, r[64];
    put32(start + 1, 5); put32(start + 5, seq);
    size_t got = exchange(OTA_START, seq, start, sizeof(start), r, sizeof(r));
    CHECK(got == 14 + 16 + 4 && r[5] == (OTA_START | 0x80));
    return get32(r + 14);
}

static void poll_for(int64_t ms) {
    for (int64_t i = 0; i < ms; i += 50) { now += 50000; svc_usb_input_poll(); }
}

int main(void) {
    CHECK(svc_usb_input_init() == ESP_OK);
    uint8_t types[16];
    unsigned count;

    /* 0a. 应用运行、只插充电器（没有 SOF）：不装驱动、不建任务。 */
    sof = false;
    svc_usb_input_session(true);
    poll_for(2000);
    CHECK(!installed && task_count == 0);
    /* 0b. 应用里接上电脑：100 ms 内装驱动、建 4 KiB 小栈任务，马上能握手输入。 */
    sof = true;
    poll_for(100);
    CHECK(installed && task_count == 1 && tasks[0].stack == 4096 && run_task(0) == 1);
    advance(20);
    handshake();
    /* SOF 短暂丢失不打断会话；持续断开 1 s 才结束输入模式，任务退出并卸载驱动。 */
    sof = false;
    poll_for(500);
    sof = true;
    poll_for(100);
    CHECK(svc_usb_input_active() && installed);
    sof = false;
    poll_for(1100);
    CHECK(!svc_usb_input_active() && run_task(0) == 2 && !installed && uninstalls == 1 && alive_tasks() == 0);
    /* 0c. 重新接上；应用退出后同样归还。 */
    sof = true;
    poll_for(100);
    CHECK(installed && task_count == 2 && tasks[1].stack == 4096);
    svc_usb_input_session(false);
    CHECK(run_task(1) == 2 && !installed && uninstalls == 2);
    /* 0d. 接收页：12 KiB 栈；关闭后任务退出、驱动卸载（以前常驻）。 */
    CHECK(svc_ota_usb_start() == ESP_OK && installed && task_count == 3 && tasks[2].stack == 12288);
    CHECK(svc_ota_usb_stop() == ESP_OK && run_task(2) == 2 && !installed && uninstalls == 3);
    /* 0e. 输入模式的小栈任务在接收页打开时让位给大栈任务，驱动不中断。 */
    svc_usb_input_session(true);
    CHECK(installed && task_count == 4 && tasks[3].stack == 4096);
    CHECK(svc_ota_usb_start() == ESP_OK && task_count == 5 && tasks[4].stack == 12288);
    CHECK(run_task(3) == 2 && run_task(4) == 1 && installed && uninstalls == 3);
    CHECK(svc_ota_usb_stop() == ESP_OK && run_task(4) == 1);
    svc_usb_input_session(false);
    CHECK(run_task(4) == 2 && !installed && alive_tasks() == 0);

    /* 基线：只开接收页、没有输入会话时 QUERY / STATUS / INFO 的应答字节。 */
    uint8_t q0[64], s0[64], i0[300], q1[64], s1[64], i1[300], drop[64];
    const uint8_t session_id[4] = {0x01, 0, 0, 0};
    CHECK(svc_ota_usb_start() == ESP_OK);
    size_t nq0 = exchange(OTA_QUERY, 7, NULL, 0, q0, sizeof(q0));
    size_t ns0 = exchange(OTA_STATUS, 8, session_id, 4, s0, sizeof(s0));
    size_t ni0 = exchange(OTA_INFO, 9, NULL, 0, i0, sizeof(i0));
    CHECK(nq0 == 34 && ns0 == 34 && ni0 > 18);
    /* 没有前台应用：ACC 有应答但只是 INVALID_STATE，不带帧。 */
    CHECK(acc(NULL, 0, types, &count) == ESP_ERR_INVALID_STATE && count == 0);
    CHECK(svc_ota_usb_stop() == ESP_OK);

    /* 应用运行：只应答 ACC，传输请求与接收页没打开时一样不应答。 */
    svc_usb_input_session(true);
    advance(20);
    CHECK(exchange(OTA_QUERY, 7, NULL, 0, drop, sizeof(drop)) == 0);
    CHECK(exchange(OTA_INFO, 9, NULL, 0, drop, sizeof(drop)) == 0);
    handshake();

    /* 1. 让队列里压着帧（焦点 + 值 + 字段），再同时打开接收页发传输请求。 */
    acc_focus_meta_t focus = {.rev = 3, .state = 1, .max = 64, .hint_len = 4, .hint = "SSID"};
    CHECK(svc_usb_input_focus(&focus, (const uint8_t *)"magie-lab", 9, -1) == 0);
    CHECK(svc_usb_input_set_prompt(&(acc_prompt_t){.field = 0, .max = 32, .label_len = 1, .label = "N"}) == 0);
    CHECK(svc_ota_usb_start() == ESP_OK);
    size_t nq1 = exchange(OTA_QUERY, 7, NULL, 0, q1, sizeof(q1));
    size_t ns1 = exchange(OTA_STATUS, 8, session_id, 4, s1, sizeof(s1));
    size_t ni1 = exchange(OTA_INFO, 9, NULL, 0, i1, sizeof(i1));
    CHECK(nq1 == nq0 && !memcmp(q1, q0, nq0));
    CHECK(ns1 == ns0 && !memcmp(s1, s0, ns0));
    CHECK(ni1 == ni0 && !memcmp(i1, i0, ni0));
    /* 排队帧原样留给下一次 ACC 应答。 */
    CHECK(acc(NULL, 0, types, &count) == ESP_OK && count == 3);
    CHECK(types[0] == ACC_MSG_TEXT_FOCUS && types[1] == ACC_MSG_TEXT_SET && types[2] == ACC_MSG_TEXT_PROMPT);

    /* 2a. 输入期拒收 START；主机不再发 ACC（网页切走、拔线、关页），350 ms 内自动解除。 */
    CHECK(start_status(41) == ESP_ERR_INVALID_STATE && begins == 0);
    advance(340);
    CHECK(svc_usb_input_active() && start_status(42) == ESP_ERR_INVALID_STATE);
    advance(20);
    CHECK(!svc_usb_input_active());
    CHECK(start_status(43) == ESP_OK && begins == 1);
    uint8_t cancel[4];
    put32(cancel, 77);
    CHECK(exchange(OTA_CANCEL, 44, cancel, 4, drop, sizeof(drop)) == 34);

    /* 2b. 主机发 BYE：立即解除。 */
    handshake();
    CHECK(start_status(45) == ESP_ERR_INVALID_STATE);
    const uint8_t bye = ACC_BYE_NORMAL;
    CHECK(acc_msg(ACC_MSG_BYE, &bye, 1, types, &count) == ESP_OK && !svc_usb_input_active());

    /* 2c. 应用退出：立即解除，之后 ACC 回 INVALID_STATE，传输请求照常。 */
    handshake();
    svc_usb_input_session(false);
    CHECK(!svc_usb_input_active());
    CHECK(acc(NULL, 0, types, &count) == ESP_ERR_INVALID_STATE && count == 0);
    nq1 = exchange(OTA_QUERY, 7, NULL, 0, q1, sizeof(q1));
    CHECK(nq1 == nq0 && !memcmp(q1, q0, nq0));
    CHECK(svc_ota_usb_stop() == ESP_OK);
    CHECK(exchange(OTA_QUERY, 7, NULL, 0, drop, sizeof(drop)) == 0);
    run_all();
    CHECK(alive_tasks() == 0 && !installed);
    puts("PASS on-demand USB driver and task; transfer replies unchanged with queued input frames; input refusal ends on timeout, BYE and app exit");
    return 0;
}
