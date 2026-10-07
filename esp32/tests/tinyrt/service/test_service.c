/* Compile exact production service functions against deterministic boundaries.
 * This covers dispatch/state semantics; pthread/FreeRTOS scheduling is separate. */
#include "svc_apps.h"
#include "svc_device_info.h"
#include "../../../components/svc/svc_apps_mobile_policy.h"
#include "tinyrt_manager.h"
#include "bsp_app_storage.h"
#include "../../../components/svc/svc_apps_clock.h"
#include "../../../components/svc/svc_apps_wire.h"
#include "../../../components/app_bridge/include/app_perf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do{checks++;if(!(c)){fprintf(stderr,"FAIL line%d %s\n",__LINE__,#c);exit(1);}}while(0)
#define portMAX_DELAY 0
#define ESP_ERR_INVALID_STATE 4
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_NO_MEM 3
#define ESP_ERR_NOT_FOUND 5
#define ESP_ERR_TIMEOUT 6
#define pdTRUE 1
#define CMD_UNINSTALL 8
#define ESP_LOGE(...) ((void)0)
static bool device_json_failure;
static unsigned device_json_calls;
static size_t device_json_capacity;
static const char device_json[]="{\"schema\":1,\"firmware\":\"0.1.0\",\"tinyrt\":\"0.1.0\",\"sdk\":\"0.0.1\",\"transports\":[\"ble\",\"usb\"]}";
size_t svc_device_info_json(char *data,size_t capacity){
 device_json_calls++;device_json_capacity=capacity;
 if(device_json_failure||capacity<=strlen(device_json)){if(capacity)data[0]=0;return 0;}
 memcpy(data,device_json,sizeof(device_json));return strlen(device_json);
}
static int lock=1;
static unsigned checks,events,published,stopped,result_queries,uninstalled;
static svc_apps_snapshot_t snapshot;
static tinyrt_manager_t *manager;
static tinyrt_frame_t scratch_frame,*work_frame=&scratch_frame;
static uint32_t running_session=1,running_permissions,desired_session=1;
static tinyrt_package_fallback_t running_fallback_reason;
static bool installing,have_prepared,publish_pending;
static tinyrt_status_t list_error,finish_error,event_error,stop_error;
static bool skip_frame;
static uint32_t list_count=1, quarantine_count=1;
static uint64_t inventory_generation=9;
static uint32_t disconnect_epoch;
static bool list_disconnect_once;
static void xSemaphoreTake(int a,int b){(void)a;(void)b;}
static void xSemaphoreGive(int a){(void)a;}
const char *tinyrt_manager_error(const tinyrt_manager_t *m){(void)m;return "injected failure";}
tinyrt_status_t tinyrt_manager_list(tinyrt_manager_t*m,tinyrt_package_metadata_t out[2],uint32_t*n){
 (void)m;if(list_error)return list_error;memset(out,0,list_count*sizeof(*out));
 for(uint32_t i=0;i<list_count;i++){snprintf(out[i].app.id.app_id,32,"app.%02u",i);out[i].app.id.version=42;out[i].app.package_size=300+i;out[i].format_version=1;out[i].execution_kind=TINYRT_PACKAGE_EXEC_WASM;}
 if(list_count){memcpy(out[0].title,"App zero",9);out[0].signing_key_id=77;out[0].policy.abi_version=1;out[0].policy.max_memory_pages=16;out[0].wasm_size=44;}
 if(list_disconnect_once){disconnect_epoch++;list_disconnect_once=false;}
 *n=list_count;return TINYRT_OK;
}
tinyrt_status_t tinyrt_manager_list_quarantined(tinyrt_manager_t*m,tinyrt_app_info_t out[2],uint32_t*n){
 (void)m;if(list_error)return list_error;memset(out,0,quarantine_count*sizeof(*out));
 for(uint32_t i=0;i<quarantine_count;i++){snprintf(out[i].id.app_id,32,"broken.%02u",i);out[i].id.version=7;out[i].package_size=400+i;}
 if(quarantine_count==1)memcpy(out[0].id.app_id,"broken\0\0\0",10);
 *n=quarantine_count;return TINYRT_OK;
}
tinyrt_status_t tinyrt_manager_generation(tinyrt_manager_t*m,uint64_t*n){(void)m;*n=inventory_generation;return list_error;}
tinyrt_status_t tinyrt_manager_stats(tinyrt_manager_t*m,tinyrt_store_stats_t*s){(void)m;*s=(tinyrt_store_stats_t){.generation=9,.total_bytes=0x4e0000,.data_bytes=0x4de000,.free_bytes=0x4de000,.largest_free_bytes=0x4de000,.max_apps=16,.max_package_size=0x200000};return list_error;}
size_t tinyrt_manager_memory_used(const tinyrt_manager_t*m){(void)m;return 500000;}
size_t tinyrt_manager_memory_peak(const tinyrt_manager_t*m){(void)m;return 600000;}
esp_err_t bsp_app_memory_stats(bsp_app_memory_stats_t*s){*s=(bsp_app_memory_stats_t){200000,100000,50000,8000000,6000000,4000000};return ESP_OK;}
tinyrt_status_t tinyrt_manager_finish(tinyrt_manager_t*m){(void)m;return finish_error;}
tinyrt_status_t tinyrt_manager_event(tinyrt_manager_t*m,int32_t k,int32_t x,int32_t y,int32_t a,tinyrt_frame_t*f){
 (void)m;(void)k;(void)x;(void)y;(void)a;f->count=skip_frame?0:1;events++;return event_error;
}
static uint32_t desired(void){return desired_session;}
static tinyrt_status_t stop_owner(void){stopped++;running_session=0;running_permissions=0;return stop_error;}
static esp_err_t app_frame_publish_swap(uint32_t session,tinyrt_frame_t**f){(void)session;(void)f;published++;return ESP_OK;}
static bool app_frame_notification_claim(void){return true;}
static void app_frame_notification_clear(void){}
#define APP_EVT_APP_FRAME_READY 99
static esp_err_t app_event_post(int event,const void *data,size_t size){(void)event;(void)data;(void)size;return ESP_OK;}
uint32_t tinyrt_manager_input_events(const tinyrt_manager_t*m){(void)m;return 0;}
static tinyrt_status_t svc_apps_recovery_forget(const tinyrt_package_id_t *id){(void)id;return TINYRT_OK;}

typedef struct {uint32_t kind,epoch,session;int32_t x;uint8_t opcode;uint32_t length;uint16_t reply_length;uint8_t reply[254],data[128];} request_t;
static int queue=1;
static bool queue_full, fail_alloc;
static request_t *queued;
static uint32_t uninstall_counter;
static svc_apps_uninstall_status_t uninstall_status;
static request_t *request_new(uint32_t kind,const void *p,uint32_t size,bool wait){(void)wait;if(fail_alloc)return NULL;request_t*r=calloc(1,sizeof(*r));if(r){r->kind=kind;r->length=size;memcpy(r->data,p,size);}return r;}
static void release(request_t*r){free(r);}
static int xQueueSend(int q,request_t **r,int wait){(void)q;(void)wait;if(queue_full)return 0;queued=*r;return pdTRUE;}
typedef struct {bool bonded,connected,authenticated;} ble_ota_security_status_t;
static bool receive_owned=true,management_owned=true,remote_only;
static bool svc_apps_receive_remote_only(void){return remote_only;}
static bool svc_apps_owns_ble(void){return receive_owned;}
static bool svc_apps_management_owns_ble(void){return management_owned;}
static esp_err_t grant_error;
static esp_err_t svc_apps_receive_grant_remote(void){if(grant_error==ESP_OK){receive_owned=true;remote_only=true;}return grant_error;}
static svc_apps_mobile_policy_t mobile_policy;
static tinyrt_app_info_t remote_prepared;
static bool remote_grant;
static uint32_t remote_deadline;
static int64_t test_now_us;
static int64_t esp_timer_get_time(void){return test_now_us;}
static tinyrt_app_info_t prepared;
static tinyrt_status_t query_error;
static void ble_ota_security_status_get(ble_ota_security_status_t*s){s->bonded=s->connected=s->authenticated=true;}
static void invalidate_session(void){desired_session=0;snapshot.session=0;}
/* Cache ownership is tested separately; this extracted service fixture has no cache. */
static void cover_cache_invalidate(const tinyrt_package_id_t *id){(void)id;}
static uint32_t next_session(void){return ++desired_session;}
static tinyrt_status_t launch_current(const tinyrt_package_id_t*id,uint32_t session){(void)id;(void)session;stop_owner();return query_error;}
tinyrt_status_t tinyrt_manager_query(tinyrt_manager_t*m,const tinyrt_package_id_t*id,tinyrt_app_info_t*out){(void)m;if(!query_error){memset(out,0,sizeof(*out));out->id=*id;}return query_error;}
tinyrt_status_t tinyrt_manager_uninstall(tinyrt_manager_t*m,const tinyrt_package_id_t*id){(void)m;(void)id;uninstalled++;return TINYRT_OK;}
#define CMD_ABORT 5
#define atomic_load(p) (*(p))
static unsigned aborted;
static void svc_apps_receive_verifying(void) {}
static void svc_apps_receive_result(tinyrt_status_t result) {(void)result;}
static void svc_apps_receive_interrupted(void) {}
static void svc_apps_receive_queried(const tinyrt_package_id_t *id) {CHECK(!strcmp(id->app_id,"counter")&&id->version==1);result_queries++;}
void tinyrt_manager_abort(tinyrt_manager_t*m){(void)m;aborted++;}
static uint32_t cover_size=1000,cover_offset,cover_read_count;
static tinyrt_status_t cover_error;
tinyrt_status_t tinyrt_manager_cover_query(tinyrt_manager_t *m,const tinyrt_package_id_t *id,tinyrt_package_cover_t *out){
 (void)m;(void)id;if(cover_error)return cover_error;memset(out,0,sizeof(*out));out->size=cover_size;out->codec=TINYRT_COVER_CODEC_RGB565LE_TWO_SIZES;memset(out->sha256,0xab,32);return TINYRT_OK;
}
tinyrt_status_t tinyrt_manager_cover_read(tinyrt_manager_t *m,const tinyrt_package_id_t *id,uint32_t offset,void *out,uint32_t size){
 (void)m;(void)id;cover_offset=offset;cover_read_count=size;CHECK(size<=206);CHECK(offset<cover_size&&size<=cover_size-offset);memset(out,0x5a,size);return cover_error;
}
#include "service_under_test.h"

static void test_local_uninstall_api(void){
 tinyrt_package_id_t id={0};memcpy(id.app_id,"counter",8);id.version=1;
 uint32_t token=0;svc_apps_uninstall_status_t result;
 snapshot.ready=true;snapshot.state=SVC_APPS_READY;snapshot.count=1;snapshot.apps[0].app.id=id;
 CHECK(svc_apps_uninstall(&id,&token)==ESP_OK&&token!=0);
 CHECK(svc_apps_uninstall_status_get(&result)==ESP_OK&&result.request_id==token&&result.pending);
 CHECK(svc_apps_uninstall(&id,&token)==ESP_ERR_INVALID_STATE);
 /* The worker rechecks identity: updating after the dialog opened cannot delete the new version. */
 query_error=TINYRT_NOT_FOUND;CHECK(uninstall_request_owner(queued)==TINYRT_NOT_FOUND&&uninstalled==0);release(queued);queued=NULL;
 CHECK(svc_apps_uninstall_status_get(&result)==ESP_OK&&!result.pending&&result.result==TINYRT_NOT_FOUND);
 query_error=TINYRT_OK;list_count=0;
 CHECK(svc_apps_uninstall(&id,&token)==ESP_OK);
 CHECK(uninstall_request_owner(queued)==TINYRT_OK&&uninstalled==1&&snapshot.count==0);release(queued);queued=NULL;
 CHECK(svc_apps_uninstall_status_get(&result)==ESP_OK&&!result.pending&&result.request_id==token&&result.result==TINYRT_OK);
 CHECK(svc_apps_uninstall(&id,&token)==ESP_ERR_NOT_FOUND&&queued==NULL);
 snapshot.count=1;snapshot.apps[0].app.id=id;
 queue_full=true;CHECK(svc_apps_uninstall(&id,&token)==ESP_ERR_TIMEOUT&&!uninstall_status.pending);queue_full=false;
 fail_alloc=true;CHECK(svc_apps_uninstall(&id,&token)==ESP_ERR_NO_MEM&&!uninstall_status.pending);fail_alloc=false;
 CHECK(svc_apps_uninstall_status_get(NULL)==ESP_ERR_INVALID_ARG);
 CHECK(svc_apps_uninstall(NULL,&token)==ESP_ERR_INVALID_ARG);
 list_count=1;uninstalled=stopped=0;desired_session=running_session=1;
}
static void test_paged_inventory(void){
 request_t r={0};r.opcode=0x18;r.length=10;
 CHECK(management_owner(&r)==TINYRT_OK);
 CHECK(r.reply_length==83&&r.reply[0]==9&&r.reply[8]==1&&r.reply[9]==0&&r.reply[10]==1);
 CHECK(!memcmp(r.reply+11,"app.00",7));
 list_count=16;
 for(unsigned offset=0;offset<16;offset+=3){
  memset(r.data,0,10);r.data[1]=(uint8_t)offset;if(offset)r.data[2]=9;
  CHECK(management_owner(&r)==TINYRT_OK);
  unsigned n=16-offset;if(n>3)n=3;
  CHECK(r.reply_length==11+n*72&&r.reply[8]==16&&r.reply[9]==offset&&r.reply[10]==n);
  for(unsigned i=0;i<n;i++){char expected[32];snprintf(expected,32,"app.%02u",offset+i);CHECK(!strcmp((char*)r.reply+11+72*i,expected));}
 }
 r.data[1]=3;r.data[2]=8;CHECK(management_owner(&r)==TINYRT_CONFLICT&&r.reply_length==0);
 r.data[2]=9;r.data[1]=17;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT&&r.reply_length==0);
 r.data[1]=0;r.data[2]=8;CHECK(management_owner(&r)==TINYRT_CONFLICT);
 r.data[0]=2;r.data[2]=0;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
 r.data[0]=1;quarantine_count=16;
 CHECK(management_owner(&r)==TINYRT_OK&&r.reply[8]==16&&r.reply[10]==3&&!strcmp((char*)r.reply+11,"broken.00"));
 r.length=9;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
 r.length=0;r.opcode=0x11;CHECK(management_owner(&r)==TINYRT_NO_SPACE&&r.reply_length==0);
 r.opcode=0x17;CHECK(management_owner(&r)==TINYRT_NO_SPACE&&r.reply_length==0);
 r.opcode=0x18;r.length=10;r.data[0]=0;r.data[1]=0;r.data[2]=0;list_count=0;inventory_generation=0;
 CHECK(management_owner(&r)==TINYRT_OK&&r.reply_length==11&&r.reply[8]==0&&r.reply[10]==0);
 list_error=TINYRT_IO_ERROR;CHECK(management_owner(&r)==TINYRT_IO_ERROR&&r.reply_length==0);list_error=TINYRT_OK;
 list_count=quarantine_count=1;inventory_generation=9;
}
static void test_device_info_management(void){
 request_t r={0};r.opcode=0x1e;
 svc_apps_snapshot_t old_snapshot=snapshot;
 tinyrt_app_info_t old_prepared=prepared;
 unsigned old_stopped=stopped,old_queries=result_queries,old_uninstalled=uninstalled;
 bool old_have_prepared=have_prepared,old_remote_grant=remote_grant;
 uint32_t old_desired=desired_session,old_running=running_session;
 CHECK(management_owner(&r)==TINYRT_OK&&r.reply_length>0&&r.reply_length<=254);
 CHECK(r.reply_length==strlen(device_json)&&!memcmp(r.reply,device_json,r.reply_length));
 CHECK(device_json_calls==1&&device_json_capacity==254);
 r.length=1;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT&&r.reply_length==0&&device_json_calls==1);
 r.length=0;installing=true;
 CHECK(management_owner(&r)==TINYRT_OK&&r.reply_length>0&&installing);
 device_json_failure=true;
 CHECK(management_owner(&r)==TINYRT_NO_MEMORY&&r.reply_length==0&&installing);
 CHECK(device_json_calls==3);device_json_failure=false;
 CHECK(!memcmp(&snapshot,&old_snapshot,sizeof(snapshot))&&!memcmp(&prepared,&old_prepared,sizeof(prepared)));
 CHECK(have_prepared==old_have_prepared&&remote_grant==old_remote_grant);
 CHECK(stopped==old_stopped&&result_queries==old_queries&&uninstalled==old_uninstalled);
 CHECK(desired_session==old_desired&&running_session==old_running);
 installing=false;
}
static void test_new_management(void){
 request_t r={0};r.opcode=0x19;
 CHECK(management_owner(&r)==TINYRT_OK&&r.reply_length==92);
 CHECK(r.reply[0]==1&&r.reply[1]==0&&r.reply[2]==1&&get64(r.reply+4)==9);
 CHECK(get32(r.reply+12)==0x4e0000&&get32(r.reply+16)==0x4de000&&get32(r.reply+28)==0x4de000&&get32(r.reply+32)==0x4de000);
 CHECK(get32(r.reply+48)==0x10000&&get32(r.reply+88)==0x500000);
 CHECK(get32(r.reply+52)==200000&&get32(r.reply+56)==100000&&get32(r.reply+72)==4000000);
 r.length=1;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT&&r.reply_length==0);r.length=0;
 installing=true;CHECK(management_owner(&r)==TINYRT_BUSY&&r.reply_length==0);installing=false;
 list_error=TINYRT_IO_ERROR;CHECK(management_owner(&r)==TINYRT_IO_ERROR&&r.reply_length==0);list_error=TINYRT_OK;
 r.opcode=0x1a;r.length=70;memset(r.data,0,sizeof(r.data));r.data[0]=1;memcpy(r.data+2,"app.00",7);put32(r.data+34,42);
 CHECK(management_owner(&r)==TINYRT_OK&&r.reply_length==248&&!strcmp((char*)r.reply+80,"App zero"));
 CHECK(get32(r.reply+144)==77&&get32(r.reply+148)==1&&get32(r.reply+156)==16&&get32(r.reply+164)==44);
 put32(r.data+34,43);CHECK(management_owner(&r)==TINYRT_NOT_FOUND&&r.reply_length==0);
 put32(r.data+34,42);query_error=TINYRT_VERIFY_FAILED;CHECK(management_owner(&r)==TINYRT_VERIFY_FAILED&&r.reply_length==0);query_error=TINYRT_OK;
 r.length=69;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
}
static void test_remote_prepare_identity(void){
 request_t prepare={0};prepare.opcode=0x13;prepare.length=72;
 memcpy(prepare.data,"remote.app",11);put32(prepare.data+32,7);memset(prepare.data+36,0x1a,32);put32(prepare.data+68,1024);
 receive_owned=false;have_prepared=false;remote_grant=false;test_now_us=1000000;
 CHECK(management_owner(&prepare)==TINYRT_OK&&prepare.reply_length==8);
 CHECK(!have_prepared&&!remote_grant&&mobile_policy.request.state==SVC_APPS_MOBILE_WAITING);
 uint32_t token=get32(prepare.reply+4);request_t accept={0};accept.session=token;accept.x=1;
 CHECK(mobile_respond_owner(&accept)==TINYRT_OK);
 CHECK(remote_grant&&have_prepared&&remote_deadline==16000&&receive_owned);
 CHECK(!strcmp(prepared.id.app_id,"remote.app")&&prepared.id.version==7&&prepared.package_size==1024);
 CHECK(management_owner(&prepare)==TINYRT_OK&&prepare.reply_length==0);
 tinyrt_app_info_t granted=prepared;
 prepare.data[0]='x';CHECK(management_owner(&prepare)==TINYRT_CONFLICT);prepare.data[0]='r';
 put32(prepare.data+32,8);CHECK(management_owner(&prepare)==TINYRT_CONFLICT);put32(prepare.data+32,7);
 prepare.data[36]^=1;CHECK(management_owner(&prepare)==TINYRT_CONFLICT);prepare.data[36]^=1;
 put32(prepare.data+68,1025);CHECK(management_owner(&prepare)==TINYRT_CONFLICT);put32(prepare.data+68,1024);
 CHECK(!memcmp(&prepared,&granted,sizeof(granted)));
 CHECK(management_owner(&prepare)==TINYRT_OK);
 CHECK(mobile_respond_owner(&accept)==TINYRT_CONFLICT);
 request_t status={0};status.opcode=0x1d;status.length=4;put32(status.data,token);
 CHECK(management_owner(&status)==TINYRT_OK&&status.reply_length==12&&status.reply[3]==SVC_APPS_MOBILE_DONE);
 /* A grant does not authorize deletion, even before START consumed it. */
 request_t remove={0};remove.opcode=0x14;remove.length=68;memcpy(remove.data,prepare.data,68);
 unsigned deletions=uninstalled;CHECK(management_owner(&remove)==TINYRT_OK&&remove.reply_length==8);
 CHECK(uninstalled==deletions&&mobile_policy.request.kind==SVC_APPS_MOBILE_DELETE);
 request_t cancel={0};cancel.session=get32(remove.reply+4);CHECK(mobile_respond_owner(&cancel)==TINYRT_OK);
 CHECK(remote_grant&&remote_only);
 /* CMD_BEGIN consumes grant, but receive ownership remains restricted. */
 remote_grant=false;have_prepared=false;installing=true;
 CHECK(finish_owner()==TINYRT_OK&&remote_only&&!have_prepared);
 management_owned=false;CHECK(management_owner(&prepare)==TINYRT_OK&&prepare.reply_length==8&&!have_prepared);
 uint32_t second_token=get32(prepare.reply+4);CHECK(second_token!=token);
 uint32_t epoch=disconnect_epoch;disconnect_epoch++;sync_epoch(&epoch);
 CHECK(!remote_grant&&!have_prepared&&remote_only&&receive_owned);
 prepare.epoch=disconnect_epoch;
 CHECK(management_owner(&prepare)==TINYRT_OK&&prepare.reply_length==8&&!have_prepared);
 CHECK(get32(prepare.reply+4)!=second_token);
 cancel.session=get32(prepare.reply+4);CHECK(mobile_respond_owner(&cancel)==TINYRT_OK);
 /* Metadata lookup must not attach an old request to a newly connected peer. */
 management_owned=true;remove.epoch=disconnect_epoch;uint32_t old_token=mobile_policy.request.token;
 list_disconnect_once=true;CHECK(management_owner(&remove)==TINYRT_BUSY);
 CHECK(mobile_policy.request.token==old_token&&uninstalled==deletions);
 receive_owned=true;remote_only=false;mobile_policy=(svc_apps_mobile_policy_t){0};disconnect_epoch=0;aborted=0;

}
static void test_cover_reply_bounds(void){
 request_t r={0};r.opcode=0x1c;r.length=74;memcpy(r.data,"app.00",7);put32(r.data+32,42);
 put32(r.data+68,10);put16(r.data+72,206);
 CHECK(management_owner(&r)==TINYRT_OK&&r.reply_length==254&&cover_read_count==206&&cover_offset==10);
 CHECK(get16(r.reply)==1&&get32(r.reply+4)==1000&&get32(r.reply+8)==10&&get16(r.reply+12)==206);
 CHECK(r.reply[16]==0xab&&r.reply[47]==0xab&&r.reply[48]==0x5a&&r.reply[253]==0x5a);
 put32(r.data+68,999);CHECK(management_owner(&r)==TINYRT_OK&&r.reply_length==49&&get16(r.reply+12)==1);
 put32(r.data+68,1000);CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT&&r.reply_length==0);
 put32(r.data+68,UINT32_MAX);CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
 put32(r.data+68,0);put16(r.data+72,0);CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
 put16(r.data+72,207);CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
 put16(r.data+72,206);r.length=73;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
 r.length=74;cover_error=TINYRT_VERIFY_FAILED;CHECK(management_owner(&r)==TINYRT_VERIFY_FAILED&&r.reply_length==0);cover_error=TINYRT_OK;
}
int main(void){
 CHECK(svc_apps_clock_wait(1000,1001)==1&&svc_apps_clock_wait(2000,1000)==0);
 CHECK(svc_apps_clock_wait(0,100000)==20&&svc_apps_clock_wait(1000,21000)==20);
 CHECK(svc_apps_clock_next(150000,1)==151000&&svc_apps_clock_next(150000,1000)==1150000);
 CHECK(svc_apps_clock_advance(33000,34000,33)==66000);
 CHECK(svc_apps_clock_advance(33000,66000,33)==99000);
 CHECK(svc_apps_clock_advance(33000,100000,33)==132000);
 CHECK(svc_apps_clock_advance(8000,8250,8)==16000);
 CHECK(svc_apps_clock_advance(33000,35000,8)==41000);
 test_local_uninstall_api();
 test_paged_inventory();
 test_new_management();
 test_device_info_management();
 test_remote_prepare_identity();
 test_cover_reply_bounds();
 installing=have_prepared=true;snapshot.count=2;list_error=TINYRT_IO_ERROR;
 CHECK(finish_owner()==TINYRT_IO_ERROR);
 CHECK(!installing&&!have_prepared&&snapshot.count==0&&snapshot.error==TINYRT_IO_ERROR&&snapshot.state==SVC_APPS_FAILED);
 installing=true;list_error=TINYRT_OK;finish_error=TINYRT_VERIFY_FAILED;
 CHECK(finish_owner()==TINYRT_VERIFY_FAILED&&snapshot.state==SVC_APPS_FAILED);
 installing=true;finish_error=TINYRT_OK;
 CHECK(finish_owner()==TINYRT_OK&&snapshot.state==SVC_APPS_READY&&snapshot.count==1&&snapshot.apps[0].app.id.version==42);
 running_permissions=TINYRT_PERMISSION_DRAW|TINYRT_PERMISSION_INPUT|TINYRT_PERMISSION_STORAGE;
 event_owner(2,0,0,100);CHECK(events==0&&stopped==0&&published==0);
 running_fallback_reason=TINYRT_PACKAGE_FALLBACK_DISABLED;
 event_owner(1,10,10,0);CHECK(events==1&&published==1&&snapshot.fallback_reason==TINYRT_PACKAGE_FALLBACK_DISABLED);
 svc_apps_status_t current_status;
 CHECK(svc_apps_status_get(&current_status)==ESP_OK&&current_status.fallback_reason==TINYRT_PACKAGE_FALLBACK_DISABLED);
 running_fallback_reason=TINYRT_PACKAGE_FALLBACK_NONE;
 running_permissions=0;event_owner(1,10,10,0);CHECK(events==1);
 running_permissions=TINYRT_PERMISSION_CLOCK;event_owner(2,0,0,200);CHECK(events==2&&published==2);
 skip_frame=true;event_owner(2,0,0,201);CHECK(events==3&&published==2);skip_frame=false;events--;
 desired_session=2;event_owner(2,0,0,300);CHECK(events==2);
 desired_session=1;event_error=TINYRT_VERIFY_FAILED;event_owner(2,0,0,400);
 CHECK(events==3&&stopped==1&&published==2&&snapshot.state==SVC_APPS_FAILED);

 request_t request={0};request.length=68;memcpy(request.data,"counter",8);request.data[32]=1;
 installing=false;query_error=TINYRT_NOT_FOUND;running_session=desired_session=1;stopped=0;
 request.opcode=0x12;
 CHECK(management_owner(&request)==TINYRT_NOT_FOUND&&result_queries==0);
 query_error=TINYRT_OK;CHECK(management_owner(&request)==TINYRT_OK&&request.reply_length==72&&result_queries==1);
 query_error=TINYRT_NOT_FOUND;
 snapshot.state=SVC_APPS_RUNNING;request.opcode=0x14;
 CHECK(management_owner(&request)==TINYRT_NOT_FOUND&&stopped==0&&desired_session==1&&snapshot.state==SVC_APPS_RUNNING);
 request.opcode=0x15;
 CHECK(management_owner(&request)==TINYRT_NOT_FOUND&&stopped==0&&desired_session==1);
 request.opcode=0x14;query_error=TINYRT_VERIFY_FAILED;
 CHECK(management_owner(&request)==TINYRT_OK&&uninstalled==1);
 query_error=TINYRT_IO_ERROR;
 CHECK(management_owner(&request)==TINYRT_IO_ERROR&&uninstalled==1);
 request.opcode=0x17;request.length=0;
 CHECK(management_owner(&request)==TINYRT_OK&&request.reply_length==73&&request.reply[0]==1);
 CHECK(!memcmp(request.reply+1,"broken",7)&&request.reply[33]==7);
 request.length=1;CHECK(management_owner(&request)==TINYRT_INVALID_ARGUMENT);
 request.length=0;list_error=TINYRT_IO_ERROR;
 CHECK(management_owner(&request)==TINYRT_IO_ERROR&&request.reply_length==0);
 list_error=TINYRT_OK;request.opcode=0x10;
 CHECK(management_owner(&request)==TINYRT_OK&&(request.reply[7]&8));
 request.opcode=0x16;request.length=0;stop_error=TINYRT_IO_ERROR;
 CHECK(management_owner(&request)==TINYRT_IO_ERROR&&snapshot.state==SVC_APPS_FAILED&&snapshot.error==TINYRT_IO_ERROR);
 stop_error=TINYRT_OK;CHECK(management_owner(&request)==TINYRT_OK&&snapshot.state==SVC_APPS_READY);
 uint32_t seen_epoch=0;request.kind=1;request.epoch=1;
 installing=have_prepared=true;disconnect_epoch=1;
 /* Worker waited at epoch0; disconnect and a new request arrived meanwhile. */
 CHECK(request_current(&request,&seen_epoch)&&seen_epoch==1&&aborted==1&&!installing&&!have_prepared);
 CHECK(request_current(&request,&seen_epoch)&&aborted==1);
 request.epoch=0;CHECK(!request_current(&request,&seen_epoch));
 disconnect_epoch=2;CHECK(!request_current(&request,&seen_epoch)&&seen_epoch==2&&aborted==2);
 request.kind=6;CHECK(request_current(&request,&seen_epoch));
 printf("SERVICE_TESTS %u checks PASS\n",checks);return 0;
}
