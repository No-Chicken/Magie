/*
 * lv_lib_pm — lightweight LVGL page manager.
 *
 * Each page is a self-contained module described by a lv_lib_pm_page_t. The
 * manager keeps a registry, builds a fresh screen for the target page on
 * switch, loads it (optionally animated), and tears down the previous page
 * afterwards so only the visible page's widgets stay allocated (RAM-friendly
 * on the MCU).
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;                  /*!< unique page name, used by lv_lib_pm_goto()/lv_lib_pm_push() */
    void (*build)(lv_obj_t *screen);   /*!< build widgets onto the given screen */
    void (*destroy)(void);             /*!< optional teardown, may be NULL */
    void (*on_enter)(void);            /*!< optional: page became active */
    void (*on_leave)(void);            /*!< optional: page is leaving */
    void (*on_lang_changed)(void);     /*!< optional: refresh texts, may be NULL */
} lv_lib_pm_page_t;

/** Reset the registry. Call once before registering pages. */
void lv_lib_pm_init(void);

/** Register a page. Pointer must stay valid for the app lifetime. */
esp_err_t lv_lib_pm_register(const lv_lib_pm_page_t *page);

/**
 * Build and show the page with the given name (animated if a page is shown).
 * Does NOT touch the back stack: use for lateral moves (tabs, startup->main)
 * where "back" should not return to the page you came from. Also clears any
 * existing back stack, since it no longer describes a valid path home.
 */
esp_err_t lv_lib_pm_goto(const char *name);

/**
 * Push the current page onto the back stack, then show the named page.
 * Use for drilling into a sub-page (e.g. settings -> settings/network).
 */
esp_err_t lv_lib_pm_push(const char *name);

/**
 * Pop the back stack and show the previous page. No-op if the stack is empty.
 */
void lv_lib_pm_pop(void);

/** True if lv_lib_pm_pop() would navigate somewhere (back stack is non-empty). */
bool lv_lib_pm_can_pop(void);

/** Build and show a page immediately without a slide transition. */
esp_err_t lv_lib_pm_goto_direct(const char *name);

/** Switch to the next / previous registered page (cyclic, animated). */
void lv_lib_pm_next(void);
void lv_lib_pm_prev(void);

/** Name of the currently shown page, or NULL. */
const char *lv_lib_pm_current(void);

/** True while a previous screen is completing its leave animation. */
bool lv_lib_pm_transition_active(void);

/** Invoke the current page's on_lang_changed hook, if any. */
void lv_lib_pm_notify_lang_changed(void);

#ifdef __cplusplus
}
#endif
