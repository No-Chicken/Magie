#include <string.h>
#include "lv_lib_pm.h"
#include "esp_log.h"

#define PM_MAX_PAGES 8
#define PM_ANIM_MS   250

static const char *TAG = "lv_lib_pm";

static const pm_page_t *s_pages[PM_MAX_PAGES];
static int   s_count = 0;
static int   s_current = -1;
static const pm_page_t *s_prev_page = NULL;

void pm_init(void)
{
    s_count = 0;
    s_current = -1;
    s_prev_page = NULL;
}

esp_err_t pm_register(const pm_page_t *page)
{
    if (!page || !page->name || !page->build) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_count >= PM_MAX_PAGES) {
        ESP_LOGE(TAG, "registry full (%d)", PM_MAX_PAGES);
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

static esp_err_t load_index(int index, bool animate)
{
    if (index < 0 || index >= s_count) {
        return ESP_ERR_NOT_FOUND;
    }

    lv_obj_t *screen = lv_obj_create(NULL);
    s_pages[index]->build(screen);

    const pm_page_t *prev = (s_current >= 0) ? s_pages[s_current] : NULL;

    if (animate && prev) {
        s_prev_page = prev;
        lv_screen_load_anim(screen, LV_SCR_LOAD_ANIM_MOVE_LEFT, PM_ANIM_MS, 0, true);
        lv_timer_t *t = lv_timer_create(destroy_prev_cb, PM_ANIM_MS + 20, NULL);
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

esp_err_t pm_goto(const char *name)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    return load_index(idx, s_current >= 0);
}

void pm_next(void)
{
    if (s_count == 0) return;
    load_index((s_current + 1) % s_count, true);
}

void pm_prev(void)
{
    if (s_count == 0) return;
    load_index((s_current - 1 + s_count) % s_count, true);
}

const char *pm_current(void)
{
    return (s_current >= 0) ? s_pages[s_current]->name : NULL;
}

void pm_notify_lang_changed(void)
{
    if (s_current >= 0 && s_pages[s_current]->on_lang_changed) {
        s_pages[s_current]->on_lang_changed();
    }
}
