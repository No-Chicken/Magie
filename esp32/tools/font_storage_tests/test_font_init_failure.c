#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include "ui_app_visual.h"

static bool tracking;
static unsigned fail_at, calls, allocated, freed;
static void *owned[6];

void *__real_lv_malloc(size_t size);
void __real_lv_free(void *pointer);

static void require(bool condition, const char *reason)
{
    if (!condition) {
        fprintf(stderr, "FAIL init allocation %u: %s\n", fail_at, reason);
        exit(EXIT_FAILURE);
    }
}

void *__wrap_lv_malloc(size_t size)
{
    if (tracking && ++calls == fail_at) return NULL;
    void *pointer = __real_lv_malloc(size);
    if (tracking && pointer) {
        require(allocated < 6, "unexpected extra font allocation");
        owned[allocated++] = pointer;
    }
    return pointer;
}

void __wrap_lv_free(void *pointer)
{
    if (tracking && pointer) {
        bool found = false;
        for (unsigned i = 0; i < allocated; ++i) {
            if (owned[i] == pointer) {
                owned[i] = NULL;
                found = true;
                ++freed;
                break;
            }
        }
        require(found, "free did not belong to this initialization attempt");
    }
    __real_lv_free(pointer);
}

int main(int argc, char **argv)
{
    require(argc == 2, "expected failure allocation index");
    fail_at = (unsigned)strtoul(argv[1], NULL, 10);
    require(fail_at >= 1 && fail_at <= 6, "invalid failure index");
    lv_init();
    const unsigned sizes[] = {16, 18, 20, 28, 38, 58};
    for (unsigned i = 0; i < 6; ++i)
        require(((const lv_font_fmt_txt_dsc_t *)ui_app_font(sizes[i])->dsc)->glyph_bitmap == NULL,
                "font was published before initialization");
    tracking = true;
    require(!ui_app_fonts_init(), "injected allocation failure was not returned");
    tracking = false;
    require(calls == fail_at && allocated == fail_at - 1, "failure injection did not hit expected allocation");
    require(freed == allocated, "failed initialization leaked earlier allocations");
    for (unsigned i = 0; i < 6; ++i)
        require(((const lv_font_fmt_txt_dsc_t *)ui_app_font(sizes[i])->dsc)->glyph_bitmap == NULL,
                "failed initialization partially published glyphs");
    require(ui_app_fonts_init(), "retry after failed initialization did not succeed");
    const uint8_t *published[6];
    for (unsigned i = 0; i < 6; ++i) {
        const lv_font_fmt_txt_dsc_t *descriptor = ui_app_font(sizes[i])->dsc;
        published[i] = descriptor->glyph_bitmap;
        require(published[i] != NULL && descriptor->bitmap_format == LV_FONT_FMT_TXT_PLAIN,
                "retry did not publish plain glyphs");
    }
    require(ui_app_fonts_init(), "second initialization failed");
    for (unsigned i = 0; i < 6; ++i)
        require(((const lv_font_fmt_txt_dsc_t *)ui_app_font(sizes[i])->dsc)->glyph_bitmap == published[i],
                "second initialization replaced published pixels");
    printf("PASS fail allocation %u: %u prior buffers freed, no partial publication, retry succeeded\n",
           fail_at, freed);
    lv_deinit();
    return EXIT_SUCCESS;
}
