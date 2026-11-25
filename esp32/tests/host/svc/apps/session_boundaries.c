#include "svc_apps_state.h"
#include "app_frame.h"
esp_err_t app_frame_get(uint32_t s,uint32_t after,tinyrt_frame_t*out,uint32_t*seq){(void)s;(void)after;(void)out;(void)seq;return ESP_ERR_NOT_FOUND;}
esp_err_t app_frame_acquire(uint32_t s,uint32_t after,app_frame_lease_t*l){(void)s;(void)after;(void)l;return ESP_ERR_NOT_FOUND;}

void svc_apps_device_reset(void) {}
bool fake_mic_guest_allowed;
void svc_apps_mic_guest_allowed(bool allowed) { fake_mic_guest_allowed=allowed; }

void svc_accessory_guest_session(bool enable) { (void)enable; }

#include "psa/crypto.h"
#include "svc_apps_device.h"
void svc_apps_device_set_font(const app_font_t *font) { (void)font; }
void app_frame_set_font(app_font_t *font) { (void)font; }
tinyrt_status_t tinyrt_manager_font_query(tinyrt_manager_t *m, const tinyrt_package_id_t *id,
    tinyrt_package_font_t *out) { (void)m; (void)id; (void)out; return TINYRT_NOT_FOUND; }
tinyrt_status_t tinyrt_manager_font_read(tinyrt_manager_t *m, const tinyrt_package_id_t *id,
    uint32_t offset, void *out, uint32_t size)
{ (void)m; (void)id; (void)offset; (void)out; (void)size; return TINYRT_NOT_FOUND; }
psa_status_t psa_hash_compute(int alg,const uint8_t *msg,size_t n,uint8_t *hash,size_t cap,size_t *size)
{ (void)alg; (void)msg; (void)n; (void)hash; (void)cap; (void)size; return -1; }
