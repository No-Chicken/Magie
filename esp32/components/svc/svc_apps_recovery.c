#include "svc_apps_recovery.h"
#include "bsp_app_storage.h"
#include "nvs.h"
#include "esp_system.h"
#include "esp_attr.h"
#include <string.h>
#define RECOVERY_COOKIE 0x74524331u
typedef struct {uint32_t version,count;tinyrt_package_id_t ids[TINYRT_STORE_MAX_APPS];} blocked_t;
static blocked_t blocked;
static bool initialized,recovered;
bool svc_apps_recovery_pending;
RTC_NOINIT_ATTR volatile uint32_t svc_apps_recovery_cookie[2];
static tinyrt_status_t status(esp_err_t e){return e==ESP_OK?TINYRT_OK:TINYRT_IO_ERROR;}
static esp_err_t open_state(nvs_handle_t *h){
 const char *label=bsp_app_data_partition_label();
 return label?nvs_open_from_partition(label,"tr_guard",NVS_READWRITE,h):ESP_ERR_INVALID_STATE;
}
static bool identity_valid(const tinyrt_package_id_t *id){
 return id&&id->app_id[0]&&memchr(id->app_id,0,sizeof(id->app_id))&&id->version;
}
bool svc_apps_recovery_blocked(const tinyrt_package_id_t *id){
 if(!id)return false;
 for(uint32_t i=0;i<blocked.count;i++)if(!memcmp(id,&blocked.ids[i],sizeof(*id)))return true;
 return false;
}
tinyrt_status_t svc_apps_recovery_init(void){
 initialized=false;svc_apps_recovery_pending=false;recovered=false;memset(&blocked,0,sizeof(blocked));blocked.version=1;
 bool quarantined=false;
 nvs_handle_t h;esp_err_t e=open_state(&h);if(e!=ESP_OK)return status(e);
 size_t size=sizeof(blocked);e=nvs_get_blob(h,"blocked",&blocked,&size);
 if(e==ESP_ERR_NVS_NOT_FOUND){memset(&blocked,0,sizeof(blocked));blocked.version=1;size=sizeof(blocked);e=ESP_OK;}
 if(e!=ESP_OK){nvs_close(h);return status(e);}
 if(size!=sizeof(blocked)||blocked.version!=1||blocked.count>TINYRT_STORE_MAX_APPS){
  nvs_close(h);return TINYRT_CORRUPT;
 }
 for(uint32_t i=0;i<blocked.count;i++)if(!identity_valid(&blocked.ids[i])){nvs_close(h);return TINYRT_CORRUPT;}
 tinyrt_package_id_t previous;size=sizeof(previous);e=nvs_get_blob(h,"pending",&previous,&size);
 if(e==ESP_OK){
  if(size!=sizeof(previous)||!identity_valid(&previous)){nvs_close(h);return TINYRT_CORRUPT;}
  esp_reset_reason_t reason=esp_reset_reason();
  bool watchdog=reason==ESP_RST_PANIC||reason==ESP_RST_INT_WDT||reason==ESP_RST_TASK_WDT||reason==ESP_RST_WDT;
  bool requested=reason==ESP_RST_SW&&svc_apps_recovery_cookie[0]==RECOVERY_COOKIE&&svc_apps_recovery_cookie[1]==~RECOVERY_COOKIE;
  if(watchdog||requested){
   uint32_t slot=0;
   while(slot<blocked.count&&strcmp(blocked.ids[slot].app_id,previous.app_id))slot++;
   if(slot==TINYRT_STORE_MAX_APPS){nvs_close(h);return TINYRT_NO_SPACE;}
   if(slot==blocked.count)blocked.count++;
   blocked.ids[slot]=previous;
   e=nvs_set_blob(h,"blocked",&blocked,sizeof(blocked));
   if(e==ESP_OK)e=nvs_commit(h);
   if(e!=ESP_OK){nvs_close(h);return status(e);}
   quarantined=true;
  }
  /* Quarantine is durable before removing the in-flight marker. */
  e=nvs_erase_key(h,"pending");if(e==ESP_OK)e=nvs_commit(h);
 } else if(e==ESP_ERR_NVS_NOT_FOUND)e=ESP_OK;
 nvs_close(h);
 if(e!=ESP_OK)return status(e);
 svc_apps_recovery_cookie[0]=svc_apps_recovery_cookie[1]=0;
 initialized=true;recovered=quarantined;return TINYRT_OK;
}
bool svc_apps_recovery_recovered(void){return initialized&&recovered;}
tinyrt_status_t svc_apps_recovery_begin(const tinyrt_package_id_t *id){
 if(!initialized||!identity_valid(id))return TINYRT_INVALID_ARGUMENT;
 if(svc_apps_recovery_pending)return TINYRT_BUSY;
 if(svc_apps_recovery_blocked(id))return TINYRT_VERIFY_FAILED;
 nvs_handle_t h;esp_err_t e=open_state(&h);if(e!=ESP_OK)return status(e);
 e=nvs_set_blob(h,"pending",id,sizeof(*id));if(e==ESP_OK)e=nvs_commit(h);nvs_close(h);
 if(e==ESP_OK){svc_apps_recovery_pending=true;svc_apps_recovery_cookie[0]=svc_apps_recovery_cookie[1]=0;}
 return status(e);
}
tinyrt_status_t svc_apps_recovery_finish(void){
 if(!svc_apps_recovery_pending)return TINYRT_OK;
 nvs_handle_t h;esp_err_t e=open_state(&h);if(e!=ESP_OK)return status(e);
 e=nvs_erase_key(h,"pending");
 if(e==ESP_ERR_NVS_NOT_FOUND)e=ESP_OK;
 if(e==ESP_OK)e=nvs_commit(h);
 nvs_close(h);
 if(e==ESP_OK)svc_apps_recovery_pending=false;
 return status(e);
}
tinyrt_status_t svc_apps_recovery_forget(const tinyrt_package_id_t *id){
 if(!initialized||!identity_valid(id))return TINYRT_INVALID_ARGUMENT;
 if(svc_apps_recovery_pending)return TINYRT_BUSY;
 uint32_t slot=0;
 while(slot<blocked.count&&strcmp(blocked.ids[slot].app_id,id->app_id))slot++;
 if(slot==blocked.count)return TINYRT_OK;
 blocked_t next=blocked;
 for(uint32_t i=slot+1;i<next.count;i++)next.ids[i-1]=next.ids[i];
 memset(&next.ids[--next.count],0,sizeof(next.ids[0]));
 nvs_handle_t h;esp_err_t e=open_state(&h);if(e!=ESP_OK)return status(e);
 e=nvs_set_blob(h,"blocked",&next,sizeof(next));
 if(e==ESP_OK)e=nvs_commit(h);
 nvs_close(h);
 if(e==ESP_OK)blocked=next;
 return status(e);
}
void svc_apps_recovery_restart(void *unused){
 (void)unused;
 svc_apps_recovery_cookie[0]=RECOVERY_COOKIE;svc_apps_recovery_cookie[1]=~RECOVERY_COOKIE;
 esp_restart();
}
