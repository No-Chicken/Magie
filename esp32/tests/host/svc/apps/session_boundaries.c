#include "svc_apps_state.h"
#include "app_frame.h"
#include "svc_apps_text.h"
bool fake_edge_subscription, fake_user_key_available;
bool bsp_button_user_available(void) { return fake_user_key_available; }
bool tinyrt_manager_edge_owned(const tinyrt_manager_t *m) {
    (void)m;
    return fake_edge_subscription;
}
esp_err_t app_frame_get(uint32_t s,uint32_t after,tinyrt_frame_t*out,uint32_t*seq){(void)s;(void)after;(void)out;(void)seq;return ESP_ERR_NOT_FOUND;}
app_frame_lease_t fake_published_frame;
esp_err_t app_frame_acquire(uint32_t session,uint32_t after,app_frame_lease_t *out) {
    if (!fake_published_frame.frame || session!=fake_published_frame.session ||
        after==fake_published_frame.sequence) return ESP_ERR_NOT_FOUND;
    *out=fake_published_frame;
    return ESP_OK;
}
esp_err_t app_frame_release(app_frame_lease_t *lease) {
    if (!fake_published_frame.frame || lease->frame!=fake_published_frame.frame ||
        lease->session!=fake_published_frame.session || lease->sequence!=fake_published_frame.sequence ||
        lease->token!=fake_published_frame.token) return ESP_ERR_INVALID_STATE;
    fake_published_frame=(app_frame_lease_t){0};
    *lease=(app_frame_lease_t){0};
    return ESP_OK;
}

void svc_apps_device_reset(void) {}
bool fake_mic_guest_allowed;
void svc_apps_mic_guest_allowed(bool allowed) { fake_mic_guest_allowed=allowed; }

void svc_accessory_guest_session(bool enable) { (void)enable; }
bool fake_text_enabled;
uint32_t fake_link_session;
void svc_apps_text_session(bool enable) { fake_text_enabled = enable; }
void svc_accessory_begin_text_session(uint32_t session) { svc_apps_text_activate(session); }
void svc_link_set_session(uint32_t token) { fake_link_session = token; }
void svc_link_end_session(uint32_t token) {
    if (!token || token == fake_link_session) fake_link_session = 0;
}
void svc_accessory_clear_prompts(void) {}
void svc_usb_input_session(bool active) { (void)active; }
void svc_usb_input_clear_prompts(void) {}

#include "psa/crypto.h"
#include "svc_apps_device.h"
void svc_apps_device_set_font(const app_font_t *font) { (void)font; }
void svc_apps_device_set_app(const tinyrt_package_id_t *id) { (void)id; }
void app_frame_set_font(app_font_t *font) { (void)font; }
tinyrt_status_t tinyrt_manager_font_query(tinyrt_manager_t *m, const tinyrt_package_id_t *id,
    tinyrt_package_font_t *out) { (void)m; (void)id; (void)out; return TINYRT_NOT_FOUND; }
tinyrt_status_t tinyrt_manager_font_read(tinyrt_manager_t *m, const tinyrt_package_id_t *id,
    uint32_t offset, void *out, uint32_t size)
{ (void)m; (void)id; (void)offset; (void)out; (void)size; return TINYRT_NOT_FOUND; }
psa_status_t psa_hash_compute(int alg,const uint8_t *msg,size_t n,uint8_t *hash,size_t cap,size_t *size)
{ (void)alg; (void)msg; (void)n; (void)hash; (void)cap; (void)size; return -1; }
