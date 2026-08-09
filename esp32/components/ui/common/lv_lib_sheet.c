#include "lv_lib_sheet.h"

/*
 * 上下文挂在抽屉对象的 user_data 上（LVGL 的惯用做法），随 LV_EVENT_DELETE
 * 释放，所以调用方不需要手动清理——页面切换时 screen 连子对象一起被删，
 * 抽屉的上下文跟着一起没。删除时还会顺手把挂在 parent 上的四个手势回调摘掉
 * （见 sheet_delete_cb），这样单独 lv_obj_del(sheet) 而 parent 还活着时也不会
 * 留下悬空指针。
 *
 * 注意 common/ui_helpers.c 的 ui_retranslate() 会遍历整棵树看 user_data；它
 * 用 lv_obj_check_type() 只认 label，所以这里的上下文指针不会被误解成 i18n
 * 标签（见该文件顶部关于 user_data 所有权的注释）。
 */
typedef struct {
    lv_obj_t                *content;
    int32_t                  height;
    bool                     open;          /*!< 目标状态（动画中就是动画终点） */
    bool                     pressing;      /*!< 手指还在屏幕上 */
    bool                     axis_locked;   /*!< 本次手势的轴已确定 */
    bool                     vertical;      /*!< axis_locked 为 true 时有效 */
    lv_point_t               press_point;   /*!< 按下时的触摸坐标 */
    int32_t                  press_y;       /*!< 按下时抽屉的 y */
    lv_lib_sheet_state_cb_t  state_cb;
} sheet_ctx_t;

static sheet_ctx_t *ctx_of(lv_obj_t *sheet)
{
    return sheet ? (sheet_ctx_t *)lv_obj_get_user_data(sheet) : NULL;
}

/* 收起时的 y（完全移出屏幕上方）；展开时的 y 固定为 0。 */
static int32_t closed_y(const sheet_ctx_t *ctx)
{
    return -ctx->height;
}

static void notify(lv_obj_t *sheet, sheet_ctx_t *ctx, lv_lib_sheet_state_t state)
{
    if (ctx->state_cb) {
        ctx->state_cb(sheet, state);
    }
}

static void anim_done_cb(lv_anim_t *a)
{
    lv_obj_t *sheet = (lv_obj_t *)a->var;
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (!ctx) {
        return;
    }
    notify(sheet, ctx, ctx->open ? LV_LIB_SHEET_SETTLED_OPEN
                                 : LV_LIB_SHEET_SETTLED_CLOSED);
}

static void move_to(lv_obj_t *sheet, sheet_ctx_t *ctx, bool open, bool anim)
{
    int32_t target = open ? 0 : closed_y(ctx);
    ctx->open = open;

    lv_anim_delete(sheet, (lv_anim_exec_xcb_t)lv_obj_set_y);

    if (!anim) {
        lv_obj_set_y(sheet, target);
        notify(sheet, ctx, open ? LV_LIB_SHEET_SETTLED_OPEN
                                : LV_LIB_SHEET_SETTLED_CLOSED);
        return;
    }

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, sheet);
    lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_y);
    lv_anim_set_values(&a, lv_obj_get_y(sheet), target);
    lv_anim_set_duration(&a, LV_LIB_SHEET_ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, anim_done_cb);
    lv_anim_start(&a);
}

/* 手势处理挂在 parent 上，用 user_data 把抽屉对象带进来。 */
static void parent_event_cb(lv_event_t *e)
{
    lv_obj_t *sheet = (lv_obj_t *)lv_event_get_user_data(e);
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (!ctx) {
        return;
    }

    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }

    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        /* 上一次松手的吸附动画可能还没跑完；新按下必须先接管 y，否则动画
           计时器和这次的跟手会同时改 y 打架，动画结束还会照着旧目标误报
           SETTLED_*（这时其实正在拖）。 */
        lv_anim_delete(sheet, (lv_anim_exec_xcb_t)lv_obj_set_y);
        lv_indev_get_point(indev, &ctx->press_point);
        ctx->press_y     = lv_obj_get_y(sheet);
        ctx->pressing    = true;
        ctx->axis_locked = false;
        ctx->vertical    = false;
        break;

    case LV_EVENT_PRESSING: {
        if (!ctx->pressing) {
            break;
        }
        lv_point_t now;
        lv_indev_get_point(indev, &now);
        int32_t dx = now.x - ctx->press_point.x;
        int32_t dy = now.y - ctx->press_point.y;

        if (!ctx->axis_locked) {
            int32_t adx = dx < 0 ? -dx : dx;
            int32_t ady = dy < 0 ? -dy : dy;
            if (adx < LV_LIB_SHEET_DRAG_THRESHOLD && ady < LV_LIB_SHEET_DRAG_THRESHOLD) {
                break;                      /* 位移还太小，先不认定方向 */
            }
            ctx->axis_locked = true;
            ctx->vertical    = (ady > adx);  /* 相等算横向：让页面的换壁纸赢 */
        }
        if (!ctx->vertical) {
            break;                          /* 本次手势归横向，抽屉不介入 */
        }

        /* 跟手：夹在完全收起与完全展开之间。 */
        int32_t y = ctx->press_y + dy;
        int32_t lo = closed_y(ctx);
        if (y < lo) {
            y = lo;
        } else if (y > 0) {
            y = 0;
        }
        lv_obj_set_y(sheet, y);
        notify(sheet, ctx, LV_LIB_SHEET_DRAGGING);
        break;
    }

    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        if (ctx->pressing && ctx->axis_locked && ctx->vertical) {
            /* 过半吸附展开，否则收回。 */
            bool open = lv_obj_get_y(sheet) > closed_y(ctx) / 2;
            move_to(sheet, ctx, open, true);
        }
        ctx->pressing    = false;
        ctx->axis_locked = false;
        ctx->vertical    = false;
        break;

    default:
        break;
    }
}

static void sheet_delete_cb(lv_event_t *e)
{
    lv_obj_t *sheet = (lv_obj_t *)lv_event_get_target(e);
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx) {
        /* parent 上还挂着四个用本对象当 user_data 的回调（PRESSED/PRESSING/
           RELEASED/PRESS_LOST）。多数情况下 parent 和抽屉一起被删（切页面），
           无所谓；但调用方单独 lv_obj_del(sheet) 时 parent 还活着，下一次触摸
           会用悬空指针调 ctx_of(sheet)。lv_obj_remove_event_cb_with_user_data()
           按 (cb, user_data) 配对删——四个注册用的是同一对，所以一次调用就把
           四个都摘掉了，不需要也不要重复调四次。 */
        lv_obj_t *parent = lv_obj_get_parent(sheet);
        if (parent) {
            lv_obj_remove_event_cb_with_user_data(parent, parent_event_cb, sheet);
        }
        lv_obj_set_user_data(sheet, NULL);
        lv_free(ctx);
    }
}

lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height)
{
    if (!parent || height <= 0) {
        return NULL;
    }

    sheet_ctx_t *ctx = lv_malloc_zeroed(sizeof(sheet_ctx_t));
    if (!ctx) {
        return NULL;
    }

    lv_obj_t *sheet = lv_obj_create(parent);
    lv_obj_remove_style_all(sheet);
    lv_obj_set_width(sheet, lv_pct(100));
    lv_obj_set_height(sheet, height);
    lv_obj_set_x(sheet, 0);
    lv_obj_remove_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);
    /* 抽屉展开后盖住整屏，触摸会先落到它身上；冒泡上去，手势处理仍然只在
       parent 那一份回调里，不必两处各写一遍。 */
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);

    ctx->height  = height;
    ctx->open    = false;
    ctx->content = sheet;   /* 先占位，紧接着换成真正的内容容器 */
    lv_obj_set_user_data(sheet, ctx);
    lv_obj_set_y(sheet, closed_y(ctx));

    /* 内容容器：调用方往这里塞控件。铺满抽屉、无自身样式，
       并且不可点击——空白处的触摸要能落到抽屉上进而冒泡给 parent。 */
    lv_obj_t *content = lv_obj_create(sheet);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(content, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    ctx->content = content;

    lv_obj_add_event_cb(sheet, sheet_delete_cb, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(parent, parent_event_cb, LV_EVENT_PRESSED, sheet);
    lv_obj_add_event_cb(parent, parent_event_cb, LV_EVENT_PRESSING, sheet);
    lv_obj_add_event_cb(parent, parent_event_cb, LV_EVENT_RELEASED, sheet);
    lv_obj_add_event_cb(parent, parent_event_cb, LV_EVENT_PRESS_LOST, sheet);

    return sheet;
}

lv_obj_t *lv_lib_sheet_get_content(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx ? ctx->content : NULL;
}

void lv_lib_sheet_set_open(lv_obj_t *sheet, bool open, bool anim)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx) {
        move_to(sheet, ctx, open, anim);
    }
}

bool lv_lib_sheet_is_open(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx ? ctx->open : false;
}

bool lv_lib_sheet_is_dragging(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx ? (ctx->pressing && ctx->axis_locked && ctx->vertical) : false;
}

void lv_lib_sheet_set_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_cb_t cb)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx) {
        ctx->state_cb = cb;
    }
}
