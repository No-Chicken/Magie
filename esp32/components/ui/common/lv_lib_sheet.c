#include "lv_lib_sheet.h"

/*
 * 实现思路：抽屉本身是一个铺满 parent 的纵向滚动视口，里面竖着放两个等高
 * （= height）的子对象——上面是内容容器，下面是一块透明占位。于是可滚动范围
 * 恰好是一个 height，scroll_y 就是开合量：0 = 展开，height = 收起。
 *
 * 为什么不再自己算：跟手和吸附 LVGL 本来就有，而且比手写的省。
 * - 跟手走 lv_indev_scroll_handler()，最终是 lv_obj_scroll_by_raw()
 *   （lv_obj_scroll.c:417）：直接改 scroll.y、lv_obj_move_children_by() 递归
 *   打 coords，然后整个视口 invalidate 一次。全程不写样式、不脏布局。
 *   原来那版每帧 lv_obj_set_y()，走的是样式写入 -> refresh_style ->
 *   mark_layout_as_dirty（自己 + parent）-> layout_update_core 无条件递归所有
 *   子对象 -> 新旧两块区域各 invalidate 一次。这是之前下拉到底就卡的根子。
 * - 松手吸附走 lv_indev_scroll_throw_handler()（lv_indev_scroll.c:157-164）：
 *   有 snap 时它按抛出速度预测落点、找最近吸附点，然后**一次**
 *   lv_obj_scroll_by(..., LV_ANIM_ON)。正好是「只在松手时判定、只设一次」。
 *   阈值就是最近吸附点，不用自己定；ease-out 也自带。
 * - 轴锁定也是免费的：视口 scroll_dir 只给 LV_DIR_VER，横向划它不认领；而一旦
 *   认领了纵向滚动，indev_gesture()（lv_indev.c:1775）开头就 return，
 *   LV_EVENT_GESTURE 不会发出来，页面的换壁纸自然不会跟着触发。
 *
 * 两个坑，别踩：
 * - 视口必须可点击（默认就是），且铺满 parent。LVGL 找滚动对象是从
 *   indev->pointer.act_obj 往上走（lv_indev_scroll.c:280），而 act_obj 只可能
 *   是通过 hit test 的对象，lv_obj_hit_test()（lv_obj_pos.c:1199）第一件事就是
 *   查 LV_OBJ_FLAG_CLICKABLE。视口不可点击的话 act_obj 会落到 screen 上，
 *   再往上找就出了抽屉这棵子树，怎么拖都不动。
 * - 子对象要留着 LV_OBJ_FLAG_SNAPPABLE（默认有）。find_snap_point_y()
 *   （lv_indev_scroll.c:586）只看带这个标志的子对象，都摘掉就没有吸附点，
 *   松手会停在半路。
 *
 * 上下文挂在视口的 user_data 上（LVGL 的惯用做法），随 LV_EVENT_DELETE 释放，
 * 调用方不需要手动清理。回调全部挂在视口自己身上，parent 上不留东西，所以
 * 单独 lv_obj_del(sheet) 也不会留下悬空指针。
 *
 * 注意 common/ui_helpers.c 的 ui_retranslate() 会遍历整棵树看 user_data；它
 * 用 lv_obj_check_type() 只认 label，所以这里的上下文指针不会被误解成 i18n
 * 标签（见该文件顶部关于 user_data 所有权的注释）。
 */
typedef struct {
    lv_obj_t                *content;
    int32_t                  height;
    lv_lib_sheet_state_cb_t  state_cb;
} sheet_ctx_t;

static sheet_ctx_t *ctx_of(lv_obj_t *sheet)
{
    return sheet ? (sheet_ctx_t *)lv_obj_get_user_data(sheet) : NULL;
}

/* 收起时的 scroll_y（内容整体滚出视口上方）；展开时为 0。 */
static int32_t closed_scroll_y(const sheet_ctx_t *ctx)
{
    return ctx->height;
}

static void notify(lv_obj_t *sheet, sheet_ctx_t *ctx, lv_lib_sheet_state_t state)
{
    if (ctx->state_cb) {
        ctx->state_cb(sheet, state);
    }
}

/* 只有真的停在两个端点上才算 settled，中间位置一律报 DRAGGING。
   不能听见 LV_EVENT_SCROLL_END 就当停稳了，因为它会发好几次：
   1) 松手那一刻就发一次（lv_indev_scroll.c:228）——snap 分支在 :159 把 throw
      向量清了零，于是终止条件当场成立，可此时吸附动画才刚 start，位置还在中间；
   2) 动画正常跑完，scroll_end_cb 发一次（lv_obj_scroll.c:700），这次才是真的；
   3) 动画被新的滚动打断时，remove_concurrent_anims() 也会调 deleted_cb 发一次
      （lv_anim.c:824），位置同样在中间。
   按位置判断能把这三种情形一次说对。 */
static void notify_by_pos(lv_obj_t *sheet, sheet_ctx_t *ctx)
{
    int32_t y = lv_obj_get_scroll_y(sheet);
    if (y <= 0) {
        notify(sheet, ctx, LV_LIB_SHEET_SETTLED_OPEN);
    } else if (y >= closed_scroll_y(ctx)) {
        notify(sheet, ctx, LV_LIB_SHEET_SETTLED_CLOSED);
    } else {
        notify(sheet, ctx, LV_LIB_SHEET_DRAGGING);
    }
}

/* 跟手和吸附动画的每一步都会走到这里（两者最终都是 lv_obj_scroll_by_raw()）。
   位置在两端点上时报 settled，否则报 DRAGGING —— 这样调用方不用自己去区分
   「拖到底了」和「动画停稳了」。 */
static void scroll_event_cb(lv_event_t *e)
{
    lv_obj_t *sheet = (lv_obj_t *)lv_event_get_target(e);
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx) {
        notify_by_pos(sheet, ctx);
    }
}

static void sheet_delete_cb(lv_event_t *e)
{
    lv_obj_t *sheet = (lv_obj_t *)lv_event_get_target(e);
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx) {
        /* 回调全挂在本对象上，随对象一起没，不用手动摘。先把 user_data 清掉再
           free：删除过程中 LVGL 还会发别的事件（比如子对象被删触发的 SCROLL），
           ctx_of() 拿到 NULL 会直接跳过，不会读到已释放的内存。 */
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

    /* parent 若可滚动（lv_obj_create() 默认给），横向手势会先被它认领成横向
       滚动，indev_gesture() 看到 scroll_obj 非空就 return，页面的
       LV_EVENT_GESTURE 再也收不到。screen 一般用不上滚动，这里直接关掉。 */
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    /* 视口铺满 parent（不是只有 height 高）：收起时也得能接住整屏的下拉手势。
       保留默认的 CLICKABLE，否则 act_obj 落不到这棵子树上，就找不到滚动对象。 */
    lv_obj_t *sheet = lv_obj_create(parent);
    lv_obj_remove_style_all(sheet);
    lv_obj_set_size(sheet, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(sheet, 0, 0);
    lv_obj_set_scrollbar_mode(sheet, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(sheet, LV_DIR_VER);
    /* START 对齐：吸附点是「某个子对象的上边缘贴住视口上边缘」。两个子对象各
       height 高，于是吸附点恰好是 scroll_y ∈ {0, height} —— 展开和收起。 */
    lv_obj_set_scroll_snap_y(sheet, LV_SCROLL_SNAP_START);
    /* ELASTIC：拖过头时的橡皮筋回弹，端点外没内容，留着只会让抽屉能被拉出
       空白。MOMENTUM 关掉是因为 snap 分支下惯性只影响预测落点，两个吸附点的
       场景里它只会让轻轻一划就整屏翻过去。SCROLL_ONE 限制一次手势最多跨一个
       吸附点（init_scroll_limits()，lv_indev_scroll.c:446），本来就只有两个点，
       加上它更保险。 */
    lv_obj_remove_flag(sheet, LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_SCROLL_ONE);

    ctx->height  = height;
    ctx->content = sheet;   /* 先占位，紧接着换成真正的内容容器 */
    lv_obj_set_user_data(sheet, ctx);

    /* 滚动内容 = 内容容器 + 等高的透明占位，都不用 lv_pct：百分比是相对
       视口算的，而这里要的是「相对 height」。两个都留着默认的 SNAPPABLE。
       内容容器不可点击，这样面板空白处的下拉能落到视口上被认领成滚动；
       占位既不可点击也留着 SNAPPABLE，它只提供收起那个吸附点。 */
    lv_obj_t *content = lv_obj_create(sheet);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, lv_pct(100), height);
    lv_obj_set_pos(content, 0, 0);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    ctx->content = content;

    lv_obj_t *spacer = lv_obj_create(sheet);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_size(spacer, lv_pct(100), height);
    lv_obj_set_pos(spacer, 0, height);
    lv_obj_remove_flag(spacer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_add_event_cb(sheet, sheet_delete_cb, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(sheet, scroll_event_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(sheet, scroll_event_cb, LV_EVENT_SCROLL_END, NULL);

    /* 初始收起。scroll_to_y() 内部会 lv_obj_update_layout()，此时两个子对象的
       尺寸已经定了，所以能正确算出可滚动范围。 */
    lv_obj_scroll_to_y(sheet, closed_scroll_y(ctx), LV_ANIM_OFF);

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
        lv_obj_scroll_to_y(sheet, open ? 0 : closed_scroll_y(ctx),
                           anim ? LV_ANIM_ON : LV_ANIM_OFF);
    }
}

bool lv_lib_sheet_is_open(lv_obj_t *sheet)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (!ctx) {
        return false;
    }
    /* 问的是「目标状态」，所以有动画在跑时要看动画终点而不是当前位置：
       lv_obj_get_scroll_end() 正是这么算的（lv_obj_scroll.c:248）。
       阈值取一半，跟手过程中也能给出一个合理的答案。 */
    lv_point_t end;
    lv_obj_get_scroll_end(sheet, &end);
    return end.y < closed_scroll_y(ctx) / 2;
}

bool lv_lib_sheet_is_dragging(lv_obj_t *sheet)
{
    /* 跟手中或吸附动画中都算。lv_obj_is_scrolling() 两样都查
       （lv_obj_scroll.c:433）：先看有没有 indev 正把它当滚动对象，再看有没有
       滚动动画在跑。 */
    return sheet ? lv_obj_is_scrolling(sheet) : false;
}

void lv_lib_sheet_set_state_cb(lv_obj_t *sheet, lv_lib_sheet_state_cb_t cb)
{
    sheet_ctx_t *ctx = ctx_of(sheet);
    if (ctx) {
        ctx->state_cb = cb;
    }
}
