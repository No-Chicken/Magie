/* 输出实际 LVGL 解码后的所有字号字形，用于验证存储压缩不改变像素和度量。 */
#include <stdio.h>
#include <stdlib.h>
#include "lvgl.h"

LV_FONT_DECLARE(font_cjk_18);
LV_FONT_DECLARE(font_cjk_24);
LV_FONT_DECLARE(font_cjk_28);
LV_FONT_DECLARE(font_cjk_36);
LV_FONT_DECLARE(font_cjk_48);
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL font pixels: %s\n", #x); exit(1); } } while (0)

void test_font_pixels(void)
{
    const lv_font_t *fonts[] = {&font_cjk_18, &font_cjk_24, &font_cjk_28, &font_cjk_36, &font_cjk_48};
    FILE *output = fopen("build/ui_tests/font_pixels.bin", "wb"); CHECK(output);
    unsigned count = 0;
    for (unsigned f = 0; f < sizeof(fonts) / sizeof(fonts[0]); ++f) {
        for (uint32_t cp = 32; cp < 65536; ++cp) {
            lv_font_glyph_dsc_t g;
            if (!lv_font_get_glyph_dsc(fonts[f], &g, cp, 0) || g.is_placeholder) continue;
            int32_t metrics[] = {(int32_t)f, (int32_t)cp, g.box_w, g.box_h, g.adv_w,
                g.ofs_x, g.ofs_y, fonts[f]->line_height, fonts[f]->base_line};
            CHECK(fwrite(metrics, sizeof(metrics), 1, output) == 1); count++;
            if (!g.box_w || !g.box_h) continue;
            lv_draw_buf_t *buf = lv_draw_buf_create(g.box_w, g.box_h, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
            CHECK(buf && lv_font_get_glyph_bitmap(&g, buf) == buf);
            for (unsigned y = 0; y < g.box_h; ++y)
                CHECK(fwrite(buf->data + y * buf->header.stride, g.box_w, 1, output) == 1);
            lv_font_glyph_release_draw_data(&g); lv_draw_buf_destroy(buf);
        }
    }
    CHECK(fclose(output) == 0);
    printf("PASS decoded font pixels: %u glyphs across CJK 18/24/28/36/48\n", count);
}
