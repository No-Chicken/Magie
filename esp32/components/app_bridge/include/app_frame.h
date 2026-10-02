#pragma once
#include "esp_err.h"
#include "tinyrt_runtime.h"
#include <stdbool.h>
typedef struct app_frame_lease {
    const tinyrt_frame_t *frame;
    uint32_t session, sequence, token;
} app_frame_lease_t;
/* CPU-only frame storage. Release with free(); allocation never falls back to internal RAM. */
tinyrt_frame_t *app_frame_alloc(void);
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
/* Diagnostic/legacy snapshots copy only active commands and pixels. */
void app_frame_publish(uint32_t session,const tinyrt_frame_t *frame);
void app_frame_clear(void);
esp_err_t app_frame_get(uint32_t session,uint32_t after,tinyrt_frame_t *frame,uint32_t *sequence);
