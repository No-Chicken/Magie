#include "ui_page_charge.h"

#include <string.h>
#include "ui_helpers.h"
#include "ui_icons.h"

/* 环。466 圆屏上留 30px 边距，环本身 RING_WIDTH 粗 —— 再粗就压到中间的闪电了。 */
#define RING_SIZE           (406)
#define RING_WIDTH          (15)
/* 12 点开口向上、顺时针一整圈。lv_arc 的 0° 在 3 点方向，所以起点要 -90°。 */
#define RING_START_ANGLE    (270)

/* 环的颜色按电量分三档，阈值和面板电池图标共用一套（见 ui_page_home_panel.c 的
   BATTERY_LOW_PERCENT）：那边低于 25% 转红，这里也一样，否则同一块电量在两个
   页面上会得到两种说法。刻意不做红->黄->绿的连续渐变：分段跳色才和面板的
   三档语言对得上。 */
#define RING_LOW_PERCENT    (25)
#define RING_MID_PERCENT    (50)
#define RING_COLOR_LOW      (0xFF3B30)
#define RING_COLOR_MID      (0xFFCC00)
#define RING_COLOR_HIGH     (0x36FE34)
#define RING_BG_COLOR       (0x2C2C2E)   /* 没充到的那一段：深灰底槽 */

/* 呼吸动画：一个来回 2.4 s（正反各 1.2 s），只推 text_opa 一个属性。
   真正的辉光要对字形做高斯模糊，而 CONFIG_LV_DRAW_SW_SHADOW_CACHE_SIZE=0 意味着
   那得每帧重算，这块板子付不起；改不透明度只多一次 76x124 的 blend。
   下限刻意不到 0：闪电完全消失一次，看起来是「闪了一下」而不是「在呼吸」。 */
#define BREATH_MS           (1200)
#define BOLT_OPA_MIN        (90)
#define BOLT_OPA_MAX        (255)

static lv_obj_t *s_ring;
static lv_obj_t *s_bolt;

/* 最近一次已知的电量和充电状态。和面板同理：两者来自不同通道（百分比走快照
   轮询，充电走广播），图标/环要同时看这两个值，所以各存一份，谁先到都能算对。
   静态存活跨页面，下次进来一上来就画对。 */
static int32_t s_percent_value = -1;
static bool    s_charging;
static bool    s_entered_from_idle;

static uint32_t ring_color_of(int32_t percent)
{
    if (percent < RING_LOW_PERCENT) return RING_COLOR_LOW;
    if (percent < RING_MID_PERCENT) return RING_COLOR_MID;
    return RING_COLOR_HIGH;
}

/* 呼吸动画的一步。只写 text_opa 一个属性，不动布局、不换字形，所以不触发
   重新布局，每帧只多一次图标区域的重绘。 */
static void breath_cb(void *obj, int32_t v)
{
    (void)obj;
    if (!s_bolt) {
        return;
    }
    lv_obj_set_style_text_opa(s_bolt, (lv_opa_t)v, LV_PART_MAIN);
}

static void breath_start(void)
{
    /* 幂等：refresh() 每次轮询都会走到这里，而重新 lv_anim_start() 会把进度打回
       起点，看上去就是每 5 s 闪一下。已经在跑就什么都不做。 */
    if (lv_anim_get(s_bolt, breath_cb)) {
        return;
    }

    lv_anim_t a;
    lv_anim_init(&a);
    /* var 绑到 s_bolt：LVGL 删除对象时会连带删掉以它为 var 的动画
       （lv_obj_delete 走 lv_anim_delete(obj, NULL)），所以 destroy() 里不用手删。 */
    lv_anim_set_var(&a, s_bolt);
    lv_anim_set_exec_cb(&a, breath_cb);
    lv_anim_set_values(&a, BOLT_OPA_MIN, BOLT_OPA_MAX);
    lv_anim_set_duration(&a, BREATH_MS);
    /* 反向段而不是重复正向段：亮到顶再突然回到最暗会看见一次跳变。 */
    lv_anim_set_reverse_duration(&a, BREATH_MS);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void breath_stop(void)
{
    /* 停掉之后摆回实心。不这么做的话动画会停在被打断的那一帧上，亮度是随机的。 */
    lv_anim_delete(s_bolt, breath_cb);
    if (s_bolt) {
        lv_obj_set_style_text_opa(s_bolt, LV_OPA_COVER, LV_PART_MAIN);
    }
}

/* 由 percent / charging 两个输入重算整页该长什么样。两个 setter 都调它，所以
   「谁先到」不影响结果。页面上没有文字，电量全靠环的长度和颜色表达。 */
static void refresh(void)
{
    if (!s_ring) {
        return;
    }

    /* percent < 0 是 PMIC 报「没检测到电池」。这一页是靠 USB 进来的，所以
       「插着线但没装电池」是真实可能的状态：当 0 处理，环画空。 */
    int32_t percent = s_percent_value < 0 ? 0 : s_percent_value;

    lv_arc_set_value(s_ring, percent);
    lv_obj_set_style_arc_color(s_ring, lv_color_hex(ring_color_of(percent)),
                               LV_PART_INDICATOR);

    /* 闪电和环同色：颜色在这一页只表达一件事——电量高低。 */
    lv_obj_set_style_text_color(s_bolt, lv_color_hex(ring_color_of(percent)),
                                LV_PART_MAIN);

    /* 呼吸只在真的在充时跑。线还插着但不再充 = 充满了，那时闪电定住不动
       （拔线的话这一页已经被 pop 掉了）—— 这是页面上唯一区分两者的信号。 */
    if (s_charging) {
        breath_start();
    } else {
        breath_stop();
    }
}

/* 左滑或右滑退出。两个方向都收：这一页是被动弹出来的，用户的诉求是「让我出去」，
   分左右只会让一半的尝试没反应。
   但动画方向要跟着手指：左滑就让画面往左走，右滑往右走。不传方向的话 pop 恒定
   向右，左滑时画面朝手指的反方向跑，手感是错的。 */
static void gesture_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_dir_t gesture = lv_indev_get_gesture_dir(indev);
    if (gesture != LV_DIR_LEFT && gesture != LV_DIR_RIGHT) {
        return;
    }
    lv_lib_pm_dir_t dir = (gesture == LV_DIR_LEFT) ? LV_LIB_PM_DIR_LEFT
                                                   : LV_LIB_PM_DIR_RIGHT;
    ui_page_charge_back(dir);
}

esp_err_t ui_page_charge_enter(bool idle)
{
    const char *current = lv_lib_pm_current();
    /* 重复状态广播不能额外压栈，也不能把原来的进入原因覆盖掉。 */
    if (current && strcmp(current, "charge") == 0) {
        return ESP_OK;
    }
    esp_err_t err = lv_lib_pm_push("charge");
    if (err == ESP_OK) {
        s_entered_from_idle = idle;
    }
    return err;
}

void ui_page_charge_back(lv_lib_pm_dir_t dir)
{
    const char *current = lv_lib_pm_current();
    if (!current || strcmp(current, "charge") != 0) {
        return;
    }
    /* 空闲进入是一次展示状态重置，goto 会同时清掉旧页面返回栈。
       插线进入仍保留 push/pop 语义，回到插线前页面。 */
    if (s_entered_from_idle || !lv_lib_pm_can_pop()) {
        lv_lib_pm_goto_dir("home", dir);
    } else {
        lv_lib_pm_pop_dir(dir);
    }
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    /* 手势挂在 screen 上，所以 screen 必须可点击（hit test 的第一道门）。 */
    lv_obj_add_flag(screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen, gesture_cb, LV_EVENT_GESTURE, NULL);

    /* 环。lv_arc 默认是个可拖的控件，这里只当进度指示用，所以摘掉 KNOB 和
       CLICKABLE —— 否则拖它会改电量读数，而且会截走退出手势。 */
    s_ring = lv_arc_create(screen);
    lv_obj_set_size(s_ring, RING_SIZE, RING_SIZE);
    lv_obj_center(s_ring);
    lv_arc_set_rotation(s_ring, RING_START_ANGLE);
    lv_arc_set_bg_angles(s_ring, 0, 360);
    lv_arc_set_range(s_ring, 0, 100);
    lv_obj_remove_style(s_ring, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_set_style_arc_width(s_ring, RING_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_ring, lv_color_hex(RING_BG_COLOR), LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_ring, RING_WIDTH, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_ring, true, LV_PART_INDICATOR);

    /* 大号闪电，正中间。整页只有它和环两个东西，所以它是几何中心，不再偏上。 */
    s_bolt = lv_label_create(screen);
    lv_label_set_text(s_bolt, UI_ICON_CHARGE);
    lv_obj_set_style_text_font(s_bolt, &ui_font_iconfont128, LV_PART_MAIN);
    lv_obj_center(s_bolt);
    /* 不吃触摸：左右滑要能冒泡到 screen 上的手势回调。 */
    lv_obj_remove_flag(s_bolt, LV_OBJ_FLAG_CLICKABLE);

    refresh();
}

void ui_page_charge_set_battery(int32_t percent)
{
    /* 即使页面不在场也记下来：下次进来 refresh() 就有值可用，不必等一个轮询周期。 */
    s_percent_value = percent;
    refresh();
}

void ui_page_charge_set_charging(bool charging)
{
    s_charging = charging;
    refresh();
}

static void destroy(void)
{
    /* 呼吸动画的 var 是 s_bolt，LVGL 销毁 screen 时会连带删掉它，这里只清指针。
       s_percent_value/s_charging 刻意不清：它们是最近一次已知的硬件状态。 */
    s_ring = NULL;
    s_bolt = NULL;
}

/* 没有 on_notify：这一页上没有一个字，切语言不需要重刷任何东西。 */
const lv_lib_pm_page_t ui_page_charge = {
    .name = "charge",
    .build = build,
    .destroy = destroy,
};
