#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"

#if !LV_USE_FONT_COMPRESSED
#error "This equivalence test must exercise LVGL's real compressed-font decoder"
#endif

LV_FONT_DECLARE(font_cjk_18);
LV_FONT_DECLARE(font_cjk_24);
LV_FONT_DECLARE(font_cjk_36);
LV_FONT_DECLARE(font_cjk_48);
LV_FONT_DECLARE(baseline_font_cjk_18);
LV_FONT_DECLARE(baseline_font_cjk_24);
LV_FONT_DECLARE(baseline_font_cjk_36);
LV_FONT_DECLARE(baseline_font_cjk_48);

static void fail(unsigned size, uint32_t cp, const char *reason)
{
    fprintf(stderr, "FAIL font_cjk_%u U+%04lX: %s\n", size, (unsigned long)cp, reason);
    exit(EXIT_FAILURE);
}

#define CHECK(condition, reason) do { if (!(condition)) fail(size, cp, reason); } while (0)

static void compare_metrics(unsigned size, uint32_t cp,
                            const lv_font_glyph_dsc_t *actual,
                            const lv_font_glyph_dsc_t *reference)
{
#define METRIC(member) CHECK(actual->member == reference->member, "glyph " #member " differs")
    METRIC(adv_w);
    METRIC(box_w);
    METRIC(box_h);
    METRIC(ofs_x);
    METRIC(ofs_y);
    METRIC(stride);
    METRIC(format);
    METRIC(is_placeholder);
    METRIC(outline_stroke_width);
#undef METRIC
    /* Public adv_w is rounded to pixels. Also compare the stored fractional
     * advance so this test cannot overlook a subpixel spacing change. */
    const lv_font_fmt_txt_dsc_t *a = actual->resolved_font->dsc;
    const lv_font_fmt_txt_dsc_t *r = reference->resolved_font->dsc;
    CHECK(a->glyph_dsc[actual->gid.index].adv_w ==
          r->glyph_dsc[reference->gid.index].adv_w, "stored fractional advance differs");
}

static uint64_t compare_pixels(unsigned size, uint32_t cp,
                               lv_font_glyph_dsc_t *actual,
                               lv_font_glyph_dsc_t *reference)
{
    const unsigned width = reference->box_w;
    const unsigned height = reference->box_h;
    if (!width || !height) return 0;
    lv_draw_buf_t *a = lv_draw_buf_create(width, height, LV_COLOR_FORMAT_A8, 0);
    lv_draw_buf_t *r = lv_draw_buf_create(width, height, LV_COLOR_FORMAT_A8, 0);
    CHECK(a && r, "A8 draw-buffer allocation failed");
    /* Different sentinels expose pixels accidentally left unwritten by either
     * decoder. Padding bytes are deliberately excluded from equivalence. */
    memset(a->data, 0x55, a->data_size);
    memset(r->data, 0xAA, r->data_size);
    CHECK(lv_font_get_glyph_bitmap(reference, r) == r, "reference bitmap decode failed");
    CHECK(lv_font_get_glyph_bitmap(actual, a) == a, "compressed bitmap decode failed");
    CHECK(a->header.cf == LV_COLOR_FORMAT_A8 && r->header.cf == LV_COLOR_FORMAT_A8,
          "decoder did not produce A8 pixels");
    CHECK(a->header.stride >= width && r->header.stride >= width, "invalid A8 row stride");
    for (unsigned y = 0; y < height; ++y) {
        const uint8_t *actual_row = lv_draw_buf_goto_xy(a, 0, y);
        const uint8_t *reference_row = lv_draw_buf_goto_xy(r, 0, y);
        if (memcmp(actual_row, reference_row, width) == 0) continue;
        for (unsigned x = 0; x < width; ++x) {
            if (actual_row[x] == reference_row[x]) continue;
            fprintf(stderr, "Pixel (%u,%u): reference=%u compressed=%u\n",
                    x, y, reference_row[x], actual_row[x]);
            fail(size, cp, "decoded glyph pixels differ");
        }
    }
    lv_font_glyph_release_draw_data(reference);
    lv_font_glyph_release_draw_data(actual);
    lv_draw_buf_destroy(r);
    lv_draw_buf_destroy(a);
    return (uint64_t)width * height;
}

static void compare_font(unsigned size, const lv_font_t *actual, const lv_font_t *reference)
{
    uint32_t cp = 0;
#define FONT_METRIC(member) CHECK(actual->member == reference->member, "font " #member " differs")
    FONT_METRIC(line_height);
    FONT_METRIC(base_line);
    FONT_METRIC(subpx);
    FONT_METRIC(kerning);
    FONT_METRIC(underline_position);
    FONT_METRIC(underline_thickness);
#undef FONT_METRIC
    CHECK(actual->fallback == NULL && reference->fallback == NULL, "unexpected fallback font");
    const lv_font_fmt_txt_dsc_t *a = actual->dsc;
    const lv_font_fmt_txt_dsc_t *r = reference->dsc;
    CHECK(a && r, "missing native font descriptor");
    CHECK(a->bpp == 4 && r->bpp == 4, "expected matching 4 bpp fonts");
    CHECK(r->bitmap_format == LV_FONT_FMT_TXT_PLAIN, "reference must be uncompressed");
    CHECK(a->bitmap_format == LV_FONT_FMT_TXT_COMPRESSED ||
          a->bitmap_format == LV_FONT_FMT_TXT_COMPRESSED_NO_PREFILTER,
          "candidate must use compressed storage");
    CHECK(a->kern_dsc == NULL && r->kern_dsc == NULL,
          "these generated UI subsets must not introduce kerning tables");

    unsigned glyphs = 0, bitmap_glyphs = 0;
    uint64_t pixels = 0;
    for (cp = 32; cp <= 65535; ++cp) {
        lv_font_glyph_dsc_t raw_reference = {0}, raw_actual = {0};
        bool has_reference = reference->get_glyph_dsc(reference, &raw_reference, cp, 0) &&
                             !raw_reference.is_placeholder;
        bool has_actual = actual->get_glyph_dsc(actual, &raw_actual, cp, 0) &&
                          !raw_actual.is_placeholder;
        CHECK(has_actual == has_reference, "glyph coverage differs");
        if (!has_reference) continue;
        lv_font_glyph_dsc_t reference_glyph = {0}, actual_glyph = {0};
        CHECK(lv_font_get_glyph_dsc(reference, &reference_glyph, cp, 0), "reference resolution failed");
        CHECK(lv_font_get_glyph_dsc(actual, &actual_glyph, cp, 0), "candidate resolution failed");
        CHECK(reference_glyph.resolved_font == reference && actual_glyph.resolved_font == actual,
              "glyph unexpectedly resolved through a fallback");
        compare_metrics(size, cp, &actual_glyph, &reference_glyph);
        uint64_t glyph_pixels = compare_pixels(size, cp, &actual_glyph, &reference_glyph);
        pixels += glyph_pixels;
        bitmap_glyphs += glyph_pixels != 0;
        ++glyphs;
    }
    CHECK(glyphs > 0 && bitmap_glyphs > 0, "empty font comparison");
    printf("PASS font_cjk_%u: %u glyphs (%u bitmaps), %llu A8 pixels identical\n",
           size, glyphs, bitmap_glyphs, (unsigned long long)pixels);
}

int main(void)
{
    lv_init();
    compare_font(18, &font_cjk_18, &baseline_font_cjk_18);
    compare_font(24, &font_cjk_24, &baseline_font_cjk_24);
    compare_font(36, &font_cjk_36, &baseline_font_cjk_36);
    compare_font(48, &font_cjk_48, &baseline_font_cjk_48);
    lv_deinit();
    puts("PASS compressed storage preserves CJK 18/24/36/48 metrics and every decoded glyph pixel");
    return EXIT_SUCCESS;
}
