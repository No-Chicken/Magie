#include "bsp_eebadge.h"
#include "app_events.h"
#include "ui.h"
#include "app.h"
#include "svc_settings.h"
#include "esp_log.h"
#include "nvs_flash.h"

static const char *TAG = "main";

static esp_err_t init_persistence(void)
{
    const esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS init failed: %s; preserving partition",
                 esp_err_to_name(err));
    }
    return err;
}

void app_main(void)
{
    const esp_err_t persistence_status = init_persistence();
    const bool persistence_available = persistence_status == ESP_OK;
    app_set_persistence_available(persistence_available);
    svc_set_persistence_available(persistence_available);

    /* 1. Display stack (QSPI + panel + touch + LVGL; models per board profile). */
    if (bsp_display_start() == NULL) {
        /* 没有 display 就不能建 UI：lv_lib_pm_goto() 最终会走到
           lv_obj_create(NULL)，那在没有默认 display 的情况下不会返回，表现为
           看门狗超时而不是一条错误日志。真正的原因（比如 tear 模式不被面板
           接口支持）已经由 bsp 层打在上面了，这里只负责别把它掩盖掉。
           故意不 return：业务任务不依赖 UI，让串口和自检还能用，方便排查。 */
        ESP_LOGE(TAG, "display init failed, skipping UI");
        app_events_init();
        svc_init();
        app_start();
        return;
    }

    /* 2. Decoupling layer (UI data queue + esp_event loop). */
    app_events_init();

    /* 3. 服务层：拥有设置项状态。必须在 ui_init() 之前 —— 页面 build() 会
       读这里的值，而它要先从 NVS 恢复并应用到硬件。 */
    svc_init();

    /* 4. Build the UI under the LVGL lock. */
    bsp_display_lock(0xFFFFFFFF);
    ui_init();
    bsp_display_unlock();

    /* 5. Start business tasks (they talk to the UI via app_events). */
    app_start();
}
