/*
 * lv_lib_animation — small wrappers around lv_anim for common UI transitions.
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Fade an object's opacity from 0 to full over `ms`. */
void anim_fade_in(lv_obj_t *obj, uint32_t ms);

typedef enum {
    ANIM_DIR_LEFT,
    ANIM_DIR_RIGHT,
    ANIM_DIR_TOP,
    ANIM_DIR_BOTTOM,
} anim_dir_t;

/** Slide an object in from the given screen edge to its aligned position. */
void anim_slide_in(lv_obj_t *obj, anim_dir_t dir, uint32_t ms);

/** Startup fade-in on `obj`; `done_cb` (may be NULL) fires when finished. */
void anim_startup(lv_obj_t *obj, void (*done_cb)(void));

#ifdef __cplusplus
}
#endif
