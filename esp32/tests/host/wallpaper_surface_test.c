#include <assert.h>
#include <stdint.h>

#include "lvgl.h"
#include "wallpaper_surface.h"

typedef struct {
    unsigned count;
    uint8_t slot;
    uint32_t sequence;
} retire_log_t;

static void retire(uint8_t slot, uint32_t sequence, void *context)
{
    retire_log_t *log = context;
    ++log->count;
    log->slot = slot;
    log->sequence = sequence;
}

static void reset_and_build(
    wallpaper_surface_t *surface, retire_log_t *retired,
    lv_obj_t **screen)
{
    fake_lvgl_reset();
    *screen = lv_obj_create(NULL);
    assert(*screen != NULL);
    *surface = (wallpaper_surface_t){0};
    *retired = (retire_log_t){0};
    const wallpaper_surface_callbacks_t callbacks = {
        .frame_retired = retire,
        .context = retired,
    };
    assert(wallpaper_surface_build(surface, *screen, &callbacks));
}

static void test_build_and_render(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    reset_and_build(&surface, &retired, &screen);
    assert(surface.root != NULL);
    assert(surface.current_image != NULL);
    assert(surface.incoming_image != NULL);
    assert(surface.frame_image != NULL);
    assert(lv_obj_has_flag(surface.frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(surface.frame_image) == NULL);
    assert(fake_lvgl_image_inner_align(surface.current_image) ==
           LV_IMAGE_ALIGN_CENTER);
    assert(fake_lvgl_image_inner_align(surface.incoming_image) ==
           LV_IMAGE_ALIGN_CENTER);
    assert(fake_lvgl_image_inner_align(surface.frame_image) ==
           LV_IMAGE_ALIGN_CENTER);

    const lv_image_dsc_t current = {.reserved = 1U};
    const lv_image_dsc_t incoming = {.reserved = 2U};
    const wallpaper_surface_render_t render = {
        .current = &current,
        .incoming = &incoming,
        .incoming_direction = 1,
    };
    assert(wallpaper_surface_render(&surface, &render));
    assert(fake_lvgl_image_source(surface.current_image) == &current);
    assert(fake_lvgl_image_source(surface.incoming_image) == &incoming);

    wallpaper_surface_destroy(&surface);
    assert(retired.count == 0U);
}

static void test_native_sources_invalidate_and_clear_before_release(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    reset_and_build(&surface, &retired, &screen);
    const lv_image_dsc_t current = {.reserved = 1U};
    const lv_image_dsc_t incoming = {.reserved = 2U};
    const lv_image_dsc_t frame = {.reserved = 3U};
    const wallpaper_surface_render_t render = {
        .current = &current,
        .incoming = &incoming,
        .incoming_direction = 1,
    };
    assert(wallpaper_surface_render(&surface, &render));
    assert(fake_lvgl_image_source(surface.current_image) == &current);
    const uint32_t before = fake_lvgl_invalidate_count();
    assert(wallpaper_surface_set_frame(&surface, &frame, 1U, 7U));
    assert(fake_lvgl_invalidate_count() == before + 1U);
    wallpaper_surface_clear_sources(&surface);
    assert(fake_lvgl_image_source(surface.current_image) == NULL);
    assert(fake_lvgl_image_source(surface.incoming_image) == NULL);
    assert(fake_lvgl_image_source(surface.frame_image) == NULL);
    wallpaper_surface_destroy(&surface);
    assert(retired.count == 1U);
    lv_obj_delete(screen);
}

static void test_unbound_source_restores_after_delayed_replacement(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    reset_and_build(&surface, &retired, &screen);
    const lv_image_dsc_t current = {.reserved = 1U};
    const lv_image_dsc_t incoming = {.reserved = 2U};
    const wallpaper_surface_render_t initial = {
        .current = &current,
        .incoming = &incoming,
        .incoming_direction = 1,
    };
    assert(wallpaper_surface_render(&surface, &initial));

    wallpaper_surface_unbind_descriptor(&surface, &current);
    assert(fake_lvgl_image_source(surface.current_image) == NULL);
    assert(lv_obj_has_flag(
        surface.current_image, LV_OBJ_FLAG_HIDDEN));
    const wallpaper_surface_render_t unavailable = {
        .current = NULL,
        .incoming = &incoming,
        .incoming_direction = 1,
    };
    assert(wallpaper_surface_render(&surface, &unavailable));
    assert(lv_obj_has_flag(
        surface.current_image, LV_OBJ_FLAG_HIDDEN));

    const lv_image_dsc_t replacement = {.reserved = 3U};
    const wallpaper_surface_render_t recovered = {
        .current = &replacement,
        .incoming = &incoming,
        .incoming_direction = 1,
    };
    assert(wallpaper_surface_render(&surface, &recovered));
    assert(fake_lvgl_image_source(surface.current_image) == &replacement);
    assert(!lv_obj_has_flag(
        surface.current_image, LV_OBJ_FLAG_HIDDEN));

    lv_obj_add_flag(surface.incoming_image, LV_OBJ_FLAG_HIDDEN);
    wallpaper_surface_unbind_descriptor(&surface, &incoming);
    assert(fake_lvgl_image_source(surface.incoming_image) == NULL);
    const wallpaper_surface_render_t no_incoming = {
        .current = &replacement,
        .incoming = NULL,
        .incoming_direction = 1,
    };
    assert(wallpaper_surface_render(&surface, &no_incoming));
    const lv_image_dsc_t replacement_incoming = {.reserved = 4U};
    const wallpaper_surface_render_t incoming_recovered = {
        .current = &replacement,
        .incoming = &replacement_incoming,
        .incoming_direction = 1,
    };
    assert(wallpaper_surface_render(&surface, &incoming_recovered));
    assert(fake_lvgl_image_source(surface.incoming_image) ==
           &replacement_incoming);
    assert(lv_obj_has_flag(
        surface.incoming_image, LV_OBJ_FLAG_HIDDEN));

    wallpaper_surface_destroy(&surface);
    lv_obj_delete(screen);
}

static void test_frame_stays_visible_until_replaced_or_retired(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    reset_and_build(&surface, &retired, &screen);
    const lv_image_dsc_t frame = {.reserved = 5U};
    assert(wallpaper_surface_set_frame(&surface, &frame, 2U, 17U));
    assert(fake_lvgl_image_source(surface.frame_image) == &frame);
    assert(!lv_obj_has_flag(surface.frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_send_event(
               surface.current_image, LV_EVENT_DRAW_POST, NULL) ==
           LV_RESULT_OK);
    assert(retired.count == 0U);
    assert(lv_obj_send_event(
               surface.current_image, LV_EVENT_DELETE, NULL) ==
           LV_RESULT_OK);
    assert(retired.count == 0U);
    assert(lv_obj_send_event(
               surface.incoming_image, LV_EVENT_DRAW_POST, NULL) ==
           LV_RESULT_OK);
    assert(retired.count == 0U);
    assert(lv_obj_send_event(
               surface.frame_image, LV_EVENT_DRAW_POST, NULL) ==
           LV_RESULT_OK);
    assert(retired.count == 0U);
    assert(surface.frame_borrowed);
    assert(!lv_obj_has_flag(surface.frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(surface.frame_image) == &frame);
    assert(lv_obj_send_event(
               surface.frame_image, LV_EVENT_DRAW_POST, NULL) ==
           LV_RESULT_OK);
    assert(retired.count == 0U);

    const lv_image_dsc_t next_frame = {.reserved = 6U};
    assert(wallpaper_surface_set_frame(
        &surface, &next_frame, 1U, 18U));
    assert(retired.count == 1U);
    assert(retired.slot == 2U && retired.sequence == 17U);
    assert(surface.frame_borrowed);
    assert(surface.borrowed_slot == 1U &&
           surface.borrowed_sequence == 18U);
    assert(!lv_obj_has_flag(surface.frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(surface.frame_image) == &next_frame);
    assert(lv_obj_send_event(
               surface.frame_image, LV_EVENT_DRAW_POST, NULL) ==
           LV_RESULT_OK);
    assert(retired.count == 1U);
    assert(!lv_obj_has_flag(surface.frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(surface.frame_image) == &next_frame);
    wallpaper_surface_retire_frame(&surface);
    assert(retired.count == 2U);
    assert(retired.slot == 1U && retired.sequence == 18U);
    assert(lv_obj_has_flag(surface.frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(surface.frame_image) == NULL);
    wallpaper_surface_destroy(&surface);
    assert(retired.count == 2U);
}

static void test_frame_owner_delete_retires_once(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    reset_and_build(&surface, &retired, &screen);
    const lv_image_dsc_t frame = {.reserved = 9U};
    assert(wallpaper_surface_set_frame(&surface, &frame, 1U, 25U));
    lv_obj_delete(surface.frame_image);
    assert(retired.count == 1U);
    assert(retired.slot == 1U && retired.sequence == 25U);
    wallpaper_surface_destroy(&surface);
    assert(retired.count == 1U);
}

static void test_frame_destroy_and_explicit_retire_each_retire_once(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    const lv_image_dsc_t frame = {.reserved = 6U};

    reset_and_build(&surface, &retired, &screen);
    assert(wallpaper_surface_set_frame(&surface, &frame, 1U, 23U));
    wallpaper_surface_destroy(&surface);
    assert(retired.count == 1U);

    reset_and_build(&surface, &retired, &screen);
    assert(wallpaper_surface_set_frame(&surface, &frame, 0U, 24U));
    wallpaper_surface_retire_frame(&surface);
    assert(retired.count == 1U);
    assert(fake_lvgl_image_source(surface.frame_image) == NULL);
    wallpaper_surface_destroy(&surface);
    assert(retired.count == 1U);
}

static void test_obscured_preserves_native_sources_and_resets_position(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    reset_and_build(&surface, &retired, &screen);
    const lv_image_dsc_t current = {.reserved = 7U};
    const lv_image_dsc_t incoming = {.reserved = 8U};
    const wallpaper_surface_render_t render = {
        .current = &current,
        .incoming = &incoming,
        .incoming_direction = -1,
    };
    assert(wallpaper_surface_render(&surface, &render));
    lv_obj_set_x(surface.current_image, -137);
    lv_obj_set_x(surface.incoming_image, 211);

    wallpaper_surface_set_obscured(&surface, true);
    assert(wallpaper_surface_obscured(&surface));
    assert(fake_lvgl_active_animation_count() == 0U);
    assert(fake_lvgl_image_source(surface.current_image) == &current);
    assert(fake_lvgl_image_source(surface.incoming_image) == &incoming);
    assert(fake_lvgl_align_x(surface.current_image) == 0);
    assert(fake_lvgl_align_x(surface.incoming_image) ==
           -lv_display_get_horizontal_resolution(NULL));

    wallpaper_surface_set_obscured(&surface, false);
    assert(wallpaper_surface_render(&surface, &render));
    assert(fake_lvgl_image_source(surface.current_image) == &current);
    assert(fake_lvgl_image_source(surface.incoming_image) == &incoming);
    wallpaper_surface_destroy(&surface);
    lv_obj_delete(screen);
}

int main(void)
{
    test_build_and_render();
    test_native_sources_invalidate_and_clear_before_release();
    test_unbound_source_restores_after_delayed_replacement();
    test_frame_stays_visible_until_replaced_or_retired();
    test_frame_owner_delete_retires_once();
    test_frame_destroy_and_explicit_retire_each_retire_once();
    test_obscured_preserves_native_sources_and_resets_position();
    return 0;
}
