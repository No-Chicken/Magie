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
static const lv_lib_pm_page_t *s_leaving_page = NULL;
static lv_timer_t *s_transition_timer = NULL;

static int find_index(const char *name);

void lv_lib_pm_init(void)
{
    s_count = 0;
    s_current = -1;
    s_stack_top = 0;
    s_leaving_page = NULL;
    s_transition_timer = NULL;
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

/* One-shot timer: run the previous page's destroy hook after the switch
   animation finished (its screen object is auto-deleted by LVGL). */
static void destroy_prev_cb(lv_timer_t *t)
{
    if (s_leaving_page && s_leaving_page->destroy) {
        s_leaving_page->destroy();
    }
    s_leaving_page = NULL;
    s_transition_timer = NULL;
    lv_timer_del(t);
}

static esp_err_t load_index(int index, bool animate, bool reverse)
{
    if (index < 0 || index >= s_count) {
        return ESP_ERR_NOT_FOUND;
    }
    if (index == s_current) {
        return ESP_OK;
    }
    if (s_transition_timer != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    lv_obj_t *previous_screen = lv_screen_active();
    lv_obj_t *screen = lv_obj_create(NULL);
    if (screen == NULL) {
        return ESP_ERR_NO_MEM;
    }
    s_pages[index]->build(screen);

    const lv_lib_pm_page_t *prev = (s_current >= 0) ? s_pages[s_current] : NULL;

    if (animate && prev) {
        s_transition_timer =
            lv_timer_create(
                destroy_prev_cb, LV_LIB_PM_ANIM_MS + 20, NULL);
        if (s_transition_timer == NULL) {
            if (s_pages[index]->destroy) {
                s_pages[index]->destroy();
            }
            lv_obj_delete(screen);
            return ESP_ERR_NO_MEM;
        }
        lv_timer_set_repeat_count(s_transition_timer, 1);
        s_leaving_page = prev;
        if (prev->on_leave) {
            prev->on_leave();
        }
        lv_screen_load_anim(
            screen,
            reverse ? LV_SCR_LOAD_ANIM_MOVE_RIGHT
                    : LV_SCR_LOAD_ANIM_MOVE_LEFT,
            LV_LIB_PM_ANIM_MS, 0, true);
    } else {
        if (prev && prev->on_leave) {
            prev->on_leave();
        }
        lv_screen_load(screen);
        if (prev && prev->destroy) {
            prev->destroy();
        }
        if (prev && previous_screen != NULL && previous_screen != screen) {
            lv_obj_delete(previous_screen);
        }
    }

    s_current = index;
    if (s_pages[index]->on_enter) {
        s_pages[index]->on_enter();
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
    if (s_stack_top == 0 || s_transition_timer != NULL) {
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
    return s_transition_timer != NULL;
}

void lv_lib_pm_notify_lang_changed(void)
{
    if (s_current >= 0 && s_pages[s_current]->on_lang_changed) {
        s_pages[s_current]->on_lang_changed();
    }
}
