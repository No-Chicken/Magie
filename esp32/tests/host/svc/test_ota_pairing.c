#include "fake_ota_pairing.h"
int main(void) {
 CHECK(svc_ota_mark_valid()==ESP_OK);
 CHECK(svc_ota_enable(true)==ESP_OK && enabled && pairs==0 && opens==1);
 CHECK(svc_ota_enable(true)==ESP_OK && pairs==0 && opens==1);
 CHECK(svc_ota_disable()==ESP_OK && !enabled);
 fake_security.bonded=true;
 CHECK(svc_ota_enable(true)==ESP_OK && enabled && pairs==0);
 CHECK(svc_ota_disable()==ESP_OK);
 app_owns=true;CHECK(svc_ota_enable(true)==ESP_ERR_INVALID_STATE);app_owns=false;
 puts("PASS receive pages never silently open pairing");return 0;
}
