#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "wallpaper_runtime.h"

esp_err_t bsp_wallpaper_animation_cover_load(
    const char *blob_key, bsp_wallpaper_image_t *cover)
{
    (void)blob_key;
    (void)cover;
    return ESP_FAIL;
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
    uint8_t pixels[16];
} fake_runtime_t;

static app_ui_msg_t catalog_message(void);
static void build_surface(
    wallpaper_surface_t *surface, lv_obj_t **screen);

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
    ++fake->post_calls;
    (void)sequence;
    return fake->post_result;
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
    wallpaper_runtime_state(&runtime, &message);
    assert(fake.post_calls == 2U);
    assert(fake.posted_types[1] == APP_UI_CMD_WALLPAPER_SELECT);
    assert(fake.posted_item_ids[1] == 33U);

    message.sequence = 9U;
    wallpaper_runtime_state(&runtime, &message);
    assert(fake.post_calls == 2U);

    fake_lvgl_finish_animations();
    wallpaper_runtime_detach(
        &runtime, WALLPAPER_PRESENTATION_BROWSE);
    wallpaper_surface_destroy(&surface);
    wallpaper_runtime_deinit(&runtime);
}

int main(void)
{
    test_presentation_handoff_keeps_shared_cache_identity();
    test_detach_retires_borrowed_animation_frame();
    test_failed_neighbor_is_fail_closed_and_reattachable();
    test_stale_state_is_rejected_without_cache_churn();
    test_command_failure_rolls_back_and_ack_timeout_reopens_move();
    test_surface_attach_collision_is_fail_closed();
    test_catalog_invalidation_cancels_backpressured_intent();
    test_newer_state_retries_failed_materialization();
    test_transition_ack_posts_one_typed_selection_commit();
    return 0;
}
