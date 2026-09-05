#include "lv_lib_sheet.h"
#include <stdlib.h>

typedef struct {
    lv_obj_t *content[3];
    lv_obj_t *sheet;
    int32_t height;
    lv_lib_sheet_state_t state;
    lv_lib_sheet_state_cb_t cb;
    lv_timer_t *settle_timer;
} sheet_ctx_t;

static sheet_ctx_t *ctx_of(lv_obj_t *sheet)
{
    return sheet ? lv_obj_get_user_data(sheet) : NULL;
}

static void report(sheet_ctx_t *ctx, lv_lib_sheet_state_t state)
{
    if (ctx->state == state) return;
    ctx->state = state;
    if (ctx->cb) ctx->cb(ctx->sheet, state);
}

static bool pressed(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) {
        if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) return true;
    }
    return false;
}

/* SCROLL_END 在释放输入及删除动画的中途就可能发出。
   下一次 timer 中检查，此时 LVGL 已完成本轮输入/动画清理。 */
static void settle_cb(lv_timer_t *timer)
{
    sheet_ctx_t *ctx = lv_timer_get_user_data(timer);
    if (pressed() || lv_obj_is_scrolling(ctx->sheet)) return;
    int32_t y = lv_obj_get_scroll_y(ctx->sheet);
    for (int i = 0; i < 3; ++i) {
        if (abs((int)(y - i * ctx->height)) <= 1) {
            lv_timer_pause(timer);
            report(ctx, (lv_lib_sheet_state_t)(LV_LIB_SHEET_SETTLED_TOP + i));
            return;
        }
    }
}

static void scroll_cb(lv_event_t *e)
{
    lv_obj_t *sheet = lv_event_get_current_target(e);
    if (lv_event_get_target(e) != sheet) return;
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (!ctx) return;
    report(ctx, LV_LIB_SHEET_MOVING);
    lv_timer_resume(ctx->settle_timer);
}

static void delete_cb(lv_event_t *e)
{
    lv_obj_t *sheet = lv_event_get_current_target(e);
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (!ctx) return;
    lv_obj_set_user_data(sheet, NULL);
    lv_timer_delete(ctx->settle_timer);
    lv_free(ctx);
}

lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height)
{
    if (!parent || height <= 0) return NULL;
    sheet_ctx_t *ctx = lv_malloc_zeroed(sizeof(*ctx));
    if (!ctx) return NULL;
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *sheet = lv_obj_create(parent);
    lv_obj_remove_style_all(sheet);
    lv_obj_set_size(sheet, lv_pct(100), height);
    lv_obj_set_scroll_dir(sheet, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sheet, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_snap_y(sheet, LV_SCROLL_SNAP_START);
    lv_obj_remove_flag(sheet, LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_SCROLL_ONE);
    ctx->height = height;
    ctx->sheet = sheet;
    ctx->state = LV_LIB_SHEET_SETTLED_HOME;
    lv_obj_set_user_data(sheet, ctx);
    for (int i = 0; i < 3; ++i) {
        ctx->content[i] = lv_obj_create(sheet);
        lv_obj_remove_style_all(ctx->content[i]);
        lv_obj_set_size(ctx->content[i], lv_pct(100), height);
        lv_obj_set_pos(ctx->content[i], 0, i * height);
        lv_obj_remove_flag(ctx->content[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }
    lv_obj_scroll_to_y(sheet, height, LV_ANIM_OFF);
    ctx->settle_timer = lv_timer_create(settle_cb, 20, ctx);
    if (!ctx->settle_timer) {
        lv_obj_set_user_data(sheet, NULL);
        lv_obj_delete(sheet);
        lv_free(ctx);
        return NULL;
    }
    lv_timer_pause(ctx->settle_timer);
    lv_obj_add_event_cb(sheet, delete_cb, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(sheet, scroll_cb, LV_EVENT_SCROLL_BEGIN, NULL);
    lv_obj_add_event_cb(sheet, scroll_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(sheet, scroll_cb, LV_EVENT_SCROLL_END, NULL);
    return sheet;
}

lv_obj_t *lv_lib_sheet_get_top_content(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx ? ctx->content[0] : NULL;
}

lv_obj_t *lv_lib_sheet_get_bottom_content(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx ? ctx->content[2] : NULL;
}

void lv_lib_sheet_set_position(lv_obj_t *sheet, lv_lib_sheet_position_t pos, bool anim)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (!ctx || pos < LV_LIB_SHEET_POS_TOP || pos > LV_LIB_SHEET_POS_BOTTOM) return;
    report(ctx, LV_LIB_SHEET_MOVING);
    lv_obj_scroll_to_y(sheet, pos * ctx->height, anim ? LV_ANIM_ON : LV_ANIM_OFF);
    lv_timer_resume(ctx->settle_timer);
}

bool lv_lib_sheet_is_home(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return !ctx || (ctx->state == LV_LIB_SHEET_SETTLED_HOME &&
                    !lv_obj_is_scrolling(sheet));
}

bool lv_lib_sheet_is_moving(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx && (ctx->state == LV_LIB_SHEET_MOVING || lv_obj_is_scrolling(sheet));
}

void lv_lib_sheet_set_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_cb_t cb)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx) ctx->cb = cb;
}
