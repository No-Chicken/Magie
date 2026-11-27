#include "fake_ota_pairing.h"
#include "svc_ota_transport.h"
#include "svc_transfer_internal.h"
int main(void) {
 CHECK(svc_ota_mark_valid()==ESP_OK);
 CHECK(svc_ota_enable(true)==ESP_OK && enabled && pairs==0 && opens==1);
 uint32_t session=0;
 CHECK(usb_opens==0);
 CHECK(svc_transfer_begin(SVC_TRANSFER_USB,BLE_OTA_TARGET_APP,4,&session)==ESP_ERR_NOT_SUPPORTED && !session);
 CHECK(svc_ota_session_begin(SVC_TRANSFER_USB,4,&session)==ESP_ERR_NOT_SUPPORTED && !session);
 CHECK(svc_ota_enable(true)==ESP_OK && pairs==0 && opens==1);
 CHECK(svc_ota_disable()==ESP_OK && !enabled);
 fake_security.bonded=true;
 CHECK(svc_ota_enable(true)==ESP_OK && enabled && pairs==0);
 CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,BLE_OTA_TARGET_APP,4,&session)==ESP_OK && session);
 CHECK(svc_ota_disable()==ESP_OK);
 CHECK(svc_ota_enable(false)==ESP_OK && usb_opens==1);
 CHECK(svc_ota_disable()==ESP_OK);
 app_owns=true;CHECK(svc_ota_enable(true)==ESP_ERR_INVALID_STATE);app_owns=false;
 puts("PASS receive pages never silently open pairing");return 0;
}
