#include "lv_lib_sheet.h"

#include <string.h>

typedef struct {
    lv_obj_t *content;
    int32_t height;
    bool target_open;
    bool dragging;
    bool settling;
    bool press_open;
    int32_t origin_y;
    int32_t press_scroll_y;
    lv_lib_sheet_state_cb_t state_cb;
} sheet_ctx_t;

static sheet_ctx_t *ctx_of(lv_obj_t *sheet)
{
    return sheet != NULL
        ? (sheet_ctx_t *)lv_obj_get_user_data(sheet) : NULL;
}

static int32_t closed_scroll_y(const sheet_ctx_t *ctx)
{
    return ctx->height;
}

static void notify(lv_obj_t *sheet, sheet_ctx_t *ctx,
                   lv_lib_sheet_state_t state)
{
    if (ctx->state_cb != NULL) {
        ctx->state_cb(sheet, state);
    }
}

static void notify_offset(lv_obj_t *sheet, sheet_ctx_t *ctx,
                          int32_t offset)
{
    if (offset <= 0) {
        notify(sheet, ctx, LV_LIB_SHEET_SETTLED_OPEN);
    } else if (offset >= closed_scroll_y(ctx)) {
        notify(sheet, ctx, LV_LIB_SHEET_SETTLED_CLOSED);
    } else {
        notify(sheet, ctx, LV_LIB_SHEET_DRAGGING);
    }
}

static void sheet_scroll_anim_exec(void *variable, int32_t value)
{
    lv_obj_t *sheet = (lv_obj_t *)variable;
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx == NULL) {
        return;
    }
    lv_obj_scroll_to_y(sheet, value, LV_ANIM_OFF);
    const int32_t target = ctx->target_open
        ? 0 : closed_scroll_y(ctx);
    if (value != target) {
        notify(sheet, ctx, LV_LIB_SHEET_DRAGGING);
    }
}

static void sheet_scroll_anim_done(lv_anim_t *animation)
{
    lv_obj_t *sheet = (lv_obj_t *)animation->var;
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx == NULL) {
        return;
    }
    const int32_t target = ctx->target_open
        ? 0 : closed_scroll_y(ctx);
    lv_obj_scroll_to_y(sheet, target, LV_ANIM_OFF);
    ctx->settling = false;
    notify_offset(sheet, ctx, target);
}

static void move_to(lv_obj_t *sheet, sheet_ctx_t *ctx,
                    bool open, bool animate)
{
    const int32_t target = open ? 0 : closed_scroll_y(ctx);
    const int32_t current = lv_obj_get_scroll_y(sheet);
    (void)lv_anim_delete(sheet, sheet_scroll_anim_exec);
    ctx->target_open = open;
    ctx->settling = false;

    if (!animate || current == target) {
        lv_obj_scroll_to_y(sheet, target, LV_ANIM_OFF);
        notify_offset(sheet, ctx, target);
        return;
    }

    ctx->settling = true;
    notify(sheet, ctx, LV_LIB_SHEET_DRAGGING);
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, sheet);
    lv_anim_set_exec_cb(&animation, sheet_scroll_anim_exec);
    lv_anim_set_values(&animation, current, target);
    lv_anim_set_duration(&animation, LV_LIB_SHEET_ANIM_MS);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&animation, sheet_scroll_anim_done);
    if (lv_anim_start(&animation) == NULL) {
        ctx->settling = false;
        lv_obj_scroll_to_y(sheet, target, LV_ANIM_OFF);
        notify_offset(sheet, ctx, target);
    }
}

static void sheet_delete_cb(lv_event_t *event)
{
    lv_obj_t *sheet = (lv_obj_t *)lv_event_get_target(event);
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx != NULL) {
        (void)lv_anim_delete(sheet, sheet_scroll_anim_exec);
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
    lv_obj_set_size(sheet, lv_pct(100), height);
    lv_obj_set_pos(sheet, 0, 0);
    lv_obj_remove_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(
        sheet, LV_OBJ_FLAG_EVENT_BUBBLE |
                   LV_OBJ_FLAG_GESTURE_BUBBLE);

    ctx->height = height;
    ctx->content = sheet;
    lv_obj_set_user_data(sheet, ctx);
    lv_obj_add_event_cb(
        sheet, sheet_delete_cb, LV_EVENT_DELETE, NULL);

    lv_obj_t *content = lv_obj_create(sheet);
    if (content == NULL) {
        lv_obj_delete(sheet);
        return NULL;
    }
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, lv_pct(100), height);
    lv_obj_set_pos(content, 0, 0);
    lv_obj_remove_flag(
        content, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(content, LV_OBJ_FLAG_EVENT_BUBBLE);
    ctx->content = content;

    lv_obj_t *spacer = lv_obj_create(sheet);
    if (spacer == NULL) {
        lv_obj_delete(sheet);
        return NULL;
    }
    lv_obj_remove_style_all(spacer);
    lv_obj_set_size(spacer, lv_pct(100), height);
    lv_obj_set_pos(spacer, 0, height);
    lv_obj_remove_flag(
        spacer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_scroll_to_y(sheet, closed_scroll_y(ctx), LV_ANIM_OFF);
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
        ctx->dragging = false;
        move_to(sheet, ctx, open, animate);
    }
}

bool lv_lib_sheet_is_open(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx != NULL && ctx->target_open;
}

bool lv_lib_sheet_is_dragging(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    return ctx != NULL && (ctx->dragging || ctx->settling);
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
    (void)lv_anim_delete(sheet, sheet_scroll_anim_exec);
    ctx->settling = false;
    ctx->dragging = true;
    ctx->press_open = ctx->target_open;
    ctx->origin_y = origin_y;
    ctx->press_scroll_y = lv_obj_get_scroll_y(sheet);
    notify(sheet, ctx, LV_LIB_SHEET_DRAGGING);
}

void lv_lib_sheet_drag_update(lv_obj_t *sheet, int32_t point_y)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx == NULL || !ctx->dragging) {
        return;
    }
    int32_t offset = ctx->press_scroll_y - (point_y - ctx->origin_y);
    if (offset < 0) {
        offset = 0;
    } else if (offset > closed_scroll_y(ctx)) {
        offset = closed_scroll_y(ctx);
    }
    lv_obj_scroll_to_y(sheet, offset, LV_ANIM_OFF);
    notify(sheet, ctx, LV_LIB_SHEET_DRAGGING);
}

void lv_lib_sheet_drag_end(lv_obj_t *sheet, bool cancelled)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx == NULL || !ctx->dragging) {
        return;
    }
    ctx->dragging = false;
    const bool open = cancelled ? ctx->press_open
        : lv_obj_get_scroll_y(sheet) < closed_scroll_y(ctx) / 2;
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
