#include "fake_ota_pairing.h"
static svc_ota_state_t current_state(void)
{
    svc_ota_status_t status;CHECK(svc_ota_status_get(&status)==ESP_OK);return status.state;
}
static void reset(void) {
    app_owns=false;close_error=ESP_OK;
    CHECK(svc_ota_disable()==ESP_OK);
    enabled=false;opens=closes=pairs=0;
    open_error=pair_error=close_error=ESP_OK;
    memset(&fake_security,0,sizeof(fake_security));
}
int main(void) {
    reset();
    CHECK(svc_ota_enable()==ESP_OK);
    CHECK(enabled && fake_security.pairing_open && pairs==1 && current_state()==SVC_OTA_STATE_WAITING);
    CHECK(svc_ota_enable()==ESP_OK && pairs==1 && opens==1);
    svc_ota_status_t status;
    fake_security.passkey_visible=true;fake_security.passkey=1234;
    CHECK(svc_ota_status_get(&status)==ESP_OK && status.pairing_open && status.passkey_visible && status.passkey==1234);
    reset();fake_security.bonded=true;
    CHECK(svc_ota_enable()==ESP_OK && enabled && pairs==0);
    reset();app_owns=true;
    CHECK(svc_ota_enable()==ESP_ERR_INVALID_STATE && opens==0 && pairs==0);
    reset();open_error=ESP_FAIL;
    CHECK(svc_ota_enable()==ESP_FAIL && !enabled && pairs==0 && current_state()==SVC_OTA_STATE_FAILED);
    reset();pair_error=ESP_FAIL;
    CHECK(svc_ota_enable()==ESP_FAIL && !enabled && closes==1 && current_state()==SVC_OTA_STATE_FAILED);
    reset();pair_error=close_error=ESP_FAIL;
    CHECK(svc_ota_enable()==ESP_FAIL && enabled && closes==1 && current_state()==SVC_OTA_STATE_FAILED);
    puts("PASS OTA first pairing, existing bond, ownership, idempotence and failure cleanup");
    close_error=ESP_OK;CHECK(svc_ota_disable()==ESP_OK);
    return 0;
}
