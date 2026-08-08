#include "bsp_eebadge.h"
#include "app_events.h"
#include "ui.h"
#include "app.h"

void app_main(void)
{
    /* 1. Display stack (QSPI + panel + touch + LVGL; models per board profile). */
    bsp_display_start();

    /* 2. Decoupling layer (UI data queue + esp_event loop). */
    app_events_init();

    /* 3. Build the UI under the LVGL lock. */
    bsp_display_lock(0xFFFFFFFF);
    ui_init();
    bsp_display_unlock();

    /* 4. Bring-up diagnostics over the serial log: one line per hardware block.
       Costs ~4 s of boot time (the WiFi scan and the RTC tick test dominate);
       drop this call once the board is trusted. bsp_touch_monitor() is the deeper
       probe, for when touch itself is suspect -- it waits for a human to tap. */
    bsp_selftest_result_t results[BSP_SELFTEST_MAX_RESULTS];
    bsp_selftest_run(results, BSP_SELFTEST_MAX_RESULTS);

    /* 5. Start business tasks (they talk to the UI via app_events). */
    app_start();
}
