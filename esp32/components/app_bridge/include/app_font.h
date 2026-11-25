#pragma once
#include <stdint.h>

typedef struct app_font app_font_t;

/* Only the worker that allocates a font may fill its data before publication. */
app_font_t *app_font_alloc(uint32_t size, uint8_t **data);
const uint8_t *app_font_data(const app_font_t *font, uint32_t *size);
void app_font_retain(app_font_t *font);
void app_font_release(app_font_t *font);

typedef int32_t (*app_text_measure_fn)(const app_font_t *font, const char *text,
    uint32_t length, uint32_t font_px, uint32_t max_w, int32_t out[3]);

/* The UI registers an immutable metrics callback. Calling it never takes the display lock. */
void app_font_set_measure(app_text_measure_fn measure);
int32_t app_font_measure(const app_font_t *font, const char *text,
    uint32_t length, uint32_t font_px, uint32_t max_w, int32_t out[3]);
