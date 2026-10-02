#include "simulator_round_display.h"
#include "src/core/lv_obj_event_private.h"
#include <cmath>

static constexpr int diameter = 466;
static constexpr unsigned surround = 0x2b;
static uint32_t mask_pixels[diameter * diameter];
static lv_image_dsc_t mask_image;

static bool inside_circle(int x, int y)
{
    const int dx = 2 * x + 1 - diameter;
    const int dy = 2 * y + 1 - diameter;
    return dx * dx + dy * dy <= diameter * diameter;
}

static void mask_hit_test(lv_event_t *event)
{
    auto *hit = static_cast<lv_hit_test_info_t *>(lv_event_get_param(event));
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target_obj(event), &bounds);
    const int x = hit->point->x - bounds.x1;
    const int y = hit->point->y - bounds.y1;
    hit->res = x >= 0 && x < diameter && y >= 0 && y < diameter && !inside_circle(x, y);
}

bool simulator_round_display_init(lv_display_t *display)
{
    if(lv_display_get_horizontal_resolution(display) != diameter ||
       lv_display_get_vertical_resolution(display) != diameter) return false;

    for(int y = 0; y < diameter; ++y) {
        for(int x = 0; x < diameter; ++x) {
            const double dx = x + 0.5 - diameter / 2.0;
            const double dy = y + 0.5 - diameter / 2.0;
            const double edge = std::sqrt(dx * dx + dy * dy) - diameter / 2.0 + 0.5;
            const unsigned alpha = edge <= 0 ? 0 : edge >= 1 ? 255 : static_cast<unsigned>(edge * 255 + 0.5);
            mask_pixels[y * diameter + x] = (alpha << 24) | 0x002b2b2b;
        }
    }
    mask_image.header.magic = LV_IMAGE_HEADER_MAGIC;
    mask_image.header.cf = LV_COLOR_FORMAT_ARGB8888;
    mask_image.header.w = diameter;
    mask_image.header.h = diameter;
    mask_image.header.stride = diameter * 4;
    mask_image.data_size = sizeof(mask_pixels);
    mask_image.data = reinterpret_cast<const uint8_t *>(mask_pixels);

    /* 系统层跨 screen/页面动画保留遮罩，圆心透明且不抢占正常触摸。 */
    lv_obj_t *mask = lv_image_create(lv_display_get_layer_sys(display));
    if(!mask) return false;
    lv_image_set_src(mask, &mask_image);
    lv_obj_set_pos(mask, 0, 0);
    lv_obj_add_flag(mask, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_ADV_HITTEST));
    lv_obj_remove_flag(mask, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_CHAIN |
                         LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_CLICK_FOCUSABLE));
    lv_obj_add_event_cb(mask, mask_hit_test, LV_EVENT_HIT_TEST, nullptr);
    return true;
}

void simulator_round_display_mask_snapshot(lv_draw_buf_t *snapshot)
{
    /* snapshot(screen) 不包含系统层；用同一份 alpha 遮罩补齐截图边界。 */
    if(snapshot->header.cf != LV_COLOR_FORMAT_XRGB8888 ||
       snapshot->header.w != diameter || snapshot->header.h != diameter) return;
    for(int y = 0; y < diameter; ++y) {
        uint8_t *row = snapshot->data + y * snapshot->header.stride;
        for(int x = 0; x < diameter; ++x) {
            const unsigned alpha = mask_pixels[y * diameter + x] >> 24;
            if(!alpha) continue;
            for(int channel = 0; channel < 3; ++channel) {
                uint8_t &value = row[x * 4 + channel];
                value = static_cast<uint8_t>((value * (255 - alpha) + surround * alpha + 127) / 255);
            }
        }
    }
}
