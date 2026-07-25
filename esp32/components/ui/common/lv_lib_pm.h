/*
 * lv_lib_pm — lightweight LVGL page manager.
 *
 * Each page is a self-contained module described by a pm_page_t. The manager
 * keeps a registry, builds a fresh screen for the target page on switch, loads
 * it (optionally animated), and tears down the previous page afterwards so only
 * the visible page's widgets stay allocated (RAM-friendly on the MCU).
 */
#pragma once

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;                  /*!< unique page name, used by pm_goto() */
    void (*build)(lv_obj_t *screen);   /*!< build widgets onto the given screen */
    void (*destroy)(void);             /*!< optional teardown, may be NULL */
    void (*on_enter)(void);            /*!< optional: page became active */
    void (*on_leave)(void);            /*!< optional: page is leaving */
    void (*on_lang_changed)(void);     /*!< optional: refresh texts, may be NULL */
} pm_page_t;

/** Reset the registry. Call once before registering pages. */
void pm_init(void);

/** Register a page. Pointer must stay valid for the app lifetime. */
esp_err_t pm_register(const pm_page_t *page);

/** Build and show the page with the given name (animated if a page is shown). */
esp_err_t pm_goto(const char *name);

/** Build and show a page immediately without a slide transition. */
esp_err_t pm_goto_direct(const char *name);

/** Switch to the next / previous registered page (cyclic, animated). */
void pm_next(void);
void pm_prev(void);

/** Name of the currently shown page, or NULL. */
const char *pm_current(void);

/** True while a previous screen is completing its leave animation. */
bool pm_transition_active(void);

/** Invoke the current page's on_lang_changed hook, if any. */
void pm_notify_lang_changed(void);

#ifdef __cplusplus
}
#endif
