#include "svc_ota.h"
#ifdef _MSC_VER
#define __attribute__(value)
#endif
#include "ble_ota.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#c); exit(1); } } while (0)
#define ESP_LOGI(...) ((void)0)
#define portMAX_DELAY 0
static bool enabled, app_owns, s_ready=true;
static unsigned opens, closes, pairs;
static esp_err_t open_error, pair_error, close_error, s_err;
static svc_ota_state_t s_state;
static int s_lock;
static uint32_t s_received, s_total;
static int64_t s_started_us;
static ble_ota_sink_t s_sink, asset_sink;
static ble_ota_security_status_t fake_security;
static bool ensure_ready(void) { return s_ready; }
static void state_set(svc_ota_state_t state, esp_err_t err) { s_state=state; s_err=err; }
static void xSemaphoreTake(int lock,int wait) { (void)lock;(void)wait; }
static void xSemaphoreGive(int lock) { (void)lock; }
static esp_err_t svc_apps_management_close(void) { return ESP_OK; }
static bool svc_apps_owns_ble(void) { return app_owns; }
static const ble_ota_sink_t *svc_assets_sink(void) { return &asset_sink; }
bool ble_ota_is_enabled(void) { return enabled; }
bool ble_ota_is_connected(void) { return fake_security.connected; }
esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks) {
    CHECK(sinks[0]==&s_sink && sinks[1]==&asset_sink && sinks[2]==NULL);
    opens++;if(!open_error)enabled=true;return open_error;
}
esp_err_t ble_ota_stop(void) { closes++;if(!close_error)enabled=false;return close_error; }
esp_err_t ble_ota_pairing_open(uint32_t ms) {
    CHECK(enabled && !fake_security.bonded && ms==120000);
    pairs++;if(!pair_error)fake_security.pairing_open=true;return pair_error;
}
void ble_ota_security_status_get(ble_ota_security_status_t *out) { *out=fake_security; }
#include "ota_under_test.h"
static void reset(void) {
    enabled=app_owns=false;s_ready=true;opens=closes=pairs=0;
    open_error=pair_error=close_error=s_err=ESP_OK;s_state=SVC_OTA_STATE_IDLE;
    memset(&fake_security,0,sizeof(fake_security));
}
int main(void) {
    reset();
    CHECK(svc_ota_enable()==ESP_OK);
    CHECK(enabled && fake_security.pairing_open && pairs==1 && s_state==SVC_OTA_STATE_WAITING);
    CHECK(svc_ota_enable()==ESP_OK && pairs==1 && opens==1);
    svc_ota_status_t status;
    fake_security.passkey_visible=true;fake_security.passkey=1234;
    CHECK(svc_ota_status_get(&status)==ESP_OK && status.pairing_open && status.passkey_visible && status.passkey==1234);
    reset();fake_security.bonded=true;
    CHECK(svc_ota_enable()==ESP_OK && enabled && pairs==0);
    reset();app_owns=true;
    CHECK(svc_ota_enable()==ESP_ERR_INVALID_STATE && opens==0 && pairs==0);
    reset();open_error=ESP_FAIL;
    CHECK(svc_ota_enable()==ESP_FAIL && !enabled && pairs==0 && s_state==SVC_OTA_STATE_FAILED);
    reset();pair_error=ESP_FAIL;
    CHECK(svc_ota_enable()==ESP_FAIL && !enabled && closes==1 && s_state==SVC_OTA_STATE_FAILED);
    reset();pair_error=close_error=ESP_FAIL;
    CHECK(svc_ota_enable()==ESP_FAIL && enabled && closes==1 && s_state==SVC_OTA_STATE_FAILED);
    puts("PASS OTA first pairing, existing bond, ownership, idempotence and failure cleanup");
    return 0;
}
