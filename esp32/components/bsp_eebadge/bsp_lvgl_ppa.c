#include "sdkconfig.h"
#include "soc/soc_caps.h"
#include "bsp_gfx.h"
#include "bsp_lvgl_ppa.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <string.h>
#include <stdatomic.h>
#if SOC_PPA_SUPPORTED
#include "lvgl.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "src/draw/sw/lv_draw_sw.h"

#define BSP_PPA_DRAW_UNIT_ID 81
static atomic_bool s_enabled = true;
static atomic_uint s_fills, s_pixels, s_fallbacks;
static lv_draw_unit_t *s_unit;

#if CONFIG_EEBADGE_HARDWARE_DIAGNOSTICS
static bool self_test(void)
{
    const unsigned stride = 480, rows = 32, bytes = stride * rows * 2;
    uint8_t *allocation = heap_caps_aligned_alloc(64, bytes + 128,
                                                  MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (!allocation) return false;
    uint16_t *pixels = (uint16_t *)(allocation + 64);
    bool ok = true;
    const uint16_t colors[] = {0x1234, 0xabcd, 0x3412};
    for (unsigned n = 0; n < sizeof(colors) / sizeof(colors[0]) && ok; n++) {
        memset(allocation, 0x5a, bytes + 128);
        ok = bsp_gfx_fill_rgb565(pixels, stride, rows, 3, 1, 450, 30, colors[n]);
        for (unsigned i = 0; i < 64 && ok; i++)
            ok = allocation[i] == 0x5a && allocation[bytes + 64 + i] == 0x5a;
        for (unsigned y = 0; y < rows && ok; y++) {
            for (unsigned x = 0; x < stride && ok; x++) {
                uint16_t expected = x >= 3 && x < 453 && y >= 1 && y < 31 ? colors[n] : 0x5a5a;
                ok = pixels[y * stride + x] == expected;
            }
        }
    }
    heap_caps_free(allocation);
    ESP_LOGI("bsp_lvgl_ppa", "stride/color/clip/canary self-test %s", ok ? "PASS" : "FAIL");
    return ok;
}
#endif

static int32_t evaluate(lv_draw_unit_t *unit, lv_draw_task_t *task)
{
    (void)unit;
    if (!atomic_load(&s_enabled) || task->type != LV_DRAW_TASK_TYPE_FILL) return 0;
    const lv_draw_fill_dsc_t *dsc = task->draw_dsc;
    lv_color_format_t cf = dsc->base.layer->color_format;
    if ((cf != LV_COLOR_FORMAT_RGB565 && cf != LV_COLOR_FORMAT_RGB565_SWAPPED) ||
        dsc->radius || dsc->grad.dir != LV_GRAD_DIR_NONE || dsc->opa <= LV_OPA_MAX) return 0;
    lv_area_t area;
    if (!lv_area_intersect(&area, &task->area, &task->clip_area) || lv_area_get_size(&area) < 1024) return 0;
    if (task->preference_score > 70) {
        task->preference_score = 70;
        task->preferred_draw_unit_id = BSP_PPA_DRAW_UNIT_ID;
    }
    return 1;
}

static int32_t dispatch(lv_draw_unit_t *unit, lv_layer_t *layer)
{
    /* PPA cache maintenance covers full rows, not only the fill rectangle.
     * LVGL's SW unit can run on another thread even with unit count == 1.
     * Defer until that layer is idle; the dispatcher cannot enqueue another
     * SW task while this synchronous DMA operation owns the layer. */
    for (lv_draw_task_t *pending = layer->draw_task_head; pending; pending = pending->next)
        if (pending->state == LV_DRAW_TASK_STATE_IN_PROGRESS) return LV_DRAW_UNIT_IDLE;
    lv_draw_task_t *task = lv_draw_get_available_task(layer, NULL, BSP_PPA_DRAW_UNIT_ID);
    if (!task || task->preferred_draw_unit_id != BSP_PPA_DRAW_UNIT_ID) return LV_DRAW_UNIT_IDLE;
    if (!lv_draw_layer_alloc_buf(layer)) return LV_DRAW_UNIT_IDLE;
    task->state = LV_DRAW_TASK_STATE_IN_PROGRESS;
    task->draw_unit = unit;
    lv_area_t area;
    if (lv_area_intersect(&area, &task->area, &task->clip_area)) {
        lv_draw_fill_dsc_t *dsc = task->draw_dsc;
        lv_draw_buf_t *buf = layer->draw_buf;
        uint16_t color = lv_color_to_u16(dsc->color);
        /* Keep the panel's existing byte order; a solid fill can swap its color
         * once instead of converting every rendered pixel at flush time. */
        if (buf->header.cf == LV_COLOR_FORMAT_RGB565_SWAPPED) color = (color << 8) | (color >> 8);
        bool ok = (uint64_t)buf->header.stride * buf->header.h <= buf->data_size &&
                  bsp_gfx_fill_rgb565((uint16_t *)buf->data, buf->header.stride / 2, buf->header.h,
                                     area.x1 - layer->buf_area.x1, area.y1 - layer->buf_area.y1,
                                     lv_area_get_width(&area), lv_area_get_height(&area), color);
        if (ok) {
            atomic_fetch_add(&s_fills, 1);
            atomic_fetch_add(&s_pixels, lv_area_get_size(&area));
        } else {
            atomic_fetch_add(&s_fallbacks, 1);
            lv_draw_sw_fill(task, dsc, &area);
        }
    }
    task->state = LV_DRAW_TASK_STATE_FINISHED;
    lv_draw_dispatch_request();
    return 1;
}

esp_err_t bsp_lvgl_ppa_init(void)
{
    if (s_unit) return ESP_OK;
    esp_err_t err = bsp_gfx_init();
    if (err != ESP_OK) return err;
#if CONFIG_EEBADGE_HARDWARE_DIAGNOSTICS
    if (!self_test()) return ESP_FAIL;
#endif
    s_unit = lv_draw_create_unit(sizeof(lv_draw_unit_t));
    if (!s_unit) return ESP_ERR_NO_MEM;
    s_unit->evaluate_cb = evaluate;
    s_unit->dispatch_cb = dispatch;
    s_unit->name = "EEBadge_PPA_FILL";
    ESP_LOGI("bsp_lvgl_ppa", "opaque RGB565 fills accelerated; panel byte order preserved");
    return ESP_OK;
}
void bsp_lvgl_ppa_stats(uint32_t *fills, uint32_t *pixels, uint32_t *fallbacks)
{
    *fills = atomic_exchange(&s_fills, 0);
    *pixels = atomic_exchange(&s_pixels, 0);
    *fallbacks = atomic_exchange(&s_fallbacks, 0);
}
void bsp_lvgl_ppa_enabled_set(bool enabled) { atomic_store(&s_enabled, enabled); }
#else
esp_err_t bsp_lvgl_ppa_init(void) { return ESP_ERR_NOT_SUPPORTED; }
void bsp_lvgl_ppa_stats(uint32_t *fills, uint32_t *pixels, uint32_t *fallbacks)
{ *fills = *pixels = *fallbacks = 0; }
void bsp_lvgl_ppa_enabled_set(bool enabled) { (void)enabled; }
#endif
