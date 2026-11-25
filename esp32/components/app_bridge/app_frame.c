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
#ifdef _MSC_VER
#include <windows.h>
typedef volatile LONG scratch_atomic_t;
static uint32_t scratch_load(scratch_atomic_t *p) { return (uint32_t)InterlockedCompareExchange(p,0,0); }
static void scratch_store(scratch_atomic_t *p,uint32_t n) { InterlockedExchange(p,(LONG)n); }
static uint32_t scratch_add(scratch_atomic_t *p,uint32_t n) { return (uint32_t)InterlockedExchangeAdd(p,(LONG)n)+n; }
static void scratch_peak(scratch_atomic_t *p,uint32_t n) {
    uint32_t old=scratch_load(p);
    while(old<n) { uint32_t seen=(uint32_t)InterlockedCompareExchange(p,(LONG)n,(LONG)old);if(seen==old)break;old=seen; }
}
#else
#include <stdatomic.h>
typedef atomic_uint scratch_atomic_t;
static uint32_t scratch_load(scratch_atomic_t *p) { return atomic_load(p); }
static void scratch_store(scratch_atomic_t *p,uint32_t n) { atomic_store(p,n); }
static uint32_t scratch_add(scratch_atomic_t *p,uint32_t n) { return atomic_fetch_add(p,n)+n; }
static void scratch_peak(scratch_atomic_t *p,uint32_t n) {
    unsigned old=atomic_load(p);
    while(old<n && !atomic_compare_exchange_weak(p,&old,n)) {}
}
#endif
enum { SCR_ACTIVE_COUNT,SCR_ACTIVE_BYTES,SCR_PEAK_BYTES,SCR_ALLOCS,SCR_FREES,
       SCR_BEFORE_FREE,SCR_BEFORE_LARGEST,SCR_ALLOC_FREE,SCR_ALLOC_LARGEST,SCR_RELEASE_FREE,SCR_RELEASE_LARGEST,SCR_FIELDS };
static scratch_atomic_t scratch_stats[SCR_FIELDS],scratch_max_rows=16;
static void scratch_heap_snapshot(unsigned index) {
#ifdef ESP_PLATFORM
    const uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    scratch_store(&scratch_stats[index],(uint32_t)heap_caps_get_free_size(caps));
    scratch_store(&scratch_stats[index+1],(uint32_t)heap_caps_get_largest_free_block(caps));
#else
    (void)index;
#endif
}
static void *scratch_registered(void *p) {
#ifdef ESP_PLATFORM
    if(p) {
        uint32_t bytes=(uint32_t)heap_caps_get_allocated_size(p);
        scratch_add(&scratch_stats[SCR_ACTIVE_COUNT],1);
        scratch_peak(&scratch_stats[SCR_PEAK_BYTES],scratch_add(&scratch_stats[SCR_ACTIVE_BYTES],bytes));
        scratch_add(&scratch_stats[SCR_ALLOCS],1);
        scratch_heap_snapshot(SCR_ALLOC_FREE);
    }
#endif
    return p;
}
void app_frame_scratch_free(void *p) {
    if(!p)return;
#ifdef ESP_PLATFORM
    uint32_t bytes=(uint32_t)heap_caps_get_allocated_size(p);
#endif
    free(p);
#ifdef ESP_PLATFORM
    scratch_add(&scratch_stats[SCR_ACTIVE_BYTES],0u-bytes);
    scratch_add(&scratch_stats[SCR_ACTIVE_COUNT],UINT32_MAX);
    scratch_add(&scratch_stats[SCR_FREES],1);
    scratch_heap_snapshot(SCR_RELEASE_FREE);
#endif
}
esp_err_t app_frame_scratch_max_rows_set(uint32_t rows) {
    if(rows!=8 && rows!=16 && rows!=32)return ESP_ERR_INVALID_ARG;
    scratch_store(&scratch_max_rows,rows);return ESP_OK;
}
void app_frame_scratch_status_get(app_frame_scratch_status_t *out) {
    if(!out)return;
    *out=(app_frame_scratch_status_t){
        scratch_load(&scratch_stats[SCR_ACTIVE_COUNT]),scratch_load(&scratch_stats[SCR_ACTIVE_BYTES]),
        scratch_load(&scratch_stats[SCR_PEAK_BYTES]),scratch_load(&scratch_stats[SCR_ALLOCS]),
        scratch_load(&scratch_stats[SCR_FREES]),scratch_load(&scratch_max_rows),
        scratch_load(&scratch_stats[SCR_BEFORE_FREE]),scratch_load(&scratch_stats[SCR_BEFORE_LARGEST]),
        scratch_load(&scratch_stats[SCR_ALLOC_FREE]),scratch_load(&scratch_stats[SCR_ALLOC_LARGEST]),
        scratch_load(&scratch_stats[SCR_RELEASE_FREE]),scratch_load(&scratch_stats[SCR_RELEASE_LARGEST])};
}
static SemaphoreHandle_t lock;
static tinyrt_frame_t *back, *ready, *front, *latest;
static uint32_t owner, sequence, token_counter;
static app_frame_lease_t borrowed;
static app_font_t *session_font;
static bool notification_pending;
static int64_t published_at;
static bool valid(const tinyrt_frame_t *frame) {
    return frame && frame->count && frame->count <= TINYRT_FRAME_MAX_COMMANDS &&
           frame->pixel_bytes <= sizeof(frame->pixels) &&
           frame->gfx_bytes <= sizeof(frame->gfx_records) && frame->damage_count <= 8;
}
static void copy_frame(tinyrt_frame_t *dst,const tinyrt_frame_t *src) {
    tinyrt_frame_release(dst);
    dst->gfx_bytes=src->gfx_bytes; dst->gfx_flags=src->gfx_flags;
    dst->gfx_scale=src->gfx_scale; dst->damage_count=src->damage_count;
    memcpy(dst->damage,src->damage,sizeof(dst->damage));
    if(src->gfx_bytes) memcpy(dst->gfx_records,src->gfx_records,src->gfx_bytes);
    dst->gfx_resources=src->gfx_resources;
    tinyrt_gfx_resources_retain(dst->gfx_resources);
    dst->count = src->count;
    dst->pixel_bytes = src->pixel_bytes;
    memcpy(dst->commands,src->commands,src->count*sizeof(src->commands[0]));
    if (src->pixel_bytes) memcpy(dst->pixels,src->pixels,src->pixel_bytes);
}
#ifdef ESP_PLATFORM
static void *scratch_internal_alloc(size_t bytes) {
    const uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    /* 当前帧借用 SRAM，预留 16 KiB；它是 CPU 绘制缓冲，不改变面板 DMA 条带。 */
    if(bytes<=SIZE_MAX-16384u && heap_caps_get_free_size(caps)>=bytes+16384u &&
       heap_caps_get_largest_free_block(caps)>=bytes)return heap_caps_malloc(bytes,caps);
    return NULL;
}
static void *scratch_psram_alloc(size_t bytes) {
    void *scratch=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    app_perf_count(scratch?APP_PERF_SCRATCH_PSRAM:APP_PERF_SCRATCH_DIRECT,0);
    return scratch;
}
#endif
void *app_frame_scratch_alloc(size_t bytes) {
    scratch_heap_snapshot(SCR_BEFORE_FREE);
#ifdef ESP_PLATFORM
    void *scratch=scratch_internal_alloc(bytes);
    if(scratch) { app_perf_count(APP_PERF_SCRATCH_INTERNAL,0);return scratch_registered(scratch); }
    return scratch_registered(scratch_psram_alloc(bytes));
#else
    return calloc(1,bytes);
#endif
}
void *app_frame_scratch_alloc_rows(uint32_t stride,uint32_t *rows) {
    if(!rows || !stride || stride>UINT32_MAX/32u)return NULL;
    uint32_t maximum=scratch_load(&scratch_max_rows);
    *rows=maximum;
    scratch_heap_snapshot(SCR_BEFORE_FREE);
#ifdef ESP_PLATFORM
    for(uint32_t candidate=maximum;candidate>=8;candidate/=2) {
        void *scratch=scratch_internal_alloc((size_t)stride*candidate);
        if(scratch) {
            *rows=candidate;
            app_perf_count(candidate==32?APP_PERF_SCRATCH_INTERNAL:
                           candidate==16?APP_PERF_SCRATCH_INTERNAL_16:APP_PERF_SCRATCH_INTERNAL_8,0);
            return scratch_registered(scratch);
        }
    }
    return scratch_registered(scratch_psram_alloc((size_t)stride*maximum));
#else
    return calloc(maximum,stride);
#endif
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
    tinyrt_frame_release(back); tinyrt_frame_release(ready); tinyrt_frame_release(front);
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
    app_font_t *font = session_font;
    session_font = NULL;
    xSemaphoreGive(lock);
    app_font_release(font);
    vSemaphoreDelete(lock); lock = 0;
    tinyrt_frame_release(back); tinyrt_frame_release(ready); tinyrt_frame_release(front);
    free(back); free(ready); free(front);
    back = ready = front = NULL;
    return ESP_OK;
}
tinyrt_frame_t *app_frame_back(void) { return back; }
static void published(uint32_t session) {
    published_at=app_perf_now();
    latest = ready;
    owner = session;
    if (++sequence == 0) ++sequence;
    app_perf_count(APP_PERF_PUBLISH,ready->pixel_bytes);
}
/* 未显示的独立帧可合并 damage；依赖前帧的增量命令必须等待消费。 */
static bool dependent_frame(const tinyrt_frame_t *frame) {
    return frame->gfx_bytes && (frame->gfx_flags&TINYRT_GFX_KEEP_PREVIOUS) &&
           !(frame->gfx_flags&TINYRT_GFX_RECONSTRUCTIBLE);
}
static bool dependent_pending(uint32_t session,const tinyrt_frame_t *incoming) {
    return owner==session && latest==ready &&
           (dependent_frame(ready) || dependent_frame(incoming));
}
static void merge_pending_damage(uint32_t session,tinyrt_frame_t *frame) {
    if(owner!=session || latest!=ready || !frame->gfx_bytes)return;
    if(!ready->damage_count || !frame->damage_count) { frame->damage_count=0;return; }
    for(uint32_t i=0;i<ready->damage_count;i++)tinyrt_gfx_damage_merge(frame,&ready->damage[i]);
}
esp_err_t app_frame_publish_swap(uint32_t session,tinyrt_frame_t **producer) {
    if (!lock || !session || !producer || !valid(*producer)) return ESP_ERR_INVALID_ARG;
    int64_t wait_started=app_perf_now();
    xSemaphoreTake(lock,portMAX_DELAY);
    app_perf_sample(APP_PERF_PUBLISH_WAIT,wait_started,0);
    if (*producer != back) { xSemaphoreGive(lock); return ESP_ERR_INVALID_STATE; }
    if(dependent_pending(session,back)) { xSemaphoreGive(lock);return ESP_ERR_INVALID_STATE; }
    merge_pending_damage(session,back);
    if (owner == session && latest == ready) app_perf_count(APP_PERF_SUPERSEDE,0);
    tinyrt_frame_t *previous = ready;
    ready = back; back = previous; *producer = back;
    tinyrt_frame_release(back);
    published(session);
    xSemaphoreGive(lock);
    return ESP_OK;
}
void app_frame_publish(uint32_t session, const tinyrt_frame_t *frame) {
    if (!lock || !session || !valid(frame))
        return;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (owner == session && latest == ready) app_perf_count(APP_PERF_SUPERSEDE,0);
    /* Legacy diagnostic publisher cannot signal backpressure; dependent native
     * updates use publish_swap and its explicit retry result. */
    if(dependent_pending(session,frame)) { xSemaphoreGive(lock);return; }
    uint32_t pending_count=0;
    tinyrt_gfx_damage_t pending_damage[8];
    bool pending=owner==session && latest==ready;
    if(pending) {
        pending_count=ready->damage_count;
        memcpy(pending_damage,ready->damage,sizeof(pending_damage));
    }
    copy_frame(ready,frame);
    if(pending && ready->gfx_bytes) {
        if(!pending_count || !ready->damage_count)ready->damage_count=0;
        else for(uint32_t i=0;i<pending_count;i++)tinyrt_gfx_damage_merge(ready,&pending_damage[i]);
    }
    published(session);
    xSemaphoreGive(lock);
}
void app_frame_set_font(app_font_t *font) {
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    app_font_t *previous = session_font;
    app_font_retain(font);
    session_font = font;
    xSemaphoreGive(lock);
    app_font_release(previous);
}
void app_frame_clear(void) {
    if (!lock)
        return;
    xSemaphoreTake(lock, portMAX_DELAY);
    owner = 0; latest = NULL;
    app_font_t *font = session_font;
    session_font = NULL;
    xSemaphoreGive(lock);
    app_font_release(font);
}
esp_err_t app_frame_acquire(uint32_t session,uint32_t after,app_frame_lease_t *lease) {
    if (!lock || !session || !lease) return ESP_ERR_INVALID_ARG;
    int64_t wait_started=app_perf_now();
    xSemaphoreTake(lock,portMAX_DELAY);
    app_perf_sample(APP_PERF_ACQUIRE_WAIT,wait_started,0);
    esp_err_t result = ESP_ERR_NOT_FOUND;
    if (borrowed.frame) result = ESP_ERR_INVALID_STATE;
    else if (owner == session && sequence != after) {
        if (latest == ready) {
            tinyrt_frame_t *previous = front;
            front = ready; ready = previous; latest = front;
        }
        if (++token_counter == 0) ++token_counter;
        app_font_retain(session_font);
        borrowed = (app_frame_lease_t){front,owner,sequence,token_counter,session_font};
        *lease = borrowed;
        app_perf_count(APP_PERF_ACQUIRE,0);
        app_perf_sample(APP_PERF_READY_WAIT,published_at,0);
        result = ESP_OK;
    }
    xSemaphoreGive(lock);
    return result;
}
esp_err_t app_frame_release(app_frame_lease_t *lease) {
    if (!lock || !lease) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock,portMAX_DELAY);
    esp_err_t result = ESP_ERR_INVALID_STATE;
    app_font_t *font = NULL;
    if (borrowed.frame && lease->frame == borrowed.frame && lease->token == borrowed.token &&
        lease->session == borrowed.session && lease->sequence == borrowed.sequence) {
        font = borrowed.font;
        memset(&borrowed,0,sizeof(borrowed));
        memset(lease,0,sizeof(*lease));
        result = ESP_OK;
    }
    xSemaphoreGive(lock);
    app_font_release(font);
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
