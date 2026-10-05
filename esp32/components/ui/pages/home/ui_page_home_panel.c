#include "ui_page_home_panel.h"
#include "ui_page_home.h"

#include "ui_icons.h"
#include "svc_settings.h"
#include "svc_power.h"
#include "ui_helpers.h"
#include "lv_lib_pm.h"

#define PANEL_SIZE          (466)
#define PANEL_BG_OPA        (196)     /* 半透明才能看见背后被模糊的壁纸 */

#define BTN_SIZE            (80)
#define BTN_COLOR           (0x646464)
#define BTN_X               (-115)
#define BTN_TRANSFER_Y     (80)
#define BTN_POWER_Y         (-80)

#define SLIDER_W            (70)
#define SLIDER_H            (280)
#define SLIDER_BRIGHT_X     (10)
#define SLIDER_VOLUME_X     (120)
#define SLIDER_ICON_Y       (105)

/* 电量图标与数字使用不同字体度量；图标下移 5 px 以对齐视觉基线。 */
#define BATTERY_ICON_X      (-25)
#define BATTERY_ICON_Y      (30)
#define BATTERY_LABEL_X     (25)
#define BATTERY_Y           (25)
#define CHARGE_COLOR        (0x36FE34)   /* 充电中的绿 */
#define BATTERY_LOW_COLOR   (0xFF3B30)   /* 低电量的红 */
#define BATTERY_UNKNOWN_COLOR (0X646464)/* 读不到电量时的灰，与按钮同色 */
#define BATTERY_LOW_PERCENT (25)         /* 低于此值转红报警 */
#define CHARGE_ANIM_MS      (250)        /* 充电动画每档停留时长 */

/* 电量 label 由业务队列驱动更新；背板要在拖动时切换不透明度；电量图标要按档位
   和充电状态换字形/颜色。滑块在打开面板时同步，以反映其它页面恢复的默认值。 */
static lv_obj_t   *s_battery_label;
static lv_obj_t   *s_battery_icon;
static lv_obj_t   *s_glass;
static lv_obj_t   *s_brightness_slider;
static lv_obj_t   *s_volume_slider;
static lv_timer_t *s_charge_timer;
static void (*s_open_transfer)(void);

/* 最近一次已知的电量与充电状态。两者从不同通道来（百分比走快照轮询，充电走
   APP_EVT_CHARGING_CHANGED 广播），而图标要同时看这两个值才能定，所以必须各存
   一份，谁先到都能算出正确的图标。 */
static int32_t s_percent = -1;
static bool s_battery_rendered;
static bool    s_charging;

/* 充电动画的当前档位，只在充电时有意义。 */
static uint8_t s_charge_step;

/* 电量递增顺序。刻意用一张表而不是 switch：码点在字体里不是按电量排的
   （E609=Mid, E60A=Low, E60B=Full, E60C=High），充电动画要按「电量变多」的顺序
   循环，只有这张表能表达那个顺序。 */
static const char *const s_battery_icons[] = {
    UI_ICON_BAT_LOW,
    UI_ICON_BAT_MID,
    UI_ICON_BAT_HIGH,
    UI_ICON_BAT_FULL,
};
#define BATTERY_ICON_COUNT (sizeof(s_battery_icons) / sizeof(s_battery_icons[0]))

/* 百分比 -> 档位下标。四档各占 25%。percent < 0（没装电池）也归到最低档，由
   调用方另外把颜色改成灰的。 */
static uint8_t battery_step_of(int32_t percent)
{
    if (percent >= 75) return 3;   /* FULL */
    if (percent >= 50) return 2;   /* HIGH */
    if (percent >= BATTERY_LOW_PERCENT) return 1;   /* MID */
    return 0;                      /* LOW */
}

/* 只写字形和颜色，不动位置。图标和百分比数字是两个独立控件，各自锚在
   BATTERY_ICON_X / BATTERY_LABEL_X，所以换字形不会推动数字。 */
static void battery_icon_apply(const char *glyph, uint32_t color)
{
    lv_label_set_text(s_battery_icon, glyph);
    lv_obj_set_style_text_color(s_battery_icon, lv_color_hex(color), LV_PART_MAIN);
}

static void charge_anim_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_battery_icon || ui_page_home_is_locked()) {
        return;
    }
    s_charge_step = (uint8_t)((s_charge_step + 1) % BATTERY_ICON_COUNT);
    battery_icon_apply(s_battery_icons[s_charge_step], CHARGE_COLOR);
}

/* 由 percent / charging 两个输入重算图标该长什么样。两个 setter 都调它，所以
   「谁先到」不影响结果。字体始终是 32 号面——四个电量字形只有它全带（48 号面的
   子集止于 U+E60B，没有 BatHigh），所以这里不需要切字体。 */
static void battery_icon_refresh(void)
{
    if (!s_battery_icon) {
        return;
    }

    /* 充电中：绿色 + 250ms 逐档递增的动画。动画从当前真实档位起跑，这样刚插上线
       的第一帧不会从 LOW 跳一下。 */
    if (s_charging) {
        if (!s_charge_timer) {
            s_charge_step = battery_step_of(s_percent);
            s_charge_timer = lv_timer_create(charge_anim_cb, CHARGE_ANIM_MS, NULL);
        }
        battery_icon_apply(s_battery_icons[s_charge_step], CHARGE_COLOR);
        return;
    }

    /* 没在充：停掉动画，回到静态档位。 */
    if (s_charge_timer) {
        lv_timer_delete(s_charge_timer);
        s_charge_timer = NULL;
    }

    uint8_t step = battery_step_of(s_percent);
    /* percent < 0 是 PMIC 报「没检测到电池」（isBatteryConnect() 为假，和 USB 在
       不在无关）。仍然画最低档的字形，但用灰色而不是红色：读数不可信，报警红会
       把「没电池」谎报成「快没电了」。 */
    uint32_t color = 0xFFFFFF;
    if (s_percent < 0) {
        color = BATTERY_UNKNOWN_COLOR;
    }
    else if (step == 0) {
        color = BATTERY_LOW_COLOR;
    }
    battery_icon_apply(s_battery_icons[step], color);
}

static void brightness_cb(lv_event_t *e)
{
    lv_obj_t *slider = (lv_obj_t *)lv_event_get_target(e);
    /* 同步调用：面板亮度立刻跟手。svc 内部取的显示锁是递归的，而这里已经
       在 LVGL 任务里持有它，所以不会死锁。 */
    svc_settings_brightness_set((int)lv_slider_get_value(slider));
}

static const char *volume_icon(int value)
{
    return value == 0 ? UI_ICON_VOLUME_MUTE : value <= 50 ? UI_ICON_VOLUME_LOW : UI_ICON_VOLUME;
}

static void volume_icon_refresh(void)
{
    if (s_volume_slider)
        lv_label_set_text(lv_obj_get_child(s_volume_slider, 0), volume_icon(lv_slider_get_value(s_volume_slider)));
}

static void volume_cb(lv_event_t *e)
{
    lv_obj_t *slider = (lv_obj_t *)lv_event_get_target(e);
    svc_settings_volume_set((int)lv_slider_get_value(slider));
    volume_icon_refresh();
}

/* 面板通过回调请求导航，具体入口由 Home 装配。 */
static void transfer_cb(lv_event_t *e)
{
    (void)e;
    if (s_open_transfer) s_open_transfer();
}

static void power_cb(lv_event_t *e)
{
    (void)e;
    /* 不直接关机：关机不可撤销，而这个按钮就在下拉面板里，很容易蹭到。push 一页
       滑动确认（而不是 goto），✕ 取消时 lv_lib_pm_pop() 才能回到按下它的那一页。 */
    lv_lib_pm_push("shutdown");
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
    lv_obj_set_style_text_font(label, &ui_font_iconfont48, LV_PART_MAIN);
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
    lv_obj_set_style_text_font(label, &ui_font_iconfont48, LV_PART_MAIN);
    lv_obj_center(label);
    return btn;
}

lv_obj_t *ui_page_home_panel_create(lv_obj_t *content, void (*open_transfer)(void))
{
    if (!content) {
        return NULL;
    }
    s_open_transfer = open_transfer;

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

    /* checkable 先关掉：它现在是个导航按钮，按下去是翻页而不是开关。留着 checked
       态会在回到主页时显示成「蓝牙开着」，而那时射频其实是关的。 */
    make_icon_button(glass, BTN_TRANSFER_Y, UI_ICON_BLUETOOTH, transfer_cb, false);
    make_icon_button(glass, BTN_POWER_Y, UI_ICON_POWER, power_cb, false);

    s_brightness_slider = make_slider(glass, SLIDER_BRIGHT_X, 5, 100,
                svc_settings_brightness_get(), UI_ICON_BRIGHTNESS, brightness_cb);
    s_volume_slider = make_slider(glass, SLIDER_VOLUME_X, 0, 100,
                svc_settings_volume_get(), volume_icon(svc_settings_volume_get()), volume_cb);
    lv_obj_set_style_text_font(lv_obj_get_child(s_volume_slider, 0), &ui_font_volume48, LV_PART_MAIN);

    /* 电量：档位图标 + 百分比数字。图标的字形/颜色全部交给
       battery_icon_refresh()，这里只建控件、定位置，避免初值和刷新逻辑两处写。 */
    s_battery_icon = lv_label_create(glass);
    lv_obj_set_style_text_font(s_battery_icon, &ui_font_iconfont32, LV_PART_MAIN);
    lv_obj_set_align(s_battery_icon, LV_ALIGN_TOP_MID);
    lv_obj_set_x(s_battery_icon, BATTERY_ICON_X);
    lv_obj_set_y(s_battery_icon, BATTERY_ICON_Y);

    s_battery_label = lv_label_create(glass);
    s_battery_rendered = false;
    lv_label_set_text(s_battery_label, "--");
    lv_obj_set_style_text_color(s_battery_label, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    ui_apply_font(s_battery_label, UI_FONT_ROLE_BODY);
    lv_obj_set_align(s_battery_label, LV_ALIGN_TOP_MID);
    lv_obj_set_x(s_battery_label, BATTERY_LABEL_X);
    lv_obj_set_y(s_battery_label, BATTERY_Y);

    /* 建面板时同步读一次 PMIC：s_percent/s_charging 是静态的，上一次页面存活期
       间的值还在，但充电状态可能在两次之间变过。走 I2C 的开销在这里可以接受
       （每次开抽屉一次），正是 svc_power.h 里推荐这个函数的场景。读不到就沿用
       静态里的旧值，反正两条推送通道随后都会纠正它。 */
    svc_battery_t batt;
    if (svc_power_battery_get(&batt) == ESP_OK) {
        s_charging = batt.charging;
        ui_page_home_panel_set_battery(batt.percent);
    }
    else {
        ui_page_home_panel_set_battery(s_percent);
    }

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
    /* 缓存值相同不代表新建控件已画过；首次和页面重建必须刷新。 */
    if (s_battery_label && s_battery_rendered && percent == s_percent) return;
    /* 即使面板不在场也要记下来：下次建面板时 battery_icon_refresh() 就有值可用，
       不必再等一个轮询周期。 */
    s_percent = percent;

    if (!s_battery_label) {
        return;
    }
    /* -1 表示板上没装电池、只靠 USB 在跑（PMIC 的电量计给的哨兵值）。这是个
       合法状态而不是错误，所以显示成占位符而不是 "-1%"。判断放在这里而不是
       调用方：怎么显示是页面的事。 */
    if (percent < 0) {
        lv_label_set_text(s_battery_label, "--");
    }
    else {
        lv_label_set_text_fmt(s_battery_label, "%d%%", (int)percent);
    }
    s_battery_rendered = true;
    battery_icon_refresh();
}

void ui_page_home_panel_set_charging(bool charging)
{
    s_charging = charging;
    battery_icon_refresh();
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

void ui_page_home_panel_sync_settings(void)
{
    /* set_value 不发 VALUE_CHANGED，不会把同步操作当作用户拖动再写一次。 */
    if (s_brightness_slider)
        lv_slider_set_value(s_brightness_slider, svc_settings_brightness_get(), LV_ANIM_OFF);
    if (s_volume_slider)
        lv_slider_set_value(s_volume_slider, svc_settings_volume_get(), LV_ANIM_OFF);
    volume_icon_refresh();
}

void ui_page_home_panel_reset(void)
{
    s_open_transfer = NULL;
    /* 定时器不属于 screen，LVGL 不会跟着 screen 一起回收它，必须手删，否则
       下一次建面板会再起一个，回调还会去写已经被销毁的 label。 */
    if (s_charge_timer) {
        lv_timer_delete(s_charge_timer);
        s_charge_timer = NULL;
    }
    /* widget 随 screen 一起已被 LVGL 销毁，这里只清指针。
       s_percent/s_charging 刻意不清：它们是最近一次已知的硬件状态，不是控件，
       留着能让下次建面板一上来就画对。 */
    s_battery_label = NULL;
    s_battery_rendered = false;
    s_battery_icon = NULL;
    s_glass = NULL;
    s_brightness_slider = NULL;
    s_volume_slider = NULL;
}
