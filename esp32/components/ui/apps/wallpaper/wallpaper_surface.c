#include "wallpaper_surface.h"

#include <string.h>

#define WALLPAPER_SURFACE_RETIRE_DELAY_MS 20U

typedef struct wallpaper_surface_state {
    wallpaper_surface_t *surface;
    lv_timer_t *retire_timer;
    const lv_image_dsc_t *current_source;
    const lv_image_dsc_t *incoming_source;
    bool current_restore_visible;
    bool incoming_restore_visible;
    int8_t incoming_direction;
    struct wallpaper_surface_state *next;
} wallpaper_surface_state_t;

static wallpaper_surface_state_t *s_states;

static wallpaper_surface_state_t *find_state(
    const wallpaper_surface_t *surface)
{
    for (wallpaper_surface_state_t *state = s_states;
         state != NULL; state = state->next) {
        if (state->surface == surface) {
            return state;
        }
    }
    return NULL;
}


static wallpaper_surface_state_t *find_state_for_timer(
    const lv_timer_t *timer)
{
    for (wallpaper_surface_state_t *state = s_states;
         state != NULL; state = state->next) {
        if (state->retire_timer == timer) {
            return state;
        }
    }
    return NULL;
}

static void remove_state(wallpaper_surface_state_t *state)
{
    wallpaper_surface_state_t **link = &s_states;
    while (*link != NULL && *link != state) {
        link = &(*link)->next;
    }
    if (*link == state) {
        *link = state->next;
    }
    lv_free(state);
}

static void conceal_frame(wallpaper_surface_t *surface)
{
    if (surface == NULL || surface->frame_image == NULL ||
        !lv_obj_is_valid(surface->frame_image)) {
        return;
    }
    lv_obj_add_flag(surface->frame_image, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_src(surface->frame_image, NULL);
}

static void retire_frame(
    wallpaper_surface_t *surface, bool conceal_visual)
{
    if (surface == NULL) {
        return;
    }
    wallpaper_surface_state_t *state = find_state(surface);
    if (state != NULL && state->retire_timer != NULL) {
        lv_timer_del(state->retire_timer);
        state->retire_timer = NULL;
    }
    if (conceal_visual) {
        conceal_frame(surface);
    }
    if (!surface->frame_borrowed) {
        return;
    }
    const uint8_t slot = surface->borrowed_slot;
    const uint32_t sequence = surface->borrowed_sequence;
    surface->frame_borrowed = false;
    surface->borrowed_slot = 0U;
    surface->borrowed_sequence = 0U;
    if (surface->callbacks.frame_retired != NULL) {
        surface->callbacks.frame_retired(
            slot, sequence, surface->callbacks.context);
    }
}

static void retirement_timer_cb(lv_timer_t *timer)
{
    wallpaper_surface_state_t *state = find_state_for_timer(timer);
    if (state == NULL) {
        lv_timer_del(timer);
        return;
    }
    state->retire_timer = NULL;
    retire_frame(state->surface, true);
    lv_timer_del(timer);
}

static void image_event_cb(lv_event_t *event)
{
    wallpaper_surface_state_t *state = lv_event_get_user_data(event);
    if (state == NULL || state->surface == NULL ||
        lv_event_get_target(event) != state->surface->frame_image) {
        return;
    }
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_DRAW_POST) {
        retire_frame(state->surface, true);
    } else if (code == LV_EVENT_DELETE) {
        retire_frame(state->surface, false);
    }
}


static void configure_image(
    lv_obj_t *image, wallpaper_surface_state_t *state)
{
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_CENTER);
    lv_obj_remove_flag(
        image, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(image, image_event_cb, LV_EVENT_DRAW_POST, state);
    lv_obj_add_event_cb(image, image_event_cb, LV_EVENT_DELETE, state);
}

bool wallpaper_surface_build(
    wallpaper_surface_t *surface, lv_obj_t *parent,
    const wallpaper_surface_callbacks_t *callbacks)
{
    if (surface == NULL || parent == NULL || surface->root != NULL ||
        find_state(surface) != NULL) {
        return false;
    }
    wallpaper_surface_state_t *state = lv_malloc(sizeof(*state));
    if (state == NULL) {
        return false;
    }
    *state = (wallpaper_surface_state_t){.surface = surface};
    surface->callbacks = callbacks != NULL
        ? *callbacks : (wallpaper_surface_callbacks_t){0};
    surface->root = lv_obj_create(parent);
    if (surface->root != NULL) {
        surface->current_image = lv_image_create(surface->root);
        surface->incoming_image = lv_image_create(surface->root);
        surface->frame_image = lv_image_create(surface->root);
    }
    if (surface->current_image == NULL || surface->incoming_image == NULL ||
        surface->frame_image == NULL) {
        if (surface->root != NULL) {
            lv_obj_delete(surface->root);
        }
        *surface = (wallpaper_surface_t){0};
        lv_free(state);
        return false;
    }
    state->next = s_states;
    s_states = state;
    configure_image(surface->current_image, state);
    configure_image(surface->incoming_image, state);
    configure_image(surface->frame_image, state);
    conceal_frame(surface);
    return true;
}

bool wallpaper_surface_render(
    wallpaper_surface_t *surface, const wallpaper_surface_render_t *render)
{
    wallpaper_surface_state_t *state = find_state(surface);
    if (surface == NULL || render == NULL || state == NULL ||
        (render->incoming_direction != -1 &&
         render->incoming_direction != 0 &&
         render->incoming_direction != 1)) {
        return false;
    }
    lv_image_set_src(surface->current_image, render->current);
    lv_image_set_src(surface->incoming_image, render->incoming);
    state->current_source = render->current;
    state->incoming_source = render->incoming;
    if (render->current != NULL && state->current_restore_visible) {
        lv_obj_remove_flag(surface->current_image, LV_OBJ_FLAG_HIDDEN);
        state->current_restore_visible = false;
    }
    if (render->incoming != NULL && state->incoming_restore_visible) {
        lv_obj_remove_flag(surface->incoming_image, LV_OBJ_FLAG_HIDDEN);
        state->incoming_restore_visible = false;
    }
    state->incoming_direction = render->incoming_direction;
    lv_obj_set_x(surface->current_image, 0);
    lv_obj_set_x(surface->incoming_image,
                 render->incoming_direction *
                 lv_display_get_horizontal_resolution(NULL));
    return true;
}



void wallpaper_surface_set_obscured(
    wallpaper_surface_t *surface, bool obscured)
{
    wallpaper_surface_state_t *state = find_state(surface);
    if (state == NULL || surface->obscured == obscured) {
        return;
    }
    surface->obscured = obscured;
    if (obscured) {
        (void)lv_anim_delete(surface->current_image, NULL);
        (void)lv_anim_delete(surface->incoming_image, NULL);
        lv_obj_set_x(surface->current_image, 0);
        lv_obj_set_x(surface->incoming_image,
                     state->incoming_direction *
                     lv_display_get_horizontal_resolution(NULL));
    }
}

bool wallpaper_surface_obscured(const wallpaper_surface_t *surface)
{
    return surface != NULL && surface->obscured;
}

bool wallpaper_surface_set_frame(
    wallpaper_surface_t *surface, const lv_image_dsc_t *frame,
    uint8_t slot, uint32_t sequence)
{
    wallpaper_surface_state_t *state = find_state(surface);
    if (state == NULL || frame == NULL || sequence == 0U ||
        surface->frame_borrowed) {
        return false;
    }
    state->retire_timer = lv_timer_create(
        retirement_timer_cb, WALLPAPER_SURFACE_RETIRE_DELAY_MS, NULL);
    if (state->retire_timer == NULL) {
        return false;
    }
    lv_timer_set_repeat_count(state->retire_timer, 1);
    surface->borrowed_slot = slot;
    surface->borrowed_sequence = sequence;
    surface->frame_borrowed = true;
    lv_image_set_src(surface->frame_image, frame);
    lv_obj_invalidate(surface->frame_image);
    lv_obj_remove_flag(surface->frame_image, LV_OBJ_FLAG_HIDDEN);
    return true;
}

void wallpaper_surface_retire_frame(wallpaper_surface_t *surface)
{
    if (find_state(surface) == NULL) {
        return;
    }
    retire_frame(surface, true);
}

void wallpaper_surface_unbind_descriptor(
    wallpaper_surface_t *surface, const lv_image_dsc_t *descriptor)
{
    wallpaper_surface_state_t *state = find_state(surface);
    if (state == NULL || descriptor == NULL) {
        return;
    }
    if (state->current_source == descriptor) {
        state->current_restore_visible = !lv_obj_has_flag(
            surface->current_image, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(surface->current_image, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(surface->current_image, NULL);
        state->current_source = NULL;
    }
    if (state->incoming_source == descriptor) {
        state->incoming_restore_visible = !lv_obj_has_flag(
            surface->incoming_image, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(surface->incoming_image, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(surface->incoming_image, NULL);
        state->incoming_source = NULL;
    }
}

void wallpaper_surface_clear_sources(wallpaper_surface_t *surface)
{
    wallpaper_surface_state_t *state = find_state(surface);
    if (state == NULL) {
        return;
    }
    lv_obj_add_flag(surface->current_image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(surface->incoming_image, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(surface->frame_image, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_src(surface->current_image, NULL);
    lv_image_set_src(surface->incoming_image, NULL);
    lv_image_set_src(surface->frame_image, NULL);
    state->current_source = NULL;
    state->incoming_source = NULL;
    state->current_restore_visible = false;
    state->incoming_restore_visible = false;
}

void wallpaper_surface_destroy(wallpaper_surface_t *surface)
{
    wallpaper_surface_state_t *state = find_state(surface);
    if (state == NULL) {
        return;
    }
    retire_frame(surface, true);
    wallpaper_surface_clear_sources(surface);
    if (surface->root != NULL && lv_obj_is_valid(surface->root)) {
        lv_obj_delete(surface->root);
    }
    remove_state(state);
    *surface = (wallpaper_surface_t){0};
}
