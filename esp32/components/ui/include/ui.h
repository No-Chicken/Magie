#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the UI: i18n, page manager, pages, the data-polling
 *        lv_timer and the language-change event handler; then show the startup
 *        page. Call with the LVGL lock held.
 */
void ui_init(void);

#ifdef __cplusplus
}
#endif
