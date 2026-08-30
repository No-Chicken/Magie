#ifndef EEBADGE_WALLPAPER_ANIMATION_PLAYER_H
#define EEBADGE_WALLPAPER_ANIMATION_PLAYER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct wallpaper_animation_player wallpaper_animation_player_t;

typedef struct {
    const uint8_t *pixels;
    uint32_t generation;
    uint32_t sequence;
    uint16_t duration_ticks;
    uint8_t slot;
} wallpaper_animation_player_frame_t;

typedef struct {
    uint8_t *pixels;
    size_t bytes;
} wallpaper_animation_cover_t;

typedef enum {
    WALLPAPER_ANIMATION_FAILURE_NONE = 0,
    WALLPAPER_ANIMATION_FAILURE_ARGUMENT,
    WALLPAPER_ANIMATION_FAILURE_RESOURCE,
    WALLPAPER_ANIMATION_FAILURE_READ,
    WALLPAPER_ANIMATION_FAILURE_CRC,
    WALLPAPER_ANIMATION_FAILURE_FORMAT,
} wallpaper_animation_failure_t;

typedef struct {
    uint32_t read_failures;
    uint32_t format_failures;
    uint32_t crc_failures;
    uint32_t underruns;
    uint32_t stale_frames;
    uint32_t late_frame_drops;
} wallpaper_animation_player_diagnostics_t;

esp_err_t wallpaper_animation_cover_load(
    const char *blob_key, wallpaper_animation_cover_t *cover,
    wallpaper_animation_failure_t *failure);
void wallpaper_animation_cover_release(wallpaper_animation_cover_t *cover);

esp_err_t wallpaper_animation_player_start(
    const char *blob_key, uint32_t generation,
    wallpaper_animation_player_t **player,
    wallpaper_animation_failure_t *failure);
bool wallpaper_animation_player_poll(
    wallpaper_animation_player_t *player, uint64_t now_us,
    wallpaper_animation_player_frame_t *frame);
void wallpaper_animation_player_release(
    wallpaper_animation_player_t *player, uint8_t slot, uint32_t sequence);
void wallpaper_animation_player_request_stop(wallpaper_animation_player_t *player);
bool wallpaper_animation_player_take_stopped(
    wallpaper_animation_player_t *player,
    wallpaper_animation_player_diagnostics_t *diagnostics);

/* Nonblocking. If a frame remains borrowed, its matching release is the only
 * permitted subsequent call and completes deferred cleanup. */
void wallpaper_animation_player_destroy(wallpaper_animation_player_t *player);

#endif
