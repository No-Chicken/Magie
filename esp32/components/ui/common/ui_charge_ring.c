#include "ui_charge_ring.h"

/* 阈值和面板电池图标共用一套（见 ui_page_home_panel.c 的 BATTERY_LOW_PERCENT）。
   刻意分段跳色：连续渐变和面板的三档语言对不上。 */
#define RING_LOW_PERCENT    (25)
#define RING_MID_PERCENT    (50)
#define RING_COLOR_LOW      (0xFF3B30)
#define RING_COLOR_MID      (0xFFCC00)
#define RING_COLOR_HIGH     (0x36FE34)
#define RING_MIN_DEG        (10)

/* 所有层共用中心半径：错开半径的话，光晕会变成几条硬边色带。
   板上阴影缓存为 0，实时模糊付不起，光晕靠半透明同心弧叠出来。 */
#define RING_RADIUS         (226)
#define CORE_WIDTH          (8)
#define PULSE_WIDTH         (12)
#define PULSE_LENGTH_DEG    (26)
#define TIP_LENGTH_DEG      (6)
/* lv_arc 的 0° 在 3 点方向、顺时针为正，底部是 90°。 */
#define BOTTOM_DEG          (90)

/* 插线时间线（ms）。 */
#define SPARK_MS            (140)
#define SWEEP_END_MS        (640)
#define TIP_END_MS          (760)
#define PULSE_MS            (600)
#define PULSE_END_MS        (1840)
#define FADE_START_MS       (2000)
#define FADE_END_MS         (2500)
#define LOCK_FADE_IN_MS     (300)
/* 充满时间线（ms）。 */
#define FULL_SWEEP_MS       (700)
#define FULL_FLASH_END_MS   (1500)
#define FULL_FADE_START_MS  (1900)
#define FULL_FADE_END_MS    (2400)
#define DISMISS_MS          (200)

#define EASE_ONE            (1024)

typedef enum { MODE_INSERT, MODE_LOCKED, MODE_FULL, MODE_DISMISS } ring_mode_t;

static const struct { int32_t width; lv_opa_t opa; } s_glow_layers[UI_CHARGE_RING_GLOWS] = {
    {40, 15}, {26, 33}, {14, 66},
};

static lv_obj_t *s_root;
static ui_charge_ring_t s_ring;
static ring_mode_t s_mode;
static int32_t s_half;
static uint32_t s_color;
static lv_opa_t s_fade;     /* 最近一帧的整体不透明度，拔线从这里接着淡出。 */
static int32_t s_shown_half;
static int32_t s_shown_glow;

uint32_t ui_charge_ring_color(int32_t percent)
{
    if (percent < RING_LOW_PERCENT) return RING_COLOR_LOW;
    if (percent < RING_MID_PERCENT) return RING_COLOR_MID;
    return RING_COLOR_HIGH;
}

int32_t ui_charge_ring_half_deg(int32_t percent)
{
    int32_t half = LV_CLAMP(0, percent, 100) * UI_CHARGE_RING_FULL_DEG / 100;
    return LV_MAX(half, RING_MIN_DEG);
}

static int32_t ease_out(int32_t x)
{
    int32_t rest = EASE_ONE - x;
    return EASE_ONE - rest * rest / EASE_ONE * rest / EASE_ONE;
}

static int32_t ease_in_out(int32_t x)
{
    if (x < EASE_ONE / 2) return 2 * x * x / EASE_ONE;
    int32_t rest = EASE_ONE - x;
    return EASE_ONE - 2 * rest * rest / EASE_ONE;
}

static int32_t progress_of(int32_t t, int32_t begin, int32_t end)
{
    return LV_CLAMP(0, (t - begin) * EASE_ONE / (end - begin), EASE_ONE);
}

static lv_obj_t *arc_create(lv_obj_t *parent, int32_t width)
{
    lv_obj_t *arc = lv_arc_create(parent);
    /* 外接圆 = 中心半径 + 半宽，这样各层的中心线都落在同一个半径上。 */
    lv_obj_set_size(arc, 2 * RING_RADIUS + width, 2 * RING_RADIUS + width);
    lv_obj_center(arc);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_remove_style(arc, NULL, LV_PART_INDICATOR);
    /* lv_arc 默认可拖，这里只画东西：不摘掉会截走下层页面的触摸。 */
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(arc, 0, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, width, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);
    return arc;
}

void ui_charge_ring_create(ui_charge_ring_t *ring, lv_obj_t *parent)
{
    for (int i = 0; i < UI_CHARGE_RING_GLOWS; i++) {
        ring->glow[i] = arc_create(parent, s_glow_layers[i].width);
    }
    ring->core = arc_create(parent, CORE_WIDTH);
    ring->pulse[0] = arc_create(parent, PULSE_WIDTH);
    ring->pulse[1] = arc_create(parent, PULSE_WIDTH);
    lv_obj_add_flag(ring->pulse[0], LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ring->pulse[1], LV_OBJ_FLAG_HIDDEN);
}

static int32_t wrap_deg(int32_t deg)
{
    return (deg + 360) % 360;
}

static void arc_set_span(lv_obj_t *arc, int32_t half_deg)
{
    if (half_deg >= UI_CHARGE_RING_FULL_DEG) {
        lv_arc_set_bg_angles(arc, 0, 360);
    } else {
        lv_arc_set_bg_angles(arc, wrap_deg(BOTTOM_DEG - half_deg), wrap_deg(BOTTOM_DEG + half_deg));
    }
}

void ui_charge_ring_set(const ui_charge_ring_t *ring, int32_t half_deg, uint32_t color,
                        lv_opa_t core_opa, lv_opa_t glow_opa)
{
    lv_color_t c = lv_color_hex(color);
    for (int i = 0; i < UI_CHARGE_RING_GLOWS; i++) {
        arc_set_span(ring->glow[i], half_deg);
        lv_obj_set_style_arc_color(ring->glow[i], c, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(ring->glow[i],
                                 (lv_opa_t)(s_glow_layers[i].opa * glow_opa / LV_OPA_COVER), LV_PART_MAIN);
    }
    arc_set_span(ring->core, half_deg);
    lv_obj_set_style_arc_color(ring->core, c, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(ring->core, core_opa, LV_PART_MAIN);
}

void ui_charge_ring_set_pulse(const ui_charge_ring_t *ring, int32_t from_deg, int32_t to_deg,
                              uint32_t color, lv_opa_t opa)
{
    if (opa == LV_OPA_TRANSP || to_deg <= from_deg) {
        lv_obj_add_flag(ring->pulse[0], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ring->pulse[1], LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_color_t c = lv_color_mix(lv_color_white(), lv_color_hex(color), LV_OPA_60);
    lv_arc_set_bg_angles(ring->pulse[0], wrap_deg(BOTTOM_DEG - to_deg), wrap_deg(BOTTOM_DEG - from_deg));
    lv_arc_set_bg_angles(ring->pulse[1], wrap_deg(BOTTOM_DEG + from_deg), wrap_deg(BOTTOM_DEG + to_deg));
    for (int i = 0; i < 2; i++) {
        lv_obj_set_style_arc_color(ring->pulse[i], c, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(ring->pulse[i], opa, LV_PART_MAIN);
        lv_obj_remove_flag(ring->pulse[i], LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_charge_ring_pulse_at(const ui_charge_ring_t *ring, int32_t half_deg, uint32_t color,
                             int32_t progress)
{
    int32_t head = ease_in_out(progress) * half_deg / EASE_ONE;
    /* 两头淡：起止处不突然出现或消失。 */
    int32_t opa = lv_trigo_sin((int16_t)(progress * 180 / EASE_ONE)) * LV_OPA_90 / LV_TRIGO_SIN_MAX;
    ui_charge_ring_set_pulse(ring, LV_MAX(head - PULSE_LENGTH_DEG, 0), head, color, (lv_opa_t)opa);
}

static lv_opa_t fade_of(int32_t t, int32_t begin, int32_t end)
{
    return (lv_opa_t)(LV_OPA_COVER * (EASE_ONE - progress_of(t, begin, end)) / EASE_ONE);
}

/* 长度和光晕不变时跳过：重设样式会让整个外接矩形重绘，脉冲段因此才便宜。 */
static void show(int32_t half, lv_opa_t core_opa, lv_opa_t glow_opa)
{
    int32_t key = core_opa << 8 | glow_opa;
    if (half == s_shown_half && key == s_shown_glow) return;
    s_shown_half = half;
    s_shown_glow = key;
    ui_charge_ring_set(&s_ring, half, s_color, core_opa, glow_opa);
}

static void step_insert(int32_t t)
{
    s_fade = fade_of(t, FADE_START_MS, FADE_END_MS);
    if (t < SPARK_MS) {
        /* 接入点：两个圆头叠成底部一个亮点，光晕随之长大。 */
        show(1, LV_OPA_COVER, (lv_opa_t)(LV_OPA_COVER * progress_of(t, 0, SPARK_MS) / EASE_ONE));
        return;
    }
    int32_t half = LV_MAX(s_half * ease_out(progress_of(t, SPARK_MS, SWEEP_END_MS)) / EASE_ONE, 1);
    show(half, s_fade, s_fade);
    if (t < TIP_END_MS) {
        /* 扫开时两端的亮头，眼睛靠它跟上方向。 */
        ui_charge_ring_set_pulse(&s_ring, half - TIP_LENGTH_DEG, half, s_color, LV_OPA_90);
    } else if (t >= SWEEP_END_MS && t < PULSE_END_MS) {
        ui_charge_ring_pulse_at(&s_ring, s_half, s_color,
                                (t - SWEEP_END_MS) % PULSE_MS * EASE_ONE / PULSE_MS);
    } else {
        ui_charge_ring_set_pulse(&s_ring, 0, 0, s_color, LV_OPA_TRANSP);
    }
}

static void step_locked(int32_t t)
{
    s_fade = t < LOCK_FADE_IN_MS ? (lv_opa_t)(LV_OPA_COVER * progress_of(t, 0, LOCK_FADE_IN_MS) / EASE_ONE)
                                 : fade_of(t, FADE_START_MS, FADE_END_MS);
    show(s_half, s_fade, s_fade);
}

static void step_full(int32_t t)
{
    s_fade = fade_of(t, FULL_FADE_START_MS, FULL_FADE_END_MS);
    int32_t half = ease_out(progress_of(t, 0, FULL_SWEEP_MS)) * UI_CHARGE_RING_FULL_DEG / EASE_ONE;
    show(LV_MAX(half, 1), s_fade, s_fade);
    if (t > FULL_SWEEP_MS && t < FULL_FLASH_END_MS) {
        /* 合拢后亮一下，表示这次是真的满了。 */
        int32_t x = progress_of(t, FULL_SWEEP_MS, FULL_FLASH_END_MS);
        lv_obj_set_style_arc_opa(s_ring.glow[1],
                                 (lv_opa_t)(40 + 70 * lv_trigo_sin((int16_t)(x * 180 / EASE_ONE)) / LV_TRIGO_SIN_MAX),
                                 LV_PART_MAIN);
    }
}

static void step_cb(void *var, int32_t t)
{
    (void)var;
    if (!s_root) return;
    switch (s_mode) {
    case MODE_INSERT: step_insert(t); break;
    case MODE_LOCKED: step_locked(t); break;
    case MODE_FULL:   step_full(t);   break;
    case MODE_DISMISS: break;
    }
}

static void dismiss_cb(void *var, int32_t t)
{
    (void)var;
    if (!s_root) return;
    lv_opa_t opa = (lv_opa_t)(s_fade * (DISMISS_MS - t) / DISMISS_MS);
    show(s_shown_half, opa, opa);
}

static void finished_cb(lv_anim_t *a)
{
    (void)a;
    ui_charge_ring_stop();
}

static void anim_start(lv_anim_exec_xcb_t exec, int32_t duration)
{
    lv_anim_t a;
    lv_anim_init(&a);
    /* var 绑到 s_root：删除对象时 LVGL 会连带删掉动画。 */
    lv_anim_set_var(&a, s_root);
    lv_anim_set_exec_cb(&a, exec);
    lv_anim_set_values(&a, 0, duration);
    lv_anim_set_duration(&a, (uint32_t)duration);
    lv_anim_set_completed_cb(&a, finished_cb);
    lv_anim_start(&a);
}

static void play(ring_mode_t mode, int32_t half, uint32_t color, int32_t duration)
{
    /* 快速插拔：新的替换旧的，不叠加。 */
    ui_charge_ring_stop();
    s_root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    ui_charge_ring_create(&s_ring, s_root);
    s_mode = mode;
    s_half = half;
    s_color = color;
    s_fade = LV_OPA_TRANSP;
    s_shown_half = -1;
    s_shown_glow = -1;
    show(1, LV_OPA_TRANSP, LV_OPA_TRANSP);
    anim_start(step_cb, duration);
}

void ui_charge_ring_play(int32_t percent, bool locked)
{
    if (percent < 0) return;
    play(locked ? MODE_LOCKED : MODE_INSERT, ui_charge_ring_half_deg(percent),
         ui_charge_ring_color(percent), FADE_END_MS);
}

void ui_charge_ring_play_full(void)
{
    play(MODE_FULL, UI_CHARGE_RING_FULL_DEG, RING_COLOR_HIGH, FULL_FADE_END_MS);
}

void ui_charge_ring_dismiss(void)
{
    if (!s_root || s_mode == MODE_DISMISS) return;
    lv_anim_delete(s_root, NULL);
    s_mode = MODE_DISMISS;
    ui_charge_ring_set_pulse(&s_ring, 0, 0, s_color, LV_OPA_TRANSP);
    anim_start(dismiss_cb, DISMISS_MS);
}

void ui_charge_ring_stop(void)
{
    if (!s_root) return;
    lv_obj_t *root = s_root;
    s_root = NULL;
    /* 可能正从 root 的动画完成回调里进来，延后删除才安全。 */
    lv_obj_delete_async(root);
}

bool ui_charge_ring_active(void)
{
    return s_root != NULL;
}
