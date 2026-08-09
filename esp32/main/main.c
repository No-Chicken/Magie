#include "bsp_eebadge.h"
#include "app_events.h"
#include "ui.h"
#include "app.h"
#include "svc_settings.h"

void app_main(void)
{
    /* 1. Display stack (QSPI + panel + touch + LVGL; models per board profile). */
    bsp_display_start();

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
