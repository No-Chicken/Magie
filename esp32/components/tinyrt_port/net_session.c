#include "net_session.h"
#include "wifi_station.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"
#include <pthread.h>
#include <string.h>

static const char *TAG = "app_net";

/* lock 保护凭据与代号；radio 串行化射频启停，等待 IP 时不持有任何锁。 */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t radio = PTHREAD_MUTEX_INITIALIZER;
static tinyrt_station_profile_t profile;
static uint32_t generation;
static atomic_bool radio_on;
static atomic_uint radio_generation;
static _Atomic(TaskHandle_t) stop_task;
/* Level 13：ESP-NOW 挂在站点上；idle 表示射频是为直连单独开的，没有连 AP。只在 radio 锁内修改。 */
static bool peer_attached, peer_idle_radio;

static uint32_t current_generation(void)
{
    pthread_mutex_lock(&lock);
    uint32_t value = generation;
    pthread_mutex_unlock(&lock);
    return value;
}

/* 关闭站点前先停 ESP-NOW。调用方持有 radio。 */
static void stop_radio_locked(void)
{
    if (peer_attached) {
        esp_now_deinit();
        peer_attached = false;
    }
    tinyrt_station_stop();
    peer_idle_radio = false;
    atomic_store(&radio_on, false);
}

/* 只关闭已过期的站点：新会话若已用新凭据重新拉起，则保留。 */
static void stop_stale(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        pthread_mutex_lock(&radio);
        if (atomic_load(&radio_on) && atomic_load(&radio_generation) != current_generation())
            stop_radio_locked();
        pthread_mutex_unlock(&radio);
    }
}

/* 运行时线程只通知已就绪的关站任务，不等待射频。 */
static void schedule_stop(void)
{
    TaskHandle_t worker = atomic_load(&stop_task);
    if (worker) xTaskNotifyGive(worker);
}

int32_t net_session_configure(const char *ssid, uint32_t ssid_len,
                              const char *password, uint32_t password_len)
{
    if (!ssid_len && !password_len) {
        net_session_reset();
        return 0;
    }
    if (!ssid || !ssid_len || ssid_len > sizeof(profile.ssid) || memchr(ssid, 0, ssid_len))
        return -1;
    if (password_len && (!password || password_len < 8 ||
        password_len > sizeof(profile.password) || memchr(password, 0, password_len))) return -1;
    if (password_len == sizeof(profile.password)) {
        for (uint32_t i = 0; i < password_len; ++i)
            if (!strchr("0123456789abcdefABCDEF", password[i])) return -1;
    }
    pthread_mutex_lock(&lock);
    mbedtls_platform_zeroize(&profile, sizeof(profile));
    memcpy(profile.ssid, ssid, ssid_len);
    if (password_len) memcpy(profile.password, password, password_len);
    ++generation;
    pthread_mutex_unlock(&lock);
    schedule_stop();
    return 0;
}

void net_session_reset(void)
{
    pthread_mutex_lock(&lock);
    mbedtls_platform_zeroize(&profile, sizeof(profile));
    ++generation;
    pthread_mutex_unlock(&lock);
    schedule_stop();
}

bool net_session_configured(void)
{
    pthread_mutex_lock(&lock);
    bool configured = profile.ssid[0] != 0;
    pthread_mutex_unlock(&lock);
    return configured;
}

uint32_t net_session_generation(void)
{
    return current_generation();
}

/* 射频打开前确保关站任务可用。之后退出会话只需发通知，不再临时分配栈。调用方持有 radio。 */
static esp_err_t ensure_stop_task(void)
{
    if (atomic_load(&stop_task)) return ESP_OK;
    TaskHandle_t worker;
    if (xTaskCreate(stop_stale, "app_wifi_off", 3072, NULL, 3, &worker) != pdPASS) return ESP_ERR_NO_MEM;
    atomic_store(&stop_task, worker);
    return ESP_OK;
}

static esp_err_t ensure_radio(uint32_t gen, atomic_bool *cancelled)
{
    tinyrt_station_profile_t copy = {0};
    pthread_mutex_lock(&radio);
    pthread_mutex_lock(&lock);
    bool valid = gen == generation && profile.ssid[0] && !atomic_load(cancelled);
    if (valid) copy = profile;
    pthread_mutex_unlock(&lock);
    if (!valid) {
        pthread_mutex_unlock(&radio);
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t error = ensure_stop_task();
    /* 直连单独开的空闲射频不能联网；直连打开期间运行时拒绝 wifi_configure，这里只是兜底。 */
    if (atomic_load(&radio_on) && (atomic_load(&radio_generation) != gen || peer_idle_radio))
        stop_radio_locked();
    if (error == ESP_OK && !atomic_load(&radio_on)) {
        error = tinyrt_station_start(&copy);
        if (error == ESP_OK) {
            atomic_store(&radio_generation, gen);
            atomic_store(&radio_on, true);
        }
    }
    /* 启动期间应用可能已退出；reset 观察到的 radio_on 当时仍为 false。 */
    if (atomic_load(&radio_on) && current_generation() != gen) stop_radio_locked();
    if (current_generation() != gen || atomic_load(cancelled)) error = ESP_ERR_INVALID_STATE;
    pthread_mutex_unlock(&radio);
    mbedtls_platform_zeroize(&copy, sizeof(copy));
    return error;
}

bool net_session_wait_online(uint32_t gen, atomic_bool *cancelled, uint32_t timeout_ms)
{
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    for (unsigned attempt = 0;; ++attempt) {
        if (atomic_load(cancelled) || esp_timer_get_time() >= deadline) return false;
        esp_err_t error = ensure_radio(gen, cancelled);
        if (error == ESP_OK) break;
        if (error != ESP_ERR_NO_MEM || attempt == 4 || current_generation() != gen) return false;
        /* BLE 结束后的控制器缓冲异步回收；只重试明确的内存不足。 */
        int64_t retry_at = esp_timer_get_time() + ((int64_t)150000 << attempt);
        if (retry_at >= deadline) return false;
        ESP_LOGW(TAG, "station memory busy, retry %u", attempt + 1);
        while (esp_timer_get_time() < retry_at) {
            if (atomic_load(cancelled) || current_generation() != gen) return false;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
        }
    }
    while (!atomic_load(cancelled) && esp_timer_get_time() < deadline) {
        if (current_generation() != gen) return false;
        if (tinyrt_station_online()) return true;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
    }
    return false;
}

bool net_session_online(void)
{
    /* 网络接口常驻，查询 IP 不阻塞。 */
    return atomic_load(&radio_on) && atomic_load(&radio_generation) == current_generation() &&
           tinyrt_station_online();
}

esp_err_t net_session_peer_attach(uint8_t channel, const uint8_t mac[6], bool *follows_ap)
{
    tinyrt_station_profile_t copy = {0};
    pthread_mutex_lock(&radio);
    pthread_mutex_lock(&lock);
    uint32_t gen = generation;
    bool configured = profile.ssid[0] != 0;
    if (configured) copy = profile;
    pthread_mutex_unlock(&lock);
    esp_err_t error = ensure_stop_task();
    if (error == ESP_OK && atomic_load(&radio_on) &&
        (atomic_load(&radio_generation) != gen || peer_idle_radio != !configured))
        stop_radio_locked();
    if (error == ESP_OK && !atomic_load(&radio_on)) {
        error = configured ? tinyrt_station_start(&copy) : tinyrt_station_start_idle(channel, mac);
        if (error == ESP_OK) {
            atomic_store(&radio_generation, gen);
            atomic_store(&radio_on, true);
            peer_idle_radio = !configured;
        }
    }
    if (error == ESP_OK && !peer_attached) {
        error = esp_now_init();
        peer_attached = error == ESP_OK;
    }
    /* 直连期间关掉省电模式：modem sleep 只在 AP 节拍醒来，会漏收直连包。共存时驱动可能拒绝。 */
    if (error == ESP_OK) {
        esp_err_t ps = esp_wifi_set_ps(WIFI_PS_NONE);
        if (ps != ESP_OK) ESP_LOGW(TAG, "peer radio keeps power save: %s", esp_err_to_name(ps));
    }
    if (error != ESP_OK && atomic_load(&radio_on) && peer_idle_radio) stop_radio_locked();
    *follows_ap = configured;
    pthread_mutex_unlock(&radio);
    mbedtls_platform_zeroize(&copy, sizeof(copy));
    return error;
}

void net_session_peer_detach(void)
{
    pthread_mutex_lock(&radio);
    if (peer_attached) {
        esp_now_deinit();
        peer_attached = false;
    }
    /* 为直连单独开的射频随之关闭；联网会话的站点恢复默认省电，继续由网络会话管理。 */
    if (atomic_load(&radio_on) && peer_idle_radio) stop_radio_locked();
    else if (atomic_load(&radio_on)) esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    pthread_mutex_unlock(&radio);
}
