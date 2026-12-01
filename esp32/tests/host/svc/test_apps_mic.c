/* 单步运行产品采集任务。每步代表一次 DMA 完成，便于复现满环和关闭边界。 */
#include "svc_apps_mic_internal.h"
#include "svc_mic_record.h"
#include "svc_audio_session.h"
#include "tinyrt_mic_features.h"
#include "bsp_audio.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

static void (*task)(void *);
static jmp_buf yielded;
static int held, users, reads, gain;
static bool playing, fail_read;
static int64_t now_us;
SemaphoreHandle_t xSemaphoreCreateRecursiveMutexStatic(StaticSemaphore_t *mem) { return mem; }
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t s, TickType_t t)
{ (void)s; (void)t; ++held; return pdTRUE; }
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t s) { (void)s; assert(held > 0); --held; return pdTRUE; }
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, void *handle)
{ (void)name; (void)stack; (void)arg; (void)prio; (void)handle; assert(!task); task=fn; return pdPASS; }
void vTaskDelay(unsigned ticks) { assert(ticks && !held); longjmp(yielded, 1); }
void vTaskDelete(TaskHandle_t h) { (void)h; assert(!held); task=NULL; }
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t h) { (void)h; return 1024; }
int64_t esp_timer_get_time(void) { return now_us; }
esp_err_t svc_audio_acquire(svc_audio_user_t u) { assert(u==SVC_AUDIO_RX && !users); ++users; return ESP_OK; }
esp_err_t svc_audio_release(svc_audio_user_t u) { assert(u==SVC_AUDIO_RX && users==1); --users; return ESP_OK; }
bool svc_audio_playback(void) { return playing; }
esp_err_t bsp_audio_set_mic_gain(int db) { assert(users==1); gain=db; return ESP_OK; }
esp_err_t bsp_audio_read(void *dst,size_t n) {
    assert(users==1 && n==320); ++reads; now_us+=10000;
    for (unsigned i=0;i<160;++i) ((int16_t *)dst)[i]=(int16_t)(i%2 ? reads : -reads);
    return fail_read ? ESP_FAIL : ESP_OK;
}
static void steps(unsigned count) {
    for (unsigned i=0;i<count;++i) if(setjmp(yielded)==0 && task) task(NULL);
}
typedef struct { int16_t pcm[160]; tinyrt_mic_frame_t frame; uint32_t gain,index; } debug_block_t;
int main(void)
{
    int16_t pcm[160];
    tinyrt_mic_frame_t frames[100];
    int32_t level[3];
    debug_block_t block;
    uint32_t lost; bool done;
    assert(svc_apps_mic_open(16000,1)==-2);
    svc_apps_mic_guest_allowed(true);
    assert(svc_apps_mic_open(16000,7)==0 && gain==24 && svc_apps_mic_requested());
    assert(svc_apps_mic_open(16000,1)==1);
    steps(12); assert(!reads && svc_apps_mic_read(pcm,320)==0);
    svc_apps_mic_indicator_visible(); steps(10);
    assert(reads==10 && svc_apps_mic_read(pcm,320)==0);
    assert(svc_apps_mic_gain(35)==30 && gain==30);
    assert(svc_apps_mic_record_start(1,24,true)==-2);
    assert(svc_apps_mic_record_start(1,-1,true)==30);
    playing=true; steps(1);
    assert(svc_apps_mic_read(pcm,320)==320 && pcm[0]==-11);
    assert(svc_apps_mic_features(frames,32)==32 && frames[0].seq==0);
    assert((frames[0].flags & (TINYRT_MICF_PLAYBACK|TINYRT_MICF_SETTLING))==(TINYRT_MICF_PLAYBACK|TINYRT_MICF_SETTLING));
    assert(svc_apps_mic_record_read(&block,sizeof(block),&lost,&done)==360 && done && !lost);
    assert((block.gain & 0xffff)==30 && (block.gain >> 16)==(TINYRT_MICF_PLAYBACK|TINYRT_MICF_SETTLING));
    assert(!block.index && !memcmp(pcm,block.pcm,320) && !memcmp(frames,&block.frame,32));
    svc_apps_mic_record_close(); assert(svc_apps_mic_requested());
    playing=false; steps(TINYRT_MIC_RING_FRAMES+3);
    assert(svc_apps_mic_take_level(level) && level[0]>=110 && level[0]==level[1]);
    assert(!svc_apps_mic_take_level(level));
    assert(svc_apps_mic_features(frames,sizeof(frames))==3200);
    assert(frames[0].seq==4 && frames[99].seq==103);
    assert(svc_apps_mic_features(frames,sizeof(frames))==3200);
    assert(frames[99].seq==203 && (frames[99].flags&TINYRT_MICF_OVERRUN));
    assert(svc_apps_mic_read(pcm,320)==320 && pcm[0]==-15);
    svc_apps_mic_guest_allowed(false); steps(1);
    assert(!task && !users && !svc_apps_mic_requested() && svc_apps_mic_read(pcm,320)==-2);
    /* 独立录音在屏幕变暗时终止并销毁尚未取走的数据。 */
    assert(svc_apps_mic_record_start(120,-1,false)==24);
    svc_apps_mic_indicator_visible(); steps(115);
    assert(svc_apps_mic_record_read(&block,sizeof(block),&lost,&done)==360 && lost==5 && block.index==5);
    svc_apps_mic_screen_block(true); steps(1);
    assert(!task && !users && svc_apps_mic_record_read(&block,sizeof(block),&lost,&done)==-2);
    assert(svc_apps_mic_record_start(1,-1,false)==-2);
    svc_apps_mic_screen_block(false);
    assert(svc_apps_mic_record_start(1,6,true)==6);
    svc_apps_mic_indicator_visible(); steps(12);
    assert(!task && !users && !svc_apps_mic_requested());
    assert(svc_apps_mic_record_read(&block,sizeof(block),&lost,&done)==360 && done);
    svc_apps_mic_record_close();
    svc_apps_mic_guest_allowed(true);
    assert(svc_apps_mic_open(16000,2)==0);
    svc_apps_mic_indicator_visible(); fail_read=true; steps(2);
    assert(!task && !users && !svc_apps_mic_requested() && svc_apps_mic_close()==0);
    puts("MIC PASS privacy, rings, overrun, gain, levels, side tap, automatic stop, read failure");
    return 0;
}
