#include "fake_settings.h"
#include "nvs_flash.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "bsp_display.h"
#include "bsp_audio.h"
#include "svc_time.h"
#include <string.h>
static void (*timer_callback)(void *);
int lock_depth, commits, open_error, set_error, commit_error;
char stored[16];
bool have_stored, write_then_fail;
int stored_brightness=37, stored_volume=64;
int32_t stored_actions;
bool have_actions;
int32_t stored_transport;
bool have_transport;
int32_t stored_charge_screen;
bool have_charge_screen;
bool have_screen_off;
int32_t stored_screen_off;
int32_t stored_lock_timeout;
bool have_lock_timeout;
int32_t stored_wallpaper_index;
bool have_wallpaper_index;
svc_ota_state_t ota_state;
esp_err_t svc_ota_status_get(svc_ota_status_t *out) { CHECK(lock_depth==0); memset(out,0,sizeof(*out)); out->state=ota_state; return ESP_OK; }
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
void vSemaphoreDelete(SemaphoreHandle_t h) { (void)h; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t h, unsigned timeout) { (void)h; (void)timeout; CHECK(lock_depth==0); lock_depth++; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t h) { (void)h; CHECK(lock_depth==1); lock_depth--; return pdTRUE; }
esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out) { timer_callback=args->callback; *out=(void *)2; return ESP_OK; }
esp_err_t esp_timer_stop(esp_timer_handle_t h) { (void)h; return ESP_OK; }
esp_err_t esp_timer_start_once(esp_timer_handle_t h, uint64_t us) { (void)h; (void)us; return ESP_OK; }
esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_flash_erase(void) { CHECK(false); return ESP_FAIL; }
esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *out)
{
    CHECK(!strcmp(name,"magie")); (void)mode; *out=1; return open_error;
}
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_get_i32(nvs_handle_t h, const char *key, int32_t *out)
{
    (void)h;
    if(!strcmp(key,"brightness")) *out=stored_brightness;
    else if(!strcmp(key,"volume")) *out=stored_volume;
    else if(!strcmp(key,"interactions") && have_actions) *out=stored_actions;
    else if(!strcmp(key,"transport") && have_transport) *out=stored_transport;
    else if(!strcmp(key,"charge_screen") && have_charge_screen) *out=stored_charge_screen;
    else if(!strcmp(key,"screen_off") && have_screen_off) *out=stored_screen_off;
    else if(!strcmp(key,"lock_timeout") && have_lock_timeout) *out=stored_lock_timeout;
    else if(!strcmp(key,"wallpaper_idx") && have_wallpaper_index) *out=stored_wallpaper_index;
    else return ESP_ERR_NOT_FOUND;
    return ESP_OK;
}
esp_err_t nvs_set_i32(nvs_handle_t h, const char *key, int32_t value)
{
    (void)h;
    if(set_error) return set_error;
    if(!strcmp(key,"brightness")) stored_brightness=value;
    else if(!strcmp(key,"volume")) stored_volume=value;
    else if(!strcmp(key,"interactions")) { stored_actions=value; have_actions=true; }
    else if(!strcmp(key,"transport")) { stored_transport=value; have_transport=true; }
    else if(!strcmp(key,"charge_screen")) { stored_charge_screen=value; have_charge_screen=true; }
    else if(!strcmp(key,"screen_off")) { stored_screen_off=value; have_screen_off=true; }
    else if(!strcmp(key,"lock_timeout")) { stored_lock_timeout=value; have_lock_timeout=true; }
    else if(!strcmp(key,"wallpaper_idx")) { stored_wallpaper_index=value; have_wallpaper_index=true; }
    else CHECK(false);
    return ESP_OK;
}
esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *out, size_t *size)
{
    (void)h; CHECK(!strcmp(key,"language"));
    if(!have_stored) return ESP_ERR_NOT_FOUND;
    if(*size < strlen(stored)+1) return ESP_ERR_INVALID_ARG;
    strcpy(out,stored); *size=strlen(stored)+1; return ESP_OK;
}
esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *value)
{
    (void)h; CHECK(!strcmp(key,"language"));
    if(set_error && !write_then_fail) return set_error;
    /* IDF 的 set_string 直接写入；commit 不是可回滚事务的边界。 */
    CHECK(strlen(value)<sizeof(stored)); strcpy(stored,value); have_stored=true;
    return set_error;
}
esp_err_t nvs_commit(nvs_handle_t h)
{
    (void)h; commits++;
    if(commit_error) return commit_error;
    return ESP_OK;
}
esp_err_t bsp_display_lock(unsigned timeout) { (void)timeout; return ESP_OK; }
void bsp_display_unlock(void) {}
esp_err_t brightness_error;
int applied_brightness, boot_confirmations;
esp_err_t bsp_display_brightness_set(int value) { if(!brightness_error) applied_brightness=value; return brightness_error; }
esp_err_t bsp_audio_set_volume(int value) { (void)value; return ESP_OK; }
esp_err_t svc_ota_mark_valid(void) { boot_confirmations++; return ESP_OK; }
esp_err_t svc_time_init(void) { return ESP_OK; }

void fake_settings_fire_timer(void) { if(timer_callback) timer_callback(NULL); }
void fake_settings_reset(void) {
    lock_depth=commits=open_error=set_error=commit_error=0;
    memset(stored,0,sizeof(stored));have_stored=write_then_fail=false;
    stored_brightness=37;stored_volume=64;stored_actions=stored_transport=stored_charge_screen=stored_lock_timeout=0;
    have_actions=have_transport=have_charge_screen=have_lock_timeout=false;
    have_screen_off=false;stored_screen_off=0;
    have_wallpaper_index=false;stored_wallpaper_index=0;
    ota_state=SVC_OTA_STATE_IDLE;brightness_error=ESP_OK;applied_brightness=boot_confirmations=0;timer_callback=NULL;
}
