#include "bsp_magie.h"
#include "app_bridge.h"
#include "ui.h"
#include "app.h"
#include "svc_settings.h"
#include "svc_power.h"
#include "svc_apps.h"
#include "svc_accessory.h"
#include "svc_link.h"
#include "svc_eedb.h"
#include "svc_crashlog.h"
#include "asset_store.h"
#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "main";

void app_main(void)
{
    svc_crashlog_begin();
    /* 在显示初始化前保留本次复位原因，便于区分软件异常与供电复位。 */
    ESP_LOGI(TAG, "reset reason: %d", (int)esp_reset_reason());
    esp_err_t haptic_err = bsp_haptic_init();
    if (haptic_err != ESP_OK && haptic_err != ESP_ERR_NOT_SUPPORTED)
        ESP_LOGW(TAG, "haptic init failed: %s", esp_err_to_name(haptic_err));

    /* 1. 显示栈（QSPI + 面板 + 触摸 + LVGL；具体型号由板型决定）。 */
    lv_display_t *display = bsp_display_start();
    if (display == NULL) {
        ESP_LOGE(TAG, "display init failed, skip");
        return;
    }

    /* 2. 素材目录。必须在 ui_init() 之前：壁纸页 build() 就要按 slot 解图。
       读不到不是错误 —— 出厂时 storage 是空的，页面各自有占位路径。 */
    if (asset_store_init() != ESP_OK) {
        ESP_LOGW(TAG, "no assets in storage; pages fall back to placeholders");
    }

    /* 3. 解耦层（esp_event loop + 快照锁）。 */
    app_bridge_init();
    esp_err_t pm_err = svc_power_management_init();
    if (pm_err != ESP_OK) ESP_LOGW(TAG, "power management unavailable: %s", esp_err_to_name(pm_err));

    /* 4. 服务层：拥有设置项状态。必须在 ui_init() 之前 —— 页面 build() 会
       读这里的值，而它要先从 NVS 恢复并应用到硬件。 */
    svc_init();
    svc_crashlog_save();

    /* 电源策略独立于设置存储，在 UI 与采集任务访问 PMIC 前应用。 */
    esp_err_t power_err = svc_power_init();
    if (power_err != ESP_OK) {
        ESP_LOGW(TAG, "power policy incomplete (%s), battery reporting remains enabled",
                 esp_err_to_name(power_err));
    }

    /* Runtime owns its pthread and shared BLE lifetime before UI is built. */
    bsp_display_lock(0xFFFFFFFF);
    int32_t app_width = lv_display_get_horizontal_resolution(display);
    int32_t app_height = lv_display_get_vertical_resolution(display);
    bsp_display_unlock();
    esp_err_t apps_err = svc_apps_init(app_width, app_height);
    if (apps_err != ESP_OK) ESP_LOGE(TAG, "TinyRT unavailable: %s", esp_err_to_name(apps_err));
    /* pogo 外设的输入只交给子应用，所以排在应用服务之后。 */
#if CONFIG_MAGIE_EEDB
    /* 开发固件：USB 调试桥接管 USB 读取，须在任何 USB OTA 接收之前启动。 */
    esp_err_t eedb_err = svc_eedb_start(app_width, app_height);
    if (eedb_err != ESP_OK) ESP_LOGE(TAG, "EEDB unavailable: %s", esp_err_to_name(eedb_err));
#endif
    esp_err_t usb_input_err = svc_usb_input_init();
    if (usb_input_err != ESP_OK) ESP_LOGW(TAG, "USB input unavailable: %s", esp_err_to_name(usb_input_err));
    esp_err_t link_err = svc_link_start();
    if (link_err != ESP_OK) ESP_LOGW(TAG, "external BLE input unavailable: %s", esp_err_to_name(link_err));
    esp_err_t acc_err = svc_accessory_start();
    if (acc_err != ESP_OK && acc_err != ESP_ERR_NOT_SUPPORTED)
        ESP_LOGW(TAG, "accessory port unavailable: %s", esp_err_to_name(acc_err));

    /* 5. 持显示锁构建 UI。 */
    bsp_display_lock(0xFFFFFFFF);
    ui_init();
    bsp_display_unlock();

    /* 6. 起业务任务（它们通过 app_bridge 和 UI 说话）。 */
    app_start();
}
