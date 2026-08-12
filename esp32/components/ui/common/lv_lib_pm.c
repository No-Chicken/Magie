#include <string.h>
#include "lv_lib_pm.h"
#include "esp_log.h"

#define LV_LIB_PM_MAX_PAGES 24
#define LV_LIB_PM_MAX_STACK 8
#define LV_LIB_PM_ANIM_MS   250

static const char *TAG = "lv_lib_pm";

static const lv_lib_pm_page_t *s_pages[LV_LIB_PM_MAX_PAGES];
static int   s_count = 0;
static int   s_current = -1;
static int   s_stack[LV_LIB_PM_MAX_STACK];
static int   s_stack_top = 0;
static lv_timer_t *s_destroy_timer = NULL;
static const lv_lib_pm_page_t *s_pending_destroy_page = NULL;
static const lv_lib_pm_observer_t *s_observer = NULL;
static void *s_observer_context = NULL;
static int s_resident_index = -1;
static lv_obj_t *s_resident_screen = NULL;
static void (*s_resident_did_hide)(void) = NULL;
static bool s_resident_hide_owed = false;

static int find_index(const char *name);

void lv_lib_pm_init(void)
{
    s_count = 0;
    s_current = -1;
    s_stack_top = 0;
    s_destroy_timer = NULL;
    s_pending_destroy_page = NULL;
    s_observer = NULL;
    s_observer_context = NULL;
    s_resident_index = -1;
    s_resident_screen = NULL;
    s_resident_did_hide = NULL;
    s_resident_hide_owed = false;
}

void lv_lib_pm_set_observer(const lv_lib_pm_observer_t *observer,
                            void *context)
{
    s_observer = observer;
    s_observer_context = observer != NULL ? context : NULL;
}

esp_err_t lv_lib_pm_register(const lv_lib_pm_page_t *page)
{
    if (!page || !page->name || !page->build) {
        return ESP_ERR_INVALID_ARG;
    }
    if (find_index(page->name) >= 0) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_count >= LV_LIB_PM_MAX_PAGES) {
        ESP_LOGE(TAG, "registry full (%d)", LV_LIB_PM_MAX_PAGES);
        return ESP_ERR_NO_MEM;
    }
    s_pages[s_count++] = page;
    return ESP_OK;
}

static int find_index(const char *name)
{
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_pages[i]->name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static void run_destroy(const lv_lib_pm_page_t *page)
{
    if (page != NULL && page->destroy != NULL) {
        page->destroy();
    }
}

esp_err_t lv_lib_pm_set_resident_root(
    const char *name, void (*did_hide)(void))
{
    if (name == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const int index = find_index(name);
    if (index < 0) {
        return ESP_ERR_NOT_FOUND;
    }
    if (s_current >= 0 ||
        (s_resident_index >= 0 && s_resident_index != index)) {
        return ESP_ERR_INVALID_STATE;
    }
    s_resident_index = index;
    s_resident_did_hide = did_hide;
    return ESP_OK;
}

static void settle_resident_hide(void)
{
    if (!s_resident_hide_owed) {
        return;
    }
    s_resident_hide_owed = false;
    if (s_resident_did_hide != NULL) {
        s_resident_did_hide();
    }
}

static void settle_resident_hide_if_not_displayed(void)
{
    if (!s_resident_hide_owed || s_resident_screen == NULL ||
        s_resident_screen == lv_screen_active() ||
        s_resident_screen == lv_display_get_screen_loading(NULL) ||
        s_resident_screen == lv_display_get_screen_prev(NULL)) {
        return;
    }
    settle_resident_hide();
}

static void resident_screen_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_SCREEN_UNLOADED) {
        settle_resident_hide();
    }
}

/* Complete any destroy owed by a previous animated navigation before a new
   page is built. This preserves A -> B -> A pointer ownership when the second
   navigation arrives before the first transition timer fires. */
static void flush_pending_destroy(void)
{
    if (s_destroy_timer == NULL) {
        return;
    }
    const lv_lib_pm_page_t *page = s_pending_destroy_page;
    lv_timer_del(s_destroy_timer);
    s_destroy_timer = NULL;
    s_pending_destroy_page = NULL;
    run_destroy(page);
}

static void destroy_prev_cb(lv_timer_t *t)
{
    const lv_lib_pm_page_t *page = s_pending_destroy_page;
    /* A rapid Home -> A -> B can make LVGL supersede the first animation
     * without emitting SCREEN_UNLOADED for retained Home. Settle the deferred
     * resident resources while transition_active() is still true, preserving
     * the global surface handoff fence for the entering management page. */
    settle_resident_hide_if_not_displayed();
    s_destroy_timer = NULL;
    s_pending_destroy_page = NULL;
    lv_timer_del(t);
    run_destroy(page);
}

static lv_screen_load_anim_t screen_animation(
    lv_lib_pm_transition_t transition)
{
    switch (transition) {
        case LV_LIB_PM_TRANSITION_LEFT:
            return LV_SCR_LOAD_ANIM_MOVE_LEFT;
        case LV_LIB_PM_TRANSITION_RIGHT:
            return LV_SCR_LOAD_ANIM_MOVE_RIGHT;
        case LV_LIB_PM_TRANSITION_UP:
            return LV_SCR_LOAD_ANIM_MOVE_TOP;
        case LV_LIB_PM_TRANSITION_DOWN:
            return LV_SCR_LOAD_ANIM_MOVE_BOTTOM;
        case LV_LIB_PM_TRANSITION_NONE:
        default:
            return LV_SCR_LOAD_ANIM_NONE;
    }
}

static esp_err_t load_index(
    int index, lv_lib_pm_transition_t transition)
{
    if (index < 0 || index >= s_count) {
        return ESP_ERR_NOT_FOUND;
    }
    if (index == s_current) {
        return ESP_OK;
    }

    const lv_lib_pm_page_t *prev = (s_current >= 0) ? s_pages[s_current] : NULL;
    const bool animated =
        transition != LV_LIB_PM_TRANSITION_NONE && prev != NULL;
    lv_timer_t *transition_timer = NULL;
    if (animated) {
        /* Allocate the completion responsibility before accepting the
         * navigation. A failed allocation must leave the old transition,
         * observer state, current page and stack untouched. */
        transition_timer = lv_timer_create(
            destroy_prev_cb, LV_LIB_PM_ANIM_MS + 20, NULL);
        if (transition_timer == NULL) {
            return ESP_ERR_NO_MEM;
        }
        lv_timer_set_repeat_count(transition_timer, 1);
    }

    const bool target_is_resident = index == s_resident_index;
    lv_obj_t *screen = target_is_resident ? s_resident_screen : NULL;
    if (screen != NULL && !lv_obj_is_valid(screen)) {
        screen = NULL;
        s_resident_screen = NULL;
    }
    const bool screen_needs_build = screen == NULL;
    if (screen_needs_build) {
        screen = lv_obj_create(NULL);
        if (screen == NULL) {
            if (transition_timer != NULL) {
                lv_timer_del(transition_timer);
            }
            return ESP_ERR_NO_MEM;
        }
    }

    /* Static page controllers from a rapid A -> B -> A navigation must be
     * destroyed before the replacement A build writes their pointers. */
    flush_pending_destroy();
    if (screen_needs_build) {
        s_pages[index]->build(screen);
        if (target_is_resident) {
            s_resident_screen = screen;
            lv_obj_add_event_cb(
                screen, resident_screen_event_cb,
                LV_EVENT_SCREEN_UNLOADED, NULL);
        }
    }

    lv_obj_t *loading_screen = lv_display_get_screen_loading(NULL);
    if (loading_screen != NULL &&
        lv_screen_active() == screen && loading_screen != screen) {
        lv_anim_refr_now();
        loading_screen = lv_display_get_screen_loading(NULL);
    }
    if (loading_screen != NULL &&
        loading_screen != screen &&
        lv_screen_active() != loading_screen) {
        lv_anim_refr_now();
        loading_screen = lv_display_get_screen_loading(NULL);
    }
    /* The logical current page can still be LVGL's queued loading screen.
     * Capture that object for immediate-load cleanup instead of accidentally
     * deleting a retained active root that belongs to the prior transition. */
    lv_obj_t *previous_screen = loading_screen != NULL
        ? loading_screen : lv_screen_active();
    const bool previous_is_resident = s_current == s_resident_index;
    if (target_is_resident) {
        /* Returning before the outgoing animation settles means Home was
         * never actually hidden, so no retained resources are released. */
        s_resident_hide_owed = false;
    } else if (previous_is_resident) {
        s_resident_hide_owed = true;
    }
    if (prev != NULL && s_observer != NULL &&
        s_observer->will_leave != NULL) {
        s_observer->will_leave(prev->name, s_observer_context);
    }

    if (animated) {
        s_destroy_timer = transition_timer;
        s_pending_destroy_page = previous_is_resident ? NULL : prev;
        lv_screen_load_anim(
            screen, screen_animation(transition),
            LV_LIB_PM_ANIM_MS, 0, !previous_is_resident);
    } else {
        lv_screen_load(screen);
        if (previous_is_resident && !target_is_resident) {
            settle_resident_hide();
        }
        if (!previous_is_resident) {
            run_destroy(prev);
        }
        if (prev != NULL && !previous_is_resident &&
            previous_screen != NULL && previous_screen != screen) {
            lv_obj_delete(previous_screen);
        }
    }
    settle_resident_hide_if_not_displayed();

    s_current = index;
    if (s_observer != NULL && s_observer->did_enter != NULL) {
        s_observer->did_enter(
            s_pages[index]->name, s_observer_context);
    }
    return ESP_OK;
}

esp_err_t lv_lib_pm_goto(const char *name)
{
    return lv_lib_pm_goto_root_ex(
        name, s_current >= 0 ? LV_LIB_PM_TRANSITION_LEFT
                             : LV_LIB_PM_TRANSITION_NONE);
}

esp_err_t lv_lib_pm_goto_root_ex(
    const char *name, lv_lib_pm_transition_t transition)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    const esp_err_t result = load_index(idx, transition);
    if (result == ESP_OK) {
        s_stack_top = 0;
    }
    return result;
}

esp_err_t lv_lib_pm_push(const char *name)
{
    return lv_lib_pm_push_ex(name, LV_LIB_PM_TRANSITION_LEFT);
}

esp_err_t lv_lib_pm_push_ex(
    const char *name, lv_lib_pm_transition_t transition)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    if (idx == s_current) {
        return ESP_OK;
    }
    int previous_stack[LV_LIB_PM_MAX_STACK];
    const int previous_stack_top = s_stack_top;
    memcpy(previous_stack, s_stack, sizeof(previous_stack));
    if (s_current >= 0) {
        if (s_stack_top >= LV_LIB_PM_MAX_STACK) {
            memmove(
                &s_stack[0], &s_stack[1],
                (LV_LIB_PM_MAX_STACK - 1) * sizeof(s_stack[0]));
            s_stack_top = LV_LIB_PM_MAX_STACK - 1;
        }
        s_stack[s_stack_top++] = s_current;
    }
    const esp_err_t result = load_index(idx, transition);
    if (result != ESP_OK) {
        memcpy(s_stack, previous_stack, sizeof(s_stack));
        s_stack_top = previous_stack_top;
    }
    return result;
}

void lv_lib_pm_pop(void)
{
    (void)lv_lib_pm_pop_ex(LV_LIB_PM_TRANSITION_RIGHT);
}

esp_err_t lv_lib_pm_pop_ex(lv_lib_pm_transition_t transition)
{
    if (s_stack_top == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    const int idx = s_stack[--s_stack_top];
    const esp_err_t result = load_index(idx, transition);
    if (result != ESP_OK) {
        s_stack[s_stack_top++] = idx;
    }
    return result;
}

bool lv_lib_pm_can_pop(void)
{
    return s_stack_top > 0;
}

esp_err_t lv_lib_pm_goto_direct(const char *name)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    const esp_err_t result = load_index(
        idx, LV_LIB_PM_TRANSITION_NONE);
    if (result == ESP_OK) {
        s_stack_top = 0;
    }
    return result;
}

void lv_lib_pm_next(void)
{
    if (s_count == 0) return;
    if (load_index((s_current + 1) % s_count,
                   LV_LIB_PM_TRANSITION_LEFT) == ESP_OK) {
        s_stack_top = 0;
    }
}

void lv_lib_pm_prev(void)
{
    if (s_count == 0) return;
    if (load_index((s_current - 1 + s_count) % s_count,
                   LV_LIB_PM_TRANSITION_RIGHT) == ESP_OK) {
        s_stack_top = 0;
    }
}

const char *lv_lib_pm_current(void)
{
    return (s_current >= 0) ? s_pages[s_current]->name : NULL;
}

bool lv_lib_pm_transition_active(void)
{
    /* The PM completion timer and LVGL's screen animation timer can become
     * ready in either order. Keep shell/app warm-up input fenced until the
     * retained Home screen has actually left the display pipeline and its
     * resident resources have completed their handoff. */
    return s_destroy_timer != NULL || s_resident_hide_owed;
}

void lv_lib_pm_notify(int id, const void *data)
{
    if (s_current >= 0 && s_pages[s_current]->on_notify) {
        s_pages[s_current]->on_notify(id, data);
    }
}
