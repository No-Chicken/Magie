/* Deterministic adversarial interleavings around exact production functions.
 * Boundary callbacks model a UI thread changing session while the worker is
 * inside a manager call. This does not emulate FreeRTOS scheduling. */
#include "svc_apps.h"
#include "../../../components/app_bridge/include/app_perf.h"
#include "tinyrt_manager.h"
#include "../../../components/svc/svc_apps_input_queue.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
/* These interleavings run on one host thread; model the atomic cell's value. */
#define atomic_store(pointer,value) (*(pointer)=(value))
#define portMAX_DELAY 0
#define pdTRUE 1
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c); exit(1); } } while (0)
enum {CMD_LAUNCH=6};
typedef struct {uint32_t session;unsigned char data[sizeof(tinyrt_package_id_t)];} request_t;
static int lock=1,queue=1,lock_depth;
static unsigned checks,published,stopped;
static unsigned input_wakeups;
static svc_apps_input_queue_t input_queue;
static svc_apps_snapshot_t snapshot;
static uint32_t desired_session,session_counter,running_session,running_permissions;
static tinyrt_package_fallback_t running_fallback_reason;
static bool installing,queue_full;
static bool publish_pending;
static bool user_key_owned;
static int32_t viewport_w=466,viewport_h=466;
static tinyrt_manager_t *manager;
static tinyrt_frame_t worker_buffer,*work_frame=&worker_buffer;
static request_t *queued;
static tinyrt_package_id_t sample;
static tinyrt_status_t query_result,start_result,event_result,stop_result,list_result;
static tinyrt_status_t recovery_begin_result,recovery_finish_result;
static bool recovery_is_blocked;
static unsigned recovery_started;
static tinyrt_status_t svc_apps_recovery_begin(const tinyrt_package_id_t *id){(void)id;recovery_started++;return recovery_begin_result;}
static tinyrt_status_t svc_apps_recovery_finish(void){return recovery_finish_result;}
static bool svc_apps_recovery_blocked(const tinyrt_package_id_t *id){(void)id;return recovery_is_blocked;}
static tinyrt_package_metadata_t catalog[2];
static uint32_t catalog_count;
static void (*list_hook)(void),(*query_hook)(void),(*start_hook)(void),(*event_hook)(void);
static void xSemaphoreTake(int a,int b){(void)a;(void)b;CHECK(lock_depth==0);lock_depth=1;}
static void xSemaphoreGive(int a){(void)a;CHECK(lock_depth==1);lock_depth=0;}
static int xQueueSend(int q,request_t **r,int t){(void)q;(void)t;if(queue_full)return 0;if(!*r){input_wakeups++;return pdTRUE;}queued=*r;return pdTRUE;}
static request_t *request_new(unsigned kind,const void *data,unsigned n,bool wait){(void)kind;(void)wait;request_t*r=calloc(1,sizeof(*r));if(r)memcpy(r->data,data,n);return r;}
static void release(request_t*r){free(r);}
const char *tinyrt_manager_error(const tinyrt_manager_t*m){(void)m;return "injected failure";}
uint32_t tinyrt_manager_input_events(const tinyrt_manager_t*m){(void)m;return 0;}
tinyrt_status_t tinyrt_manager_stop(tinyrt_manager_t*m){(void)m;CHECK(lock_depth==0);stopped++;return stop_result;}
static void app_frame_clear(void){}
static esp_err_t app_frame_publish_swap(uint32_t s,tinyrt_frame_t**f){(void)f;CHECK(lock_depth==1);CHECK(s==desired_session);published++;return ESP_OK;}
static bool app_frame_notification_claim(void){CHECK(lock_depth==0);return true;}
static void app_frame_notification_clear(void){CHECK(lock_depth==0);}
#define APP_EVT_APP_FRAME_READY 99
static esp_err_t app_event_post(int id,const void*p,size_t n){CHECK(lock_depth==0&&id==99&&!p&&!n);return ESP_OK;}
tinyrt_status_t tinyrt_manager_query(tinyrt_manager_t*m,const tinyrt_package_id_t*i,tinyrt_app_info_t*a){(void)m;(void)i;(void)a;CHECK(lock_depth==0);if(query_hook)query_hook();return query_result;}
tinyrt_status_t tinyrt_manager_start(tinyrt_manager_t*m,const tinyrt_package_id_t*i,int32_t w,int32_t h,tinyrt_frame_t*f){(void)m;(void)i;(void)w;(void)h;(void)f;CHECK(lock_depth==0);if(start_hook)start_hook();return start_result;}
tinyrt_status_t tinyrt_manager_list(tinyrt_manager_t*m,tinyrt_package_metadata_t a[2],uint32_t*n){(void)m;CHECK(lock_depth==0);if(list_result==TINYRT_OK){memcpy(a,catalog,sizeof(catalog));*n=catalog_count;}if(list_hook)list_hook();return list_result;}
tinyrt_status_t tinyrt_manager_event(tinyrt_manager_t*m,int32_t k,int32_t x,int32_t y,int32_t a,tinyrt_frame_t*f){(void)m;(void)k;(void)x;(void)y;(void)a;f->count=1;CHECK(lock_depth==0);if(event_hook)event_hook();return event_result;}
#include "service_under_test.h"
static void reset(void){
 CHECK(lock_depth==0);memset(&snapshot,0,sizeof(snapshot));snapshot.ready=true;snapshot.state=SVC_APPS_READY;snapshot.count=1;snapshot.apps[0].app.id=sample;
 desired_session=session_counter=running_session=running_permissions=published=stopped=0;installing=queue_full=false;queued=NULL;
 publish_pending=false;atomic_store(&user_key_owned,false);
 query_result=start_result=event_result=stop_result=list_result=TINYRT_OK;list_hook=query_hook=start_hook=event_hook=NULL;
 recovery_begin_result=recovery_finish_result=TINYRT_OK;recovery_is_blocked=false;recovery_started=0;
 memset(&input_queue,0,sizeof(input_queue));input_wakeups=0;
 memset(catalog,0,sizeof(catalog));catalog[0].app.id=sample;catalog[0].policy.permissions=TINYRT_PERMISSION_DRAW|TINYRT_PERMISSION_INPUT;catalog_count=1;
 manager=(tinyrt_manager_t*)1;
 worker_buffer.count=1;worker_buffer.pixel_bytes=0;
}
static void skip_first(void){work_frame->count=0;work_frame->pixel_bytes=122880;}
static void stop_first(void){svc_apps_stop(1);}
static void replace_first(void){
 /* Another accepted launch allocated generation 2 while worker was outside
  * service lock. Failure/publication for generation 1 must not overwrite it. */
 CHECK(lock_depth==0);desired_session=snapshot.session=2;snapshot.state=SVC_APPS_STARTING;snapshot.error=TINYRT_OK;
}
static uint32_t enqueue(void){uint32_t token=0;CHECK(svc_apps_launch(&sample,&token)==ESP_OK);CHECK(queued!=NULL&&token==queued->session);return token;}
static tinyrt_status_t run_queued(void){CHECK(queued!=NULL);request_t*r=queued;queued=NULL;tinyrt_status_t e=launch_current((const tinyrt_package_id_t*)r->data,r->session);release(r);return e;}
static void test_launch_refreshes_catalog(void){
 /* A launch can discover and quarantine a different package while succeeding. */
 reset();snapshot.count=2;snapshot.apps[1]=snapshot.apps[0];
 memcpy(snapshot.apps[1].app.id.app_id,"broken",7);
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_OK);
 CHECK(snapshot.count==1&&!strcmp(snapshot.apps[0].app.id.app_id,"counter"));
 CHECK(snapshot.apps[1].app.id.app_id[0]==0);
 CHECK(snapshot.state==SVC_APPS_RUNNING&&running_permissions==(TINYRT_PERMISSION_DRAW|TINYRT_PERMISSION_INPUT));

 /* Failing to launch the damaged package still publishes the healthy sibling. */
 reset();snapshot.count=2;snapshot.apps[1]=snapshot.apps[0];
 memcpy(snapshot.apps[1].app.id.app_id,"healthy",8);
 catalog[0]=snapshot.apps[1];start_result=TINYRT_VERIFY_FAILED;
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_VERIFY_FAILED);
 CHECK(snapshot.count==1&&!strcmp(snapshot.apps[0].app.id.app_id,"healthy"));
 CHECK(snapshot.apps[1].app.id.app_id[0]==0);
 CHECK(snapshot.state==SVC_APPS_FAILED&&snapshot.error==TINYRT_VERIFY_FAILED&&snapshot.error_text[0]);
 CHECK(published==0&&running_session==0);

 /* An unverified catalog must not replace the last snapshot or launch error. */
 reset();snapshot.count=2;start_result=TINYRT_VERIFY_FAILED;list_result=TINYRT_IO_ERROR;
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_VERIFY_FAILED);
 CHECK(snapshot.count==2&&snapshot.state==SVC_APPS_FAILED&&snapshot.error==TINYRT_VERIFY_FAILED);
 reset();list_result=TINYRT_IO_ERROR;
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_IO_ERROR);
 CHECK(snapshot.count==1&&snapshot.state==SVC_APPS_FAILED&&snapshot.error==TINYRT_IO_ERROR&&published==0);

 /* Catalog health is global, but a stale launch cannot change a new session's state. */
 reset();snapshot.count=2;start_result=TINYRT_VERIFY_FAILED;start_hook=replace_first;
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_VERIFY_FAILED);
 CHECK(snapshot.count==1&&snapshot.session==2&&snapshot.state==SVC_APPS_STARTING&&snapshot.error==TINYRT_OK);
 CHECK(lock_depth==0);
}
int main(void){
 memcpy(sample.app_id,"counter",8);sample.version=1;
 test_launch_refreshes_catalog();
 reset();desired_session=1;
 CHECK(svc_apps_input(2,3,10,10)==ESP_ERR_INVALID_STATE&&input_wakeups==0);
 CHECK(svc_apps_input(1,3,10,10)==ESP_OK&&input_wakeups==1);
 CHECK(svc_apps_input(1,4,20,20)==ESP_OK&&input_wakeups==1);
 CHECK(svc_apps_input(1,1,20,20)==ESP_OK&&input_wakeups==1&&input_queue.count==3);
 svc_apps_input_t pointer;
 CHECK(svc_apps_input_pop(&input_queue,&pointer)&&pointer.kind==3);
 CHECK(svc_apps_input_pop(&input_queue,&pointer)&&pointer.kind==4);
 CHECK(svc_apps_input_pop(&input_queue,&pointer)&&pointer.kind==1);
 CHECK(svc_apps_input(1,3,10,10)==ESP_OK&&input_wakeups==2);
 reset();recovery_begin_result=TINYRT_IO_ERROR;CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_IO_ERROR&&published==0&&running_session==0);
 reset();recovery_begin_result=TINYRT_VERIFY_FAILED;recovery_is_blocked=true;CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_VERIFY_FAILED&&published==0&&strstr(snapshot.error_text,"disabled"));
 CHECK(snapshot.notice==SVC_APPS_NOTICE_QUARANTINED);
 svc_apps_status_t status;CHECK(svc_apps_status_get(&status)==ESP_OK&&status.notice==SVC_APPS_NOTICE_QUARANTINED);
 svc_apps_stop(1);CHECK(snapshot.notice==SVC_APPS_NOTICE_QUARANTINED);
 recovery_begin_result=TINYRT_OK;recovery_is_blocked=false;CHECK(enqueue()==2);CHECK(run_queued()==TINYRT_OK&&snapshot.notice==SVC_APPS_NOTICE_NONE);
 reset();snapshot.notice=SVC_APPS_NOTICE_RECOVERED;queue_full=true;uint32_t rejected=0;
 CHECK(svc_apps_launch(&sample,&rejected)==ESP_ERR_TIMEOUT&&snapshot.notice==SVC_APPS_NOTICE_RECOVERED);
 reset();recovery_begin_result=TINYRT_VERIFY_FAILED;recovery_is_blocked=true;query_hook=replace_first;
 CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_BUSY&&snapshot.notice==SVC_APPS_NOTICE_NONE);
 reset();recovery_finish_result=TINYRT_IO_ERROR;CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_IO_ERROR&&recovery_started==0);
 reset();CHECK(enqueue()==1);start_hook=skip_first;CHECK(run_queued()==TINYRT_OK);
 CHECK(published==0&&running_session==1&&snapshot.state==SVC_APPS_RUNNING);
 reset();installing=true;snapshot.state=SVC_APPS_INSTALLING;uint32_t token=99;
 CHECK(svc_apps_launch(&sample,&token)==ESP_ERR_INVALID_STATE);CHECK(token==99&&queued==NULL&&desired_session==0&&snapshot.session==0);
 reset();tinyrt_package_id_t obsolete=sample;obsolete.version=2;desired_session=snapshot.session=42;snapshot.state=SVC_APPS_RUNNING;
 CHECK(svc_apps_launch(&obsolete,&token)==ESP_ERR_NOT_FOUND);CHECK(queued==NULL&&desired_session==42&&snapshot.state==SVC_APPS_RUNNING);
 reset();queue_full=true;desired_session=snapshot.session=42;
 CHECK(svc_apps_launch(&sample,&token)==ESP_ERR_TIMEOUT);CHECK(queued==NULL&&desired_session==42&&snapshot.session==42);
 reset();CHECK(enqueue()==1);CHECK(run_queued()==TINYRT_OK);CHECK(published==1&&running_session==1&&snapshot.state==SVC_APPS_RUNNING&&snapshot.error==TINYRT_OK);
 reset();CHECK(enqueue()==1);stop_result=TINYRT_IO_ERROR;CHECK(run_queued()==TINYRT_IO_ERROR);CHECK(published==0&&running_session==0&&snapshot.state==SVC_APPS_FAILED&&snapshot.error==TINYRT_IO_ERROR);
 reset();CHECK(enqueue()==1);list_hook=stop_first;CHECK(run_queued()==TINYRT_BUSY);CHECK(desired_session==0&&running_session==0&&published==0&&snapshot.state!=SVC_APPS_RUNNING);
 reset();CHECK(enqueue()==1);list_hook=replace_first;CHECK(run_queued()==TINYRT_BUSY);CHECK(desired_session==2&&snapshot.session==2&&running_session==0&&published==0&&snapshot.state==SVC_APPS_STARTING&&snapshot.error==TINYRT_OK);
 reset();CHECK(enqueue()==1);query_result=TINYRT_NOT_FOUND;CHECK(run_queued()==TINYRT_NOT_FOUND);CHECK(snapshot.session==1&&snapshot.state==SVC_APPS_FAILED&&snapshot.error==TINYRT_NOT_FOUND&&snapshot.error_text[0]);
 reset();CHECK(enqueue()==1);query_result=TINYRT_NOT_FOUND;query_hook=replace_first;CHECK(run_queued()==TINYRT_NOT_FOUND);CHECK(snapshot.session==2&&snapshot.state==SVC_APPS_STARTING&&snapshot.error==TINYRT_OK);
 reset();CHECK(enqueue()==1);start_result=TINYRT_IO_ERROR;start_hook=replace_first;CHECK(run_queued()==TINYRT_IO_ERROR);CHECK(snapshot.session==2&&snapshot.state==SVC_APPS_STARTING&&snapshot.error==TINYRT_OK&&published==0);
 reset();desired_session=running_session=snapshot.session=1;running_permissions=TINYRT_PERMISSION_INPUT;snapshot.state=SVC_APPS_RUNNING;event_hook=stop_first;
 event_owner(1,10,10,0);CHECK(desired_session==0&&published==0);
 reset();desired_session=running_session=snapshot.session=1;running_permissions=TINYRT_PERMISSION_INPUT;event_result=TINYRT_IO_ERROR;event_hook=replace_first;
 event_owner(1,10,10,0);CHECK(snapshot.session==2&&snapshot.state==SVC_APPS_STARTING&&snapshot.error==TINYRT_OK&&running_session==0&&published==0);
 reset();desired_session=running_session=snapshot.session=1;running_permissions=TINYRT_PERMISSION_INPUT;
 event_owner(1,10,10,0);CHECK(published==1&&snapshot.state==SVC_APPS_RUNNING);
 svc_apps_stop(42);CHECK(desired_session==1);svc_apps_stop(1);CHECK(desired_session==0&&snapshot.session==0);
 CHECK(lock_depth==0);printf("SERVICE_SESSION_REVIEW %u checks PASS\n",checks);return 0;
}
