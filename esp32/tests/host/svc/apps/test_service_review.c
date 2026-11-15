#include "svc_apps_state.h"
#include "app_frame.h"
#include "app_bridge.h"
#include "svc_apps_recovery.h"
/* Deterministic adversarial interleavings around exact production functions.
 * Boundary callbacks model a UI thread changing session while the worker is
 * inside a manager call. This does not emulate FreeRTOS scheduling. */
#include "svc_apps.h"
#include "app_perf.h"
#include "tinyrt_manager.h"
#include "svc_apps_input_queue.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#define ACC_TEST_HOME (1u<<16)
#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c); exit(1); } } while (0)
static int lock_depth;
static unsigned checks,published,stopped;
static unsigned input_wakeups,power_wakeups;
void svc_power_wake(void){CHECK(lock_depth==0);power_wakeups++;}
static int64_t fake_now_us;
int64_t esp_timer_get_time(void){return fake_now_us;}




static bool queue_full;




static tinyrt_frame_t worker_buffer;
static svc_apps_request_t *queued;
static tinyrt_package_id_t sample;
static tinyrt_status_t query_result,start_result,event_result,stop_result,list_result;
static tinyrt_status_t recovery_begin_result,recovery_finish_result;
static bool recovery_is_blocked;
static unsigned recovery_started;
tinyrt_status_t svc_apps_recovery_begin(const tinyrt_package_id_t *id){(void)id;recovery_started++;return recovery_begin_result;}
tinyrt_status_t svc_apps_recovery_finish(void){return recovery_finish_result;}
bool svc_apps_recovery_blocked(const tinyrt_package_id_t *id){(void)id;return recovery_is_blocked;}
static tinyrt_package_metadata_t catalog[2];
static uint32_t catalog_count;
static void (*list_hook)(void),(*query_hook)(void),(*start_hook)(void),(*event_hook)(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t a,TickType_t b){(void)a;(void)b;CHECK(lock_depth==0);lock_depth=1;return pdTRUE;}
BaseType_t xSemaphoreGive(SemaphoreHandle_t a){(void)a;CHECK(lock_depth==1);lock_depth=0;return pdTRUE;}
BaseType_t xQueueSend(QueueHandle_t q,const void *item,TickType_t t){svc_apps_request_t *const *r=item;(void)q;(void)t;if(queue_full)return 0;if(!*r){input_wakeups++;return pdTRUE;}queued=*r;return pdTRUE;}
svc_apps_request_t *svc_apps_request_new(unsigned kind,const void *data,unsigned n,bool wait){(void)kind;(void)wait;svc_apps_request_t*r=calloc(1,sizeof(*r)+n);if(r&&n)memcpy(r->data,data,n);return r;}
void svc_apps_release(svc_apps_request_t*r){free(r);}
const char *tinyrt_manager_error(const tinyrt_manager_t*m){(void)m;return "injected failure";}
uint32_t tinyrt_manager_input_events(const tinyrt_manager_t*m){(void)m;return 0;}
tinyrt_status_t tinyrt_manager_stop(tinyrt_manager_t*m){(void)m;CHECK(lock_depth==0);stopped++;return stop_result;}
void app_frame_clear(void){}
esp_err_t app_frame_publish_swap(uint32_t s,tinyrt_frame_t**f){(void)f;CHECK(lock_depth==1);CHECK(s==svc_apps_desired_session);published++;return ESP_OK;}
bool app_frame_notification_claim(void){CHECK(lock_depth==0);return true;}
void app_frame_notification_clear(void){CHECK(lock_depth==0);}

esp_err_t app_event_post(app_event_id_t id,const void*p,size_t n){CHECK(lock_depth==0&&id==APP_EVT_APP_FRAME_READY&&!p&&!n);return ESP_OK;}
tinyrt_status_t tinyrt_manager_query(tinyrt_manager_t*m,const tinyrt_package_id_t*i,tinyrt_app_info_t*a){(void)m;(void)i;(void)a;CHECK(lock_depth==0);if(query_hook)query_hook();return query_result;}
tinyrt_status_t tinyrt_manager_start(tinyrt_manager_t*m,const tinyrt_package_id_t*i,int32_t w,int32_t h,tinyrt_frame_t*f){(void)m;(void)i;(void)w;(void)h;(void)f;CHECK(lock_depth==0);if(start_hook)start_hook();return start_result;}
tinyrt_status_t tinyrt_manager_list(tinyrt_manager_t*m,tinyrt_package_metadata_t a[TINYRT_STORE_MAX_APPS],uint32_t*n){(void)m;CHECK(lock_depth==0);if(list_result==TINYRT_OK){memcpy(a,catalog,sizeof(catalog));*n=catalog_count;}if(list_hook)list_hook();return list_result;}
tinyrt_status_t tinyrt_manager_event(tinyrt_manager_t*m,int32_t k,int32_t x,int32_t y,int32_t a,tinyrt_frame_t*f){(void)m;(void)k;(void)x;(void)y;(void)a;f->count=1;CHECK(lock_depth==0);if(event_hook)event_hook();return event_result;}

static void reset(void){
 svc_apps_lock=svc_apps_queue=(void*)1;svc_apps_viewport_w=svc_apps_viewport_h=466;svc_apps_work_frame=&worker_buffer;
 CHECK(lock_depth==0);memset(&svc_apps_snapshot,0,sizeof(svc_apps_snapshot));svc_apps_snapshot.ready=true;svc_apps_snapshot.state=SVC_APPS_READY;svc_apps_snapshot.count=1;svc_apps_snapshot.apps[0].app.id=sample;
 svc_apps_desired_session=svc_apps_session_counter=svc_apps_running_session=svc_apps_running_permissions=published=stopped=0;svc_apps_installing=queue_full=false;queued=NULL;
 svc_apps_publish_pending=false;atomic_store(&svc_apps_key_owned_flag,false);
 query_result=start_result=event_result=stop_result=list_result=TINYRT_OK;list_hook=query_hook=start_hook=event_hook=NULL;
 recovery_begin_result=recovery_finish_result=TINYRT_OK;recovery_is_blocked=false;recovery_started=0;
 memset(&svc_apps_input_queue,0,sizeof(svc_apps_input_queue));input_wakeups=power_wakeups=0;
 memset(&svc_apps_pad_queue,0,sizeof(svc_apps_pad_queue));atomic_store(&svc_apps_pad_subscribed_flag,false);
 memset(catalog,0,sizeof(catalog));catalog[0].app.id=sample;catalog[0].policy.permissions=TINYRT_PERMISSION_DRAW|TINYRT_PERMISSION_INPUT;catalog_count=1;
 svc_apps_manager=(tinyrt_manager_t*)1;
 worker_buffer.count=1;worker_buffer.pixel_bytes=0;
}
static void skip_first(void){svc_apps_work_frame->count=0;svc_apps_work_frame->pixel_bytes=122880;}
static void stop_first(void){svc_apps_stop(1);}
static void replace_first(void){
 /* Another accepted launch allocated generation 2 while worker was outside
  * service lock. Failure/publication for generation 1 must not overwrite it. */
 CHECK(lock_depth==0);svc_apps_desired_session=svc_apps_snapshot.session=2;svc_apps_snapshot.state=SVC_APPS_STARTING;svc_apps_snapshot.error=TINYRT_OK;
}
static uint32_t enqueue(void){uint32_t token=0;CHECK(svc_apps_launch(&sample,&token)==ESP_OK);CHECK(queued!=NULL&&token==queued->session);return token;}
static tinyrt_status_t run_queued(void){CHECK(queued!=NULL);svc_apps_request_t*r=queued;queued=NULL;tinyrt_status_t e=svc_apps_launch_current((const tinyrt_package_id_t*)r->data,r->session);svc_apps_release(r);return e;}
static void test_launch_refreshes_catalog(void){
 /* A launch can discover and quarantine a different package while succeeding. */
 reset();svc_apps_snapshot.count=2;svc_apps_snapshot.apps[1]=svc_apps_snapshot.apps[0];
 memcpy(svc_apps_snapshot.apps[1].app.id.app_id,"broken",7);
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_OK);
 CHECK(svc_apps_snapshot.count==1&&!strcmp(svc_apps_snapshot.apps[0].app.id.app_id,"counter"));
 CHECK(svc_apps_snapshot.apps[1].app.id.app_id[0]==0);
 CHECK(svc_apps_snapshot.state==SVC_APPS_RUNNING&&svc_apps_running_permissions==(TINYRT_PERMISSION_DRAW|TINYRT_PERMISSION_INPUT));

 /* Failing to launch the damaged package still publishes the healthy sibling. */
 reset();svc_apps_snapshot.count=2;svc_apps_snapshot.apps[1]=svc_apps_snapshot.apps[0];
 memcpy(svc_apps_snapshot.apps[1].app.id.app_id,"healthy",8);
 catalog[0]=svc_apps_snapshot.apps[1];start_result=TINYRT_VERIFY_FAILED;
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_VERIFY_FAILED);
 CHECK(svc_apps_snapshot.count==1&&!strcmp(svc_apps_snapshot.apps[0].app.id.app_id,"healthy"));
 CHECK(svc_apps_snapshot.apps[1].app.id.app_id[0]==0);
 CHECK(svc_apps_snapshot.state==SVC_APPS_FAILED&&svc_apps_snapshot.error==TINYRT_VERIFY_FAILED&&svc_apps_snapshot.error_text[0]);
 CHECK(published==0&&svc_apps_running_session==0);

 /* An unverified catalog must not replace the last snapshot or launch error. */
 reset();svc_apps_snapshot.count=2;start_result=TINYRT_VERIFY_FAILED;list_result=TINYRT_IO_ERROR;
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_VERIFY_FAILED);
 CHECK(svc_apps_snapshot.count==2&&svc_apps_snapshot.state==SVC_APPS_FAILED&&svc_apps_snapshot.error==TINYRT_VERIFY_FAILED);
 reset();list_result=TINYRT_IO_ERROR;
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_IO_ERROR);
 CHECK(svc_apps_snapshot.count==1&&svc_apps_snapshot.state==SVC_APPS_FAILED&&svc_apps_snapshot.error==TINYRT_IO_ERROR&&published==0);

 /* Catalog health is global, but a stale launch cannot change a new session's state. */
 reset();svc_apps_snapshot.count=2;start_result=TINYRT_VERIFY_FAILED;start_hook=replace_first;
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_VERIFY_FAILED);
 CHECK(svc_apps_snapshot.count==1&&svc_apps_snapshot.session==2&&svc_apps_snapshot.state==SVC_APPS_STARTING&&svc_apps_snapshot.error==TINYRT_OK);
 CHECK(lock_depth==0);
}
int main(void){
 extern bool fake_mic_guest_allowed;
 memcpy(sample.app_id,"counter",8);sample.version=1;
 test_launch_refreshes_catalog();
 reset();svc_apps_desired_session=1;
 CHECK(svc_apps_desired()==1&&power_wakeups==0);
 CHECK(svc_apps_session_state(1,SVC_APPS_STARTING,TINYRT_OK)&&power_wakeups==1);
 CHECK(svc_apps_session_state(1,SVC_APPS_STARTING,TINYRT_OK)&&power_wakeups==1);
 CHECK(!svc_apps_session_state(2,SVC_APPS_FAILED,TINYRT_IO_ERROR)&&power_wakeups==1);
 svc_apps_work_frame->count=0;
 CHECK(svc_apps_publish_current(1,&svc_apps_work_frame)&&power_wakeups==2);
 CHECK(svc_apps_publish_current(1,&svc_apps_work_frame)&&power_wakeups==2);
 svc_apps_state(SVC_APPS_FAILED,TINYRT_IO_ERROR);CHECK(power_wakeups==3);
 svc_apps_state(SVC_APPS_FAILED,TINYRT_IO_ERROR);CHECK(power_wakeups==3);
 CHECK(svc_apps_next_session()!=0&&power_wakeups==4);
 reset();svc_apps_desired_session=1;
 CHECK(svc_apps_input(2,3,10,10)==ESP_ERR_INVALID_STATE&&input_wakeups==0);
 CHECK(svc_apps_input(1,3,10,10)==ESP_OK&&input_wakeups==1);
 CHECK(svc_apps_input(1,4,20,20)==ESP_OK&&input_wakeups==1);
 CHECK(svc_apps_input(1,1,20,20)==ESP_OK&&input_wakeups==1&&svc_apps_input_queue.count==3);
 svc_apps_input_t pointer;
 CHECK(svc_apps_input_pop(&svc_apps_input_queue,&pointer)&&pointer.kind==3);
 CHECK(svc_apps_input_pop(&svc_apps_input_queue,&pointer)&&pointer.kind==4);
 CHECK(svc_apps_input_pop(&svc_apps_input_queue,&pointer)&&pointer.kind==1);
 CHECK(svc_apps_input(1,3,10,10)==ESP_OK&&input_wakeups==2);
 /* 手柄：未订阅只记最新状态；订阅后入队并只在队列由空变非空时唤醒。 */
 reset();
 CHECK(svc_apps_gamepad(ACC_TEST_HOME,0,0)==ESP_ERR_INVALID_ARG);
 CHECK(svc_apps_gamepad(1,0,2<<16)==ESP_ERR_INVALID_ARG);
 CHECK(svc_apps_gamepad(1,0,1<<16)==ESP_OK&&svc_apps_pad_queue.count==0&&input_wakeups==0);
 CHECK(svc_apps_pad_queue.current.buttons==1);
 atomic_store(&svc_apps_pad_subscribed_flag,true);
 CHECK(svc_apps_gamepad(1,5,1<<16)==ESP_OK&&svc_apps_pad_queue.count==1&&input_wakeups==1);
 CHECK(svc_apps_gamepad(2,5,1<<16)==ESP_OK&&svc_apps_pad_queue.count==2&&input_wakeups==1);
 /* 停止应用会撤销订阅。 */
 CHECK(svc_apps_stop_owner()==TINYRT_OK&&!atomic_load(&svc_apps_pad_subscribed_flag));
 reset();recovery_begin_result=TINYRT_IO_ERROR;CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_IO_ERROR&&published==0&&svc_apps_running_session==0);
 reset();recovery_begin_result=TINYRT_VERIFY_FAILED;recovery_is_blocked=true;CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_VERIFY_FAILED&&published==0&&strstr(svc_apps_snapshot.error_text,"disabled"));
 CHECK(svc_apps_snapshot.notice==SVC_APPS_NOTICE_QUARANTINED);
 svc_apps_status_t status;CHECK(svc_apps_status_get(&status)==ESP_OK&&status.notice==SVC_APPS_NOTICE_QUARANTINED);
 svc_apps_stop(1);CHECK(svc_apps_snapshot.notice==SVC_APPS_NOTICE_QUARANTINED);
 recovery_begin_result=TINYRT_OK;recovery_is_blocked=false;CHECK(enqueue()==2);CHECK(run_queued()==TINYRT_OK&&svc_apps_snapshot.notice==SVC_APPS_NOTICE_NONE);
 reset();svc_apps_snapshot.notice=SVC_APPS_NOTICE_RECOVERED;queue_full=true;uint32_t rejected=0;
 CHECK(svc_apps_launch(&sample,&rejected)==ESP_ERR_TIMEOUT&&svc_apps_snapshot.notice==SVC_APPS_NOTICE_RECOVERED);
 reset();recovery_begin_result=TINYRT_VERIFY_FAILED;recovery_is_blocked=true;query_hook=replace_first;
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_BUSY&&svc_apps_snapshot.notice==SVC_APPS_NOTICE_NONE);
 reset();recovery_finish_result=TINYRT_IO_ERROR;CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_IO_ERROR&&recovery_started==0);
 reset();CHECK(enqueue()==1);start_hook=skip_first;CHECK(run_queued()==TINYRT_OK);
 CHECK(published==0&&svc_apps_running_session==1&&svc_apps_snapshot.state==SVC_APPS_RUNNING);
 reset();svc_apps_installing=true;svc_apps_snapshot.state=SVC_APPS_INSTALLING;uint32_t token=99;
 CHECK(svc_apps_launch(&sample,&token)==ESP_ERR_INVALID_STATE);CHECK(token==99&&queued==NULL&&svc_apps_desired_session==0&&svc_apps_snapshot.session==0);
 reset();tinyrt_package_id_t obsolete=sample;obsolete.version=2;svc_apps_desired_session=svc_apps_snapshot.session=42;svc_apps_snapshot.state=SVC_APPS_RUNNING;
 CHECK(svc_apps_launch(&obsolete,&token)==ESP_ERR_NOT_FOUND);CHECK(queued==NULL&&svc_apps_desired_session==42&&svc_apps_snapshot.state==SVC_APPS_RUNNING);
 reset();queue_full=true;svc_apps_desired_session=svc_apps_snapshot.session=42;
 CHECK(svc_apps_launch(&sample,&token)==ESP_ERR_TIMEOUT);CHECK(queued==NULL&&svc_apps_desired_session==42&&svc_apps_snapshot.session==42);
 reset();CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_OK);CHECK(published==1&&svc_apps_running_session==1&&svc_apps_snapshot.state==SVC_APPS_RUNNING&&svc_apps_snapshot.error==TINYRT_OK);
 reset();CHECK(enqueue()==1);stop_result=TINYRT_IO_ERROR;CHECK(run_queued()==TINYRT_IO_ERROR);CHECK(published==0&&svc_apps_running_session==0&&svc_apps_snapshot.state==SVC_APPS_FAILED&&svc_apps_snapshot.error==TINYRT_IO_ERROR);
 reset();CHECK(enqueue()==1);list_hook=stop_first;CHECK(run_queued()==TINYRT_BUSY);CHECK(svc_apps_desired_session==0&&svc_apps_running_session==0&&published==0&&svc_apps_snapshot.state!=SVC_APPS_RUNNING);
 CHECK(!fake_mic_guest_allowed);
 reset();CHECK(enqueue()==1);list_hook=replace_first;CHECK(run_queued()==TINYRT_BUSY);CHECK(svc_apps_desired_session==2&&svc_apps_snapshot.session==2&&svc_apps_running_session==0&&published==0&&svc_apps_snapshot.state==SVC_APPS_STARTING&&svc_apps_snapshot.error==TINYRT_OK);
 reset();CHECK(enqueue()==1);query_result=TINYRT_NOT_FOUND;CHECK(run_queued()==TINYRT_NOT_FOUND);CHECK(svc_apps_snapshot.session==1&&svc_apps_snapshot.state==SVC_APPS_FAILED&&svc_apps_snapshot.error==TINYRT_NOT_FOUND&&svc_apps_snapshot.error_text[0]);
 reset();CHECK(enqueue()==1);query_result=TINYRT_NOT_FOUND;query_hook=replace_first;CHECK(run_queued()==TINYRT_NOT_FOUND);CHECK(svc_apps_snapshot.session==2&&svc_apps_snapshot.state==SVC_APPS_STARTING&&svc_apps_snapshot.error==TINYRT_OK);
 reset();CHECK(enqueue()==1);start_result=TINYRT_IO_ERROR;start_hook=replace_first;CHECK(run_queued()==TINYRT_IO_ERROR);CHECK(svc_apps_snapshot.session==2&&svc_apps_snapshot.state==SVC_APPS_STARTING&&svc_apps_snapshot.error==TINYRT_OK&&published==0);
 reset();svc_apps_desired_session=svc_apps_running_session=svc_apps_snapshot.session=1;svc_apps_running_permissions=TINYRT_PERMISSION_INPUT;svc_apps_snapshot.state=SVC_APPS_RUNNING;event_hook=stop_first;
 svc_apps_event_owner(1,10,10,0);CHECK(svc_apps_desired_session==0&&published==0);
 reset();svc_apps_desired_session=svc_apps_running_session=svc_apps_snapshot.session=1;svc_apps_running_permissions=TINYRT_PERMISSION_INPUT;event_result=TINYRT_IO_ERROR;event_hook=replace_first;
 fake_mic_guest_allowed=true;
 svc_apps_event_owner(1,10,10,0);CHECK(svc_apps_snapshot.session==2&&svc_apps_snapshot.state==SVC_APPS_STARTING&&svc_apps_snapshot.error==TINYRT_OK&&svc_apps_running_session==0&&published==0);
 CHECK(!fake_mic_guest_allowed);
 reset();svc_apps_desired_session=svc_apps_running_session=svc_apps_snapshot.session=1;svc_apps_running_permissions=TINYRT_PERMISSION_INPUT;
 svc_apps_event_owner(1,10,10,0);CHECK(published==1&&svc_apps_snapshot.state==SVC_APPS_RUNNING);
 svc_apps_stop(42);CHECK(svc_apps_desired_session==1);svc_apps_stop(1);CHECK(svc_apps_desired_session==0&&svc_apps_snapshot.session==0);
 CHECK(lock_depth==0);printf("SERVICE_SESSION_REVIEW %u checks PASS\n",checks);return 0;
}

void svc_apps_receive_verifying(void){}
void svc_apps_receive_result(tinyrt_status_t status){(void)status;}
void svc_apps_receive_interrupted(void){}
tinyrt_status_t tinyrt_manager_finish(tinyrt_manager_t*m){(void)m;return TINYRT_OK;}
void tinyrt_manager_abort(tinyrt_manager_t*m){(void)m;}
