#include "session_fixture.h"
#include "svc_apps_install.h"
#include "app_frame.h"
#include "app_bridge.h"
#include "svc_apps_recovery.h"
#include <stddef.h>
/* Compile exact production service functions against deterministic boundaries.
 * This covers dispatch/state semantics; pthread/FreeRTOS scheduling is separate. */
#include "svc_apps.h"
#include "svc_device_info.h"
#include "svc_apps_mobile_policy.h"
#include "tinyrt_manager.h"
#include "bsp_app_storage.h"
#include "svc_apps_clock.h"
#include "svc_apps_install_header.h"
#include "svc_apps_wire.h"
#include "app_perf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do{checks++;if(!(c)){fprintf(stderr,"FAIL line%d %s\n",__LINE__,#c);exit(1);}}while(0)
static bool device_json_failure;
static unsigned device_json_calls;
static size_t device_json_capacity;
static const char device_json[]="{\"schema\":1,\"firmware\":\"0.1.0\",\"tinyrt\":\"0.1.0\",\"sdk\":\"0.0.1\",\"transports\":[\"ble\",\"usb\"]}";
size_t svc_device_info_json(char *data,size_t capacity){
 device_json_calls++;device_json_capacity=capacity;
 if(device_json_failure||capacity<=strlen(device_json)){if(capacity)data[0]=0;return 0;}
 memcpy(data,device_json,sizeof(device_json));return strlen(device_json);
}

static unsigned checks,events,published,stopped,result_queries,uninstalled;
static unsigned power_wakeups;
void svc_power_wake(void){power_wakeups++;}


static tinyrt_frame_t scratch_frame;



static tinyrt_status_t list_error,finish_error,event_error,stop_error;
static bool skip_frame;
static uint32_t list_count=1, quarantine_count=1;
static uint64_t inventory_generation=9;

static bool list_disconnect_once;
BaseType_t xSemaphoreTake(SemaphoreHandle_t a,TickType_t b){(void)a;(void)b;return pdTRUE;}
BaseType_t xSemaphoreGive(SemaphoreHandle_t a){(void)a;return pdTRUE;}
const char *tinyrt_manager_error(const tinyrt_manager_t *m){(void)m;return "injected failure";}
tinyrt_status_t tinyrt_manager_list(tinyrt_manager_t*m,tinyrt_package_metadata_t out[TINYRT_STORE_MAX_APPS],uint32_t*n){
 (void)m;if(list_error)return list_error;memset(out,0,list_count*sizeof(*out));
 for(uint32_t i=0;i<list_count;i++){snprintf(out[i].app.id.app_id,32,"app.%02u",i);out[i].app.id.version=42;out[i].app.package_size=300+i;out[i].format_version=1;out[i].execution_kind=TINYRT_PACKAGE_EXEC_WASM;}
 if(list_count){memcpy(out[0].title,"App zero",9);out[0].signing_key_id=77;out[0].policy.abi_version=1;out[0].policy.max_memory_pages=16;out[0].wasm_size=44;}
 if(list_disconnect_once){svc_apps_disconnect_epoch++;list_disconnect_once=false;}
 *n=list_count;return TINYRT_OK;
}
tinyrt_status_t tinyrt_manager_list_quarantined(tinyrt_manager_t*m,tinyrt_app_info_t out[TINYRT_STORE_MAX_APPS],uint32_t*n){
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


esp_err_t app_frame_publish_swap(uint32_t session,tinyrt_frame_t**f){(void)session;(void)f;published++;return ESP_OK;}
bool app_frame_notification_claim(void){return true;}
void app_frame_notification_clear(void){}

esp_err_t app_event_post(app_event_id_t event,const void *data,size_t size){(void)event;(void)data;(void)size;return ESP_OK;}
uint32_t tinyrt_manager_input_events(const tinyrt_manager_t*m){(void)m;return 0;}
tinyrt_status_t svc_apps_recovery_forget(const tinyrt_package_id_t *id){(void)id;return TINYRT_OK;}


static bool queue_full, fail_alloc;
static svc_apps_request_t *queued;


svc_apps_request_t *svc_apps_request_new(uint32_t kind,const void *p,uint32_t size,bool wait){(void)wait;if(fail_alloc)return NULL;svc_apps_request_t*r=calloc(1,sizeof(*r)+size);if(r){r->kind=kind;r->length=size;if(size)memcpy(r->data,p,size);}return r;}
void svc_apps_release(svc_apps_request_t*r){free(r);}
BaseType_t xQueueSend(QueueHandle_t q,const void *item,TickType_t wait){svc_apps_request_t *const *r=item;(void)q;(void)wait;if(queue_full)return 0;queued=*r;return pdTRUE;}
static bool receive_owned=true,management_owned=true,remote_only;
bool svc_apps_receive_remote_only(void){return remote_only;}
static unsigned revocations;
void svc_apps_receive_reap_remote(bool revoke){if(revoke)revocations++;}
bool svc_apps_owns_ble(void){return receive_owned;}
bool svc_apps_management_owns_ble(void){return management_owned;}
static esp_err_t grant_error;
esp_err_t svc_apps_receive_grant_remote(void){if(grant_error==ESP_OK){receive_owned=true;remote_only=true;}return grant_error;}




static int64_t test_now_us;
int64_t esp_timer_get_time(void){return test_now_us;}

static tinyrt_status_t query_error;
void ble_ota_security_status_get(ble_ota_security_status_t*s){s->bonded=s->connected=s->authenticated=true;}

/* Cache ownership is tested separately; this extracted service fixture has no cache. */



tinyrt_status_t tinyrt_manager_last_crash(const tinyrt_manager_t *m,tinyrt_crash_t *out){
 (void)m;*out=(tinyrt_crash_t){.app={.app_id="demo.crash",.version=7},.phase=TINYRT_CRASH_EVENT,.pc=UINT32_MAX,.function_index=UINT32_MAX,.reason="integer divide by zero"};return TINYRT_OK;
}
tinyrt_status_t tinyrt_manager_query(tinyrt_manager_t*m,const tinyrt_package_id_t*id,tinyrt_app_info_t*out){(void)m;if(!query_error){memset(out,0,sizeof(*out));out->id=*id;}return query_error;}
tinyrt_status_t tinyrt_manager_uninstall(tinyrt_manager_t*m,const tinyrt_package_id_t*id){(void)m;(void)id;uninstalled++;return TINYRT_OK;}

static unsigned aborted;
static tinyrt_app_info_t begun_app;
tinyrt_status_t tinyrt_manager_begin(tinyrt_manager_t *m,const tinyrt_app_info_t *app){CHECK(m&&app);begun_app=*app;return TINYRT_OK;}
tinyrt_status_t tinyrt_manager_write(tinyrt_manager_t *m,const void *data,uint32_t length){(void)m;(void)data;(void)length;return TINYRT_OK;}
void svc_apps_receive_begin(const tinyrt_package_id_t *id,uint32_t length){CHECK(id&&length);}
void svc_apps_receive_written(uint32_t length){(void)length;}
static tinyrt_status_t install_command(uint32_t kind) {
 svc_apps_request_t r={.kind=kind};
 return svc_apps_install_command(&r);
}
static void begin_test_install(void) {
 tinyrt_app_info_t app={.package_size=512};memcpy(app.id.app_id,"fixture",8);
 CHECK(svc_apps_install_prepare(&app,false,0)==TINYRT_OK);
 union {uint64_t alignment;uint8_t bytes[sizeof(svc_apps_request_t)+4];} data={0};
 svc_apps_request_t *request=(void *)data.bytes;request->kind=CMD_BEGIN;request->length=4;
 svc_apps_put32(request->data,512);
 CHECK(svc_apps_install_command(request)==TINYRT_OK);
}

void svc_apps_receive_verifying(void) {}
void svc_apps_receive_result(tinyrt_status_t result) {(void)result;}
void svc_apps_receive_interrupted(void) {}
void svc_apps_receive_queried(const tinyrt_package_id_t *id) {CHECK(!strcmp(id->app_id,"counter")&&id->version==1);result_queries++;}
void tinyrt_manager_abort(tinyrt_manager_t*m){(void)m;aborted++;}
static uint32_t cover_size=1000,cover_offset,cover_read_count;
static tinyrt_status_t cover_error;
tinyrt_status_t tinyrt_manager_cover_query(tinyrt_manager_t *m,const tinyrt_package_id_t *id,tinyrt_package_cover_t *out){
 (void)m;(void)id;if(cover_error)return cover_error;memset(out,0,sizeof(*out));out->size=cover_size;out->codec=TINYRT_COVER_CODEC_RGB565LE_TWO_SIZES;memset(out->sha256,0xab,32);return TINYRT_OK;
}
tinyrt_status_t tinyrt_manager_cover_read(tinyrt_manager_t *m,const tinyrt_package_id_t *id,uint32_t offset,void *out,uint32_t size){
 (void)m;(void)id;cover_offset=offset;cover_read_count=size;CHECK(size<=206);CHECK(offset<cover_size&&size<=cover_size-offset);memset(out,0x5a,size);return cover_error;
}


static void test_local_uninstall_api(void){
 tinyrt_package_id_t id={0};memcpy(id.app_id,"counter",8);id.version=1;
 uint32_t token=0;svc_apps_uninstall_status_t result;
 session_fixture_boot(&id);
 CHECK(svc_apps_uninstall(&id,&token)==ESP_OK&&token!=0);
 CHECK(svc_apps_uninstall_status_get(&result)==ESP_OK&&result.request_id==token&&result.pending);
 CHECK(svc_apps_uninstall(&id,&token)==ESP_ERR_INVALID_STATE);
 /* The worker rechecks identity: updating after the dialog opened cannot delete the new version. */
 query_error=TINYRT_NOT_FOUND;CHECK(svc_apps_uninstall_request_owner(queued)==TINYRT_NOT_FOUND&&uninstalled==0);svc_apps_release(queued);queued=NULL;
 CHECK(svc_apps_uninstall_status_get(&result)==ESP_OK&&!result.pending&&result.result==TINYRT_NOT_FOUND);
 query_error=TINYRT_OK;list_count=0;
 CHECK(svc_apps_uninstall(&id,&token)==ESP_OK);
 CHECK(svc_apps_uninstall_request_owner(queued)==TINYRT_OK&&uninstalled==1&&session_fixture_snapshot()->count==0);svc_apps_release(queued);queued=NULL;
 CHECK(svc_apps_uninstall_status_get(&result)==ESP_OK&&!result.pending&&result.request_id==token&&result.result==TINYRT_OK);
 CHECK(svc_apps_uninstall(&id,&token)==ESP_ERR_NOT_FOUND&&queued==NULL);
 session_fixture_boot(&id);
 queue_full=true;CHECK(svc_apps_uninstall(&id,&token)==ESP_ERR_TIMEOUT&&(svc_apps_uninstall_status_get(&result)==ESP_OK&&!result.pending));queue_full=false;
 fail_alloc=true;CHECK(svc_apps_uninstall(&id,&token)==ESP_ERR_NO_MEM&&(svc_apps_uninstall_status_get(&result)==ESP_OK&&!result.pending));fail_alloc=false;
 CHECK(svc_apps_uninstall_status_get(NULL)==ESP_ERR_INVALID_ARG);
 CHECK(svc_apps_uninstall(NULL,&token)==ESP_ERR_INVALID_ARG);
 list_count=1;uninstalled=stopped=0;session_fixture_intent(1);session_fixture_running(1,0,TINYRT_PACKAGE_FALLBACK_NONE);
}
static void test_paged_inventory(void){
 union { uint64_t align; unsigned char bytes[sizeof(svc_apps_request_t)+128]; } r_storage={0}; svc_apps_request_t *r=(void*)r_storage.bytes;r->opcode=0x18;r->length=10;
 CHECK(svc_apps_management_owner(r)==TINYRT_OK);
 CHECK(r->reply_length==83&&r->reply[0]==9&&r->reply[8]==1&&r->reply[9]==0&&r->reply[10]==1);
 CHECK(!memcmp(r->reply+11,"app.00",7));
 list_count=16;
 for(unsigned offset=0;offset<16;offset+=3){
  memset(r->data,0,10);r->data[1]=(uint8_t)offset;if(offset)r->data[2]=9;
  CHECK(svc_apps_management_owner(r)==TINYRT_OK);
  unsigned n=16-offset;if(n>3)n=3;
  CHECK(r->reply_length==11+n*72&&r->reply[8]==16&&r->reply[9]==offset&&r->reply[10]==n);
  for(unsigned i=0;i<n;i++){char expected[32];snprintf(expected,32,"app.%02u",offset+i);CHECK(!strcmp((char*)r->reply+11+72*i,expected));}
 }
 r->data[1]=3;r->data[2]=8;CHECK(svc_apps_management_owner(r)==TINYRT_CONFLICT&&r->reply_length==0);
 r->data[2]=9;r->data[1]=17;CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT&&r->reply_length==0);
 r->data[1]=0;r->data[2]=8;CHECK(svc_apps_management_owner(r)==TINYRT_CONFLICT);
 r->data[0]=2;r->data[2]=0;CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT);
 r->data[0]=1;quarantine_count=16;
 CHECK(svc_apps_management_owner(r)==TINYRT_OK&&r->reply[8]==16&&r->reply[10]==3&&!strcmp((char*)r->reply+11,"broken.00"));
 r->length=9;CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT);
 r->length=0;r->opcode=0x11;CHECK(svc_apps_management_owner(r)==TINYRT_NO_SPACE&&r->reply_length==0);
 r->opcode=0x17;CHECK(svc_apps_management_owner(r)==TINYRT_NO_SPACE&&r->reply_length==0);
 r->opcode=0x18;r->length=10;r->data[0]=0;r->data[1]=0;r->data[2]=0;list_count=0;inventory_generation=0;
 CHECK(svc_apps_management_owner(r)==TINYRT_OK&&r->reply_length==11&&r->reply[8]==0&&r->reply[10]==0);
 list_error=TINYRT_IO_ERROR;CHECK(svc_apps_management_owner(r)==TINYRT_IO_ERROR&&r->reply_length==0);list_error=TINYRT_OK;
 list_count=quarantine_count=1;inventory_generation=9;
}
static void test_device_info_management(void){
 union { uint64_t align; unsigned char bytes[sizeof(svc_apps_request_t)+128]; } r_storage={0}; svc_apps_request_t *r=(void*)r_storage.bytes;r->opcode=0x1e;
 r->opcode=0x1f;
 CHECK(svc_apps_management_owner(r)==TINYRT_OK && r->reply_length==102);
 CHECK(r->reply[2]==TINYRT_CRASH_EVENT && r->reply[3]==22 && svc_apps_get32(r->reply+4)==UINT32_MAX);
 CHECK(!memcmp(r->reply+12,"demo.crash",10) && !memcmp(r->reply+80,"integer divide by zero",22));
 r->opcode=0x1e;
 CHECK(svc_apps_management_owner(r)==TINYRT_OK&&r->reply_length>0&&r->reply_length<=254);
 CHECK(r->reply_length==strlen(device_json)&&!memcmp(r->reply,device_json,r->reply_length));
 CHECK(device_json_calls==1&&device_json_capacity==254);
 r->length=1;CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT&&r->reply_length==0&&device_json_calls==1);
 r->length=0;begin_test_install();
 svc_apps_snapshot_t old_snapshot=*session_fixture_snapshot();
 unsigned old_stopped=stopped,old_queries=result_queries,old_uninstalled=uninstalled;
 uint32_t old_desired=svc_apps_desired(),old_running=svc_apps_worker_session()->session;
 CHECK(svc_apps_management_owner(r)==TINYRT_OK&&r->reply_length>0&&svc_apps_install_phase()==SVC_APPS_INSTALL_RECEIVING);
 device_json_failure=true;
 CHECK(svc_apps_management_owner(r)==TINYRT_NO_MEMORY&&r->reply_length==0&&svc_apps_install_phase()==SVC_APPS_INSTALL_RECEIVING);
 CHECK(device_json_calls==3);device_json_failure=false;
 CHECK(!memcmp(session_fixture_snapshot(),&old_snapshot,sizeof(old_snapshot)));
 CHECK(stopped==old_stopped&&result_queries==old_queries&&uninstalled==old_uninstalled);
 CHECK(svc_apps_desired()==old_desired&&svc_apps_worker_session()->session==old_running);
 CHECK(install_command(CMD_ABORT)==TINYRT_OK);
}
static void test_new_management(void){
 union { uint64_t align; unsigned char bytes[sizeof(svc_apps_request_t)+128]; } r_storage={0}; svc_apps_request_t *r=(void*)r_storage.bytes;r->opcode=0x19;
 CHECK(svc_apps_management_owner(r)==TINYRT_OK&&r->reply_length==92);
 CHECK(r->reply[0]==1&&r->reply[1]==0&&r->reply[2]==1&&svc_apps_get64(r->reply+4)==9);
 CHECK(svc_apps_get32(r->reply+12)==0x4e0000&&svc_apps_get32(r->reply+16)==0x4de000&&svc_apps_get32(r->reply+28)==0x4de000&&svc_apps_get32(r->reply+32)==0x4de000);
 CHECK(svc_apps_get32(r->reply+48)==0x10000&&svc_apps_get32(r->reply+88)==0x4E0000);
 CHECK(svc_apps_get32(r->reply+52)==200000&&svc_apps_get32(r->reply+56)==100000&&svc_apps_get32(r->reply+72)==4000000);
 r->length=1;CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT&&r->reply_length==0);r->length=0;
 begin_test_install();CHECK(svc_apps_management_owner(r)==TINYRT_BUSY&&r->reply_length==0);CHECK(install_command(CMD_ABORT)==TINYRT_OK);
 list_error=TINYRT_IO_ERROR;CHECK(svc_apps_management_owner(r)==TINYRT_IO_ERROR&&r->reply_length==0);list_error=TINYRT_OK;
 r->opcode=0x1a;r->length=70;memset(r->data,0,128);r->data[0]=1;memcpy(r->data+2,"app.00",7);svc_apps_put32(r->data+34,42);
 CHECK(svc_apps_management_owner(r)==TINYRT_OK&&r->reply_length==248&&!strcmp((char*)r->reply+80,"App zero"));
 CHECK(svc_apps_get32(r->reply+144)==77&&svc_apps_get32(r->reply+148)==1&&svc_apps_get32(r->reply+156)==16&&svc_apps_get32(r->reply+164)==44);
 svc_apps_put32(r->data+34,43);CHECK(svc_apps_management_owner(r)==TINYRT_NOT_FOUND&&r->reply_length==0);
 svc_apps_put32(r->data+34,42);query_error=TINYRT_VERIFY_FAILED;CHECK(svc_apps_management_owner(r)==TINYRT_VERIFY_FAILED&&r->reply_length==0);query_error=TINYRT_OK;
 r->length=69;CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT);
}
static void test_install_permissions(void) {
 uint8_t raw[64]={0};
 svc_apps_put32(raw+40,0x301);
 for(unsigned split=0;split<=44;split++){
  svc_apps_install_header_t h={.declared=true,.expected=0x301};
  CHECK(svc_apps_install_header_feed(&h,raw,split));
  CHECK(svc_apps_install_header_feed(&h,raw+split,64-split)&&h.permissions==0x301);
  h=(svc_apps_install_header_t){.declared=true,.expected=1};
  CHECK(!svc_apps_install_header_feed(&h,raw,64));
  h=(svc_apps_install_header_t){0};
  CHECK(svc_apps_install_header_feed(&h,raw,64)&&h.permissions==0x301);
 }
}
static svc_apps_mobile_request_t mobile_request(void) {
 svc_apps_mobile_request_t m;
 CHECK(svc_apps_mobile_request_get(&m)==ESP_OK);
 return m;
}
static void test_remote_prepare_identity(void){
 union { uint64_t align; unsigned char bytes[sizeof(svc_apps_request_t)+128]; } prepare_storage={0}; svc_apps_request_t *prepare=(void*)prepare_storage.bytes;prepare->opcode=0x13;prepare->length=72;
 memcpy(prepare->data,"remote.app",11);svc_apps_put32(prepare->data+32,7);memset(prepare->data+36,0x1a,32);svc_apps_put32(prepare->data+68,1024);
 receive_owned=false;CHECK(svc_apps_install_phase()==SVC_APPS_INSTALL_IDLE);test_now_us=1000000;
 unsigned before_wake=power_wakeups;
 CHECK(svc_apps_management_owner(prepare)==TINYRT_OK&&prepare->reply_length==8);
 CHECK(power_wakeups>before_wake);
 before_wake=power_wakeups;
 CHECK(svc_apps_management_owner(prepare)==TINYRT_BUSY&&power_wakeups==before_wake);
 CHECK(svc_apps_install_phase()==SVC_APPS_INSTALL_IDLE&&mobile_request().state==SVC_APPS_MOBILE_WAITING);
 uint32_t token=svc_apps_get32(prepare->reply+4);union { uint64_t align; unsigned char bytes[sizeof(svc_apps_request_t)+128]; } accept_storage={0}; svc_apps_request_t *accept=(void*)accept_storage.bytes;accept->session=token;accept->x=1;
 CHECK(svc_apps_mobile_respond_owner(accept)==TINYRT_OK);
 CHECK(svc_apps_install_phase()==SVC_APPS_INSTALL_GRANTED&&receive_owned);
 CHECK(svc_apps_management_owner(prepare)==TINYRT_OK&&prepare->reply_length==0);
 prepare->data[0]='x';CHECK(svc_apps_management_owner(prepare)==TINYRT_CONFLICT);prepare->data[0]='r';
 svc_apps_put32(prepare->data+32,8);CHECK(svc_apps_management_owner(prepare)==TINYRT_CONFLICT);svc_apps_put32(prepare->data+32,7);
 prepare->data[36]^=1;CHECK(svc_apps_management_owner(prepare)==TINYRT_CONFLICT);prepare->data[36]^=1;
 svc_apps_put32(prepare->data+68,1025);CHECK(svc_apps_management_owner(prepare)==TINYRT_CONFLICT);svc_apps_put32(prepare->data+68,1024);
 CHECK(svc_apps_install_phase()==SVC_APPS_INSTALL_GRANTED);
 CHECK(svc_apps_management_owner(prepare)==TINYRT_OK);
 CHECK(svc_apps_mobile_respond_owner(accept)==TINYRT_CONFLICT);
 union { uint64_t align; unsigned char bytes[sizeof(svc_apps_request_t)+128]; } status_storage={0}; svc_apps_request_t *status=(void*)status_storage.bytes;status->opcode=0x1d;status->length=4;svc_apps_put32(status->data,token);
 CHECK(svc_apps_management_owner(status)==TINYRT_OK&&status->reply_length==12&&status->reply[3]==SVC_APPS_MOBILE_DONE);
 /* A grant does not authorize deletion, even before START consumed it. */
 union { uint64_t align; unsigned char bytes[sizeof(svc_apps_request_t)+128]; } remove_storage={0}; svc_apps_request_t *remove=(void*)remove_storage.bytes;remove->opcode=0x14;remove->length=68;memcpy(remove->data,prepare->data,68);
 unsigned deletions=uninstalled;CHECK(svc_apps_management_owner(remove)==TINYRT_OK&&remove->reply_length==8);
 CHECK(uninstalled==deletions&&mobile_request().kind==SVC_APPS_MOBILE_DELETE);
 union { uint64_t align; unsigned char bytes[sizeof(svc_apps_request_t)+128]; } cancel_storage={0}; svc_apps_request_t *cancel=(void*)cancel_storage.bytes;cancel->session=svc_apps_get32(remove->reply+4);CHECK(svc_apps_mobile_respond_owner(cancel)==TINYRT_OK);
 CHECK(svc_apps_install_phase()==SVC_APPS_INSTALL_GRANTED&&remote_only);
 /* A premature ABORT discards PREPARE, but permits the exact peer to replay it. */
 CHECK(install_command(CMD_ABORT)==TINYRT_OK);
 union { uint64_t align; uint8_t bytes[sizeof(svc_apps_request_t)+4]; } begin_storage={0};
 svc_apps_request_t *begin=(void*)begin_storage.bytes;begin->kind=CMD_BEGIN;begin->length=4;
 svc_apps_put32(begin->data,1024);
 CHECK(svc_apps_install_command(begin)==TINYRT_INVALID_ARGUMENT);
 CHECK(svc_apps_management_owner(prepare)==TINYRT_OK&&prepare->reply_length==0);
 /* START consumes the exact grant; the transport remains remote-only. */
 CHECK(svc_apps_install_command(begin)==TINYRT_OK);
 CHECK(svc_apps_install_phase()==SVC_APPS_INSTALL_RECEIVING);
 CHECK(!strcmp(begun_app.id.app_id,"remote.app")&&begun_app.id.version==7&&begun_app.package_size==1024);
 CHECK(install_command(CMD_FINISH)==TINYRT_OK&&remote_only&&svc_apps_install_phase()==SVC_APPS_INSTALL_IDLE);
 management_owned=false;CHECK(svc_apps_management_owner(prepare)==TINYRT_OK&&prepare->reply_length==8&&svc_apps_install_phase()==SVC_APPS_INSTALL_IDLE);
 uint32_t second_token=svc_apps_get32(prepare->reply+4);CHECK(second_token!=token);
 uint32_t epoch=svc_apps_disconnect_epoch;svc_apps_disconnect_epoch++;svc_apps_sync_epoch(&epoch);
 CHECK(svc_apps_install_phase()==SVC_APPS_INSTALL_IDLE&&remote_only&&receive_owned);
 prepare->epoch=svc_apps_disconnect_epoch;
 CHECK(svc_apps_management_owner(prepare)==TINYRT_OK&&prepare->reply_length==8&&svc_apps_install_phase()==SVC_APPS_INSTALL_IDLE);
 CHECK(svc_apps_get32(prepare->reply+4)!=second_token);
 cancel->session=svc_apps_get32(prepare->reply+4);CHECK(svc_apps_mobile_respond_owner(cancel)==TINYRT_OK);
 prepare->opcode=0x20;prepare->length=76;svc_apps_put32(prepare->data+72,0x301);
 CHECK(svc_apps_management_owner(prepare)==TINYRT_OK&&prepare->reply_length==8);
 CHECK(mobile_request().permissions_known&&mobile_request().permissions==0x301);
 accept->session=svc_apps_get32(prepare->reply+4);
 CHECK(svc_apps_mobile_respond_owner(accept)==TINYRT_OK&&svc_apps_install_phase()==SVC_APPS_INSTALL_GRANTED);
 svc_apps_put32(prepare->data+72,1);CHECK(svc_apps_management_owner(prepare)==TINYRT_CONFLICT);
 prepare->opcode=0x13;prepare->length=72;CHECK(svc_apps_management_owner(prepare)==TINYRT_CONFLICT);
 /* A BEGIN already queued just before expiry must recheck the grant after dequeue. */
 svc_apps_request_t start={.kind=CMD_BEGIN,.epoch=epoch};
 test_now_us=(1000+15000)*INT64_C(1000)-1;
 CHECK(svc_apps_request_current(&start,&epoch)&&svc_apps_install_phase()==SVC_APPS_INSTALL_GRANTED);
 test_now_us++;
 CHECK(svc_apps_request_current(&start,&epoch)&&svc_apps_install_phase()==SVC_APPS_INSTALL_IDLE&&revocations==1);
 svc_apps_sync_epoch(&epoch);CHECK(revocations==1);
 /* Metadata lookup must not attach an old request to a newly connected peer. */
 management_owned=true;remove->epoch=svc_apps_disconnect_epoch;uint32_t old_token=mobile_request().token;
 list_disconnect_once=true;CHECK(svc_apps_management_owner(remove)==TINYRT_BUSY);
 CHECK(mobile_request().token==old_token&&uninstalled==deletions);
 receive_owned=true;remote_only=false;svc_apps_disconnect_epoch=0;aborted=0;

}
static void test_cover_reply_bounds(void){
 union { uint64_t align; unsigned char bytes[sizeof(svc_apps_request_t)+128]; } r_storage={0}; svc_apps_request_t *r=(void*)r_storage.bytes;r->opcode=0x1c;r->length=74;memcpy(r->data,"app.00",7);svc_apps_put32(r->data+32,42);
 svc_apps_put32(r->data+68,10);svc_apps_put16(r->data+72,206);
 CHECK(svc_apps_management_owner(r)==TINYRT_OK&&r->reply_length==254&&cover_read_count==206&&cover_offset==10);
 CHECK(svc_apps_get16(r->reply)==1&&svc_apps_get32(r->reply+4)==1000&&svc_apps_get32(r->reply+8)==10&&svc_apps_get16(r->reply+12)==206);
 CHECK(r->reply[16]==0xab&&r->reply[47]==0xab&&r->reply[48]==0x5a&&r->reply[253]==0x5a);
 svc_apps_put32(r->data+68,999);CHECK(svc_apps_management_owner(r)==TINYRT_OK&&r->reply_length==49&&svc_apps_get16(r->reply+12)==1);
 svc_apps_put32(r->data+68,1000);CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT&&r->reply_length==0);
 svc_apps_put32(r->data+68,UINT32_MAX);CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT);
 svc_apps_put32(r->data+68,0);svc_apps_put16(r->data+72,0);CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT);
 svc_apps_put16(r->data+72,207);CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT);
 svc_apps_put16(r->data+72,206);r->length=73;CHECK(svc_apps_management_owner(r)==TINYRT_INVALID_ARGUMENT);
 r->length=74;cover_error=TINYRT_VERIFY_FAILED;CHECK(svc_apps_management_owner(r)==TINYRT_VERIFY_FAILED&&r->reply_length==0);cover_error=TINYRT_OK;
}
int main(void){
 svc_apps_lock=svc_apps_queue=(void*)1;svc_apps_manager=(void*)1;svc_apps_work_frame=&scratch_frame;session_fixture_intent(1);session_fixture_running(1,0,TINYRT_PACKAGE_FALLBACK_NONE);svc_apps_viewport_w=svc_apps_viewport_h=466;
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
 test_install_permissions();
 test_remote_prepare_identity();
 test_cover_reply_bounds();
 begin_test_install();session_fixture_catalog(2,NULL);list_error=TINYRT_IO_ERROR;
 CHECK(install_command(CMD_FINISH)==TINYRT_IO_ERROR);
 CHECK(svc_apps_install_phase()==SVC_APPS_INSTALL_IDLE&&session_fixture_snapshot()->count==0&&session_fixture_snapshot()->error==TINYRT_IO_ERROR&&session_fixture_snapshot()->state==SVC_APPS_FAILED);
 begin_test_install();list_error=TINYRT_OK;finish_error=TINYRT_VERIFY_FAILED;
 CHECK(install_command(CMD_FINISH)==TINYRT_VERIFY_FAILED&&session_fixture_snapshot()->state==SVC_APPS_FAILED);
 begin_test_install();finish_error=TINYRT_OK;
 CHECK(install_command(CMD_FINISH)==TINYRT_OK&&session_fixture_snapshot()->state==SVC_APPS_READY&&session_fixture_snapshot()->count==1&&session_fixture_snapshot()->apps[0].app.id.version==42);
 session_fixture_intent(1);session_fixture_running(1,TINYRT_PERMISSION_DRAW|TINYRT_PERMISSION_INPUT|TINYRT_PERMISSION_STORAGE,TINYRT_PACKAGE_FALLBACK_NONE);stopped=published=events=0;
 svc_apps_event_owner(2,0,0,100);CHECK(events==0&&stopped==0&&published==0);
 session_fixture_running(1,svc_apps_worker_session()->permissions,TINYRT_PACKAGE_FALLBACK_DISABLED);
 svc_apps_event_owner(1,10,10,0);CHECK(events==1&&published==1&&session_fixture_snapshot()->fallback_reason==TINYRT_PACKAGE_FALLBACK_DISABLED);
 svc_apps_status_t current_status;
 CHECK(svc_apps_status_get(&current_status)==ESP_OK&&current_status.fallback_reason==TINYRT_PACKAGE_FALLBACK_DISABLED);
 session_fixture_running(1,svc_apps_worker_session()->permissions,TINYRT_PACKAGE_FALLBACK_NONE);
 session_fixture_running(1,0,TINYRT_PACKAGE_FALLBACK_NONE);svc_apps_event_owner(1,10,10,0);CHECK(events==1);
 session_fixture_running(1,TINYRT_PERMISSION_CLOCK,TINYRT_PACKAGE_FALLBACK_NONE);svc_apps_event_owner(2,0,0,200);CHECK(events==2&&published==2);
 skip_frame=true;svc_apps_event_owner(2,0,0,201);CHECK(events==3&&published==2);skip_frame=false;events--;
 session_fixture_intent(2);svc_apps_event_owner(2,0,0,300);CHECK(events==2);
 session_fixture_intent(1);event_error=TINYRT_VERIFY_FAILED;svc_apps_event_owner(2,0,0,400);
 CHECK(events==3&&stopped==1&&published==2&&session_fixture_snapshot()->state==SVC_APPS_FAILED);

 union { uint64_t align; unsigned char bytes[sizeof(svc_apps_request_t)+128]; } request_storage={0}; svc_apps_request_t *request=(void*)request_storage.bytes;request->length=68;memcpy(request->data,"counter",8);request->data[32]=1;
 query_error=TINYRT_NOT_FOUND;session_fixture_intent(1);session_fixture_running(1,0,TINYRT_PACKAGE_FALLBACK_NONE);stopped=0;
 request->opcode=0x12;
 CHECK(svc_apps_management_owner(request)==TINYRT_NOT_FOUND&&result_queries==0);
 query_error=TINYRT_OK;CHECK(svc_apps_management_owner(request)==TINYRT_OK&&request->reply_length==72&&result_queries==1);
 query_error=TINYRT_NOT_FOUND;
 svc_apps_state(SVC_APPS_RUNNING,TINYRT_OK);request->opcode=0x14;
 CHECK(svc_apps_management_owner(request)==TINYRT_NOT_FOUND&&stopped==0&&svc_apps_desired()==1&&session_fixture_snapshot()->state==SVC_APPS_RUNNING);
 request->opcode=0x15;
 CHECK(svc_apps_management_owner(request)==TINYRT_NOT_FOUND&&stopped==0&&svc_apps_desired()==1);
 request->opcode=0x14;query_error=TINYRT_VERIFY_FAILED;
 CHECK(svc_apps_management_owner(request)==TINYRT_OK&&uninstalled==1);
 query_error=TINYRT_IO_ERROR;
 CHECK(svc_apps_management_owner(request)==TINYRT_IO_ERROR&&uninstalled==1);
 request->opcode=0x17;request->length=0;
 CHECK(svc_apps_management_owner(request)==TINYRT_OK&&request->reply_length==73&&request->reply[0]==1);
 CHECK(!memcmp(request->reply+1,"broken",7)&&request->reply[33]==7);
 request->length=1;CHECK(svc_apps_management_owner(request)==TINYRT_INVALID_ARGUMENT);
 request->length=0;list_error=TINYRT_IO_ERROR;
 CHECK(svc_apps_management_owner(request)==TINYRT_IO_ERROR&&request->reply_length==0);
 list_error=TINYRT_OK;request->opcode=0x10;
 CHECK(svc_apps_management_owner(request)==TINYRT_OK&&(request->reply[7]&8));
 request->opcode=0x16;request->length=0;stop_error=TINYRT_IO_ERROR;
 CHECK(svc_apps_management_owner(request)==TINYRT_IO_ERROR&&session_fixture_snapshot()->state==SVC_APPS_FAILED&&session_fixture_snapshot()->error==TINYRT_IO_ERROR);
 stop_error=TINYRT_OK;CHECK(svc_apps_management_owner(request)==TINYRT_OK&&session_fixture_snapshot()->state==SVC_APPS_READY);
 uint32_t seen_epoch=0;request->kind=1;request->epoch=1;
 begin_test_install();svc_apps_disconnect_epoch=1;
 /* Worker waited at epoch0; disconnect and a new request arrived meanwhile. */
 CHECK(svc_apps_request_current(request,&seen_epoch)&&seen_epoch==1&&aborted==1&&svc_apps_install_phase()==SVC_APPS_INSTALL_IDLE);
 CHECK(svc_apps_request_current(request,&seen_epoch)&&aborted==1);
 request->epoch=0;CHECK(!svc_apps_request_current(request,&seen_epoch));
 svc_apps_disconnect_epoch=2;CHECK(!svc_apps_request_current(request,&seen_epoch)&&seen_epoch==2&&aborted==2);
 request->kind=6;CHECK(svc_apps_request_current(request,&seen_epoch));
 printf("SERVICE_TESTS %u checks PASS\n",checks);return 0;
}

tinyrt_status_t tinyrt_manager_stop(tinyrt_manager_t *m){(void)m;stopped++;return stop_error;}
tinyrt_status_t svc_apps_recovery_finish(void){return TINYRT_OK;}
tinyrt_status_t svc_apps_recovery_begin(const tinyrt_package_id_t *id){(void)id;return TINYRT_OK;}
bool svc_apps_recovery_blocked(const tinyrt_package_id_t *id){(void)id;return false;}
void app_frame_clear(void){}
tinyrt_status_t tinyrt_manager_start(tinyrt_manager_t*m,const tinyrt_package_id_t*id,int32_t w,int32_t h,tinyrt_frame_t*f){(void)m;(void)id;(void)w;(void)h;(void)f;return query_error;}
