#include "bsp_eebadge.h"
#include "app_bridge.h"
#include "ui.h"
#include "app.h"
#include "svc_settings.h"
#include "esp_log.h"

static const char *TAG = "main";

void app_main(void)
{
    /* 1. Display stack (QSPI + panel + touch + LVGL; models per board profile). */
    if (bsp_display_start() == NULL) {
        ESP_LOGE(TAG, "display init failed, skipping UI");
        return;
    }

    /* 2. Decoupling layer (UI data queue + esp_event loop + snapshot lock). */
    app_bridge_init();

    /* 3. 服务层：拥有设置项状态。必须在 ui_init() 之前 —— 页面 build() 会
       读这里的值，而它要先从 NVS 恢复并应用到硬件。 */
    svc_init();

    /* 4. Build the UI under the LVGL lock. */
    bsp_display_lock(0xFFFFFFFF);
    ui_init();
    bsp_display_unlock();

    /* 5. Start business tasks (they talk to the UI via app_bridge). */
    app_start();
}
