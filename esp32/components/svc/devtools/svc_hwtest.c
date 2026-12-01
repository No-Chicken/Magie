/*
 * 隐藏硬件测试页的后台。一次性音频任务负责 codec 及阻塞的 I2S 读写，
 * 结束时自行删除。
 *
 * 音频经 svc_audio_session 从 TinyRT 应用独占预约 codec（16 kHz/16 bit/单声道）；
 * IMU 只读 task_imu 发布的快照，不直接碰 bsp_imu。
 */
#include "svc_hwtest.h"

#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_bridge.h"
#include "bsp_acc_port.h"
#include "bsp_audio.h"
#include "bsp_haptic.h"
#include "sdkconfig.h"
#if CONFIG_MAGIE_EEDB
#include "esp_heap_caps.h"
#endif
#include "esp_log.h"
#include "esp_timer.h"
#include "svc_accessory.h"
#include "svc_audio_session.h"
#include "svc_settings.h"
#include "tinyrt_runtime.h"

_Static_assert(TINYRT_AUDIO_SAMPLE_RATE == 16000u, "s_sine 按 16 kHz 采样生成 1 kHz");

#define MIC_BLOCK_SAMPLES (TINYRT_AUDIO_SAMPLE_RATE / 10u) /* 100 ms */
#define BEEP_BLOCK_MS 10
#define BEEP_BLOCK_SAMPLES (TINYRT_AUDIO_SAMPLE_RATE * BEEP_BLOCK_MS / 1000u)
#define BEEP_BLOCKS (1000u / BEEP_BLOCK_MS)
#define BEEP_MIN_VOLUME 60
#define MIC_GAIN_DB 24          /* 驻极体 MIC 安静环境人声需要 24 dB 以上 */
#define MIC_DISCARD_BLOCKS 3    /* 丢掉 ADC 建立期 */
#define HAPTIC_STRENGTH 80
#define HAPTIC_MS 500
#define IMU_STALE_MS 500
#define TASK_STACK 3072
#define TASK_PRIORITY 3

/* 1 kHz 正弦一个周期（16 kHz 采样，16 点）。 */
static const int16_t s_sine[16] = {
    0, 3061, 5657, 7391, 8000, 7391, 5657, 3061,
    0, -3061, -5657, -7391, -8000, -7391, -5657, -3061,
};

static const char *TAG = "svc_hwtest";

enum { IDLE, BEEP, MIC, STOPPING };
static atomic_int s_mode = IDLE;
static atomic_int s_mic_level = -1;
static int16_t *acquire_pcm(int mode)
{
#if CONFIG_MAGIE_EEDB
    /* I2S 在任务中拷贝至/自 DMA 缓冲，调用者的 PCM 不由 DMA 直接访问。 */
    size_t samples = mode == BEEP ? BEEP_BLOCK_SAMPLES : MIC_BLOCK_SAMPLES;
    return heap_caps_malloc_prefer(samples * sizeof(int16_t), 2,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#else
    (void)mode;
    static int16_t pcm[MIC_BLOCK_SAMPLES];
    return pcm;
#endif
}

static void release_pcm(int16_t *pcm)
{
#if CONFIG_MAGIE_EEDB
    heap_caps_free(pcm);
#else
    (void)pcm;
#endif
}

static esp_err_t run_beep(int16_t *pcm)
{
    for (unsigned i = 0; i < BEEP_BLOCK_SAMPLES; ++i) pcm[i] = s_sine[i % 16u];

    int volume = svc_settings_volume_get();
    esp_err_t err = bsp_audio_set_volume(volume < BEEP_MIN_VOLUME ? BEEP_MIN_VOLUME : volume);
    if (err != ESP_OK || atomic_load(&s_mode) != BEEP) return err;
    err = bsp_audio_enable(true);
    if (err != ESP_OK) return err;

    for (unsigned i = 0; i < BEEP_BLOCKS && atomic_load(&s_mode) == BEEP; ++i) {
        err = bsp_audio_write(pcm, BEEP_BLOCK_SAMPLES * sizeof(*pcm));
        if (err != ESP_OK) break;
    }

    /* 正常放完才等 DMA 尾音。取消后由音频任务关功放，避免 UI 卡在 I2S 锁上。 */
    int64_t drain_until = esp_timer_get_time() + SVC_AUDIO_TX_DMA_MS * 1000;
    while (err == ESP_OK && atomic_load(&s_mode) == BEEP && esp_timer_get_time() < drain_until)
        vTaskDelay(pdMS_TO_TICKS(BEEP_BLOCK_MS) + 1);

    esp_err_t mute_err = bsp_audio_enable(false);
    return err == ESP_OK ? mute_err : err;
}

static int peak_percent(const int16_t *pcm)
{
    int32_t peak = 0;
    for (unsigned i = 0; i < MIC_BLOCK_SAMPLES; ++i) {
        int32_t v = pcm[i] < 0 ? -(int32_t)pcm[i] : pcm[i];
        if (v > peak) peak = v;
    }
    return peak >= 32767 ? 100 : (int)(peak * 100 / 32767);
}

static esp_err_t run_mic(int16_t *pcm)
{
    esp_err_t err = bsp_audio_set_mic_gain(MIC_GAIN_DB);
    unsigned discard = MIC_DISCARD_BLOCKS;
    while (err == ESP_OK && atomic_load(&s_mode) == MIC) {
        err = bsp_audio_read(pcm, MIC_BLOCK_SAMPLES * sizeof(*pcm));
        if (err != ESP_OK) break;
        if (discard) --discard;
        else atomic_store(&s_mic_level, peak_percent(pcm));
    }
    return err;
}

static void audio_task(void *arg)
{
    int16_t *pcm = arg;
    if (atomic_load(&s_mode) != STOPPING) {
        esp_err_t err = bsp_audio_init(TINYRT_AUDIO_SAMPLE_RATE, 16, 1);
        if (err == ESP_OK) {
            int mode = atomic_load(&s_mode);
            if (mode == BEEP) err = run_beep(pcm);
            else if (mode == MIC) err = run_mic(pcm);

            /* 音量与增益只改本次 codec 会话，拆除后才交回给 TinyRT 应用。 */
            esp_err_t close_err = bsp_audio_deinit();
            if (err == ESP_OK) err = close_err;
        }
        if (err != ESP_OK) ESP_LOGW(TAG, "factory audio failed: %s", esp_err_to_name(err));
    }
    release_pcm(pcm);
    svc_audio_factory_unreserve();
    atomic_store(&s_mic_level, -1);
    atomic_store(&s_mode, IDLE);
    vTaskDelete(NULL);
}

static esp_err_t start(int mode, const char *name)
{
    int idle = IDLE;
    if (!atomic_compare_exchange_strong(&s_mode, &idle, mode)) return ESP_ERR_INVALID_STATE;

    esp_err_t err = svc_audio_factory_reserve();
    if (err == ESP_OK) {
        int16_t *pcm = acquire_pcm(mode);
        if (pcm && xTaskCreate(audio_task, name, TASK_STACK, pcm, TASK_PRIORITY, NULL) == pdPASS)
            return ESP_OK;
        release_pcm(pcm);
        svc_audio_factory_unreserve();
        err = ESP_ERR_NO_MEM;
    }
    atomic_store(&s_mode, IDLE);
    return err;
}

esp_err_t svc_hwtest_speaker_beep(void) { return start(BEEP, "hwtest_beep"); }
esp_err_t svc_hwtest_mic_start(void) { return start(MIC, "hwtest_mic"); }
void svc_hwtest_mic_stop(void)
{
    int mode = MIC;
    atomic_compare_exchange_strong(&s_mode, &mode, STOPPING);
}
bool svc_hwtest_mic_running(void) { return atomic_load(&s_mode) == MIC; }
int svc_hwtest_mic_level(void) { return atomic_load(&s_mic_level); }

static int32_t to_mg(float g)
{
    float mg = g * 1000.0f;
    return (int32_t)(mg < 0 ? mg - 0.5f : mg + 0.5f);
}

esp_err_t svc_hwtest_imu_get(int32_t accel_mg[3])
{
    app_motion_t m;
    esp_err_t err = app_snapshot_motion_get(&m);
    if (err != ESP_OK) return err;
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    if (now_ms - m.timestamp_ms > IMU_STALE_MS) return ESP_ERR_TIMEOUT;
    accel_mg[0] = to_mg(m.accel_x);
    accel_mg[1] = to_mg(m.accel_y);
    accel_mg[2] = to_mg(m.accel_z);
    return ESP_OK;
}

esp_err_t svc_hwtest_haptic_pulse(void) { return bsp_haptic_pulse(HAPTIC_STRENGTH, HAPTIC_MS); }
esp_err_t svc_hwtest_pogo_begin(void) { return svc_accessory_hwtest_set_active(true); }
esp_err_t svc_hwtest_pogo_tx_low(bool low) { return svc_accessory_hwtest_tx_low(low); }
bool svc_hwtest_pogo_rx_high(void) { return bsp_acc_port_rx_high(); }

void svc_hwtest_stop_all(void)
{
    int mode = atomic_load(&s_mode);
    if (mode == BEEP || mode == MIC)
        atomic_compare_exchange_strong(&s_mode, &mode, STOPPING);
    (void)svc_accessory_hwtest_set_active(false);
    (void)bsp_haptic_stop();
}
