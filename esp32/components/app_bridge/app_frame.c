#include "app_frame.h"
#include "app_perf.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
static SemaphoreHandle_t lock;
static tinyrt_frame_t *back, *ready, *front, *latest;
static uint32_t owner, sequence, token_counter;
static app_frame_lease_t borrowed;
static bool notification_pending;
static bool valid(const tinyrt_frame_t *frame) {
    return frame && frame->count && frame->count <= TINYRT_FRAME_MAX_COMMANDS &&
           frame->pixel_bytes <= sizeof(frame->pixels);
}
static void copy_frame(tinyrt_frame_t *dst,const tinyrt_frame_t *src) {
    dst->count = src->count;
    dst->pixel_bytes = src->pixel_bytes;
    memcpy(dst->commands,src->commands,src->count*sizeof(src->commands[0]));
    if (src->pixel_bytes) memcpy(dst->pixels,src->pixels,src->pixel_bytes);
}
tinyrt_frame_t *app_frame_alloc(void) {
#ifdef ESP_PLATFORM
    return heap_caps_calloc(1, sizeof(tinyrt_frame_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return calloc(1, sizeof(tinyrt_frame_t));
#endif
}
esp_err_t app_frame_init(void) {
    if (lock)
        return ESP_OK;
    back = app_frame_alloc();
    if (!back) goto failed;
    ready = app_frame_alloc();
    if (!ready) goto failed;
    front = app_frame_alloc();
    if (!front) goto failed;
    lock = xSemaphoreCreateMutex();
    if (lock) return ESP_OK;
failed:
    free(back); free(ready); free(front);
    back = ready = front = NULL;
    return ESP_ERR_NO_MEM;
}
esp_err_t app_frame_deinit(void) {
    if (!lock) return ESP_OK;
    xSemaphoreTake(lock,portMAX_DELAY);
    if (borrowed.frame) { xSemaphoreGive(lock); return ESP_ERR_INVALID_STATE; }
    owner = sequence = 0;
    latest = NULL;
    notification_pending = false;
    xSemaphoreGive(lock);
    vSemaphoreDelete(lock); lock = 0;
    free(back); free(ready); free(front);
    back = ready = front = NULL;
    return ESP_OK;
}
tinyrt_frame_t *app_frame_back(void) { return back; }
static void published(uint32_t session) {
    latest = ready;
    owner = session;
    if (++sequence == 0) ++sequence;
    app_perf_count(APP_PERF_PUBLISH,ready->pixel_bytes);
}
esp_err_t app_frame_publish_swap(uint32_t session,tinyrt_frame_t **producer) {
    if (!lock || !session || !producer || !valid(*producer)) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock,portMAX_DELAY);
    if (*producer != back) { xSemaphoreGive(lock); return ESP_ERR_INVALID_STATE; }
    if (owner == session && latest == ready) app_perf_count(APP_PERF_SUPERSEDE,0);
    tinyrt_frame_t *previous = ready;
    ready = back; back = previous; *producer = back;
    published(session);
    xSemaphoreGive(lock);
    return ESP_OK;
}
void app_frame_publish(uint32_t session, const tinyrt_frame_t *frame) {
    if (!lock || !session || !valid(frame))
        return;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (owner == session && latest == ready) app_perf_count(APP_PERF_SUPERSEDE,0);
    copy_frame(ready,frame);
    published(session);
    xSemaphoreGive(lock);
}
void app_frame_clear(void) {
    if (!lock)
        return;
    xSemaphoreTake(lock, portMAX_DELAY);
    owner = 0; latest = NULL;
    xSemaphoreGive(lock);
}
esp_err_t app_frame_acquire(uint32_t session,uint32_t after,app_frame_lease_t *lease) {
    if (!lock || !session || !lease) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock,portMAX_DELAY);
    esp_err_t result = ESP_ERR_NOT_FOUND;
    if (borrowed.frame) result = ESP_ERR_INVALID_STATE;
    else if (owner == session && sequence != after) {
        if (latest == ready) {
            tinyrt_frame_t *previous = front;
            front = ready; ready = previous; latest = front;
        }
        if (++token_counter == 0) ++token_counter;
        borrowed = (app_frame_lease_t){front,owner,sequence,token_counter};
        *lease = borrowed;
        app_perf_count(APP_PERF_ACQUIRE,0);
        result = ESP_OK;
    }
    xSemaphoreGive(lock);
    return result;
}
esp_err_t app_frame_release(app_frame_lease_t *lease) {
    if (!lock || !lease) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock,portMAX_DELAY);
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (borrowed.frame && lease->frame == borrowed.frame && lease->token == borrowed.token &&
        lease->session == borrowed.session && lease->sequence == borrowed.sequence) {
        memset(&borrowed,0,sizeof(borrowed));
        memset(lease,0,sizeof(*lease));
        result = ESP_OK;
    }
    xSemaphoreGive(lock);
    return result;
}
bool app_frame_notification_claim(void) {
    if (!lock) return false;
    xSemaphoreTake(lock,portMAX_DELAY);
    bool claim = owner && !notification_pending;
    if (claim) notification_pending = true;
    xSemaphoreGive(lock);
    return claim;
}
void app_frame_notification_clear(void) {
    if (!lock) return;
    xSemaphoreTake(lock,portMAX_DELAY);
    notification_pending = false;
    xSemaphoreGive(lock);
}
esp_err_t app_frame_get(uint32_t session, uint32_t after, tinyrt_frame_t *frame, uint32_t *seq) {
    if (!lock || !frame || !seq || !session)
        return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock, portMAX_DELAY);
    esp_err_t e = ESP_ERR_NOT_FOUND;
    if (owner == session && sequence != after) {
        int64_t started = app_perf_now();
        copy_frame(frame,latest);
        app_perf_sample(APP_PERF_DIAGNOSTIC_COPY,started,
                        8+latest->count*sizeof(latest->commands[0])+latest->pixel_bytes);
        *seq = sequence;
        e = ESP_OK;
    }
    xSemaphoreGive(lock);
    return e;
}
