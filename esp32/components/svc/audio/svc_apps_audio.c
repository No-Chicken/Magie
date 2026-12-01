#include "svc_apps_audio.h"
#include "svc_audio_session.h"
#include "bsp_audio.h"
#include "svc_settings.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* 固定五份缓冲：最多一个正在播放，四个等待；worker 不引用 Guest 或 manager。 */
#define AUDIO_SLOTS 5u
#define STREAM_BYTES (TINYRT_AUDIO_SAMPLE_RATE * sizeof(int16_t))
#define AUDIO_CHUNK_BYTES 320u
/* BSP TX DMA holds at most 90 ms (6 * 240 frames / 16 kHz). Keep
 * the speaker enabled while waiting for the next clip and for the tail to
 * drain. This is an idle deadline, never extra PCM inserted between clips. */
#define AUDIO_IDLE_MS 150u
typedef struct {
    uint32_t epoch,length,tone_hz,stream_bytes;
    uint8_t pcm[TINYRT_AUDIO_MAX_BYTES];
} audio_clip_t;
static const char *TAG="svc_apps_audio";
static QueueHandle_t available,pending;
static audio_clip_t *clips;
static atomic_uint epoch,stream_used;
/* 相邻的流式写入共用队尾 PCM 块；短语音帧也能填满一秒。 */
static StaticSemaphore_t stream_storage;
static SemaphoreHandle_t stream_lock;
static audio_clip_t *stream_tail;

static void release_clip(audio_clip_t *clip)
{
    atomic_fetch_sub(&stream_used,clip->stream_bytes);
    xQueueSend(available,&clip,0);
}


static void worker(void *unused)
{
    (void)unused;
    bool ready=false,enabled=false;
    int volume=-1;
    for (;;) {
        audio_clip_t *clip=NULL;
        if(xQueueReceive(pending,&clip,enabled?pdMS_TO_TICKS(AUDIO_IDLE_MS):portMAX_DELAY)!=pdTRUE) {
            if(enabled)(void)bsp_audio_enable(false);
            if(ready) {
                esp_err_t err=svc_audio_release(SVC_AUDIO_TX);
                if(err!=ESP_OK)ESP_LOGW(TAG,"audio release failed: %s",esp_err_to_name(err));
            }
            ready=false; enabled=false; volume=-1;
            continue;
        }
        /* A stop marker is FIFO-ordered before clips from the next session.
         * Only this worker closes hardware, after all prior writes complete. */
        if(!clip) {
            if(ready) {
                if(enabled)(void)bsp_audio_enable(false);
                esp_err_t result=svc_audio_release(SVC_AUDIO_TX);
                ready=false;enabled=false;volume=-1;
                if(result!=ESP_OK)ESP_LOGW(TAG,"audio release failed: %s",esp_err_to_name(result));
            }
            continue;
        }
        xSemaphoreTakeRecursive(stream_lock, portMAX_DELAY);
        if (stream_tail == clip) stream_tail = NULL;
        xSemaphoreGiveRecursive(stream_lock);
        if(clip->epoch==atomic_load(&epoch)) {
            if(!ready)ready=svc_audio_acquire(SVC_AUDIO_TX)==ESP_OK;
            if(ready && clip->epoch==atomic_load(&epoch)) {
                int desired_volume=svc_settings_volume_get();
                esp_err_t result=ESP_OK;
                if(volume!=desired_volume) {
                    result=bsp_audio_set_volume(desired_volume);
                    if(result==ESP_OK)volume=desired_volume;
                }
                if(result==ESP_OK&&!enabled) {
                    result=bsp_audio_enable(true);
                    enabled=result==ESP_OK;
                }
                uint32_t phase=0;
                int16_t tone[AUDIO_CHUNK_BYTES/2];
                for(uint32_t offset=0;result==ESP_OK && offset<clip->length &&
                    clip->epoch==atomic_load(&epoch);offset+=AUDIO_CHUNK_BYTES) {
                    uint32_t length=clip->length-offset;
                    if(length>AUDIO_CHUNK_BYTES)length=AUDIO_CHUNK_BYTES;
                    if (clip->tone_hz) {
                        for (uint32_t i=0;i<length/2;++i) {
                            tone[i]=phase<TINYRT_AUDIO_SAMPLE_RATE/2 ? 4096 : -4096;
                            phase=(phase+clip->tone_hz)%TINYRT_AUDIO_SAMPLE_RATE;
                        }
                        result=svc_audio_write(tone,length);
                    } else {
                        result=svc_audio_write(clip->pcm+offset,length);
                        if (result==ESP_OK && clip->stream_bytes) {
                            clip->stream_bytes-=length;
                            atomic_fetch_sub(&stream_used,length);
                        }
                    }
                }
                /* Continuous FIFO playback: no silence, delay or PA toggle at
                 * clip boundaries. Cancellation/error releases DMA before a
                 * later session can enable the speaker; old samples cannot leak. */
                if(result!=ESP_OK || clip->epoch!=atomic_load(&epoch)) {
                    (void)bsp_audio_enable(false);
                    esp_err_t released=svc_audio_release(SVC_AUDIO_TX);
                    ready=false;enabled=false;volume=-1;
                    if(released!=ESP_OK)ESP_LOGW(TAG,"audio release failed: %s",esp_err_to_name(released));
                }
                if(result!=ESP_OK)ESP_LOGW(TAG,"playback failed: %s",esp_err_to_name(result));
            }
        }
        release_clip(clip);
    }
}
/* The manager owner serializes producers. Only the worker returns credits. */
static tinyrt_status_t enqueue(const void *pcm,uint32_t length,uint32_t hz,uint32_t stream_bytes)
{
    audio_clip_t *clip=NULL;
    if (!clips) return TINYRT_BUSY;
    xSemaphoreTakeRecursive(stream_lock, portMAX_DELAY);
    if (stream_bytes && stream_tail) {
        memcpy(stream_tail->pcm + stream_tail->length, pcm, length);
        stream_tail->length += length;
        stream_tail->stream_bytes += stream_bytes;
        atomic_fetch_add(&stream_used, stream_bytes);
        xSemaphoreGiveRecursive(stream_lock);
        return TINYRT_OK;
    }
    if (xQueueReceive(available,&clip,0)!=pdTRUE) {
        xSemaphoreGiveRecursive(stream_lock);
        return TINYRT_BUSY;
    }
    clip->epoch=atomic_load(&epoch);
    clip->length=length;
    clip->tone_hz=hz;
    clip->stream_bytes=stream_bytes;
    if (pcm) memcpy(clip->pcm,pcm,length);
    atomic_fetch_add(&stream_used,stream_bytes);
    if (xQueueSend(pending,&clip,0)!=pdTRUE) {
        release_clip(clip);
        xSemaphoreGiveRecursive(stream_lock);
        return TINYRT_BUSY;
    }
    stream_tail = stream_bytes ? clip : NULL;
    xSemaphoreGiveRecursive(stream_lock);
    return TINYRT_OK;
}

static tinyrt_status_t play(void *ctx,const void *pcm,uint32_t length,uint32_t rate)
{
    (void)ctx;
    if (!pcm || !length || length>TINYRT_AUDIO_MAX_BYTES || (length&1u) || rate!=TINYRT_AUDIO_SAMPLE_RATE)
        return TINYRT_INVALID_ARGUMENT;
    return enqueue(pcm,length,0,0);
}

int32_t svc_apps_audio_queue_free(void)
{
    if (!clips) return -2;
    xSemaphoreTakeRecursive(stream_lock, portMAX_DELAY);
    bool writable = stream_tail || (uxQueueSpacesAvailable(pending) && uxQueueMessagesWaiting(available));
    int32_t space = writable ? (int32_t)(STREAM_BYTES - atomic_load(&stream_used)) : 0;
    xSemaphoreGiveRecursive(stream_lock);
    return space;
}

int32_t svc_apps_audio_write(const void *pcm,uint32_t length)
{
    if (!pcm || !length || (length&1u)) return -2;
    int32_t space=svc_apps_audio_queue_free();
    if (space<=0) return -2;
    if (length>(uint32_t)space) length=(uint32_t)space;
    return enqueue(pcm,length,0,length)==TINYRT_OK ? (int32_t)length : -2;
}

int32_t svc_apps_audio_tone(uint32_t hz,uint32_t ms)
{
    if (hz<20 || hz>=TINYRT_AUDIO_SAMPLE_RATE/2 || !ms || ms>1000) return -2;
    return enqueue(NULL,ms*(TINYRT_AUDIO_SAMPLE_RATE/1000)*2,hz,0)==TINYRT_OK ? 0 : -2;
}
static void stop(void *ctx)
{
    (void)ctx;
    atomic_fetch_add(&epoch,1);
    xSemaphoreTakeRecursive(stream_lock, portMAX_DELAY);
    stream_tail = NULL;
    xSemaphoreGiveRecursive(stream_lock);
    audio_clip_t *clip=NULL;
    while(xQueueReceive(pending,&clip,0)==pdTRUE)
        if(clip)release_clip(clip);
    /* Manager owns play/stop ordering; a new play can only enqueue after this. */
    clip=NULL;
    xQueueSend(pending,&clip,0);
}
tinyrt_status_t svc_apps_audio_init(tinyrt_manager_audio_t *adapter)
{
    if(!adapter)return TINYRT_INVALID_ARGUMENT;
    if(!clips) {
        if (!stream_lock) stream_lock = xSemaphoreCreateRecursiveMutexStatic(&stream_storage);
        if (!stream_lock) return TINYRT_NO_MEMORY;
        clips=calloc(AUDIO_SLOTS,sizeof(*clips));
        available=xQueueCreate(AUDIO_SLOTS,sizeof(audio_clip_t *));
        pending=xQueueCreate(AUDIO_SLOTS-1,sizeof(audio_clip_t *));
        if(!clips || !available || !pending)goto failed;
        for(unsigned i=0;i<AUDIO_SLOTS;++i){audio_clip_t *clip=&clips[i];xQueueSend(available,&clip,0);}
        if(xTaskCreate(worker,"apps_audio",4096,NULL,4,NULL)!=pdPASS)goto failed;
    }
    *adapter=(tinyrt_manager_audio_t){NULL,play,stop};
    return TINYRT_OK;
failed:
    if(available)vQueueDelete(available);
    if(pending)vQueueDelete(pending);
    free(clips);clips=NULL;available=NULL;pending=NULL;
    return TINYRT_NO_MEMORY;
}
