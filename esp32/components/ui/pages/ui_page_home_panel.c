#include "ui_page_home_panel.h"

#include "ui_icons.h"
#include "svc_settings.h"
#include "svc_power.h"
#include "ui_helpers.h"

#define PANEL_SIZE          (466)
#define PANEL_BG_OPA        (196)     /* 半透明才能看见背后被模糊的壁纸 */

#define BTN_SIZE            (80)
#define BTN_COLOR           (0x646464)
#define BTN_X               (-115)
#define BTN_BLUETOOTH_Y     (80)
#define BTN_POWER_Y         (-80)

#define SLIDER_W            (70)
#define SLIDER_H            (280)
#define SLIDER_BRIGHT_X     (10)
#define SLIDER_VOLUME_X     (120)
#define SLIDER_ICON_Y       (105)

#define BATTERY_ICON_X      (-25)
#define BATTERY_LABEL_X     (20)
#define BATTERY_Y           (25)
#define CHARGE_COLOR        (0x36FE34)

/* 电量 label 由业务队列驱动更新；背板要在拖动时切换不透明度。其余控件建完就
   不用再拿了，所以不留静态指针（少一处 destroy 要清的东西）。 */
static lv_obj_t *s_battery_label;
static lv_obj_t *s_glass;

static void brightness_cb(lv_event_t *e)
{
    lv_obj_t *slider = (lv_obj_t *)lv_event_get_target(e);
    /* 同步调用：面板亮度立刻跟手。svc 内部取的显示锁是递归的，而这里已经
       在 LVGL 任务里持有它，所以不会死锁。 */
    svc_settings_brightness_set((int)lv_slider_get_value(slider));
}

static void volume_cb(lv_event_t *e)
{
    lv_obj_t *slider = (lv_obj_t *)lv_event_get_target(e);
    svc_settings_volume_set((int)lv_slider_get_value(slider));
}

static void power_cb(lv_event_t *e)
{
    (void)e;
    svc_power_off();   /* 不返回 */
}

/* 竖向滑块：底部为 0、顶部为满，和视觉上「往上推变大」一致。 */
static lv_obj_t *make_slider(lv_obj_t *parent, int32_t x, int32_t min, int32_t max,
                             int32_t value, const char *icon, lv_event_cb_t cb)
{
    lv_obj_t *slider = lv_slider_create(parent);
    lv_slider_set_orientation(slider, LV_SLIDER_ORIENTATION_VERTICAL);
    lv_slider_set_range(slider, min, max);
    lv_slider_set_value(slider, value, LV_ANIM_OFF);
    lv_obj_set_size(slider, SLIDER_W, SLIDER_H);
    lv_obj_set_align(slider, LV_ALIGN_CENTER);
    lv_obj_set_x(slider, x);
    lv_obj_set_y(slider, 0);

    lv_obj_set_style_radius(slider, 20, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0x000000), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(slider, lv_color_hex(BTN_COLOR), LV_PART_MAIN);
    lv_obj_set_style_border_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(slider, 4, LV_PART_MAIN);

    lv_obj_set_style_radius(slider, 20, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0xFFFFFF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);

    /* 旋钮设成全透明：视觉上只靠白色指示条表达当前值 */
    lv_obj_set_style_bg_opa(slider, LV_OPA_TRANSP, LV_PART_KNOB);

    /* 主题给 KNOB 挂了状态过渡（lv_theme_default.c:894-895）。旋钮是全透明的，
       动画一帧都看不见，但拖动时照样每帧触发重绘。 */
    ui_disable_transition(slider, LV_PART_KNOB);
    ui_disable_transition(slider, LV_PART_KNOB | LV_STATE_PRESSED);

    lv_obj_add_event_cb(slider, cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* 图标压在滑块下部。它是滑块的子对象，所以不能可点击，否则会挡住拖动。 */
    lv_obj_t *label = lv_label_create(slider);
    lv_label_set_text(label, icon);
    lv_obj_set_style_text_font(label, &font_icon_32, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_hex(BTN_COLOR), LV_PART_MAIN);
    lv_obj_set_align(label, LV_ALIGN_CENTER);
    lv_obj_set_y(label, SLIDER_ICON_Y);
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);

    return slider;
}

static lv_obj_t *make_icon_button(lv_obj_t *parent, int32_t y, const char *icon,
                                  lv_event_cb_t cb, bool checkable)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, BTN_SIZE, BTN_SIZE);
    lv_obj_set_align(btn, LV_ALIGN_CENTER);
    lv_obj_set_x(btn, BTN_X);
    lv_obj_set_y(btn, y);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(btn, lv_color_hex(BTN_COLOR), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN);

    /* 默认主题给每个 lv_button 加了阴影（lv_theme_default.c:285-288，宽 LV_DPX(3)、
       Y 偏移 LV_DPX(4)、50% 不透明），而 CONFIG_LV_DRAW_SW_SHADOW_CACHE_SIZE=0
       意味着阴影每次绘制都要重算高斯模糊。导出稿里这些按钮本来就没有阴影。 */
    lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);

    /* 主题还挂了状态过渡动画（lv_theme_default.c:817-819）：按下/勾选会启动一个
       逐帧改样式的动画，PARTIAL 模式下每帧都要把按钮所在的条带整个重绘刷出。
       这里的按钮只需要瞬时变色。为什么不能直接传 NULL 见 ui_disable_transition()。 */
    ui_disable_transition(btn, LV_PART_MAIN);
    ui_disable_transition(btn, LV_PART_MAIN | LV_STATE_PRESSED);
    ui_disable_transition(btn, LV_PART_MAIN | LV_STATE_CHECKED);

    if (checkable) {
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CHECKABLE);
    }
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    }

    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, icon);
    lv_obj_set_style_text_font(label, &font_icon_32, LV_PART_MAIN);
    lv_obj_center(label);
    return btn;
}

lv_obj_t *ui_page_home_panel_create(lv_obj_t *content)
{
    if (!content) {
        return NULL;
    }

    lv_obj_t *glass = lv_obj_create(content);
    s_glass = glass;
    lv_obj_set_size(glass, PANEL_SIZE, PANEL_SIZE);
    lv_obj_set_align(glass, LV_ALIGN_CENTER);
    lv_obj_remove_flag(glass, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(glass, lv_color_hex(0x000000), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(glass, PANEL_BG_OPA, LV_PART_MAIN);
    lv_obj_set_style_border_width(glass, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(glass, 0, LV_PART_MAIN);
    /* 背板本身不吃触摸：空白处下滑要能冒泡到抽屉去关闭它。 */
    lv_obj_remove_flag(glass, LV_OBJ_FLAG_CLICKABLE);

    make_icon_button(glass, BTN_BLUETOOTH_Y, UI_ICON_BLUETOOTH, NULL, true);
    make_icon_button(glass, BTN_POWER_Y, UI_ICON_POWER, power_cb, false);

    make_slider(glass, SLIDER_BRIGHT_X, 5, 100,
                svc_settings_brightness_get(), UI_ICON_BRIGHTNESS, brightness_cb);
    make_slider(glass, SLIDER_VOLUME_X, 0, 100,
                svc_settings_volume_get(), UI_ICON_VOLUME, volume_cb);

    /* 电量：充电图标 + 百分比数字。 */
    lv_obj_t *charge = lv_label_create(glass);
    lv_label_set_text(charge, UI_ICON_CHARGE);
    lv_obj_set_style_text_font(charge, &font_icon_28, LV_PART_MAIN);
    lv_obj_set_style_text_color(charge, lv_color_hex(CHARGE_COLOR), LV_PART_MAIN);
    lv_obj_set_align(charge, LV_ALIGN_TOP_MID);
    lv_obj_set_x(charge, BATTERY_ICON_X);
    lv_obj_set_y(charge, BATTERY_Y);

    s_battery_label = lv_label_create(glass);
    lv_label_set_text(s_battery_label, "--%");
    lv_obj_set_style_text_color(s_battery_label, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    ui_apply_font(s_battery_label, UI_FONT_ROLE_BODY);
    lv_obj_set_align(s_battery_label, LV_ALIGN_TOP_MID);
    lv_obj_set_x(s_battery_label, BATTERY_LABEL_X);
    lv_obj_set_y(s_battery_label, BATTERY_Y);

    /* 底部装饰小白条，纯视觉提示「这里能拖」，不可点击。 */
    lv_obj_t *handle = lv_obj_create(glass);
    lv_obj_set_size(handle, 45, 5);
    lv_obj_set_align(handle, LV_ALIGN_BOTTOM_MID);
    lv_obj_set_y(handle, -15);
    lv_obj_remove_flag(handle, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(handle, lv_color_hex(0x808080), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(handle, 0, LV_PART_MAIN);

    return glass;
}

void ui_page_home_panel_set_battery(int32_t percent)
{
    if (!s_battery_label) {
        return;
    }
    /* -1 表示板上没装电池、只靠 USB 在跑（PMIC 的电量计给的哨兵值）。这是个
       合法状态而不是错误，所以显示成占位符而不是 "-1%"。判断放在这里而不是
       调用方：怎么显示是页面的事。 */
    if (percent < 0) {
        lv_label_set_text(s_battery_label, "--");
        return;
    }
    lv_label_set_text_fmt(s_battery_label, "%d%%", (int)percent);
}

void ui_page_home_panel_set_blur(bool on)
{
    if (!s_glass) {
        return;
    }
    /* 只在真的要变时写：lv_obj_set_style_bg_opa() 会 invalidate 背板整块区域，
       而这个函数是从 sheet 的 SCROLL 回调里来的，跟手时每帧都到。 */
    lv_opa_t want = on ? PANEL_BG_OPA : LV_OPA_COVER;
    if (lv_obj_get_style_bg_opa(s_glass, LV_PART_MAIN) != want) {
        lv_obj_set_style_bg_opa(s_glass, want, LV_PART_MAIN);
    }
}

void ui_page_home_panel_reset(void)
{
    /* widget 随 screen 一起已被 LVGL 销毁，这里只清指针。 */
    s_battery_label = NULL;
    s_glass = NULL;
}
