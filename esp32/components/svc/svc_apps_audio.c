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
    bool ready=false;
    for (;;) {
        audio_clip_t *clip=NULL;
        xQueueReceive(pending,&clip,portMAX_DELAY);
        /* A stop marker is FIFO-ordered before clips from the next session.
         * Only this worker closes hardware, after all prior writes complete. */
        if(!clip) {
            if(ready) {
                esp_err_t result=bsp_audio_deinit();
                ready=false;
                if(result!=ESP_OK)ESP_LOGW(TAG,"audio release failed: %s",esp_err_to_name(result));
            }
            continue;
        }
        if(clip->epoch==atomic_load(&epoch)) {
            if(!ready)ready=bsp_audio_init(TINYRT_AUDIO_SAMPLE_RATE,16,1)==ESP_OK;
            if(ready && clip->epoch==atomic_load(&epoch)) {
                esp_err_t result=bsp_audio_set_volume(svc_settings_volume_get());
                if(result==ESP_OK)result=bsp_audio_enable(true);
                for(uint32_t offset=0;result==ESP_OK && offset<clip->length &&
                    clip->epoch==atomic_load(&epoch);offset+=AUDIO_CHUNK_BYTES) {
                    uint32_t length=clip->length-offset;
                    if(length>AUDIO_CHUNK_BYTES)length=AUDIO_CHUNK_BYTES;
                    result=bsp_audio_write(clip->pcm+offset,length);
                }
                /* 补足静音尾段，避免提前关功放切掉短音效末尾；取消按块检查。 */
                static const uint8_t silence[AUDIO_CHUNK_BYTES]={0};
                for(unsigned i=0;i<10 && result==ESP_OK && clip->epoch==atomic_load(&epoch);++i)
                    result=bsp_audio_write(silence,sizeof(silence));
                if(result==ESP_OK && clip->epoch==atomic_load(&epoch))vTaskDelay(pdMS_TO_TICKS(20));
                (void)bsp_audio_enable(false);
                /* 取消后静音排空已入队的样本，新应用开功放时不能听到旧声音。 */
                if(result==ESP_OK && clip->epoch!=atomic_load(&epoch)) {
                    for(unsigned i=0;i<10 && result==ESP_OK;++i)
                        result=bsp_audio_write(silence,sizeof(silence));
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
