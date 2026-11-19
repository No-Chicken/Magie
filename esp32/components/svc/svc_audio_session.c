#include "svc_audio_session.h"
#include "bsp_audio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "tinyrt_runtime.h"

enum { PLAYBACK_TAIL_US = 150000, FACTORY_OWNER = 4 };
static portMUX_TYPE s_init = portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t s_storage;
static SemaphoreHandle_t s_mutex;
static unsigned s_users;
static bool s_writing;
static int64_t s_tail;

static bool lock(TickType_t wait)
{
    portENTER_CRITICAL(&s_init);
    if (!s_mutex) s_mutex = xSemaphoreCreateRecursiveMutexStatic(&s_storage);
    portEXIT_CRITICAL(&s_init);
    return xSemaphoreTakeRecursive(s_mutex, wait) == pdTRUE;
}

esp_err_t svc_audio_factory_reserve(void)
{
    if (!lock(0)) return ESP_ERR_INVALID_STATE;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!s_users) {
        s_users = FACTORY_OWNER;
        err = ESP_OK;
    }
    xSemaphoreGiveRecursive(s_mutex);
    return err;
}

void svc_audio_factory_unreserve(void)
{
    lock(portMAX_DELAY);
    s_users &= ~(unsigned)FACTORY_OWNER;
    xSemaphoreGiveRecursive(s_mutex);
}

esp_err_t svc_audio_acquire(svc_audio_user_t user)
{
    lock(portMAX_DELAY);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!(s_users & FACTORY_OWNER)) {
        err = s_users ? ESP_OK : bsp_audio_init(TINYRT_AUDIO_SAMPLE_RATE, 16, 1);
        if (err == ESP_OK) s_users |= user;
    }
    xSemaphoreGiveRecursive(s_mutex);
    return err;
}

esp_err_t svc_audio_release(svc_audio_user_t user)
{
    lock(portMAX_DELAY);
    esp_err_t err = ESP_OK;
    int64_t drain_us = 0;
    if (s_users & user) {
        s_users &= ~(unsigned)user;
        if (!s_users) err = bsp_audio_deinit();
        else if (user == SVC_AUDIO_TX) {
            /* RX 保留了 I2S，取消播放后 DMA 仍在走。功放已静音，让旧会话样本
             * 排空后再允许这个 TX worker 打开下一段，等待期间不占采集锁。 */
            drain_us = s_tail - PLAYBACK_TAIL_US + SVC_AUDIO_TX_DMA_MS * 1000 - esp_timer_get_time();
        }
    }
    xSemaphoreGiveRecursive(s_mutex);
    if (drain_us > 0) vTaskDelay(pdMS_TO_TICKS((uint32_t)((drain_us + 999) / 1000)) + 1);
    return err;
}

esp_err_t svc_audio_write(const void *pcm, size_t bytes)
{
    lock(portMAX_DELAY);
    s_writing = true;
    xSemaphoreGiveRecursive(s_mutex);
    esp_err_t err = bsp_audio_write(pcm, bytes);
    lock(portMAX_DELAY);
    s_writing = false;
    if (err == ESP_OK) s_tail = esp_timer_get_time() + PLAYBACK_TAIL_US;
    xSemaphoreGiveRecursive(s_mutex);
    return err;
}

bool svc_audio_playback(void)
{
    lock(portMAX_DELAY);
    bool active = s_writing || esp_timer_get_time() < s_tail;
    xSemaphoreGiveRecursive(s_mutex);
    return active;
}
