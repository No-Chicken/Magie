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

/* 返回栈：存的是 s_pages 的下标。s_stack[s_stack_top - 1] 是栈顶。 */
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
 * 页面切换不能立刻执行上一页的 destroy()：在滑动动画期间它的 screen 还在屏幕上，
 * LVGL 只在动画结束时才释放它。所以 destroy() 被推迟到一个一次性定时器里，欠着的
 * 那个页面则装在这个定时器的 user_data 里。
 *
 * 同一时刻最多只会有一个待执行的 destroy，因为 load_index() 在开始下一次切换之前会
 * 先冲掉待执行的那个（见 flush_pending_destroy）。s_destroy_timer 就是那个待执行者的
 * 句柄，没有则为 NULL。
 */
static lv_timer_t *s_destroy_timer = NULL;

static void run_destroy(const lv_lib_pm_page_t *page)
{
    if (page && page->destroy) {
        page->destroy();
    }
}

/*
 * 立刻结清待执行的 destroy（如果有），而不是等它的定时器到点。在构建下一页之前调用，
 * 使得「动画中途又切一次」仍然是正确的：
 *
 *  - 没有这一步的话，快速 A->B->A（连着翻页很容易做到）会先重建 A，之后那个还欠着的
 *    destroy(A) 才触发——于是把刚重建出来的、活着的那个页面的控件指针清成 NULL，而它
 *    的控件明明还活着。那个页面于是画得出来，但再也不会更新。
 *  - 它也保证了上面那条不变式（最多一个待执行的 destroy），这样第二次切换就不会覆盖掉
 *    第一次的记录、把它的 destroy() 整个跳过。
 *
 * 提前执行是安全的：destroy() 只是丢掉页面自己对那些它已不再拥有的控件的引用。控件本身
 * 属于将要离开的那个 screen，仍然由 LVGL 在动画结束时释放。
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

    /* 在 build() 之前结清上一次切换还欠着的事：我们即将构建的，可能正是那个等着被
       destroy 的页面。 */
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
            /* 没有可用的定时器：宁可现在就 destroy，也不要漏掉这个钩子。将要离开的
               那个 screen 仍由 LVGL 在动画结束时释放。 */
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
    s_stack_top = 0; /* 平级跳转：旧的返回栈已经不再通向家 */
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
            /* 栈满了：挤掉最老的一条腾地方，而不是拒绝这次跳转。 */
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
