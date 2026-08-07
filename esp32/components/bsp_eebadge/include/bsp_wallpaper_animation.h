#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "bsp_wallpaper_image.h"

typedef struct bsp_wallpaper_animation_player bsp_wallpaper_animation_player_t;

typedef struct {
    const lv_image_dsc_t *descriptor;
    uint32_t generation;
    uint32_t sequence;
    uint16_t duration_ticks;
    uint8_t slot;
} bsp_wallpaper_animation_frame_t;

typedef struct {
    uint32_t start_failures;
    uint32_t read_failures;
    uint32_t decode_failures;
    uint32_t crc_failures;
    uint32_t underruns;
    uint32_t stale_frames;
    uint32_t late_frame_drops;
} bsp_wallpaper_animation_diagnostics_t;

/* The returned cover owns pixels and is released with bsp_wallpaper_image_release. */
esp_err_t bsp_wallpaper_animation_cover_load(const char *blob_key,
                                             bsp_wallpaper_image_t *cover);
esp_err_t bsp_wallpaper_animation_start(const char *blob_key,
                                        uint32_t generation,
                                        bsp_wallpaper_animation_player_t **player);
bool bsp_wallpaper_animation_poll_frame(bsp_wallpaper_animation_player_t *player,
                                        uint64_t now_us,
                                        bsp_wallpaper_animation_frame_t *frame);
void bsp_wallpaper_animation_release_frame(bsp_wallpaper_animation_player_t *player,
                                           uint8_t slot, uint32_t sequence);
void bsp_wallpaper_animation_request_stop(bsp_wallpaper_animation_player_t *player);
bool bsp_wallpaper_animation_take_stopped(bsp_wallpaper_animation_player_t *player,
                                          bsp_wallpaper_animation_diagnostics_t *diagnostics);
/* Nonblocking. It relinquishes the API owner reference. If a DISPLAY frame is
 * borrowed, the only permitted later player call is its matching release;
 * that release completes deferred cleanup after worker exit. */
void bsp_wallpaper_animation_destroy(bsp_wallpaper_animation_player_t *player);
