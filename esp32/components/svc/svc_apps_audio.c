#include "svc_apps_audio.h"
#include "bsp_audio.h"
#include "svc_settings.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

/* 固定五份缓冲：最多一个正在播放，四个等待；worker 不引用 Guest 或 manager。 */
#define AUDIO_SLOTS 5u
#define AUDIO_CHUNK_BYTES 320u
/* BSP TX DMA holds at most 90 ms (6 * 240 frames / 16 kHz). Keep
 * the speaker enabled while waiting for the next clip and for the tail to
 * drain. This is an idle deadline, never extra PCM inserted between clips. */
#define AUDIO_IDLE_MS 150u
typedef struct {
    uint32_t epoch,length;
    uint8_t pcm[TINYRT_AUDIO_MAX_BYTES];
} audio_clip_t;
static const char *TAG="svc_apps_audio";
static QueueHandle_t available,pending;
static audio_clip_t *clips;
static atomic_uint epoch;

static void worker(void *unused)
{
    (void)unused;
    bool ready=false,enabled=false;
    int volume=-1;
    for (;;) {
        audio_clip_t *clip=NULL;
        if(xQueueReceive(pending,&clip,enabled?pdMS_TO_TICKS(AUDIO_IDLE_MS):portMAX_DELAY)!=pdTRUE) {
            if(enabled)(void)bsp_audio_enable(false);
            enabled=false;
            continue;
        }
        /* A stop marker is FIFO-ordered before clips from the next session.
         * Only this worker closes hardware, after all prior writes complete. */
        if(!clip) {
            if(ready) {
                esp_err_t result=bsp_audio_deinit();
                ready=false;enabled=false;volume=-1;
                if(result!=ESP_OK)ESP_LOGW(TAG,"audio release failed: %s",esp_err_to_name(result));
            }
            continue;
        }
        if(clip->epoch==atomic_load(&epoch)) {
            if(!ready)ready=bsp_audio_init(TINYRT_AUDIO_SAMPLE_RATE,16,1)==ESP_OK;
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
                for(uint32_t offset=0;result==ESP_OK && offset<clip->length &&
                    clip->epoch==atomic_load(&epoch);offset+=AUDIO_CHUNK_BYTES) {
                    uint32_t length=clip->length-offset;
                    if(length>AUDIO_CHUNK_BYTES)length=AUDIO_CHUNK_BYTES;
                    result=bsp_audio_write(clip->pcm+offset,length);
                }
                /* Continuous FIFO playback: no silence, delay or PA toggle at
                 * clip boundaries. Cancellation/error releases DMA before a
                 * later session can enable the speaker; old samples cannot leak. */
                if(result!=ESP_OK || clip->epoch!=atomic_load(&epoch)) {
                    (void)bsp_audio_enable(false);
                    esp_err_t released=bsp_audio_deinit();
                    ready=false;enabled=false;volume=-1;
                    if(released!=ESP_OK)ESP_LOGW(TAG,"audio release failed: %s",esp_err_to_name(released));
                }
                if(result!=ESP_OK)ESP_LOGW(TAG,"playback failed: %s",esp_err_to_name(result));
            }
        }
        xQueueSend(available,&clip,0);
    }
}
static tinyrt_status_t play(void *ctx,const void *pcm,uint32_t length,uint32_t rate)
{
    (void)ctx;
    if(!pcm || !length || length>TINYRT_AUDIO_MAX_BYTES || (length&1u) || rate!=TINYRT_AUDIO_SAMPLE_RATE)
        return TINYRT_INVALID_ARGUMENT;
    audio_clip_t *clip=NULL;
    if(xQueueReceive(available,&clip,0)!=pdTRUE)return TINYRT_BUSY;
    clip->epoch=atomic_load(&epoch);clip->length=length;
    memcpy(clip->pcm,pcm,length);
    if(xQueueSend(pending,&clip,0)!=pdTRUE) {
        xQueueSend(available,&clip,0);return TINYRT_BUSY;
    }
    return TINYRT_OK;
}
static void stop(void *ctx)
{
    (void)ctx;
    atomic_fetch_add(&epoch,1);
    audio_clip_t *clip=NULL;
    while(xQueueReceive(pending,&clip,0)==pdTRUE)
        if(clip)xQueueSend(available,&clip,0);
    /* Manager owns play/stop ordering; a new play can only enqueue after this. */
    clip=NULL;
    xQueueSend(pending,&clip,0);
}
tinyrt_status_t svc_apps_audio_init(tinyrt_manager_audio_t *adapter)
{
    if(!adapter)return TINYRT_INVALID_ARGUMENT;
    if(!clips) {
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
