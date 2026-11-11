#include "svc_apps_state.h"
#include "app_frame.h"
esp_err_t app_frame_get(uint32_t s,uint32_t after,tinyrt_frame_t*out,uint32_t*seq){(void)s;(void)after;(void)out;(void)seq;return ESP_ERR_NOT_FOUND;}
esp_err_t app_frame_acquire(uint32_t s,uint32_t after,app_frame_lease_t*l){(void)s;(void)after;(void)l;return ESP_ERR_NOT_FOUND;}

void svc_apps_device_reset(void) {}
bool fake_mic_guest_allowed;
void svc_apps_mic_guest_allowed(bool allowed) { fake_mic_guest_allowed=allowed; }

void svc_accessory_guest_session(bool enable) { (void)enable; }
