/*
 * lv_lib_pm：LVGL screen 注册与导航。
 * 切换时先停止旧页回调并清理引用，再构建目标页；旧 screen 由 LVGL 在动画结束后释放。
 * 过渡期间新旧 screen 同时占用内存。
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 页面描述包含名称、构建、清理和通知四类职责。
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
    const char *name;                  /*!< 唯一的页面名，供 lv_lib_pm_goto()/lv_lib_pm_push() 用 */
    void (*build)(lv_obj_t *screen);   /*!< 在给定的 screen 上建控件 */
    void (*destroy)(void);             /*!< 可选的拆解，可为 NULL */
    void (*on_notify)(int id, const void *data); /*!< 可选的事件钩子，可为 NULL */
} lv_lib_pm_page_t;

/*
 * 切换动画的方向。名字按「屏上内容往哪边走」取，和 LVGL 的
 * LV_SCR_LOAD_ANIM_MOVE_* 一致：LEFT = 新页从右边推进来，旧页往左出去。
 *
 * 手势触发的跳转要传和手指同向的那个值，否则画面会朝手指的反方向跑。
 * 其余场合传 AUTO：goto/push 是「往前」所以向左，pop 是「往回」所以向右。
 */
typedef enum {
    LV_LIB_PM_DIR_AUTO = 0,   /*!< 用该调用自身的语义方向 */
    LV_LIB_PM_DIR_LEFT,       /*!< 内容往左走（手指左滑） */
    LV_LIB_PM_DIR_RIGHT,      /*!< 内容往右走（手指右滑） */
    LV_LIB_PM_DIR_NONE,       /*!< 不做动画，直接换页 */
} lv_lib_pm_dir_t;

/** 清空注册表。注册页面之前调一次。 */
void lv_lib_pm_init(void);

/** 注册一个页面。这个指针必须在整个程序生命周期内保持有效。 */
esp_err_t lv_lib_pm_register(const lv_lib_pm_page_t *page);

/**
 * 构建并显示指定名字的页面（已有页面在显示时带动画）。
 * 不动返回栈：用于平级跳转（标签页、开机页 -> 主页），也就是「返回」不该回到来处的
 * 场合。同时会清空已有的返回栈，因为它已经不再描述一条有效的回家路径。
 */
esp_err_t lv_lib_pm_goto(const char *name);

/**
 * lv_lib_pm_goto()，但由调用方指定动画方向。
 * dir 传 LV_LIB_PM_DIR_AUTO 时和 lv_lib_pm_goto() 完全等价。
 */
esp_err_t lv_lib_pm_goto_dir(const char *name, lv_lib_pm_dir_t dir);

/**
 * 把当前页压入返回栈，然后显示指定的页面。
 * 用于向下钻进子页面（比如 settings -> settings/network）。
 */
esp_err_t lv_lib_pm_push(const char *name);

/** 直接显示目标页，把返回页记入历史但不构建它；避免启动时闪过中间页。 */
esp_err_t lv_lib_pm_push_with_return(const char *name, const char *return_name);

/**
 * 只把当前页的名字换成另一个已注册页面，不 destroy、不 build、不动返回栈。
 * 仅限两页共用同一套 destroy/on_notify 与静态状态的场合（"apps" 与 "home"），
 * 让之后 push 再 pop 回来时按页面的实际状态重建。
 */
esp_err_t lv_lib_pm_replace_current(const char *name);

/** lv_lib_pm_push()，但由调用方指定动画方向。 */
esp_err_t lv_lib_pm_push_dir(const char *name, lv_lib_pm_dir_t dir);

/**
 * 弹出返回栈并显示上一个页面。栈空时什么也不做。
 */
void lv_lib_pm_pop(void);

/** lv_lib_pm_pop()，但由调用方指定动画方向。 */
void lv_lib_pm_pop_dir(lv_lib_pm_dir_t dir);

/** lv_lib_pm_pop() 能跳到某处（返回栈非空）时为 true。 */
bool lv_lib_pm_can_pop(void);

/** 当前显示页面的名字，没有则 NULL。 */
const char *lv_lib_pm_current(void);

/**
 * 把一条通知投给当前页的 on_notify 钩子（如果它有）。
 * 没有页面在显示、或该页面没要这个钩子时，什么也不做。
 *
 * @param id    调用方自定义的通知 id（见 common/ui_notify.h）
 * @param data  可选 payload，可为 NULL；生命周期由调用方负责
 */
void lv_lib_pm_notify(int id, const void *data);

#ifdef __cplusplus
}
#endif
