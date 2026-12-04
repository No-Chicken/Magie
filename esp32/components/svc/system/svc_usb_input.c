/*
 * Type-C 有线输入：一个 acc_host 会话，由 USB 接收任务（发布版 ota_usb，开发版 EEDB）驱动。
 *
 * 与 pogo 共用吧唧侧状态机和超时：没有 HELLO 不投递输入，350 ms 收不到帧就松开全部按键。
 * 「在位」就是前台应用运行期间的输入模式，主机离开由超时判定，不依赖 USB SOF 检测。
 * 吧唧发出的帧不主动写 USB，只排进出站队列，由主机下一次 ACC 请求的应答捎带。
 * 依赖与 pogo 服务相同：只碰应用输入接口，不碰管理、OTA 与设置。
 */
#include "svc_usb_input.h"

#include <string.h>

#include "acc_host_session.h"
#include "acc_wipe.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "svc_accessory_text.h"
#include "svc_apps_text.h"
#include "svc_ota_transport.h"

static const char *TAG = "usb_input";

enum { POLL_US = 100000, LOST_US = 1000000, RETRY_US = 1000000 };

static SemaphoreHandle_t s_lock;
/* 只由应用 worker 读写。 */
static bool s_app, s_wired;
static int64_t s_next_poll, s_lost_since;
static acc_host_t s_host;
static bool s_listening;
static uint8_t s_queue[SVC_USB_INPUT_QUEUE];
static size_t s_queued;
static uint32_t s_queue_drop;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

/* 队列里只有 acc_frame_encode 产生的完整内帧，长度由 len 字段给出。 */
static size_t frame_size(const uint8_t *frame) { return 4u + frame[3] + 2u; }

static int enqueue(void *ctx, const uint8_t *frame, size_t n)
{
    (void)ctx;
    if (n > sizeof(s_queue) - s_queued) {
        ++s_queue_drop;
        return -1;
    }
    memcpy(s_queue + s_queued, frame, n);
    s_queued += n;
    return 0;
}

/* 出站帧可能带焦点文本，移走后清零。 */
static void drop_front(size_t n)
{
    memmove(s_queue, s_queue + n, s_queued - n);
    s_queued -= n;
    acc_wipe(s_queue + s_queued, n);
}

static void clear_queue(void)
{
    acc_wipe(s_queue, s_queued);
    s_queued = 0;
}

static unsigned queued_frames(void)
{
    unsigned count = 0;
    for (size_t at = 0; at < s_queued; at += frame_size(s_queue + at)) ++count;
    return count;
}

static uint8_t on_text(void *ctx, uint8_t field, const uint8_t *text, uint8_t len)
{
    (void)ctx;
    return svc_apps_text_push(SVC_TEXT_SOURCE_USB, field, text, len);
}

static uint8_t on_edit(void *ctx, uint16_t focus_id, const uint8_t *text, uint16_t len, int16_t caret,
                       uint8_t flags, uint16_t *rev)
{
    (void)ctx;
    return svc_apps_text_edit(SVC_TEXT_SOURCE_USB, focus_id, text, len, caret, flags, rev);
}

/* VENDOR 帧只属于 pogo：没有 on_vendor，USB 上收到直接丢弃。 */
static const acc_host_ops_t s_ops = {.send = enqueue, .on_gamepad = svc_accessory_on_gamepad,
                                     .on_home = svc_accessory_on_home, .on_text = on_text, .on_edit = on_edit};

/* 一次 on_frame 或 tick 之后：新会话丢掉旧会话没取走的帧，WELCOME 排在最前；
 * 离开 ACTIVE 时清空，主机已经不在了。 */
static void settle_locked(acc_host_phase_t before, uint8_t session, size_t queued)
{
    if (s_host.session != session) drop_front(queued);
    else if (before == ACC_HOST_ACTIVE && s_host.phase != ACC_HOST_ACTIVE) clear_queue();
}

/* 结束输入模式：先松开按键，再回到 ABSENT。保留统计和会话编号，字段与焦点随应用一起清除。 */
static void reset_locked(void)
{
    if (s_host.phase == ACC_HOST_ACTIVE && (s_host.hello.caps & ACC_CAP_GAMEPAD))
        svc_accessory_on_gamepad(NULL, &(acc_gamepad_t){0}, false);
    acc_host_stats_t stats = s_host.stats;
    uint8_t session = s_host.session, tx_seq = s_host.tx_seq;
    acc_wipe(&s_host, sizeof(s_host));
    acc_host_init(&s_host, &s_ops);
    s_host.stats = stats;
    s_host.session = session;
    s_host.tx_seq = tx_seq;
    clear_queue();
}

esp_err_t svc_usb_input_init(void)
{
    if (s_lock) return ESP_OK;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    acc_host_init(&s_host, &s_ops);
    return ESP_OK;
}

/* 不持本模块的锁：svc_ota_usb 持接收锁回调 listen。 */
static void wire_up(bool on)
{
    if (on == s_wired) return;
    esp_err_t err = svc_ota_usb_input(on);
    if (err == ESP_OK || !on) {
        s_wired = on;
    } else {
        ESP_LOGW(TAG, "USB input start failed: %s", esp_err_to_name(err));
        s_next_poll = esp_timer_get_time() + RETRY_US;
    }
}

void svc_usb_input_session(bool active)
{
    if (!s_lock) return;
    s_app = active;
    s_lost_since = s_next_poll = 0;
    wire_up(active && usb_serial_jtag_is_connected());
    if (active && !s_wired) s_next_poll = esp_timer_get_time() + POLL_US;
}

void svc_usb_input_poll(void)
{
    if (!s_lock || !s_app) return;
    int64_t now = esp_timer_get_time();
    if (now < s_next_poll) return;
    s_next_poll = now + POLL_US;
    if (usb_serial_jtag_is_connected()) {
        s_lost_since = 0;
        wire_up(true);
    } else if (s_wired) {
        if (!s_lost_since) s_lost_since = now;
        else if (now - s_lost_since >= LOST_US) wire_up(false);
    }
}

void svc_usb_input_listen(bool on)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (on != s_listening) {
        s_listening = on;
        if (on) acc_host_rx_level(&s_host, now_ms(), true);
        else reset_locked();
    }
    xSemaphoreGive(s_lock);
}

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i));
}

size_t svc_usb_input_request(const uint8_t *request, size_t length, uint8_t *reply, size_t capacity)
{
    if (!reply || capacity < SVC_USB_INPUT_REPLY_HEADER) return 0;
    esp_err_t status = ESP_ERR_INVALID_STATE;
    size_t used = SVC_USB_INPUT_REPLY_HEADER;
    unsigned pending = 0;
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (!s_listening) {
            status = ESP_ERR_INVALID_STATE;
        } else if (length && (length < ACC_FRAME_MIN || length > ACC_FRAME_MAX || !request)) {
            status = ESP_ERR_INVALID_SIZE;
        } else {
            status = ESP_OK;
            if (length) {
                acc_host_phase_t before = s_host.phase;
                uint8_t session = s_host.session;
                size_t queued = s_queued;
                acc_host_on_frame(&s_host, now_ms(), request, length);
                settle_locked(before, session, queued);
            }
            while (s_queued) {
                size_t n = frame_size(s_queue);
                if (n > capacity - used) break;
                memcpy(reply + used, s_queue, n);
                used += n;
                drop_front(n);
            }
            pending = queued_frames();
        }
        xSemaphoreGive(s_lock);
    }
    put32(reply, (uint32_t)status);
    reply[4] = (uint8_t)(pending > 255u ? 255u : pending);
    return used;
}

void svc_usb_input_tick(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_listening) {
        acc_host_phase_t before = s_host.phase;
        uint8_t session = s_host.session;
        size_t queued = s_queued;
        acc_host_tick(&s_host, now_ms());
        settle_locked(before, session, queued);
    }
    xSemaphoreGive(s_lock);
}

bool svc_usb_input_active(void)
{
    if (!s_lock) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool active = s_listening && s_host.phase == ACC_HOST_ACTIVE;
    xSemaphoreGive(s_lock);
    return active;
}

int svc_usb_input_set_prompt(const acc_prompt_t *prompt)
{
    if (!s_lock) return -2;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int result = acc_host_set_prompt(&s_host, prompt);
    xSemaphoreGive(s_lock);
    return result;
}

int svc_usb_input_focus(const acc_focus_meta_t *meta, const uint8_t *text, uint16_t len, int16_t caret)
{
    if (!s_lock) return -2;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int result = acc_host_focus(&s_host, meta, text, len, caret);
    if (!result && !(s_listening && acc_host_focus_ready(&s_host))) result = -2;
    xSemaphoreGive(s_lock);
    return result;
}

void svc_usb_input_text_set(uint16_t rev, const uint8_t *text, uint16_t len, int16_t caret)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    (void)acc_host_text_set(&s_host, rev, text, len, caret);
    xSemaphoreGive(s_lock);
}

void svc_usb_input_blur(uint16_t rev)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    acc_host_blur(&s_host, rev);
    xSemaphoreGive(s_lock);
}

void svc_usb_input_clear_prompts(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    acc_host_blur(&s_host, 0);
    acc_host_clear_prompts(&s_host);
    xSemaphoreGive(s_lock);
}

esp_err_t svc_usb_input_stats_get(svc_usb_input_stats_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const acc_host_stats_t *st = &s_host.stats;
    *out = (svc_usb_input_stats_t){
        .phase = s_host.phase, .crc_err = st->crc_err, .len_err = st->len_err, .ver_err = st->ver_err,
        .unknown_type = st->unknown_type, .seq_gap = st->seq_gap, .rate_drop = st->rate_drop,
        .queue_drop = s_queue_drop,
    };
    xSemaphoreGive(s_lock);
    return ESP_OK;
}
