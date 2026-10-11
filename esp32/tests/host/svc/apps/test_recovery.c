/* Real recovery implementation; staged NVS writes model commit boundaries. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "svc_apps_recovery.h"
#include "bsp_app_storage.h"
#include "nvs.h"
#include "esp_system.h"
#define CHECK(x) do {checks++;if(!(x)){fprintf(stderr,"recovery:%d %s\n",__LINE__,#x);exit(1);}}while(0)
typedef struct {size_t size;unsigned char data[2048];} blob_t;
static blob_t durable[2],staged[2];
static int checks,commits,fail_commit,fail_open,reset_calls;
static esp_reset_reason_t reset_reason;
static int key_index(const char *k){CHECK(!strcmp(k,"blocked")||!strcmp(k,"pending"));return !strcmp(k,"pending");}
const char *bsp_app_data_partition_label(void){return "app_data";}
esp_reset_reason_t esp_reset_reason(void){return reset_reason;}
void esp_restart(void){reset_calls++;}
esp_err_t nvs_open_from_partition(const char*p,const char*n,int mode,nvs_handle_t*h){
 CHECK(!strcmp(p,"app_data")&&!strcmp(n,"tr_guard")&&mode==NVS_READWRITE);
 if(fail_open)return ESP_FAIL;memcpy(staged,durable,sizeof(staged));*h=1;return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t h,const char*k,void*v,size_t*s){
 CHECK(h==1);blob_t*b=&staged[key_index(k)];
 if(!b->size){*s=0;return ESP_ERR_NVS_NOT_FOUND;}
 if(*s<b->size)return ESP_FAIL;*s=b->size;memcpy(v,b->data,*s);return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h,const char*k,const void*v,size_t s){
 CHECK(h==1&&s<=sizeof(staged[0].data));blob_t*b=&staged[key_index(k)];b->size=s;memcpy(b->data,v,s);return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t h,const char*k){CHECK(h==1);blob_t*b=&staged[key_index(k)];if(!b->size)return ESP_ERR_NVS_NOT_FOUND;b->size=0;return ESP_OK;}
esp_err_t nvs_commit(nvs_handle_t h){CHECK(h==1);if(++commits==fail_commit)return ESP_FAIL;memcpy(durable,staged,sizeof(durable));return ESP_OK;}
void nvs_close(nvs_handle_t h){CHECK(h==1);}
static void fresh(void){memset(durable,0,sizeof(durable));commits=fail_commit=fail_open=reset_calls=0;reset_reason=ESP_RST_POWERON;svc_apps_recovery_cookie[0]=svc_apps_recovery_cookie[1]=0;}
int main(void){
 tinyrt_package_id_t id={0},updated={0};strcpy(id.app_id,"demo.test");id.version=1;id.sha256[0]=7;updated=id;updated.version=2;
 fresh();CHECK(svc_apps_recovery_init()==TINYRT_OK);
 CHECK(!svc_apps_recovery_recovered());
 CHECK(svc_apps_recovery_begin(&id)==TINYRT_OK&&durable[1].size==sizeof(id));
 CHECK(svc_apps_recovery_begin(&updated)==TINYRT_BUSY);
 CHECK(svc_apps_recovery_finish()==TINYRT_OK&&!durable[1].size);
 CHECK(svc_apps_recovery_finish()==TINYRT_OK);
 /* Ordinary power loss is not proof that the app caused a crash. */
 CHECK(svc_apps_recovery_begin(&id)==TINYRT_OK);CHECK(svc_apps_recovery_init()==TINYRT_OK);
 CHECK(!svc_apps_recovery_blocked(&id)&&!durable[1].size);
 CHECK(!svc_apps_recovery_recovered());
 /* Guard recovery performs no NVS IO; boot commits quarantine before clearing svc_apps_recovery_pending. */
 CHECK(svc_apps_recovery_begin(&id)==TINYRT_OK);int before=commits;
 svc_apps_recovery_restart(NULL);CHECK(reset_calls==1&&commits==before);reset_reason=ESP_RST_SW;
 fail_commit=commits+2;CHECK(svc_apps_recovery_init()==TINYRT_IO_ERROR);
 CHECK(!svc_apps_recovery_recovered());
 CHECK(durable[0].size&&durable[1].size);fail_commit=0;
 CHECK(svc_apps_recovery_init()==TINYRT_OK&&!durable[1].size&&svc_apps_recovery_blocked(&id));
 CHECK(svc_apps_recovery_recovered());
 CHECK(svc_apps_recovery_begin(&id)==TINYRT_VERIFY_FAILED);
 CHECK(svc_apps_recovery_begin(&updated)==TINYRT_OK);CHECK(svc_apps_recovery_finish()==TINYRT_OK);
 fail_commit=commits+1;CHECK(svc_apps_recovery_forget(&updated)==TINYRT_IO_ERROR&&svc_apps_recovery_blocked(&id));
 fail_commit=0;CHECK(svc_apps_recovery_forget(&updated)==TINYRT_OK&&!svc_apps_recovery_blocked(&id));
 CHECK(svc_apps_recovery_init()==TINYRT_OK&&!svc_apps_recovery_blocked(&id));
 CHECK(!svc_apps_recovery_recovered());
 for(int reason=ESP_RST_PANIC;reason<=ESP_RST_WDT;reason++){
  fresh();CHECK(svc_apps_recovery_init()==TINYRT_OK);CHECK(svc_apps_recovery_begin(&id)==TINYRT_OK);
  reset_reason=(esp_reset_reason_t)reason;CHECK(svc_apps_recovery_init()==TINYRT_OK&&svc_apps_recovery_blocked(&id));
  CHECK(svc_apps_recovery_recovered());
 }
 fresh();CHECK(svc_apps_recovery_init()==TINYRT_OK);fail_commit=commits+1;
 CHECK(svc_apps_recovery_begin(&id)==TINYRT_IO_ERROR&&!svc_apps_recovery_pending&&!durable[1].size);
 fail_commit=0;CHECK(svc_apps_recovery_begin(&id)==TINYRT_OK);fail_commit=commits+1;
 CHECK(svc_apps_recovery_finish()==TINYRT_IO_ERROR&&svc_apps_recovery_pending&&durable[1].size);
 fail_commit=0;CHECK(svc_apps_recovery_finish()==TINYRT_OK);
 durable[0].size=1;CHECK(svc_apps_recovery_init()==TINYRT_CORRUPT);
 fresh();fail_open=1;CHECK(svc_apps_recovery_init()==TINYRT_IO_ERROR);
 printf("RECOVERY %d checks PASS\n",checks);return 0;
}
