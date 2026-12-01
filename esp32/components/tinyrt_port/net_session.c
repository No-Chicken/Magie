#include "net_session.h"
#include "wifi_station.h"
#include "esp_log.h"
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

static uint32_t current_generation(void)
{
    pthread_mutex_lock(&lock);
    uint32_t value = generation;
    pthread_mutex_unlock(&lock);
    return value;
}

/* 只关闭已过期的站点：新会话若已用新凭据重新拉起，则保留。 */
static void stop_stale(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&radio);
    if (atomic_load(&radio_on) && atomic_load(&radio_generation) != current_generation()) {
        tinyrt_station_stop();
        atomic_store(&radio_on, false);
    }
    pthread_mutex_unlock(&radio);
    vTaskDelete(NULL);
}

/* 调用方（运行时线程）不能等待射频，关闭交给短任务。 */
static void schedule_stop(void)
{
    if (!atomic_load(&radio_on)) return;
    if (xTaskCreate(stop_stale, "app_wifi_off", 3072, NULL, 3, NULL) != pdPASS)
        ESP_LOGW(TAG, "radio stop deferred to next session");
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

static bool ensure_radio(uint32_t gen)
{
    tinyrt_station_profile_t copy = {0};
    pthread_mutex_lock(&radio);
    pthread_mutex_lock(&lock);
    bool valid = gen == generation && profile.ssid[0];
    if (valid) copy = profile;
    pthread_mutex_unlock(&lock);
    if (!valid) {
        pthread_mutex_unlock(&radio);
        return false;
    }
    if (atomic_load(&radio_on) && atomic_load(&radio_generation) != gen) {
        tinyrt_station_stop();
        atomic_store(&radio_on, false);
    }
    if (!atomic_load(&radio_on) && tinyrt_station_start(&copy) == ESP_OK) {
        atomic_store(&radio_generation, gen);
        atomic_store(&radio_on, true);
    }
    /* 启动期间应用可能已退出；reset 观察到的 radio_on 当时仍为 false。 */
    if (atomic_load(&radio_on) && current_generation() != gen) {
        tinyrt_station_stop();
        atomic_store(&radio_on, false);
    }
    bool ready = atomic_load(&radio_on) && atomic_load(&radio_generation) == gen;
    pthread_mutex_unlock(&radio);
    mbedtls_platform_zeroize(&copy, sizeof(copy));
    return ready;
}

bool net_session_wait_online(uint32_t gen, atomic_bool *cancelled, uint32_t timeout_ms)
{
    if (!ensure_radio(gen)) return false;
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (!atomic_load(cancelled) && esp_timer_get_time() < deadline) {
        if (current_generation() != gen) return false;
        if (tinyrt_station_online()) return true;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return false;
}

bool net_session_online(void)
{
    /* 网络接口常驻，查询 IP 不阻塞。 */
    return atomic_load(&radio_on) && atomic_load(&radio_generation) == current_generation() &&
           tinyrt_station_online();
}
