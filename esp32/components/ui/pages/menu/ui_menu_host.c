#include "ui_menu_host.h"
#include "ui_menu_root.h"
#include "views/ui_menu_views.h"
#include "ui_notify.h"
#include "ui_apps_mobile_dialog.h"
#include "esp_log.h"
#include <stdlib.h>

static const char *TAG = "ui_menu_host";
#define STACK_CAPACITY 4
static lv_obj_t *s_host;
static lv_obj_t *s_child;
static const ui_menu_view_t *s_stack[STACK_CAPACITY];
static unsigned s_depth;
static bool s_active;
static void (*s_home_cb)(void);
static void (*s_swipe_cb)(bool);
static lv_obj_t *s_handle;
static lv_indev_t *s_pointer;
static lv_point_t s_press;
static bool s_swipe_tracking, s_return_pending;
static bool s_handle_press;
typedef enum { RETURN_LAUNCHER, RETURN_PARENT, RETURN_HOME } return_action_t;
static return_action_t s_return_action;

static void pointer_cb(lv_event_t *e);
static const ui_menu_view_t *current(void);
static bool return_to_launcher_now(void);

/* Returning from an input callback must not delete the object whose event LVGL
 * is still dispatching. The release barrier also covers the newly shown root. */
static void return_to_launcher(void *unused)
{
    (void)unused;
    s_return_pending = false;
    if (ui_menu_apps_modal_active() || ui_apps_mobile_dialog_active()) return;
    if (!s_active || !current() || current()->busy || current()->block_swipe) return;
    if (s_return_action == RETURN_PARENT) ui_menu_host_pop();
    else if (s_return_action == RETURN_HOME) ui_menu_host_go_home();
    else return_to_launcher_now();
}

static void cancel_pointer(void)
{
    s_pointer = NULL;
    s_swipe_tracking = false;
    if (s_return_pending) lv_async_call_cancel(return_to_launcher, NULL);
    s_return_pending = false;
}

static void bind_pointer(lv_obj_t *obj, bool bind)
{
    if (bind) {
        if (lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE))
            lv_obj_add_event_cb(obj, pointer_cb, LV_EVENT_ALL, NULL);
    } else lv_obj_remove_event_cb(obj, pointer_cb);
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
        bind_pointer(lv_obj_get_child(obj, i), bind);
}

static const ui_menu_view_t *current(void)
{
    return s_depth ? s_stack[s_depth - 1] : NULL;
}

/* A gesture starting in an editor's vertical control belongs to that control
 * for the entire press, including an infinite roller at a wrap boundary. */
static bool owns_vertical_scroll(lv_obj_t *target)
{
    for (lv_obj_t *obj = target; obj && obj != s_host; obj = lv_obj_get_parent(obj)) {
        if (lv_obj_check_type(obj, &lv_roller_class)) return true;
        if (lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLLABLE) &&
            (lv_obj_get_scroll_dir(obj) & LV_DIR_VER) &&
            (lv_obj_get_scroll_top(obj) > 0 || lv_obj_get_scroll_bottom(obj) > 0)) return true;
    }
    return false;
}

static void pointer_cb(lv_event_t *e)
{
    if (lv_event_get_target(e) != lv_event_get_current_target(e)) return;
    if (ui_menu_apps_modal_active() || ui_apps_mobile_dialog_active()) return;
    if (!s_active || !current() || current()->busy || current()->block_swipe || s_return_pending) return;
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_INDEV_RESET || code == LV_EVENT_CANCEL) {
        s_pointer = NULL;
        s_swipe_tracking = false;
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING &&
        code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) return;
    lv_indev_t *indev = lv_event_get_indev(e);
    if (!indev || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) return;

    switch (code) {
    case LV_EVENT_PRESSED:
        s_pointer = indev;
        s_handle_press = lv_event_get_target_obj(e) == s_handle;
        s_swipe_tracking = current()->horizontal_back || !owns_vertical_scroll(lv_event_get_target_obj(e));
        lv_indev_get_point(indev, &s_press);
        break;
    case LV_EVENT_PRESSING:
        if (s_swipe_tracking && s_pointer == indev) {
            lv_point_t point;
            lv_indev_get_point(indev, &point);
            int32_t dx = abs((int)(point.x - s_press.x));
            int32_t dy = point.y - s_press.y;
            if (current()->downward_back) {
                if (dy >= 48 && dy > dx * 2) {
                    s_swipe_tracking = false;
                    s_return_action = s_handle_press ? RETURN_HOME : RETURN_PARENT;
                    lv_indev_wait_release(indev);
                    s_return_pending = lv_async_call(return_to_launcher, NULL) == LV_RESULT_OK;
                } else if ((dx >= 12 || abs((int)dy) >= 12) && dy <= dx * 2)
                    s_swipe_tracking = false;
                break;
            }
            if (current()->horizontal_back) {
                bool back = dx >= 48 && dx > abs((int)dy) * 2;
                bool home = s_handle_press && dy >= 48 && dy > dx * 2;
                if (back || home) {
                    s_swipe_tracking = false;
                    s_return_action = home ? RETURN_HOME : RETURN_PARENT;
                    lv_indev_wait_release(indev);
                    s_return_pending = lv_async_call(return_to_launcher, NULL) == LV_RESULT_OK;
                } else if (!s_handle_press && abs((int)dy) >= 12 && abs((int)dy) > dx) {
                    /* 一旦交给纵向列表，横向抖动不能再触发返回。 */
                    s_swipe_tracking = false;
                }
                break;
            }
            /* Once horizontal/downward intent is clear, never reinterpret this
             * press as Back. Codex retains its own horizontal pointer route. */
            if ((dx >= 12 && dx > abs((int)dy)) || dy >= 12) {
                s_swipe_tracking = false;
            } else if (dy <= -48 && -dy > dx * 2) {
                s_swipe_tracking = false;
                s_return_action = RETURN_LAUNCHER;
                lv_indev_wait_release(indev);
                s_return_pending = lv_async_call(return_to_launcher, NULL) == LV_RESULT_OK;
            }
        }
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        if (s_pointer == indev) {
            s_pointer = NULL;
            s_swipe_tracking = false;
        }
        break;
    default: break;
    }
}

static void update_swipe(void)
{
    bool blocked = current() && current()->block_swipe;
    if (s_handle) {
        if (blocked) lv_obj_add_flag(s_handle, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(s_handle, LV_OBJ_FLAG_HIDDEN);
    }
    /* Only the Launcher root delegates vertical dragging to the Sheet.
     * A child returns locally first, while its handle stays available. */
    if (s_swipe_cb) s_swipe_cb(s_depth == 0 && !blocked);
}

void ui_menu_host_set_swipe_cb(void (*cb)(bool enabled))
{
    s_swipe_cb = cb;
    update_swipe();
}

void ui_menu_host_go_home(void)
{
    if (s_active && s_home_cb) s_home_cb();
}

/* 只在局部导航时删 child；全局 destroy 时 widget 必须留给 screen 动画。 */
static void unmount(bool delete_widgets)
{
    cancel_pointer();
    if (s_child) bind_pointer(s_child, false);
    const ui_menu_view_t *view = current();
    if (view && view->destroy) view->destroy();
    if (delete_widgets && s_child) lv_obj_delete(s_child);
    s_child = NULL;
}

static esp_err_t mount(const ui_menu_view_t *view)
{
    s_child = lv_obj_create(s_host);
    lv_obj_remove_style_all(s_child);
    lv_obj_set_size(s_child, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_child, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    esp_err_t err = view->build(s_child);
    if (err != ESP_OK) {
        if (view->destroy) view->destroy();
        lv_obj_delete(s_child);
        s_child = NULL;
    } else bind_pointer(s_child, true);
    return err;
}

static void activate(ui_menu_id_t id)
{
    if (!s_active || s_depth) return;
    switch (id) {
    case UI_MENU_HOME: if (s_home_cb) s_home_cb(); break;
    case UI_MENU_SETTINGS: ui_menu_host_push(&ui_menu_settings_view); break;
    case UI_MENU_GAMES: ui_menu_host_push(&ui_menu_games_view); break;
    case UI_MENU_TRANSFER: ui_menu_host_push(&ui_menu_transfer_view); break;
    default: break;
    }
}

esp_err_t ui_menu_host_create(lv_obj_t *parent, void (*home_cb)(void))
{
    if (!parent || s_host) return ESP_ERR_INVALID_STATE;
    s_home_cb = home_cb;
    s_host = lv_obj_create(parent);
    lv_obj_remove_style_all(s_host);
    lv_obj_set_size(s_host, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_host, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_host, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_host, LV_OPA_COVER, 0);
    if (ui_menu_root_create(s_host, activate) != ESP_OK) {
        ui_menu_host_destroy();
        return ESP_ERR_NO_MEM;
    }
    /* 热区放在 child 之后的固定前景层；子页每次 mount 后移到它下面。 */
    lv_obj_t *handle = lv_obj_create(s_host);
    s_handle = handle;
    lv_obj_remove_style_all(handle);
    lv_obj_set_size(handle, 120, 64);
    lv_obj_align(handle, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_remove_flag(handle, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(handle, pointer_cb, LV_EVENT_ALL, NULL);
    lv_obj_t *line = lv_obj_create(handle);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, 64, 6);
    lv_obj_align(line, LV_ALIGN_TOP_MID, 0, 24);
    lv_obj_set_style_radius(line, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(line, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return ESP_OK;
}

esp_err_t ui_menu_host_push(const ui_menu_view_t *view)
{
    if (!s_host || !s_active || !view || !view->build) return ESP_ERR_INVALID_STATE;
    if (s_depth == STACK_CAPACITY) return ESP_ERR_NO_MEM;
    unmount(true);
    ui_menu_root_show(false);
    esp_err_t err = mount(view);
    if (err != ESP_OK) {
        /* 构建失败统一回根，不留下已卸载页面的半截历史。 */
        s_depth = 0;
        update_swipe();
        ui_menu_root_show(true);
        ui_menu_root_set_active(s_active);
        ESP_LOGE(TAG, "view build failed: %s", esp_err_to_name(err));
        return err;
    }
    s_stack[s_depth++] = view;
    update_swipe();
    lv_obj_move_to_index(s_child, 1); /* Root=0, Child=1, Handle=2 */
    return ESP_OK;
}

void ui_menu_host_pop(void)
{
    if (!s_host || !s_depth) return;
    unmount(true);
    s_stack[--s_depth] = NULL;
    if (s_depth && mount(current()) == ESP_OK) {
        update_swipe();
        lv_obj_move_to_index(s_child, 1);
        return;
    }
    s_depth = 0;
    update_swipe();
    ui_menu_root_show(true);
    ui_menu_root_set_active(s_active);
}

void ui_menu_host_reset(void)
{
    if (!s_host) return;
    /* 清子页和待执行动作，不清用户的菜单选择。 */
    ui_menu_root_set_active(false);
    unmount(true);
    s_depth = 0;
    for (unsigned i = 0; i < STACK_CAPACITY; ++i) s_stack[i] = NULL;
    update_swipe();
    ui_menu_root_show(true);
    ui_menu_root_set_active(s_active);
}

static bool return_to_launcher_now(void)
{
    if (ui_menu_apps_modal_active() || ui_apps_mobile_dialog_active()) return false;
    if (!s_active || !current() || current()->busy || current()->block_swipe) return false;
    /* Unlike KEY Back, an upward swipe closes the complete App/editor stack.
     * Preserve the root's selected item and keep the Sheet at BOTTOM. */
    for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev))
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER &&
            lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) lv_indev_wait_release(indev);
    ui_menu_host_reset();
    return true;
}

void ui_menu_host_destroy(void)
{
    s_active = false;
    unmount(false);
    ui_menu_root_destroy();
    if (s_handle) lv_obj_remove_event_cb(s_handle, pointer_cb);
    s_depth = 0;
    for (unsigned i = 0; i < STACK_CAPACITY; ++i) s_stack[i] = NULL;
    s_host = NULL;
    s_home_cb = NULL;
    s_handle = NULL;
    s_swipe_cb = NULL;
}

void ui_menu_host_set_active(bool active)
{
    s_active = active && s_host;
    if (!s_active) cancel_pointer();
    ui_menu_root_set_active(s_active && s_depth == 0);
}

bool ui_menu_host_active(void) { return s_active; }
bool ui_menu_host_busy(void) { return current() && current()->busy; }

bool ui_menu_host_back(void)
{
    if (!s_active || !s_depth) return false;
    /* 忙碌视图自行决定能否取消，不能绕过它直接销毁资源。 */
    if (current()->busy) {
        if (current()->notify) current()->notify(UI_NOTIFY_KEY_SHORT, NULL);
    } else ui_menu_host_pop();
    return true;
}

void ui_menu_host_notify(int id, const void *data)
{
    if (!s_host) return;
    if (id == UI_NOTIFY_LANG_CHANGED) {
        ui_retranslate(s_host);
        ui_menu_root_retranslate();
    }
    const ui_menu_view_t *view = current();
    if (view && view->notify) view->notify(id, data);
}
