#include "svc_ota.h"

#include <inttypes.h>
#include <string.h>

#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "ble_ota.h"
/* 素材 sink 的来源。走组件内部头而不是 include/svc_assets.h：sink 是协议层类型，
   公开头不该暴露它（svc 的 CMakeLists 把 ble_ota 放 PRIV_REQUIRES 就是为了这个）。*/
#include "svc_assets_internal.h"
#include "svc_apps_internal.h"
#include "svc_apps.h"

static const char *TAG = "svc_ota";

/*
 * 状态由 s_lock 保护：写入路径跑在 NimBLE host 任务里（sink 回调），
 * 而读取路径跑在 LVGL 任务里（OTA 页的定时器）。不赌结构体访问的原子性——
 * received 和 state 必须一起被看到，否则 UI 会画出「已完成但进度 60%」这种
 * 自相矛盾的中间态。
 */
static SemaphoreHandle_t s_lock;
static bool s_ready;

static svc_ota_state_t s_state = SVC_OTA_STATE_IDLE;
static uint32_t  s_received;
static uint32_t  s_total;
static int64_t s_started_us;
static esp_err_t s_err = ESP_OK;

/* esp_ota 的写入游标。只被 NimBLE host 任务碰（三个 sink 回调都在那儿跑），
   但仍然放在锁内一起改，因为 s_handle 是否有效和 s_state 必须一致。 */
static esp_ota_handle_t     s_handle;
static const esp_partition_t *s_target;

/* ---------------- 内部：状态更新 ---------------- */

static void state_set(svc_ota_state_t state, esp_err_t err)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = state;
    s_err   = err;
    xSemaphoreGive(s_lock);
}

/*
 * 关掉写入游标。abort 而不是 end：esp_ota_end() 会去校验镜像并可能把它标成可用，
 * 而这里的语义是「这次不算」。
 *
 * 必须在持锁状态下调用。
 */
static void handle_discard_locked(void)
{
    if (s_handle != 0) {
        esp_ota_abort(s_handle);
        s_handle = 0;
    }
    s_target = NULL;
}

/* ---------------- ble_ota 的 sink：字节从这里进来 ---------------- */

static esp_err_t sink_begin(void *ctx, uint32_t total_len)
{
    svc_apps_stop(0);
    (void)ctx;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_started_us = esp_timer_get_time();
    s_received = 0;
    s_total = total_len;
    s_state = SVC_OTA_STATE_RECEIVING;
    s_err = ESP_OK;
    xSemaphoreGive(s_lock);

    /* 写哪个槽由 IDF 决定：esp_ota_get_next_update_partition(NULL) 返回「不是当前
       正在跑的那个」ota_N。刻意不自己挑分区——现在跑在哪个槽是运行时才知道的
       （取决于上次升级到了哪边），写死一个必然会在第二次升级时把自己覆盖掉。 */
    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    if (target == NULL) {
        ESP_LOGE(TAG, "no OTA slot available (partition table without ota_0/ota_1?)");
        state_set(SVC_OTA_STATE_FAILED, ESP_ERR_NOT_FOUND);
        return ESP_ERR_NOT_FOUND;
    }

    /* 长度未知时传 OTA_WITH_SEQUENTIAL_WRITES：让 IDF 边写边擦，而不是一开始就
       擦掉整个 4 MB 分区。擦 4 MB 要好几秒，那期间对端已经在等 ACK 了。 */
    size_t image_size = (total_len > 0) ? (size_t)total_len : OTA_WITH_SEQUENTIAL_WRITES;

    esp_ota_handle_t handle = 0;
    esp_err_t err = esp_ota_begin(target, image_size, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(err));
        state_set(SVC_OTA_STATE_FAILED, err);
        return err;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_handle   = handle;
    s_target   = target;
    s_received = 0;
    s_total    = total_len;
    s_state    = SVC_OTA_STATE_RECEIVING;
    s_err      = ESP_OK;
    xSemaphoreGive(s_lock);

    ESP_LOGI(TAG, "writing to '%s' (offset 0x%" PRIx32 ", %" PRIu32 " bytes announced)",
             target->label, target->address, total_len);
    return ESP_OK;
}

static esp_err_t sink_write(void *ctx, const void *data, size_t len)
{
    (void)ctx;

    /* 先在锁外把 handle 取出来：esp_ota_write() 会同步擦写 flash，几十毫秒的量级，
       整段持锁会让 LVGL 任务的进度读取跟着卡。写入本身只有这一个生产者（NimBLE
       host 任务），所以锁外用这个 handle 是安全的。 */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_ota_handle_t handle = s_handle;
    xSemaphoreGive(s_lock);

    if (handle == 0) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = esp_ota_write(handle, data, len);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_write failed: %s", esp_err_to_name(err));
        xSemaphoreTake(s_lock, portMAX_DELAY);
        handle_discard_locked();
        s_state = SVC_OTA_STATE_FAILED;
        s_err   = err;
        xSemaphoreGive(s_lock);
        return err;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_received += len;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

static esp_err_t sink_finish(void *ctx)
{
    (void)ctx;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_ota_handle_t handle = s_handle;
    const esp_partition_t *target = s_target;
    uint32_t received = s_received;
    /* 立刻清掉游标：下面无论成败，这个 handle 都不再可用（esp_ota_end 已经消耗掉
       它了），留着会让后续的 write 写进一个已关闭的 handle。 */
    s_handle = 0;
    xSemaphoreGive(s_lock);

    if (handle == 0 || target == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    /* esp_ota_end() 在这里做的是真正的把关：校验镜像头、magic、以及（开了
       CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT 之后）签名。所以「随便传一段
       字节过来」到这一步就会被拒，而不会变成一块砖。 */
    esp_err_t err = esp_ota_end(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "image rejected: %s (%" PRIu32 " bytes received)",
                 esp_err_to_name(err), received);
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_target = NULL;
        s_state  = SVC_OTA_STATE_FAILED;
        s_err    = err;
        xSemaphoreGive(s_lock);
        return err;
    }

    /* 只有校验过了才切启动分区。顺序反了就会在镜像有问题时也切过去，那时只能靠
       回滚兜底，而回滚是最后一道防线，不该当常规流程用。 */
    err = esp_ota_set_boot_partition(target);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set_boot_partition failed: %s", esp_err_to_name(err));
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_target = NULL;
        s_state  = SVC_OTA_STATE_FAILED;
        s_err    = err;
        xSemaphoreGive(s_lock);
        return err;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_target = NULL;
    s_state  = SVC_OTA_STATE_SUCCESS;
    s_err    = ESP_OK;
    xSemaphoreGive(s_lock);

    ESP_LOGI(TAG, "image verified, next boot -> '%s' (%" PRIu32 " bytes)",
             target->label, received);
    return ESP_OK;
}

static void sink_abort(void *ctx)
{
    (void)ctx;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool was_receiving = (s_state == SVC_OTA_STATE_RECEIVING);
    handle_discard_locked();
    if (was_receiving) {
        /* 回到 WAITING 而不是 FAILED：BLE 通道还开着，对端完全可以重新 START。
           FAILED 是给「试过但被拒了」用的，而主动放弃不是失败。 */
        s_state = SVC_OTA_STATE_WAITING;
        s_err   = ESP_OK;
        s_received = 0;
        s_total = 0;
    }
    xSemaphoreGive(s_lock);

    if (was_receiving) {
        ESP_LOGW(TAG, "transfer aborted, partial image discarded");
    }
}

static const ble_ota_sink_t s_sink = {
    .begin  = sink_begin,
    .write  = sink_write,
    .finish = sink_finish,
    .abort  = sink_abort,
    /* erase_all 刻意不填（= NULL）：擦掉 app 分区等于把设备变砖，而覆盖它正是
       OTA 本来在做的事。对端发 ERASE 到 target 0 会收到 ESP_ERR_NOT_SUPPORTED。 */
    .ctx    = NULL,     /* 状态是本文件的 static，不需要 ctx */
};

/* ---------------- 惰性初始化 ---------------- */

/* 首次调用须在启动阶段串行执行：svc_init() 通过 mark_valid 创建状态锁，
 * 随后才允许 UI 与 BLE 并发访问。ensure_ready() 本身不提供并发初始化保护。
 */
static bool ensure_ready(void)
{
    if (!s_ready) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGE(TAG, "mutex alloc failed");
            return false;
        }
        s_ready = true;
    }
    return true;
}

/* ---------------- 对外接口 ---------------- */

esp_err_t svc_ota_mark_valid(void)
{
    if (!ensure_ready()) {
        return ESP_ERR_NO_MEM;
    }

    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_ota_img_states_t state;
    esp_err_t err = esp_ota_get_state_partition(running, &state);
    if (err != ESP_OK) {
        /* 首次烧录（otadata 是空的）时读不到状态，这不是错误：没有回滚在等着被
           取消。直接当成「已确认」返回。 */
        ESP_LOGI(TAG, "running from '%s', no OTA state (first flash)", running->label);
        return ESP_OK;
    }

    if (state != ESP_OTA_IMG_PENDING_VERIFY) {
        /* 已经确认过了（或者这个槽从来没被标成待验证）。幂等地返回。 */
        ESP_LOGI(TAG, "running from '%s' (state=%d, already valid)", running->label, state);
        return ESP_OK;
    }

    /* 到这里说明上一次真的做了 OTA，而这是新固件的第一次启动。调用点在 svc_init()
       里，也就是显示栈已经起来了 —— 这就是本工程对「启动成功」的定义。 */
    err = esp_ota_mark_app_valid_cancel_rollback();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mark_app_valid failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "first boot of '%s' confirmed, rollback cancelled", running->label);
    return ESP_OK;
}

esp_err_t svc_ota_enable(void)
{
    if (svc_apps_owns_ble()) return ESP_ERR_INVALID_STATE;
    esp_err_t management_close = svc_apps_management_close();
    if (management_close != ESP_OK) return management_close;
    if (!ensure_ready()) {
        return ESP_ERR_NO_MEM;
    }
    if (ble_ota_is_enabled()) {
        return ESP_OK;
    }

    /* 通道是共享的：一次连接既能刷固件也能传素材，靠 START 里的 target 分流
       （见 ble_ota.h「多 sink」）。两个 sink 在这里一次注册完 —— ble_ota_start
       是幂等的，第二次调用不会更新表，所以没有「后来再补一个」的路。
       素材那一格由 svc_assets 提供，svc_ota 不知道它怎么写 flash。 */
    const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT] = {
        [BLE_OTA_TARGET_APP]   = &s_sink,
        [BLE_OTA_TARGET_ASSET] = svc_assets_sink(),
        [BLE_OTA_TARGET_PACKAGE] = NULL,
    };

    if (!sinks[BLE_OTA_TARGET_ASSET]) {
        state_set(SVC_OTA_STATE_FAILED, ESP_ERR_NO_MEM);
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = ble_ota_start(sinks);
    if (err == ESP_OK) {
        /* 本地进入升级页就是首次配对的物理授权；已绑定电脑沿用原密钥。 */
        ble_ota_security_status_t security;
        ble_ota_security_status_get(&security);
        if (!security.bonded) err = ble_ota_pairing_open(120000);
        if (err != ESP_OK) ble_ota_stop();
    }
    if (err != ESP_OK) {
        state_set(SVC_OTA_STATE_FAILED, err);
        return err;
    }

    /* 直接进 WAITING：协议栈拉起来了，从用户视角就是「在等对端」。广播其实还要
       等控制器 sync 完（几十毫秒），但那个中间态对 UI 没有意义。 */
    state_set(SVC_OTA_STATE_WAITING, ESP_OK);
    ESP_LOGI(TAG, "OTA channel open");
    return ESP_OK;
}

esp_err_t svc_ota_disable(void)
{
    /* Platform owns the shared radio even when the OTA page is closed. */
    if (svc_apps_owns_ble()) return ESP_OK;
    if (!ensure_ready()) {
        return ESP_ERR_NO_MEM;
    }
    /* 即使已停广播，上次 stop 超时仍可能持有 host 和待清理资源。
       stop 幂等，必须让重试完成清理；传输的 abort 也由它负责。 */
    esp_err_t err = ble_ota_stop();

    /* 关掉通道后回 IDLE，但 SUCCESS 要保住：启动分区已经切好了，用户还需要看到
       「可以重启了」这个状态，把它冲掉等于把已完成的升级藏起来。
       FAILED 同理保留 —— 失败原因是用户唯一能看到的线索。 */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_state != SVC_OTA_STATE_SUCCESS && s_state != SVC_OTA_STATE_FAILED) {
        s_state = SVC_OTA_STATE_IDLE;
        s_err   = ESP_OK;
        s_received = 0;
        s_total = 0;
    }
    xSemaphoreGive(s_lock);

    ESP_LOGI(TAG, "OTA channel closed");
    return err;
}

esp_err_t svc_ota_status_get(svc_ota_status_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_ready) {
        /* 还没初始化：给一个能直接画的空状态，而不是错误码。调用方是页面绘制
           代码（见 svc_ota.h），它没有处理错误的合理方式。 */
        memset(out, 0, sizeof(*out));
        out->state = SVC_OTA_STATE_IDLE;
        out->err   = ESP_OK;
        return ESP_OK;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    out->state    = s_state;
    out->started_us = s_started_us;
    out->received = s_received;
    out->total    = s_total;
    out->err      = s_err;
    xSemaphoreGive(s_lock);

    /* connected 不在锁内：它是 ble_ota 的状态，那边自己是原子的（一个 uint16
       的比较），而且它和上面几个字段之间没有「必须一起看到」的约束 —— UI 用它
       只是点亮一个连接图标。 */
    out->connected = ble_ota_is_connected();
    ble_ota_security_status_t security;
    ble_ota_security_status_get(&security);
    out->pairing_open = security.pairing_open;
    out->passkey_visible = security.passkey_visible;
    out->passkey = security.passkey;
    return ESP_OK;
}

esp_err_t svc_ota_reboot(void)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = (s_state == SVC_OTA_STATE_SUCCESS);
    xSemaphoreGive(s_lock);

    if (!ok) {
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "rebooting into new firmware");
    /* 给日志一点时间从 UART 出去，否则串口上看到的最后一行往往是半截。 */
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
    return ESP_OK;     /* 到不了这里 */
}
