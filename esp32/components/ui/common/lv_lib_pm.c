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
 * 旧页 destroy() 必须在新页 build() 和切屏动画之前执行。
 * destroy 仅清除页面持有的控件引用、停止页面定时器等回调，不修改控件内容。
 * 旧 screen 及其控件由 LVGL 在退场动画结束后释放。
 * 推迟引用清理会使通知或定时器访问已释放控件；在新 build 后清理还会覆盖新页状态。
 */
static void run_destroy(const lv_lib_pm_page_t *page)
{
    if (page && page->destroy) {
        page->destroy();
    }
}

/* AUTO 解析成具体方向。fallback 是「这个入口自身的语义方向」：goto/push 是往前
   所以向左，pop/prev 是往回所以向右。在入口就地解析掉，load_index 因此只认具体
   方向，不必再知道调用方是前进还是后退。 */
static lv_lib_pm_dir_t resolve_dir(lv_lib_pm_dir_t dir, lv_lib_pm_dir_t fallback)
{
    return (dir == LV_LIB_PM_DIR_AUTO) ? fallback : dir;
}

static esp_err_t load_index(int index, lv_lib_pm_dir_t dir)
{
    if (index < 0 || index >= s_count) {
        return ESP_ERR_NOT_FOUND;
    }

    /* 顺序是关键：先 destroy 旧页，再 build 新页。
       反了的话（build 在前）两页会同时持有那份共享的静态状态，而后跑的 destroy
       会把新页刚填好的指针清成 NULL —— 主页和充电页都通过
       ui_page_home_panel_set_battery / ui_page_charge_set_battery 共享这种状态。 */
    const lv_lib_pm_page_t *prev = (s_current >= 0) ? s_pages[s_current] : NULL;
    run_destroy(prev);

    lv_obj_t *screen = lv_obj_create(NULL);
    s_pages[index]->build(screen);

    /* 没有上一页（第一次加载）时不做动画：没东西可以推出去，动画只会让开机
       第一帧凭空滑进来。NONE 是调用方主动要求不做动画。 */
    if (prev && dir != LV_LIB_PM_DIR_NONE) {
        lv_scr_load_anim_t anim = (dir == LV_LIB_PM_DIR_RIGHT)
                                      ? LV_SCR_LOAD_ANIM_MOVE_RIGHT
                                      : LV_SCR_LOAD_ANIM_MOVE_LEFT;
        lv_screen_load_anim(screen, anim, LV_LIB_PM_ANIM_MS, 0, true);
    } else {
        lv_screen_load(screen);
    }

    s_current = index;
    return ESP_OK;
}

esp_err_t lv_lib_pm_goto_dir(const char *name, lv_lib_pm_dir_t dir)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    s_stack_top = 0; /* 平级跳转：旧的返回栈已经不再通向家 */
    return load_index(idx, resolve_dir(dir, LV_LIB_PM_DIR_LEFT));
}

esp_err_t lv_lib_pm_goto(const char *name)
{
    return lv_lib_pm_goto_dir(name, LV_LIB_PM_DIR_AUTO);
}

static void remember_index(int index)
{
    if (index < 0) return;
    if (s_stack_top >= LV_LIB_PM_MAX_STACK) {
        memmove(&s_stack[0], &s_stack[1], (LV_LIB_PM_MAX_STACK - 1) * sizeof(s_stack[0]));
        s_stack_top = LV_LIB_PM_MAX_STACK - 1;
    }
    s_stack[s_stack_top++] = index;
}

esp_err_t lv_lib_pm_push_with_return(const char *name, const char *return_name)
{
    int target = find_index(name), back = find_index(return_name);
    if (target < 0 || back < 0) return ESP_ERR_NOT_FOUND;
    remember_index(s_current);
    if (back != s_current) remember_index(back);
    return load_index(target, LV_LIB_PM_DIR_LEFT);
}

esp_err_t lv_lib_pm_push_dir(const char *name, lv_lib_pm_dir_t dir)
{
    int idx = find_index(name);
    if (idx < 0) {
        ESP_LOGE(TAG, "no page '%s'", name);
        return ESP_ERR_NOT_FOUND;
    }
    remember_index(s_current);
    return load_index(idx, resolve_dir(dir, LV_LIB_PM_DIR_LEFT));
}

esp_err_t lv_lib_pm_push(const char *name)
{
    return lv_lib_pm_push_dir(name, LV_LIB_PM_DIR_AUTO);
}

void lv_lib_pm_pop_dir(lv_lib_pm_dir_t dir)
{
    if (s_stack_top == 0) {
        return;
    }
    int idx = s_stack[--s_stack_top];
    load_index(idx, resolve_dir(dir, LV_LIB_PM_DIR_RIGHT));
}

void lv_lib_pm_pop(void)
{
    lv_lib_pm_pop_dir(LV_LIB_PM_DIR_AUTO);
}

bool lv_lib_pm_can_pop(void)
{
    return s_stack_top > 0;
}

void lv_lib_pm_next(void)
{
    if (s_count == 0) return;
    s_stack_top = 0;
    load_index((s_current + 1) % s_count, LV_LIB_PM_DIR_LEFT);
}

void lv_lib_pm_prev(void)
{
    if (s_count == 0) return;
    s_stack_top = 0;
    load_index((s_current - 1 + s_count) % s_count, LV_LIB_PM_DIR_RIGHT);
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
