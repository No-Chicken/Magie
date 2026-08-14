#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "wallpaper_runtime.h"

struct bsp_wallpaper_animation_player {
    bool stopped;
};

static struct bsp_wallpaper_animation_player s_preview_player;
static bool s_preview_stop_immediate = true;
static unsigned s_preview_destroy_calls;
static unsigned s_preview_stop_requests;

esp_err_t bsp_wallpaper_animation_cover_load(
    const char *blob_key, bsp_wallpaper_image_t *cover)
{
    (void)blob_key;
    (void)cover;
    return ESP_FAIL;
}

void bsp_wallpaper_animation_release_frame(
    bsp_wallpaper_animation_player_t *player,
    uint8_t slot, uint32_t sequence)
{
    (void)player;
    (void)slot;
    (void)sequence;
    assert(!"default frame release must not run with fake ports");
}

esp_err_t bsp_wallpaper_animation_start(
    const char *blob_key, uint32_t generation,
    bsp_wallpaper_animation_player_t **player)
{
    (void)blob_key;
    (void)generation;
    s_preview_player = (struct bsp_wallpaper_animation_player){0};
    *player = &s_preview_player;
    return ESP_OK;
}

bool bsp_wallpaper_animation_poll_frame(
    bsp_wallpaper_animation_player_t *player, uint64_t now_us,
    bsp_wallpaper_animation_frame_t *frame)
{
    (void)player;
    (void)now_us;
    (void)frame;
    return false;
}

void bsp_wallpaper_animation_request_stop(
    bsp_wallpaper_animation_player_t *player)
{
    ++s_preview_stop_requests;
    player->stopped = s_preview_stop_immediate;
}

bool bsp_wallpaper_animation_take_stopped(
    bsp_wallpaper_animation_player_t *player,
    bsp_wallpaper_animation_diagnostics_t *diagnostics)
{
    (void)diagnostics;
    return player->stopped;
}

void bsp_wallpaper_animation_destroy(
    bsp_wallpaper_animation_player_t *player)
{
    ++s_preview_destroy_calls;
    player->stopped = false;
}

esp_err_t bsp_wallpaper_image_load_rgb565(
    const char *blob_key, bsp_wallpaper_image_t *image)
{
    (void)blob_key;
    (void)image;
    return ESP_FAIL;
}

void bsp_wallpaper_image_release(bsp_wallpaper_image_t *image)
{
    if (image != NULL) {
        memset(image, 0, sizeof(*image));
    }
}

const lv_image_dsc_t *wallpaper_asset_registry_find(
    const char *asset_key)
{
    (void)asset_key;
    return NULL;
}

esp_err_t app_ui_command_post(const app_ui_command_t *command)
{
    (void)command;
    return ESP_FAIL;
}

bool lv_lib_pm_transition_active(void)
{
    return false;
}

uint64_t wallpaper_runtime_host_now_us(void)
{
    return 0U;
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

typedef struct {
    unsigned materialize_calls;
    unsigned release_calls;
    unsigned release_frame_calls;
    uint8_t released_frame_slot;
    uint32_t released_frame_sequence;
    uint32_t fail_item_id;
    uint64_t clock_ms;
    unsigned post_calls;
    bool post_result;
    app_ui_command_type_t posted_types[16];
    uint32_t posted_item_ids[16];
    uint32_t posted_sequences[16];
    uint8_t pixels[16];
} fake_runtime_t;

typedef struct {
    unsigned retired;
    unsigned slides;
    uint8_t slot;
    uint32_t sequence;
    int8_t direction;
} surface_callback_log_t;

static void original_frame_retired(
    uint8_t slot, uint32_t sequence, void *context)
{
    surface_callback_log_t *log = context;
    ++log->retired;
    log->slot = slot;
    log->sequence = sequence;
}

static void original_slide_complete(int8_t direction, void *context)
{
    surface_callback_log_t *log = context;
    ++log->slides;
    log->direction = direction;
}

static app_ui_msg_t catalog_message(void);
static app_ui_msg_t transition_ack(
    const app_ui_msg_t *initial, uint32_t sequence);
static app_ui_msg_t final_next_state(
    const app_ui_msg_t *initial, uint32_t sequence);
static void build_surface(
    wallpaper_surface_t *surface, lv_obj_t **screen);
static wallpaper_runtime_ports_t fake_runtime_ports(
    fake_runtime_t *fake);

static esp_err_t materialize(
    const app_ui_wallpaper_item_t *item,
    bsp_wallpaper_image_t *image, void *context)
{
    fake_runtime_t *fake = context;
    const unsigned slot = fake->materialize_calls++;
    assert(item != NULL && image != NULL && slot < 16U);
    if (item->item_id == fake->fail_item_id) {
        memset(image, 0, sizeof(*image));
        return ESP_ERR_NOT_FOUND;
    }
    image->pixels = &fake->pixels[slot];
    image->bytes = BSP_WALLPAPER_RGB565_BYTES;
    image->descriptor.reserved = item->item_id;
    return ESP_OK;
}

static void release_image(
    bsp_wallpaper_image_t *image, void *context)
{
    fake_runtime_t *fake = context;
    if (image != NULL && image->pixels != NULL) {
        ++fake->release_calls;
    }
    if (image != NULL) {
        memset(image, 0, sizeof(*image));
    }
}

static bool post_command(
    app_ui_command_type_t type, uint32_t item_id,
    uint32_t sequence, void *context)
{
    fake_runtime_t *fake = context;
    assert(fake->post_calls < 16U);
    fake->posted_types[fake->post_calls] = type;
    fake->posted_item_ids[fake->post_calls] = item_id;
    fake->posted_sequences[fake->post_calls] = sequence;
    ++fake->post_calls;
    return fake->post_result;
}

static bool accept_preview_frame(
    const lv_image_dsc_t *descriptor, uint8_t slot,
    uint32_t sequence, void *context)
{
    (void)descriptor;
    (void)slot;
    (void)sequence;
    (void)context;
    return true;
}

static void test_deinit_terminally_retires_preview_owner(void)
{
    fake_lvgl_reset();
    s_preview_stop_immediate = false;
    s_preview_destroy_calls = 0U;
    s_preview_stop_requests = 0U;
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t message = catalog_message();
    message.payload.wallpaper.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_runtime_state(&runtime, &message);
    assert(wallpaper_runtime_preview_request(
        &runtime, 22U, accept_preview_frame, NULL));
    ++message.sequence;
    message.payload.wallpaper.playback_item_id = 22U;
    message.payload.wallpaper.playback_request_sequence =
        fake.posted_sequences[0];
    message.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_runtime_state(&runtime, &message);
    assert(wallpaper_runtime_borrow_frame(&runtime, 1U, 77U));
    wallpaper_runtime_preview_stop(&runtime);
    wallpaper_runtime_preview_snapshot_t preview = {0};
    assert(wallpaper_runtime_preview_snapshot(&runtime, &preview));
    assert(preview.player_active && preview.retire_timer_active);
    assert(preview.outstanding_frames == 1U);

    wallpaper_runtime_deinit(&runtime);
    assert(!runtime.initialized);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake.release_frame_calls == 1U);
    assert(s_preview_stop_requests >= 1U);
    assert(s_preview_destroy_calls == 1U);
    fake_lvgl_fire_timers();
    assert(s_preview_destroy_calls == 1U);
    s_preview_stop_immediate = true;
}

static void test_preview_identity_change_stops_old_player(void)
{
    fake_lvgl_reset();
    s_preview_stop_immediate = true;
    s_preview_destroy_calls = 0U;
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t message = catalog_message();
    message.payload.wallpaper.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_runtime_state(&runtime, &message);
    assert(wallpaper_runtime_preview_request(
        &runtime, 22U, accept_preview_frame, NULL));
    ++message.sequence;
    message.payload.wallpaper.playback_item_id = 22U;
    message.payload.wallpaper.playback_request_sequence =
        fake.posted_sequences[0];
    message.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_runtime_state(&runtime, &message);
    wallpaper_runtime_preview_snapshot_t preview = {0};
    assert(wallpaper_runtime_preview_snapshot(&runtime, &preview));
    assert(preview.active && preview.player_active);

    ++message.sequence;
    (void)snprintf(
        message.payload.wallpaper.carousel.current.item.blob_key,
        sizeof(message.payload.wallpaper.carousel.current.item.blob_key),
        "%s", "wp_00000022_replaced.bin");
    wallpaper_runtime_state(&runtime, &message);
    assert(wallpaper_runtime_preview_snapshot(&runtime, &preview));
    assert(!preview.active && !preview.player_active);
    assert(!preview.poll_timer_active && !preview.retire_timer_active);
    assert(s_preview_destroy_calls == 1U);
    wallpaper_runtime_deinit(&runtime);
}

static void test_retirement_timer_failure_hands_off_player_owner(void)
{
    fake_lvgl_reset();
    s_preview_stop_immediate = false;
    s_preview_destroy_calls = 0U;
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t message = catalog_message();
    message.payload.wallpaper.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper_runtime_state(&runtime, &message);
    assert(wallpaper_runtime_preview_request(
        &runtime, 22U, accept_preview_frame, NULL));
    ++message.sequence;
    message.payload.wallpaper.playback_item_id = 22U;
    message.payload.wallpaper.playback_request_sequence =
        fake.posted_sequences[0];
    message.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    wallpaper_runtime_state(&runtime, &message);

    fake.post_result = false;
    fake_lvgl_fail_next_timer_create();
    wallpaper_runtime_preview_stop(&runtime);
    wallpaper_runtime_preview_snapshot_t preview = {0};
    assert(wallpaper_runtime_preview_snapshot(&runtime, &preview));
    assert(!preview.active && !preview.player_active);
    assert(!preview.poll_timer_active && !preview.retire_timer_active);
    assert(s_preview_destroy_calls == 1U);
    fake.post_result = true;
    assert(wallpaper_runtime_preview_request(
        &runtime, 22U, accept_preview_frame, NULL));
    wallpaper_runtime_deinit(&runtime);
    s_preview_stop_immediate = true;
}

static void release_frame(
    uint8_t slot, uint32_t sequence, void *context)
{
    fake_runtime_t *fake = context;
    ++fake->release_frame_calls;
    fake->released_frame_slot = slot;
    fake->released_frame_sequence = sequence;
}

static uint64_t now_ms(void *context)
{
    return ((fake_runtime_t *)context)->clock_ms;
}

static wallpaper_runtime_ports_t fake_runtime_ports(
    fake_runtime_t *fake)
{
    return (wallpaper_runtime_ports_t){
        .materialize = materialize,
        .release_image = release_image,
        .post_command = post_command,
        .release_frame = release_frame,
        .now_ms = now_ms,
        .context = fake,
    };
}

static void test_detach_retires_borrowed_animation_frame(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {0};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t message = catalog_message();
    wallpaper_runtime_state(&runtime, &message);

    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    const lv_image_dsc_t frame = {.reserved = 91U};
    assert(wallpaper_runtime_borrow_frame(&runtime, 2U, 41U));
    assert(wallpaper_surface_set_frame(&surface, &frame, 2U, 41U));

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    assert(!surface.frame_borrowed);
    assert(fake.release_frame_calls == 1U);
    assert(fake.released_frame_slot == 2U);
    assert(fake.released_frame_sequence == 41U);

    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static app_ui_wallpaper_item_t item(uint32_t id, const char *key)
{
    app_ui_wallpaper_item_t result = {
        .item_id = id,
        .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
        .available = 1U,
        .media_kind = APP_UI_WALLPAPER_MEDIA_STATIC,
    };
    (void)snprintf(result.name, sizeof(result.name), "Wallpaper %lu",
                   (unsigned long)id);
    (void)snprintf(result.blob_key, sizeof(result.blob_key), "%s", key);
    return result;
}

static app_ui_msg_t catalog_message(void)
{
    app_ui_msg_t message = {
        .type = APP_UI_STATE_WALLPAPER,
        .sequence = 7U,
    };
    message.payload.wallpaper.page = 1U;
    message.payload.wallpaper.carousel.catalog_revision = 3U;
    message.payload.wallpaper.carousel.selected_item_id = 22U;
    message.payload.wallpaper.carousel.selected_visible_index = 1U;
    message.payload.wallpaper.carousel.total_count = 3U;
    message.payload.wallpaper.carousel.previous =
        (app_ui_wallpaper_slot_t){
            .visible_index = 0U, .valid = 1U,
            .item = item(11U, "wp_00000011.bin")};
    message.payload.wallpaper.carousel.current =
        (app_ui_wallpaper_slot_t){
            .visible_index = 1U, .valid = 1U,
            .item = item(22U, "wp_00000022.bin")};
    message.payload.wallpaper.carousel.next =
        (app_ui_wallpaper_slot_t){
            .visible_index = 2U, .valid = 1U,
            .item = item(33U, "wp_00000033.bin")};
    return message;
}

static void rotate_to_item(app_ui_msg_t *message, uint8_t slot)
{
    const app_ui_wallpaper_slot_t previous =
        message->payload.wallpaper.carousel.previous;
    const app_ui_wallpaper_slot_t current =
        message->payload.wallpaper.carousel.current;
    const app_ui_wallpaper_slot_t next =
        message->payload.wallpaper.carousel.next;
    if (slot == 0U) {
        message->payload.wallpaper.carousel.previous = next;
        message->payload.wallpaper.carousel.current = previous;
        message->payload.wallpaper.carousel.next = current;
    } else {
        message->payload.wallpaper.carousel.previous = current;
        message->payload.wallpaper.carousel.current = next;
        message->payload.wallpaper.carousel.next = previous;
    }
    message->payload.wallpaper.carousel.selected_item_id =
        message->payload.wallpaper.carousel.current.item.item_id;
    message->payload.wallpaper.carousel.selected_visible_index =
        message->payload.wallpaper.carousel.current.visible_index;
}

static void build_surface(wallpaper_surface_t *surface, lv_obj_t **screen)
{
    *screen = lv_obj_create(NULL);
    assert(*screen != NULL);
    assert(wallpaper_surface_build(surface, *screen, NULL));
}

static void test_presentation_handoff_keeps_shared_cache_identity(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {0};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));

    const app_ui_msg_t message = catalog_message();
    wallpaper_runtime_state(&runtime, &message);

    wallpaper_surface_t browse_surface = {0};
    lv_obj_t *browse_screen = NULL;
    build_surface(&browse_surface, &browse_screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &browse_surface));
    wallpaper_runtime_snapshot_t browse = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &browse));
    assert(browse.current_descriptor != NULL);
    const unsigned materialized = fake.materialize_calls;

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_t management_surface = {0};
    lv_obj_t *management_screen = NULL;
    build_surface(&management_surface, &management_screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT,
        &management_surface));
    wallpaper_runtime_snapshot_t management = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &management));

    assert(management.current_descriptor == browse.current_descriptor);
    assert(management.cache_generation == browse.cache_generation);
    assert(management.selected_item_id == browse.selected_item_id);
    assert(fake.materialize_calls == materialized);

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT);
    wallpaper_surface_destroy(&management_surface);
    wallpaper_surface_destroy(&browse_surface);
    wallpaper_runtime_deinit(&runtime);
    assert(fake.release_calls == 3U);
}

static void test_failed_neighbor_is_fail_closed_and_reattachable(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.fail_item_id = 33U};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t message = catalog_message();
    wallpaper_runtime_state(&runtime, &message);

    wallpaper_surface_t browse = {0};
    lv_obj_t *browse_screen = NULL;
    build_surface(&browse, &browse_screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &browse));
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.current_descriptor != NULL);
    assert(snapshot.next_descriptor == NULL);
    assert(!wallpaper_runtime_move(&runtime, 1));
    const unsigned attempts = fake.materialize_calls;

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_t management = {0};
    lv_obj_t *management_screen = NULL;
    build_surface(&management, &management_screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, &management));
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.current_descriptor != NULL);
    assert(snapshot.next_descriptor == NULL);
    assert(fake.materialize_calls == attempts);

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT);
    wallpaper_surface_destroy(&management);
    wallpaper_surface_destroy(&browse);
    wallpaper_runtime_deinit(&runtime);
}

static void test_stale_state_is_rejected_without_cache_churn(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {0};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t current = catalog_message();
    current.sequence = 10U;
    wallpaper_runtime_state(&runtime, &current);
    wallpaper_runtime_snapshot_t before = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &before));
    const unsigned materialized = fake.materialize_calls;

    app_ui_msg_t stale = current;
    stale.sequence = 9U;
    rotate_to_item(&stale, 0U);
    wallpaper_runtime_state(&runtime, &stale);
    wallpaper_runtime_snapshot_t after = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &after));
    assert(after.state_sequence == 10U);
    assert(after.selected_item_id == 22U);
    assert(after.current_descriptor == before.current_descriptor);
    assert(fake.materialize_calls == materialized);
    wallpaper_runtime_deinit(&runtime);
}

static void test_command_failure_rolls_back_and_ack_timeout_reopens_move(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = false};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t message = catalog_message();
    wallpaper_runtime_state(&runtime, &message);
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));

    assert(!wallpaper_runtime_move(&runtime, 1));
    fake.post_result = true;
    assert(wallpaper_runtime_move(&runtime, 1));
    fake_lvgl_finish_animations();
    assert(!wallpaper_runtime_move(&runtime, -1));
    fake.clock_ms = WALLPAPER_RUNTIME_ACK_TIMEOUT_MS + 1U;
    assert(wallpaper_runtime_move(&runtime, -1));
    assert(fake.post_calls == 3U);

    fake_lvgl_finish_animations();
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_surface_attach_collision_is_fail_closed(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {0};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    wallpaper_surface_t browse = {0};
    wallpaper_surface_t management = {0};
    lv_obj_t *browse_screen = NULL;
    lv_obj_t *management_screen = NULL;
    build_surface(&browse, &browse_screen);
    build_surface(&management, &management_screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &browse));
    assert(!wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, &management));
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT);
    assert(!wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, &management));
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, &management));
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT);
    wallpaper_surface_destroy(&management);
    wallpaper_surface_destroy(&browse);
    wallpaper_runtime_deinit(&runtime);
}

static void test_logical_management_attachment_enforces_exclusive_owner(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {0};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));

    assert(!wallpaper_runtime_attach(
        &runtime, (wallpaper_presentation_t)99, NULL));

    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    wallpaper_surface_t browse = {0};
    wallpaper_surface_t management = {0};
    lv_obj_t *browse_screen = NULL;
    lv_obj_t *management_screen = NULL;
    build_surface(&browse, &browse_screen);
    build_surface(&management, &management_screen);
    assert(!wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &browse));

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    assert(!wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &browse));
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, &management));
    assert(runtime.surface == &management);

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &browse));
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&management);
    wallpaper_surface_destroy(&browse);
    wallpaper_runtime_deinit(&runtime);
}

static void test_management_intent_and_ack_are_runtime_owned(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t message = catalog_message();
    wallpaper_runtime_state(&runtime, &message);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));

    wallpaper_runtime_neighbor_t neighbor = {0};
    assert(wallpaper_runtime_management_move(
        &runtime, 1, &neighbor));
    assert(neighbor.item_id == 33U);
    assert(neighbor.descriptor != NULL);
    assert(fake.post_calls == 1U);
    assert(fake.posted_types[0] ==
           APP_UI_CMD_WALLPAPER_NEXT_PAGE);

    wallpaper_runtime_neighbor_t reversed = {0};
    assert(!wallpaper_runtime_management_move(
        &runtime, -1, &reversed));
    assert(fake.post_calls == 1U);
    assert(runtime.pending_item_id == 33U);
    assert(runtime.pending_direction == 1);

    ++message.sequence;
    message.payload.wallpaper.carousel.transition_active = 1U;
    message.payload.wallpaper.carousel.transition_direction = 1;
    message.payload.wallpaper.carousel.transition_target_item_id = 33U;
    message.payload.wallpaper.carousel.transition_target_visible_index = 2U;
    wallpaper_runtime_state_deferred(&runtime, &message);
    assert(fake.post_calls == 2U);
    assert(fake.posted_types[1] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[1] == 33U);
    assert(wallpaper_runtime_management_transition(
        &runtime, 33U, true));
    assert(fake.post_calls == 2U);

    wallpaper_runtime_deinit(&runtime);
}

static void test_failed_management_cancel_retries_original_on_ack(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    wallpaper_runtime_neighbor_t neighbor = {0};
    assert(wallpaper_runtime_management_move(
        &runtime, 1, &neighbor));
    fake.post_result = false;
    assert(!wallpaper_runtime_management_transition(
        &runtime, 22U, false));
    assert(fake.post_calls == 2U);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_CANCEL_PENDING);

    fake.post_result = true;
    const app_ui_msg_t ack = transition_ack(&initial, 8U);
    wallpaper_runtime_state(&runtime, &ack);
    assert(fake.post_calls == 3U);
    assert(fake.posted_types[2] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[2] == 22U);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_CANCEL_POSTED);
    wallpaper_runtime_state(&runtime, &ack);
    assert(fake.post_calls == 3U);

    app_ui_msg_t cancelled = initial;
    cancelled.sequence = 9U;
    wallpaper_runtime_state(&runtime, &cancelled);
    assert(runtime.transaction_phase == WALLPAPER_TRANSACTION_IDLE);
    assert(wallpaper_runtime_management_move(
        &runtime, -1, &neighbor));
    wallpaper_runtime_deinit(&runtime);
}

static void test_timeout_cancel_failure_survives_equal_state_until_retry(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    wallpaper_runtime_neighbor_t neighbor = {0};
    assert(wallpaper_runtime_management_move(
        &runtime, 1, &neighbor));

    fake.clock_ms = WALLPAPER_RUNTIME_ACK_TIMEOUT_MS;
    fake.post_result = false;
    assert(!wallpaper_runtime_management_transition(
        &runtime, 22U, false));
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_CANCEL_PENDING);
    assert(runtime.cancel_item_id == 22U);

    fake.post_result = true;
    wallpaper_runtime_state(&runtime, &initial);
    assert(fake.post_calls == 3U);
    assert(fake.posted_types[2] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[2] == 22U);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_CANCEL_POSTED);

    const app_ui_msg_t ack = transition_ack(&initial, 8U);
    wallpaper_runtime_state(&runtime, &ack);
    assert(fake.post_calls == 3U);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_CANCEL_POSTED);
    app_ui_msg_t cancelled = initial;
    cancelled.sequence = 9U;
    wallpaper_runtime_state(&runtime, &cancelled);
    assert(runtime.transaction_phase == WALLPAPER_TRANSACTION_IDLE);
    wallpaper_runtime_deinit(&runtime);
}

static void test_cancel_waits_past_intermediate_target_final(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    wallpaper_runtime_neighbor_t neighbor = {0};
    assert(wallpaper_runtime_management_move(
        &runtime, 1, &neighbor));
    const app_ui_msg_t ack = transition_ack(&initial, 8U);
    wallpaper_runtime_state(&runtime, &ack);
    assert(fake.posted_item_ids[1] == 33U);
    assert(wallpaper_runtime_management_transition(
        &runtime, 22U, false));
    assert(fake.posted_item_ids[2] == 22U);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_CANCEL_POSTED);

    const app_ui_msg_t target_final =
        final_next_state(&initial, 9U);
    wallpaper_runtime_state(&runtime, &target_final);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_CANCEL_POSTED);
    assert(!wallpaper_runtime_management_move(
        &runtime, -1, &neighbor));

    app_ui_msg_t cancel_final = initial;
    cancel_final.sequence = 10U;
    wallpaper_runtime_state(&runtime, &cancel_final);
    assert(runtime.transaction_phase == WALLPAPER_TRANSACTION_IDLE);
    assert(wallpaper_runtime_management_move(
        &runtime, -1, &neighbor));
    wallpaper_runtime_deinit(&runtime);
}

static void test_failed_fallback_select_fences_gesture_until_ack(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {
        .post_result = false,
        .fail_item_id = 22U,
    };
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t state = catalog_message();
    wallpaper_runtime_state(&runtime, &state);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    assert(fake.post_calls == 1U);
    assert(fake.posted_item_ids[0] == 33U);

    fake.post_result = true;
    wallpaper_runtime_neighbor_t neighbor = {0};
    assert(!wallpaper_runtime_management_move(
        &runtime, 1, &neighbor));
    assert(fake.post_calls == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(fake.post_calls == 2U);
    assert(fake.posted_types[1] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[1] == 33U);

    ++state.sequence;
    rotate_to_item(&state, 1U);
    wallpaper_runtime_state(&runtime, &state);
    assert(wallpaper_runtime_management_move(
        &runtime, 1, &neighbor));
    assert(fake.posted_types[2] == APP_UI_CMD_WALLPAPER_NEXT_PAGE);
    wallpaper_runtime_deinit(&runtime);
}

static void test_deferred_catalog_cancels_stale_fallback_retry(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {
        .post_result = false,
        .fail_item_id = 22U,
    };
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    assert(fake.post_calls == 1U);
    assert(fake.posted_item_ids[0] == 33U);
    assert(fake_lvgl_live_timer_count() == 1U);

    app_ui_msg_t disjoint = initial;
    disjoint.sequence = 8U;
    disjoint.payload.wallpaper.carousel.catalog_revision = 4U;
    disjoint.payload.wallpaper.carousel.selected_item_id = 55U;
    disjoint.payload.wallpaper.carousel.previous.item =
        item(44U, "wp_00000044.bin");
    disjoint.payload.wallpaper.carousel.current.item =
        item(55U, "wp_00000055.bin");
    disjoint.payload.wallpaper.carousel.next.item =
        item(66U, "wp_00000066.bin");
    wallpaper_runtime_state_deferred(&runtime, &disjoint);
    assert(fake_lvgl_live_timer_count() == 0U);
    fake.post_result = true;
    fake_lvgl_fire_timers();
    assert(fake.post_calls == 1U);
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.state_sequence == 8U);
    assert(snapshot.selected_item_id == 55U);
    wallpaper_runtime_deinit(&runtime);
}

static void test_management_detach_cancels_recreated_fallback_timer(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {
        .post_result = false,
        .fail_item_id = 22U,
    };
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t state = catalog_message();
    wallpaper_runtime_state(&runtime, &state);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    assert(fake_lvgl_live_timer_count() == 1U);

    ++state.sequence;
    state.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING;
    wallpaper_runtime_state_deferred(&runtime, &state);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_runtime_deinit(&runtime);
}

static void test_fallback_cannot_post_inside_active_transaction(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    wallpaper_runtime_neighbor_t neighbor = {0};
    assert(wallpaper_runtime_management_move(
        &runtime, 1, &neighbor));

    fake.fail_item_id = 22U;
    app_ui_msg_t ack = transition_ack(&initial, 8U);
    (void)snprintf(
        ack.payload.wallpaper.carousel.current.item.blob_key,
        sizeof(ack.payload.wallpaper.carousel.current.item.blob_key),
        "%s", "wp_00000022_broken.bin");
    wallpaper_runtime_state(&runtime, &ack);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_SELECT_POSTED);
    assert(runtime.fallback_item_id == 33U);
    assert(fake.post_calls == 2U);
    assert(fake.posted_types[0] ==
           APP_UI_CMD_WALLPAPER_NEXT_PAGE);
    assert(fake.posted_types[1] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[1] == 33U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_runtime_deinit(&runtime);
}

static void test_expired_active_ack_cannot_post_fallback_select(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    wallpaper_runtime_neighbor_t neighbor = {0};
    assert(wallpaper_runtime_management_move(
        &runtime, 1, &neighbor));

    fake.clock_ms = WALLPAPER_RUNTIME_ACK_TIMEOUT_MS;
    fake.fail_item_id = 22U;
    app_ui_msg_t ack = transition_ack(&initial, 8U);
    (void)snprintf(
        ack.payload.wallpaper.carousel.current.item.blob_key,
        sizeof(ack.payload.wallpaper.carousel.current.item.blob_key),
        "%s", "wp_00000022_broken.bin");
    wallpaper_runtime_state(&runtime, &ack);
    assert(runtime.transaction_phase == WALLPAPER_TRANSACTION_IDLE);
    assert(runtime.state.carousel.transition_active != 0U);
    assert(runtime.fallback_item_id == 33U);
    assert(fake.post_calls == 1U);
    assert(fake_lvgl_live_timer_count() == 0U);

    fake.post_result = false;
    app_ui_msg_t settled = ack;
    settled.sequence = 9U;
    settled.payload.wallpaper.carousel.transition_active = 0U;
    settled.payload.wallpaper.carousel.transition_direction = 0;
    wallpaper_runtime_state(&runtime, &settled);
    assert(fake.post_calls == 2U);
    assert(fake.posted_types[1] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[1] == 33U);
    assert(fake_lvgl_live_timer_count() == 1U);

    fake.post_result = true;
    fake_lvgl_fire_timers();
    assert(fake.post_calls == 3U);
    assert(fake.posted_types[2] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[2] == 33U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_runtime_state(&runtime, &settled);
    assert(fake.post_calls == 3U);
    wallpaper_runtime_deinit(&runtime);
}

static void test_fallback_retry_after_move_expiry_is_out_of_band(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    wallpaper_runtime_neighbor_t neighbor = {0};
    assert(wallpaper_runtime_management_move(
        &runtime, 1, &neighbor));

    fake.fail_item_id = 22U;
    app_ui_msg_t failed = initial;
    failed.sequence = 8U;
    (void)snprintf(
        failed.payload.wallpaper.carousel.current.item.blob_key,
        sizeof(failed.payload.wallpaper.carousel.current.item.blob_key),
        "%s", "wp_00000022_broken.bin");
    wallpaper_runtime_state(&runtime, &failed);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_MOVE_PENDING);
    assert(runtime.fallback_item_id == 33U);
    assert(fake.post_calls == 1U);

    fake.clock_ms = WALLPAPER_RUNTIME_ACK_TIMEOUT_MS;
    assert(!wallpaper_runtime_management_move(
        &runtime, -1, &neighbor));
    assert(fake.post_calls == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(fake.post_calls == 2U);
    assert(fake.posted_types[1] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[1] == 33U);
    wallpaper_runtime_deinit(&runtime);
}

static void test_management_detach_settles_committed_deferred_final(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t message = catalog_message();
    wallpaper_runtime_state(&runtime, &message);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));
    wallpaper_runtime_neighbor_t neighbor = {0};
    assert(wallpaper_runtime_management_move(
        &runtime, 1, &neighbor));
    assert(neighbor.item_id == 33U);
    assert(wallpaper_runtime_management_transition(
        &runtime, 33U, true));

    ++message.sequence;
    rotate_to_item(&message, 2U);
    wallpaper_runtime_state_deferred(&runtime, &message);
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.selected_item_id == 33U);
    assert(snapshot.state.carousel.current.item.item_id == 33U);
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT);
    wallpaper_surface_t browse = {0};
    lv_obj_t *screen = NULL;
    build_surface(&browse, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &browse));
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.selected_item_id == 33U);
    assert(snapshot.state.carousel.current.item.item_id == 33U);
    assert(snapshot.current_descriptor != NULL);
    assert(wallpaper_runtime_move(&runtime, 1));

    fake_lvgl_finish_animations();
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&browse);
    wallpaper_runtime_deinit(&runtime);
}

static void test_runtime_snapshot_owns_failed_selection_fallback(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {
        .post_result = true,
        .fail_item_id = 22U,
    };
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t message = catalog_message();
    wallpaper_runtime_state(&runtime, &message);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_MANAGEMENT, NULL));

    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(!snapshot.cache_warming);
    assert(snapshot.display_is_fallback);
    assert(snapshot.display_item_id == 33U);
    assert(snapshot.display_visible_index == 2U);
    assert(snapshot.display_descriptor != NULL);
    assert(fake.post_calls == 1U);
    assert(fake.posted_types[0] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[0] == 33U);
    wallpaper_runtime_deinit(&runtime);
}

static void test_catalog_invalidation_cancels_backpressured_intent(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t message = catalog_message();
    wallpaper_runtime_state(&runtime, &message);
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_runtime_move(&runtime, 1));
    fake_lvgl_finish_animations();

    message.sequence = 8U;
    message.payload.wallpaper.carousel.catalog_revision = 4U;
    message.payload.wallpaper.carousel.next.item =
        item(44U, "wp_00000044.bin");
    wallpaper_runtime_state(&runtime, &message);
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.next_descriptor != NULL);
    assert(wallpaper_runtime_move(&runtime, 1));
    assert(fake.post_calls == 2U);

    fake_lvgl_finish_animations();
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_newer_state_retries_failed_materialization(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.fail_item_id = 33U};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t message = catalog_message();
    wallpaper_runtime_state(&runtime, &message);
    wallpaper_runtime_snapshot_t failed = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &failed));
    assert(failed.next_descriptor == NULL);
    fake.fail_item_id = 0U;
    message.sequence = 8U;
    wallpaper_runtime_state(&runtime, &message);
    wallpaper_runtime_snapshot_t recovered = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &recovered));
    assert(recovered.next_descriptor != NULL);
    assert(recovered.current_descriptor == failed.current_descriptor);
    wallpaper_runtime_deinit(&runtime);
}

static void test_transition_ack_posts_one_typed_selection_commit(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t message = catalog_message();
    wallpaper_runtime_state(&runtime, &message);
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_runtime_move(&runtime, 1));
    assert(fake.posted_types[0] == APP_UI_CMD_WALLPAPER_NEXT_PAGE);

    message.sequence = 8U;
    message.payload.wallpaper.carousel.transition_active = 1U;
    message.payload.wallpaper.carousel.transition_direction = 1;
    message.payload.wallpaper.carousel.transition_target_item_id = 33U;
    message.payload.wallpaper.carousel.transition_target_visible_index = 2U;
    message.payload.wallpaper.ble_status =
        APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING;
    message.payload.wallpaper.transfer_received_bytes = 123U;
    message.payload.wallpaper.transfer_total_bytes = 456U;
    message.payload.wallpaper.playback_item_id = 33U;
    message.payload.wallpaper.playback_permission =
        APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    message.payload.wallpaper.delete_state =
        APP_UI_WALLPAPER_DELETE_REVEALED;
    message.payload.wallpaper.error_code =
        APP_UI_WALLPAPER_ERROR_BUSY;
    wallpaper_runtime_state(&runtime, &message);
    assert(fake.post_calls == 2U);
    assert(fake.posted_types[1] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[1] == 33U);
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.state_sequence == 8U);
    assert(snapshot.state.ble_status ==
           APP_UI_WALLPAPER_BLE_STATUS_TRANSFERRING);
    assert(snapshot.state.transfer_received_bytes == 123U);
    assert(snapshot.state.transfer_total_bytes == 456U);
    assert(snapshot.state.playback_item_id == 33U);
    assert(snapshot.state.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_ALLOWED);
    assert(snapshot.state.delete_state ==
           APP_UI_WALLPAPER_DELETE_REVEALED);
    assert(snapshot.state.error_code ==
           APP_UI_WALLPAPER_ERROR_BUSY);

    message.sequence = 9U;
    wallpaper_runtime_state(&runtime, &message);
    assert(fake.post_calls == 2U);

    fake_lvgl_finish_animations();
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static app_ui_msg_t transition_ack(
    const app_ui_msg_t *initial, uint32_t sequence)
{
    app_ui_msg_t ack = *initial;
    ack.sequence = sequence;
    ack.payload.wallpaper.carousel.transition_active = 1U;
    ack.payload.wallpaper.carousel.transition_direction = 1;
    ack.payload.wallpaper.carousel.transition_target_item_id = 33U;
    ack.payload.wallpaper.carousel.transition_target_visible_index = 2U;
    return ack;
}

static app_ui_msg_t final_next_state(
    const app_ui_msg_t *initial, uint32_t sequence)
{
    app_ui_msg_t final = *initial;
    final.sequence = sequence;
    rotate_to_item(&final, 1U);
    final.payload.wallpaper.carousel.transition_active = 0U;
    final.payload.wallpaper.carousel.transition_direction = 0;
    final.payload.wallpaper.carousel.transition_target_item_id = 33U;
    final.payload.wallpaper.carousel.transition_target_visible_index = 2U;
    return final;
}

static void test_final_state_waits_for_slide_completion(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_runtime_snapshot_t before = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &before));
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_runtime_move(&runtime, 1));

    const app_ui_msg_t ack = transition_ack(&initial, 8U);
    wallpaper_runtime_state(&runtime, &ack);
    const app_ui_msg_t final = final_next_state(&initial, 9U);
    wallpaper_runtime_state(&runtime, &final);
    assert(fake.post_calls == 2U);
    assert(fake_lvgl_image_source(surface.current_image) ==
           before.current_descriptor);

    fake_lvgl_finish_animations();
    wallpaper_runtime_snapshot_t after = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &after));
    assert(after.selected_item_id == 33U);
    assert(after.current_descriptor == before.next_descriptor);
    assert(fake_lvgl_image_source(surface.current_image) ==
           after.current_descriptor);
    assert(fake_lvgl_align_x(surface.current_image) == 0);
    assert(fake.post_calls == 2U);

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_slide_completion_before_final_state_is_stable(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_runtime_snapshot_t before = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &before));
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_runtime_move(&runtime, 1));
    const app_ui_msg_t ack = transition_ack(&initial, 8U);
    wallpaper_runtime_state(&runtime, &ack);
    fake_lvgl_finish_animations();
    assert(fake.post_calls == 2U);
    assert(fake_lvgl_image_source(surface.current_image) ==
           before.next_descriptor);

    const app_ui_msg_t final = final_next_state(&initial, 9U);
    wallpaper_runtime_state(&runtime, &final);
    wallpaper_runtime_snapshot_t after = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &after));
    assert(after.selected_item_id == 33U);
    assert(after.current_descriptor == before.next_descriptor);
    assert(fake_lvgl_image_source(surface.current_image) ==
           after.current_descriptor);
    assert(fake_lvgl_align_x(surface.current_image) == 0);
    assert(fake.post_calls == 2U);

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_obscured_move_has_no_business_side_effect(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    const void *current = fake_lvgl_image_source(surface.current_image);
    const void *incoming = fake_lvgl_image_source(surface.incoming_image);
    wallpaper_runtime_set_obscured(&runtime, true);

    assert(!wallpaper_runtime_move(&runtime, 1));
    assert(fake.post_calls == 0U);
    assert(runtime.pending_item_id == 0U);
    assert(!runtime.slide_active);
    assert(fake_lvgl_image_source(surface.current_image) == current);
    assert(fake_lvgl_image_source(surface.incoming_image) == incoming);

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_busy_surface_rejects_before_business_post(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_surface_slide(&surface, 1));
    const void *current = fake_lvgl_image_source(surface.current_image);
    const void *incoming = fake_lvgl_image_source(surface.incoming_image);

    assert(!wallpaper_runtime_move(&runtime, 1));
    assert(fake.post_calls == 0U);
    assert(runtime.pending_item_id == 0U);
    assert(!runtime.slide_active);
    assert(fake_lvgl_image_source(surface.current_image) == current);
    assert(fake_lvgl_image_source(surface.incoming_image) == incoming);

    fake_lvgl_finish_animations();
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_ack_expiry_boundary_precedes_matching(void)
{
    for (uint64_t elapsed = 499U; elapsed <= 500U; ++elapsed) {
        fake_lvgl_reset();
        fake_runtime_t fake = {.post_result = true};
        wallpaper_runtime_t runtime = {0};
        const wallpaper_runtime_ports_t ports =
            fake_runtime_ports(&fake);
        assert(wallpaper_runtime_init(&runtime, &ports));
        const app_ui_msg_t initial = catalog_message();
        wallpaper_runtime_state(&runtime, &initial);
        wallpaper_surface_t surface = {0};
        lv_obj_t *screen = NULL;
        build_surface(&surface, &screen);
        assert(wallpaper_runtime_attach(
            &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
        assert(wallpaper_runtime_move(&runtime, 1));
        fake_lvgl_finish_animations();
        fake.clock_ms = elapsed;
        const app_ui_msg_t ack = transition_ack(&initial, 8U);
        wallpaper_runtime_state(&runtime, &ack);
        assert(fake.post_calls == (elapsed == 499U ? 2U : 1U));
        assert(runtime.pending_item_id ==
               (elapsed == 499U ? 33U : 0U));
        fake.clock_ms = 500U;
        assert(!wallpaper_runtime_move(&runtime, -1));
        assert(fake.post_calls == (elapsed == 499U ? 2U : 1U));

        const app_ui_msg_t final = final_next_state(&initial, 9U);
        wallpaper_runtime_state(&runtime, &final);
        assert(wallpaper_runtime_move(&runtime, -1));
        assert(fake.post_calls == (elapsed == 499U ? 3U : 2U));

        fake_lvgl_finish_animations();
        wallpaper_runtime_detach(
            &runtime, WALLPAPER_PRESENTATION_BROWSE);
        wallpaper_surface_destroy(&surface);
        wallpaper_runtime_deinit(&runtime);
    }
}

static void test_ack_timeout_clock_wrap_is_safe(void)
{
    for (uint64_t elapsed = 499U; elapsed <= 500U; ++elapsed) {
        fake_lvgl_reset();
        fake_runtime_t fake = {
            .post_result = true,
            .clock_ms = UINT64_MAX - 200U,
        };
        wallpaper_runtime_t runtime = {0};
        const wallpaper_runtime_ports_t ports =
            fake_runtime_ports(&fake);
        assert(wallpaper_runtime_init(&runtime, &ports));
        const app_ui_msg_t initial = catalog_message();
        wallpaper_runtime_state(&runtime, &initial);
        wallpaper_surface_t surface = {0};
        lv_obj_t *screen = NULL;
        build_surface(&surface, &screen);
        assert(wallpaper_runtime_attach(
            &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
        assert(wallpaper_runtime_move(&runtime, 1));
        fake_lvgl_finish_animations();
        fake.clock_ms = elapsed - 201U;
        const app_ui_msg_t ack = transition_ack(&initial, 8U);
        wallpaper_runtime_state(&runtime, &ack);
        assert(fake.post_calls == (elapsed == 499U ? 2U : 1U));

        wallpaper_runtime_detach(
            &runtime, WALLPAPER_PRESENTATION_BROWSE);
        wallpaper_surface_destroy(&surface);
        wallpaper_runtime_deinit(&runtime);
    }
}

static void test_removed_target_cannot_accept_stale_matching_ack(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_runtime_move(&runtime, 1));

    app_ui_msg_t removed = transition_ack(&initial, 8U);
    removed.payload.wallpaper.carousel.catalog_revision = 4U;
    removed.payload.wallpaper.carousel.next.item =
        item(44U, "wp_00000044.bin");
    wallpaper_runtime_state(&runtime, &removed);
    assert(fake.post_calls == 1U);
    assert(runtime.pending_item_id == 0U);

    fake_lvgl_finish_animations();
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_authoritative_cancel_reopens_acknowledged_transaction(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_runtime_move(&runtime, 1));
    fake_lvgl_finish_animations();
    fake.clock_ms = 499U;
    const app_ui_msg_t ack = transition_ack(&initial, 8U);
    wallpaper_runtime_state(&runtime, &ack);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_SELECT_POSTED);
    assert(!wallpaper_runtime_move(&runtime, -1));

    app_ui_msg_t cancelled = initial;
    cancelled.sequence = 9U;
    wallpaper_runtime_state(&runtime, &cancelled);
    assert(runtime.transaction_phase == WALLPAPER_TRANSACTION_IDLE);
    assert(wallpaper_runtime_move(&runtime, -1));
    fake_lvgl_finish_animations();
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_acknowledged_select_post_failure_stays_fail_closed(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_runtime_move(&runtime, 1));
    fake_lvgl_finish_animations();
    fake.clock_ms = 499U;
    fake.post_result = false;
    const app_ui_msg_t ack = transition_ack(&initial, 8U);
    wallpaper_runtime_state(&runtime, &ack);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_ACKNOWLEDGED);
    fake.clock_ms = 1000U;
    assert(!wallpaper_runtime_move(&runtime, -1));
    assert(runtime.pending_item_id == 33U);

    fake.post_result = true;
    wallpaper_runtime_state(&runtime, &ack);
    assert(runtime.transaction_phase ==
           WALLPAPER_TRANSACTION_SELECT_POSTED);
    assert(fake.post_calls == 3U);
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_sequence_wrap_accepts_zero_after_uint32_max(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {0};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t before_wrap = catalog_message();
    before_wrap.sequence = UINT32_MAX;
    wallpaper_runtime_state(&runtime, &before_wrap);
    const unsigned materialized = fake.materialize_calls;

    app_ui_msg_t after_wrap = before_wrap;
    after_wrap.sequence = 0U;
    after_wrap.payload.wallpaper.carousel.next.item =
        item(44U, "wp_00000044.bin");
    wallpaper_runtime_state(&runtime, &after_wrap);
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.state_sequence == 0U);
    assert(snapshot.next_descriptor != NULL);
    assert(snapshot.next_descriptor->reserved == 44U);
    assert(fake.materialize_calls == materialized + 1U);
    wallpaper_runtime_deinit(&runtime);
}

static void test_attach_restores_callbacks_and_rejects_borrowed_surface(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {0};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    surface_callback_log_t original_log = {0};
    const wallpaper_surface_callbacks_t original = {
        .frame_retired = original_frame_retired,
        .slide_complete = original_slide_complete,
        .context = &original_log,
    };
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(wallpaper_surface_build(&surface, screen, &original));
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(surface.callbacks.context == &runtime);
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    assert(surface.callbacks.frame_retired == original.frame_retired);
    assert(surface.callbacks.slide_complete == original.slide_complete);
    assert(surface.callbacks.context == original.context);

    const lv_image_dsc_t frame = {.reserved = 73U};
    assert(wallpaper_surface_set_frame(&surface, &frame, 1U, 73U));
    assert(!wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(surface.callbacks.frame_retired == original.frame_retired);
    assert(surface.callbacks.slide_complete == original.slide_complete);
    assert(surface.callbacks.context == original.context);
    assert(lv_obj_send_event(
               surface.frame_image, LV_EVENT_DRAW_POST, NULL) ==
           LV_RESULT_OK);
    assert(original_log.retired == 1U);
    assert(original_log.slot == 1U && original_log.sequence == 73U);
    assert(fake.release_frame_calls == 0U);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_snapshot_is_read_only_at_expiry_boundary(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_runtime_move(&runtime, 1));
    fake_lvgl_finish_animations();
    fake.clock_ms = WALLPAPER_RUNTIME_ACK_TIMEOUT_MS;
    const uint32_t pending = runtime.pending_item_id;
    const lv_image_dsc_t *current =
        fake_lvgl_image_source(surface.current_image);
    wallpaper_runtime_snapshot_t first = {0};
    wallpaper_runtime_snapshot_t second = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &first));
    assert(wallpaper_runtime_snapshot(&runtime, &second));
    assert(runtime.pending_item_id == pending);
    assert(fake.post_calls == 1U);
    assert(fake_lvgl_image_source(surface.current_image) == current);
    assert(memcmp(&first, &second, sizeof(first)) == 0);

    app_ui_msg_t ingress = initial;
    ingress.sequence = 8U;
    wallpaper_runtime_state(&runtime, &ingress);
    assert(runtime.pending_item_id == 0U);
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_obscure_mid_slide_settles_runtime(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_runtime_move(&runtime, 1));
    wallpaper_runtime_set_obscured(&runtime, true);
    assert(!runtime.slide_active);
    assert(fake_lvgl_active_animation_count() == 0U);

    const app_ui_msg_t final = final_next_state(&initial, 8U);
    wallpaper_runtime_state(&runtime, &final);
    wallpaper_runtime_set_obscured(&runtime, false);
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.selected_item_id == 33U);
    assert(wallpaper_runtime_move(&runtime, -1));
    fake_lvgl_finish_animations();
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_detach_mid_slide_settles_runtime(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_surface_t first = {0};
    lv_obj_t *first_screen = NULL;
    build_surface(&first, &first_screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &first));
    assert(wallpaper_runtime_move(&runtime, 1));
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    assert(!runtime.slide_active);
    assert(fake_lvgl_active_animation_count() == 0U);

    wallpaper_surface_t second = {0};
    lv_obj_t *second_screen = lv_obj_create(NULL);
    assert(wallpaper_surface_build(&second, second_screen, NULL));
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &second));
    const app_ui_msg_t final = final_next_state(&initial, 8U);
    wallpaper_runtime_state(&runtime, &final);
    assert(wallpaper_runtime_move(&runtime, -1));
    fake_lvgl_finish_animations();
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&second);
    wallpaper_surface_destroy(&first);
    wallpaper_runtime_deinit(&runtime);
}

static void test_completion_then_late_ack_does_not_snap_back(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.post_result = true};
    wallpaper_runtime_t runtime = {0};
    const wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    wallpaper_runtime_snapshot_t before = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &before));
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(wallpaper_runtime_move(&runtime, 1));
    fake_lvgl_finish_animations();
    assert(fake_lvgl_image_source(surface.current_image) ==
           before.next_descriptor);

    const app_ui_msg_t ack = transition_ack(&initial, 8U);
    wallpaper_runtime_state(&runtime, &ack);
    assert(fake.post_calls == 2U);
    assert(fake_lvgl_image_source(surface.current_image) ==
           before.next_descriptor);
    const app_ui_msg_t final = final_next_state(&initial, 9U);
    wallpaper_runtime_state(&runtime, &final);
    assert(fake_lvgl_image_source(surface.current_image) ==
           before.next_descriptor);
    assert(fake.post_calls == 2U);

    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

static void test_paced_stack_runtime_warms_one_entry_per_tick(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {0};
    wallpaper_runtime_t runtime = {0};
    wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    ports.paced_materialization = true;
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t state = catalog_message();
    wallpaper_runtime_state(&runtime, &state);
    assert(fake.materialize_calls == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(fake.materialize_calls == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(fake.materialize_calls == 2U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(fake.materialize_calls == 3U);
    assert(fake_lvgl_live_timer_count() == 0U);
    wallpaper_runtime_deinit(&runtime);
}

static void test_deferred_state_rebases_paced_warm_atomically(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {0};
    wallpaper_runtime_t runtime = {0};
    wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    ports.paced_materialization = true;
    assert(wallpaper_runtime_init(&runtime, &ports));
    app_ui_msg_t initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    fake_lvgl_fire_timers();
    assert(fake.materialize_calls == 1U);
    assert(fake_lvgl_live_timer_count() == 1U);

    app_ui_msg_t disjoint = initial;
    disjoint.sequence = 8U;
    disjoint.payload.wallpaper.carousel.catalog_revision = 4U;
    disjoint.payload.wallpaper.carousel.selected_item_id = 55U;
    disjoint.payload.wallpaper.carousel.previous.item =
        item(44U, "wp_00000044.bin");
    disjoint.payload.wallpaper.carousel.current.item =
        item(55U, "wp_00000055.bin");
    disjoint.payload.wallpaper.carousel.next.item =
        item(66U, "wp_00000066.bin");
    wallpaper_runtime_state_deferred(&runtime, &disjoint);
    assert(fake_lvgl_live_timer_count() == 0U);
    fake_lvgl_fire_timers();
    assert(fake.materialize_calls == 1U);
    wallpaper_runtime_snapshot_t snapshot = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.state_sequence == 8U);
    assert(snapshot.state.carousel.selected_item_id == 55U);
    assert(snapshot.cache[0].item_id != 44U &&
           snapshot.cache[1].item_id != 44U &&
           snapshot.cache[2].item_id != 44U);

    wallpaper_runtime_state(&runtime, &disjoint);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(fake.materialize_calls == 2U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(fake.materialize_calls == 3U);
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    assert(fake.materialize_calls == 4U);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(wallpaper_runtime_snapshot(&runtime, &snapshot));
    assert(snapshot.state.carousel.selected_item_id == 55U);
    wallpaper_runtime_deinit(&runtime);

    fake_lvgl_reset();
    fake = (fake_runtime_t){0};
    runtime = (wallpaper_runtime_t){0};
    ports = fake_runtime_ports(&fake);
    ports.paced_materialization = true;
    assert(wallpaper_runtime_init(&runtime, &ports));
    initial = catalog_message();
    wallpaper_runtime_state(&runtime, &initial);
    fake_lvgl_fire_timers();
    assert(fake.materialize_calls == 1U);
    app_ui_msg_t replaced = initial;
    replaced.sequence = 8U;
    (void)snprintf(
        replaced.payload.wallpaper.carousel.current.item.blob_key,
        sizeof(replaced.payload.wallpaper.carousel.current.item.blob_key),
        "%s", "wp_00000022_v2.bin");
    wallpaper_runtime_state_deferred(&runtime, &replaced);
    assert(fake_lvgl_live_timer_count() == 0U);
    assert(fake.materialize_calls == 1U);
    assert(fake.release_calls == 0U);
    wallpaper_runtime_state(&runtime, &replaced);
    assert(fake.release_calls == 1U);
    fake_lvgl_fire_timers();
    assert(fake.materialize_calls == 2U);
    assert(runtime.image_cache.entries[0].item_id == 22U);
    assert(strcmp(runtime.image_cache.entries[0].blob_key,
                  "wp_00000022_v2.bin") == 0);
    wallpaper_runtime_deinit(&runtime);
}

static void test_browse_attach_retries_paced_failure_without_management(void)
{
    fake_lvgl_reset();
    fake_runtime_t fake = {.fail_item_id = 33U};
    wallpaper_runtime_t runtime = {0};
    wallpaper_runtime_ports_t ports = fake_runtime_ports(&fake);
    ports.paced_materialization = true;
    assert(wallpaper_runtime_init(&runtime, &ports));
    const app_ui_msg_t state = catalog_message();
    wallpaper_runtime_state(&runtime, &state);
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    fake_lvgl_fire_timers();
    wallpaper_runtime_snapshot_t failed = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &failed));
    assert(failed.next_descriptor == NULL);

    fake.fail_item_id = 0U;
    wallpaper_surface_t surface = {0};
    lv_obj_t *screen = NULL;
    build_surface(&surface, &screen);
    assert(wallpaper_runtime_attach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE, &surface));
    assert(fake_lvgl_live_timer_count() == 1U);
    fake_lvgl_fire_timers();
    wallpaper_runtime_snapshot_t recovered = {0};
    assert(wallpaper_runtime_snapshot(&runtime, &recovered));
    assert(recovered.next_descriptor != NULL);
    assert(recovered.current_descriptor == failed.current_descriptor);
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

int main(void)
{
    test_deinit_terminally_retires_preview_owner();
    test_preview_identity_change_stops_old_player();
    test_retirement_timer_failure_hands_off_player_owner();
    test_presentation_handoff_keeps_shared_cache_identity();
    test_detach_retires_borrowed_animation_frame();
    test_failed_neighbor_is_fail_closed_and_reattachable();
    test_stale_state_is_rejected_without_cache_churn();
    test_command_failure_rolls_back_and_ack_timeout_reopens_move();
    test_surface_attach_collision_is_fail_closed();
    test_logical_management_attachment_enforces_exclusive_owner();
    test_management_intent_and_ack_are_runtime_owned();
    test_failed_management_cancel_retries_original_on_ack();
    test_timeout_cancel_failure_survives_equal_state_until_retry();
    test_cancel_waits_past_intermediate_target_final();
    test_failed_fallback_select_fences_gesture_until_ack();
    test_deferred_catalog_cancels_stale_fallback_retry();
    test_management_detach_cancels_recreated_fallback_timer();
    test_fallback_cannot_post_inside_active_transaction();
    test_expired_active_ack_cannot_post_fallback_select();
    test_fallback_retry_after_move_expiry_is_out_of_band();
    test_management_detach_settles_committed_deferred_final();
    test_runtime_snapshot_owns_failed_selection_fallback();
    test_catalog_invalidation_cancels_backpressured_intent();
    test_newer_state_retries_failed_materialization();
    test_transition_ack_posts_one_typed_selection_commit();
    test_final_state_waits_for_slide_completion();
    test_slide_completion_before_final_state_is_stable();
    test_obscured_move_has_no_business_side_effect();
    test_busy_surface_rejects_before_business_post();
    test_ack_expiry_boundary_precedes_matching();
    test_ack_timeout_clock_wrap_is_safe();
    test_removed_target_cannot_accept_stale_matching_ack();
    test_authoritative_cancel_reopens_acknowledged_transaction();
    test_acknowledged_select_post_failure_stays_fail_closed();
    test_sequence_wrap_accepts_zero_after_uint32_max();
    test_attach_restores_callbacks_and_rejects_borrowed_surface();
    test_snapshot_is_read_only_at_expiry_boundary();
    test_obscure_mid_slide_settles_runtime();
    test_detach_mid_slide_settles_runtime();
    test_completion_then_late_ack_does_not_snap_back();
    test_paced_stack_runtime_warms_one_entry_per_tick();
    test_deferred_state_rebases_paced_warm_atomically();
    test_browse_attach_retries_paced_failure_without_management();
    return 0;
}
