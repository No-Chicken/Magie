#include "ui_app_visual.h"
#include "ui_app_font_storage.h"
#include <zlib.h>

#define FONT(SIZE) LV_FONT_DECLARE(ui_app_font_##SIZE); \
    extern const ui_app_font_resource_t ui_app_font_##SIZE##_resource
FONT(16); FONT(18); FONT(20); FONT(28); FONT(38); FONT(58);
static const ui_app_font_resource_t *const resources[] = {
    &ui_app_font_16_resource, &ui_app_font_18_resource, &ui_app_font_20_resource,
    &ui_app_font_28_resource, &ui_app_font_38_resource, &ui_app_font_58_resource
};
static bool ready;

bool ui_app_fonts_init(void)
{
    if (ready) return true;
    uint8_t *pixels[6] = {0};
    for (unsigned i = 0; i < 6; ++i) {
        const ui_app_font_resource_t *r = resources[i];
        pixels[i] = lv_malloc(r->pixel_size);
        uLongf size = r->pixel_size;
        if (!pixels[i] || uncompress(pixels[i], &size, r->packed, r->packed_size) != Z_OK ||
            size != r->pixel_size) {
            for (unsigned j = 0; j < 6; ++j) lv_free(pixels[j]);
            return false;
        }
    }
    /* No draw thread has seen these App fonts yet. Never replace/free published
     * bitmaps: MenuHost can retain an outgoing screen while a new one mounts. */
    for (unsigned i = 0; i < 6; ++i) resources[i]->descriptor->glyph_bitmap = pixels[i];
    ready = true;
    return true;
}

const lv_font_t *ui_app_font(unsigned size)
{
    switch (size) {
    case 16: return &ui_app_font_16;
    case 18: return &ui_app_font_18;
    case 20: return &ui_app_font_20;
    case 28: return &ui_app_font_28;
    case 38: return &ui_app_font_38;
    case 58: return &ui_app_font_58;
    default: return &ui_app_font_18;
    }
}
