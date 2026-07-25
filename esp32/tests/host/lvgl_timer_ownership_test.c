#include <assert.h>
#include <stdio.h>

#include "lv_lib_pm.h"
#include "lvgl.h"

static void build(lv_obj_t *screen) { assert(screen != NULL); }

int main(void)
{
    const pm_page_t page = {
        .name = "timer-owner",
        .build = build,
    };
    fake_lvgl_reset();
    pm_init();
    assert(pm_register(&page) == ESP_OK);
    assert(pm_goto(page.name) == ESP_OK);
    assert(fake_lvgl_timer_handler_calls() == 0U);
    puts("EEBADGE_LVGL_TIMER_OWNERSHIP_OK ui_handler_calls=0");
    return 0;
}
