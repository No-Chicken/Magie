/* Temporary performance baseline; full hall retained for regression tests. */
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#ifndef CONFIG_TINYRT_HALL_SIMPLE
#ifdef ESP_PLATFORM
#define CONFIG_TINYRT_HALL_SIMPLE 0
#else
#define CONFIG_TINYRT_HALL_SIMPLE 1
#endif
#endif
#if CONFIG_TINYRT_HALL_SIMPLE
#include "ui_menu_apps_simple.h"
#else
#include "ui_menu_views.h"
#include "apps/ui_page_apps.h"
#include "svc_apps.h"
#include "ui_notify.h"
#include "ui_icons.h"
#include "ui_modal.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

static lv_obj_t *s_parent, *s_cover, *s_mark, *s_title, *s_hint;
static lv_obj_t *s_prev, *s_next, *s_position, *s_fill, *s_delete;
static lv_obj_t *s_marks[3];
typedef struct {
    lv_obj_t *image, *mark;
    svc_apps_cover_t *sizes[2];
    lv_draw_buf_t *baked[2];
    bool baked_cover[2];
    lv_image_dsc_t descriptor;
    tinyrt_package_id_t identity;
    uint16_t edge, requested_edge;
    bool assigned, bound;
} cover_slot_t;
static cover_slot_t *s_slots[3];
static bool same_identity(const tinyrt_package_id_t *, const tinyrt_package_id_t *);
/* 圆角属于大厅外观；不改服务层共享的不可变封面。 */
static uint16_t cover_background(lv_obj_t *obj)
{
    /* 跳过卡片本身：低内存回退时它可能临时显示占位底板。 */
    for (lv_obj_t *p = lv_obj_get_parent(lv_obj_get_parent(obj)); p; p = lv_obj_get_parent(p))
        if (lv_obj_get_style_bg_opa(p, 0) == LV_OPA_COVER)
            return lv_color_to_u16(lv_obj_get_style_bg_color(p, 0));
    return 0;
}
static void cover_round(lv_draw_buf_t *buf, uint16_t background)
{
    unsigned edge = buf->header.w, radius = edge == 210 ? 44 : 32;
    for (unsigned y = 0; y < radius; y++) for (unsigned x = 0; x < radius; x++) {
        float dx = radius - x - 0.5f, dy = radius - y - 0.5f;
        float coverage = radius + 0.5f - sqrtf(dx*dx + dy*dy);
        if (coverage >= 1.0f) continue;
        unsigned alpha = coverage <= 0 ? 0 : (unsigned)(coverage * 256);
        unsigned xs[] = {x, edge - 1 - x}, ys[] = {y, edge - 1 - y};
        for (unsigned iy = 0; iy < 2; iy++) for (unsigned ix = 0; ix < 2; ix++) {
            uint16_t *pixel = (uint16_t *)(buf->data + ys[iy]*buf->header.stride) + xs[ix];
            uint16_t source = *pixel;
            unsigned r = (((source>>11)&31)*alpha + ((background>>11)&31)*(256-alpha) + 128)>>8;
            unsigned g = (((source>>5)&63)*alpha + ((background>>5)&63)*(256-alpha) + 128)>>8;
            unsigned b = ((source&31)*alpha + (background&31)*(256-alpha) + 128)>>8;
            *pixel = (uint16_t)((r<<11)|(g<<5)|b);
        }
    }
}
static void cover_show(cover_slot_t *slot, unsigned size)
{
    lv_draw_buf_t *buf = slot->baked[size];
    if (!buf) return;
    lv_image_set_src(slot->image, NULL);
    lv_image_cache_drop(&slot->descriptor);
    slot->edge = buf->header.w;
    slot->descriptor = (lv_image_dsc_t){
        .header = {.magic=LV_IMAGE_HEADER_MAGIC, .cf=LV_COLOR_FORMAT_RGB565,
                   .w=buf->header.w, .h=buf->header.h, .stride=buf->header.stride},
        .data_size=buf->data_size, .data=buf->data
    };
    lv_image_set_src(slot->image, &slot->descriptor);
    lv_image_set_scale(slot->image, lv_obj_get_width(lv_obj_get_parent(slot->image))*256/slot->edge);
    lv_obj_remove_flag(slot->image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(slot->mark, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(lv_obj_get_parent(slot->image), LV_OPA_TRANSP, 0);
    slot->bound = slot->baked_cover[size];
}
static void cover_clear(cover_slot_t *slot)
{
    lv_image_cache_drop(&slot->descriptor);
    for (unsigned i = 0; i < 2; i++) {
        svc_apps_cover_release(slot->sizes[i]); slot->sizes[i] = NULL;
        if (slot->baked[i]) lv_draw_buf_destroy(slot->baked[i]);
        slot->baked[i] = NULL; slot->baked_cover[i] = false;
    }
    memset(&slot->descriptor, 0, sizeof(slot->descriptor));
}
static void cover_deleted(lv_event_t *event)
{
    cover_slot_t *slot = lv_event_get_user_data(event);
    cover_clear(slot);
    lv_free(slot);
}
static void cover_bind(cover_slot_t *slot, const tinyrt_package_id_t *id, uint16_t edge)
{
    if (!id && !slot->assigned) { slot->requested_edge = edge; return; }
    if (id && slot->assigned && same_identity(id, &slot->identity)) {
        /* 两种尺寸随卡片保留；吸附后选原尺寸，等待期间继续显示旧源。 */
        slot->requested_edge = edge;
        unsigned size = edge == 210;
        if (!slot->sizes[size]) slot->sizes[size] = svc_apps_cover_request(id, edge);
        return;
    }
    /* Bindings are detached before releasing the service's immutable pixels. */
    lv_image_set_src(slot->image, NULL);
    lv_obj_add_flag(slot->image, LV_OBJ_FLAG_HIDDEN);
    cover_clear(slot);
    slot->edge = slot->requested_edge = edge;
    slot->bound = false; slot->assigned = id != NULL;
    if (id) { slot->identity = *id; slot->sizes[edge == 210] = svc_apps_cover_request(id, edge); }
}
static void cover_refresh(cover_slot_t *slot)
{
    if (!slot) return;
    uint16_t edge = slot->requested_edge;
    unsigned size = edge == 210;
    svc_apps_cover_t *handle = slot->sizes[edge == 210];
    if (!handle || (slot->bound && slot->edge == edge)) return;
    if (slot->baked_cover[size]) { cover_show(slot, size); return; }
    svc_apps_cover_status_t state;
    if (svc_apps_cover_status_get(handle, &state) != ESP_OK || state.pending) return;
    /* 失败句柄也保留到卡片换身份，避免反复请求同一份失败素材。 */
    if (state.result != TINYRT_OK || !state.pixels || state.width != edge ||
        state.height != edge || state.bytes != (uint32_t)edge*edge*2u) return;
    lv_draw_buf_t *buf = lv_draw_buf_create(edge, edge, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    if (!buf) return; /* 分配失败继续显示占位图或旧尺寸。 */
    for (unsigned y = 0; y < edge; y++)
        memcpy(buf->data + y*buf->header.stride, state.pixels + y*edge*2u, edge*2u);
    cover_round(buf, cover_background(slot->image));
    lv_image_set_src(slot->image, NULL);
    lv_image_cache_drop(&slot->descriptor);
    if (slot->baked[size]) lv_draw_buf_destroy(slot->baked[size]);
    slot->baked[size] = buf; slot->baked_cover[size] = true;
    cover_show(slot, size);
}
static lv_obj_t *s_confirm, *s_confirm_title, *s_confirm_hint;
static lv_obj_t *s_confirm_cancel, *s_confirm_delete;
static lv_timer_t *s_timer, *s_cover_timer;
/* LVGL owns both external-RAM buffers for the lifetime of the hall page. */
static svc_apps_snapshot_t *s_catalog, *s_pending_snapshot;
#define s_snapshot (*s_catalog)
static unsigned s_selected;
static tinyrt_package_id_t s_delete_id;
static uint32_t s_delete_request;
static bool s_confirming, s_deleting, s_delete_failed, s_changed;
static char s_focus[32];
static lv_point_t s_press;
/* 大厅灰色按钮，与“添加”卡片和进度轨道同色。 */
#define HALL_BUTTON_COLOR 0x33373D
#define HALL_BUTTON_PRESSED 0x4A4F57
static bool s_pressed, s_swiped, s_have_snapshot, s_adding;
static bool s_moved, s_sliding;
static int s_slide_direction, s_drag_axis, s_offset;
static unsigned s_recycled;

void ui_menu_apps_focus(const char *app_id)
{
    snprintf(s_focus, sizeof(s_focus), "%s", app_id ? app_id : "");
}
static void back_deferred(void *unused)
{
    (void)unused;
    if (!s_parent) return;
    if (ui_menu_host_active()) ui_menu_host_pop();
    else if (lv_lib_pm_can_pop()) lv_lib_pm_pop();
    else lv_lib_pm_goto("home");
}
static void add_deferred(void *unused)
{
    (void)unused;
    if (s_parent && lv_lib_pm_push("app_install") != ESP_OK) {
        s_adding = false;
        lv_label_set_text(s_hint, _(LV_I18N_APPS_FAILED));
    }
}
static void pull_handle(lv_event_t *event)
{
    static lv_point_t start;
    lv_event_code_t code=lv_event_get_code(event);
    if(code!=LV_EVENT_PRESSED && code!=LV_EVENT_PRESSING) return;
    lv_indev_t *indev = lv_event_get_indev(event);
    if (!indev || s_confirming) return;
    lv_point_t point; lv_indev_get_point(indev, &point);
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) start = point;
    else if (lv_event_get_code(event) == LV_EVENT_PRESSING &&
             point.y-start.y >= 48 && point.y-start.y > abs(point.x-start.x)*2) {
        lv_indev_wait_release(indev); lv_async_call(back_deferred, NULL);
    }
}
static void add(lv_event_t *event)
{
    (void)event;
    if (!s_adding && !s_confirming && s_parent) {
        s_adding = true;
        lv_async_call(add_deferred, NULL);
    }
}
static uint32_t cover_color(const char *id)
{
    uint32_t hash = 2166136261u;
    while (*id) hash = (hash ^ (uint8_t)*id++) * 16777619u;
    static const uint32_t palette[] = {0xb66d44, 0x56877c, 0x657ead, 0x967293};
    return palette[hash % 4];
}
static void cover_placeholder(cover_slot_t *slot, bool adding, uint32_t color)
{
    unsigned size = slot->requested_edge == 210;
    if (!slot->baked[size]) {
        /* 只在换内容/尺寸时绘制一次渐变和字形，动画只画 RGB565 图片。 */
        unsigned edge = slot->requested_edge;
        lv_obj_t *screen = lv_obj_create(NULL);
        lv_obj_t *tile = lv_obj_create(screen);
        lv_obj_remove_style_all(tile);
        lv_obj_set_size(tile, edge, edge);
        lv_obj_set_style_bg_color(tile, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_grad_color(tile, lv_color_hex(0x191c24), 0);
        lv_obj_set_style_bg_grad_dir(tile, adding ? LV_GRAD_DIR_NONE : LV_GRAD_DIR_VER, 0);
        lv_obj_t *mark = ui_label(tile, lv_label_get_text(slot->mark));
        lv_obj_set_style_text_font(mark, lv_obj_get_style_text_font(slot->mark, 0), 0);
        lv_obj_set_style_text_color(mark, lv_obj_get_style_text_color(slot->mark, 0), 0);
        lv_obj_center(mark);
        slot->baked[size] = lv_snapshot_take(tile, LV_COLOR_FORMAT_RGB565);
        lv_obj_delete(screen);
        if (!slot->baked[size]) {
            if (!slot->descriptor.data) {
                /* 分配失败仍能看到/点击占位；已有旧尺寸图则继续保留。 */
                lv_obj_t *card = lv_obj_get_parent(slot->image);
                lv_opa_t opa = lv_obj_get_style_image_opa(slot->image, 0);
                lv_obj_set_style_bg_color(card, lv_color_hex(color), 0);
                lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x191c24), 0);
                lv_obj_set_style_bg_grad_dir(card, adding ? LV_GRAD_DIR_NONE : LV_GRAD_DIR_VER, 0);
                lv_obj_set_style_bg_opa(card, opa, 0);
                lv_obj_remove_flag(slot->mark, LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_style_text_opa(slot->mark, opa, 0);
                lv_obj_center(slot->mark);
            }
            return;
        }
        cover_round(slot->baked[size], cover_background(slot->image));
    }
    cover_show(slot, size);
}
static unsigned card_count(void) { return s_snapshot.count + 1; }
static void draw_card(lv_obj_t *card, lv_obj_t *mark, unsigned index)
{
    bool adding = index == s_snapshot.count;
    uint32_t color = adding ? 0x33373d : cover_color(s_snapshot.apps[index].app.id.app_id);
    unsigned slot = card == s_prev ? 0 : card == s_cover ? 1 : 2;
    cover_bind(s_slots[slot], adding ? NULL : &s_snapshot.apps[index].app.id, slot == 1 ? 210 : 150);
    lv_obj_set_style_border_width(card, 0, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x389bff), 0);
    lv_obj_set_style_border_opa(card, LV_OPA_50, 0);
    if (adding) {
        lv_obj_set_style_text_font(mark,&ui_font_iconfont60,0);
        lv_label_set_text(mark,UI_ICON_APP_ADD);
    }
    else {
        ui_apply_font(mark,slot==1?UI_FONT_ROLE_MENU_TITLE:UI_FONT_ROLE_TITLE);
        const char *id = s_snapshot.apps[index].app.id.app_id;
        const char *tail = strrchr(id, '.');
        char letter = tail && tail[1] ? tail[1] : id[0];
        if (letter >= 'a' && letter <= 'z') letter -= 'a' - 'A';
        lv_label_set_text_fmt(mark, "%c", letter);
    }
    lv_obj_set_style_text_color(mark, lv_color_hex(adding ? 0xffffff : 0xffedce), 0);
    cover_refresh(s_slots[slot]);
    if (!s_slots[slot]->bound) cover_placeholder(s_slots[slot], adding, color);
}
static void draw_or_hide(lv_obj_t *card, lv_obj_t *mark, int index)
{
    if (index < 0 || index >= (int)card_count()) { lv_obj_add_flag(card, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_remove_flag(card, LV_OBJ_FLAG_HIDDEN);
    draw_card(card, mark, (unsigned)index);
}
static void draw_selection(void)
{
    if (s_selected > s_snapshot.count) s_selected = s_snapshot.count;
    bool adding = s_selected == s_snapshot.count;
    draw_card(s_cover, s_marks[1], s_selected);
    lv_label_set_text(s_title, adding ? _(LV_I18N_APPS_ADD) : s_snapshot.apps[s_selected].title);
    if (!adding) ui_menu_apps_focus(s_snapshot.apps[s_selected].app.id.app_id);
    else s_focus[0] = '\0';
    /* Fixed final add card is part of the carousel, never a capacity counter. */
    lv_label_set_text(s_position, "");
    unsigned total = card_count();
    unsigned step = 56 / total;
    /* LVGL arc angles increase clockwise: 118 is the left end of this bottom arc. */
    unsigned end = 118 - s_selected * 56 / total;
    lv_arc_set_angles(s_fill, end - (step > 2 ? step - 1 : 2), end);
    /* 列表不循环：首张左侧、末张（添加）右侧不显示邻居。 */
    draw_or_hide(s_prev, s_marks[0], (int)s_selected - 1);
    draw_or_hide(s_next, s_marks[2], (int)s_selected + 1);
    if (s_delete) {
        if (adding) lv_obj_add_flag(s_delete, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(s_delete, LV_OBJ_FLAG_HIDDEN);
    }
    const char *notice = s_snapshot.notice == SVC_APPS_NOTICE_RECOVERED
        ? "App stopped after a fault · Update or delete it"
        : s_snapshot.notice == SVC_APPS_NOTICE_QUARANTINED
        ? "This version is disabled · Update or delete it" : NULL;
    lv_label_set_text(s_hint, s_changed ? _(LV_I18N_APPS_CHANGED) : notice ? notice :
        s_snapshot.state == SVC_APPS_FAILED ? _(LV_I18N_APPS_FAILED) : "");
}
/* 移动既有卡片内容；父级不做opa动画，避免每帧生成三张透明图层。 */
static void carousel_offset(void *unused, int32_t value)
{
    (void)unused; s_offset = value;
    lv_obj_t *cards[] = {s_prev, s_cover, s_next};
    const int centers[] = {35, 233, 431};
    for (unsigned i=0; i<3; i++) {
        int center = centers[i] + value;
        /* 回收卡完全离屏后才换内容，并从另一侧连续进入，末帧不突然出现。 */
        bool wrap = (i==0 && center < -75) || (i==2 && center > 541);
        unsigned bit=1u<<i;
        if (wrap != ((s_recycled & bit)!=0)) {
            int neighbor = i==0 ? (wrap?2:-1) : (wrap?-2:1);
            draw_or_hide(cards[i],s_marks[i],(int)s_selected+neighbor);
            if (wrap) s_recycled|=bit;
            else s_recycled&=~bit;
        }
        if (wrap) center += i==0 ? 594 : -594;
        int distance = abs(center - 233);
        int size = 210 - (distance < 198 ? distance * 60 / 198 : 60);
        lv_obj_set_size(cards[i], size, size);
        lv_obj_set_pos(cards[i], center - size/2, 221 - size/2);
        lv_image_set_scale(s_slots[i]->image, size * 256 / s_slots[i]->edge);
        int opa = 255 - (distance < 198 ? distance * 153 / 198 : 153);
        lv_obj_set_style_image_opa(s_slots[i]->image, opa, 0);
        if (!lv_obj_has_flag(s_marks[i], LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_set_style_bg_opa(cards[i], opa, 0);
            lv_obj_set_style_text_opa(s_marks[i], opa, 0);
            lv_obj_center(s_marks[i]);
        }
    }
}
static void slide_done(lv_anim_t *anim)
{
    (void)anim;
    if (s_slide_direction) {
        lv_obj_t *cards[] = {s_prev, s_cover, s_next};
        lv_obj_t *marks[] = {s_marks[0],s_marks[1],s_marks[2]};
        cover_slot_t *slots[] = {s_slots[0],s_slots[1],s_slots[2]};
        unsigned shift = s_slide_direction > 0 ? 1 : 2;
        for (unsigned i=0;i<3;i++) {
            s_marks[i]=marks[(i+shift)%3]; s_slots[i]=slots[(i+shift)%3];
        }
        s_prev=cards[shift]; s_cover=cards[(1+shift)%3]; s_next=cards[(2+shift)%3];
        s_mark=s_marks[1];
        s_selected=(unsigned)((int)s_selected+s_slide_direction);
    }
    s_sliding=false; s_slide_direction=0; s_recycled=0;
    carousel_offset(NULL, 0);
    draw_selection();
}
static bool can_move(int direction)
{
    int target=(int)s_selected+direction;
    return target>=0 && target<(int)card_count();
}
static void snap_carousel(int direction)
{
    if (direction && !can_move(direction)) direction=0;
    s_sliding=true; s_slide_direction=direction;
    lv_anim_t anim; lv_anim_init(&anim); lv_anim_set_var(&anim,s_parent);
    lv_anim_set_duration(&anim,180); lv_anim_set_path_cb(&anim,lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&anim,carousel_offset); lv_anim_set_values(&anim,s_offset,-direction*198);
    lv_anim_set_completed_cb(&anim,slide_done); lv_anim_start(&anim);
}
static void select_neighbor(int direction)
{
    if (s_confirming || s_sliding || !can_move(direction)) return;
    s_changed = false;
    snap_carousel(direction);
}
static void side_selected(lv_event_t *event)
{
    if (s_moved || s_swiped) return;
    lv_obj_t *target=lv_event_get_target_obj(event);
    if (target==s_prev) select_neighbor(-1);
    else if (target==s_next) select_neighbor(1);
}
static void pointer(lv_event_t *event)
{
    if (s_confirming) return;
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_INDEV_RESET || code == LV_EVENT_CANCEL) {
        s_pressed=false;
        if (s_offset && !s_sliding) snap_carousel(0);
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING &&
        code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) return;
    lv_indev_t *indev = lv_event_get_indev(event);
    if (!indev) return;
    if (code == LV_EVENT_PRESSED) {
        lv_indev_get_point(indev, &s_press); s_pressed = true; s_swiped = false;
        s_moved=s_sliding;
        s_drag_axis=0;
    } else if (code == LV_EVENT_PRESSING && s_pressed && !s_swiped) {
        lv_point_t point; lv_indev_get_point(indev, &point);
        int dx = point.x - s_press.x, dy = point.y - s_press.y;
        if (abs(dx) >= 12 || abs(dy) >= 12) {
            s_moved=true;
            if (!s_drag_axis) {
                if (abs(dx)>abs(dy)*2) s_drag_axis=1;
                else if (abs(dy)>abs(dx)*2) s_drag_axis=2;
                else s_drag_axis=3;
            }
        }
        if (s_drag_axis==1 && !s_sliding && card_count()>1) {
            if (dx > 198) dx=198;
            if (dx < -198) dx=-198;
            /* 两端没有下一张：只给少量阻尼位移，松手回弹。 */
            if (!can_move(dx > 0 ? -1 : 1)) dx = LV_CLAMP(-40, dx / 4, 40);
            carousel_offset(NULL,dx);
        } else if (s_drag_axis==2 && dy>=48 && !ui_menu_host_active()) {
            s_swiped=true; lv_indev_wait_release(indev); lv_async_call(back_deferred,NULL);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST || code == LV_EVENT_INDEV_RESET) {
        if (s_pressed && s_drag_axis==1 && !s_sliding && card_count()>1) {
            s_swiped=true;
            snap_carousel(code==LV_EVENT_RELEASED && abs(s_offset)>=42 ? (s_offset<0?1:-1) : 0);
        }
        s_pressed = false;
    }
}
static void open_selected(lv_event_t *event)
{
    if ((event && lv_event_get_target_obj(event)!=s_cover) || s_moved || s_swiped || s_confirming || s_sliding) return;
    if (s_selected == s_snapshot.count) { add(event); return; }
    uint32_t session;
    if (svc_apps_launch(&s_snapshot.apps[s_selected].app.id, &session) != ESP_OK)
        lv_label_set_text(s_hint, _(LV_I18N_APPS_FAILED));
}
#if CONFIG_TINYRT_TEST_CONSOLE
/* Called on the LVGL task only; exercise the same callbacks as real buttons. */
void ui_menu_apps_test_compare(int action) { (void)action; }
void ui_menu_apps_test_action(bool adding)
{
    if (!s_parent) return;
    if (adding) add(NULL);
    else open_selected(NULL);
}
#endif
static lv_obj_t *shape(lv_obj_t *parent, int x, int y, int width, int height, int radius, uint32_t color)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y); lv_obj_set_size(obj, width, height);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}
static bool same_identity(const tinyrt_package_id_t *a, const tinyrt_package_id_t *b)
{
    return !memcmp(a->app_id, b->app_id, sizeof(a->app_id)) && a->version == b->version &&
           !memcmp(a->sha256, b->sha256, sizeof(a->sha256));
}
static void draw_confirmation(void)
{
    lv_i18n_key_t detail=s_deleting?LV_I18N_APPS_DELETING:
        s_delete_failed?LV_I18N_APPS_DELETE_FAILED:LV_I18N_APPS_DELETE_DATA;
    ui_i18n_tag(s_confirm_hint,detail,UI_FONT_ROLE_CAPTION);
    lv_label_set_text(s_confirm_hint,_(detail));
    lv_obj_set_style_opa(s_confirm_cancel, s_deleting ? LV_OPA_40 : LV_OPA_COVER, 0);
    lv_obj_set_style_opa(s_confirm_delete, s_deleting ? LV_OPA_40 : LV_OPA_COVER, 0);
    if (s_deleting) {
        lv_obj_add_state(s_confirm_cancel, LV_STATE_DISABLED);
        lv_obj_add_state(s_confirm_delete, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_confirm_cancel, LV_STATE_DISABLED);
        lv_obj_remove_state(s_confirm_delete, LV_STATE_DISABLED);
    }
}
static void close_confirmation(void)
{
    s_confirming = s_deleting = s_delete_failed = false;
    s_delete_request = 0;
    lv_obj_add_flag(s_confirm, LV_OBJ_FLAG_HIDDEN);
}
static void cancel_delete(lv_event_t *event)
{
    (void)event;
    if (!s_deleting) close_confirmation();
}
static void request_delete(lv_event_t *event)
{
    (void)event;
    if (!s_parent || s_adding || s_confirming || !s_snapshot.ready || s_selected >= s_snapshot.count) return;
    /* 固定确认时的身份，目录刷新不能把确认目标悄悄换成新版或相邻应用。 */
    s_delete_id = s_snapshot.apps[s_selected].app.id;
    lv_label_set_text(s_confirm_title, s_snapshot.apps[s_selected].title);
    s_confirming = true; s_delete_failed = s_changed = false;
    draw_selection(); draw_confirmation();
    lv_obj_remove_flag(s_confirm, LV_OBJ_FLAG_HIDDEN);
}
static void confirm_delete(lv_event_t *event)
{
    (void)event;
    if (!s_parent || !s_confirming || s_deleting) return;
    svc_apps_snapshot_t *latest = s_pending_snapshot;
    if (svc_apps_snapshot_get(latest) != ESP_OK) {
        s_delete_failed = true; draw_confirmation(); return;
    }
    bool found = false;
    for (unsigned i = 0; i < latest->count && i < TINYRT_STORE_MAX_APPS; i++)
        if (same_identity(&s_delete_id, &latest->apps[i].app.id)) { found = true; break; }
    if (!found) {
        close_confirmation(); s_changed = true; s_have_snapshot = false;
        lv_label_set_text(s_hint, _(LV_I18N_APPS_CHANGED)); return;
    }
    uint32_t request_id;
    if (svc_apps_uninstall(&s_delete_id, &request_id) != ESP_OK) {
        s_delete_failed = true; draw_confirmation(); return;
    }
    s_delete_request = request_id; s_deleting = true; s_delete_failed = false;
    draw_confirmation();
}
static void refresh_covers(lv_timer_t *timer)
{
    (void)timer;
    if (!s_parent) return;
    for (unsigned i=0; i<3; i++) cover_refresh(s_slots[i]);
}
static void refresh(lv_timer_t *timer)
{
    (void)timer;
    if (!s_parent) return;
    /* 队列暂满没有句柄时按目录周期重试，已失败素材不重复读取。 */
    for (unsigned i=0; i<3; i++) {
        cover_slot_t *slot = s_slots[i];
        if (slot && slot->assigned && !slot->sizes[slot->requested_edge == 210])
            slot->sizes[slot->requested_edge == 210] =
                svc_apps_cover_request(&slot->identity, slot->requested_edge);
    }
    refresh_covers(NULL);
    if (s_sliding || (s_pressed && s_drag_axis==1)) return;
    if (s_deleting) {
        svc_apps_uninstall_status_t status;
        if (svc_apps_uninstall_status_get(&status) == ESP_OK &&
            status.request_id == s_delete_request && !status.pending) {
            if (status.result == TINYRT_OK) {
                close_confirmation(); s_focus[0] = '\0'; s_have_snapshot = false;
            } else {
                s_deleting = false; s_delete_failed = true; draw_confirmation();
            }
        }
    }
    svc_apps_snapshot_t *value = s_pending_snapshot;
    if (svc_apps_snapshot_get(value) != ESP_OK) return;
    if (!s_have_snapshot || value->count != s_snapshot.count || value->ready != s_snapshot.ready ||
        value->state != s_snapshot.state || value->notice != s_snapshot.notice ||
        memcmp(value->apps, s_snapshot.apps, sizeof(value->apps))) {
        s_snapshot = *value; s_have_snapshot = true;
        if (s_snapshot.count > TINYRT_STORE_MAX_APPS) s_snapshot.count = TINYRT_STORE_MAX_APPS;
        for (unsigned i=0; i<s_snapshot.count; i++)
            if (!strcmp(s_focus, s_snapshot.apps[i].app.id.app_id)) { s_selected=i; break; }
        draw_selection();
    }
}
static esp_err_t build(lv_obj_t *parent)
{
    s_catalog = svc_apps_snapshot_alloc();
    s_pending_snapshot = svc_apps_snapshot_alloc();
    if (!s_catalog || !s_pending_snapshot) {
        svc_apps_snapshot_free(s_catalog); svc_apps_snapshot_free(s_pending_snapshot);
        s_catalog = s_pending_snapshot = NULL;
        return ESP_ERR_NO_MEM;
    }
    /* Reserve controller memory before Hall widgets consume internal heap.
     * A deferred start remains retryable; destroy closes either state safely. */
    (void)svc_apps_management_open();
    s_parent = parent; s_have_snapshot = false; s_pressed = s_swiped = s_adding = false;
    s_moved=s_sliding=false; s_offset=s_slide_direction=s_drag_axis=0; s_recycled=0;
    lv_obj_remove_flag(parent,LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_set_scroll_dir(parent,LV_DIR_NONE);
    lv_obj_add_flag(parent,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(parent,pointer,LV_EVENT_ALL,NULL);
    s_confirming = s_deleting = s_delete_failed = s_changed = false; s_delete_request = 0;
    /* Host owns its existing pull bar. Global apps entry uses its exact geometry. */
    if (!ui_menu_host_active()) {
        lv_obj_t *handle = shape(parent, 173, 0, 120, 64, 0, 0x101418);
        lv_obj_set_style_bg_opa(handle, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(handle, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(handle, pull_handle, LV_EVENT_ALL, NULL);
        shape(handle, 28, 24, 64, 6, LV_RADIUS_CIRCLE, 0xffffff);
    }
    s_prev = shape(parent, -40, 146, 150, 150, 0, 0x444444);
    s_next = shape(parent, 356, 146, 150, 150, 0, 0x444444);
    lv_obj_add_flag(s_prev, LV_OBJ_FLAG_CLICKABLE); lv_obj_add_flag(s_next, LV_OBJ_FLAG_CLICKABLE);
    s_cover = shape(parent, 128, 116, 210, 210, 0, 0x444444);
    lv_obj_add_flag(s_cover, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *cards[] = {s_prev, s_cover, s_next};
    for (unsigned i = 0; i < 3; i++) {
        lv_obj_add_event_cb(cards[i],pointer,LV_EVENT_ALL,NULL);
        lv_obj_add_event_cb(cards[i],side_selected,LV_EVENT_CLICKED,NULL);
        lv_obj_add_event_cb(cards[i],open_selected,LV_EVENT_CLICKED,NULL);
        s_slots[i] = lv_malloc_zeroed(sizeof(*s_slots[i]));
        if (!s_slots[i]) return ESP_ERR_NO_MEM;
        s_slots[i]->edge = i==1 ? 210 : 150;
        lv_obj_add_event_cb(cards[i], cover_deleted, LV_EVENT_DELETE, s_slots[i]);
        s_slots[i]->image = lv_image_create(cards[i]);
        lv_image_set_pivot(s_slots[i]->image,0,0);
        lv_obj_set_pos(s_slots[i]->image, 0, 0);
        lv_obj_remove_flag(s_slots[i]->image, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_slots[i]->image, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(cards[i], LV_OPA_TRANSP, 0);
        s_marks[i] = ui_label(cards[i], "");
        ui_apply_font(s_marks[i], i == 1 ? UI_FONT_ROLE_MENU_TITLE : UI_FONT_ROLE_TITLE);
        s_slots[i]->mark = s_marks[i];
        lv_obj_center(s_marks[i]);
        lv_obj_remove_flag(s_marks[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_marks[i], LV_OBJ_FLAG_HIDDEN);
    }
    s_mark = s_marks[1];
    carousel_offset(NULL,0);
    s_title = ui_label(parent, ""); ui_apply_font(s_title, UI_FONT_ROLE_MENU_ITEM);
    lv_obj_set_size(s_title, 280, 40); lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 52);
    lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    s_hint = ui_label(parent, ""); ui_apply_font(s_hint, UI_FONT_ROLE_CAPTION);
    /* 只显示故障/变更提示；底部位置留给删除按钮。 */
    lv_obj_set_width(s_hint, 300); lv_obj_align(s_hint, LV_ALIGN_TOP_MID, 0, 92);
    lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_hint, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(s_hint, lv_color_hex(0x9eaaa9), 0);
    s_position = ui_label(parent, "");
    s_fill = lv_arc_create(parent); lv_obj_remove_style_all(s_fill);
    lv_obj_set_size(s_fill, 428, 428); lv_obj_set_pos(s_fill, 19, 1);
    lv_arc_set_rotation(s_fill, 0); lv_arc_set_bg_angles(s_fill, 62, 118);
    lv_obj_set_style_arc_width(s_fill, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_fill, lv_color_hex(0x33373d), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(s_fill, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_fill, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_fill, lv_color_hex(0x389bff), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(s_fill, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_remove_flag(s_fill, LV_OBJ_FLAG_CLICKABLE);
    s_delete = ui_button(parent, LV_I18N_ASSET_DELETE, request_delete, NULL);
    lv_obj_remove_style_all(s_delete);
    lv_obj_set_size(s_delete, 128, 48);
    lv_obj_align(s_delete, LV_ALIGN_TOP_MID, 0, 338);
    lv_obj_set_style_radius(s_delete, 26, 0);
    lv_obj_set_style_bg_color(s_delete, lv_color_hex(HALL_BUTTON_COLOR), 0);
    lv_obj_set_style_bg_color(s_delete, lv_color_hex(HALL_BUTTON_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(s_delete, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_delete, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    ui_disable_transition(s_delete, 0);
    lv_obj_t *delete_label = lv_obj_get_child(s_delete, 0);
    ui_i18n_tag(delete_label, LV_I18N_ASSET_DELETE, UI_FONT_ROLE_BODY);
    lv_obj_set_style_text_color(delete_label, lv_color_white(), 0);
    lv_obj_remove_flag(delete_label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(delete_label);
    lv_obj_add_flag(s_delete, LV_OBJ_FLAG_HIDDEN);
    ui_modal_t dialog = ui_modal_settings_confirm_create(parent,
        LV_I18N_APPS_DELETE_CONFIRM, "", LV_I18N_APPS_DELETE_DATA,
        LV_I18N_ASSET_DELETE, confirm_delete, cancel_delete, NULL);
    s_confirm=dialog.root;s_confirm_title=dialog.name;s_confirm_hint=dialog.detail;
    s_confirm_cancel=dialog.cancel;s_confirm_delete=dialog.primary;
    lv_obj_add_flag(s_confirm,LV_OBJ_FLAG_HIDDEN);
    /* 封面完成后及时显示，不再等较慢的目录轮询。 */
    s_cover_timer = lv_timer_create(refresh_covers, 33, NULL);
    s_timer = lv_timer_create(refresh, 200, NULL); refresh(NULL);
    return s_timer && s_cover_timer ? ESP_OK : ESP_ERR_NO_MEM;
}
static void destroy(void)
{
    (void)svc_apps_management_close();
    lv_async_call_cancel(back_deferred, NULL); lv_async_call_cancel(add_deferred, NULL);
    if (s_timer) lv_timer_delete(s_timer);
    if (s_cover_timer) lv_timer_delete(s_cover_timer);
    s_cover_timer = NULL;
    lv_anim_delete(s_parent, carousel_offset);
    s_sliding=false;
    s_timer = NULL; s_parent = s_cover = s_mark = s_title = s_hint = NULL;
    s_prev = s_next = s_position = s_fill = s_delete = NULL; s_have_snapshot = s_pressed = s_adding = false;
    s_confirm = s_confirm_title = s_confirm_hint = s_confirm_cancel = s_confirm_delete = NULL;
    s_confirming = s_deleting = s_delete_failed = s_changed = false; s_delete_request = 0;
    svc_apps_snapshot_free(s_catalog); svc_apps_snapshot_free(s_pending_snapshot);
    s_catalog = s_pending_snapshot = NULL;
    for (unsigned i=0; i<3; i++) s_slots[i] = NULL;
}
bool ui_menu_apps_modal_active(void) { return s_parent && s_confirming; }
bool ui_menu_apps_back(void)
{
    if (!ui_menu_apps_modal_active()) return false;
    if (!s_deleting) close_confirmation();
    return true;
}
static void notify(int id, const void *data)
{
    (void)data;
    if (id == UI_NOTIFY_LANG_CHANGED && s_parent) {
        ui_retranslate(s_parent); s_have_snapshot = false; refresh(NULL);
        if (s_confirming) draw_confirmation();
    }
}
const ui_menu_view_t ui_menu_games_view = {.build=build, .destroy=destroy, .notify=notify, .downward_back=true};

#endif
