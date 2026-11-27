#include "fake_ota_pairing.h"
#include "svc_assets_internal.h"
#include "svc_apps_receiver.h"
#include "svc_ota_transport.h"
bool enabled,app_owns;
unsigned opens,closes,pairs,usb_opens;
esp_err_t open_error,pair_error,close_error;
ble_ota_security_status_t fake_security;
bool svc_apps_owns_ble(void) {return app_owns;}
bool ble_ota_is_enabled(void) {return enabled;}
bool ble_ota_is_connected(void) {return fake_security.connected;}
esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks)
{
    const ble_ota_sink_t *sink = sinks[0] ? sinks[0] : sinks[1];
    CHECK(sink && sink->begin && sink->write && sink->finish && sink->abort);
    CHECK((sinks[0]==NULL) != (sinks[1]==NULL) && sinks[2]==NULL);
    opens++;if(!open_error)enabled=true;return open_error;
}
esp_err_t ble_ota_stop(void) {closes++;if(!close_error)enabled=false;return close_error;}
esp_err_t ble_ota_pairing_open(uint32_t ms)
{
    CHECK(enabled && !fake_security.bonded && ms==120000);
    pairs++;if(!pair_error)fake_security.pairing_open=true;return pair_error;
}
void ble_ota_security_status_get(ble_ota_security_status_t *out) {*out=fake_security;}
esp_err_t svc_ota_usb_start(void) {usb_opens++;return ESP_OK;}
esp_err_t svc_ota_usb_stop(void) {return ESP_OK;}
