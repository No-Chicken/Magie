/*
 * lv_lib_pm — lightweight LVGL page manager.
 *
 * Each page is a self-contained module described by a lv_lib_pm_page_t. The
 * manager keeps a registry, loads targets with an optional directional
 * transition, and tears down ordinary pages after they leave. One separately
 * selected root may retain its screen without extending the four-field page
 * descriptor.
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 四个字段，此后不再增加。
 *
 * build/destroy 是生命周期，与事件不是一回事，所以保留独立字段。所有需要
 * 投递给当前页的事件共用 on_notify 一个钩子 —— 否则每加一种事件就要改这个
 * 被所有页面共享的结构体。
 *
 * id 的类型是 int 而不是 ui_notify_id_t/app_event_id_t：lv_lib_pm 因此只
 * 依赖 LVGL，保持为可复用的通用页面管理器。语义由调用方约定
 * （本工程见 common/ui_notify.h）。
 */
typedef struct {
    const char *name;                  /*!< unique page name, used by lv_lib_pm_goto()/lv_lib_pm_push() */
    void (*build)(lv_obj_t *screen);   /*!< build widgets onto the given screen */
    void (*destroy)(void);             /*!< optional teardown, may be NULL */
    void (*on_notify)(int id, const void *data); /*!< optional event hook, may be NULL */
} lv_lib_pm_page_t;

typedef struct {
    void (*will_leave)(const char *page_name, void *context);
    void (*did_enter)(const char *page_name, void *context);
} lv_lib_pm_observer_t;

typedef enum {
    LV_LIB_PM_TRANSITION_NONE = 0,
    LV_LIB_PM_TRANSITION_LEFT,
    LV_LIB_PM_TRANSITION_RIGHT,
    LV_LIB_PM_TRANSITION_UP,
    LV_LIB_PM_TRANSITION_DOWN,
} lv_lib_pm_transition_t;

/** Reset the registry. Call once before registering pages. */
void lv_lib_pm_init(void);

/** Observe accepted page lifecycle transitions without extending page types. */
void lv_lib_pm_set_observer(const lv_lib_pm_observer_t *observer,
                            void *context);

/** Register a page. Pointer must stay valid for the app lifetime. */
esp_err_t lv_lib_pm_register(const lv_lib_pm_page_t *page);

/**
 * Retain one registered root screen across navigation. Call after registering
 * the page and before the first page is loaded. This policy is deliberately
 * separate from lv_lib_pm_page_t so that its four-field ABI stays frozen.
 */
esp_err_t lv_lib_pm_set_resident_root(
    const char *name, void (*did_hide)(void));

/**
 * Build and show the page with the given name (animated if a page is shown).
 * Does NOT touch the back stack: use for lateral moves (tabs, startup->main)
 * where "back" should not return to the page you came from. Also clears any
 * existing back stack, since it no longer describes a valid path home.
 */
esp_err_t lv_lib_pm_goto(const char *name);

/** Replace the navigation root and clear the back stack. */
esp_err_t lv_lib_pm_goto_root_ex(
    const char *name, lv_lib_pm_transition_t transition);

/**
 * Push the current page onto the back stack, then show the named page.
 * Use for drilling into a sub-page (e.g. settings -> settings/network).
 */
esp_err_t lv_lib_pm_push(const char *name);

/** Push with an explicit directional transition. */
esp_err_t lv_lib_pm_push_ex(
    const char *name, lv_lib_pm_transition_t transition);

/**
 * Pop the back stack and show the previous page. No-op if the stack is empty.
 */
void lv_lib_pm_pop(void);

/** Pop with an explicit directional transition. */
esp_err_t lv_lib_pm_pop_ex(lv_lib_pm_transition_t transition);

/** True if lv_lib_pm_pop() would navigate somewhere (back stack is non-empty). */
bool lv_lib_pm_can_pop(void);

/** Build and show a page immediately without a slide transition. */
esp_err_t lv_lib_pm_goto_direct(const char *name);

/** Switch to the next / previous registered page (cyclic, animated). */
void lv_lib_pm_next(void);
void lv_lib_pm_prev(void);

/** Name of the currently shown page, or NULL. */
const char *lv_lib_pm_current(void);

/**
 * Deliver a notification to the current page's on_notify hook, if it has one.
 * No-op when no page is shown or the page declines the hook.
 *
 * @param id    caller-defined notification id (see common/ui_notify.h)
 * @param data  optional payload, may be NULL; lifetime is the caller's
 */
void lv_lib_pm_notify(int id, const void *data);

/** True while a previous screen is completing its leave animation. */
bool lv_lib_pm_transition_active(void);

#ifdef __cplusplus
}
#endif
