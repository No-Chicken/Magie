#include "bsp_eebadge.h"
#include "app_bridge.h"
#include "ui.h"
#include "app.h"
#include "svc_settings.h"
#include "esp_log.h"

static const char *TAG = "main";

void app_main(void)
{
    /* 1. 显示栈（QSPI + 面板 + 触摸 + LVGL；具体型号由板型决定）。 */
    if (bsp_display_start() == NULL) {
        ESP_LOGE(TAG, "display init failed, skipping UI");
        return;
    }

    /* 2. 解耦层（UI 数据队列 + esp_event loop + 快照锁）。 */
    app_bridge_init();

    /* 3. 服务层：拥有设置项状态。必须在 ui_init() 之前 —— 页面 build() 会
       读这里的值，而它要先从 NVS 恢复并应用到硬件。 */
    svc_init();

    /* 4. 持显示锁构建 UI。 */
    bsp_display_lock(0xFFFFFFFF);
    ui_init();
    bsp_display_unlock();

    /* 5. 起业务任务（它们通过 app_bridge 和 UI 说话）。 */
    app_start();
}
