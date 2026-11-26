#include "fake_ota.h"
esp_err_t ble_ota_start(const ble_ota_sink_t *const *sinks) {CHECK(sinks[0] || sinks[2]);ble_enabled=true;return ESP_OK;}
esp_err_t ble_ota_stop(void) {if(!stop_error)ble_enabled=false;return stop_error;}
bool ble_ota_is_enabled(void) {return ble_enabled;}
bool ble_ota_is_connected(void) {return ble_connected;}
void ble_ota_security_status_get(ble_ota_security_status_t *out) {memset(out,0,sizeof(*out));out->bonded=true;}
esp_err_t ble_ota_pairing_open(uint32_t ms) {(void)ms;return ESP_OK;}
esp_err_t svc_ota_usb_start(bool firmware) {(void)firmware;return ESP_OK;}
esp_err_t svc_ota_usb_stop(void) {return stop_error;}
