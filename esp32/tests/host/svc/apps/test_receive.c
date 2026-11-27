/* Production receive lifecycle and snapshot, with radio/critical-section doubles. */
#include "svc_apps.h"
#ifdef _MSC_VER
#define __attribute__(value)
#endif
#include "ble_ota.h"
#include "svc_transfer_internal.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c); exit(1); } } while (0)
static unsigned checks, opens, closes, pairs, repairs;
static int critical;
void fake_port_critical_enter(void *p) { (void)p; CHECK(!critical); critical=1; }
void fake_port_critical_exit(void *p) { (void)p; CHECK(critical); critical=0; }
static bool enabled, ready=true, bonded;
static esp_err_t open_error, close_error, pair_error, repair_error, usb_error;
static bool mutex, task_oom;
static int64_t now_us;
static unsigned task_attempts, epoch;
static void (*pending_cleanup)(void *);
BaseType_t xTaskCreate(void (*f)(void *),const char *name,unsigned stack,void *arg,unsigned priority,void *handle) {
    (void)name;(void)stack;(void)priority;
    CHECK(!critical && !mutex && !pending_cleanup && !arg && !handle);
    task_attempts++;
    if (task_oom) return pdFALSE;
    pending_cleanup=f;return pdPASS;
}
void vTaskDelete(TaskHandle_t task) {CHECK(!task && !critical && !mutex);}
static void run_cleanup(void) {
    CHECK(pending_cleanup!=NULL);
    void (*cleanup)(void *)=pending_cleanup;pending_cleanup=NULL;cleanup(NULL);
}
SemaphoreHandle_t xSemaphoreCreateMutex(void) {return &mutex;}
BaseType_t xSemaphoreTake(SemaphoreHandle_t m,TickType_t t) {(void)t;CHECK(m==&mutex && !mutex);mutex=true;return pdTRUE;}
BaseType_t xSemaphoreGive(SemaphoreHandle_t m) {CHECK(m==&mutex && mutex);mutex=false;return pdTRUE;}
uint32_t esp_random(void) {static uint32_t n;return ++n;}
int64_t esp_timer_get_time(void) {return now_us;}
uint32_t esp_crc32_le(uint32_t c,const uint8_t *p,uint32_t n) {(void)p;(void)n;return c;}
static esp_err_t begin_error;
static esp_err_t begin(void *c,uint32_t n) {(void)c;(void)n;return begin_error;}
static void invalidate_management(void) {epoch++;}
static void sink_abort(void *c) {(void)c;invalidate_management();}
void ble_ota_pause_advertising(bool paused) {(void)paused;}
static ble_ota_sink_t fake_sink={.begin=begin,.abort=sink_abort};
esp_err_t svc_apps_status_get(svc_apps_status_t *out) { CHECK(!critical); memset(out,0,sizeof(*out));out->ready=ready;return ESP_OK; }
const ble_ota_sink_t *svc_apps_sink(void) { return &fake_sink; }
bool ble_ota_is_enabled(void) { CHECK(!critical);return enabled; }
esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks) {
    CHECK(!critical && !enabled);CHECK(sinks[0]==NULL && sinks[1]==NULL && sinks[2] && sinks[2]->begin);
    opens++;if(!open_error)enabled=true;return open_error;
}
esp_err_t ble_ota_stop(void) { CHECK(!critical);closes++;if(!close_error)enabled=false;return close_error; }
esp_err_t ble_ota_pairing_open(uint32_t ms) { CHECK(!critical && enabled && ms==120000);pairs++;return pair_error; }
void ble_ota_security_status_get(ble_ota_security_status_t *out) { CHECK(!critical);memset(out,0,sizeof(*out));out->bonded=bonded; }
esp_err_t ble_ota_pairing_recover(uint32_t ms) {
    CHECK(!critical && enabled && ms==120000);repairs++;
    if(!repair_error)bonded=false;
    return repair_error;
}
#include "svc_apps_internal.h"
static uint32_t current_epoch(void) {return epoch;}
static bool mutates(uint8_t op) {return op==0x20;}
enum { PEER_DISCONNECT, OTHER_DISCONNECT, PAGE_REOPEN } during_management;
static uint16_t management_request(uint32_t captured,uint8_t op,const uint8_t *p,uint16_t n,uint8_t *out,uint16_t *size,bool *reserve) {
    CHECK(captured==epoch);(void)op;(void)p;(void)n;(void)out;*size=0;
    CHECK(!mutex);
    CHECK(svc_transfer_close_idle()==ESP_ERR_INVALID_STATE);
    uint32_t session;
    CHECK(svc_transfer_begin(SVC_TRANSFER_USB,BLE_OTA_TARGET_PACKAGE,4096,&session)==ESP_ERR_INVALID_STATE);
    if(during_management==PAGE_REOPEN) {
        CHECK(svc_apps_receive_close()==ESP_OK && svc_apps_receive_open()==ESP_OK);
    } else {
        svc_transfer_disconnected(SVC_TRANSFER_BLE);
        if(during_management==OTHER_DISCONNECT) CHECK(captured==epoch);
    }
    *reserve=true;return TINYRT_OK;
}
static void test_pending_channel_ownership(void) {
    CHECK(svc_apps_receive_open()==ESP_OK);
    uint8_t reply[8];uint16_t length=sizeof(reply);uint32_t session;
    during_management=OTHER_DISCONNECT;
    CHECK(svc_transfer_management(SVC_TRANSFER_USB,0x20,NULL,0,reply,&length)==TINYRT_OK);
    CHECK(svc_transfer_usb_owned());
    begin_error=ESP_FAIL;
    CHECK(svc_transfer_begin(SVC_TRANSFER_USB,BLE_OTA_TARGET_PACKAGE,4096,&session)==ESP_FAIL);
    CHECK(svc_transfer_usb_owned());
    begin_error=ESP_OK;
    CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,BLE_OTA_TARGET_PACKAGE,4096,&session)==ESP_ERR_INVALID_STATE);
    svc_transfer_disconnected(SVC_TRANSFER_USB);CHECK(!svc_transfer_usb_owned());
    during_management=PAGE_REOPEN;
    CHECK(svc_transfer_management(SVC_TRANSFER_USB,0x20,NULL,0,reply,&length)==TINYRT_BUSY);
    CHECK(!svc_transfer_usb_owned());
    CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,BLE_OTA_TARGET_PACKAGE,4096,&session)==ESP_OK);
    CHECK(svc_apps_receive_close()==ESP_OK);
}
static void test_management_stop_retry(void) {
    for(int enter_hall=0;enter_hall<=1;enter_hall++) {
        CHECK(svc_apps_management_open()==ESP_OK);
        unsigned starts=opens;
        close_error=ESP_ERR_TIMEOUT;
        CHECK(svc_apps_management_close()==ESP_ERR_TIMEOUT && svc_apps_management_owns_ble());
        CHECK(svc_apps_receive_grant_remote()==ESP_ERR_INVALID_STATE);
        CHECK(svc_apps_receive_open()==ESP_ERR_TIMEOUT && !svc_apps_owns_ble());
        CHECK(svc_apps_management_open()==ESP_ERR_TIMEOUT && opens==starts);
        close_error=ESP_OK;
        if(enter_hall) {
            CHECK(svc_apps_management_open()==ESP_OK && svc_apps_management_owns_ble());
            usb_error=ESP_ERR_NO_MEM;
            CHECK(svc_apps_receive_open()==usb_error && enabled && !svc_apps_owns_ble());
            usb_error=ESP_OK;
        }
        CHECK(svc_apps_receive_open()==ESP_OK && opens==starts+1);
        uint32_t session;
        CHECK(svc_transfer_begin(SVC_TRANSFER_USB,BLE_OTA_TARGET_PACKAGE,4096,&session)==ESP_OK);
        CHECK(svc_apps_receive_close()==ESP_OK && svc_apps_management_close()==ESP_OK && !enabled);
    }
}
static void test_expired_cleanup(void) {
    CHECK(svc_apps_management_open()==ESP_OK && svc_apps_receive_grant_remote()==ESP_OK);
    CHECK(svc_apps_receive_open()==ESP_OK && svc_apps_receive_remote_only());
    task_oom=true;
    svc_apps_receive_reap_remote(true);
    svc_apps_receive_status_t status;svc_apps_receive_status_get(&status);
    CHECK(status.state==SVC_APPS_RECEIVE_INTERRUPTED && status.listening);
    CHECK(task_attempts==1 && !pending_cleanup && svc_apps_receive_open()==ESP_ERR_INVALID_STATE);
    task_oom=false;
    svc_apps_receive_reap_remote(false);CHECK(task_attempts==1);
    now_us+=1000000;
    svc_apps_receive_reap_remote(false);CHECK(pending_cleanup);
    CHECK(svc_apps_receive_grant_remote()==ESP_OK);
    run_cleanup();
    svc_apps_receive_status_get(&status);
    CHECK(status.state==SVC_APPS_RECEIVE_WAITING && status.listening);
    now_us+=1000000;
    svc_apps_receive_reap_remote(true);CHECK(pending_cleanup);
    CHECK(svc_apps_receive_close()==ESP_OK && svc_apps_receive_open()==ESP_OK);
    run_cleanup();CHECK(svc_apps_owns_ble() && !svc_apps_receive_remote_only());
    CHECK(svc_apps_receive_close()==ESP_OK && svc_apps_receive_grant_remote()==ESP_OK);
    CHECK(svc_apps_management_close()==ESP_OK && enabled);
    now_us+=1000000;
    svc_apps_receive_reap_remote(true);CHECK(enabled && pending_cleanup);
    close_error=ESP_ERR_TIMEOUT;run_cleanup();CHECK(enabled && svc_apps_owns_ble());
    CHECK(svc_apps_receive_grant_remote()==ESP_ERR_INVALID_STATE);
    close_error=ESP_OK;now_us+=1000000;svc_apps_receive_reap_remote(false);
    run_cleanup();CHECK(!enabled && !svc_apps_owns_ble());
}
int main(void) {
    static const svc_transfer_management_ops_t ops={current_epoch,invalidate_management,mutates,management_request};
    svc_transfer_register_management(&ops);
    svc_apps_receive_status_t status;
    CHECK(svc_apps_receive_status_get(NULL)==ESP_ERR_INVALID_ARG);
    CHECK(!svc_apps_owns_ble());
    ready=false;CHECK(svc_apps_receive_open()==ESP_ERR_INVALID_STATE && opens==0);ready=true;
    enabled=true;CHECK(svc_apps_receive_open()==ESP_ERR_INVALID_STATE && opens==0);enabled=false;
    CHECK(svc_apps_receive_open()==ESP_OK && opens==1 && pairs==0 && svc_apps_owns_ble());
    CHECK(svc_apps_receive_open()==ESP_OK && opens==1);
    CHECK(svc_apps_receive_status_get(&status)==ESP_OK && status.state==SVC_APPS_RECEIVE_WAITING);
    tinyrt_package_id_t app={0};memcpy(app.app_id,"demo.timer",sizeof("demo.timer"));app.version=3;
    svc_apps_receive_begin(&app,4096);svc_apps_receive_written(1024);svc_apps_receive_written(4096);
    svc_apps_receive_status_get(&status);CHECK(status.received==1024 && status.total==4096 && status.app.version==3);
    svc_apps_receive_interrupted();svc_apps_receive_status_get(&status);CHECK(status.state==SVC_APPS_RECEIVE_INTERRUPTED);
    svc_apps_receive_begin(&app,4096);svc_apps_receive_written(4096);svc_apps_receive_verifying();
    svc_apps_receive_result(TINYRT_VERIFY_FAILED);svc_apps_receive_interrupted();
    svc_apps_receive_status_get(&status);CHECK(status.state==SVC_APPS_RECEIVE_FAILED && status.error==TINYRT_VERIFY_FAILED);
    svc_apps_receive_begin(&app,4096);svc_apps_receive_written(4096);svc_apps_receive_verifying();svc_apps_receive_result(TINYRT_OK);
    svc_apps_receive_interrupted();svc_apps_receive_status_get(&status);CHECK(status.state==SVC_APPS_RECEIVE_SUCCESS && status.received==status.total);
    CHECK(!status.queried);tinyrt_package_id_t other=app;other.version++;
    svc_apps_receive_queried(&other);svc_apps_receive_status_get(&status);CHECK(!status.queried);
    svc_apps_receive_queried(&app);svc_apps_receive_status_get(&status);CHECK(status.queried);
    tinyrt_app_info_t confirmation={.id=app,.package_size=4096};
    CHECK(svc_apps_receive_confirm(&confirmation)==ESP_ERR_INVALID_STATE);
    uint32_t session;CHECK(svc_transfer_begin(SVC_TRANSFER_USB,BLE_OTA_TARGET_PACKAGE,4096,&session)==ESP_OK);
    svc_apps_receive_begin(&app,4096);svc_apps_receive_written(4096);svc_apps_receive_result(TINYRT_OK);
    svc_apps_receive_queried(&app);svc_apps_receive_status_get(&status);
    CHECK(status.queried && !status.acknowledged);
    confirmation.id.version++;
    CHECK(svc_apps_receive_confirm(&confirmation)==ESP_ERR_INVALID_STATE);
    confirmation.id=app;confirmation.package_size--;
    CHECK(svc_apps_receive_confirm(&confirmation)==ESP_ERR_INVALID_STATE);
    confirmation.package_size=4096;
    CHECK(svc_apps_receive_confirm(&confirmation)==ESP_OK);
    svc_apps_receive_status_get(&status);CHECK(status.acknowledged);
    close_error=ESP_FAIL;CHECK(svc_apps_receive_close()==ESP_FAIL && svc_apps_owns_ble());
    close_error=0;CHECK(svc_apps_receive_close()==ESP_OK && !svc_apps_owns_ble() && !enabled);
    unsigned before=closes;CHECK(svc_apps_receive_close()==ESP_OK && closes==before);
    bonded=true;CHECK(svc_apps_receive_open()==ESP_OK && pairs==0);svc_apps_receive_status_get(&status);
    CHECK(status.state==SVC_APPS_RECEIVE_WAITING && status.total==0 && status.app.app_id[0]==0);
    CHECK(svc_apps_receive_close()==ESP_OK);
    open_error=ESP_FAIL;CHECK(svc_apps_receive_open()==ESP_FAIL && !svc_apps_owns_ble());open_error=0;
    bonded=false;open_error=ESP_FAIL;close_error=ESP_FAIL;
    CHECK(svc_apps_receive_open()==ESP_FAIL && svc_apps_owns_ble());
    close_error=0;CHECK(svc_apps_receive_close()==ESP_OK && !enabled && !svc_apps_receive_remote_only());
    pair_error=0;open_error=0;
    const esp_err_t start_failures[]={ESP_ERR_NO_MEM,ESP_ERR_INVALID_STATE};
    for(unsigned i=0;i<sizeof(start_failures)/sizeof(start_failures[0]);i++) {
        /* Failed startup cleanup, or a previous asynchronous stop, still owns the port
         * even though no advertising/connection is enabled. */
        CHECK(!enabled && !svc_apps_owns_ble());
        open_error=start_failures[i];close_error=ESP_ERR_TIMEOUT;before=closes;
        CHECK(svc_apps_receive_open()==open_error && svc_apps_owns_ble());
        CHECK(closes==before+1 && !enabled);
        CHECK(svc_apps_receive_status_get(&status)==ESP_OK && status.listening &&
              status.state==SVC_APPS_RECEIVE_FAILED);
        CHECK(svc_apps_receive_open()==ESP_ERR_INVALID_STATE && !enabled);
        CHECK(svc_apps_receive_close()==ESP_ERR_TIMEOUT && svc_apps_owns_ble());
        close_error=0;
        CHECK(svc_apps_receive_close()==ESP_OK && !svc_apps_owns_ble());
        CHECK(closes==before+3);
        open_error=0;
        CHECK(svc_apps_receive_open()==ESP_OK && svc_apps_owns_ble());
        CHECK(svc_apps_receive_close()==ESP_OK && !svc_apps_owns_ble() && !enabled);
    }
    puts("PASS disabled radio retains failed startup/pending-stop cleanup until close succeeds");
    bonded=false;CHECK(svc_apps_management_open()==ESP_ERR_INVALID_STATE && !enabled);
    bonded=true;open_error=ESP_ERR_NO_MEM;before=opens;
    CHECK(svc_apps_management_open()==ESP_ERR_NO_MEM && !enabled);
    CHECK(svc_apps_management_close()==ESP_OK);
    open_error=ESP_OK;
    CHECK(svc_apps_management_open()==ESP_OK && enabled && opens==before+2);
    CHECK(svc_apps_management_close()==ESP_OK);
    before=pairs;CHECK(svc_apps_management_open()==ESP_OK && enabled && !svc_apps_owns_ble());
    CHECK(pairs==before); /* Hall advertises without reopening pairing. */
    CHECK(svc_apps_receive_grant_remote()==ESP_OK && svc_apps_owns_ble() && svc_apps_receive_remote_only());
    uint8_t reply[8];uint16_t size=sizeof(reply);
    CHECK(svc_transfer_management(SVC_TRANSFER_BLE,0x20,NULL,0,reply,&size)==TINYRT_BUSY && !size);
    CHECK(svc_transfer_begin(SVC_TRANSFER_USB,BLE_OTA_TARGET_PACKAGE,4096,&session)==ESP_OK);
    svc_apps_receive_begin(&app,4096);CHECK(svc_apps_receive_remote_only());
    svc_apps_receive_verifying();CHECK(svc_apps_receive_remote_only());
    svc_apps_receive_result(TINYRT_OK);CHECK(svc_apps_receive_remote_only());
    svc_apps_receive_interrupted();CHECK(svc_apps_receive_remote_only());
    CHECK(svc_apps_receive_close()==ESP_OK && enabled && !svc_apps_owns_ble() && !svc_apps_receive_remote_only());
    CHECK(svc_apps_receive_grant_remote()==ESP_OK && svc_apps_receive_remote_only());
    CHECK(svc_apps_management_close()==ESP_OK && enabled && svc_apps_owns_ble());
    CHECK(!svc_apps_management_owns_ble()); /* Page transition hands radio to receive page. */
    CHECK(svc_apps_receive_close()==ESP_OK && !enabled && !svc_apps_receive_remote_only());
    CHECK(svc_apps_management_open()==ESP_OK);
    close_error=ESP_FAIL;CHECK(svc_apps_management_close()==ESP_FAIL && svc_apps_management_owns_ble());
    close_error=0;CHECK(svc_apps_management_close()==ESP_OK && !enabled && !svc_apps_management_owns_ble());
    test_expired_cleanup();
    test_pending_channel_ownership();
    test_management_stop_retry();
    printf("RECEIVE %u checks PASS\n",checks);return 0;
}

esp_err_t svc_ota_usb_start(void) {return usb_error;}
esp_err_t svc_ota_usb_stop(void) {return ESP_OK;}
