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
    s_destroy_timer = NULL;
    s_pending_destroy_page = NULL;
    lv_timer_del(t);
    run_destroy(page);
}

static esp_err_t load_index(int index, bool animate, bool reverse)
{
    if (index < 0 || index >= s_count) {
        return ESP_ERR_NOT_FOUND;
    }
    if (index == s_current) {
        return ESP_OK;
    }

    flush_pending_destroy();

    lv_obj_t *previous_screen = lv_screen_active();
    lv_obj_t *screen = lv_obj_create(NULL);
    if (screen == NULL) {
        return ESP_ERR_NO_MEM;
    }
    s_pages[index]->build(screen);

    const lv_lib_pm_page_t *prev = (s_current >= 0) ? s_pages[s_current] : NULL;
    if (prev != NULL && s_observer != NULL &&
        s_observer->will_leave != NULL) {
        s_observer->will_leave(prev->name, s_observer_context);
    }

    if (animate && prev) {
        lv_screen_load_anim(
            screen,
            reverse ? LV_SCR_LOAD_ANIM_MOVE_RIGHT
                    : LV_SCR_LOAD_ANIM_MOVE_LEFT,
            LV_LIB_PM_ANIM_MS, 0, true);
        lv_timer_t *timer = lv_timer_create(
            destroy_prev_cb, LV_LIB_PM_ANIM_MS + 20, (void *)prev);
        if (timer != NULL) {
            lv_timer_set_repeat_count(timer, 1);
            s_destroy_timer = timer;
            s_pending_destroy_page = prev;
        } else {
            run_destroy(prev);
        }
    } else {
        lv_screen_load(screen);
        run_destroy(prev);
        if (prev && previous_screen != NULL && previous_screen != screen) {
            lv_obj_delete(previous_screen);
        }
    }

    s_current = index;
    if (s_observer != NULL && s_observer->did_enter != NULL) {
        s_observer->did_enter(
            s_pages[index]->name, s_observer_context);
    }
    return ESP_OK;
}

esp_err_t lv_lib_pm_goto(const char *name)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    s_stack_top = 0;
    return load_index(idx, s_current >= 0, false);
}

esp_err_t lv_lib_pm_push(const char *name)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    if (s_current >= 0) {
        if (s_stack_top >= LV_LIB_PM_MAX_STACK) {
            memmove(
                &s_stack[0], &s_stack[1],
                (LV_LIB_PM_MAX_STACK - 1) * sizeof(s_stack[0]));
            s_stack_top = LV_LIB_PM_MAX_STACK - 1;
        }
        s_stack[s_stack_top++] = s_current;
    }
    const esp_err_t result = load_index(idx, true, false);
    if (result != ESP_OK && s_stack_top > 0) {
        --s_stack_top;
    }
    return result;
}

void lv_lib_pm_pop(void)
{
    if (s_stack_top == 0) {
        return;
    }
    const int idx = s_stack[--s_stack_top];
    if (load_index(idx, true, true) != ESP_OK) {
        s_stack[s_stack_top++] = idx;
    }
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
    s_stack_top = 0;
    return load_index(idx, false, false);
}

void lv_lib_pm_next(void)
{
    if (s_count == 0) return;
    s_stack_top = 0;
    load_index((s_current + 1) % s_count, true, false);
}

void lv_lib_pm_prev(void)
{
    if (s_count == 0) return;
    s_stack_top = 0;
    load_index((s_current - 1 + s_count) % s_count, true, true);
}

const char *lv_lib_pm_current(void)
{
    return (s_current >= 0) ? s_pages[s_current]->name : NULL;
}

bool lv_lib_pm_transition_active(void)
{
    return s_destroy_timer != NULL;
}

void lv_lib_pm_notify(int id, const void *data)
{
    if (s_current >= 0 && s_pages[s_current]->on_notify) {
        s_pages[s_current]->on_notify(id, data);
    }
}
