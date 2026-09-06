#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

extern "C" {
#include "lvgl.h"
}

namespace {
struct Glyph {
    lv_font_glyph_dsc_t descriptor{};
    lv_draw_buf_t *baseline = nullptr;
    lv_draw_buf_t *actual = nullptr;
};

void require(bool condition, const char *reason)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL concurrent font decode: %s\n", reason);
        std::exit(EXIT_FAILURE);
    }
}

/* Neither decoder can lap the other. Both invoke the real LVGL decoder after
 * release; no mutex is held around glyph decoding. */
struct Barrier {
    std::atomic<unsigned> arrivals{0}, generation{0};
    void wait()
    {
        const unsigned before = generation.load();
        if (arrivals.fetch_add(1) == 1) {
            arrivals.store(0);
            generation.fetch_add(1);
        } else {
            while (generation.load() == before) std::this_thread::yield();
        }
    }
};
}

extern "C" void test_font_concurrency(const lv_font_t *const *fonts, unsigned count)
{
    std::vector<Glyph> cases[2];
    for (unsigned i = 0; i < count; ++i) {
        const auto *format = static_cast<const lv_font_fmt_txt_dsc_t *>(fonts[i]->dsc);
        require(format->bitmap_format == LV_FONT_FMT_TXT_PLAIN, "non-PLAIN font");
        unsigned found = 0;
        /* Prepare two different populated glyphs per font sequentially. Only
         * the bitmap decoder is raced, not allocation or object creation. */
        for (uint32_t cp = '0'; cp <= 0x10FFFF && found < 2; ++cp) {
            Glyph glyph;
            if (!fonts[i]->get_glyph_dsc(fonts[i], &glyph.descriptor, cp, 0) ||
                glyph.descriptor.is_placeholder || !glyph.descriptor.box_w || !glyph.descriptor.box_h) continue;
            require(lv_font_get_glyph_dsc(fonts[i], &glyph.descriptor, cp, 0), "glyph resolution failed");
            glyph.baseline = lv_draw_buf_create(glyph.descriptor.box_w, glyph.descriptor.box_h, LV_COLOR_FORMAT_A8, 0);
            glyph.actual = lv_draw_buf_create(glyph.descriptor.box_w, glyph.descriptor.box_h, LV_COLOR_FORMAT_A8, 0);
            require(glyph.baseline && glyph.actual, "buffer allocation failed");
            require(lv_font_get_glyph_bitmap(&glyph.descriptor, glyph.baseline) == glyph.baseline, "baseline decode failed");
            cases[found++].push_back(glyph);
        }
        require(found == 2, "font lacks two populated glyphs");
    }

    Barrier barrier;
    std::atomic<uint64_t> bad_pixels{0}, compared_pixels{0};
    std::atomic<unsigned> decode_failures{0};
    auto worker = [&](unsigned index) {
        for (unsigned iteration = 0; iteration < 2000; ++iteration) {
            Glyph &glyph = cases[index][iteration % count];
            std::memset(glyph.actual->data, 0x55, glyph.actual->data_size);
            barrier.wait();
            if (lv_font_get_glyph_bitmap(&glyph.descriptor, glyph.actual) != glyph.actual) ++decode_failures;
            for (unsigned y = 0; y < glyph.descriptor.box_h; ++y) {
                const auto *actual = static_cast<const uint8_t *>(lv_draw_buf_goto_xy(glyph.actual, 0, y));
                const auto *baseline = static_cast<const uint8_t *>(lv_draw_buf_goto_xy(glyph.baseline, 0, y));
                for (unsigned x = 0; x < glyph.descriptor.box_w; ++x)
                    if (actual[x] != baseline[x]) ++bad_pixels;
            }
            compared_pixels += static_cast<uint64_t>(glyph.descriptor.box_w) * glyph.descriptor.box_h;
        }
    };
    std::thread first(worker, 0), second(worker, 1);
    first.join();
    second.join();
    std::printf("Concurrent: 2 threads x 2000 decodes, %u fonts, %llu pixels, %u decode failures, %llu bad pixels\n",
        count, static_cast<unsigned long long>(compared_pixels.load()), decode_failures.load(),
        static_cast<unsigned long long>(bad_pixels.load()));
    require(decode_failures == 0 && bad_pixels == 0, "parallel decode differs from sequential baseline");
    for (auto &group : cases) for (auto &glyph : group) {
        lv_font_glyph_release_draw_data(&glyph.descriptor);
        lv_draw_buf_destroy(glyph.baseline);
        lv_draw_buf_destroy(glyph.actual);
    }
}
