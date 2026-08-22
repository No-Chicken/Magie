#include "app_bridge.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"

ESP_EVENT_DEFINE_BASE(APP_EVENTS);

static const char *TAG = "app_bridge";

#define APP_UI_QUEUE_LEN 16

static QueueHandle_t s_ui_queue = NULL;
static bool s_initialized = false;

/* 通道 3。快照锁保护的所有东西都在这个结构体里，外面没有——用「装在一起」来表达，
   胜过写一条要靠人信守的注释。

   所有快照共用一把锁：它们由不同任务发布，但每次持锁都只是一次结构体拷贝，竞争小到
   测不出来，分两把锁只会多一个能出错的地方。

   motion 结构体 28 字节，所以不加锁的话读者可能读到半个旧采样加半个新采样——一个
   从未存在过的加速度向量，对靠倾斜控制的游戏来说会表现为一次抽动。

   两个值保持各自独立的字段和各自的 valid 标志，而不是合成一个发布结构体，因为它们
   不是同时变有效的：motion 在开机后约 16 ms 落地，battery 约 5 s。共用一个 valid
   标志的话，要么让游戏等 PMIC，要么把「逐字段判断」推给每一个消费者。 */
static struct {
    SemaphoreHandle_t lock;
    app_motion_t      motion;
    bool              motion_valid;
    app_battery_t     battery;
    bool              battery_valid;
} s_snap;

/* 下面这些临界区之所以便宜，靠两条规则，而且编译器一条也查不出来：
     1. 会阻塞的东西不许进锁——不许访问总线，不许 ESP_LOGx（那是一次 UART 写），
        不许分配内存。只有一次结构体拷贝，别无他物。
     2. 谁也不许先拿快照锁再去取显示锁。读者本来就是持着显示锁在跑的（它们从
        lv_timer 里被调用），反过来的顺序会闭合成一个死锁环。

   SNAP_LOCK_TIMEOUT_MS 是规则 1 的安全网，不是调优参数：一次结构体拷贝是微秒级，
   2 ms 已是任何正常等待的几百倍。它存在的意义是让「规则 1 被破坏」退化成丢一个采样，
   而不是卡住屏幕——读者跑在 LVGL 任务里，在那里用 portMAX_DELAY 会让屏幕冻结到
   违规者放锁为止。

   在这条通道上失败是安全的，队列上则不然：生产者本来就是覆盖写（下一个 IMU 采样
   约 17 ms 后就到），少读一轮的读者会继续画上一个值再画 50 ms。这正是「最新值」
   的语义——丢弃本来就是这条通道该做的事。 */
#define SNAP_LOCK_TIMEOUT_MS 2

static bool snap_lock(void)
{
    if (xSemaphoreTake(s_snap.lock, pdMS_TO_TICKS(SNAP_LOCK_TIMEOUT_MS)) == pdTRUE) {
        return true;
    }

    /* 只警告一次，不是每次都警告。超时意味着规则 1 被破坏了，值得看见——但按 IMU 的
       频率打会淹掉日志，而且 ESP_LOGx 会阻塞在 UART 上，反而加重它正在报告的那个
       卡顿。这里能安全地打日志，只因为此刻并没有持锁。 */
    static bool warned = false;
    if (!warned) {
        warned = true;
        ESP_LOGW(TAG, "snapshot lock held >%d ms -- a blocking call got inside it?",
                 SNAP_LOCK_TIMEOUT_MS);
    }
    return false;
}

esp_err_t app_bridge_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    s_ui_queue = xQueueCreate(APP_UI_QUEUE_LEN, sizeof(app_ui_msg_t));
    if (!s_ui_queue) {
        ESP_LOGE(TAG, "failed to create UI queue");
        return ESP_ERR_NO_MEM;
    }

    s_snap.lock = xSemaphoreCreateMutex();
    if (!s_snap.lock) {
        vQueueDelete(s_ui_queue);
        s_ui_queue = NULL;
        ESP_LOGE(TAG, "failed to create snapshot lock");
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        /* INVALID_STATE 只是说默认 loop 已经存在了。 */
        ESP_LOGE(TAG, "event loop create failed: %s", esp_err_to_name(err));
        return err;
    }

    s_initialized = true;
    return ESP_OK;
}

esp_err_t app_ui_post(const app_ui_msg_t *msg)
{
    if (!s_ui_queue || !msg) {
        return ESP_ERR_INVALID_STATE;
    }
    return xQueueSend(s_ui_queue, msg, 0) == pdTRUE ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t app_ui_receive(app_ui_msg_t *msg, uint32_t ticks_to_wait)
{
    if (!s_ui_queue || !msg) {
        return ESP_ERR_INVALID_STATE;
    }
    return xQueueReceive(s_ui_queue, msg, ticks_to_wait) == pdTRUE
               ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_event_post(app_event_id_t id, const void *data, size_t data_size)
{
    return esp_event_post(APP_EVENTS, id, (void *)data, data_size, 0);
}

esp_err_t app_event_handler_register(app_event_id_t id,
                                     esp_event_handler_t handler, void *arg)
{
    return esp_event_handler_register(APP_EVENTS, id, handler, arg);
}

esp_err_t app_snapshot_motion_publish(const app_motion_t *sample)
{
    if (!s_snap.lock || !sample) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snap_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    s_snap.motion       = *sample;
    s_snap.motion_valid = true;
    xSemaphoreGive(s_snap.lock);
    return ESP_OK;
}

esp_err_t app_snapshot_motion_get(app_motion_t *out)
{
    if (!s_snap.lock || !out) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snap_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    bool valid = s_snap.motion_valid;
    if (valid) {
        *out = s_snap.motion;
    }
    xSemaphoreGive(s_snap.lock);
    return valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t app_snapshot_battery_publish(const app_battery_t *sample)
{
    if (!s_snap.lock || !sample) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snap_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    s_snap.battery       = *sample;
    s_snap.battery_valid = true;
    xSemaphoreGive(s_snap.lock);
    return ESP_OK;
}

esp_err_t app_snapshot_battery_get(app_battery_t *out)
{
    if (!s_snap.lock || !out) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!snap_lock()) {
        return ESP_ERR_TIMEOUT;
    }
    bool valid = s_snap.battery_valid;
    if (valid) {
        *out = s_snap.battery;
    }
    xSemaphoreGive(s_snap.lock);
    return valid ? ESP_OK : ESP_ERR_NOT_FOUND;
}
