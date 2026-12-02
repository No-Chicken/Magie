#include "ui_app_font.h"
#include "tinyrt_package.h"
#include "ui_fonts.h"
#include "src/misc/lv_text_private.h"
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
    if (!glyph_pixels(face, glyph) || glyph[6] > 96u || glyph[7] > 96u) return false;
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

static const uint32_t sizes[] = { 18, 24, 36, 48 };
static const ui_font_role_t roles[] = {
    UI_FONT_ROLE_CAPTION, UI_FONT_ROLE_BODY, UI_FONT_ROLE_TITLE, UI_FONT_ROLE_MENU_TITLE
};

static unsigned size_index(uint32_t px)
{
    for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i)
        if (sizes[i] == px) return i;
    return 1;
}

void ui_app_fonts_init(ui_app_fonts_t *fonts, const app_font_t *font)
{
    uint32_t size;
    const uint8_t *data = app_font_data(font, &size);
    memset(fonts, 0, sizeof(*fonts));
    if (size < 32u || memcmp(data, "TRFNT001", 8) != 0) return;
    uint32_t faces = le32(data + 16), table = le32(data + 20);
    if (faces > 4u || !fits(size, table, faces * 32u)) return;
    for (uint32_t i = 0; i < faces; ++i) {
        const uint8_t *item = data + table + i * 32u;
        uint32_t px = le16(item), count = le32(item + 8);
        unsigned index = size_index(px);
        if (sizes[index] != px || !count || count > 8000u) continue;
        uint32_t unicode = le32(item + 12), glyph = le32(item + 16);
        uint32_t bitmap = le32(item + 20), length = le32(item + 24);
        if (!fits(size, unicode, count * 4u) || !fits(size, glyph, count * 12u) ||
            !fits(size, bitmap, length)) continue;
        ui_app_font_face_t *face = &fonts->faces[index];
        face->codepoints = data + unicode;
        face->glyphs = data + glyph;
        face->bitmap = data + bitmap;
        face->count = count;
        face->bitmap_offset = bitmap;
        face->bitmap_size = length;
        face->custom = (lv_font_t){
            .get_glyph_dsc = glyph_descriptor,
            .get_glyph_bitmap = glyph_bitmap,
            .line_height = le16(item + 2),
            .base_line = (int16_t)le16(item + 4),
            .dsc = face,
            .fallback = ui_font_get(roles[index])->font,
        };
    }
}

const lv_font_t *ui_app_fonts_custom(const ui_app_fonts_t *fonts, uint32_t px)
{
    unsigned index = size_index(px);
    const ui_app_font_face_t *face = fonts ? &fonts->faces[index] : NULL;
    return face && sizes[index] == px && face->count ? &face->custom : NULL;
}

enum { MENU_TITLE_PX = 28, PACKAGED_TITLE_PX = 24 };

static bool is_full_width_letter(uint32_t cp)
{
    return (cp >= 0x3041 && cp <= 0x30fa) || (cp >= 0x3400 && cp <= 0x9fff) ||
           (cp >= 0xac00 && cp <= 0xd7a3) || (cp >= 0x20000 && cp <= 0x323af);
}

static bool usable_em(uint32_t em_q4)
{
    return em_q4 >= 18 * 16 && em_q4 <= 30 * 16;
}

/* A nominal 24 px face can have a smaller design em. Measure a full-width letter
 * in the title or, for Latin, match the same capital's ink height to the menu font. */
static uint16_t title_em_q4(const lv_font_t *font, const lv_font_t *system, const char *title)
{
    const ui_app_font_face_t *face = font->dsc;
    uint32_t at = 0;
    uint16_t latin_em = 0;
    while (title[at]) {
        uint32_t cp = lv_text_encoded_next(title, &at);
        bool full_width = is_full_width_letter(cp);
        if (!full_width && (latin_em || cp < 'A' || cp > 'Z')) continue;
        lv_font_glyph_dsc_t glyph;
        if (!glyph_descriptor(font, &glyph, cp, 0)) continue;
        if (full_width) {
            uint16_t advance = le16(face->glyphs + glyph.gid.index * 12u + 4);
            if (usable_em(advance)) return advance;
        } else {
            lv_font_glyph_dsc_t native;
            if (lv_font_get_glyph_dsc(system, &native, cp, 0) && !native.is_placeholder && native.box_h) {
                uint32_t em = (MENU_TITLE_PX * 16u * glyph.box_h + native.box_h / 2u) / native.box_h;
                if (usable_em(em)) latin_em = (uint16_t)em;
            }
        }
    }
    return latin_em ? latin_em : PACKAGED_TITLE_PX * 16;
}

static int32_t menu_px(int32_t value, uint16_t em_q4)
{
    int32_t half = em_q4 / 2;
    return (value * (MENU_TITLE_PX * 16) + (value < 0 ? -half : half)) / em_q4;
}

static bool menu_glyph_descriptor(const lv_font_t *font, lv_font_glyph_dsc_t *out,
                                  uint32_t letter, uint32_t next)
{
    const ui_app_menu_font_t *menu = font->dsc;
    const ui_app_font_face_t *face = menu->source;
    if (!glyph_descriptor(&face->custom, out, letter, next)) return false;
    const uint8_t *glyph = face->glyphs + out->gid.index * 12u;
    uint16_t advance = le16(glyph + 4);
    /* A single package can combine e.g. 21px ideographs and 24px kana from its fallback face. */
    uint16_t em_q4 = is_full_width_letter(letter) && usable_em(advance) ? advance : menu->em_q4;
    out->adv_w = (uint16_t)((advance * MENU_TITLE_PX + em_q4 / 2u) / em_q4);
    /* Widths are at most 96 and offsets are int8_t before scaling by at most 28/18. */
    out->box_w = (uint16_t)menu_px(out->box_w, em_q4);
    out->box_h = (uint16_t)menu_px(out->box_h, em_q4);
    out->ofs_x = (int16_t)menu_px(out->ofs_x, em_q4);
    out->ofs_y = (int16_t)menu_px(out->ofs_y, em_q4);
    out->format = LV_FONT_GLYPH_FORMAT_A8;
    return true;
}

/* Source pixel centres in Q8, clamped to the edges of this tightly cropped glyph. */
static uint32_t source_coord(uint32_t pixel, uint32_t src_size, uint32_t dst_size)
{
    int32_t coord = (int32_t)(((2u * pixel + 1u) * src_size * 128u) / dst_size) - 128;
    return (uint32_t)LV_CLAMP(0, coord, (int32_t)(src_size - 1u) * 256);
}

static uint32_t alpha4(const uint8_t *bitmap, uint32_t index)
{
    uint8_t byte = bitmap[index / 2u];
    return (index & 1u) ? byte & 15u : byte >> 4;
}

static const void *menu_glyph_bitmap(lv_font_glyph_dsc_t *glyph, lv_draw_buf_t *draw_buf)
{
    const ui_app_menu_font_t *menu = glyph->resolved_font->dsc;
    const ui_app_font_face_t *face = menu->source;
    const uint8_t *record = face->glyphs + glyph->gid.index * 12u;
    const uint8_t *src = glyph_pixels(face, record);
    uint32_t w = record[6], h = record[7];
    if (!src || !draw_buf || !w || !h) return NULL;
    for (uint32_t y = 0; y < glyph->box_h; ++y) {
        uint32_t sy = source_coord(y, h, glyph->box_h);
        uint32_t top = (sy >> 8) * w, bottom = LV_MIN(top + w, (h - 1u) * w);
        uint32_t fy = sy & 255u;
        uint8_t *dst = draw_buf->data + y * draw_buf->header.stride;
        for (uint32_t x = 0; x < glyph->box_w; ++x) {
            uint32_t sx = source_coord(x, w, glyph->box_w);
            uint32_t left = sx >> 8, right = LV_MIN(left + 1u, w - 1u), fx = sx & 255u;
            uint32_t a = alpha4(src, top + left) * (256 - fx) + alpha4(src, top + right) * fx;
            uint32_t b = alpha4(src, bottom + left) * (256 - fx) + alpha4(src, bottom + right) * fx;
            dst[x] = (uint8_t)(((a * (256 - fy) + b * fy) * 17u + 32768u) >> 16);
        }
    }
    lv_draw_buf_flush_cache(draw_buf, NULL);
    return draw_buf;
}

const lv_font_t *ui_app_font_menu_title(const ui_app_fonts_t *fonts, const char *title, ui_app_menu_font_t *menu)
{
    const lv_font_t *system = ui_font_get(UI_FONT_ROLE_MENU_ITEM)->font;
    const lv_font_t *source = ui_app_fonts_custom(fonts, 24);
    if (!source) return system;
    menu->source = source->dsc;
    menu->em_q4 = title_em_q4(source, system, title);
    menu->font = (lv_font_t){
        .get_glyph_dsc = menu_glyph_descriptor, .get_glyph_bitmap = menu_glyph_bitmap,
        .line_height = system->line_height, .base_line = system->base_line,
        .dsc = menu, .fallback = system,
    };
    return &menu->font;
}

const lv_font_t *ui_app_fonts_get(const ui_app_fonts_t *fonts, uint32_t px)
{
    const lv_font_t *custom = ui_app_fonts_custom(fonts, sizes[size_index(px)]);
    return custom ? custom : ui_font_get(roles[size_index(px)])->font;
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
