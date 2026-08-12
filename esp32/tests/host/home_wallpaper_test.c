#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "bsp_wallpaper_animation.h"
#include "lv_lib_animation.h"
#include "ui_page_home_wallpaper.h"
#include "wallpaper_asset_registry.h"

const lv_image_dsc_t wallpaper_asset_eepaki = {.reserved = 1U};
const lv_image_dsc_t img_wallpaper_1 = {.reserved = 2U};
const lv_image_dsc_t img_wallpaper_2 = {.reserved = 3U};
const lv_image_dsc_t img_wallpaper_3 = {.reserved = 4U};

static app_ui_command_t s_commands[16];
static size_t s_command_count;
static unsigned s_live_images;
static unsigned s_fail_select_post_count;
static unsigned s_fail_playback_stop_post_count;

struct bsp_wallpaper_animation_player {
    bool stopped;
};

static struct bsp_wallpaper_animation_player s_player;
static bool s_animation_start_fails;
static unsigned s_animation_start_count;
static unsigned s_animation_destroy_count;
static unsigned s_animation_stop_count;
static unsigned s_animation_release_count;
static uint32_t s_started_generation;
static bool s_stop_completes_synchronously;
static unsigned s_take_stopped_count;
static bool s_frame_ready;
static bsp_wallpaper_animation_frame_t s_frame;
static lv_image_dsc_t s_frame_descriptors[3];

static void test_slide_x(void *object, int32_t value)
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
    lv_anim_set_exec_cb(&animation, test_slide_x);
    lv_anim_set_var(&animation, out);
    lv_anim_set_values(&animation, 0, -distance);
    (void)lv_anim_start(&animation);
    lv_anim_set_var(&animation, in);
    lv_anim_set_values(&animation, distance, 0);
    lv_anim_set_ready_cb(&animation, done_cb);
    (void)lv_anim_start(&animation);
}

esp_err_t app_ui_command_post(const app_ui_command_t *command)
{
    assert(command != NULL);
    if (command->type == APP_UI_CMD_WALLPAPER_SELECT &&
        s_fail_select_post_count > 0U) {
        --s_fail_select_post_count;
        return ESP_FAIL;
    }
    if (command->type == APP_UI_CMD_WALLPAPER_PLAYBACK_STOP &&
        s_fail_playback_stop_post_count > 0U) {
        --s_fail_playback_stop_post_count;
        return ESP_FAIL;
    }
    assert(s_command_count < 16U);
    s_commands[s_command_count++] = *command;
    return ESP_OK;
}

esp_err_t bsp_wallpaper_image_load_rgb565(
    const char *blob_key, bsp_wallpaper_image_t *image)
{
    if (blob_key == NULL || image == NULL ||
        strcmp(blob_key, "custom/fail") == 0) {
        return ESP_FAIL;
    }
    memset(image, 0, sizeof(*image));
    image->pixels = image;
    image->bytes = BSP_WALLPAPER_RGB565_BYTES;
    image->descriptor.reserved = 100U + s_live_images;
    ++s_live_images;
    assert(s_live_images <= 3U);
    return ESP_OK;
}

void bsp_wallpaper_image_release(bsp_wallpaper_image_t *image)
{
    if (image != NULL && image->pixels != NULL) {
        assert(s_live_images > 0U);
        --s_live_images;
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
    assert(generation != 0U);
    assert(player != NULL);
    ++s_animation_start_count;
    if (s_animation_start_fails) {
        return ESP_FAIL;
    }
    s_player.stopped = false;
    s_started_generation = generation;
    *player = &s_player;
    return ESP_OK;
}

bool bsp_wallpaper_animation_poll_frame(
    bsp_wallpaper_animation_player_t *player, uint64_t now_us,
    bsp_wallpaper_animation_frame_t *frame)
{
    (void)now_us;
    assert(player == &s_player);
    assert(frame != NULL);
    if (!s_frame_ready) {
        return false;
    }
    *frame = s_frame;
    s_frame_ready = false;
    return true;
}

void bsp_wallpaper_animation_release_frame(
    bsp_wallpaper_animation_player_t *player,
    uint8_t slot, uint32_t sequence)
{
    assert(player == &s_player);
    assert(slot < 3U);
    assert(sequence != 0U);
    ++s_animation_release_count;
}

void bsp_wallpaper_animation_request_stop(
    bsp_wallpaper_animation_player_t *player)
{
    assert(player == &s_player);
    ++s_animation_stop_count;
    if (s_stop_completes_synchronously) {
        s_player.stopped = true;
    }
}

bool bsp_wallpaper_animation_take_stopped(
    bsp_wallpaper_animation_player_t *player,
    bsp_wallpaper_animation_diagnostics_t *diagnostics)
{
    assert(player == &s_player);
    (void)diagnostics;
    ++s_take_stopped_count;
    const bool stopped = s_player.stopped;
    s_player.stopped = false;
    return stopped;
}

void bsp_wallpaper_animation_destroy(
    bsp_wallpaper_animation_player_t *player)
{
    assert(player == &s_player);
    ++s_animation_destroy_count;
}

static app_ui_wallpaper_slot_t builtin_slot(
    uint16_t visible_index, uint32_t item_id, const char *key)
{
    app_ui_wallpaper_slot_t slot = {
        .visible_index = visible_index,
        .valid = 1U,
        .item = {
            .item_id = item_id,
            .kind = APP_UI_WALLPAPER_ITEM_BUILT_IN,
            .available = 1U,
            .media_kind = APP_UI_WALLPAPER_MEDIA_STATIC,
            .frame_count = 1U,
        },
    };
    (void)snprintf(slot.item.blob_key, sizeof(slot.item.blob_key),
                   "%s", key);
    return slot;
}

static app_ui_msg_t two_item_state(
    uint32_t sequence, uint32_t selected_item_id)
{
    const app_ui_wallpaper_slot_t first =
        builtin_slot(0U, 101U, "builtin/eepaki");
    const app_ui_wallpaper_slot_t second =
        builtin_slot(1U, 102U, "builtin/home-1");
    const bool selects_first = selected_item_id == first.item.item_id;
    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    message.sequence = sequence;
    message.payload.wallpaper.carousel =
        (app_ui_wallpaper_carousel_state_t){
            .catalog_revision = 1U,
            .selected_item_id = selected_item_id,
            .selected_visible_index = selects_first ? 0U : 1U,
            .total_count = 2U,
            .previous = selects_first ? second : first,
            .current = selects_first ? first : second,
            .next = selects_first ? second : first,
            .transition_target_item_id = selected_item_id,
            .transition_target_visible_index = selects_first ? 0U : 1U,
        };
    return message;
}

static app_ui_wallpaper_slot_t custom_slot(
    uint16_t visible_index, uint32_t item_id, const char *key)
{
    app_ui_wallpaper_slot_t slot = {
        .visible_index = visible_index,
        .valid = 1U,
        .item = {
            .item_id = item_id,
            .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
            .available = 1U,
            .media_kind = APP_UI_WALLPAPER_MEDIA_STATIC,
            .frame_count = 1U,
            .byte_length = BSP_WALLPAPER_RGB565_BYTES,
        },
    };
    (void)snprintf(slot.item.blob_key, sizeof(slot.item.blob_key),
                   "%s", key);
    return slot;
}

static app_ui_msg_t three_custom_state(uint32_t sequence)
{
    const app_ui_wallpaper_slot_t current =
        custom_slot(0U, 201U, "custom/one");
    const app_ui_wallpaper_slot_t next =
        custom_slot(1U, 202U, "custom/two");
    const app_ui_wallpaper_slot_t previous =
        custom_slot(2U, 203U, "custom/three");
    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    message.sequence = sequence;
    message.payload.wallpaper.carousel =
        (app_ui_wallpaper_carousel_state_t){
            .catalog_revision = 2U,
            .selected_item_id = current.item.item_id,
            .selected_visible_index = current.visible_index,
            .total_count = 3U,
            .previous = previous,
            .current = current,
            .next = next,
            .transition_target_item_id = current.item.item_id,
            .transition_target_visible_index = current.visible_index,
        };
    return message;
}

static app_ui_msg_t disjoint_custom_state(uint32_t sequence)
{
    const app_ui_wallpaper_slot_t current =
        custom_slot(0U, 301U, "custom/four");
    const app_ui_wallpaper_slot_t next =
        custom_slot(1U, 302U, "custom/five");
    const app_ui_wallpaper_slot_t previous =
        custom_slot(2U, 303U, "custom/six");
    app_ui_msg_t message = APP_UI_MSG_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    message.sequence = sequence;
    message.payload.wallpaper.carousel =
        (app_ui_wallpaper_carousel_state_t){
            .catalog_revision = 3U,
            .selected_item_id = current.item.item_id,
            .selected_visible_index = current.visible_index,
            .total_count = 3U,
            .previous = previous,
            .current = current,
            .next = next,
            .transition_target_item_id = current.item.item_id,
            .transition_target_visible_index = current.visible_index,
        };
    return message;
}

static app_ui_msg_t animation_state(
    uint32_t sequence, app_ui_wallpaper_playback_permission_t permission,
    uint32_t request_sequence)
{
    app_ui_msg_t message = two_item_state(sequence, 101U);
    message.payload.wallpaper.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    message.payload.wallpaper.carousel.current.item.package_version = 1U;
    message.payload.wallpaper.carousel.current.item.frame_count = 3U;
    message.payload.wallpaper.playback_item_id = 101U;
    message.payload.wallpaper.playback_request_sequence = request_sequence;
    message.payload.wallpaper.playback_permission = permission;
    return message;
}

static app_ui_msg_t animation_state_for(
    uint32_t sequence, uint32_t selected_item_id,
    app_ui_wallpaper_playback_permission_t permission,
    uint32_t request_sequence)
{
    app_ui_msg_t message = two_item_state(sequence, selected_item_id);
    message.payload.wallpaper.carousel.current.item.media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    message.payload.wallpaper.carousel.current.item.package_version = 1U;
    message.payload.wallpaper.carousel.current.item.frame_count = 3U;
    message.payload.wallpaper.playback_item_id = selected_item_id;
    message.payload.wallpaper.playback_request_sequence = request_sequence;
    message.payload.wallpaper.playback_permission = permission;
    return message;
}

static size_t command_count(app_ui_command_type_t type)
{
    size_t count = 0U;
    for (size_t index = 0U; index < s_command_count; ++index) {
        count += s_commands[index].type == type ? 1U : 0U;
    }
    return count;
}

static uint32_t last_playback_request_sequence(void)
{
    for (size_t index = s_command_count; index > 0U; --index) {
        if (s_commands[index - 1U].type ==
            APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) {
            return s_commands[index - 1U].sequence;
        }
    }
    return 0U;
}

static void reset_animation_fake(void)
{
    memset(&s_player, 0, sizeof(s_player));
    s_animation_start_fails = false;
    s_animation_start_count = 0U;
    s_animation_destroy_count = 0U;
    s_animation_stop_count = 0U;
    s_animation_release_count = 0U;
    s_started_generation = 0U;
    s_stop_completes_synchronously = true;
    s_take_stopped_count = 0U;
    s_frame_ready = false;
    memset(&s_frame, 0, sizeof(s_frame));
}

static void queue_frame(
    uint32_t generation, uint8_t slot, uint32_t sequence)
{
    assert(slot < 3U);
    s_frame_descriptors[slot].reserved = sequence;
    s_frame = (bsp_wallpaper_animation_frame_t){
        .descriptor = &s_frame_descriptors[slot],
        .generation = generation,
        .slot = slot,
        .sequence = sequence,
    };
    s_frame_ready = true;
}

static void test_builtin_asset_registry_is_stable_and_complete(void)
{
    assert(wallpaper_asset_registry_find("builtin/eepaki") ==
           &wallpaper_asset_eepaki);
    assert(wallpaper_asset_registry_find("builtin/home-1") ==
           &img_wallpaper_1);
    assert(wallpaper_asset_registry_find("builtin/home-2") ==
           &img_wallpaper_2);
    assert(wallpaper_asset_registry_find("builtin/home-3") ==
           &img_wallpaper_3);
    assert(wallpaper_asset_registry_find("builtin/missing") == NULL);
}

static void test_home_mount_and_typed_carousel(void)
{
    fake_lvgl_reset();
    fake_lvgl_set_display_resolution(320, 360);
    s_command_count = 0U;
    s_live_images = 0U;
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    assert(s_command_count == 1U);
    assert(s_commands[0].type ==
           APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);

    app_ui_msg_t state = two_item_state(10U, 101U);
    ui_page_home_wallpaper_state(&state);
    lv_obj_t *image = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *incoming = fake_lvgl_child_at(screen, 1U);
    assert(image != NULL);
    assert(incoming != NULL);
    assert(fake_lvgl_event_count(image, LV_EVENT_DRAW_POST) == 1U);
    assert(fake_lvgl_event_count(incoming, LV_EVENT_DRAW_POST) == 1U);
    assert(fake_lvgl_image_source(image) == &wallpaper_asset_eepaki);

    app_ui_msg_t stale = two_item_state(9U, 102U);
    ui_page_home_wallpaper_state(&stale);
    assert(fake_lvgl_image_source(image) == &wallpaper_asset_eepaki);

    assert(ui_page_home_wallpaper_move(1));
    assert(s_commands[s_command_count - 1U].type ==
           APP_UI_CMD_WALLPAPER_NEXT_PAGE);
    fake_lvgl_finish_animations();
    assert(s_commands[s_command_count - 1U].type ==
           APP_UI_CMD_WALLPAPER_SELECT);
    assert(s_commands[s_command_count - 1U]
               .payload.wallpaper_select.item_id == 102U);
    assert(fake_lvgl_image_source(incoming) == &img_wallpaper_1);
    assert(fake_lvgl_align_x(incoming) == 0);

    state = two_item_state(11U, 102U);
    ui_page_home_wallpaper_state(&state);
    assert(fake_lvgl_image_source(incoming) == &img_wallpaper_1);
    assert(fake_lvgl_align_x(incoming) == 0);

    s_fail_select_post_count = 1U;
    assert(ui_page_home_wallpaper_move(-1));
    fake_lvgl_finish_animations();
    fake_lvgl_fire_timers();
    assert(fake_lvgl_image_source(incoming) == &img_wallpaper_1);
    assert(fake_lvgl_align_x(incoming) == 0);
    assert(fake_lvgl_align_x(image) == -320);

    ui_page_home_wallpaper_destroy();
}

static void test_background_catalog_warms_after_build_and_leaves_safely(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    s_live_images = 0U;
    app_ui_msg_t state = three_custom_state(100U);
    ui_page_home_wallpaper_state(&state);
    assert(s_live_images == 0U);

    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    assert(fake_lvgl_live_timer_count() == 1U);
    for (uint8_t index = 0U; index < 3U; ++index) {
        fake_lvgl_fire_timers();
    }
    assert(s_live_images == 3U);

    ui_page_home_wallpaper_will_leave();
    assert(s_live_images == 3U);
    lv_obj_t *current = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *incoming = fake_lvgl_child_at(screen, 1U);
    assert(current != NULL && incoming != NULL);
    ui_page_home_wallpaper_did_hide();
    assert(s_live_images == 0U);
    assert(fake_lvgl_image_source(current) == NULL);
    assert(fake_lvgl_image_source(incoming) == NULL);

    ui_page_home_wallpaper_did_enter();
    for (uint8_t index = 0U; index < 3U; ++index) {
        fake_lvgl_fire_timers();
    }
    assert(s_live_images == 3U);
    assert(fake_lvgl_child_at(screen, 0U) == current);
    assert(fake_lvgl_child_at(screen, 1U) == incoming);
    ui_page_home_wallpaper_destroy();
    assert(s_live_images == 0U);
}

static void start_home_animation(uint32_t sequence)
{
    app_ui_msg_t pending = animation_state(
        sequence, APP_UI_WALLPAPER_PLAYBACK_NONE, 0U);
    ui_page_home_wallpaper_state(&pending);
    const uint32_t request_sequence =
        last_playback_request_sequence();
    assert(request_sequence != 0U);
    app_ui_msg_t allowed = animation_state(
        sequence + 1U, APP_UI_WALLPAPER_PLAYBACK_ALLOWED,
        request_sequence);
    ui_page_home_wallpaper_state(&allowed);
    assert(s_animation_start_count == 1U);
    assert(s_started_generation != 0U);
}

static void test_animation_tokens_retire_on_leave(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    reset_animation_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    start_home_animation(200U);

    queue_frame(s_started_generation, 0U, 1U);
    fake_lvgl_fire_timers();
    queue_frame(s_started_generation, 1U, 2U);
    fake_lvgl_fire_timers();
    ui_page_home_wallpaper_will_leave();
    assert(s_animation_release_count == 0U);
    assert(s_animation_destroy_count == 0U);

    lv_obj_t *current = fake_lvgl_child_at(screen, 0U);
    assert(fake_lvgl_image_source(current) ==
           &wallpaper_asset_eepaki);
    assert(lv_obj_send_event(
               current, LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_count == 2U);
    assert(s_animation_destroy_count == 1U);
    assert(command_count(
               APP_UI_CMD_WALLPAPER_PLAYBACK_STOP) == 1U);
    ui_page_home_wallpaper_destroy();
}

static void test_animation_terminal_failure_restores_cover(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    reset_animation_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    start_home_animation(300U);
    s_player.stopped = true;
    fake_lvgl_fire_timers();

    lv_obj_t *current = fake_lvgl_child_at(screen, 0U);
    assert(s_animation_destroy_count == 1U);
    assert(fake_lvgl_image_source(current) ==
           &wallpaper_asset_eepaki);
    assert(command_count(
               APP_UI_CMD_WALLPAPER_PLAYBACK_STOP) == 1U);
    ui_page_home_wallpaper_destroy();
}

static void test_slide_waits_for_typed_ack_before_preview_restart(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    reset_animation_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    start_home_animation(400U);
    const size_t requests_before = command_count(
        APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);

    assert(ui_page_home_wallpaper_move(1));
    fake_lvgl_finish_animations();
    assert(command_count(
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) ==
           requests_before);

    app_ui_msg_t selected = two_item_state(402U, 102U);
    ui_page_home_wallpaper_state(&selected);
    assert(command_count(
               APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) ==
           requests_before);
    ui_page_home_wallpaper_destroy();
}

static void test_retired_frame_waits_for_its_owner_draw(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    reset_animation_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    app_ui_msg_t initial = two_item_state(500U, 101U);
    ui_page_home_wallpaper_state(&initial);

    assert(ui_page_home_wallpaper_move(1));
    fake_lvgl_finish_animations();
    app_ui_msg_t selected = two_item_state(501U, 102U);
    ui_page_home_wallpaper_state(&selected);

    app_ui_msg_t pending = animation_state_for(
        502U, 102U, APP_UI_WALLPAPER_PLAYBACK_NONE, 0U);
    ui_page_home_wallpaper_state(&pending);
    const uint32_t request_sequence = last_playback_request_sequence();
    assert(request_sequence != 0U);
    app_ui_msg_t allowed = animation_state_for(
        503U, 102U, APP_UI_WALLPAPER_PLAYBACK_ALLOWED,
        request_sequence);
    ui_page_home_wallpaper_state(&allowed);
    assert(s_animation_start_count == 1U);

    queue_frame(s_started_generation, 0U, 1U);
    fake_lvgl_fire_timers();
    assert(ui_page_home_wallpaper_move(1));

    lv_obj_t *non_owner = fake_lvgl_child_at(screen, 0U);
    lv_obj_t *owner = fake_lvgl_child_at(screen, 1U);
    assert(lv_obj_send_event(
               non_owner, LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_count == 0U);
    assert(lv_obj_send_event(
               owner, LV_EVENT_DRAW_POST, NULL) == LV_RESULT_OK);
    assert(s_animation_release_count == 1U);
    ui_page_home_wallpaper_destroy();
}

static void test_disjoint_window_eventually_materializes_all_three(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    s_live_images = 0U;
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    app_ui_msg_t first = three_custom_state(600U);
    ui_page_home_wallpaper_state(&first);
    for (uint8_t index = 0U; index < 3U; ++index) {
        fake_lvgl_fire_timers();
    }
    assert(s_live_images == 3U);

    app_ui_msg_t replacement = disjoint_custom_state(601U);
    ui_page_home_wallpaper_state(&replacement);
    for (uint8_t index = 0U; index < 5U; ++index) {
        fake_lvgl_fire_timers();
    }
    assert(s_live_images == 3U);
    assert(ui_page_home_wallpaper_move(1));
    ui_page_home_wallpaper_destroy();
    assert(s_live_images == 0U);
}

static void test_select_without_authoritative_reply_times_out(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    app_ui_msg_t state = two_item_state(700U, 101U);
    ui_page_home_wallpaper_state(&state);

    assert(ui_page_home_wallpaper_move(1));
    fake_lvgl_finish_animations();
    assert(s_commands[s_command_count - 1U].type ==
           APP_UI_CMD_WALLPAPER_SELECT);
    for (uint8_t tick = 0U; tick < 50U; ++tick) {
        fake_lvgl_fire_timers();
    }
    assert(s_commands[s_command_count - 1U].type ==
           APP_UI_CMD_WALLPAPER_SELECT);
    assert(s_commands[s_command_count - 1U]
               .payload.wallpaper_select.item_id == 101U);
    state = two_item_state(701U, 101U);
    ui_page_home_wallpaper_state(&state);
    assert(ui_page_home_wallpaper_move(1));
    ui_page_home_wallpaper_destroy();
}

static void test_select_sync_failure_retries_authoritative_cancel(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    s_live_images = 0U;
    s_fail_select_post_count = 0U;
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    app_ui_msg_t state = two_item_state(710U, 101U);
    ui_page_home_wallpaper_state(&state);

    assert(ui_page_home_wallpaper_move(1));
    s_fail_select_post_count = 2U;
    fake_lvgl_finish_animations();
    assert(command_count(APP_UI_CMD_WALLPAPER_SELECT) == 0U);
    fake_lvgl_fire_timers();
    assert(command_count(APP_UI_CMD_WALLPAPER_SELECT) == 0U);
    fake_lvgl_fire_timers();
    assert(command_count(APP_UI_CMD_WALLPAPER_SELECT) == 1U);
    assert(s_commands[s_command_count - 1U]
               .payload.wallpaper_select.item_id == 101U);
    state = two_item_state(711U, 101U);
    ui_page_home_wallpaper_state(&state);
    assert(ui_page_home_wallpaper_move(1));
    ui_page_home_wallpaper_destroy();
}

static void test_select_cancel_barrier_survives_home_rebuild(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    s_live_images = 0U;
    s_fail_select_post_count = 0U;
    lv_obj_t *first_screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(first_screen));
    app_ui_msg_t state = two_item_state(715U, 101U);
    ui_page_home_wallpaper_state(&state);
    assert(ui_page_home_wallpaper_move(1));
    s_fail_select_post_count = 2U;
    fake_lvgl_finish_animations();
    assert(command_count(APP_UI_CMD_WALLPAPER_SELECT) == 0U);

    ui_page_home_wallpaper_destroy();
    lv_obj_t *second_screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(second_screen));
    state = two_item_state(716U, 101U);
    ui_page_home_wallpaper_state(&state);
    assert(!ui_page_home_wallpaper_move(1));
    fake_lvgl_fire_timers();
    assert(command_count(APP_UI_CMD_WALLPAPER_SELECT) == 1U);
    assert(s_commands[s_command_count - 1U]
               .payload.wallpaper_select.item_id == 101U);
    assert(!ui_page_home_wallpaper_move(1));
    state = two_item_state(717U, 101U);
    ui_page_home_wallpaper_state(&state);
    assert(ui_page_home_wallpaper_move(1));
    ui_page_home_wallpaper_destroy();
}

static void test_select_cancel_retries_after_timeout_post_failure(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    s_fail_select_post_count = 0U;
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    app_ui_msg_t state = two_item_state(720U, 101U);
    ui_page_home_wallpaper_state(&state);

    assert(ui_page_home_wallpaper_move(1));
    fake_lvgl_finish_animations();
    assert(command_count(APP_UI_CMD_WALLPAPER_SELECT) == 1U);
    s_fail_select_post_count = 1U;
    for (uint8_t tick = 0U; tick < 50U; ++tick) {
        fake_lvgl_fire_timers();
    }
    assert(command_count(APP_UI_CMD_WALLPAPER_SELECT) == 2U);
    assert(s_commands[s_command_count - 1U]
               .payload.wallpaper_select.item_id == 101U);
    state = two_item_state(721U, 101U);
    ui_page_home_wallpaper_state(&state);
    assert(ui_page_home_wallpaper_move(1));
    ui_page_home_wallpaper_destroy();
}

static void test_select_timer_allocation_failure_retries_cancel(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    s_live_images = 0U;
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    app_ui_msg_t state = two_item_state(730U, 101U);
    ui_page_home_wallpaper_state(&state);
    assert(ui_page_home_wallpaper_move(1));
    fake_lvgl_fail_next_timer_create();
    fake_lvgl_finish_animations();
    assert(command_count(APP_UI_CMD_WALLPAPER_SELECT) == 1U);
    fake_lvgl_fire_timers();
    assert(command_count(APP_UI_CMD_WALLPAPER_SELECT) == 2U);
    assert(s_commands[s_command_count - 1U]
               .payload.wallpaper_select.item_id == 101U);
    state = two_item_state(731U, 101U);
    ui_page_home_wallpaper_state(&state);
    assert(ui_page_home_wallpaper_move(1));
    ui_page_home_wallpaper_destroy();
}

static void test_playback_stop_sync_failure_is_retried(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    s_fail_playback_stop_post_count = 0U;
    reset_animation_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    start_home_animation(740U);
    s_fail_playback_stop_post_count = 2U;

    ui_page_home_wallpaper_will_leave();
    assert(command_count(APP_UI_CMD_WALLPAPER_PLAYBACK_STOP) == 0U);
    const size_t requests_before = command_count(
        APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    ui_page_home_wallpaper_did_enter();
    assert(command_count(APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) ==
           requests_before);
    fake_lvgl_fire_timers();
    assert(command_count(APP_UI_CMD_WALLPAPER_PLAYBACK_STOP) == 0U);
    fake_lvgl_fire_timers();
    assert(command_count(APP_UI_CMD_WALLPAPER_PLAYBACK_STOP) == 1U);
    assert(command_count(APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST) ==
           requests_before + 1U);
    ui_page_home_wallpaper_destroy();
}

static void test_async_stop_is_reaped_after_worker_finalizes(void)
{
    fake_lvgl_reset();
    s_command_count = 0U;
    reset_animation_fake();
    lv_obj_t *screen = lv_obj_create(NULL);
    assert(ui_page_home_wallpaper_build(screen));
    app_ui_msg_t static_state = two_item_state(800U, 101U);
    ui_page_home_wallpaper_state(&static_state);
    fake_lvgl_fire_timers();
    start_home_animation(801U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_live_timer_period_ms() == 16U);

    s_stop_completes_synchronously = false;
    ui_page_home_wallpaper_will_leave();
    assert(s_animation_stop_count == 1U);
    assert(s_animation_destroy_count == 0U);
    assert(fake_lvgl_live_timer_count() == 1U);
    assert(fake_lvgl_live_timer_period_ms() == 20U);
    const unsigned take_before_finalize = s_take_stopped_count;
    s_player.stopped = true;
    fake_lvgl_fire_timers();
    assert(s_take_stopped_count > take_before_finalize);
    assert(s_animation_destroy_count == 1U);
    ui_page_home_wallpaper_destroy();
}

int main(void)
{
    test_builtin_asset_registry_is_stable_and_complete();
    test_home_mount_and_typed_carousel();
    test_background_catalog_warms_after_build_and_leaves_safely();
    test_animation_tokens_retire_on_leave();
    test_animation_terminal_failure_restores_cover();
    test_slide_waits_for_typed_ack_before_preview_restart();
    test_retired_frame_waits_for_its_owner_draw();
    test_disjoint_window_eventually_materializes_all_three();
    test_select_without_authoritative_reply_times_out();
    test_select_sync_failure_retries_authoritative_cancel();
    test_select_cancel_barrier_survives_home_rebuild();
    test_select_cancel_retries_after_timeout_post_failure();
    test_select_timer_allocation_failure_retries_cancel();
    test_playback_stop_sync_failure_is_retried();
    test_async_stop_is_reaped_after_worker_finalizes();
    puts("EEBADGE_HOME_WALLPAPER_OK registry=4 carousel=typed surfaces=3 tokens=retired");
    return 0;
}
