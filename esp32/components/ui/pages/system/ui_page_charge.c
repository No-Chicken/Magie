#include "ui_page_charge.h"
#include "svc_apps_mic.h"

#include <string.h>
#include "ui_charge_ring.h"
#include "ui_helpers.h"
#include "ui_icons.h"

/* 底槽和电量环同半径：看得出还差多少。 */
#define TRACK_SIZE          (460)
#define TRACK_WIDTH         (8)
#define TRACK_COLOR         (0x2C2C2E)

/* 呼吸动画：一个来回 2.4 s（正反各 1.2 s），只推 text_opa 一个属性。
   真正的辉光要对字形做高斯模糊，而 CONFIG_LV_DRAW_SW_SHADOW_CACHE_SIZE=0 意味着
   那得每帧重算，这块板子付不起；改不透明度只多一次 76x124 的 blend。
   下限刻意不到 0：闪电完全消失一次，看起来是「闪了一下」而不是「在呼吸」。 */
#define BREATH_MS           (1200)
#define BOLT_OPA_MIN        (90)
#define BOLT_OPA_MAX        (255)

#define SWEEP_MS            (500)
/* 充电中每 4 秒流过一次脉冲；其余时间环完全静止，不产生重绘。 */
#define PULSE_PERIOD_MS     (4000)
#define PULSE_MS            (900)

/* 变暗和熄屏靠内容本身：AMOLED 的黑色像素不发光，不必动硬件亮度。 */
#define DIM_AFTER_MS        (30U * 1000U)
#define OFF_AFTER_MS        (10U * 60U * 1000U)
#define WATCH_PERIOD_MS     (500)
#define DIM_OPA             (LV_OPA_50 - 13)   /* 约 45% */
#define DIM_BOLT_OPA        (LV_OPA_30)
/* 防烧屏只移动闪电：环外沿离屏幕边只有 3 px，移动环会被切掉。 */
#define SHIFT_PERIOD_MS     (60U * 1000U)
#define SHIFT_PX            (3)

typedef enum { PHASE_ACTIVE, PHASE_DIM, PHASE_OFF } page_phase_t;

static lv_obj_t *s_stage;
static lv_obj_t *s_track;
static ui_charge_ring_t s_ring;
static lv_obj_t *s_bolt;
static lv_timer_t *s_watch;

/* 最近一次已知的电量和充电状态。和面板同理：两者来自不同通道（百分比走快照
   轮询，充电走广播），环要同时看这两个值，所以各存一份，谁先到都能算对。
   静态存活跨页面，下次进来一上来就画对。 */
static int32_t s_percent_value = -1;
static bool    s_charging;
static bool    s_full;

static page_phase_t s_phase;
static uint32_t s_entered_tick;
static int32_t s_sweep;     /* 入场扫开进度，0..SWEEP_MS */
static int32_t s_shown_half;
static uint32_t s_shown_color;

static int32_t target_half(void)
{
    return s_full ? UI_CHARGE_RING_FULL_DEG : ui_charge_ring_half_deg(s_percent_value);
}

static uint32_t target_color(void)
{
    return ui_charge_ring_color(s_full ? 100 : s_percent_value);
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

static void pulse_cb(void *obj, int32_t t)
{
    (void)obj;
    if (!s_bolt) {
        return;
    }
    if (t < PULSE_MS) {
        ui_charge_ring_pulse_at(&s_ring, target_half(), target_color(), t * 1024 / PULSE_MS);
    } else {
        ui_charge_ring_set_pulse(&s_ring, 0, 0, 0, LV_OPA_TRANSP);
    }
}

static void motion_start(void)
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

    lv_anim_init(&a);
    lv_anim_set_var(&a, s_bolt);
    lv_anim_set_exec_cb(&a, pulse_cb);
    lv_anim_set_values(&a, 0, PULSE_PERIOD_MS);
    lv_anim_set_duration(&a, PULSE_PERIOD_MS);
    lv_anim_set_delay(&a, SWEEP_MS);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

static void motion_stop(lv_opa_t bolt_opa)
{
    /* 停掉之后摆回固定亮度。不这么做的话动画会停在被打断的那一帧上，亮度是随机的。 */
    lv_anim_delete(s_bolt, breath_cb);
    lv_anim_delete(s_bolt, pulse_cb);
    ui_charge_ring_set_pulse(&s_ring, 0, 0, 0, LV_OPA_TRANSP);
    lv_obj_set_style_text_opa(s_bolt, bolt_opa, LV_PART_MAIN);
}

static void draw_ring(void)
{
    int32_t half = LV_MAX(target_half() * s_sweep / SWEEP_MS, 1);
    uint32_t color = target_color();
    /* 轮询每 50 ms 进来一次，没变化时不碰样式，否则环每帧都要重绘。 */
    if (half == s_shown_half && color == s_shown_color) {
        return;
    }
    s_shown_half = half;
    s_shown_color = color;
    bool dim = s_phase != PHASE_ACTIVE;
    ui_charge_ring_set(&s_ring, half, color, dim ? DIM_OPA : LV_OPA_COVER, dim ? LV_OPA_30 : LV_OPA_COVER);
}

/* 由 percent / charging 重算整页该长什么样。setter 都调它，所以「谁先到」不影响
   结果。页面上没有文字，电量全靠环的长度和颜色表达。 */
static void refresh(void)
{
    if (!s_bolt) {
        return;
    }

    /* percent < 0 是 PMIC 报「没检测到电池」，这时环按最短画。 */
    draw_ring();

    /* 闪电和环同色：颜色在这一页只表达一件事——电量高低。 */
    lv_obj_set_style_text_color(s_bolt, lv_color_hex(target_color()), LV_PART_MAIN);

    if (s_phase != PHASE_ACTIVE) {
        motion_stop(DIM_BOLT_OPA);
    } else if (s_charging) {
        motion_start();
    } else {
        motion_stop(LV_OPA_COVER);
    }
}

static void sweep_cb(void *obj, int32_t v)
{
    (void)obj;
    s_sweep = v;
    if (s_bolt) {
        draw_ring();
    }
}

static void set_phase(page_phase_t phase)
{
    if (phase == s_phase) {
        return;
    }
    s_phase = phase;
    svc_apps_mic_screen_block(phase == PHASE_OFF);
    s_shown_half = -1;
    lv_obj_set_flag(s_stage, LV_OBJ_FLAG_HIDDEN, phase == PHASE_OFF);
    lv_obj_set_style_arc_opa(s_track, phase == PHASE_ACTIVE ? LV_OPA_COVER : DIM_OPA, LV_PART_MAIN);
    refresh();
}

/* 阶段完全由空闲时间算出，所以触摸唤醒不需要单独的事件。 */
static void watch_cb(lv_timer_t *t)
{
    (void)t;
    /* 进页时可能已经静置很久，从进页时刻算起，否则一进来就是暗的。 */
    uint32_t idle = LV_MIN(lv_display_get_inactive_time(NULL), lv_tick_elaps(s_entered_tick));
    set_phase(idle >= OFF_AFTER_MS ? PHASE_OFF : idle >= DIM_AFTER_MS ? PHASE_DIM : PHASE_ACTIVE);
    int32_t shift = s_phase == PHASE_ACTIVE ? 0
                  : (idle / SHIFT_PERIOD_MS) & 1U ? SHIFT_PX : -SHIFT_PX;
    lv_obj_set_style_translate_x(s_bolt, shift, LV_PART_MAIN);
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

esp_err_t ui_page_charge_enter(void)
{
    const char *current = lv_lib_pm_current();
    /* 重复状态广播不能额外压栈。 */
    if (current && strcmp(current, "charge") == 0) {
        return ESP_OK;
    }
    return lv_lib_pm_push("charge");
}

void ui_page_charge_back(lv_lib_pm_dir_t dir)
{
    const char *current = lv_lib_pm_current();
    if (!current || strcmp(current, "charge") != 0) {
        return;
    }
    /* 空闲进入是一次展示状态重置，goto 会同时清掉旧页面返回栈。 */
    lv_lib_pm_goto_dir("home", dir);
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    /* 手势挂在 screen 上，所以 screen 必须可点击（hit test 的第一道门）。 */
    lv_obj_add_flag(screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen, gesture_cb, LV_EVENT_GESTURE, NULL);

    /* 所有内容放进一个容器，熄屏时整体隐藏；不吃触摸，手势才能冒泡到 screen。 */
    s_stage = lv_obj_create(screen);
    lv_obj_remove_style_all(s_stage);
    lv_obj_set_size(s_stage, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_stage, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_track = lv_arc_create(s_stage);
    lv_obj_set_size(s_track, TRACK_SIZE, TRACK_SIZE);
    lv_obj_center(s_track);
    lv_arc_set_bg_angles(s_track, 0, 360);
    lv_obj_remove_style(s_track, NULL, LV_PART_KNOB);
    lv_obj_remove_style(s_track, NULL, LV_PART_INDICATOR);
    lv_obj_remove_flag(s_track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(s_track, 0, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_track, TRACK_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_track, lv_color_hex(TRACK_COLOR), LV_PART_MAIN);

    ui_charge_ring_create(&s_ring, s_stage);

    /* 闪电图标与充电环共用屏幕几何中心。 */
    s_bolt = lv_label_create(s_stage);
    lv_label_set_text(s_bolt, UI_ICON_CHARGE);
    lv_obj_set_style_text_font(s_bolt, &ui_font_iconfont128, LV_PART_MAIN);
    lv_obj_center(s_bolt);
    lv_obj_remove_flag(s_bolt, LV_OBJ_FLAG_CLICKABLE);

    s_phase = PHASE_ACTIVE;
    s_entered_tick = lv_tick_get();
    s_sweep = 0;
    s_shown_half = -1;
    refresh();

    /* 入场自己扫开一次：插线环这时早已结束，没有东西可以衔接。 */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_track);
    lv_anim_set_exec_cb(&a, sweep_cb);
    lv_anim_set_values(&a, 0, SWEEP_MS);
    lv_anim_set_duration(&a, SWEEP_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);

    s_watch = lv_timer_create(watch_cb, WATCH_PERIOD_MS, NULL);
}

void ui_page_charge_set_battery(int32_t percent)
{
    /* 即使页面不在场也记下来：下次进来 refresh() 就有值可用，不必等一个轮询周期。 */
    s_percent_value = percent;
    refresh();
}

void ui_page_charge_set_charging(bool charging, bool full)
{
    s_charging = charging;
    s_full = full;
    refresh();
}

static void destroy(void)
{
    if (s_phase == PHASE_OFF) svc_apps_mic_screen_block(false);
    /* 动画的 var 是本页对象，LVGL 销毁 screen 时会连带删掉，这里只清指针和自有 timer。
       s_percent_value/s_charging/s_full 刻意不清：它们是最近一次已知的硬件状态。 */
    if (s_watch) {
        lv_timer_delete(s_watch);
        s_watch = NULL;
    }
    s_stage = NULL;
    s_track = NULL;
    s_bolt = NULL;
    s_ring = (ui_charge_ring_t){0};
}

/* 没有 on_notify：这一页上没有一个字，切语言不需要重刷任何东西。 */
const lv_lib_pm_page_t ui_page_charge = {
    .name = "charge",
    .build = build,
    .destroy = destroy,
};
