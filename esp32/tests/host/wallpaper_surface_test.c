#include <assert.h>
#include <stdint.h>

#include "lvgl.h"
#include "lv_lib_animation.h"
#include "wallpaper_surface.h"

typedef struct {
    unsigned count;
    unsigned slide_count;
    uint8_t slot;
    uint32_t sequence;
    int8_t slide_direction;
} retire_log_t;

static void retire(uint8_t slot, uint32_t sequence, void *context)
{
    retire_log_t *log = context;
    ++log->count;
    log->slot = slot;
    log->sequence = sequence;
}

static void slide_complete(int8_t direction, void *context)
{
    retire_log_t *log = context;
    ++log->slide_count;
    log->slide_direction = direction;
}

static void slide_x(void *object, int32_t value)
{
    lv_obj_set_x(object, value);
}

void lv_lib_anim_slide_swap(
    lv_obj_t *out, lv_obj_t *in, int32_t distance,
    uint32_t duration_ms, lv_anim_completed_cb_t done_cb)
{
    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_duration(&animation, duration_ms);
    lv_anim_set_exec_cb(&animation, slide_x);
    lv_anim_set_var(&animation, out);
    lv_anim_set_values(&animation, 0, -distance);
    (void)lv_anim_start(&animation);
    lv_anim_set_var(&animation, in);
    lv_anim_set_values(&animation, distance, 0);
    lv_anim_set_ready_cb(&animation, done_cb);
    (void)lv_anim_start(&animation);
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
        .slide_complete = slide_complete,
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

static void test_slide_commits_only_on_completion(void)
{
    wallpaper_surface_t surface;
    retire_log_t retired;
    lv_obj_t *screen;
    reset_and_build(&surface, &retired, &screen);
    const lv_image_dsc_t current = {.reserved = 3U};
    const lv_image_dsc_t incoming = {.reserved = 4U};
    const wallpaper_surface_render_t render = {
        .current = &current,
        .incoming = &incoming,
        .incoming_direction = 1,
    };
    assert(wallpaper_surface_render(&surface, &render));
    assert(wallpaper_surface_slide(&surface, 1));
    assert(fake_lvgl_image_source(surface.current_image) == &current);
    assert(fake_lvgl_image_source(surface.incoming_image) == &incoming);
    fake_lvgl_finish_animations();
    assert(retired.slide_count == 1U);
    assert(retired.slide_direction == 1);
    assert(fake_lvgl_image_source(surface.current_image) == &incoming);
    assert(fake_lvgl_image_source(surface.incoming_image) == &current);
    wallpaper_surface_destroy(&surface);
}

static void test_frame_retires_only_from_its_owner_draw(void)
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
    assert(retired.count == 1U);
    assert(retired.slot == 2U && retired.sequence == 17U);
    assert(!surface.frame_borrowed);
    assert(lv_obj_has_flag(surface.frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(surface.frame_image) == NULL);
    assert(lv_obj_send_event(
               surface.frame_image, LV_EVENT_DRAW_POST, NULL) ==
           LV_RESULT_OK);
    assert(retired.count == 1U);

    const lv_image_dsc_t next_frame = {.reserved = 6U};
    assert(wallpaper_surface_set_frame(
        &surface, &next_frame, 1U, 18U));
    assert(!lv_obj_has_flag(surface.frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(surface.frame_image) == &next_frame);
    assert(lv_obj_send_event(
               surface.frame_image, LV_EVENT_DRAW_POST, NULL) ==
           LV_RESULT_OK);
    assert(retired.count == 2U);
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

static void test_destroy_and_timeout_retire_once(void)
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
    fake_lvgl_fire_timers();
    assert(retired.count == 1U);
    assert(retired.slot == 0U && retired.sequence == 24U);
    assert(!surface.frame_borrowed);
    assert(lv_obj_has_flag(surface.frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(surface.frame_image) == NULL);
    wallpaper_surface_destroy(&surface);
    assert(retired.count == 1U);
}

static void test_obscured_cancels_animation_without_clearing_sources(void)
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
    assert(wallpaper_surface_slide(&surface, -1));
    assert(fake_lvgl_active_animation_count() == 2U);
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
    lv_obj_set_x(surface.current_image, -19);
    lv_obj_set_x(surface.incoming_image, 23);
    assert(wallpaper_surface_render(&surface, &render));
    assert(fake_lvgl_align_x(surface.current_image) == 0);
    assert(fake_lvgl_align_x(surface.incoming_image) ==
           -lv_display_get_horizontal_resolution(NULL));
    wallpaper_surface_destroy(&surface);
}

int main(void)
{
    test_build_and_render();
    test_slide_commits_only_on_completion();
    test_frame_retires_only_from_its_owner_draw();
    test_frame_owner_delete_retires_once();
    test_destroy_and_timeout_retire_once();
    test_obscured_cancels_animation_without_clearing_sources();
    return 0;
}
