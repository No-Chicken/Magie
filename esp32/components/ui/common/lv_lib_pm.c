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
static const lv_lib_pm_page_t *s_prev_page = NULL;

/* Back stack: holds indices into s_pages. s_stack[s_stack_top - 1] is top. */
static int s_stack[LV_LIB_PM_MAX_STACK];
static int s_stack_top = 0;

void lv_lib_pm_init(void)
{
    s_count = 0;
    s_current = -1;
    s_prev_page = NULL;
    s_stack_top = 0;
}

esp_err_t lv_lib_pm_register(const lv_lib_pm_page_t *page)
{
    if (!page || !page->name || !page->build) {
        return ESP_ERR_INVALID_ARG;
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
    if (s_prev_page && s_prev_page->destroy) {
        s_prev_page->destroy();
    }
    s_prev_page = NULL;
    lv_timer_del(t);
}

static esp_err_t load_index(int index, bool animate, bool reverse)
{
    if (index < 0 || index >= s_count) {
        return ESP_ERR_NOT_FOUND;
    }

    lv_obj_t *screen = lv_obj_create(NULL);
    s_pages[index]->build(screen);

    const lv_lib_pm_page_t *prev = (s_current >= 0) ? s_pages[s_current] : NULL;

    if (animate && prev) {
        s_prev_page = prev;
        lv_scr_load_anim_t dir = reverse ? LV_SCR_LOAD_ANIM_MOVE_RIGHT : LV_SCR_LOAD_ANIM_MOVE_LEFT;
        lv_screen_load_anim(screen, dir, LV_LIB_PM_ANIM_MS, 0, true);
        lv_timer_t *t = lv_timer_create(destroy_prev_cb, LV_LIB_PM_ANIM_MS + 20, NULL);
        if (t) {
            lv_timer_set_repeat_count(t, 1);
        }
    } else {
        lv_screen_load(screen);
        if (prev && prev->destroy) {
            prev->destroy();
        }
    }

    s_current = index;
    return ESP_OK;
}

esp_err_t lv_lib_pm_goto(const char *name)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    s_stack_top = 0; /* lateral move: old back stack no longer leads home */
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
            /* Stack full: drop the oldest entry to make room rather than
               refusing the navigation. */
            memmove(&s_stack[0], &s_stack[1], (LV_LIB_PM_MAX_STACK - 1) * sizeof(s_stack[0]));
            s_stack_top = LV_LIB_PM_MAX_STACK - 1;
        }
        s_stack[s_stack_top++] = s_current;
    }
    return load_index(idx, true, false);
}

void lv_lib_pm_pop(void)
{
    if (s_stack_top == 0) {
        return;
    }
    int idx = s_stack[--s_stack_top];
    load_index(idx, true, true);
}

bool lv_lib_pm_can_pop(void)
{
    return s_stack_top > 0;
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

void lv_lib_pm_notify_lang_changed(void)
{
    if (s_current >= 0 && s_pages[s_current]->on_lang_changed) {
        s_pages[s_current]->on_lang_changed();
    }
}
