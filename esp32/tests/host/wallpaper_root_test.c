#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "wallpaper_app.h"
#include "wallpaper_root.h"
#include "wallpaper_runtime.h"
#include "ui_global_settings_bridge.h"
#include "ui_global_settings_sheet.h"

static app_ui_command_t s_commands[16];
static size_t s_command_count;
static uint8_t s_pixels[WALLPAPER_RUNTIME_CACHE_SLOTS];
static unsigned s_load_calls;
static unsigned s_release_calls;
static unsigned s_push_calls;
static const char *s_push_page;
static lv_lib_pm_transition_t s_push_transition;
static unsigned s_animation_start_calls;
static unsigned s_animation_release_calls;
static unsigned s_animation_destroy_calls;
static unsigned s_animation_borrows;
static bool s_animation_frame_ready;
static uint8_t s_animation_frame_slot;
static uint32_t s_animation_frame_sequence;
static const lv_image_dsc_t s_animation_frame_descriptor = {
    .reserved = 0xA11U,
};

void wallpaper_controller_build(lv_obj_t *screen) { (void)screen; }
void wallpaper_controller_destroy(void) {}
void wallpaper_controller_enter(void) {}
void wallpaper_controller_leave(void) {}
void wallpaper_controller_state(const app_ui_msg_t *message) { (void)message; }
void wallpaper_controller_set_settings_obscured(bool obscured)
{
    (void)obscured;
}
bool wallpaper_controller_render_icon(lv_obj_t *parent)
{
    return parent != NULL;
}

struct bsp_wallpaper_animation_player {
    bool stopped;
    uint32_t generation;
};

static struct bsp_wallpaper_animation_player s_animation_player;

esp_err_t app_ui_command_post(const app_ui_command_t *command)
{
    assert(command != NULL);
    assert(s_command_count < sizeof(s_commands) / sizeof(s_commands[0]));
    s_commands[s_command_count++] = *command;
    return ESP_OK;
}

esp_err_t bsp_wallpaper_image_load_rgb565(
    const char *blob_key, bsp_wallpaper_image_t *image)
{
    (void)blob_key;
    assert(image != NULL);
    assert(s_load_calls < WALLPAPER_RUNTIME_CACHE_SLOTS);
    image->pixels = &s_pixels[s_load_calls];
    image->bytes = BSP_WALLPAPER_RGB565_BYTES;
    image->descriptor.reserved = (uint32_t)(s_load_calls + 1U);
    ++s_load_calls;
    return ESP_OK;
}

void bsp_wallpaper_image_release(bsp_wallpaper_image_t *image)
{
    if (image != NULL && image->pixels != NULL) {
        ++s_release_calls;
    }
    if (image != NULL) {
        memset(image, 0, sizeof(*image));
    }
}

esp_err_t bsp_wallpaper_animation_cover_load(
    const char *blob_key, bsp_wallpaper_image_t *cover)
{
    return bsp_wallpaper_image_load_rgb565(blob_key, cover);
}

esp_err_t bsp_wallpaper_animation_start(
    const char *blob_key, uint32_t generation,
    bsp_wallpaper_animation_player_t **player)
{
    assert(blob_key != NULL);
    assert(player != NULL);
    ++s_animation_start_calls;
    s_animation_player = (struct bsp_wallpaper_animation_player){
        .generation = generation,
    };
    *player = &s_animation_player;
    return ESP_OK;
}

bool bsp_wallpaper_animation_poll_frame(
    bsp_wallpaper_animation_player_t *player, uint64_t now_us,
    bsp_wallpaper_animation_frame_t *frame)
{
    (void)now_us;
    if (player == NULL || frame == NULL || !s_animation_frame_ready) {
        return false;
    }
    *frame = (bsp_wallpaper_animation_frame_t){
        .descriptor = &s_animation_frame_descriptor,
        .generation = player->generation,
        .sequence = s_animation_frame_sequence,
        .slot = s_animation_frame_slot,
    };
    s_animation_frame_ready = false;
    ++s_animation_borrows;
    return true;
}

void bsp_wallpaper_animation_release_frame(
    bsp_wallpaper_animation_player_t *player,
    uint8_t slot, uint32_t sequence)
{
    assert(player == &s_animation_player);
    assert(slot == s_animation_frame_slot);
    assert(sequence == s_animation_frame_sequence);
    assert(s_animation_borrows > 0U);
    --s_animation_borrows;
    ++s_animation_release_calls;
}

void bsp_wallpaper_animation_request_stop(
    bsp_wallpaper_animation_player_t *player)
{
    if (player != NULL) {
        player->stopped = true;
    }
}

bool bsp_wallpaper_animation_take_stopped(
    bsp_wallpaper_animation_player_t *player,
    bsp_wallpaper_animation_diagnostics_t *diagnostics)
{
    (void)diagnostics;
    return player != NULL && player->stopped;
}

void bsp_wallpaper_animation_destroy(
    bsp_wallpaper_animation_player_t *player)
{
    assert(player == &s_animation_player);
    ++s_animation_destroy_calls;
}

const lv_image_dsc_t *wallpaper_asset_registry_find(const char *asset_key)
{
    (void)asset_key;
    return NULL;
}

uint64_t wallpaper_runtime_host_now_us(void)
{
    return 0U;
}

bool lv_lib_pm_transition_active(void)
{
    return false;
}

esp_err_t lv_lib_pm_push_ex(
    const char *name, lv_lib_pm_transition_t transition)
{
    ++s_push_calls;
    s_push_page = name;
    s_push_transition = transition;
    return ESP_OK;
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

static app_ui_wallpaper_item_t item(uint32_t id, const char *blob_key)
{
    app_ui_wallpaper_item_t value = {
        .item_id = id,
        .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
        .available = 1U,
        .media_kind = APP_UI_WALLPAPER_MEDIA_STATIC,
    };
    (void)snprintf(value.name, sizeof(value.name), "Wallpaper %lu",
                   (unsigned long)id);
    (void)snprintf(value.blob_key, sizeof(value.blob_key), "%s", blob_key);
    return value;
}

static app_ui_msg_t catalog(void)
{
    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    message.sequence = 10U;
    message.payload.wallpaper.page = 1U;
    message.payload.wallpaper.carousel.catalog_revision = 1U;
    message.payload.wallpaper.carousel.total_count = 3U;
    message.payload.wallpaper.carousel.selected_item_id = 22U;
    message.payload.wallpaper.carousel.selected_visible_index = 1U;
    message.payload.wallpaper.carousel.previous = (app_ui_wallpaper_slot_t){
        .visible_index = 0U, .valid = 1U,
        .item = item(11U, "wp_00000011.bin")};
    message.payload.wallpaper.carousel.current = (app_ui_wallpaper_slot_t){
        .visible_index = 1U, .valid = 1U,
        .item = item(22U, "wp_00000022.bin")};
    message.payload.wallpaper.carousel.next = (app_ui_wallpaper_slot_t){
        .visible_index = 2U, .valid = 1U,
        .item = item(33U, "wp_00000033.bin")};
    return message;
}

static app_ui_msg_t next_ack(const app_ui_msg_t *initial)
{
    app_ui_msg_t message = *initial;
    message.sequence = initial->sequence + 1U;
    message.payload.wallpaper.carousel.transition_active = 1U;
    message.payload.wallpaper.carousel.transition_direction = 1;
    message.payload.wallpaper.carousel.transition_target_item_id = 33U;
    message.payload.wallpaper.carousel.transition_target_visible_index = 2U;
    return message;
}

static app_ui_msg_t next_final(const app_ui_msg_t *initial)
{
    app_ui_msg_t message = *initial;
    message.sequence = initial->sequence + 2U;
    const app_ui_wallpaper_slot_t previous =
        message.payload.wallpaper.carousel.previous;
    message.payload.wallpaper.carousel.previous =
        message.payload.wallpaper.carousel.current;
    message.payload.wallpaper.carousel.current =
        message.payload.wallpaper.carousel.next;
    message.payload.wallpaper.carousel.next = previous;
    message.payload.wallpaper.carousel.selected_item_id = 33U;
    message.payload.wallpaper.carousel.selected_visible_index = 2U;
    message.payload.wallpaper.carousel.transition_active = 0U;
    message.payload.wallpaper.carousel.transition_direction = 0;
    return message;
}

static void send_pointer(
    lv_obj_t *target, lv_event_code_t code, int32_t x, int32_t y)
{
    fake_lvgl_set_point(x, y);
    assert(lv_obj_send_event(target, code, NULL) == LV_RESULT_OK);
}

static void reset_fixture(void)
{
    ui_global_settings_sheet_deinit();
    wallpaper_runtime_t *shared = wallpaper_runtime_shared();
    if (shared->initialized) {
        wallpaper_runtime_deinit(shared);
    }
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(360, 400);
    memset(s_commands, 0, sizeof(s_commands));
    s_command_count = 0U;
    s_load_calls = 0U;
    s_release_calls = 0U;
    s_push_calls = 0U;
    s_push_page = NULL;
    s_push_transition = LV_LIB_PM_TRANSITION_NONE;
    s_animation_start_calls = 0U;
    s_animation_release_calls = 0U;
    s_animation_destroy_calls = 0U;
    s_animation_borrows = 0U;
    s_animation_frame_ready = false;
    s_animation_frame_slot = 0U;
    s_animation_frame_sequence = 0U;
    s_animation_player = (struct bsp_wallpaper_animation_player){0};
    wallpaper_root_set_rebind_visible(false);
    wallpaper_root_set_settings_obscured(false);
}

static void open_settings_sheet_from_top_edge(void)
{
    assert(ui_global_settings_sheet_init(
        ui_global_settings_bridge_callbacks()));
    lv_obj_t *sensor = ui_global_settings_sheet_sensor();
    send_pointer(sensor, LV_EVENT_PRESSED, 180, 5);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, 17);
    send_pointer(sensor, LV_EVENT_PRESSING, 180, 110);
    send_pointer(sensor, LV_EVENT_RELEASED, 180, 110);
    fake_lvgl_finish_animations();
    assert(ui_global_settings_sheet_visible());
}

static void close_settings_sheet_in_place(void)
{
    lv_obj_t *capture = ui_global_settings_sheet_capture();
    send_pointer(capture, LV_EVENT_PRESSED, 180, 110);
    send_pointer(capture, LV_EVENT_PRESSING, 180, 0);
    send_pointer(capture, LV_EVENT_RELEASED, 180, 0);
    fake_lvgl_finish_animations();
    assert(!ui_global_settings_sheet_visible());
}

static const app_ui_command_t *last_command(
    app_ui_command_type_t type)
{
    for (size_t index = s_command_count; index > 0U; --index) {
        if (s_commands[index - 1U].type == type) {
            return &s_commands[index - 1U];
        }
    }
    return NULL;
}

static size_t command_count(app_ui_command_type_t type)
{
    size_t count = 0U;
    for (size_t index = 0U; index < s_command_count; ++index) {
        if (s_commands[index].type == type) {
            ++count;
        }
    }
    return count;
}

static void queue_animation_frame(uint8_t slot, uint32_t sequence)
{
    assert(!s_animation_frame_ready);
    s_animation_frame_slot = slot;
    s_animation_frame_sequence = sequence;
    s_animation_frame_ready = true;
}

static app_ui_msg_t build_root_with_animation_frame(
    lv_obj_t **screen_out, uint32_t frame_sequence)
{
    reset_fixture();
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    wallpaper_root_page.build(screen);
    app_ui_msg_t state = catalog();
    state.payload.wallpaper.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    state.payload.wallpaper.carousel.previous.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_app_state(&state);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();

    const app_ui_command_t *request = last_command(
        APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    assert(request != NULL);
    assert(request->payload.wallpaper_item.item_id == 22U);
    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 22U;
    state.payload.wallpaper.playback_request_sequence = request->sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_app_state(&state);
    assert(s_animation_start_calls == 1U);

    queue_animation_frame(0U, frame_sequence);
    fake_lvgl_fire_timers();
    wallpaper_runtime_t *shared = wallpaper_runtime_shared();
    assert(shared->surface != NULL && shared->surface->frame_borrowed);
    assert(!lv_obj_has_flag(
        shared->surface->frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(shared->surface->frame_image) ==
           &s_animation_frame_descriptor);
    assert(s_animation_borrows == 1U);
    *screen_out = screen;
    return state;
}

static void assert_root_frame_visual_cleared(
    wallpaper_runtime_t *shared)
{
    assert(shared != NULL && shared->surface != NULL);
    assert(!shared->surface->frame_borrowed);
    assert(lv_obj_has_flag(
        shared->surface->frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(shared->surface->frame_image) == NULL);
    assert(!lv_obj_has_flag(
        shared->surface->current_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(shared->surface->current_image) != NULL);
}

static bool surface_has_centered_source(
    lv_obj_t *screen, const lv_image_dsc_t *descriptor)
{
    lv_obj_t *surface_root = fake_lvgl_child_at(screen, 0U);
    if (surface_root == NULL) {
        return false;
    }
    for (size_t index = 0U;
         index < fake_lvgl_child_count(surface_root); ++index) {
        lv_obj_t *image = fake_lvgl_child_at(surface_root, index);
        if (fake_lvgl_image_source(image) == descriptor &&
            fake_lvgl_align_x(image) == 0) {
            return true;
        }
    }
    return false;
}

static void test_browse_uses_shared_runtime_and_typed_carousel(void)
{
    reset_fixture();
    assert(strcmp(wallpaper_root_page.name, "wallpaper") == 0);
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    wallpaper_root_page.build(screen);
    assert(s_command_count == 1U);
    assert(s_commands[0].type == APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    lv_obj_t *surface_root = fake_lvgl_child_at(screen, 0U);
    assert(surface_root != NULL);
    for (size_t index = 0U; index < 3U; ++index) {
        assert(fake_lvgl_align_was_set(
            fake_lvgl_child_at(surface_root, index)));
        assert(fake_lvgl_align(
                   fake_lvgl_child_at(surface_root, index)) ==
               LV_ALIGN_CENTER);
    }
    wallpaper_root_did_enter();
    assert(s_command_count == 1U);

    wallpaper_runtime_t *shared = wallpaper_runtime_shared();
    app_ui_msg_t initial = catalog();
    wallpaper_runtime_state(shared, &initial);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    wallpaper_runtime_snapshot_t before = {0};
    assert(wallpaper_runtime_snapshot(shared, &before));
    assert(before.current_descriptor != NULL);
    assert(surface_has_centered_source(screen, before.current_descriptor));

    send_pointer(screen, LV_EVENT_PRESSED, 240, 200);
    send_pointer(screen, LV_EVENT_PRESSING, 200, 200);
    send_pointer(screen, LV_EVENT_RELEASED, 200, 200);
    assert(s_command_count == 2U);
    assert(s_commands[1].type == APP_UI_CMD_WALLPAPER_NEXT_PAGE);

    app_ui_msg_t ack = next_ack(&initial);
    wallpaper_runtime_state(shared, &ack);
    assert(s_command_count == 3U);
    assert(s_commands[2].type == APP_UI_CMD_WALLPAPER_SELECT);
    assert(s_commands[2].payload.wallpaper_item.item_id == 33U);
    fake_lvgl_finish_animations();
    app_ui_msg_t final = next_final(&initial);
    wallpaper_runtime_state(shared, &final);
    wallpaper_runtime_snapshot_t after = {0};
    assert(wallpaper_runtime_snapshot(shared, &after));
    assert(after.selected_item_id == 33U);
    assert(surface_has_centered_source(screen, after.current_descriptor));
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(shared);
}

static void test_app_descriptor_is_wallpaper_and_state_feeds_compat_runtime(void)
{
    reset_fixture();
    assert(strcmp(wallpaper_app.page->name, "wallpaper") == 0);
    const app_ui_msg_t message = catalog();
    wallpaper_app_state(&message);
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &snapshot));
    assert(snapshot.state_sequence == message.sequence);
    wallpaper_runtime_deinit(wallpaper_runtime_shared());
}

static void test_app_ingress_rejects_invalid_envelopes_without_mutation(void)
{
    reset_fixture();
    lv_obj_t *screen = lv_obj_create(NULL);
    wallpaper_root_page.build(screen);
    const app_ui_msg_t valid = catalog();
    wallpaper_app_state(&valid);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    wallpaper_runtime_snapshot_t baseline = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &baseline));
    assert(surface_has_centered_source(
        screen, baseline.current_descriptor));

    app_ui_msg_t invalid[] = {valid, valid, valid, valid};
    invalid[0].sequence = 100U;
    invalid[0].app_id = APP_ID_WEATHER;
    invalid[1].sequence = 101U;
    invalid[1].version = APP_UI_MSG_VERSION + 1U;
    invalid[2].sequence = 102U;
    invalid[2].size = (uint16_t)(sizeof(invalid[2]) - 1U);
    invalid[3].sequence = 103U;
    invalid[3].type = APP_UI_STATE_WEATHER;
    for (size_t index = 0U;
         index < sizeof(invalid) / sizeof(invalid[0]); ++index) {
        wallpaper_app_state(&invalid[index]);
        wallpaper_runtime_snapshot_t after = {0};
        assert(wallpaper_runtime_snapshot(
            wallpaper_runtime_shared(), &after));
        assert(memcmp(&after, &baseline, sizeof(after)) == 0);
        assert(surface_has_centered_source(
            screen, baseline.current_descriptor));
    }
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(wallpaper_runtime_shared());
}

static void test_hide_and_enter_reuse_resident_surface_and_cache(void)
{
    reset_fixture();
    lv_obj_t *screen = lv_obj_create(NULL);
    wallpaper_root_page.build(screen);
    wallpaper_runtime_t *shared = wallpaper_runtime_shared();
    const app_ui_msg_t message = catalog();
    wallpaper_runtime_state(shared, &message);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    wallpaper_runtime_snapshot_t before = {0};
    assert(wallpaper_runtime_snapshot(shared, &before));
    const uint32_t creates = fake_lvgl_object_create_count();
    const unsigned loads = s_load_calls;

    wallpaper_root_will_leave();
    wallpaper_root_did_hide();
    assert(lv_obj_is_valid(screen));
    assert(shared->presentation == WALLPAPER_PRESENTATION_NONE);
    wallpaper_root_did_enter();
    wallpaper_runtime_snapshot_t after = {0};
    assert(wallpaper_runtime_snapshot(shared, &after));
    assert(shared->presentation == WALLPAPER_PRESENTATION_BROWSE);
    assert(after.selected_item_id == before.selected_item_id);
    assert(after.current_descriptor == before.current_descriptor);
    assert(after.cache_generation == before.cache_generation);
    assert(s_load_calls == loads);
    assert(fake_lvgl_object_create_count() == creates);
    assert(surface_has_centered_source(screen, after.current_descriptor));
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(shared);
}

static void test_root_automatically_owns_animation_preview_lifecycle(void)
{
    reset_fixture();
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    wallpaper_root_page.build(screen);
    app_ui_msg_t state = catalog();
    state.payload.wallpaper.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_app_state(&state);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();

    const app_ui_command_t *request = last_command(
        APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    assert(request != NULL);
    assert(request->payload.wallpaper_item.item_id == 22U);
    wallpaper_runtime_t *shared = wallpaper_runtime_shared();
    wallpaper_runtime_preview_snapshot_t preview = {0};
    assert(wallpaper_runtime_preview_snapshot(shared, &preview));
    assert(preview.active);

    ++state.sequence;
    state.payload.wallpaper.playback_item_id = 22U;
    state.payload.wallpaper.playback_request_sequence = request->sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_app_state(&state);
    assert(s_animation_start_calls == 1U);
    assert(wallpaper_runtime_preview_snapshot(shared, &preview));
    assert(preview.active && preview.player_active &&
           preview.poll_timer_active);

    queue_animation_frame(0U, 41U);
    fake_lvgl_fire_timers();
    assert(shared->surface != NULL);
    assert(shared->surface->frame_borrowed);
    assert(fake_lvgl_image_source(shared->surface->frame_image) ==
           &s_animation_frame_descriptor);
    assert(wallpaper_runtime_preview_snapshot(shared, &preview));
    assert(preview.outstanding_frames == 1U);
    assert(s_animation_borrows == 1U);
    wallpaper_runtime_snapshot_t before_sheet = {0};
    assert(wallpaper_runtime_snapshot(shared, &before_sheet));
    const unsigned loads_before_sheet = s_load_calls;
    const lv_image_dsc_t *const descriptor_before_sheet =
        before_sheet.current_descriptor;

    open_settings_sheet_from_top_edge();
    assert(shared->obscured);
    assert(wallpaper_runtime_preview_snapshot(shared, &preview));
    assert(preview.active && preview.player_active &&
           preview.poll_timer_active && preview.outstanding_frames == 1U);
    wallpaper_runtime_snapshot_t while_sheet = {0};
    assert(wallpaper_runtime_snapshot(shared, &while_sheet));
    assert(while_sheet.selected_item_id == before_sheet.selected_item_id);
    assert(while_sheet.cache_generation == before_sheet.cache_generation);
    assert(while_sheet.current_descriptor == descriptor_before_sheet);
    assert(s_load_calls == loads_before_sheet);

    assert(lv_obj_send_event(
               shared->surface->frame_image,
               LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_calls == 1U);
    assert(s_animation_borrows == 0U);
    assert(lv_obj_has_flag(
        shared->surface->frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(shared->surface->frame_image) == NULL);
    assert(lv_obj_send_event(
               shared->surface->frame_image,
               LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_calls == 1U);

    queue_animation_frame(1U, 42U);
    fake_lvgl_fire_timers();
    assert(s_animation_borrows == 0U);
    close_settings_sheet_in_place();
    assert(!shared->obscured);
    assert(wallpaper_runtime_preview_snapshot(shared, &preview));
    assert(preview.active && preview.player_active &&
           preview.poll_timer_active);
    wallpaper_runtime_snapshot_t after_sheet = {0};
    assert(wallpaper_runtime_snapshot(shared, &after_sheet));
    assert(after_sheet.selected_item_id == before_sheet.selected_item_id);
    assert(after_sheet.cache_generation == before_sheet.cache_generation);
    assert(after_sheet.current_descriptor == descriptor_before_sheet);
    assert(s_load_calls == loads_before_sheet);
    fake_lvgl_fire_timers();
    assert(s_animation_borrows == 1U);
    assert(fake_lvgl_image_source(shared->surface->frame_image) ==
           &s_animation_frame_descriptor);
    assert(lv_obj_send_event(
               shared->surface->frame_image,
               LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_calls == 2U);
    assert(s_animation_borrows == 0U);
    assert(lv_obj_send_event(
               shared->surface->frame_image,
               LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_calls == 2U);

    queue_animation_frame(2U, 43U);
    fake_lvgl_fire_timers();
    assert(s_animation_borrows == 1U);
    wallpaper_surface_t *const attached_surface = shared->surface;
    wallpaper_root_will_leave();
    wallpaper_root_did_hide();
    assert(s_animation_release_calls == 3U);
    assert(s_animation_borrows == 0U);
    assert(lv_obj_has_flag(
        attached_surface->frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(attached_surface->frame_image) == NULL);
    assert(lv_obj_send_event(
               attached_surface->frame_image,
               LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_calls == 3U);
    assert(wallpaper_runtime_preview_snapshot(shared, &preview));
    assert(preview.active && preview.player_active);

    queue_animation_frame(3U, 44U);
    fake_lvgl_fire_timers();
    assert(s_animation_borrows == 0U);
    wallpaper_root_did_enter();
    fake_lvgl_fire_timers();
    assert(s_animation_borrows == 1U);
    assert(shared->surface != NULL && shared->surface->frame_borrowed);
    assert(!lv_obj_has_flag(
        shared->surface->frame_image, LV_OBJ_FLAG_HIDDEN));
    lv_obj_t *const frame_before_destroy =
        shared->surface->frame_image;

    wallpaper_root_page.destroy();
    assert(s_animation_release_calls == 4U);
    assert(s_animation_borrows == 0U);
    assert(s_animation_destroy_calls == 1U);
    assert(!lv_obj_is_valid(frame_before_destroy));
    assert(wallpaper_runtime_preview_snapshot(shared, &preview));
    assert(!preview.active && !preview.player_active &&
           preview.outstanding_frames == 0U);
    wallpaper_runtime_deinit(shared);
    assert(s_animation_release_calls == 4U);
    assert(s_animation_destroy_calls == 1U);
}

static void test_root_retires_frame_visual_on_preview_terminal_paths(void)
{
    lv_obj_t *screen = NULL;
    app_ui_msg_t state = build_root_with_animation_frame(&screen, 81U);
    wallpaper_runtime_t *shared = wallpaper_runtime_shared();

    app_ui_msg_t static_state = next_final(&state);
    static_state.payload.wallpaper.playback_item_id = 0U;
    static_state.payload.wallpaper.playback_request_sequence = 0U;
    static_state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_NONE;
    wallpaper_app_state(&static_state);
    assert_root_frame_visual_cleared(shared);
    assert(s_animation_release_calls == 1U);
    assert(s_animation_destroy_calls == 1U);
    assert(s_animation_borrows == 0U);
    assert(lv_obj_send_event(
               shared->surface->frame_image,
               LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_calls == 1U);

    app_ui_msg_t next_animation = next_final(&static_state);
    next_animation.payload.wallpaper.carousel.selected_item_id = 11U;
    next_animation.payload.wallpaper.carousel.selected_visible_index =
        next_animation.payload.wallpaper.carousel.current.visible_index;
    wallpaper_app_state(&next_animation);
    const app_ui_command_t *next_request = last_command(
        APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    assert(next_request != NULL);
    assert(next_request->payload.wallpaper_item.item_id == 11U);
    ++next_animation.sequence;
    next_animation.payload.wallpaper.playback_item_id = 11U;
    next_animation.payload.wallpaper.playback_request_sequence =
        next_request->sequence;
    next_animation.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    next_animation.payload.wallpaper.error_code =
        APP_UI_WALLPAPER_ERROR_NONE;
    wallpaper_app_state(&next_animation);
    queue_animation_frame(1U, 82U);
    fake_lvgl_fire_timers();
    assert(shared->surface->frame_borrowed);
    assert(!lv_obj_has_flag(
        shared->surface->frame_image, LV_OBJ_FLAG_HIDDEN));
    assert(fake_lvgl_image_source(shared->surface->frame_image) ==
           &s_animation_frame_descriptor);

    wallpaper_runtime_preview_stop(shared);
    assert_root_frame_visual_cleared(shared);
    assert(s_animation_release_calls == 2U);
    assert(s_animation_destroy_calls == 2U);
    assert(lv_obj_send_event(
               shared->surface->frame_image,
               LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_calls == 2U);
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(shared);

    state = build_root_with_animation_frame(&screen, 83U);
    shared = wallpaper_runtime_shared();
    ++state.sequence;
    state.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_DENIED;
    wallpaper_app_state(&state);
    assert_root_frame_visual_cleared(shared);
    assert(s_animation_release_calls == 1U);
    assert(s_animation_destroy_calls == 1U);
    assert(lv_obj_send_event(
               shared->surface->frame_image,
               LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_calls == 1U);
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(shared);

    state = build_root_with_animation_frame(&screen, 84U);
    shared = wallpaper_runtime_shared();
    ++state.sequence;
    state.payload.wallpaper.error_code =
        APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE;
    wallpaper_app_state(&state);
    assert_root_frame_visual_cleared(shared);
    assert(s_animation_release_calls == 1U);
    assert(s_animation_destroy_calls == 1U);
    assert(lv_obj_send_event(
               shared->surface->frame_image,
               LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_calls == 1U);
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(shared);
}

static void test_static_and_obscured_root_do_not_start_preview(void)
{
    reset_fixture();
    lv_obj_t *screen = lv_obj_create(NULL);
    wallpaper_root_page.build(screen);
    app_ui_msg_t static_state = catalog();
    wallpaper_app_state(&static_state);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    assert(last_command(
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) == NULL);
    assert(s_animation_start_calls == 0U);
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(wallpaper_runtime_shared());

    reset_fixture();
    screen = lv_obj_create(NULL);
    wallpaper_root_page.build(screen);
    wallpaper_root_set_rebind_visible(true);
    app_ui_msg_t animation_state = catalog();
    animation_state.payload.wallpaper.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_app_state(&animation_state);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    assert(last_command(
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) == NULL);
    assert(s_animation_start_calls == 0U);
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(wallpaper_runtime_shared());
}

static void test_animation_failure_is_fenced_per_item_and_generation(void)
{
    reset_fixture();
    lv_obj_t *screen = lv_obj_create(NULL);
    wallpaper_root_page.build(screen);
    app_ui_msg_t state_a = catalog();
    state_a.payload.wallpaper.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    state_a.payload.wallpaper.carousel.next.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_app_state(&state_a);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    const app_ui_command_t *request_a = last_command(
        APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    assert(request_a != NULL);
    const uint32_t request_a_sequence = request_a->sequence;
    assert(request_a->payload.wallpaper_item.item_id == 22U);
    assert(command_count(
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) == 1U);
    wallpaper_runtime_snapshot_t failed_generation_snapshot = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &failed_generation_snapshot));

    ++state_a.sequence;
    state_a.payload.wallpaper.playback_item_id = 22U;
    state_a.payload.wallpaper.playback_request_sequence =
        request_a_sequence;
    state_a.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_DENIED;
    wallpaper_app_state(&state_a);
    wallpaper_runtime_preview_snapshot_t preview = {0};
    assert(wallpaper_runtime_preview_snapshot(
        wallpaper_runtime_shared(), &preview));
    assert(preview.failure && !preview.active);
    ++state_a.sequence;
    wallpaper_app_state(&state_a);
    assert(command_count(
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) == 1U);

    app_ui_msg_t state_b = next_final(&state_a);
    state_b.sequence = state_a.sequence + 1U;
    wallpaper_app_state(&state_b);
    const app_ui_command_t *request_b = last_command(
        APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    assert(request_b != NULL);
    const uint32_t request_b_sequence = request_b->sequence;
    assert(request_b->payload.wallpaper_item.item_id == 33U);
    assert(command_count(
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) == 2U);
    ++state_b.sequence;
    state_b.payload.wallpaper.playback_item_id = 33U;
    state_b.payload.wallpaper.playback_request_sequence =
        request_b_sequence;
    state_b.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_app_state(&state_b);
    assert(s_animation_start_calls == 1U);
    queue_animation_frame(0U, 71U);
    fake_lvgl_fire_timers();
    wallpaper_runtime_t *shared = wallpaper_runtime_shared();
    assert(shared->surface != NULL && shared->surface->frame_borrowed);
    assert(lv_obj_send_event(
               shared->surface->frame_image,
               LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_calls == 1U);

    app_ui_msg_t state_a_again = catalog();
    state_a_again.sequence = state_b.sequence + 1U;
    state_a_again.payload.wallpaper.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    state_a_again.payload.wallpaper.carousel.next.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    state_a_again.payload.wallpaper.playback_item_id = 33U;
    state_a_again.payload.wallpaper.playback_request_sequence =
        request_b_sequence;
    state_a_again.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_app_state(&state_a_again);
    wallpaper_runtime_snapshot_t retried_generation_snapshot = {0};
    assert(wallpaper_runtime_snapshot(
        wallpaper_runtime_shared(), &retried_generation_snapshot));
    assert(retried_generation_snapshot.cache_generation !=
           failed_generation_snapshot.cache_generation);
    const app_ui_command_t *request_a_again = last_command(
        APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    assert(request_a_again != NULL);
    const uint32_t request_a_again_sequence =
        request_a_again->sequence;
    assert(request_a_again->payload.wallpaper_item.item_id == 22U);
    assert(request_a_again_sequence != request_a_sequence);
    assert(command_count(
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) == 3U);

    ++state_a_again.sequence;
    state_a_again.payload.wallpaper.playback_item_id = 22U;
    state_a_again.payload.wallpaper.playback_request_sequence =
        request_a_again_sequence;
    state_a_again.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_DENIED;
    wallpaper_app_state(&state_a_again);
    ++state_a_again.sequence;
    wallpaper_app_state(&state_a_again);
    assert(command_count(
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) == 3U);

    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(shared);
}

static void test_bottom_launcher_and_modal_input_lock(void)
{
    reset_fixture();
    lv_obj_t *screen = lv_obj_create(NULL);
    wallpaper_root_page.build(screen);
    wallpaper_runtime_t *shared = wallpaper_runtime_shared();
    const app_ui_msg_t message = catalog();
    wallpaper_runtime_state(shared, &message);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    const size_t commands_before = s_command_count;

    wallpaper_root_set_rebind_visible(true);
    send_pointer(screen, LV_EVENT_PRESSED, 240, 200);
    send_pointer(screen, LV_EVENT_PRESSING, 200, 200);
    send_pointer(screen, LV_EVENT_RELEASED, 200, 200);
    assert(s_command_count == commands_before);
    wallpaper_root_set_rebind_visible(false);

    send_pointer(screen, LV_EVENT_PRESSED, 180, 390);
    send_pointer(screen, LV_EVENT_PRESSING, 180, 350);
    send_pointer(screen, LV_EVENT_RELEASED, 180, 350);
    assert(s_push_calls == 1U);
    assert(strcmp(s_push_page, "launcher") == 0);
    assert(s_push_transition == LV_LIB_PM_TRANSITION_UP);
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(shared);
}

static void test_pending_local_gesture_is_cancelled_by_leave_and_destroy(void)
{
    reset_fixture();
    lv_obj_t *screen = lv_obj_create(NULL);
    wallpaper_root_page.build(screen);
    wallpaper_runtime_t *shared = wallpaper_runtime_shared();
    const app_ui_msg_t message = catalog();
    wallpaper_runtime_state(shared, &message);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();

    const size_t commands_before = s_command_count;
    send_pointer(screen, LV_EVENT_PRESSED, 240, 200);
    send_pointer(screen, LV_EVENT_PRESSING, 200, 200);
    wallpaper_root_will_leave();
    wallpaper_root_did_hide();
    send_pointer(screen, LV_EVENT_RELEASED, 160, 200);
    fake_lvgl_fire_timers();
    assert(s_command_count == commands_before);
    assert(s_push_calls == 0U);

    wallpaper_root_did_enter();
    const size_t commands_after_enter = s_command_count;
    send_pointer(screen, LV_EVENT_PRESSED, 180, 390);
    send_pointer(screen, LV_EVENT_PRESSING, 180, 350);
    wallpaper_root_page.destroy();
    send_pointer(screen, LV_EVENT_RELEASED, 180, 320);
    fake_lvgl_fire_timers();
    assert(s_command_count == commands_after_enter);
    assert(s_push_calls == 0U);
    wallpaper_runtime_deinit(shared);
}

static void test_surface_allocation_failure_keeps_navigation(void)
{
    reset_fixture();
    lv_obj_t *screen = lv_obj_create(NULL);
    fake_lvgl_fail_create_after(0U);
    wallpaper_root_page.build(screen);
    assert(fake_lvgl_find_descendant_by_text(
               screen, "Wallpaper unavailable") != NULL);
    send_pointer(screen, LV_EVENT_PRESSED, 180, 390);
    send_pointer(screen, LV_EVENT_PRESSING, 180, 350);
    send_pointer(screen, LV_EVENT_RELEASED, 180, 350);
    assert(s_push_calls == 1U);
    assert(strcmp(s_push_page, "launcher") == 0);
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(wallpaper_runtime_shared());
}

static void test_settings_obscured_reason_survives_root_reentry(void)
{
    reset_fixture();
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(screen != NULL);
    wallpaper_root_page.build(screen);
    wallpaper_runtime_t *shared = wallpaper_runtime_shared();
    assert(shared->presentation == WALLPAPER_PRESENTATION_BROWSE);

    wallpaper_root_set_settings_obscured(true);
    assert(shared->obscured);
    wallpaper_root_did_enter();
    assert(shared->obscured);

    wallpaper_root_set_settings_obscured(false);
    assert(!shared->obscured);
    wallpaper_root_page.destroy();
    wallpaper_runtime_deinit(shared);
}

int main(void)
{
    test_app_descriptor_is_wallpaper_and_state_feeds_compat_runtime();
    test_app_ingress_rejects_invalid_envelopes_without_mutation();
    test_browse_uses_shared_runtime_and_typed_carousel();
    test_hide_and_enter_reuse_resident_surface_and_cache();
    test_root_automatically_owns_animation_preview_lifecycle();
    test_root_retires_frame_visual_on_preview_terminal_paths();
    test_static_and_obscured_root_do_not_start_preview();
    test_animation_failure_is_fenced_per_item_and_generation();
    test_bottom_launcher_and_modal_input_lock();
    test_pending_local_gesture_is_cancelled_by_leave_and_destroy();
    test_surface_allocation_failure_keeps_navigation();
    test_settings_obscured_reason_survives_root_reentry();
    puts("EEBADGE_WALLPAPER_ROOT_OK root=resident cache=shared gesture=12px");
    return 0;
}
