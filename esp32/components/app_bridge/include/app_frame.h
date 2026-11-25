#pragma once
#include "app_font.h"
#include "esp_err.h"
#include "tinyrt_runtime.h"
#include <stdbool.h>
typedef struct app_frame_lease {
    const tinyrt_frame_t *frame;
    uint32_t session, sequence, token;
    app_font_t *font;
} app_frame_lease_t;
/* CPU-only frame storage. Release with free(); allocation never falls back to internal RAM. */
tinyrt_frame_t *app_frame_alloc(void);
/* Temporary CPU render scratch borrows internal RAM only with a 16 KiB
 * free margin, falls back to PSRAM, and must use app_frame_scratch_free() at frame completion. */
void *app_frame_scratch_alloc(size_t bytes);
/* Chooses the configured maximum (default 16), then smaller internal rows down to 8,
 * followed by the configured maximum in PSRAM.
 * CPU scratch height is independent of BSP panel/DMA buffer height. */
void *app_frame_scratch_alloc_rows(uint32_t stride,uint32_t *rows);
void app_frame_scratch_free(void *scratch);
typedef struct {
    uint32_t active_allocations,active_bytes,peak_bytes,allocations,frees,max_rows;
    uint32_t before_free,before_largest,allocated_free,allocated_largest,released_free,released_largest;
} app_frame_scratch_status_t;
/* Atomic fields; a live-frame snapshot need not describe one simultaneous instant. */
void app_frame_scratch_status_get(app_frame_scratch_status_t *out);
esp_err_t app_frame_scratch_max_rows_set(uint32_t rows);
esp_err_t app_frame_init(void);
/* Startup unwind only; no producer may be running. Rejects an active reader. */
esp_err_t app_frame_deinit(void);
/* One producer exclusively owns this back buffer until publish_swap succeeds. */
tinyrt_frame_t *app_frame_back(void);
esp_err_t app_frame_publish_swap(uint32_t session, tinyrt_frame_t **back);
/* Single consumer. Release only after synchronous drawing or async completion. */
esp_err_t app_frame_acquire(uint32_t session,uint32_t after,app_frame_lease_t *lease);
esp_err_t app_frame_release(app_frame_lease_t *lease);
bool app_frame_notification_claim(void);
void app_frame_notification_clear(void);
/* Diagnostic destinations must be zero-initialized; release their graphics
 * snapshot with tinyrt_frame_release() before free. Copies only active data. */
void app_frame_publish(uint32_t session,const tinyrt_frame_t *frame);
/* The owner sets the font after clearing the old session and before publishing. */
void app_frame_set_font(app_font_t *font);
void app_frame_clear(void);
esp_err_t app_frame_get(uint32_t session,uint32_t after,tinyrt_frame_t *frame,uint32_t *sequence);
