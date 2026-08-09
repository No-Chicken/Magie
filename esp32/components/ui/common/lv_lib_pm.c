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

/* Back stack: holds indices into s_pages. s_stack[s_stack_top - 1] is top. */
static int s_stack[LV_LIB_PM_MAX_STACK];
static int s_stack_top = 0;

void lv_lib_pm_init(void)
{
    s_count = 0;
    s_current = -1;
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

/*
 * A page switch cannot run the outgoing page's destroy() straight away: its
 * screen is still on screen for the duration of the slide animation, and LVGL
 * only frees it when the animation ends. So destroy() is deferred to a one-shot
 * timer, and the page it owes travels in that timer's user_data.
 *
 * Only ever ONE destroy can be outstanding, because load_index() flushes a
 * pending one before starting the next switch (see flush_pending_destroy).
 * s_destroy_timer is the handle for that outstanding one, or NULL.
 */
static lv_timer_t *s_destroy_timer = NULL;

static void run_destroy(const lv_lib_pm_page_t *page)
{
    if (page && page->destroy) {
        page->destroy();
    }
}

/*
 * Settle the outstanding destroy (if any) right now, instead of when its timer
 * would have fired. Called before building the next page so that switching
 * again mid-animation stays correct:
 *
 *  - Without this, a fast A->B->A (easy to do by flicking through pages) would
 *    rebuild A, and only then would the still-pending destroy(A) fire -- nulling
 *    out the widget pointers of the LIVE rebuilt page, whose widgets are very
 *    much alive. The page then renders but never updates again.
 *  - It also guarantees the invariant above (at most one pending destroy), so a
 *    second switch can't overwrite the first one's record and skip its
 *    destroy() altogether.
 *
 * Running it early is safe: destroy() only drops the page's own references to
 * widgets it no longer owns. The widgets themselves belong to the outgoing
 * screen and are still freed by LVGL when the animation completes.
 */
static void flush_pending_destroy(void)
{
    if (!s_destroy_timer) {
        return;
    }
    const lv_lib_pm_page_t *page = lv_timer_get_user_data(s_destroy_timer);
    lv_timer_del(s_destroy_timer);
    s_destroy_timer = NULL;
    run_destroy(page);
}

static void destroy_prev_cb(lv_timer_t *t)
{
    const lv_lib_pm_page_t *page = lv_timer_get_user_data(t);
    s_destroy_timer = NULL;
    lv_timer_del(t);
    run_destroy(page);
}

static esp_err_t load_index(int index, bool animate, bool reverse)
{
    if (index < 0 || index >= s_count) {
        return ESP_ERR_NOT_FOUND;
    }

    /* Settle what the previous switch still owes BEFORE build(): the page we
       are about to build may be the very one awaiting destroy. */
    flush_pending_destroy();

    lv_obj_t *screen = lv_obj_create(NULL);
    s_pages[index]->build(screen);

    const lv_lib_pm_page_t *prev = (s_current >= 0) ? s_pages[s_current] : NULL;

    if (animate && prev) {
        lv_scr_load_anim_t dir = reverse ? LV_SCR_LOAD_ANIM_MOVE_RIGHT : LV_SCR_LOAD_ANIM_MOVE_LEFT;
        lv_screen_load_anim(screen, dir, LV_LIB_PM_ANIM_MS, 0, true);
        lv_timer_t *t = lv_timer_create(destroy_prev_cb, LV_LIB_PM_ANIM_MS + 20,
                                        (void *)prev);
        if (t) {
            lv_timer_set_repeat_count(t, 1);
            s_destroy_timer = t;
        } else {
            /* No timer available: destroy now rather than leak the hook. The
               outgoing screen is still freed by LVGL when the anim ends. */
            run_destroy(prev);
        }
    } else {
        lv_screen_load(screen);
        run_destroy(prev);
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

void lv_lib_pm_notify(int id, const void *data)
{
    if (s_current >= 0 && s_pages[s_current]->on_notify) {
        s_pages[s_current]->on_notify(id, data);
    }
}
