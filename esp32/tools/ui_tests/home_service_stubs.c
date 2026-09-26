/* Home/Panel 保持生产代码，仅替代桌面不存在的素材分区、PMIC、亮度/音量硬件。 */
#include "ui_wallpaper.h"
#include "svc_assets.h"
#include "svc_settings.h"
#include "svc_power.h"
#include "ui_asset_picker.h"

/* Picker 自己的真实 LVGL/素材测试在 asset_picker_tests；本测试专测 Home 路由。 */
static bool picker_active;
bool ui_asset_picker_active(void) { return picker_active; }
void ui_asset_picker_open(asset_kind_t kind, uint16_t index, void (*close_cb)(uint16_t, bool))
{ (void)kind; (void)index; (void)close_cb; picker_active = true; }
void ui_asset_picker_close(void) { picker_active = false; }
void ui_asset_picker_destroy(void) { picker_active = false; }
void ui_asset_picker_assets_changed(void) { }

uint16_t ui_wallpaper_load(void) { return 0; }
uint16_t ui_wallpaper_invalidate(void) { return 0; }
const lv_image_dsc_t *ui_wallpaper_at(uint16_t index) { (void)index; return NULL; }
void ui_wallpaper_prefetch(uint16_t index) { (void)index; }
esp_err_t svc_assets_delete_nth_of_kind(asset_kind_t kind, uint16_t index)
{ (void)kind; (void)index; return ESP_ERR_NOT_FOUND; }
static int brightness=80, volume=50;
int svc_settings_brightness_get(void) { return brightness; }
int svc_settings_volume_get(void) { return volume; }
esp_err_t svc_settings_brightness_set(int percent) { brightness=percent; return ESP_OK; }
esp_err_t svc_settings_volume_set(int percent) { volume=percent; return ESP_OK; }
esp_err_t svc_power_battery_get(svc_battery_t *out)
{
    *out=(svc_battery_t){.percent=-1,.usb_present=true,.stage="USB"};
    return ESP_OK;
}
