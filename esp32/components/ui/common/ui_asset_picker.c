#include "ui_asset_picker.h"

#include <string.h>
#include "ui_helpers.h"
#include "gif_player.h"
#include "svc_assets.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "ui_asset_picker";
static lv_obj_t *s_panel, *s_previews, *s_select, *s_check, *s_delete, *s_position, *s_error;
static asset_store_t s_directory;
static asset_slot_t s_slots[ASSET_STORE_MAX_SLOTS];
static bool s_selected[ASSET_STORE_MAX_SLOTS];
static uint16_t s_count, s_index;
static asset_kind_t s_kind;
static bool s_changed, s_busy;
static ui_asset_picker_closed_cb_t s_closed;

static bool same_slot(const asset_slot_t *a, const asset_slot_t *b)
{
    return a->offset == b->offset && a->length == b->length && a->kind == b->kind &&
           memcmp(a->name, b->name, sizeof(a->name)) == 0;
}

static bool same_directory(const asset_store_t *a, const asset_store_t *b)
{
    if (a->count != b->count) return false;
    for (uint16_t i = 0; i < a->count; ++i) {
        if (!same_slot(&a->slots[i], &b->slots[i])) return false;
    }
    return true;
}

static void collect_slots(void)
{
    s_count = 0;
    for (uint16_t i = 0; i < s_directory.count; ++i) {
        if (s_directory.slots[i].kind == s_kind) s_slots[s_count++] = s_directory.slots[i];
    }
    if (s_index >= s_count) s_index = s_count ? s_count - 1 : 0;
}

static void preview_deleted(lv_event_t *e)
{
    /* 缓冲跟随真正的 widget 删除，退场动画仍可安全绘制旧 screen。 */
    heap_caps_free(lv_event_get_user_data(e));
}

static void preview_placeholder(lv_obj_t *parent, const asset_slot_t *slot, int x, int box)
{
    lv_obj_t *name = ui_label(parent, slot->name[0] ? slot->name : "?");
    lv_obj_set_width(name, box);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(name, LV_ALIGN_CENTER, x, 0);
}

static void preview(lv_obj_t *parent, const asset_slot_t *slot, int x, int box, lv_opa_t opa)
{
    gif_player_t p;
    if (gif_player_open(&p, slot->offset) != ESP_OK) {
        preview_placeholder(parent, slot, x, box);
        return;
    }
    if (gif_player_decode_next(&p, NULL) != ESP_OK) {
        gif_player_close(&p);
        preview_placeholder(parent, slot, x, box);
        return;
    }
    uint16_t sw = gif_player_width(&p), sh = gif_player_height(&p);
    if (!sw || !sh) { gif_player_close(&p); preview_placeholder(parent, slot, x, box); return; }
    uint16_t w = sw >= sh ? box : (uint32_t)sw * box / sh;
    uint16_t h = sh >= sw ? box : (uint32_t)sh * box / sw;
    if (!w) w = 1;
    if (!h) h = 1;
    uint16_t *pixels = heap_caps_malloc((size_t)w * h * 2, MALLOC_CAP_SPIRAM);
    if (pixels) {
        const uint16_t *src = (const uint16_t *)gif_player_frame_buf(&p);
        /* 预览只保存缩小的第一帧，三张缩略图不会常驻三份完整动画缓冲。 */
        for (uint16_t y = 0; y < h; ++y)
            for (uint16_t xx = 0; xx < w; ++xx)
                pixels[y * w + xx] = src[((uint32_t)y * sh / h) * sw + (uint32_t)xx * sw / w];
        lv_obj_t *canvas = lv_canvas_create(parent);
        lv_canvas_set_buffer(canvas, pixels, w, h, LV_COLOR_FORMAT_RGB565);
        lv_obj_align(canvas, LV_ALIGN_CENTER, x, 0);
        lv_obj_set_style_opa(canvas, opa, 0);
        lv_obj_remove_flag(canvas, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(canvas, preview_deleted, LV_EVENT_DELETE, pixels);
    } else preview_placeholder(parent, slot, x, box);
    gif_player_close(&p);
}

static uint16_t selected_count(void)
{
    uint16_t n = 0;
    for (uint16_t i = 0; i < s_count; ++i) if (s_selected[i]) ++n;
    return n;
}

static void update_selection(void)
{
    bool selected = s_count && s_selected[s_index];
    lv_obj_set_style_bg_color(s_select, lv_color_hex(selected ? 0xE45F49 : 0x354350), 0);
    if (selected) lv_obj_remove_flag(s_check, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_check, LV_OBJ_FLAG_HIDDEN);
    if (s_count) lv_obj_remove_state(s_select, LV_STATE_DISABLED);
    else lv_obj_add_state(s_select, LV_STATE_DISABLED);
    if (selected_count()) lv_obj_remove_state(s_delete, LV_STATE_DISABLED);
    else lv_obj_add_state(s_delete, LV_STATE_DISABLED);
    lv_label_set_text_fmt(s_position, "%u / %u", s_count ? s_index + 1 : 0, s_count);
}

static void render(void)
{
    lv_obj_clean(s_previews);
    if (s_count) {
        if (s_count > 1) {
            preview(s_previews, &s_slots[(s_index + s_count - 1) % s_count], -188, 120, 128);
            preview(s_previews, &s_slots[(s_index + 1) % s_count], 188, 120, 128);
        }
        preview(s_previews, &s_slots[s_index], 0, 208, LV_OPA_COVER);
    } else {
        lv_obj_t *label = ui_i18n_label(s_previews, LV_I18N_ASSET_NONE);
        lv_obj_center(label);
    }
    update_selection();
}

bool ui_asset_picker_active(void) { return s_panel != NULL; }

static void panel_deleted(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) == s_panel) ui_asset_picker_destroy();
}

void ui_asset_picker_destroy(void)
{
    s_panel = s_previews = s_select = s_check = s_delete = s_position = s_error = NULL;
    s_closed = NULL;
    s_busy = false;
}

void ui_asset_picker_close(void)
{
    if (!s_panel || s_busy) return;
    lv_obj_t *panel = s_panel;
    ui_asset_picker_closed_cb_t cb = s_closed;
    uint16_t index = s_index;
    bool changed = s_changed;
    lv_display_t *display = lv_obj_get_display(panel);
    ui_asset_picker_destroy();
    lv_obj_delete(panel);
    /* KEY 取消时手指可能还按着：旧对象删除后不要在底页重新开始同一次触摸。 */
    for (lv_indev_t *indev = lv_indev_get_next(NULL); indev; indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_display(indev) == display &&
            lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER &&
            lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) lv_indev_wait_release(indev);
    }
    if (cb) cb(index, changed);
}

void ui_asset_picker_assets_changed(void)
{
    if (!s_panel || s_busy) return;
    asset_store_t current;
    if (svc_assets_directory_get(&current) != ESP_OK || !same_directory(&current, &s_directory)) {
        /* 自己删除产生的延迟广播可忽略；外部变化则撤销整个选择，避免复用旧序号。 */
        s_changed = true;
        ui_asset_picker_close();
    }
}

static void select_cb(lv_event_t *e)
{
    (void)e;
    if (!s_count || s_busy) return;
    s_selected[s_index] = !s_selected[s_index];
    update_selection();
}

static void cancel_cb(lv_event_t *e) { (void)e; ui_asset_picker_close(); }

static void delete_cb(lv_event_t *e)
{
    (void)e;
    if (s_busy || !selected_count()) return;
    ui_asset_picker_assets_changed();
    if (!s_panel) return;
    s_busy = true;
    lv_obj_add_state(s_delete, LV_STATE_DISABLED);
    asset_slot_t failed[ASSET_STORE_MAX_SLOTS];
    uint16_t failures = 0;
    for (uint16_t i = 0; i < s_count; ++i) {
        if (!s_selected[i]) continue;
        /* 服务在目录互斥内再次验证完整身份并删除；前一项删除不会让后一项错位。 */
        esp_err_t err = svc_assets_delete_slot(&s_slots[i]);
        if (err == ESP_OK) s_changed = true;
        else {
            failed[failures++] = s_slots[i];
            ESP_LOGW(TAG, "%s: delete failed (%s)", s_slots[i].name, esp_err_to_name(err));
        }
    }
    if (svc_assets_directory_get(&s_directory) != ESP_OK) {
        s_busy = false;
        s_changed = true;
        ui_asset_picker_close();
        return;
    }
    /* 原当前位置之前仍存活的数量，就是刷新后当前项/下一项的位置。 */
    uint16_t next_index = 0;
    for (uint16_t i = 0; i < s_index; ++i)
        for (uint16_t j = 0; j < s_directory.count; ++j)
            if (same_slot(&s_slots[i], &s_directory.slots[j])) { ++next_index; break; }
    s_index = next_index;
    collect_slots();
    memset(s_selected, 0, sizeof(s_selected));
    for (uint16_t i = 0; i < s_count; ++i)
        for (uint16_t j = 0; j < failures; ++j)
            if (same_slot(&s_slots[i], &failed[j])) s_selected[i] = true;
    s_busy = false;
    if (!failures) ui_asset_picker_close();
    else {
        render();
        lv_obj_remove_flag(s_error, LV_OBJ_FLAG_HIDDEN);
    }
}

static void gesture_cb(lv_event_t *e)
{
    lv_event_stop_bubbling(e);
    if (s_busy || s_count < 2) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT) s_index = (s_index + 1) % s_count;
    else if (dir == LV_DIR_RIGHT) s_index = (s_index + s_count - 1) % s_count;
    else return;
    lv_indev_wait_release(indev);
    render();
}

void ui_asset_picker_open(asset_kind_t kind, uint16_t initial,
                          ui_asset_picker_closed_cb_t on_close)
{
    if (s_panel || (kind != ASSET_KIND_IMAGE && kind != ASSET_KIND_ANIM)) return;
    /* 页面管理器的 current 已更新时，LVGL active screen 仍可能在上一页。 */
    if (lv_display_get_screen_loading(NULL)) return;
    svc_assets_status_t status;
    if (svc_assets_status_get(&status) != ESP_OK || status.state == SVC_ASSETS_STATE_RECEIVING) return;
    if (svc_assets_directory_get(&s_directory) != ESP_OK) return;
    s_kind = kind;
    s_index = initial;
    s_closed = on_close;
    s_changed = s_busy = false;
    memset(s_selected, 0, sizeof(s_selected));
    collect_slots();
    s_panel = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_panel);
    lv_obj_set_size(s_panel, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_panel, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_panel, 192, 0);
    lv_obj_set_style_text_color(s_panel, lv_color_white(), 0);
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_panel, gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(s_panel, panel_deleted, LV_EVENT_DELETE, NULL);
    s_previews = lv_obj_create(s_panel);
    lv_obj_remove_style_all(s_previews);
    lv_obj_set_size(s_previews, LV_PCT(100), 232);
    lv_obj_align(s_previews, LV_ALIGN_CENTER, 0, -5);
    lv_obj_remove_flag(s_previews, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    s_select = lv_button_create(s_panel);
    lv_obj_set_size(s_select, 56, 56);
    lv_obj_align(s_select, LV_ALIGN_TOP_MID, 0, 46);
    lv_obj_set_style_radius(s_select, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_select, 2, 0);
    lv_obj_set_style_border_color(s_select, lv_color_hex(0xCCD3D9), 0);
    ui_disable_transition(s_select, 0);
    lv_obj_add_event_cb(s_select, select_cb, LV_EVENT_CLICKED, NULL);
    s_check = lv_label_create(s_select);
    /* 勾选使用默认符号字体，不依赖 CJK 字体是否包含 U+F00C。 */
    lv_obj_set_style_text_font(s_check, LV_FONT_DEFAULT, 0);
    lv_label_set_text(s_check, LV_SYMBOL_OK);
    lv_obj_center(s_check);
    s_delete = ui_button(s_panel, LV_I18N_ASSET_DELETE, delete_cb, NULL);
    ui_apply_font(lv_obj_get_child(s_delete, 0), UI_FONT_ROLE_CAPTION);
    ui_i18n_tag(lv_obj_get_child(s_delete, 0), LV_I18N_ASSET_DELETE, UI_FONT_ROLE_CAPTION);
    lv_obj_set_size(s_delete, 116, 48);
    lv_obj_align(s_delete, LV_ALIGN_BOTTOM_MID, -66, -66);
    lv_obj_set_style_bg_color(s_delete, lv_color_hex(0x924737), 0);
    lv_obj_t *cancel = ui_button(s_panel, LV_I18N_TRANSFER_CANCEL, cancel_cb, NULL);
    ui_apply_font(lv_obj_get_child(cancel, 0), UI_FONT_ROLE_CAPTION);
    ui_i18n_tag(lv_obj_get_child(cancel, 0), LV_I18N_TRANSFER_CANCEL, UI_FONT_ROLE_CAPTION);
    lv_obj_set_size(cancel, 116, 48);
    lv_obj_align(cancel, LV_ALIGN_BOTTOM_MID, 66, -66);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(0x354350), 0);
    s_position = ui_label(s_panel, "");
    ui_apply_font(s_position, UI_FONT_ROLE_CAPTION);
    lv_obj_align(s_position, LV_ALIGN_BOTTOM_MID, 0, -36);
    s_error = ui_i18n_label(s_panel, LV_I18N_ASSET_DELETE_FAILED);
    ui_apply_font(s_error, UI_FONT_ROLE_CAPTION);
    ui_i18n_tag(s_error, LV_I18N_ASSET_DELETE_FAILED, UI_FONT_ROLE_CAPTION);
    lv_obj_align(s_error, LV_ALIGN_BOTTOM_MID, 0, -120);
    lv_obj_set_style_text_color(s_error, lv_color_hex(0xFF9A86), 0);
    lv_obj_add_flag(s_error, LV_OBJ_FLAG_HIDDEN);
    render();
}
