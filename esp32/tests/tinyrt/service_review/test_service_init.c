/* Exact production init body; test only OS/thread/frame allocation boundaries. */
#include "svc_apps.h"
#include "tinyrt_manager.h"
#include "../../../tinyrt/ports/esp-idf/tinyrt_esp_execution_guard.h"
#include "../../../components/svc/svc_apps_runtime_profile.h"
#include "../../../components/app_bridge/include/app_perf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do{checks++;if(!(c)){fprintf(stderr,"FAIL %d: %s failure=%d\n",__LINE__,#c,failure);exit(1);}}while(0)
#define CONFIG_TINYRT_TEST_CONSOLE 0
#define pdTRUE 1
#define pdMS_TO_TICKS(n) (n)
#define ESP_FAIL 6
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define portMAX_DELAY -1
typedef int request_t;
typedef int pthread_t;
typedef struct{size_t stack_size;const char *thread_name;int prio;}esp_pthread_cfg_t;
static unsigned checks,resources,frames,frame_calls,thread_calls,radio_calls;
static int failure;
static void *lock,*started,*queue;
static int32_t viewport_w,viewport_h;
static tinyrt_frame_t *work_frame;
static svc_apps_snapshot_t snapshot;
static tinyrt_manager_t *manager;
static tinyrt_status_t svc_apps_audio_init(tinyrt_manager_audio_t *audio) { memset(audio,0,sizeof(*audio));return TINYRT_OK; }
tinyrt_status_t tinyrt_manager_set_audio(tinyrt_manager_t *m,const tinyrt_manager_audio_t *audio) { CHECK(m&&audio);return TINYRT_OK; }
static tinyrt_esp_execution_guard_t *execution_guard;
static tinyrt_runtime_aot_config_t aot_runtime_config;
static bool runtime_live,worker_live,signaled;
static bool recovered;
bool svc_apps_recovery_recovered(void){return recovered;}
static void *(*pending_worker)(void *);
static void *pending_arg;
static const tinyrt_package_trusted_key_t tinyrt_trusted_keys[1]={{0}};
#define TINYRT_TRUSTED_KEY_COUNT 1u
static const svc_apps_runtime_profile_t tinyrt_aot_profile_candidate={0};
static const tinyrt_execution_guard_t guard_config={0};
static tinyrt_status_t tinyrt_port_init(tinyrt_store_io_t *io){memset(io,0,sizeof(*io));return failure==9?TINYRT_IO_ERROR:TINYRT_OK;}
static tinyrt_status_t svc_apps_recovery_init(void){return failure==10?TINYRT_IO_ERROR:TINYRT_OK;}
tinyrt_status_t tinyrt_runtime_system_init(void){if(failure==11)return TINYRT_NO_MEMORY;runtime_live=true;return TINYRT_OK;}
void tinyrt_runtime_system_shutdown(void){CHECK(!manager&&!execution_guard);runtime_live=false;}
bool tinyrt_runtime_aot_supported(void){return false;}
tinyrt_status_t tinyrt_esp_execution_guard_create(uint32_t ms,tinyrt_esp_execution_guard_t **out){CHECK(ms==3000&&runtime_live);*out=NULL;if(failure==12)return TINYRT_NO_MEMORY;*out=(void *)(uintptr_t)4;return TINYRT_OK;}
tinyrt_status_t tinyrt_esp_execution_guard_set_recovery(tinyrt_esp_execution_guard_t *g,void(*recover)(void *),void *ctx,uint32_t grace){CHECK(g==execution_guard&&recover&&ctx==NULL&&grace==1000);return failure==13?TINYRT_IO_ERROR:TINYRT_OK;}
const tinyrt_execution_guard_t *tinyrt_esp_execution_guard_config(tinyrt_esp_execution_guard_t *g){return g?&guard_config:NULL;}
void tinyrt_esp_execution_guard_destroy(tinyrt_esp_execution_guard_t *g){CHECK(!manager);if(g)CHECK(runtime_live);}
static void svc_apps_recovery_restart(void *ctx){(void)ctx;CHECK(false);}
tinyrt_status_t svc_apps_runtime_profile_configure(const svc_apps_runtime_profile_t *p,bool backend,bool guard){CHECK(p==&tinyrt_aot_profile_candidate&&!backend&&guard);return failure==14?TINYRT_INVALID_ARGUMENT:TINYRT_OK;}
const svc_apps_runtime_profile_t *svc_apps_runtime_profile_get(void){return &tinyrt_aot_profile_candidate;}
tinyrt_status_t tinyrt_runtime_validate_wasm(void *c,const tinyrt_store_io_t *io,uint32_t o,uint32_t n,const tinyrt_package_policy_t *p){(void)c;(void)io;(void)o;(void)n;(void)p;return TINYRT_OK;}
tinyrt_status_t tinyrt_runtime_validate_aot(void *c,const tinyrt_store_io_t *io,uint32_t o,uint32_t n,const tinyrt_package_policy_t *p,const tinyrt_package_aot_metadata_t *m){(void)c;(void)io;(void)o;(void)n;(void)p;(void)m;return TINYRT_OK;}
tinyrt_status_t tinyrt_manager_open(const tinyrt_store_io_t *io,const tinyrt_package_verifier_t *v,const tinyrt_manager_storage_t *s,tinyrt_manager_t **out){CHECK(io&&v&&s&&runtime_live&&execution_guard);*out=NULL;if(failure==15)return TINYRT_NO_MEMORY;*out=(void *)(uintptr_t)5;return TINYRT_OK;}
tinyrt_status_t tinyrt_manager_set_execution_guard(tinyrt_manager_t *m,const tinyrt_execution_guard_t *g){CHECK(m==manager&&g==&guard_config);return failure==16?TINYRT_INVALID_ARGUMENT:TINYRT_OK;}
void tinyrt_manager_close(tinyrt_manager_t *m){if(m)CHECK(runtime_live&&execution_guard);}
static tinyrt_status_t load(void *c,const char *id,uint32_t *mask,int32_t values[16]){(void)c;(void)id;(void)mask;(void)values;return TINYRT_OK;}
static tinyrt_status_t save(void *c,const char *id,uint32_t mask,const int32_t values[16]){(void)c;(void)id;(void)mask;(void)values;return TINYRT_OK;}
static tinyrt_status_t clear(void *c,const char *id){(void)c;(void)id;return TINYRT_OK;}
static uint32_t now(void *c){(void)c;return 0;}
static tinyrt_status_t refresh(void){return TINYRT_OK;}
static void state(svc_apps_state_t s,tinyrt_status_t e){snapshot.state=s;snapshot.error=e;}
/* Catch radio power-on through any of the startup-facing entry points. */
#define svc_ota_enable() (++radio_calls, ESP_OK)
#define ble_ota_start(...) (++radio_calls, ESP_OK)
#define svc_apps_receive_open() (++radio_calls, ESP_OK)
static void *xSemaphoreCreateMutex(void){if(failure==1)return NULL;resources++;return (void *)(uintptr_t)1;}
static void *xSemaphoreCreateBinary(void){if(failure==2)return NULL;resources++;return (void *)(uintptr_t)2;}
static void *xQueueCreate(int count,size_t item){CHECK(count==8&&item==sizeof(request_t*));if(failure==3)return NULL;resources++;return (void *)(uintptr_t)3;}
static void vSemaphoreDelete(void *handle){CHECK(!worker_live&&!runtime_live);CHECK((uintptr_t)handle==1||(uintptr_t)handle==2);CHECK(resources>0);resources--;}
static void vQueueDelete(void *handle){CHECK(!worker_live&&!runtime_live);CHECK((uintptr_t)handle==3&&resources>0);resources--;}
static tinyrt_frame_t *pool;
static esp_err_t app_frame_init(void){frame_calls++;if(failure==4||failure==5)return ESP_ERR_NO_MEM;pool=calloc(1,sizeof(*pool));if(pool)frames++;return pool?ESP_OK:ESP_ERR_NO_MEM;}
static tinyrt_frame_t *app_frame_back(void){return pool;}
static esp_err_t app_frame_deinit(void){CHECK(!worker_live&&!runtime_live);if(pool){CHECK(frames>0);frames--;free(pool);pool=NULL;}return ESP_OK;}
static esp_pthread_cfg_t esp_pthread_get_default_config(void){esp_pthread_cfg_t cfg={0};return cfg;}
static esp_err_t esp_pthread_set_cfg(const esp_pthread_cfg_t *cfg){CHECK(cfg->stack_size==24576);return failure==6?ESP_FAIL:ESP_OK;}
static void *worker(void *unused);
static int pthread_create(pthread_t *thread,const void *attr,void *(*run)(void*),void *arg){(void)attr;thread_calls++;*thread=1;if(failure==7)return 1;pending_worker=run;pending_arg=arg;worker_live=true;signaled=false;return 0;}
static void pthread_detach(pthread_t thread){CHECK(thread==1);}
static void run_bootstrap(void){CHECK(worker_live&&pending_worker);pending_worker(pending_arg);pending_worker=NULL;if(!snapshot.ready)worker_live=false;}
static int xSemaphoreTake(void *handle,int ticks){if(handle==lock){CHECK(ticks==portMAX_DELAY);return pdTRUE;}CHECK(handle==started&&ticks==30000);if(failure==8)return 0;run_bootstrap();CHECK(signaled);return pdTRUE;}
static void xSemaphoreGive(void *handle){if(handle==started){if(!snapshot.ready)CHECK(!manager&&!execution_guard&&!runtime_live);signaled=true;}else CHECK(handle==lock);}
static esp_err_t svc_apps_management_configure(void){return ESP_OK;}
#include "service_worker_init_under_test.h"
#include "service_init_under_test.h"
static void cleanup_success(void){
    tinyrt_manager_close(manager);manager=NULL;tinyrt_esp_execution_guard_destroy(execution_guard);execution_guard=NULL;
    tinyrt_runtime_system_shutdown();worker_live=false;
    vQueueDelete(queue);vSemaphoreDelete(started);vSemaphoreDelete(lock);(void)app_frame_deinit();
    queue=lock=started=0;work_frame=NULL;CHECK(resources==0&&frames==0);
}
int main(void){
    recovered=true;CHECK(svc_apps_init(466,466)==ESP_OK);
    CHECK(snapshot.notice==SVC_APPS_NOTICE_RECOVERED);cleanup_success();
    recovered=false;CHECK(svc_apps_init(466,466)==ESP_OK);
    CHECK(snapshot.notice==SVC_APPS_NOTICE_NONE);cleanup_success();
    for(int point=1;point<=7;point++){
        failure=point;snapshot.ready=true;frame_calls=thread_calls=0;
        CHECK(svc_apps_init(466,466)==(point==6?ESP_FAIL:ESP_ERR_NO_MEM));
        CHECK(!queue&&!lock&&!started&&!work_frame);CHECK(resources==0&&frames==0);
        CHECK(frame_calls==(point<4?0u:1u));CHECK(thread_calls==(point==7?1u:0u));
        failure=0;CHECK(svc_apps_init(466,466)==ESP_OK);CHECK(resources==3&&frames==1);
        CHECK(queue&&lock&&started&&work_frame);
        CHECK(radio_calls==0); /* App startup must not power the radio. */
        cleanup_success();
    }
    for(int point=9;point<=16;++point){
        failure=point;snapshot.ready=false;
        CHECK(svc_apps_init(466,466)==ESP_FAIL);
        CHECK(!queue&&!lock&&!started&&!work_frame&&!manager&&!execution_guard&&!runtime_live&&!worker_live);
        CHECK(resources==0&&frames==0&&signaled);
        failure=0;CHECK(svc_apps_init(466,466)==ESP_OK);cleanup_success();
    }
    /* A timed-out caller cannot reclaim resources still borrowed by bootstrap. */
    failure=8;snapshot.ready=false;CHECK(svc_apps_init(466,466)==ESP_ERR_TIMEOUT);
    CHECK(worker_live&&resources==3&&frames==1&&queue&&lock&&started&&work_frame&&!signaled);
    failure=0;run_bootstrap();CHECK(snapshot.ready&&runtime_live&&manager&&execution_guard&&signaled);
    cleanup_success();
    printf("SERVICE_INIT_ALLOC checks=%u PASS\n",checks);return 0;
}
