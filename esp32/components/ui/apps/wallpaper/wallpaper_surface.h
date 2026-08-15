#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void (*frame_retired)(uint8_t slot, uint32_t sequence, void *context);
    void (*slide_complete)(int8_t direction, void *context);
    void *context;
} wallpaper_surface_callbacks_t;

typedef struct {
    const lv_image_dsc_t *current;
    const lv_image_dsc_t *incoming;
    int8_t incoming_direction;
} wallpaper_surface_render_t;

typedef struct {
    lv_obj_t *root;
    lv_obj_t *current_image;
    lv_obj_t *incoming_image;
    lv_obj_t *frame_image;
    wallpaper_surface_callbacks_t callbacks;
    uint8_t borrowed_slot;
    uint32_t borrowed_sequence;
    bool frame_borrowed;
    bool obscured;
} wallpaper_surface_t;

bool wallpaper_surface_build(
    wallpaper_surface_t *surface, lv_obj_t *parent,
    const wallpaper_surface_callbacks_t *callbacks);
bool wallpaper_surface_render(
    wallpaper_surface_t *surface, const wallpaper_surface_render_t *render);
bool wallpaper_surface_slide(wallpaper_surface_t *surface, int8_t direction);
bool wallpaper_surface_can_slide(const wallpaper_surface_t *surface);
void wallpaper_surface_set_obscured(
    wallpaper_surface_t *surface, bool obscured);
bool wallpaper_surface_obscured(const wallpaper_surface_t *surface);
bool wallpaper_surface_set_frame(
    wallpaper_surface_t *surface, const lv_image_dsc_t *frame,
    uint8_t slot, uint32_t sequence);
void wallpaper_surface_retire_frame(wallpaper_surface_t *surface);
void wallpaper_surface_destroy(wallpaper_surface_t *surface);

#ifdef __cplusplus
}
#endif
