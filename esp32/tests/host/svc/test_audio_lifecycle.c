/* Production audio worker, real concurrent queues; only hardware is replaced. */
#include "svc_apps_audio.h"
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
static atomic_int volume=64,last_volume;
QueueHandle_t xQueueCreate(unsigned n,unsigned size){
 assert(size==sizeof(void *)&&n<=5);struct fake_queue *q=calloc(1,sizeof(*q));assert(q);
 q->capacity=n;assert(mtx_init(&q->lock,mtx_plain)==thrd_success);assert(cnd_init(&q->changed)==thrd_success);return q;
}
int xQueueSend(QueueHandle_t handle,const void *value,TickType_t timeout){
 struct fake_queue *q=handle;
 (void)timeout;mtx_lock(&q->lock);if(q->count==q->capacity){mtx_unlock(&q->lock);return 0;}
 q->items[(q->head+q->count++)%q->capacity]=*(void *const *)value;cnd_signal(&q->changed);mtx_unlock(&q->lock);return pdTRUE;
}
int xQueueReceive(QueueHandle_t handle,void *value,TickType_t timeout){
 struct fake_queue *q=handle;
 mtx_lock(&q->lock);
 while(!q->count){if(timeout!=portMAX_DELAY){mtx_unlock(&q->lock);return 0;}
  if(atomic_load(&quit)){mtx_unlock(&q->lock);thrd_exit(0);}cnd_wait(&q->changed,&q->lock);}
 *(void **)value=q->items[q->head++%q->capacity];q->count--;mtx_unlock(&q->lock);return pdTRUE;
}
void vQueueDelete(QueueHandle_t handle){struct fake_queue *q=handle;cnd_destroy(&q->changed);mtx_destroy(&q->lock);free(q);}
static int run_worker(void *unused){(void)unused;worker_fn(worker_arg);return 0;}
int xTaskCreate(void (*fn)(void *),const char *name,unsigned stack,void *arg,unsigned priority,void *handle){
 (void)name;(void)priority;(void)handle;assert(stack==4096);worker_fn=fn;worker_arg=arg;return thrd_create(&worker_thread,run_worker,NULL)==thrd_success?pdPASS:0;
}
void vTaskDelay(unsigned ticks){(void)ticks;thrd_yield();}
int svc_settings_volume_get(void){return atomic_load(&volume);}
esp_err_t bsp_audio_init(uint32_t rate,uint8_t bits,uint8_t channels){
 assert(rate==TINYRT_AUDIO_SAMPLE_RATE&&bits==16&&channels==1);mtx_lock(&hardware_lock);assert(!device_ready);device_ready=true;initialized++;cnd_broadcast(&hardware_changed);mtx_unlock(&hardware_lock);return ESP_OK;
}
esp_err_t bsp_audio_set_volume(int value){atomic_store(&last_volume,value);return ESP_OK;}
esp_err_t bsp_audio_enable(bool enable){(void)enable;return ESP_OK;}
esp_err_t bsp_audio_write(const void *data,size_t length){
 assert(data&&length);mtx_lock(&hardware_lock);assert(device_ready);in_write=true;writes++;cnd_broadcast(&hardware_changed);
 while(hold_write)cnd_wait(&hardware_changed,&hardware_lock);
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
 CHECK(adapter.play(adapter.ctx,NULL,2,TINYRT_AUDIO_SAMPLE_RATE)==TINYRT_INVALID_ARGUMENT);
 atomic_store(&quit,true);adapter.stop(adapter.ctx);thrd_join(worker_thread,NULL);
 puts("AUDIO_LIFECYCLE PASS stop during write, FIFO reopen, repeated stop, volume restore");return 0;
}
