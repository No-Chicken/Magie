#include "bsp_eebadge.h"
#include "app_bridge.h"
#include "ui.h"
#include "app.h"
#include "svc_settings.h"
#include "asset_store.h"
#include "esp_log.h"

static const char *TAG = "main";

void app_main(void)
{
    /* 1. 显示栈（QSPI + 面板 + 触摸 + LVGL；具体型号由板型决定）。 */
    if (bsp_display_start() == NULL) {
        ESP_LOGE(TAG, "display init failed, skip");
        return;
    }

    /* 2. 素材目录。放在这里而不是页面里：几个页面都要用（壁纸、GIF），而表只
       有 1 KiB、开机读一次就够，各自去读只会让「flash 上有什么」有好几个版本。
       读不到不是错误 —— 出厂时 storage 是空的，页面各自有占位路径。 */
    static asset_store_t assets;
    if (asset_store_open(&assets) != ESP_OK) {
        ESP_LOGW(TAG, "no assets in storage; pages fall back to placeholders");
    }

    /* 3. 解耦层（UI 数据队列 + esp_event loop + 快照锁）。 */
    app_bridge_init();

    /* 4. 服务层：拥有设置项状态。必须在 ui_init() 之前 —— 页面 build() 会
       读这里的值，而它要先从 NVS 恢复并应用到硬件。 */
    svc_init();

    /* 5. 持显示锁构建 UI。 */
    bsp_display_lock(0xFFFFFFFF);
    ui_init();
    bsp_display_unlock();

    /* 6. 起业务任务（它们通过 app_bridge 和 UI 说话）。 */
    app_start();
}
