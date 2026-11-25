#include "app_font.h"
#include "tinyrt_package.h"
#include <stdatomic.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

struct app_font {
    atomic_uint refs;
    uint32_t size;
    uint8_t data[];
};

static _Atomic(app_text_measure_fn) s_measure;

app_font_t *app_font_alloc(uint32_t size, uint8_t **data)
{
    if (!data || !size || size > TINYRT_FONT_SECTION_MAX_SIZE)
        return NULL;
#ifdef ESP_PLATFORM
    app_font_t *font = heap_caps_malloc(sizeof(*font) + size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    app_font_t *font = malloc(sizeof(*font) + size);
#endif
    if (font) {
        atomic_init(&font->refs, 1);
        font->size = size;
        *data = font->data;
    }
    return font;
}

const uint8_t *app_font_data(const app_font_t *font, uint32_t *size)
{
    *size = font ? font->size : 0;
    return font ? font->data : NULL;
}

void app_font_retain(app_font_t *font)
{
    if (font) atomic_fetch_add(&font->refs, 1);
}

void app_font_release(app_font_t *font)
{
    if (font && atomic_fetch_sub(&font->refs, 1) == 1)
        free(font);
}

void app_font_set_measure(app_text_measure_fn measure)
{
    atomic_store(&s_measure, measure);
}

int32_t app_font_measure(const app_font_t *font, const char *text,
    uint32_t length, uint32_t font_px, uint32_t max_w, int32_t out[3])
{
    app_text_measure_fn measure = atomic_load(&s_measure);
    return measure ? measure(font, text, length, font_px, max_w, out) : -2;
}
