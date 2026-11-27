/* Exercise production RPC with a simulated 60-second USB staging erase. */
#include "svc_apps_state.h"
#include "svc_apps_wire.h"
#include "svc_transfer_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if(!(c)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c);exit(1);} } while(0)
static svc_transfer_channel_t channel;
static TickType_t required_wait,observed_wait;
enum { EXECUTE, QUEUED, CLAIMED, RECONNECTED, REJECT } dispatch;
static svc_apps_request_t *pending;
static tinyrt_status_t worker_result;
static const svc_transfer_management_ops_t *management_ops;
void svc_transfer_register_management(const svc_transfer_management_ops_t *ops){management_ops=ops;}
void svc_apps_put32(uint8_t *p,uint32_t value){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(value>>(8*i));}
SemaphoreHandle_t xSemaphoreCreateBinary(void){return (void *)1;}
void vSemaphoreDelete(SemaphoreHandle_t s){(void)s;}
BaseType_t xSemaphoreTake(SemaphoreHandle_t s,TickType_t ticks){(void)s;observed_wait=ticks;return ticks>=required_wait?pdTRUE:pdFALSE;}
BaseType_t xSemaphoreGive(SemaphoreHandle_t s){(void)s;return pdTRUE;}
BaseType_t xQueueSend(QueueHandle_t q,const void *item,TickType_t wait){
    (void)q;(void)wait;
    svc_apps_request_t *r=*(svc_apps_request_t *const *)item;
    if (dispatch==REJECT) return pdFALSE;
    if (dispatch==EXECUTE) {
        if (r->kind==CMD_MGMT) CHECK(svc_apps_management_claim(r));
        r->result=worker_result;svc_apps_release(r);
    } else {
        CHECK(!pending);pending=r;
        if(dispatch==CLAIMED || dispatch==RECONNECTED) CHECK(svc_apps_management_claim(r));
        if(dispatch==RECONNECTED) management_ops->invalidate();
    }
    return pdTRUE;
}
svc_transfer_channel_t svc_transfer_channel(void){return channel;}
bool svc_transfer_usb_owned(void){return false;}
bool svc_apps_owns_ble(void){return true;}
bool svc_apps_receive_remote_only(void){return false;}
esp_err_t svc_apps_management_close(void){return ESP_OK;}
uint16_t svc_transfer_management(svc_transfer_channel_t c,uint8_t op,const uint8_t*d,uint16_t n,uint8_t*r,uint16_t*z){(void)c;(void)op;(void)d;(void)n;(void)r;(void)z;return 0;}
void svc_transfer_disconnected(svc_transfer_channel_t c){(void)c;}
esp_err_t svc_transfer_open(const ble_ota_sink_t *s[BLE_OTA_TARGET_COUNT]){(void)s;return ESP_OK;}
esp_err_t svc_transfer_close(void){return ESP_OK;}
esp_err_t ble_ota_management_configure(const ble_ota_management_t *m){(void)m;return ESP_OK;}
void ble_ota_security_status_get(ble_ota_security_status_t *s){memset(s,0,sizeof(*s));}
esp_err_t ble_ota_pairing_open(uint32_t ms){(void)ms;return ESP_OK;}
esp_err_t ble_ota_pairing_recover(uint32_t ms){(void)ms;return ESP_OK;}
static bool request(uint32_t kind,svc_transfer_channel_t transport,uint32_t work_ms){
    svc_apps_request_t r={0};atomic_init(&r.refs,1);r.kind=kind;r.done=(void *)1;
    channel=transport;required_wait=pdMS_TO_TICKS(work_ms);svc_apps_queue=(void *)2;
    esp_err_t result=svc_apps_rpc(&r);CHECK(atomic_load(&r.refs)==1);return result==ESP_OK;
}
static uint16_t management(uint8_t op) {
    uint8_t reply[4];uint16_t size=sizeof(reply);bool reserve=false;
    return management_ops->request(management_ops->epoch(),op,NULL,0,reply,&size,&reserve);
}
static void test_management_timeout(void) {
    required_wait=pdMS_TO_TICKS(31000);
    const uint8_t mutations[]={0x20,0x14,0x15};
    for(unsigned i=0;i<sizeof(mutations);i++) {
        dispatch=QUEUED;CHECK(management(mutations[i])==TINYRT_BUSY);
        CHECK(pending && !svc_apps_management_claim(pending));
        svc_apps_release(pending);pending=NULL;
    }
    CHECK(management_ops->epoch()==0);
    dispatch=CLAIMED;CHECK(management(0x20)==TINYRT_BUSY);
    CHECK(pending && pending->epoch+1==management_ops->epoch());
    svc_apps_release(pending);pending=NULL;
    dispatch=RECONNECTED;CHECK(management(0x20)==TINYRT_BUSY);
    CHECK(pending && pending->epoch+1==management_ops->epoch());
    svc_apps_release(pending);pending=NULL;
    dispatch=REJECT;CHECK(management(0x20)==TINYRT_BUSY);
    required_wait=0;dispatch=EXECUTE;worker_result=TINYRT_IO_ERROR;
    CHECK(management(0x20)==TINYRT_IO_ERROR && management_ops->epoch()==2);
    worker_result=TINYRT_OK;CHECK(management(0x20)==TINYRT_OK);
}
int main(void){
    CHECK(svc_apps_management_configure()==ESP_OK && management_ops);
    CHECK(request(CMD_BEGIN,SVC_TRANSFER_USB,60000));CHECK(observed_wait==pdMS_TO_TICKS(90000));
    CHECK(!request(CMD_BEGIN,SVC_TRANSFER_USB,91000));
    CHECK(!request(CMD_WRITE,SVC_TRANSFER_USB,40000));CHECK(observed_wait==pdMS_TO_TICKS(30000));
    CHECK(!request(CMD_BEGIN,SVC_TRANSFER_BLE,40000));CHECK(observed_wait==pdMS_TO_TICKS(30000));
    CHECK(request(CMD_FINISH,SVC_TRANSFER_USB,20000));
    test_management_timeout();
    puts("PASS bounded USB preparation and unchanged DATA/BLE RPC budgets");return 0;
}

bool svc_apps_ready(void){return false;}
