#include "svc_link_protocol.h"
#include "acc_host_session.h"
#include "ble_acc.h"
#include "svc_accessory_text.h"
#include "svc_apps_text.h"
#include "svc_transfer_internal.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdatomic.h>

enum { CLOSED, ADVERTISING, AUTHENTICATED, ACTIVE };
enum { IDLE_US = 120000000, RETRY_US = 1000000, BLUR_CLOSE_US = 1000000 };
static const char *TAG = "svc_link";

/* UI 退出和 worker 开窗通过同一把锁交接所有权。NimBLE 回调只取协议锁；
 * 等待控制器停止时必须释放协议锁，让 host 可以处理最后的断连。 */
static SemaphoreHandle_t s_lifecycle, s_protocol;
static bool s_owned;
static uint32_t s_session;
static int64_t s_retry_at;
static acc_host_t s_host;
static int32_t s_status;
static int64_t s_deadline;
static esp_timer_handle_t s_timer, s_close_timer;
static atomic_bool s_pending;
/* 焦点自动打开的窗口：blur 后等最后的 EDIT_ACK/FOCUS 发出再关闭。
 * 应用显式 link_open 的窗口不随焦点关闭。 */
static bool s_focus_owned;
static int64_t s_close_at;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void status_locked(int32_t status)
{
    if (status == s_status) return;
    s_status = status;
    svc_apps_link_changed(status);
}

static void timeout(void *ctx)
{
    (void)ctx;
    atomic_store(&s_pending, true);
}

static void advertising_locked(void)
{
    s_deadline = esp_timer_get_time() + IDLE_US;
    if (esp_timer_start_once(s_timer, IDLE_US) != ESP_OK) {
        /* 无法计时也要由 worker 收回广播。 */
        s_deadline = esp_timer_get_time();
        atomic_store(&s_pending, true);
    }
    status_locked(ADVERTISING);
}

static void on_link(void *ctx, bool up)
{
    (void)ctx;
    xSemaphoreTake(s_protocol, portMAX_DELAY);
    if (up && s_status == ADVERTISING) {
        (void)esp_timer_stop(s_timer);
        acc_host_link(&s_host, now_ms(), true);
        status_locked(AUTHENTICATED);
    } else if (!up && s_status >= AUTHENTICATED) {
        acc_host_link(&s_host, now_ms(), false);
        advertising_locked();
    }
    xSemaphoreGive(s_protocol);
}

static void on_frame(void *ctx, const uint8_t *frame, size_t len)
{
    (void)ctx;
    xSemaphoreTake(s_protocol, portMAX_DELAY);
    if (s_status >= AUTHENTICATED) {
        acc_host_on_frame(&s_host, now_ms(), frame, len);
        status_locked(s_host.phase == ACC_HOST_ACTIVE ? ACTIVE : AUTHENTICATED);
    }
    xSemaphoreGive(s_protocol);
}

static int send_frame(void *ctx, const uint8_t *frame, size_t len)
{
    (void)ctx;
    return ble_acc_send(frame, len);
}

static uint8_t on_text(void *ctx, uint8_t field, const uint8_t *text, uint8_t len)
{
    (void)ctx;
    return svc_apps_text_push(1, field, text, len);
}

static uint8_t on_edit(void *ctx, uint16_t focus_id, const uint8_t *text, uint16_t len, int16_t caret, uint8_t flags, uint16_t *rev)
{
    (void)ctx;
    return svc_apps_text_edit(1, focus_id, text, len, caret, flags, rev);
}

esp_err_t svc_link_start(void)
{
    if (s_lifecycle) return ESP_OK;
    s_lifecycle = xSemaphoreCreateMutex();
    s_protocol = xSemaphoreCreateMutex();
    esp_err_t err = ESP_ERR_NO_MEM;
    if (!s_lifecycle || !s_protocol) goto fail;
    const esp_timer_create_args_t timer_args = {.callback = timeout, .name = "input_idle"};
    err = esp_timer_create(&timer_args, &s_timer);
    if (err != ESP_OK) goto fail;
    const esp_timer_create_args_t close_args = {.callback = timeout, .name = "input_blur"};
    err = esp_timer_create(&close_args, &s_close_timer);
    if (err != ESP_OK) {
        (void)esp_timer_delete(s_timer);
        s_timer = NULL;
        goto fail;
    }
    static const acc_host_ops_t host_ops = {.send = send_frame, .on_text = on_text, .on_edit = on_edit,
        .on_gamepad = svc_accessory_on_gamepad, .on_home = svc_accessory_on_home};
    acc_host_init_link(&s_host, &host_ops);
    err = ble_acc_configure(&(ble_acc_ops_t){.on_link = on_link, .on_frame = on_frame});
    if (err == ESP_OK) return ESP_OK;
    (void)esp_timer_delete(s_timer);
    (void)esp_timer_delete(s_close_timer);
    s_timer = s_close_timer = NULL;
fail:
    if (s_protocol) vSemaphoreDelete(s_protocol);
    if (s_lifecycle) vSemaphoreDelete(s_lifecycle);
    s_protocol = s_lifecycle = NULL;
    return err;
}

/* 生命周期锁已持有。 */
static int32_t open_locked(void)
{
    if (!s_session) return -1;
    if (s_owned) return s_retry_at ? -2 : 0;
    if (!ble_acc_has_bond() || svc_transfer_open_input() != ESP_OK) return -2;
    s_owned = true;
    xSemaphoreTake(s_protocol, portMAX_DELAY);
    if (ble_acc_arm(true)) {
        acc_host_link(&s_host, now_ms(), true);
        status_locked(AUTHENTICATED);
    } else {
        advertising_locked();
    }
    xSemaphoreGive(s_protocol);
    return 0;
}

static void cancel_close_locked(void)
{
    if (!s_close_at) return;
    s_close_at = 0;
    if (s_close_timer) (void)esp_timer_stop(s_close_timer);
}

int32_t svc_link_open(uint32_t flags)
{
    if (flags != 1) return -1;
    if (!s_lifecycle) return -2;
    xSemaphoreTake(s_lifecycle, portMAX_DELAY);
    int32_t result = open_locked();
    if (!result) {
        s_focus_owned = false;
        cancel_close_locked();
    }
    xSemaphoreGive(s_lifecycle);
    return result;
}

/* 两把锁均已持有。只解除输入与会话，调用方释放协议锁后再停控制器。 */
static void disarm_locked(void)
{
    (void)ble_acc_arm(false);
    (void)esp_timer_stop(s_timer);
    acc_host_link(&s_host, now_ms(), false);
    status_locked(CLOSED);
}

static void release_radio(void)
{
    esp_err_t err = svc_transfer_close_input();
    if (err == ESP_OK) {
        s_owned = false;
        s_retry_at = 0;
    } else {
        s_retry_at = esp_timer_get_time() + RETRY_US;
        atomic_store(&s_pending, true);
        ESP_LOGW(TAG, "input window close failed: %s", esp_err_to_name(err));
    }
}

static void close_locked(void)
{
    s_focus_owned = false;
    cancel_close_locked();
    if (!s_owned) return;
    xSemaphoreTake(s_protocol, portMAX_DELAY);
    disarm_locked();
    xSemaphoreGive(s_protocol);
    release_radio();
}

void svc_link_close(void)
{
    if (!s_lifecycle) return;
    xSemaphoreTake(s_lifecycle, portMAX_DELAY);
    close_locked();
    xSemaphoreGive(s_lifecycle);
}

void svc_link_poll(void)
{
    if (!atomic_exchange(&s_pending, false)) return;
    xSemaphoreTake(s_lifecycle, portMAX_DELAY);
    if (s_owned && s_focus_owned && s_close_at && esp_timer_get_time() + 10000 >= s_close_at) close_locked();
    if (s_owned) {
        int64_t now = esp_timer_get_time();
        xSemaphoreTake(s_protocol, portMAX_DELAY);
        bool expire = s_status == ADVERTISING && now >= s_deadline;
        if (expire) disarm_locked();
        xSemaphoreGive(s_protocol);
        if (expire || (s_retry_at && now >= s_retry_at)) release_radio();
        else if (s_retry_at) atomic_store(&s_pending, true);
    }
    xSemaphoreGive(s_lifecycle);
}

int32_t svc_link_status(void)
{
    if (!s_protocol) return CLOSED;
    xSemaphoreTake(s_protocol, portMAX_DELAY);
    int32_t status = s_status;
    xSemaphoreGive(s_protocol);
    return status;
}

int svc_link_set_prompt(const acc_prompt_t *prompt)
{
    if (!s_lifecycle) return -2;
    xSemaphoreTake(s_lifecycle, portMAX_DELAY);
    int result = -2;
    if (s_session) {
        xSemaphoreTake(s_protocol, portMAX_DELAY);
        result = acc_host_set_prompt(&s_host, prompt);
        xSemaphoreGive(s_protocol);
    }
    xSemaphoreGive(s_lifecycle);
    return result;
}

#if CONFIG_MAGIE_EEDB
int32_t svc_link_focus(const acc_focus_meta_t *meta, const uint8_t *text, uint16_t len, int16_t caret, bool auto_open)
#else
int32_t svc_link_focus(const acc_focus_meta_t *meta, const uint8_t *text, uint16_t len, int16_t caret)
#endif
{
    if (!s_lifecycle) return -2;
    xSemaphoreTake(s_lifecycle, portMAX_DELAY);
    int32_t result = -2;
    if (s_session) {
        cancel_close_locked();
        if (!s_owned
#if CONFIG_MAGIE_EEDB
            && auto_open
#endif
            && !open_locked()) s_focus_owned = true;
        xSemaphoreTake(s_protocol, portMAX_DELAY);
        int stored = acc_host_focus(&s_host, meta, text, len, caret);
        xSemaphoreGive(s_protocol);
        result = stored ? -1 : (s_owned && !s_retry_at ? 0 : -2);
    }
    xSemaphoreGive(s_lifecycle);
    return result;
}

void svc_link_text_set(uint16_t rev, const uint8_t *text, uint16_t len, int16_t caret)
{
    if (!s_protocol) return;
    xSemaphoreTake(s_protocol, portMAX_DELAY);
    (void)acc_host_text_set(&s_host, rev, text, len, caret);
    xSemaphoreGive(s_protocol);
}

void svc_link_blur(uint16_t rev)
{
    if (!s_lifecycle) return;
    xSemaphoreTake(s_lifecycle, portMAX_DELAY);
    xSemaphoreTake(s_protocol, portMAX_DELAY);
    acc_host_blur(&s_host, rev);
    xSemaphoreGive(s_protocol);
    if (s_owned && s_focus_owned) {
        s_close_at = esp_timer_get_time() + BLUR_CLOSE_US;
        if (esp_timer_start_once(s_close_timer, BLUR_CLOSE_US) != ESP_OK) atomic_store(&s_pending, true);
    }
    xSemaphoreGive(s_lifecycle);
}

void svc_link_clear_prompts(void)
{
    if (!s_protocol) return;
    xSemaphoreTake(s_protocol, portMAX_DELAY);
    acc_host_blur(&s_host, 0);
    acc_host_clear_prompts(&s_host);
    xSemaphoreGive(s_protocol);
}

void svc_link_set_session(uint32_t session)
{
    if (!s_lifecycle) return;
    xSemaphoreTake(s_lifecycle, portMAX_DELAY);
    if (s_session && s_session != session) {
        close_locked();
        svc_link_clear_prompts();
    }
    s_session = session;
    xSemaphoreGive(s_lifecycle);
}

void svc_link_end_session(uint32_t session)
{
    if (!s_lifecycle) return;
    xSemaphoreTake(s_lifecycle, portMAX_DELAY);
    if (!session || session == s_session) {
        s_session = 0;
        close_locked();
        svc_link_clear_prompts();
    }
    xSemaphoreGive(s_lifecycle);
}
