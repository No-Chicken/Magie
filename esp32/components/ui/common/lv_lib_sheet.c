#include "lv_lib_sheet.h"

#include <string.h>

typedef struct {
    lv_obj_t *content;
    int32_t height;
    bool open;
    bool dragging;
    int32_t origin_y;
    int32_t press_y;
    lv_lib_sheet_state_cb_t state_cb;
} sheet_ctx_t;

static sheet_ctx_t *ctx_of(lv_obj_t *sheet)
{
    return sheet != NULL
        ? (sheet_ctx_t *)lv_obj_get_user_data(sheet) : NULL;
}

static int32_t closed_y(const sheet_ctx_t *ctx)
{
    return -ctx->height;
}

static void notify(lv_obj_t *sheet, sheet_ctx_t *ctx,
                   lv_lib_sheet_state_t state)
{
    if (ctx->state_cb != NULL) {
        ctx->state_cb(sheet, state);
    }
}

static void anim_done_cb(lv_anim_t *animation)
{
    lv_obj_t *sheet = (lv_obj_t *)animation->var;
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx != NULL) {
        notify(sheet, ctx, ctx->open
            ? LV_LIB_SHEET_SETTLED_OPEN
            : LV_LIB_SHEET_SETTLED_CLOSED);
    }
}

static void move_to(lv_obj_t *sheet, sheet_ctx_t *ctx,
                    bool open, bool animate)
{
    const int32_t target = open ? 0 : closed_y(ctx);
    ctx->open = open;
    lv_anim_delete(sheet, (lv_anim_exec_xcb_t)lv_obj_set_y);
    if (!animate) {
        lv_obj_set_y(sheet, target);
        notify(sheet, ctx, open
            ? LV_LIB_SHEET_SETTLED_OPEN
            : LV_LIB_SHEET_SETTLED_CLOSED);
        return;
    }

    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, sheet);
    lv_anim_set_exec_cb(
        &animation, (lv_anim_exec_xcb_t)lv_obj_set_y);
    lv_anim_set_values(
        &animation, lv_obj_get_y(sheet), target);
    lv_anim_set_duration(&animation, LV_LIB_SHEET_ANIM_MS);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&animation, anim_done_cb);
    lv_anim_start(&animation);
}

static void sheet_delete_cb(lv_event_t *event)
{
    lv_obj_t *sheet = (lv_obj_t *)lv_event_get_target(event);
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx != NULL) {
        lv_obj_set_user_data(sheet, NULL);
        lv_free(ctx);
    }
}

lv_obj_t *lv_lib_sheet_create(lv_obj_t *parent, int32_t height)
{
    if (parent == NULL || height <= 0) {
        return NULL;
    }
    sheet_ctx_t *ctx = lv_malloc(sizeof(*ctx));
    if (ctx == NULL) {
        return NULL;
    }
    memset(ctx, 0, sizeof(*ctx));

    lv_obj_t *sheet = lv_obj_create(parent);
    if (sheet == NULL) {
        lv_free(ctx);
        return NULL;
    }
    lv_obj_remove_style_all(sheet);
    lv_obj_set_width(sheet, lv_pct(100));
    lv_obj_set_height(sheet, height);
    lv_obj_set_x(sheet, 0);
    lv_obj_remove_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(
        sheet, LV_OBJ_FLAG_EVENT_BUBBLE |
                   LV_OBJ_FLAG_GESTURE_BUBBLE);

    ctx->height = height;
    ctx->content = sheet;
    lv_obj_set_user_data(sheet, ctx);
    lv_obj_add_event_cb(
        sheet, sheet_delete_cb, LV_EVENT_DELETE, NULL);
    lv_obj_set_y(sheet, closed_y(ctx));

    lv_obj_t *content = lv_obj_create(sheet);
    if (content == NULL) {
        lv_obj_delete(sheet);
        return NULL;
    }
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(
        content, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(content, LV_OBJ_FLAG_EVENT_BUBBLE);
    ctx->content = content;
    return sheet;
}

lv_obj_t *lv_lib_sheet_get_content(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx != NULL ? ctx->content : NULL;
}

void lv_lib_sheet_set_open(lv_obj_t *sheet, bool open, bool animate)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx != NULL) {
        move_to(sheet, ctx, open, animate);
    }
}

bool lv_lib_sheet_is_open(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx != NULL && ctx->open;
}

bool lv_lib_sheet_is_dragging(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx != NULL && ctx->dragging;
}

bool lv_lib_sheet_control_hit(lv_obj_t *sheet, lv_obj_t *target)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx == NULL || target == NULL) {
        return false;
    }
    bool clickable = false;
    for (lv_obj_t *node = target; node != NULL;
         node = lv_obj_get_parent(node)) {
        if (node == sheet) {
            return clickable;
        }
        if (node != ctx->content &&
            lv_obj_has_flag(node, LV_OBJ_FLAG_CLICKABLE)) {
            clickable = true;
        }
    }
    return false;
}

void lv_lib_sheet_drag_begin(lv_obj_t *sheet, int32_t origin_y)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx == NULL || ctx->dragging) {
        return;
    }
    lv_anim_delete(sheet, (lv_anim_exec_xcb_t)lv_obj_set_y);
    ctx->dragging = true;
    ctx->origin_y = origin_y;
    ctx->press_y = lv_obj_get_y(sheet);
}

void lv_lib_sheet_drag_update(lv_obj_t *sheet, int32_t point_y)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx == NULL || !ctx->dragging) {
        return;
    }
    int32_t y = ctx->press_y + point_y - ctx->origin_y;
    const int32_t minimum = closed_y(ctx);
    if (y < minimum) {
        y = minimum;
    } else if (y > 0) {
        y = 0;
    }
    lv_obj_set_y(sheet, y);
    notify(sheet, ctx, LV_LIB_SHEET_DRAGGING);
}

void lv_lib_sheet_drag_end(lv_obj_t *sheet, bool cancelled)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx == NULL || !ctx->dragging) {
        return;
    }
    ctx->dragging = false;
    const bool open = cancelled ? ctx->open
        : lv_obj_get_y(sheet) > closed_y(ctx) / 2;
    move_to(sheet, ctx, open, true);
}

void lv_lib_sheet_set_state_cb(
    lv_obj_t *sheet, lv_lib_sheet_state_cb_t callback)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx != NULL) {
        ctx->state_cb = callback;
    }
}
