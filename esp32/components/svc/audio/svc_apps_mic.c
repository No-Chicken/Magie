#include "svc_apps_mic_internal.h"
#include "svc_mic_record.h"
#include "svc_audio_session.h"
#include "tinyrt_mic_features.h"
#include "bsp_audio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

enum {
    MIC_RATE = TINYRT_MIC_RATE, BLOCK = TINYRT_MIC_HOP, BLOCK_MS = TINYRT_MIC_FRAME_MS,
    RING_BLOCKS = TINYRT_MIC_RING_FRAMES, DISCARD_BLOCKS = 10,
    GAIN_SETTLE_MS = TINYRT_MIC_GAIN_SETTLE_MS, DEFAULT_GAIN_DB = TINYRT_MIC_DEFAULT_GAIN,
    MIC_TASK_STACK = 6144, MIC_TASK_PRIORITY = 7
};
typedef struct {
    uint8_t *data;
    size_t size, head, used;
} ring_t;
static portMUX_TYPE s_init = portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t s_storage;
static SemaphoreHandle_t s_mutex;
static atomic_bool s_requested, s_visible;
static bool s_blocked, s_worker, s_guest_allowed;
static uint32_t s_guest_flags, s_discard, s_settle_deadline, s_level_phase;
static uint32_t s_frame_end_ms;
static uint32_t s_pcm_lost, s_features_lost;
static int s_gain;
static ring_t s_pcm, s_features;
static tinyrt_mic_fx_t *s_fx;
static int32_t s_level[3];
static bool s_level_ready;
#if CONFIG_TINYRT_PERFORMANCE
/* 每桶以微秒表示上限，最后一桶 > 5000 us。 */
static const unsigned s_bounds[] = {250,500,750,1000,1250,1500,1750,2000,3000,5000};
static uint32_t s_hist[11];
#endif
#if CONFIG_MAGIE_EEDB
typedef struct {
    int16_t pcm[BLOCK];
    tinyrt_mic_frame_t frame;
    uint32_t gain, index;
} record_block_t;
_Static_assert(sizeof(record_block_t) == 360, "EEDB MIC block layout");
static ring_t s_record;
static uint32_t s_limit, s_produced, s_record_lost;
static bool s_record_features;
static tinyrt_mic_fx_t *s_record_fx;
static StaticSemaphore_t s_record_storage;
static SemaphoreHandle_t s_record_mutex;
#endif

static void take(StaticSemaphore_t *storage, SemaphoreHandle_t *mutex)
{
    portENTER_CRITICAL(&s_init);
    if (!*mutex) *mutex = xSemaphoreCreateRecursiveMutexStatic(storage);
    portEXIT_CRITICAL(&s_init);
    xSemaphoreTakeRecursive(*mutex, portMAX_DELAY);
}
static void lock(void) { take(&s_storage, &s_mutex); }
static void unlock(void) { xSemaphoreGiveRecursive(s_mutex); }
#if CONFIG_MAGIE_EEDB
/* USB 读者只争用一次内存复制。控制操作按 mic -> record 的顺序加锁。 */
static void record_lock(void) { take(&s_record_storage, &s_record_mutex); }
static void record_unlock(void) { xSemaphoreGiveRecursive(s_record_mutex); }
#endif

static void erase(void *ptr, size_t size)
{
    volatile uint8_t *p = ptr;
    while (size--) *p++ = 0;
}

static bool ring_alloc(ring_t *r, size_t size)
{
    r->data = malloc(size);
    r->size = r->data ? size : 0;
    return r->data != NULL;
}

static void ring_clear(ring_t *r)
{
    erase(r->data, r->size);
    free(r->data);
    *r = (ring_t){0};
}

static size_t ring_read(ring_t *r, void *dst, size_t n)
{
    if (n > r->used) n = r->used;
    if (!n) return 0;
    size_t first = r->size - r->head;
    if (first > n) first = n;
    memcpy(dst, r->data + r->head, first);
    memcpy((uint8_t *)dst + first, r->data, n - first);
    r->head = (r->head + n) % r->size;
    r->used -= n;
    return n;
}

static size_t ring_push(ring_t *r, const void *src, size_t n)
{
    size_t tail = (r->head + r->used) % r->size;
    size_t first = r->size - tail;
    if (first > n) first = n;
    memcpy(r->data + tail, src, first);
    memcpy(r->data, (const uint8_t *)src + first, n - first);
    r->used += n;
    if (r->used <= r->size) return 0;
    size_t lost = r->used - r->size;
    r->head = (r->head + lost) % r->size;
    r->used = r->size;
    return lost;
}

static bool allocate_fx(tinyrt_mic_fx_t **fx)
{
    if (!*fx) {
        *fx = malloc(tinyrt_mic_fx_size());
        if (*fx) tinyrt_mic_fx_reset(*fx);
    }
    return *fx != NULL;
}
static void free_fx(tinyrt_mic_fx_t **fx)
{
    if (*fx) erase(*fx, tinyrt_mic_fx_size());
    free(*fx);
    *fx = NULL;
}

static void stop_capture(void)
{
    if (atomic_exchange(&s_requested, false)) {
        svc_audio_release(SVC_AUDIO_RX);
#if CONFIG_TINYRT_PERFORMANCE
        ESP_LOGI("APP_MIC","fx_us <=250,500,750,1000,1250,1500,1750,2000,3000,5000,inf: "
                 "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u pcm_lost_samples=%u features_lost=%u",
                 (unsigned)s_hist[0],(unsigned)s_hist[1],(unsigned)s_hist[2],(unsigned)s_hist[3],
                 (unsigned)s_hist[4],(unsigned)s_hist[5],(unsigned)s_hist[6],(unsigned)s_hist[7],
                 (unsigned)s_hist[8],(unsigned)s_hist[9],(unsigned)s_hist[10],
                 (unsigned)s_pcm_lost,(unsigned)s_features_lost);
#endif
    }
    s_visible = false;
    s_level_ready = false;
    s_guest_flags = 0;
    ring_clear(&s_pcm);
    ring_clear(&s_features);
    free_fx(&s_fx);
}

static void force_close_locked(void)
{
    stop_capture();
#if CONFIG_MAGIE_EEDB
    record_lock();
    ring_clear(&s_record);
    free_fx(&s_record_fx);
    record_unlock();
#endif
}

static void sample(const int16_t pcm[BLOCK], uint32_t now)
{
    /* DMA 每 15 ms 通知一次，同批读出的两个 10 ms 帧仍相隔 160 个采样。 */
    if (s_discard) {
        if (!--s_discard) s_frame_end_ms = now;
        return;
    }
    s_frame_end_ms += BLOCK_MS;
    now = s_frame_end_ms;
    uint16_t flags = svc_audio_playback() ? TINYRT_MICF_PLAYBACK : 0;
    if ((int32_t)(s_settle_deadline - now) > 0) flags |= TINYRT_MICF_SETTLING;
    if (s_pcm.data) {
        size_t lost = ring_push(&s_pcm, pcm, BLOCK * sizeof(*pcm));
        s_pcm_lost += (uint32_t)(lost / sizeof(*pcm));
        if (lost) flags |= TINYRT_MICF_OVERRUN;
    }
    if (s_features.data && s_features.used == s_features.size) {
        ++s_features_lost;
        flags |= TINYRT_MICF_OVERRUN;
    }
    tinyrt_mic_frame_t frame = {.t_ms=now, .flags=flags};
    if (s_fx) {
#if CONFIG_TINYRT_PERFORMANCE
        int64_t started = esp_timer_get_time();
#endif
        tinyrt_mic_fx_push(s_fx, pcm, now, flags, &frame);
#if CONFIG_TINYRT_PERFORMANCE
        int64_t elapsed = esp_timer_get_time() - started;
        unsigned i = 0;
        while (i < sizeof(s_bounds)/sizeof(s_bounds[0]) && elapsed > s_bounds[i]) ++i;
        ++s_hist[i];
#endif
        if (s_features.data) ring_push(&s_features, &frame, sizeof(frame));
    }
    if (s_guest_flags & TINYRT_MIC_LEVEL) {
        s_level_phase += BLOCK_MS * 30;
        if (s_level_phase >= 1000) {
            s_level_phase -= 1000;
            uint64_t sum = 0;
            int peak = 0;
            for (int i = 0; i < BLOCK; ++i) {
                int value = pcm[i];
                sum += (uint32_t)(value * value);
                int mag = abs(value);
                if (mag > peak) peak = mag;
            }
            s_level[0] = peak > 32767 ? 32767 : peak;
            s_level[1] = (int32_t)sqrtf((float)sum / BLOCK);
            if (s_level[1] > 32767) s_level[1] = 32767;
            s_level[2] = frame.flags | (peak >= TINYRT_MIC_CLIP ? TINYRT_MICF_CLIPPED : 0);
            s_level_ready = true;
        }
    }
#if CONFIG_MAGIE_EEDB
    if (s_record.data && s_produced < s_limit) {
        record_block_t b = {.frame=frame, .gain=(uint32_t)s_gain | (uint32_t)flags << 16, .index=s_produced};
        if (s_record_fx) tinyrt_mic_fx_push(s_record_fx, pcm, now, flags, &b.frame);
        if (!s_record_features) b.frame = (tinyrt_mic_frame_t){.t_ms=now, .flags=frame.flags, .seq=s_produced};
        memcpy(b.pcm, pcm, sizeof(b.pcm));
        record_lock();
        if (ring_push(&s_record, &b, sizeof(b))) ++s_record_lost;
        bool finished = ++s_produced == s_limit;
        record_unlock();
        if (finished) {
            free_fx(&s_record_fx);
            if (!s_guest_flags) stop_capture();
            else if (!(s_guest_flags & TINYRT_MIC_FEATURES)) free_fx(&s_fx);
        }
    }
#endif
}

static void worker(void *unused)
{
    (void)unused;
    int16_t pcm[BLOCK];
    for (;;) {
        lock();
        if (!atomic_load(&s_requested)) {
            s_worker = false;
            unlock();
            break;
        }
        /* 同步关闭最多等当前 10 ms 读操作结束。显示首次红点前不读 DMA。 */
        if (s_visible) {
            if (bsp_audio_read(pcm, sizeof(pcm)) == ESP_OK)
                sample(pcm, (uint32_t)(esp_timer_get_time() / 1000));
            else {
                ESP_LOGW("APP_MIC", "capture read failed");
                force_close_locked();
            }
        }
        unlock();
        vTaskDelay(1);
    }
    erase(pcm, sizeof(pcm));
#if CONFIG_TINYRT_PERFORMANCE
    ESP_LOGI("APP_MIC", "capture_stack_free_min_bytes=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
    vTaskDelete(NULL);
}

static bool start_capture(int gain)
{
    if (svc_audio_acquire(SVC_AUDIO_RX) != ESP_OK) return false;
    if (bsp_audio_set_mic_gain(gain) != ESP_OK ||
        (!s_worker && xTaskCreate(worker, "apps_mic", MIC_TASK_STACK, NULL, MIC_TASK_PRIORITY, NULL) != pdPASS)) {
        svc_audio_release(SVC_AUDIO_RX);
        return false;
    }
    s_worker = true;
    atomic_store(&s_visible, false);
    s_discard = DISCARD_BLOCKS;
    s_level_phase = s_pcm_lost = s_features_lost = 0;
    s_gain = gain;
    s_settle_deadline = (uint32_t)(esp_timer_get_time() / 1000) + GAIN_SETTLE_MS;
#if CONFIG_TINYRT_PERFORMANCE
    memset(s_hist, 0, sizeof(s_hist));
#endif
    atomic_store(&s_requested, true);
    return true;
}

int32_t svc_apps_mic_open(uint32_t rate, uint32_t flags)
{
    if (rate != MIC_RATE || !flags || (flags & ~7u)) return -1;
    lock();
    int32_t result = -2;
    if (s_guest_flags) result = 1;
    else if (s_guest_allowed && !s_blocked && !atomic_load(&s_requested)) {
        if ((!(flags & TINYRT_MIC_PCM) || ring_alloc(&s_pcm, RING_BLOCKS * BLOCK * 2)) &&
            (!(flags & TINYRT_MIC_FEATURES) ||
             (ring_alloc(&s_features, RING_BLOCKS * sizeof(tinyrt_mic_frame_t)) && allocate_fx(&s_fx))) &&
            start_capture(DEFAULT_GAIN_DB)) {
            s_guest_flags = flags;
            result = 0;
        } else stop_capture();
    }
    unlock();
    return result;
}

static int32_t read_guest(ring_t *r, void *dst, uint32_t n, unsigned alignment)
{
    if (n > 4096 || n % alignment || (!dst && n)) return -1;
    lock();
    int32_t result = r->data ? (int32_t)ring_read(r, dst, n) : -2;
    unlock();
    return result;
}
int32_t svc_apps_mic_read(void *dst, uint32_t n) { return read_guest(&s_pcm, dst, n, 2); }
int32_t svc_apps_mic_features(void *dst, uint32_t n) { return read_guest(&s_features, dst, n, sizeof(tinyrt_mic_frame_t)); }
int32_t svc_apps_mic_gain(int32_t db)
{
    if (db < 0 || db > 42) return -1;
    db -= db % 6;
    lock();
    int32_t result = -2;
    if (s_guest_flags && (s_gain == db || bsp_audio_set_mic_gain(db) == ESP_OK)) {
        if (s_gain != db) s_settle_deadline = (uint32_t)(esp_timer_get_time() / 1000) + GAIN_SETTLE_MS;
        s_gain = result = db;
    }
    unlock();
    return result;
}
int32_t svc_apps_mic_close(void)
{
    lock();
    if (s_guest_flags) force_close_locked();
    unlock();
    return 0;
}
void svc_apps_mic_force_close(void) { lock(); force_close_locked(); unlock(); }
void svc_apps_mic_guest_allowed(bool allowed)
{
    lock();
    s_guest_allowed = allowed;
    if (!allowed && s_guest_flags) force_close_locked();
    unlock();
}
bool svc_apps_mic_requested(void) { return atomic_load(&s_requested); }
void svc_apps_mic_indicator_visible(void) { atomic_store(&s_visible, true); }
void svc_apps_mic_screen_block(bool blocked)
{
    lock();
    s_blocked = blocked;
    if (blocked) force_close_locked();
    unlock();
}
bool svc_apps_mic_take_level(int32_t out[3])
{
    lock();
    bool ready = s_level_ready;
    if (ready) { memcpy(out, s_level, sizeof(s_level)); s_level_ready = false; }
    unlock();
    return ready;
}

#if CONFIG_MAGIE_EEDB
/* 调用者持有采集锁和录音环锁。 */
static void record_close_locked(void)
{
    if (!s_record.data) return;
    ring_clear(&s_record);
    free_fx(&s_record_fx);
    if (!s_guest_flags) stop_capture();
    else if (!(s_guest_flags & TINYRT_MIC_FEATURES)) free_fx(&s_fx);
}
void svc_apps_mic_record_close(void)
{
    lock();
    record_lock();
    record_close_locked();
    record_unlock();
    unlock();
}
int32_t svc_apps_mic_record_start(uint32_t blocks, int gain, bool features)
{
    if (!blocks || gain < -1 || gain > 42) return -1;
    lock();
    record_lock();
    int32_t result = -2;
    if (!s_blocked && !s_record.data &&
        (!s_guest_flags || gain < 0 || gain / 6 * 6 == s_gain) &&
        ring_alloc(&s_record, (1000u / BLOCK_MS) * sizeof(record_block_t))) {
        /* 已运行的 Guest 可能积累了窗口/底噪历史，录音 CSV 从本次 WAV 的第一帧开始计算。 */
        if ((!features || allocate_fx((s_guest_flags & TINYRT_MIC_FEATURES) ? &s_record_fx : &s_fx)) &&
            (s_guest_flags || start_capture(gain < 0 ? DEFAULT_GAIN_DB : gain / 6 * 6))) {
            s_record_features = features;
            s_limit = blocks;
            s_record_lost = s_produced = 0;
            result = s_gain;
        } else record_close_locked();
    }
    record_unlock();
    unlock();
    return result;
}
int32_t svc_apps_mic_record_read(void *dst, size_t capacity, uint32_t *lost, bool *done)
{
    record_lock();
    int32_t n = -2;
    if (s_record.data) {
        n = (int32_t)ring_read(&s_record, dst, capacity - capacity % sizeof(record_block_t));
        *lost = s_record_lost;
        *done = s_produced == s_limit && s_record.used == 0;
    }
    record_unlock();
    return n;
}
#endif
