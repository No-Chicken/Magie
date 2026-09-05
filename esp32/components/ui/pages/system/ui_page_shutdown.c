#include "ui_page_shutdown.h"

#include "ui_helpers.h"
#include "ui_icons.h"
#include "ui_notify.h"
#include "svc_power.h"

#define TRACK_W             (330)
#define TRACK_H             (96)
#define TRACK_Y             (-30)         /* 轨道整体上移，给下方的 ✕ 留位置 */
#define TRACK_COLOR         (0xFF4D4D)

#define KNOB_SIZE           (80)
#define KNOB_PAD            ((TRACK_H - KNOB_SIZE) / 2)
/* 旋钮在轨道内的可行程：两端各留 KNOB_PAD 的边距。 */
#define KNOB_TRAVEL         (TRACK_W - KNOB_SIZE - 2 * KNOB_PAD)
/* 文字占旋钮右侧的固定可用区域，长度变化只影响换行，不影响视觉中心。 */
#define HINT_X              (KNOB_PAD + KNOB_SIZE + 8)
#define HINT_W              (TRACK_W - HINT_X - KNOB_PAD)

/* 松手时越过这个比例才算「确认关机」。取 0.9 而不是 1.0：手指到不了绝对末端，
   而这一步一旦判成功就关机了，宁可让最后几像素也算通过，也别让用户滑第二次。 */
#define COMMIT_RATIO_NUM    (9)
#define COMMIT_RATIO_DEN    (10)

#define CANCEL_SIZE         (72)
#define CANCEL_Y            (100)
#define SNAP_BACK_MS        (200)         /* 未越线时弹回左端的时长 */

static lv_obj_t *s_knob;
static lv_obj_t *s_hint;                  /* 轨道上的「滑动关机」，跟手淡出 */

/* 按下时手指与旋钮中心的偏移。存下来，拖动过程中一直减掉它，旋钮才不会在按下
   的那一帧「跳」到手指正下方。 */
static int32_t s_grab_dx;

/* 当前行程（0..KNOB_TRAVEL）。刻意自己存一份而不是回头读 lv_obj_get_x()：
   get_x() 给的是布局算完的真实坐标，含 align 基准和 padding，和这里要的「从左端
   滑出去多少」不是同一个量。 */
static int32_t s_travel;

/* 把行程写进控件：旋钮位置 + 提示文字的不透明度。两者由同一个值决定，所以只有
   这一个函数会动它们（拖动、弹回动画都调它）。 */
static void knob_apply(int32_t travel)
{
    if (!s_knob) {
        return;
    }
    s_travel = travel;
    lv_obj_set_x(s_knob, KNOB_PAD + travel);
    if (s_hint) {
        /* 越滑越淡：文字是给「还没开始滑」的人看的，滑到一半它就该让位给红轨道。 */
        lv_opa_t opa = (lv_opa_t)(LV_OPA_COVER - LV_OPA_COVER * travel / KNOB_TRAVEL);
        lv_obj_set_style_text_opa(s_hint, opa, LV_PART_MAIN);
    }
}

static void snap_back_cb(void *obj, int32_t v)
{
    (void)obj;
    knob_apply(v);
}

static void snap_back(void)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_knob);
    lv_anim_set_exec_cb(&a, snap_back_cb);
    lv_anim_set_values(&a, s_travel, 0);
    /* 时长按剩余距离缩放，短距离才不会慢得像卡住。 */
    lv_anim_set_duration(&a, (uint32_t)(SNAP_BACK_MS * s_travel / KNOB_TRAVEL) + 1);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

/* 手写拖拽而不是用 lv_slider：旋钮上要压关机图标、轨道上要压提示文字，而 slider
   的 KNOB 是伪元素（画出来的样式，不是对象），挂不了子 label。 */
static void knob_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }

    lv_point_t p;
    lv_indev_get_point(indev, &p);

    switch (code) {
    /* 只用手指位移，不做屏幕坐标 -> 父对象内容区的换算：按下时记下
       「手指 x 减当前行程」，之后行程就是「手指 x 减这个基准」。少一处要跟着
       align/padding 一起改的算术。 */
    case LV_EVENT_PRESSED:
        s_grab_dx = p.x - s_travel;
        break;
    case LV_EVENT_PRESSING: {
        int32_t travel = LV_CLAMP(0, p.x - s_grab_dx, KNOB_TRAVEL);
        knob_apply(travel);
        break;
    }
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        /* 越线就关机（svc_power_off() 不返回，所以后面的 snap_back 不会执行）。 */
        if (s_travel * COMMIT_RATIO_DEN >= KNOB_TRAVEL * COMMIT_RATIO_NUM) {
            svc_power_off();
        }
        snap_back();
        break;
    default:
        break;
    }
}

static void cancel_cb(lv_event_t *e)
{
    (void)e;
    lv_lib_pm_pop();
}

/* 圆形纯色按钮。轨道旋钮和 ✕ 都是它：两者只差尺寸、颜色和图标字号。
   用 lv_obj 而不是 lv_button —— 旋钮不能是按钮（按下要拖，不是点），
   而 ✕ 自己加 CLICKABLE 就够，省掉主题给 lv_button 挂的阴影和状态过渡。 */
static lv_obj_t *make_circle(lv_obj_t *parent, int32_t size, uint32_t color,
                             const char *icon, const lv_font_t *font)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_set_size(obj, size, size);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(obj, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(obj, 0, LV_PART_MAIN);
    ui_disable_transition(obj, LV_PART_MAIN);
    ui_disable_transition(obj, LV_PART_MAIN | LV_STATE_PRESSED);

    lv_obj_t *label = lv_label_create(obj);
    lv_label_set_text(label, icon);
    lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_center(label);
    /* 图标不吃触摸，否则按在旋钮图标上的那一下会被它截走，拖不动。 */
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

static void build(lv_obj_t *screen)
{
    ui_style_screen(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    /* 红胶囊轨道。它自己不可点：只有旋钮吃拖拽，点轨道空白处什么也不该发生
       （尤其不该「跳」过去关机）。 */
    lv_obj_t *track = lv_obj_create(screen);
    lv_obj_set_size(track, TRACK_W, TRACK_H);
    lv_obj_align(track, LV_ALIGN_CENTER, 0, TRACK_Y);
    lv_obj_remove_flag(track, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(track, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(track, lv_color_hex(TRACK_COLOR), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(track, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(track, 0, LV_PART_MAIN);

    /* 固定右侧文字区域、文本居中：短中文不会贴到最右，较长译文可以居中换行。 */
    s_hint = ui_i18n_label(track, LV_I18N_SLIDE_TO_POWER_OFF);
    lv_obj_set_style_text_color(s_hint, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_width(s_hint, HINT_W);
    lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(s_hint, LV_ALIGN_LEFT_MID, HINT_X, 0);

    /* 旋钮建在 track 里、用 LEFT_MID 对齐，knob_apply() 之后只改 x 偏移。
       白底红图标，和红轨道反色。 */
    s_knob = make_circle(track, KNOB_SIZE, 0xFFFFFF,
                         UI_ICON_POWER, &ui_font_iconfont48);
    lv_obj_set_style_text_color(lv_obj_get_child(s_knob, 0),
                                lv_color_hex(TRACK_COLOR), LV_PART_MAIN);
    lv_obj_set_align(s_knob, LV_ALIGN_LEFT_MID);
    lv_obj_add_flag(s_knob, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_knob, knob_event_cb, LV_EVENT_ALL, NULL);
    knob_apply(0);

    /* ✕ 取消。用 LVGL 自带的 symbol 而不是 iconfont：设计稿里的 ✕ 没有对应码点，
       而 LV_SYMBOL_* 就在 Montserrat 子集里，不必为一个叉号重新导出图标字体。 */
    lv_obj_t *cancel = make_circle(screen, CANCEL_SIZE, 0x808080,
                                  LV_SYMBOL_CLOSE, &lv_font_montserrat_28);
    lv_obj_align(cancel, LV_ALIGN_CENTER, 0, CANCEL_Y);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cancel, cancel_cb, LV_EVENT_CLICKED, NULL);
}

static void destroy(void)
{
    /* 控件随 screen 被 LVGL 销毁，这里只清指针。弹回动画绑在 s_knob 上，
       LVGL 会随对象一起删掉它，不用手动 lv_anim_delete()。 */
    s_knob = NULL;
    s_hint = NULL;
    s_travel = 0;
}

static void on_notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED && s_hint) {
        /* 切屏动画首帧之前 active 可能仍是旧页；按控件所属 screen 重译。 */
        ui_retranslate(lv_obj_get_screen(s_hint));
    }
}

const lv_lib_pm_page_t ui_page_shutdown = {
    .name = "shutdown",
    .build = build,
    .destroy = destroy,
    .on_notify = on_notify,
};
