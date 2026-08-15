#include "ui_page_home_panel.h"

#include "ui_settings_panel.h"

/* Temporary compatibility facade for the unregistered legacy Home page.
 * Task 7 removes this file together with ui_page_home.*. */
lv_obj_t *ui_page_home_panel_create(lv_obj_t *content)
{
    return ui_settings_panel_create(content);
}

void ui_page_home_panel_set_battery(int32_t percent)
{
    ui_settings_panel_set_battery(percent);
}

void ui_page_home_panel_reset(void)
{
    ui_settings_panel_reset();
}
