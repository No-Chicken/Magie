/* Production audio worker, real concurrent queues; only hardware is replaced. */
#include "svc_apps_audio.h"
#include "svc_audio_session.h"
#include "freertos/semphr.h"
#include "bsp_audio.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <assert.h>
#include <threads.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#define CHECK(c) do { if(!(c)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c);exit(1);} }while(0)
struct fake_queue { mtx_t lock;cnd_t changed;void *items[5];unsigned head,count,capacity; };
static atomic_bool quit;
static thrd_t worker_thread;
static void (*worker_fn)(void *);
static void *worker_arg;
static mtx_t hardware_lock;
static cnd_t hardware_changed;
static unsigned initialized,closed,writes;
static bool hold_write,in_write,device_ready;
static bool speaker_enabled,capture_pcm;
static unsigned captured_bytes,muted_during_capture,delay_ticks;
static uint8_t captured[1280];
static atomic_int volume=64,last_volume;
static int64_t clock_us;
int64_t esp_timer_get_time(void) { return clock_us; }
SemaphoreHandle_t xSemaphoreCreateRecursiveMutexStatic(StaticSemaphore_t *p){CHECK(mtx_init((mtx_t *)p,mtx_recursive)==thrd_success);return p;}
int xSemaphoreTakeRecursive(SemaphoreHandle_t p,TickType_t timeout){(void)timeout;return mtx_lock((mtx_t *)p)==thrd_success;}
int xSemaphoreGiveRecursive(SemaphoreHandle_t p){return mtx_unlock((mtx_t *)p)==thrd_success;}
QueueHandle_t xQueueCreate(unsigned n,unsigned size){
 assert(size==sizeof(void *)&&n<=5);struct fake_queue *q=calloc(1,sizeof(*q));assert(q);
 q->capacity=n;assert(mtx_init(&q->lock,mtx_plain)==thrd_success);assert(cnd_init(&q->changed)==thrd_success);return q;
}
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t handle){
 struct fake_queue *q=handle;mtx_lock(&q->lock);unsigned count=q->count;mtx_unlock(&q->lock);return count;
}
UBaseType_t uxQueueSpacesAvailable(QueueHandle_t handle){
 struct fake_queue *q=handle;return q->capacity-uxQueueMessagesWaiting(handle);
}
int xQueueSend(QueueHandle_t handle,const void *value,TickType_t timeout){
 struct fake_queue *q=handle;
 (void)timeout;mtx_lock(&q->lock);if(q->count==q->capacity){mtx_unlock(&q->lock);return 0;}
 q->items[(q->head+q->count++)%q->capacity]=*(void *const *)value;cnd_signal(&q->changed);mtx_unlock(&q->lock);return pdTRUE;
}
int xQueueReceive(QueueHandle_t handle,void *value,TickType_t timeout){
 struct fake_queue *q=handle;
 mtx_lock(&q->lock);
 struct timespec until;timespec_get(&until,TIME_UTC);
 until.tv_sec+=timeout/1000;until.tv_nsec+=(long)(timeout%1000)*1000000;
 if(until.tv_nsec>=1000000000){until.tv_sec++;until.tv_nsec-=1000000000;}
 while(!q->count){if(!timeout){mtx_unlock(&q->lock);return 0;}
  if(atomic_load(&quit)){mtx_unlock(&q->lock);thrd_exit(0);}
  if(timeout==portMAX_DELAY)cnd_wait(&q->changed,&q->lock);
  else if(cnd_timedwait(&q->changed,&q->lock,&until)==thrd_timedout){mtx_unlock(&q->lock);return 0;}}
 *(void **)value=q->items[q->head++%q->capacity];q->count--;mtx_unlock(&q->lock);return pdTRUE;
}
void vQueueDelete(QueueHandle_t handle){struct fake_queue *q=handle;cnd_destroy(&q->changed);mtx_destroy(&q->lock);free(q);}
static int run_worker(void *unused){(void)unused;worker_fn(worker_arg);return 0;}
int xTaskCreate(void (*fn)(void *),const char *name,unsigned stack,void *arg,unsigned priority,void *handle){
 (void)name;(void)priority;(void)handle;assert(stack==4096);worker_fn=fn;worker_arg=arg;return thrd_create(&worker_thread,run_worker,NULL)==thrd_success?pdPASS:0;
}
void vTaskDelay(unsigned ticks){mtx_lock(&hardware_lock);if(capture_pcm)delay_ticks+=ticks;mtx_unlock(&hardware_lock);thrd_yield();}
int svc_settings_volume_get(void){return atomic_load(&volume);}
esp_err_t bsp_audio_init(uint32_t rate,uint8_t bits,uint8_t channels){
 assert(rate==TINYRT_AUDIO_SAMPLE_RATE&&bits==16&&channels==1);mtx_lock(&hardware_lock);assert(!device_ready);device_ready=true;initialized++;cnd_broadcast(&hardware_changed);mtx_unlock(&hardware_lock);return ESP_OK;
}
esp_err_t bsp_audio_set_volume(int value){atomic_store(&last_volume,value);return ESP_OK;}
esp_err_t bsp_audio_enable(bool enable){mtx_lock(&hardware_lock);speaker_enabled=enable;if(capture_pcm&&!enable&&captured_bytes<sizeof(captured))muted_during_capture++;mtx_unlock(&hardware_lock);return ESP_OK;}
esp_err_t bsp_audio_write(const void *data,size_t length){
 assert(data&&length);mtx_lock(&hardware_lock);assert(device_ready);in_write=true;writes++;cnd_broadcast(&hardware_changed);
 while(hold_write)cnd_wait(&hardware_changed,&hardware_lock);
 if(capture_pcm){CHECK(captured_bytes+length<=sizeof(captured));memcpy(captured+captured_bytes,data,length);captured_bytes+=(unsigned)length;}
 in_write=false;mtx_unlock(&hardware_lock);return ESP_OK;
}
esp_err_t bsp_audio_deinit(void){mtx_lock(&hardware_lock);assert(!in_write);assert(device_ready);device_ready=false;closed++;cnd_broadcast(&hardware_changed);mtx_unlock(&hardware_lock);return ESP_OK;}
static void wait_state(unsigned opens,unsigned closes,unsigned min_writes){
 for(unsigned i=0;i<2000;i++){mtx_lock(&hardware_lock);bool done=initialized>=opens&&closed>=closes&&writes>=min_writes;mtx_unlock(&hardware_lock);if(done)return;
 struct timespec interval={0,1000000};thrd_sleep(&interval,NULL);}
 CHECK(!"audio lifecycle timeout");
}
int main(void){
 CHECK(mtx_init(&hardware_lock,mtx_plain)==thrd_success);CHECK(cnd_init(&hardware_changed)==thrd_success);
 tinyrt_manager_audio_t adapter;CHECK(svc_apps_audio_init(&adapter)==TINYRT_OK);
 uint8_t pcm[640]={0};hold_write=true;
 CHECK(adapter.play(adapter.ctx,pcm,sizeof(pcm),TINYRT_AUDIO_SAMPLE_RATE)==TINYRT_OK);wait_state(1,0,1);
 adapter.stop(adapter.ctx);mtx_lock(&hardware_lock);CHECK(closed==0&&in_write);mtx_unlock(&hardware_lock);
 /* The queued close is ordered before the new session's clip. */
 CHECK(adapter.play(adapter.ctx,pcm,sizeof(pcm),TINYRT_AUDIO_SAMPLE_RATE)==TINYRT_OK);
 mtx_lock(&hardware_lock);hold_write=false;cnd_broadcast(&hardware_changed);mtx_unlock(&hardware_lock);
 wait_state(2,1,2);adapter.stop(adapter.ctx);wait_state(2,2,2);
 mtx_lock(&hardware_lock);unsigned next_write=writes+1;mtx_unlock(&hardware_lock);
 atomic_store(&volume,0);CHECK(adapter.play(adapter.ctx,pcm,sizeof(pcm),TINYRT_AUDIO_SAMPLE_RATE)==TINYRT_OK);wait_state(3,2,next_write);
 adapter.stop(adapter.ctx);adapter.stop(adapter.ctx);wait_state(3,3,3);
 CHECK(atomic_load(&last_volume)==0);
 mtx_lock(&hardware_lock);next_write=writes+1;mtx_unlock(&hardware_lock);
 atomic_store(&volume,37);CHECK(adapter.play(adapter.ctx,pcm,sizeof(pcm),TINYRT_AUDIO_SAMPLE_RATE)==TINYRT_OK);wait_state(4,3,next_write);
 adapter.stop(adapter.ctx);wait_state(4,4,4);CHECK(atomic_load(&last_volume)==37);
 /* Already queued PCM must be contiguous, without silent samples, an extra
  * sleep or a PA toggle. Empty-queue tail drains before the idle mute. */
 uint8_t first[640],second[640];memset(first,0x21,sizeof(first));memset(second,0x32,sizeof(second));
 mtx_lock(&hardware_lock);hold_write=true;capture_pcm=true;next_write=writes+1;mtx_unlock(&hardware_lock);
 CHECK(svc_apps_audio_write(first,sizeof(first))==640);wait_state(5,4,next_write);
 CHECK(svc_apps_audio_queue_free()==31360);
 CHECK(svc_apps_audio_write(second,sizeof(second))==640);
 mtx_lock(&hardware_lock);hold_write=false;cnd_broadcast(&hardware_changed);mtx_unlock(&hardware_lock);
 wait_state(5,4,next_write+3);
 mtx_lock(&hardware_lock);
 CHECK(captured_bytes==sizeof(captured)&&!memcmp(captured,first,640)&&!memcmp(captured+640,second,640));
 CHECK(speaker_enabled&&!muted_during_capture&&!delay_ticks);capture_pcm=false;
 mtx_unlock(&hardware_lock);
 struct timespec tail={0,200000000};thrd_sleep(&tail,NULL);
 mtx_lock(&hardware_lock);CHECK(!speaker_enabled);mtx_unlock(&hardware_lock);
 adapter.stop(adapter.ctx);wait_state(5,5,next_write+3);
 CHECK(adapter.play(adapter.ctx,NULL,2,TINYRT_AUDIO_SAMPLE_RATE)==TINYRT_INVALID_ARGUMENT);
 CHECK(svc_apps_audio_queue_free()==32000);
 CHECK(svc_apps_audio_tone(0,1)==-2 && svc_apps_audio_write(first,1)==-2);
 mtx_lock(&hardware_lock);captured_bytes=0;capture_pcm=true;next_write=writes+1;mtx_unlock(&hardware_lock);
 CHECK(svc_apps_audio_tone(1000,10)==0);wait_state(6,5,next_write);
 mtx_lock(&hardware_lock);
 int16_t samples[160];memcpy(samples,captured,sizeof(samples));
 CHECK(captured_bytes==sizeof(samples) && samples[0]==4096 && samples[8]==-4096 && samples[16]==4096);
 capture_pcm=false;mtx_unlock(&hardware_lock);
 atomic_store(&quit,true);adapter.stop(adapter.ctx);thrd_join(worker_thread,NULL);
 CHECK(svc_audio_acquire(SVC_AUDIO_RX)==ESP_OK);
 unsigned opens=initialized,closes=closed;
 CHECK(svc_audio_acquire(SVC_AUDIO_TX)==ESP_OK && opens==initialized);
 clock_us=1000000;CHECK(svc_audio_write(pcm,sizeof(pcm))==ESP_OK);
 CHECK(svc_audio_release(SVC_AUDIO_TX)==ESP_OK && device_ready && closes==closed);
 clock_us+=149999;CHECK(svc_audio_playback());clock_us++;CHECK(!svc_audio_playback());
 CHECK(svc_audio_release(SVC_AUDIO_RX)==ESP_OK && !device_ready && closed==closes+1);
 puts("AUDIO_LIFECYCLE PASS contiguous PCM, idle tail, stop during write, FIFO reopen, repeated stop, volume restore");return 0;
}
