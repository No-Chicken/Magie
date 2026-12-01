/*
 * pogo 外设服务：一个任务驱动 acc_host 会话。
 *
 * ABSENT 时等 RX 上升沿中断；其余状态读 UART，每 10 ms 采一次 RX 电平并调用
 * acc_host_tick。依赖只限 acc_proto、svc_apps 的输入接口、app 事件和 BSP：
 * 外设是物理接触即可接入的通道，碰不到管理、OTA 与设置。
 */
#include "svc_accessory.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "acc_host_session.h"
#include "acc_wipe.h"
#include "app_bridge.h"
#include "bsp_acc_port.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "svc_apps.h"
#include "svc_acc_inbox.h"
#include "svc_accessory_text.h"
#include "svc_apps_text.h"

static const char *TAG = "svc_acc";

#define ACC_BAUD    115200u
#define ACC_TICK_MS 10u

static TaskHandle_t s_task;
static SemaphoreHandle_t s_lock;   /* 串行化协议处理、统计读取和出厂测试切换 */
static acc_host_t s_host;
static acc_uart_rx_t s_rx;
static bool s_hwtest_active;
static uint32_t s_rx_generation;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void IRAM_ATTR on_rise(void *arg)
{
    (void)arg;
    TaskHandle_t task = s_task;
    if (!task) return;
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(task, &woken);
    portYIELD_FROM_ISR(woken);
}

static int send_frame(void *ctx, const uint8_t *frame, size_t n)
{
    (void)ctx;
    uint8_t wire[ACC_WIRE_MAX];
    size_t len = acc_cobs_encode(frame, n, wire);
    wire[len++] = 0;
    return bsp_acc_port_write(wire, len) == ESP_OK ? 0 : -1;
}

void svc_accessory_on_gamepad(void *ctx, const acc_gamepad_t *pad, bool connected)
{
    (void)ctx;
    int32_t sticks = (int32_t)((uint32_t)(uint8_t)pad->lx | (uint32_t)(uint8_t)pad->ly << 8 |
                               (uint32_t)(uint8_t)pad->rx << 16 | (uint32_t)(uint8_t)pad->ry << 24);
    int32_t arg = pad->lt | pad->rt << 8 | (connected ? 1 << 16 : 0);
    esp_err_t err = svc_apps_gamepad(pad->buttons, sticks, arg);
    if (err != ESP_OK) ESP_LOGW(TAG, "gamepad dropped: %s", esp_err_to_name(err));
}

void svc_accessory_on_home(void *ctx)
{
    (void)ctx;
    /* 停止当前子应用；没有子应用在运行时忽略（v1 不做界面导航）。 */
    svc_apps_status_t status;
    if (svc_apps_status_get(&status) != ESP_OK || status.state != SVC_APPS_RUNNING) return;
    (void)app_event_post(svc_apps_user_key_owned() ? APP_EVT_BUTTON_LONG : APP_EVT_BUTTON_SHORT, NULL, 0);
}

/* RX is written by the accessory task under s_lock. The separate current
 * packet belongs to the TinyRT worker for exactly one event callback. */
static svc_acc_inbox_t inbox;
static svc_acc_packet_t current;
static bool readable;

static void on_vendor(void *ctx, uint8_t type, const uint8_t *payload, uint8_t len)
{
    (void)ctx;
    svc_acc_inbox_push(&inbox, type, payload, len);
}

static uint8_t on_text(void *ctx, uint8_t field, const uint8_t *text, uint8_t len)
{
    (void)ctx;
    return svc_apps_text_push(0, field, text, len);
}

static uint8_t on_edit(void *ctx, uint16_t focus_id, const uint8_t *text, uint16_t len, int16_t caret, uint8_t flags, uint16_t *rev)
{
    (void)ctx;
    return svc_apps_text_edit(0, focus_id, text, len, caret, flags, rev);
}

static const acc_host_ops_t s_ops = {send_frame, svc_accessory_on_gamepad,
                                     svc_accessory_on_home, NULL, on_vendor, on_text, on_edit};

int svc_accessory_set_prompt(const acc_prompt_t *prompt)
{
    if (!s_lock) return -2;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int result = acc_host_set_prompt(&s_host, prompt);
    xSemaphoreGive(s_lock);
    return result;
}

int svc_accessory_focus(const acc_focus_meta_t *meta, const uint8_t *text, uint16_t len, int16_t caret)
{
    if (!s_lock) return -2;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int result = acc_host_focus(&s_host, meta, text, len, caret);
    if (!result && !acc_host_focus_ready(&s_host)) result = -2;
    xSemaphoreGive(s_lock);
    return result;
}

void svc_accessory_text_set(uint16_t rev, const uint8_t *text, uint16_t len, int16_t caret)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    (void)acc_host_text_set(&s_host, rev, text, len, caret);
    xSemaphoreGive(s_lock);
}

void svc_accessory_blur(uint16_t rev)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    acc_host_blur(&s_host, rev);
    xSemaphoreGive(s_lock);
}

void svc_accessory_clear_prompts(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    acc_host_blur(&s_host, 0);
    acc_host_clear_prompts(&s_host);
    xSemaphoreGive(s_lock);
}

void svc_accessory_begin_text_session(uint32_t session)
{
    if (!s_lock) {
        svc_apps_text_activate(session);
        return;
    }
    /* 新应用不能接收上一个应用的尾片，也不能接收交接前已读出的整帧。 */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ++s_rx_generation;
    acc_host_blur(&s_host, 0);
    acc_host_clear_prompts(&s_host);
    if (s_rx.n) {
        acc_wipe(s_rx.buf, s_rx.n);
        s_rx.n = 0;
        s_rx.discarding = true;
    }
    if (!s_hwtest_active && s_host.phase == ACC_HOST_ACTIVE)
        (void)bsp_acc_port_flush();
    svc_apps_text_activate(session);
    xSemaphoreGive(s_lock);
}

void svc_accessory_guest_session(bool enable)
{
    readable = false;
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    inbox.head = inbox.count = 0;
    inbox.enabled = enable;
    xSemaphoreGive(s_lock);
}

bool svc_accessory_guest_next(int32_t *type, int32_t *len)
{
    readable = false;
    if (!s_lock) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    readable = svc_acc_inbox_pop(&inbox, &current);
    if (readable) {
        *type = current.type;
        *len = current.len;
    }
    xSemaphoreGive(s_lock);
    return readable;
}

void svc_accessory_guest_finish(void) { readable = false; }

int32_t svc_accessory_guest_read(void *dst, uint32_t capacity)
{
    return svc_acc_packet_read(&current, &readable, dst, capacity);
}

int32_t svc_accessory_guest_send(uint32_t type, const void *src, uint32_t len)
{
    if (!acc_vendor_type(type) || len > ACC_PAYLOAD_MAX || (len && !src)) return -1;
    if (!s_lock) return -2;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int32_t result = acc_host_send_vendor(&s_host, now_ms(), type, src, len);
    xSemaphoreGive(s_lock);
    return result;
}

esp_err_t svc_accessory_hwtest_set_active(bool active)
{
    if (!s_task) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = active != s_hwtest_active;
    esp_err_t err = ESP_OK;
    if (changed && active) {
        err = bsp_acc_port_watch(false);
        if (err == ESP_OK) {
            s_hwtest_active = true;
            ++s_rx_generation;
            if (s_host.phase == ACC_HOST_ACTIVE) svc_accessory_on_gamepad(NULL, &(acc_gamepad_t){0}, false);
            /* 稳态从 ABSENT 重新握手，保留累计统计和会话编号。 */
            acc_host_stats_t stats = s_host.stats;
            uint8_t session = s_host.session;
            uint8_t tx_seq = s_host.tx_seq;
            acc_host_init(&s_host, &s_ops);
            s_host.stats = stats;
            s_host.session = session;
            s_host.tx_seq = tx_seq;
            inbox.count = 0;
        }
    } else if (changed) {
        err = bsp_acc_port_tx_hold_low(false);
        if (err == ESP_OK) {
            s_hwtest_active = false;
            acc_host_rx_level(&s_host, now_ms(), bsp_acc_port_rx_high());
        }
    }
    xSemaphoreGive(s_lock);
    if (changed) xTaskNotifyGive(s_task);
    return err;
}

esp_err_t svc_accessory_hwtest_tx_low(bool low)
{
    if (!s_task) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = s_hwtest_active ? bsp_acc_port_tx_hold_low(low) : ESP_ERR_INVALID_STATE;
    xSemaphoreGive(s_lock);
    return err;
}

static bool phase_changed(acc_host_phase_t from, acc_host_phase_t to)
{
    if (to == ACC_HOST_ABSENT) {
        (void)bsp_acc_port_watch(true);
        ESP_LOGI(TAG, "absent");
        return true;
    }
    if (from == ACC_HOST_ABSENT) {
        /* 进入收发前关掉边沿中断（否则每个比特都触发），并丢掉未插入时的 break 字节。 */
        esp_err_t err = bsp_acc_port_watch(false);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "UART sleep protection failed: %s", esp_err_to_name(err));
            return false;
        }
        (void)bsp_acc_port_flush();
        s_rx.n = 0;
        s_rx.discarding = false;
    }
    if (to == ACC_HOST_ACTIVE) {
        const acc_hello_t *h = &s_host.hello;
        ESP_LOGI(TAG, "connected session=%u vid=0x%04x pid=0x%04x fw=0x%04x buttons=0x%08lx axes=0x%02x name=%s",
                 s_host.session, h->vendor_id, h->product_id, h->fw_version,
                 (unsigned long)h->buttons_present, h->axes_present, h->name);
    } else {
        ESP_LOGI(TAG, "waiting for HELLO");
    }
    return true;
}

static void accessory_task(void *arg)
{
    (void)arg;

    uint32_t last_tick = now_ms();
    uint8_t buf[64], frame[ACC_FRAME_MAX];
    while (true) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        bool testing = s_hwtest_active;
        uint32_t generation = s_rx_generation;
        acc_host_phase_t before = s_host.phase;
        TickType_t delay = portMAX_DELAY;
        if (!testing && before == ACC_HOST_ABSENT) {
            /* 噪声脉冲可能没有触发 phase_changed：每次 ABSENT 等待前重臂，
               RX 回低也在这里释放在位消抖期间持有的防休眠锁。 */
            esp_err_t err = bsp_acc_port_watch(true);
            delay = pdMS_TO_TICKS(err == ESP_OK && !s_host.rx_high ? 1000 : ACC_TICK_MS);
        }
        xSemaphoreGive(s_lock);

        int n = 0;
        if (testing || before == ACC_HOST_ABSENT) {
            (void)ulTaskNotifyTake(pdTRUE, delay);
        } else {
            n = bsp_acc_port_read(buf, sizeof(buf), ACC_TICK_MS);
        }

        xSemaphoreTake(s_lock, portMAX_DELAY);
        /* 等待时可能进出测试页，丢弃交接前读到的数据。 */
        if (s_hwtest_active || generation != s_rx_generation) {
            if (n > 0) acc_wipe(buf, (size_t)n);
            xSemaphoreGive(s_lock);
            continue;
        }
        uint32_t now = now_ms();
        acc_host_rx_level(&s_host, now, bsp_acc_port_rx_high());
        for (int i = 0; i < n; i++) {
            size_t len = acc_uart_rx_feed(&s_rx, buf[i], frame);
            if (len) {
                uint8_t previous_session = s_host.session;
                acc_host_on_frame(&s_host, now, frame, len);
                acc_wipe(frame, len);
                if (s_host.phase != ACC_HOST_ACTIVE || previous_session != s_host.session) inbox.count = 0;
            }
        }
        if (n > 0) acc_wipe(buf, (size_t)n);
        if (now - last_tick >= ACC_TICK_MS || s_host.phase == ACC_HOST_ABSENT) {
            last_tick = now;
            acc_host_tick(&s_host, now);
        }
        if (s_host.phase != ACC_HOST_ACTIVE) inbox.count = 0;
        acc_host_phase_t after = s_host.phase;
        if (after != before && !phase_changed(before, after)) {
            /* 未取得 UART 防休眠保护时不进入收发，下一轮重新确认在位。 */
            s_host.phase = ACC_HOST_ABSENT;
        }
        xSemaphoreGive(s_lock);
    }
}

esp_err_t svc_accessory_start(void)
{
    if (s_task) return ESP_OK;
    /* 边沿中断要到任务里 watch(true) 才打开，此时 s_task 已经有效。 */
    esp_err_t err = bsp_acc_port_init(ACC_BAUD, on_rise, NULL);
    if (err != ESP_OK) return err;
    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    acc_host_init(&s_host, &s_ops);
    /* 开机时外设可能早已插着，先读取在位电平。 */
    acc_host_rx_level(&s_host, now_ms(), bsp_acc_port_rx_high());
    /* 优先级高于 svc_apps worker（4），一帧收完后尽快处理。 */
    if (xTaskCreate(accessory_task, "accessory", 4096, NULL, 5, &s_task) != pdPASS) {
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t svc_accessory_stats_get(svc_accessory_stats_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const acc_host_stats_t *st = &s_host.stats;
    *out = (svc_accessory_stats_t){
        .phase = s_host.phase, .crc_err = st->crc_err, .len_err = st->len_err, .ver_err = st->ver_err,
        .unknown_type = st->unknown_type, .seq_gap = st->seq_gap, .rate_drop = st->rate_drop,
        .overflow = s_rx.overflows, .cobs_err = s_rx.cobs_errors,
    };
    xSemaphoreGive(s_lock);
    return ESP_OK;
}
