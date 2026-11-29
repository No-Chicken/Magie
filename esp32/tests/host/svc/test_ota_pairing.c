#include "fake_ota_pairing.h"
#include "svc_transfer_internal.h"
int main(void) {
 CHECK(svc_ota_mark_valid()==ESP_OK);
 CHECK(svc_ota_enable(true)==ESP_OK && enabled && pairs==0 && opens==1);
 uint32_t session=0;
 CHECK(usb_opens==1);
 CHECK(svc_ota_enable(true)==ESP_OK && pairs==0 && opens==1 && usb_opens==1);
 CHECK(svc_transfer_begin(SVC_TRANSFER_USB,BLE_OTA_TARGET_APP,4,&session)==ESP_OK && session);
 CHECK(svc_transfer_write(SVC_TRANSFER_USB,session,0,"good",4)==ESP_OK);
 CHECK(svc_transfer_finish(SVC_TRANSFER_USB,session)==ESP_OK);
 CHECK(pairs==0);
 CHECK(svc_ota_disable()==ESP_OK && !enabled);
 fake_security.bonded=true;
 CHECK(svc_ota_enable(true)==ESP_OK && enabled && pairs==0);
 CHECK(svc_transfer_begin(SVC_TRANSFER_BLE,BLE_OTA_TARGET_APP,4,&session)==ESP_OK && session);
 CHECK(svc_ota_disable()==ESP_OK);
 CHECK(svc_ota_enable(false)==ESP_OK && usb_opens==3);
 CHECK(svc_ota_disable()==ESP_OK);
 app_owns=true;CHECK(svc_ota_enable(true)==ESP_ERR_INVALID_STATE);app_owns=false;
 puts("PASS receive pages never silently open pairing");return 0;
}
