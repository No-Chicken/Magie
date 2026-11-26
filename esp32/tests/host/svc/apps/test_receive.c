/* Production receive lifecycle and snapshot, with radio/critical-section doubles. */
#include "svc_apps.h"
#ifdef _MSC_VER
#define __attribute__(value)
#endif
#include "ble_ota.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c); exit(1); } } while (0)
static unsigned checks, opens, closes, pairs, repairs;
static int critical;
void fake_port_critical_enter(void *p) { (void)p; CHECK(!critical); critical=1; }
void fake_port_critical_exit(void *p) { (void)p; CHECK(critical); critical=0; }
static bool enabled, ready=true, bonded;
static esp_err_t open_error, close_error, pair_error, repair_error;
static ble_ota_sink_t fake_sink;
esp_err_t svc_apps_status_get(svc_apps_status_t *out) { CHECK(!critical); memset(out,0,sizeof(*out));out->ready=ready;return ESP_OK; }
const ble_ota_sink_t *svc_apps_sink(void) { return &fake_sink; }
bool ble_ota_is_enabled(void) { CHECK(!critical);return enabled; }
esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks) {
    CHECK(!critical && !enabled);CHECK(sinks[0]==NULL && sinks[1]==NULL && sinks[2]==&fake_sink);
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
static svc_transfer_channel_t channel=SVC_TRANSFER_BLE;
svc_transfer_channel_t svc_transfer_channel(void) {return channel;}
#include "svc_apps_internal.h"
int main(void) {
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
    channel=SVC_TRANSFER_USB;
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
    channel=SVC_TRANSFER_BLE;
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
    bonded=true;before=pairs;CHECK(svc_apps_management_open()==ESP_OK && enabled && !svc_apps_owns_ble());
    CHECK(pairs==before); /* Hall advertises without reopening pairing. */
    CHECK(svc_apps_receive_grant_remote()==ESP_OK && svc_apps_owns_ble() && svc_apps_receive_remote_only());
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
    printf("RECEIVE %u checks PASS\n",checks);return 0;
}

esp_err_t svc_transfer_open(const ble_ota_sink_t **sinks) {return ble_ota_start(sinks);}
esp_err_t svc_transfer_close(void) {return ble_ota_stop();}
void svc_transfer_reset(void) {}
esp_err_t svc_transfer_close_idle(void) {return ESP_OK;}
esp_err_t svc_ota_usb_start(bool firmware) {(void)firmware;return ESP_OK;}
esp_err_t svc_ota_usb_stop(void) {return ESP_OK;}
