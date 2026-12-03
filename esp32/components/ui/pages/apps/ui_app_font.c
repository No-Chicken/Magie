#include "ui_app_font.h"
#include "tinyrt_package.h"
#include "ui_fonts.h"
#include <string.h>

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)le16(p) | ((uint32_t)le16(p + 2) << 16);
}

static bool fits(uint32_t size, uint32_t offset, uint32_t bytes)
{
    return offset <= size && bytes <= size - offset;
}

static const uint8_t *glyph_pixels(const ui_app_font_face_t *face, const uint8_t *glyph)
{
    uint32_t offset = le32(glyph);
    uint32_t bytes = ((uint32_t)glyph[6] * glyph[7] + 1u) / 2u;
    if (offset < face->bitmap_offset ||
        !fits(face->bitmap_size, offset - face->bitmap_offset, bytes)) return NULL;
    return face->bitmap + (offset - face->bitmap_offset);
}

static bool glyph_descriptor(const lv_font_t *font, lv_font_glyph_dsc_t *out,
                             uint32_t letter, uint32_t next)
{
    (void)next;
    const ui_app_font_face_t *face = font->dsc;
    uint32_t lo = 0, hi = face->count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (le32(face->codepoints + mid * 4u) < letter) lo = mid + 1u;
        else hi = mid;
    }
    if (lo == face->count || le32(face->codepoints + lo * 4u) != letter) return false;
    const uint8_t *glyph = face->glyphs + lo * 12u;
    if (!glyph_pixels(face, glyph) || glyph[6] > 2u * face->px || glyph[7] > 2u * face->px) return false;
    out->adv_w = (uint16_t)((le16(glyph + 4) + 8u) >> 4);
    out->box_w = glyph[6];
    out->box_h = glyph[7];
    out->ofs_x = (int8_t)glyph[8];
    out->ofs_y = (int8_t)glyph[9];
    out->stride = 0;
    out->format = LV_FONT_GLYPH_FORMAT_A4;
    out->is_placeholder = false;
    out->gid.index = lo;
    return true;
}

static const void *glyph_bitmap(lv_font_glyph_dsc_t *glyph, lv_draw_buf_t *draw_buf)
{
    const ui_app_font_face_t *face = glyph->resolved_font->dsc;
    const uint8_t *src = glyph_pixels(face, face->glyphs + glyph->gid.index * 12u);
    if (!src || !glyph->box_w || !glyph->box_h) return NULL;
    if (glyph->req_raw_bitmap) return src;
    if (!draw_buf) return NULL;
    uint32_t stride = draw_buf->header.stride;
    uint32_t pixel = 0;
    for (uint32_t y = 0; y < glyph->box_h; ++y) {
        uint8_t *dst = draw_buf->data + y * stride;
        for (uint32_t x = 0; x < glyph->box_w; ++x, ++pixel) {
            uint8_t packed = src[pixel / 2u];
            dst[x] = (uint8_t)(((pixel & 1u) ? packed & 15u : packed >> 4) * 17u);
        }
    }
    lv_draw_buf_flush_cache(draw_buf, NULL);
    return draw_buf;
}

/* System fonts an app face falls back to, in ascending size. */
static const struct { uint32_t px; ui_font_role_t role; } system_sizes[] = {
    { 18, UI_FONT_ROLE_CAPTION }, { 24, UI_FONT_ROLE_BODY }, { 28, UI_FONT_ROLE_MENU_ITEM },
    { 36, UI_FONT_ROLE_TITLE }, { 48, UI_FONT_ROLE_MENU_TITLE },
};

static const lv_font_t *system_font(uint32_t px)
{
    unsigned best = 0;
    for (unsigned i = 1; i < sizeof(system_sizes) / sizeof(system_sizes[0]); ++i) {
        uint32_t a = system_sizes[i].px > px ? system_sizes[i].px - px : px - system_sizes[i].px;
        uint32_t b = system_sizes[best].px > px ? system_sizes[best].px - px : px - system_sizes[best].px;
        if (a < b) best = i;
    }
    return ui_font_get(system_sizes[best].role)->font;
}

/* Schema 1 holds 1..4 faces from 18/24/36/48; schema 2 holds 1..16 (family, px)
 * faces. The package verifier already checked every bound; this only indexes. */
void ui_app_fonts_init(ui_app_fonts_t *fonts, const app_font_t *font)
{
    uint32_t size;
    const uint8_t *data = app_font_data(font, &size);
    memset(fonts, 0, sizeof(*fonts));
    if (size < 32u || memcmp(data, "TRFNT001", 8) != 0) return;
    uint32_t schema = le16(data + 8), faces = le32(data + 16), table = le32(data + 20);
    uint32_t limit = schema == 2 ? 16u : 4u;
    if ((schema != 1 && schema != 2) || faces > limit || !fits(size, table, faces * 32u)) return;
    for (uint32_t i = 0; i < faces; ++i) {
        const uint8_t *item = data + table + i * 32u;
        uint32_t px = le16(item), family = le16(item + 6), count = le32(item + 8);
        if (px < 12u || px > 96u || family > 15u || !count || count > 8000u) continue;
        uint32_t unicode = le32(item + 12), glyph = le32(item + 16);
        uint32_t bitmap = le32(item + 20), length = le32(item + 24);
        if (!fits(size, unicode, count * 4u) || !fits(size, glyph, count * 12u) ||
            !fits(size, bitmap, length)) continue;
        ui_app_font_face_t *face = &fonts->faces[fonts->count++];
        face->codepoints = data + unicode;
        face->glyphs = data + glyph;
        face->bitmap = data + bitmap;
        face->count = count;
        face->bitmap_offset = bitmap;
        face->bitmap_size = length;
        face->family = (uint16_t)family;
        face->px = (uint16_t)px;
        face->custom = (lv_font_t){
            .get_glyph_dsc = glyph_descriptor,
            .get_glyph_bitmap = glyph_bitmap,
            .line_height = le16(item + 2),
            .base_line = (int16_t)le16(item + 4),
            .dsc = face,
            .fallback = system_font(px),
        };
    }
}

const lv_font_t *ui_app_fonts_find(const ui_app_fonts_t *fonts, uint32_t family, uint32_t px)
{
    for (uint32_t i = 0; fonts && i < fonts->count; ++i)
        if (fonts->faces[i].family == family && fonts->faces[i].px == px)
            return &fonts->faces[i].custom;
    return NULL;
}

const lv_font_t *ui_app_fonts_get(const ui_app_fonts_t *fonts, uint32_t font)
{
    uint32_t px = font & 0xffu;
    const lv_font_t *custom = ui_app_fonts_find(fonts, (font >> 8) & 0xffu, px);
    return custom ? custom : system_font(px);
}

int32_t ui_app_font_measure(const app_font_t *font, const char *text,
    uint32_t length, uint32_t px, uint32_t max_w, int32_t out[3])
{
    if (length > TINYRT_TEXT_MAX_BYTES) return -2;
    char terminated[TINYRT_TEXT_MAX_BYTES + 1u];
    memcpy(terminated, text, length);
    terminated[length] = '\0';
    ui_app_fonts_t fonts;
    ui_app_fonts_init(&fonts, font);
    const lv_font_t *chosen = ui_app_fonts_get(&fonts, px);
    lv_point_t size;
    lv_text_get_size(&size, terminated, chosen, 0, 0, max_w ? (int32_t)max_w : LV_COORD_MAX,
                     max_w ? LV_TEXT_FLAG_NONE : LV_TEXT_FLAG_EXPAND);
    out[0] = size.x;
    out[1] = size.y;
    out[2] = size.y / chosen->line_height;
    return 0;
}
