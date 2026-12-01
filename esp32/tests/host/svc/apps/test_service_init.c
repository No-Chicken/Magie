#include "svc_apps_state.h"
#include "svc_apps_audio.h"
#include "bsp_haptic.h"
#include "svc_apps_recovery.h"
#include "esp_pthread.h"
#include "pthread.h"
#include "app_frame.h"
#include "esp_timer.h"
#include "tinyrt_port.h"
/* Exact production init body; test only OS/thread/frame allocation boundaries. */
#include "svc_apps.h"
#include "tinyrt_manager.h"
#include "tinyrt_esp_execution_guard.h"
#include "svc_apps_runtime_profile.h"
#include "app_perf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do{checks++;if(!(c)){fprintf(stderr,"FAIL %d: %s failure=%d\n",__LINE__,#c,failure);exit(1);}}while(0)
static unsigned checks,resources,frames,frame_calls,thread_calls,radio_calls;
static int failure;
const tinyrt_device_api_t svc_apps_device_api={0};
uint32_t esp_random(void){return UINT32_C(0xdecafbad);}





esp_err_t bsp_haptic_init(void) { return ESP_OK; }
esp_err_t bsp_haptic_pulse(uint8_t strength,uint32_t duration_ms) { CHECK(strength&&duration_ms);return ESP_OK; }
esp_err_t bsp_haptic_pattern(const uint16_t *steps,uint32_t n) { return steps && n ? ESP_OK : ESP_ERR_INVALID_ARG; }
esp_err_t bsp_haptic_stop(void) { return ESP_OK; }
tinyrt_status_t tinyrt_manager_set_haptic(tinyrt_manager_t *m,const tinyrt_manager_haptic_t *haptic) { CHECK(m&&haptic&&haptic->pulse&&haptic->stop);return TINYRT_OK; }
tinyrt_status_t svc_apps_audio_init(tinyrt_manager_audio_t *audio) { memset(audio,0,sizeof(*audio));return TINYRT_OK; }
tinyrt_status_t tinyrt_manager_set_audio(tinyrt_manager_t *m,const tinyrt_manager_audio_t *audio) { CHECK(m&&audio);return TINYRT_OK; }


static bool runtime_live,worker_live,signaled;
static svc_apps_snapshot_t svc_apps_snapshot;
svc_apps_snapshot_t *svc_apps_live_snapshot;
svc_apps_snapshot_t *svc_apps_snapshot_alloc(void){return &svc_apps_snapshot;}
void svc_apps_snapshot_free(svc_apps_snapshot_t *p){CHECK(p==&svc_apps_snapshot);}
void svc_apps_publish_boot(bool ready,bool restored) {
    svc_apps_snapshot.ready=ready;
    svc_apps_snapshot.notice=restored?SVC_APPS_NOTICE_RECOVERED:SVC_APPS_NOTICE_NONE;
}
bool svc_apps_ready(void){return svc_apps_snapshot.ready;}
static bool recovered;
bool svc_apps_recovery_recovered(void){return recovered;}
static void *(*pending_worker)(void *);
static void *pending_arg;


const svc_apps_runtime_profile_t tinyrt_aot_profile_candidate={0};
static const tinyrt_execution_guard_t guard_config={0};
static tinyrt_esp_execution_guard_t *live_guard;
tinyrt_status_t tinyrt_port_init(tinyrt_store_io_t *io){memset(io,0,sizeof(*io));return failure==9?TINYRT_IO_ERROR:TINYRT_OK;}
tinyrt_status_t svc_apps_recovery_init(void){return failure==10?TINYRT_IO_ERROR:TINYRT_OK;}
tinyrt_status_t tinyrt_runtime_system_init(void){if(failure==11)return TINYRT_NO_MEMORY;runtime_live=true;return TINYRT_OK;}
void tinyrt_runtime_system_shutdown(void){CHECK(!svc_apps_manager&&!live_guard);runtime_live=false;}
bool tinyrt_runtime_aot_supported(void){return false;}
tinyrt_status_t tinyrt_esp_execution_guard_create(uint32_t ms,tinyrt_esp_execution_guard_t **out){CHECK(ms==3000&&runtime_live&&!live_guard);*out=NULL;if(failure==12)return TINYRT_NO_MEMORY;live_guard=(void *)(uintptr_t)4;*out=live_guard;return TINYRT_OK;}
tinyrt_status_t tinyrt_esp_execution_guard_set_recovery(tinyrt_esp_execution_guard_t *g,void(*recover)(void *),void *ctx,uint32_t grace){CHECK(g==live_guard&&recover&&ctx==NULL&&grace==1000);return failure==13?TINYRT_IO_ERROR:TINYRT_OK;}
const tinyrt_execution_guard_t *tinyrt_esp_execution_guard_config(tinyrt_esp_execution_guard_t *g){CHECK(g==live_guard);return g?&guard_config:NULL;}
void tinyrt_esp_execution_guard_destroy(tinyrt_esp_execution_guard_t *g){CHECK(!svc_apps_manager&&g==live_guard);if(g)CHECK(runtime_live);live_guard=NULL;}
void svc_apps_recovery_restart(void *ctx){(void)ctx;CHECK(false);}
tinyrt_status_t svc_apps_runtime_profile_configure(const svc_apps_runtime_profile_t *p,bool backend,bool guard){CHECK(p==&tinyrt_aot_profile_candidate&&!backend&&guard);return failure==14?TINYRT_INVALID_ARGUMENT:TINYRT_OK;}
const svc_apps_runtime_profile_t *svc_apps_runtime_profile_get(void){return &tinyrt_aot_profile_candidate;}
tinyrt_status_t tinyrt_runtime_validate_wasm(void *c,const tinyrt_store_io_t *io,uint32_t o,uint32_t n,const tinyrt_package_policy_t *p){(void)c;(void)io;(void)o;(void)n;(void)p;return TINYRT_OK;}
tinyrt_status_t tinyrt_runtime_validate_aot(void *c,const tinyrt_store_io_t *io,uint32_t o,uint32_t n,const tinyrt_package_policy_t *p,const tinyrt_package_aot_metadata_t *m){(void)c;(void)io;(void)o;(void)n;(void)p;(void)m;return TINYRT_OK;}
tinyrt_status_t tinyrt_manager_open(const tinyrt_store_io_t *io,const tinyrt_package_verifier_t *v,const tinyrt_manager_storage_t *s,tinyrt_manager_t **out){CHECK(io&&v&&s&&runtime_live&&live_guard);CHECK(s->random_u32(s->ctx)==UINT32_C(0xdecafbad));CHECK(s->blob_available&&s->blob_available()==1234u);*out=NULL;if(failure==15)return TINYRT_NO_MEMORY;*out=(void *)(uintptr_t)5;return TINYRT_OK;}
tinyrt_status_t tinyrt_manager_set_execution_guard(tinyrt_manager_t *m,const tinyrt_execution_guard_t *g){CHECK(m==svc_apps_manager&&g==&guard_config);return failure==16?TINYRT_INVALID_ARGUMENT:TINYRT_OK;}
void tinyrt_manager_close(tinyrt_manager_t *m){if(m)CHECK(runtime_live&&live_guard);}




tinyrt_status_t svc_apps_refresh(void){return TINYRT_OK;}
void svc_apps_state(svc_apps_state_t s,tinyrt_status_t e){svc_apps_snapshot.state=s;svc_apps_snapshot.error=e;}
/* Catch radio power-on through any of the startup-facing entry points. */
#define svc_ota_enable() (++radio_calls, ESP_OK)
#define ble_ota_start(...) (++radio_calls, ESP_OK)
#define svc_apps_receive_open() (++radio_calls, ESP_OK)
void * xSemaphoreCreateMutex(void){if(failure==1)return NULL;resources++;return (void *)(uintptr_t)1;}
void * xSemaphoreCreateBinary(void){if(failure==2)return NULL;resources++;return (void *)(uintptr_t)2;}
QueueHandle_t xQueueCreate(UBaseType_t count,UBaseType_t item){CHECK(count==8&&item==sizeof(svc_apps_request_t*));if(failure==3)return NULL;resources++;return (void *)(uintptr_t)3;}
void vSemaphoreDelete(void *handle){CHECK(!worker_live&&!runtime_live);CHECK((uintptr_t)handle==1||(uintptr_t)handle==2);CHECK(resources>0);resources--;}
void vQueueDelete(void *handle){CHECK(!worker_live&&!runtime_live);CHECK((uintptr_t)handle==3&&resources>0);resources--;}
static tinyrt_frame_t *pool;
esp_err_t app_frame_init(void){frame_calls++;if(failure==4||failure==5)return ESP_ERR_NO_MEM;pool=calloc(1,sizeof(*pool));if(pool)frames++;return pool?ESP_OK:ESP_ERR_NO_MEM;}
tinyrt_frame_t * app_frame_back(void){return pool;}
esp_err_t app_frame_deinit(void){CHECK(!worker_live&&!runtime_live);if(pool){CHECK(frames>0);frames--;free(pool);pool=NULL;}return ESP_OK;}
esp_pthread_cfg_t esp_pthread_get_default_config(void){esp_pthread_cfg_t cfg={0};return cfg;}
esp_err_t esp_pthread_set_cfg(const esp_pthread_cfg_t *cfg){CHECK(cfg->stack_size==40*1024);return failure==6?ESP_FAIL:ESP_OK;}
void *svc_apps_worker(void *unused){(void)unused;(void)svc_apps_worker_bootstrap();return NULL;}
int pthread_create(pthread_t *thread,const void *attr,void *(*run)(void*),void *arg){(void)attr;thread_calls++;*thread=1;if(failure==7)return 1;pending_worker=run;pending_arg=arg;worker_live=true;signaled=false;return 0;}
int pthread_detach(pthread_t thread){CHECK(thread==1);return 0;}
static void run_bootstrap(void){CHECK(worker_live&&pending_worker);pending_worker(pending_arg);pending_worker=NULL;if(!svc_apps_snapshot.ready)worker_live=false;}
BaseType_t xSemaphoreTake(SemaphoreHandle_t handle,TickType_t ticks){if(handle==svc_apps_lock){CHECK(ticks==portMAX_DELAY);return pdTRUE;}CHECK(handle==svc_apps_started&&ticks==30000);if(failure==8)return 0;run_bootstrap();CHECK(signaled);return pdTRUE;}
BaseType_t xSemaphoreGive(SemaphoreHandle_t handle){if(handle==svc_apps_started){if(!svc_apps_snapshot.ready)CHECK(!svc_apps_manager&&!live_guard&&!runtime_live);signaled=true;}else CHECK(handle==svc_apps_lock);return pdTRUE;}
esp_err_t svc_apps_management_configure(void){return ESP_OK;}


static void cleanup_success(void){
    tinyrt_manager_close(svc_apps_manager);svc_apps_manager=NULL;tinyrt_esp_execution_guard_destroy(live_guard);
    tinyrt_runtime_system_shutdown();worker_live=false;
    vQueueDelete(svc_apps_queue);vSemaphoreDelete(svc_apps_started);vSemaphoreDelete(svc_apps_lock);(void)app_frame_deinit();
    svc_apps_queue=svc_apps_lock=svc_apps_started=0;svc_apps_work_frame=NULL;CHECK(resources==0&&frames==0);
}
int main(void){
    recovered=true;CHECK(svc_apps_init(466,466)==ESP_OK);
    CHECK(svc_apps_snapshot.notice==SVC_APPS_NOTICE_RECOVERED);cleanup_success();
    recovered=false;CHECK(svc_apps_init(466,466)==ESP_OK);
    CHECK(svc_apps_snapshot.notice==SVC_APPS_NOTICE_NONE);cleanup_success();
    for(int point=1;point<=7;point++){
        failure=point;svc_apps_snapshot.ready=true;frame_calls=thread_calls=0;
        CHECK(svc_apps_init(466,466)==(point==6?ESP_FAIL:ESP_ERR_NO_MEM));
        CHECK(!svc_apps_queue&&!svc_apps_lock&&!svc_apps_started&&!svc_apps_work_frame);CHECK(resources==0&&frames==0);
        CHECK(frame_calls==(point<4?0u:1u));CHECK(thread_calls==(point==7?1u:0u));
        failure=0;CHECK(svc_apps_init(466,466)==ESP_OK);CHECK(resources==3&&frames==1);
        CHECK(svc_apps_queue&&svc_apps_lock&&svc_apps_started&&svc_apps_work_frame);
        CHECK(radio_calls==0); /* App startup must not power the radio. */
        cleanup_success();
    }
    for(int point=9;point<=16;++point){
        failure=point;svc_apps_snapshot.ready=false;
        CHECK(svc_apps_init(466,466)==ESP_FAIL);
        CHECK(!svc_apps_queue&&!svc_apps_lock&&!svc_apps_started&&!svc_apps_work_frame&&!svc_apps_manager&&!live_guard&&!runtime_live&&!worker_live);
        CHECK(resources==0&&frames==0&&signaled);
        failure=0;CHECK(svc_apps_init(466,466)==ESP_OK);cleanup_success();
    }
    /* A timed-out caller cannot reclaim resources still borrowed by bootstrap. */
    failure=8;svc_apps_snapshot.ready=false;CHECK(svc_apps_init(466,466)==ESP_ERR_TIMEOUT);
    CHECK(worker_live&&resources==3&&frames==1&&svc_apps_queue&&svc_apps_lock&&svc_apps_started&&svc_apps_work_frame&&!signaled);
    failure=0;run_bootstrap();CHECK(svc_apps_snapshot.ready&&runtime_live&&svc_apps_manager&&live_guard&&signaled);
    cleanup_success();
    printf("SERVICE_INIT_ALLOC checks=%u PASS\n",checks);return 0;
}

tinyrt_status_t tinyrt_port_kv_load_extended(const char *id,uint32_t *mask,int32_t values[TINYRT_KV_KEYS_MAX]){(void)id;(void)mask;(void)values;return TINYRT_OK;}
tinyrt_status_t tinyrt_port_kv_save_extended(const char *id,uint32_t mask,const int32_t values[TINYRT_KV_KEYS_MAX]){(void)id;(void)mask;(void)values;return TINYRT_OK;}
tinyrt_status_t tinyrt_port_kv_clear(const char *id){(void)id;return TINYRT_OK;}
int64_t esp_timer_get_time(void){return 0;}

int32_t tinyrt_port_blob_read(const char *id,void *dst,uint32_t length) {(void)id;(void)dst;(void)length;return 0;}
uint32_t tinyrt_port_blob_available(void) {return 1234u;}
tinyrt_status_t tinyrt_port_save_state(const char *id,uint32_t mask,const int32_t *values,const void *blob,uint32_t length) {
    (void)id;(void)mask;(void)values;(void)blob;(void)length;return TINYRT_OK;
}
