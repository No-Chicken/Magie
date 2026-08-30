#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_bridge.h"
#include "eebadge/events/app_event_ids.h"
#include "eebadge/events/ui_command.h"
#include "eebadge/events/ui_state.h"
#include "eebadge/events/wallpaper_navigation.h"
#include "fake_runtime.h"

_Static_assert(APP_UI_MSG_VERSION == 12U,
               "Navigation state ABI must be version 12");
_Static_assert(APP_UI_COMMAND_VERSION == 8U,
               "Navigation command ABI must be version 8");
_Static_assert(APP_EVT_SETTINGS_CHANGED > APP_EVT_UI_COMMAND,
               "Settings changes must remain a typed notification");
_Static_assert(APP_UI_WALLPAPER_NAME_BYTES == 32U,
               "Wallpaper names must remain bounded");
_Static_assert(APP_UI_WALLPAPER_BLOB_KEY_BYTES == 32U,
               "Wallpaper blob keys must remain bounded");
_Static_assert(sizeof(((app_ui_wallpaper_item_t *)0)->name) ==
                   APP_UI_WALLPAPER_NAME_BYTES,
               "Wallpaper names must be inline values");
_Static_assert(sizeof(((app_ui_wallpaper_item_t *)0)->blob_key) ==
                   APP_UI_WALLPAPER_BLOB_KEY_BYTES,
               "Wallpaper blob keys must be inline values");
_Static_assert(APP_UI_WALLPAPER_ERROR_NONE == 0x0000U,
               "Wallpaper success code must remain stable");
_Static_assert(APP_UI_WALLPAPER_ERROR_UNSUPPORTED_VERSION == 0x0001U,
               "Wallpaper protocol errors must remain stable");
_Static_assert(APP_UI_WALLPAPER_ERROR_INTERNAL == 0x000eU,
               "Wallpaper internal error must remain stable");
_Static_assert(APP_UI_WALLPAPER_ERROR_DELETE_FAILED == 0x8001U,
               "UI-only delete failure must not alias wire errors");
_Static_assert(APP_UI_WALLPAPER_ERROR_ANIMATION_UNAVAILABLE == 0x8002U,
               "Animation availability must be a UI-only error");
_Static_assert(APP_UI_WALLPAPER_REBIND_IDLE == 0,
               "Wallpaper rebind IDLE value must remain stable");
_Static_assert(APP_UI_WALLPAPER_REBIND_ARMED == 1,
               "Wallpaper rebind ARMED value must remain stable");
_Static_assert(APP_UI_WALLPAPER_REBIND_PAIRING == 2,
               "Wallpaper rebind PAIRING value must remain stable");
_Static_assert(APP_UI_WALLPAPER_REBIND_SUCCEEDED == 3,
               "Wallpaper rebind SUCCEEDED value must remain stable");
_Static_assert(APP_UI_WALLPAPER_REBIND_TERMINAL == 4,
               "Wallpaper rebind TERMINAL value must remain stable");
_Static_assert(sizeof(app_ui_wallpaper_item_t) == 84U,
               "Wallpaper item ABI size must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_item_t, item_id) == 0U,
               "Wallpaper item ID offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_item_t, kind) == 4U,
               "Wallpaper item kind offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_item_t, available) == 5U,
               "Wallpaper availability offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_item_t, media_kind) == 6U,
               "Wallpaper media kind must be value-owned");
_Static_assert(offsetof(app_ui_wallpaper_item_t, package_version) == 7U,
               "Wallpaper package version must be value-owned");
_Static_assert(offsetof(app_ui_wallpaper_item_t, frame_count) == 8U,
               "Wallpaper frame count must be value-owned");
_Static_assert(offsetof(app_ui_wallpaper_item_t, duration_ticks) == 12U,
               "Wallpaper duration must be value-owned");
_Static_assert(offsetof(app_ui_wallpaper_item_t, byte_length) == 16U,
               "Wallpaper byte length must be value-owned");
_Static_assert(offsetof(app_ui_wallpaper_item_t, name) == 20U,
               "Wallpaper item name offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_item_t, blob_key) == 52U,
               "Wallpaper item blob-key offset must remain exact");
_Static_assert(sizeof(app_ui_wallpaper_slot_t) == 88U,
               "Wallpaper slots must remain bounded values");
_Static_assert(offsetof(app_ui_wallpaper_slot_t, visible_index) == 0U,
               "Wallpaper slot index offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_slot_t, item) == 4U,
               "Wallpaper slot item offset must remain exact");
_Static_assert(sizeof(app_ui_wallpaper_carousel_state_t) == 276U,
               "Wallpaper carousel must remain exactly three slots");
_Static_assert(
    offsetof(app_ui_wallpaper_carousel_state_t, catalog_revision) == 0U,
    "Wallpaper catalog revision offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_carousel_state_t, selected_item_id) == 4U,
    "Wallpaper selection offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_carousel_state_t, previous) == 12U,
    "Wallpaper previous slot offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_carousel_state_t, current) == 100U,
    "Wallpaper current slot offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_carousel_state_t, next) == 188U,
    "Wallpaper next slot offset must remain exact");
_Static_assert(sizeof(app_ui_wallpaper_navigation_session_command_t) == 8U,
               "session payload ABI");
_Static_assert(sizeof(app_ui_wallpaper_navigation_command_t) == 32U,
               "commit payload ABI");
_Static_assert(sizeof(app_ui_wallpaper_navigation_status_command_t) == 24U,
               "status payload ABI");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t,
                        session_epoch) == 0U,
               "commit epoch offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t,
                        source_item_id) == 8U,
               "commit source offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t,
                        target_item_id) == 12U,
               "commit target offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t,
                        source_catalog_revision) == 16U,
               "commit revision offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t,
                        source_visible_index) == 20U,
               "commit source index offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t,
                        target_visible_index) == 22U,
               "commit target index offset");
_Static_assert(offsetof(app_ui_wallpaper_navigation_command_t,
                        direction) == 24U,
               "commit direction offset");
_Static_assert(sizeof(app_ui_wallpaper_committed_selection_t) == 16U,
               "selection ABI");
_Static_assert(sizeof(app_ui_wallpaper_navigation_receipt_t) == 40U,
               "receipt ABI");
_Static_assert(sizeof(app_ui_wallpaper_projection_state_t) == 24U,
               "projection ABI");
_Static_assert(sizeof(app_ui_wallpaper_navigation_query_state_t) == 32U,
               "query ABI");
_Static_assert(sizeof(app_ui_wallpaper_navigation_state_t) == 120U,
               "navigation state ABI");
_Static_assert(offsetof(app_ui_wallpaper_state_t, navigation) == 320U,
               "navigation append offset");
_Static_assert(sizeof(app_ui_wallpaper_state_t) == 440U,
               "Wallpaper state ABI size must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, carousel) == 0U,
               "Wallpaper carousel offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, playback_item_id) == 276U,
               "Wallpaper playback item offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t,
                        playback_request_sequence) == 280U,
               "Wallpaper playback sequence offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t,
                        playback_permission) == 284U,
               "Wallpaper playback permission offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, transfer_received_bytes) == 288U,
    "Wallpaper received-byte offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, transfer_total_bytes) == 292U,
    "Wallpaper total-byte offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, custom_capacity) == 296U,
               "Wallpaper custom-capacity offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, error_code) == 298U,
               "Wallpaper error offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, page) == 300U,
               "Wallpaper page offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, passkey_text) == 306U,
               "Wallpaper passkey offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, delete_state) == 313U,
               "Wallpaper delete-state offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, rebind_error_code) == 314U,
    "Wallpaper rebind error offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, rebind_state) == 316U,
    "Wallpaper rebind state offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, rebind_seconds_remaining) == 317U,
    "Wallpaper rebind countdown offset must remain exact");
_Static_assert(sizeof(app_ui_msg_t) == 464U,
               "UI message ABI size must remain exact");
_Static_assert(offsetof(app_ui_msg_t, version) == 0U,
               "UI message version offset must remain exact");
_Static_assert(offsetof(app_ui_msg_t, size) == 2U,
               "UI message size offset must remain exact");
_Static_assert(offsetof(app_ui_msg_t, app_id) == 4U,
               "UI message app offset must remain exact");
_Static_assert(offsetof(app_ui_msg_t, type) == 8U,
               "UI message type offset must remain exact");
_Static_assert(offsetof(app_ui_msg_t, sequence) == 12U,
               "UI message sequence offset must remain exact");
_Static_assert(offsetof(app_ui_msg_t, timestamp_ms) == 16U,
               "UI message timestamp offset must remain exact");
_Static_assert(offsetof(app_ui_msg_t, payload) == 24U,
               "UI message payload offset must remain exact");
_Static_assert(sizeof(app_ui_command_t) == 56U,
               "UI command ABI size must remain exact");
_Static_assert(offsetof(app_ui_command_t, version) == 0U,
               "UI command version offset must remain exact");
_Static_assert(offsetof(app_ui_command_t, size) == 2U,
               "UI command size offset must remain exact");
_Static_assert(offsetof(app_ui_command_t, app_id) == 4U,
               "UI command app offset must remain exact");
_Static_assert(offsetof(app_ui_command_t, type) == 8U,
               "UI command type offset must remain exact");
_Static_assert(offsetof(app_ui_command_t, sequence) == 12U,
               "UI command sequence offset must remain exact");
_Static_assert(offsetof(app_ui_command_t, timestamp_ms) == 16U,
               "UI command timestamp offset must remain exact");
_Static_assert(offsetof(app_ui_command_t, payload) == 24U,
               "UI command payload offset must remain exact");

static unsigned s_command_count;
static app_ui_command_t s_last_command;

static void command_handler(void *arg, esp_event_base_t base,
                            int32_t id, void *data)
{
    (void)arg;
    assert(base == APP_EVENTS);
    assert(id == APP_EVT_UI_COMMAND);
    assert(data != NULL);
    memcpy(&s_last_command, data, sizeof(s_last_command));
    ++s_command_count;
}

static app_ui_msg_t counter_message(uint32_t sequence, int32_t counter)
{
    app_ui_msg_t message =
        APP_UI_MSG_INITIALIZER(APP_ID_SYSTEM, APP_UI_STATE_DEMO_COUNTER);
    message.sequence = sequence;
    message.timestamp_ms = 1000U + sequence;
    message.payload.demo_counter.counter = counter;
    return message;
}

static void test_battery_is_a_typed_system_state(void)
{
    app_ui_msg_t message =
        APP_UI_MSG_INITIALIZER(APP_ID_SYSTEM, APP_UI_STATE_BATTERY);
    message.payload.battery.percent = 73;
    assert(message.type == APP_UI_STATE_BATTERY);
    assert(message.payload.battery.percent == 73);
}

static void test_lifecycle_is_idempotent_and_reentrant(void)
{
    fake_runtime_reset();
    assert(app_bridge_init() == ESP_OK);
    assert(app_bridge_init() == ESP_OK);
    assert(fake_queue_create_count() == 2U);
    assert(fake_event_loop_create_count() == 1U);

    assert(app_bridge_deinit() == ESP_OK);
    assert(fake_queue_delete_count() == 2U);
    assert(fake_event_loop_delete_count() == 1U);
    assert(app_bridge_deinit() == ESP_OK);

    assert(app_bridge_init() == ESP_OK);
    assert(fake_queue_create_count() == 4U);
    assert(fake_event_loop_create_count() == 2U);
    assert(app_bridge_deinit() == ESP_OK);
}

static void test_preexisting_event_loop_is_not_deleted(void)
{
    fake_runtime_reset();
    fake_event_loop_create_result(ESP_ERR_INVALID_STATE);
    assert(app_bridge_init() == ESP_OK);
    assert(app_bridge_deinit() == ESP_OK);
    assert(fake_event_loop_delete_count() == 0U);
}

static void test_failed_event_loop_creation_releases_queue(void)
{
    fake_runtime_reset();
    fake_event_loop_create_result(ESP_FAIL);
    assert(app_bridge_init() == ESP_FAIL);
    assert(fake_queue_create_count() == 2U);
    assert(fake_queue_delete_count() == 2U);
    assert(app_bridge_deinit() == ESP_OK);
}

static void test_navigation_queue_create_failure_releases_ui_queue(void)
{
    fake_runtime_reset();
    fake_queue_fail_create_after(1U);
    assert(app_bridge_init() == ESP_ERR_NO_MEM);
    assert(fake_queue_create_count() == 1U);
    assert(fake_queue_delete_count() == 1U);
    assert(fake_event_loop_create_count() == 0U);
    assert(app_bridge_deinit() == ESP_OK);

    fake_queue_fail_create_after(SIZE_MAX);
    assert(app_bridge_init() == ESP_OK);
    assert(fake_queue_create_count() == 3U);
    assert(fake_event_loop_create_count() == 1U);
    assert(app_bridge_deinit() == ESP_OK);
    assert(fake_queue_delete_count() == 3U);
}

static void test_wallpaper_navigation_digest_vectors(void)
{
    app_ui_wallpaper_navigation_command_t a = {
        .session_epoch = 1U,
        .source_item_id = 1U,
        .target_item_id = 2U,
        .source_catalog_revision = 1U,
        .source_visible_index = 0U,
        .target_visible_index = 1U,
        .direction = 1,
    };
    assert(app_wallpaper_navigation_payload_digest(&a) ==
           UINT32_C(0x6fee536a));
    app_ui_wallpaper_navigation_command_t b = {
        .session_epoch = UINT64_C(0x0102030405060708),
        .source_item_id = UINT32_C(0x11223344),
        .target_item_id = UINT32_C(0x55667788),
        .source_catalog_revision = UINT32_C(0x99aabbcc),
        .source_visible_index = UINT16_C(0x1234),
        .target_visible_index = UINT16_C(0xabcd),
        .direction = -1,
    };
    assert(app_wallpaper_navigation_payload_digest(&b) ==
           UINT32_C(0x7a121514));
    assert(app_wallpaper_navigation_payload_digest(NULL) == 0U);
}

static void test_wallpaper_navigation_payload_validation(void)
{
    app_ui_wallpaper_navigation_command_t payload = {
        .session_epoch = 7U,
        .source_item_id = 100U,
        .target_item_id = 101U,
        .source_catalog_revision = 9U,
        .source_visible_index = 0U,
        .target_visible_index = 1U,
        .direction = 1,
    };
    assert(app_wallpaper_navigation_command_payload_valid(&payload));
    assert(!app_wallpaper_navigation_command_payload_valid(NULL));

    app_ui_wallpaper_navigation_command_t invalid = payload;
    invalid.session_epoch = 0U;
    assert(!app_wallpaper_navigation_command_payload_valid(&invalid));
    invalid = payload;
    invalid.source_item_id = 0U;
    assert(!app_wallpaper_navigation_command_payload_valid(&invalid));
    invalid = payload;
    invalid.target_item_id = 0U;
    assert(!app_wallpaper_navigation_command_payload_valid(&invalid));
    invalid = payload;
    invalid.source_catalog_revision = 0U;
    assert(!app_wallpaper_navigation_command_payload_valid(&invalid));
    invalid = payload;
    invalid.source_visible_index = UINT16_MAX;
    assert(!app_wallpaper_navigation_command_payload_valid(&invalid));
    invalid = payload;
    invalid.target_visible_index = UINT16_MAX;
    assert(!app_wallpaper_navigation_command_payload_valid(&invalid));
    invalid = payload;
    invalid.direction = 0;
    assert(!app_wallpaper_navigation_command_payload_valid(&invalid));
    invalid = payload;
    invalid.direction = 2;
    assert(!app_wallpaper_navigation_command_payload_valid(&invalid));
    invalid = payload;
    invalid.reserved[6] = 1U;
    assert(!app_wallpaper_navigation_command_payload_valid(&invalid));
}

static app_ui_command_t navigation_command(
    app_ui_command_type_t type, uint32_t sequence)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.sequence = sequence;
    command.payload.wallpaper_navigation_session.session_epoch = 7U;
    if (type == APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT) {
        command.payload.wallpaper_navigation =
            (app_ui_wallpaper_navigation_command_t){
                .session_epoch = 7U,
                .source_item_id = 100U,
                .target_item_id = 101U,
                .source_catalog_revision = 9U,
                .source_visible_index = 0U,
                .target_visible_index = 1U,
                .direction = 1,
            };
    } else if (type ==
               APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS) {
        command.payload.wallpaper_navigation_status =
            (app_ui_wallpaper_navigation_status_command_t){
                .session_epoch = 7U,
                .request_sequence = 1U,
                .payload_digest = UINT32_C(0x1234),
                .query_nonce = 1U,
            };
    }
    return command;
}

static void test_wallpaper_navigation_lane_is_fifo_and_non_overwrite(void)
{
    fake_runtime_reset();
    app_ui_command_t command = navigation_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN, 0U);
    assert(app_wallpaper_navigation_enqueue(&command) ==
           ESP_ERR_INVALID_STATE);
    assert(app_bridge_init() == ESP_OK);
    app_ui_command_t expected[
        APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY] = {0};
    const app_ui_command_type_t types[
        APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY] = {
            APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN,
            APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT,
            APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS,
            APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END,
            APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT,
            APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN,
            APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS,
            APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END,
        };
    for (uint32_t i = 0U;
         i < APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY; ++i) {
        expected[i] = navigation_command(types[i], i + 1U);
        expected[i].timestamp_ms = UINT64_C(1000000) +
            (uint64_t)i * UINT64_C(101);
        if (types[i] ==
                APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN ||
            types[i] ==
                APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END) {
            expected[i].payload.wallpaper_navigation_session.session_epoch =
                UINT64_C(7000) + i;
        } else if (types[i] ==
                   APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT) {
            expected[i].payload.wallpaper_navigation.session_epoch =
                UINT64_C(8000) + i;
            expected[i].payload.wallpaper_navigation.source_item_id =
                100U + i;
            expected[i].payload.wallpaper_navigation.target_item_id =
                200U + i;
            expected[i].payload.wallpaper_navigation
                .source_catalog_revision = 300U + i;
            expected[i].payload.wallpaper_navigation
                .source_visible_index = (uint16_t)(10U + i);
            expected[i].payload.wallpaper_navigation
                .target_visible_index = (uint16_t)(20U + i);
            expected[i].payload.wallpaper_navigation.direction =
                (i & 1U) == 0U ? -1 : 1;
        } else {
            expected[i].payload.wallpaper_navigation_status.session_epoch =
                UINT64_C(9000) + i;
            expected[i].payload.wallpaper_navigation_status
                .request_sequence = 400U + i;
            expected[i].payload.wallpaper_navigation_status.payload_digest =
                UINT32_C(0x12340000) + i;
            expected[i].payload.wallpaper_navigation_status.query_nonce =
                500U + i;
        }
        assert(expected[i].version != 0U);
        assert(expected[i].size != 0U);
        assert(expected[i].type != APP_UI_CMD_NONE);
        assert(expected[i].timestamp_ms != 0U);
        assert(app_wallpaper_navigation_enqueue(&expected[i]) == ESP_OK);
    }
    command = expected[APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY - 1U];
    command.sequence = 99U;
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_NO_MEM);
    for (uint32_t i = 0U;
         i < APP_WALLPAPER_NAVIGATION_QUEUE_CAPACITY; ++i) {
        app_ui_command_t taken = {0};
        assert(app_wallpaper_navigation_take(&taken, 0U) == ESP_OK);
        assert(memcmp(&taken, &expected[i], sizeof(taken)) == 0);
    }
    assert(app_wallpaper_navigation_take(&command, 0U) == ESP_ERR_TIMEOUT);
    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, (app_ui_command_type_t)4);
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_INVALID_ARG);
    assert(app_bridge_deinit() == ESP_OK);
    assert(app_wallpaper_navigation_take(&command, 0U) ==
           ESP_ERR_INVALID_STATE);
}

static void test_wallpaper_navigation_lane_rejects_invalid_values(void)
{
    fake_runtime_reset();
    assert(app_bridge_init() == ESP_OK);
    app_ui_command_t command = navigation_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT, 1U);

    command.app_id = APP_ID_WEATHER;
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_INVALID_ARG);
    command = navigation_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT, 1U);
    command.version = 0U;
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_INVALID_ARG);
    command = navigation_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT, 1U);
    command.size = 0U;
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_INVALID_ARG);
    command = navigation_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT, 0U);
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_INVALID_ARG);
    command = navigation_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT, 1U);
    command.payload.wallpaper_navigation.reserved[0] = 1U;
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_INVALID_ARG);
    command = navigation_command(
        APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS, 0U);
    command.payload.wallpaper_navigation_status.query_nonce = 0U;
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_INVALID_ARG);
    command.payload.wallpaper_navigation_status.query_nonce = 1U;
    command.payload.wallpaper_navigation_status.reserved[0] = 1U;
    assert(app_wallpaper_navigation_enqueue(&command) == ESP_ERR_INVALID_ARG);
    assert(app_wallpaper_navigation_enqueue(NULL) == ESP_ERR_INVALID_ARG);
    assert(app_wallpaper_navigation_take(NULL, 0U) == ESP_ERR_INVALID_ARG);
    assert(app_bridge_deinit() == ESP_OK);
}

static void test_wallpaper_navigation_lane_preserves_protocol_order(void)
{
    fake_runtime_reset();
    assert(app_bridge_init() == ESP_OK);
    const app_ui_command_type_t types[] = {
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN,
        APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT,
        APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS,
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END,
    };
    for (size_t index = 0U; index < sizeof(types) / sizeof(types[0]);
         ++index) {
        app_ui_command_t command = navigation_command(
            types[index], types[index] ==
                APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT ? 1U : 0U);
        assert(app_wallpaper_navigation_enqueue(&command) == ESP_OK);
    }
    for (size_t index = 0U; index < sizeof(types) / sizeof(types[0]);
         ++index) {
        app_ui_command_t command = {0};
        assert(app_wallpaper_navigation_take(&command, 0U) == ESP_OK);
        assert(command.type == types[index]);
    }
    assert(app_bridge_deinit() == ESP_OK);
}

static void test_state_queue_is_fifo_and_rejects_newest_when_full(void)
{
    fake_runtime_reset();
    assert(app_bridge_init() == ESP_OK);

    for (uint32_t index = 0; index < APP_UI_QUEUE_CAPACITY; ++index) {
        app_ui_msg_t message = counter_message(index, (int32_t)index);
        assert(app_ui_post(&message) == ESP_OK);
    }
    app_ui_msg_t overflow = counter_message(999U, 999);
    assert(app_ui_post(&overflow) == ESP_ERR_NO_MEM);
    app_bridge_diagnostics_t diagnostics;
    assert(app_bridge_diagnostics_get(&diagnostics) == ESP_OK);
    assert(diagnostics.ui_posted == APP_UI_QUEUE_CAPACITY);
    assert(diagnostics.ui_dropped_full == 1U);

    for (uint32_t index = 0; index < APP_UI_QUEUE_CAPACITY; ++index) {
        app_ui_msg_t message;
        assert(app_ui_receive(&message, 0) == ESP_OK);
        assert(message.version == APP_UI_MSG_VERSION);
        assert(message.size == sizeof(message));
        assert(message.app_id == APP_ID_SYSTEM);
        assert(message.type == APP_UI_STATE_DEMO_COUNTER);
        assert(message.sequence == index);
        assert(message.payload.demo_counter.counter == (int32_t)index);
    }
    app_ui_msg_t empty;
    assert(app_ui_receive(&empty, 0) == ESP_ERR_TIMEOUT);
    assert(app_bridge_diagnostics_get(&diagnostics) == ESP_OK);
    assert(diagnostics.ui_received == APP_UI_QUEUE_CAPACITY);
    assert(app_bridge_deinit() == ESP_OK);
}

static void test_invalid_state_messages_are_rejected(void)
{
    fake_runtime_reset();
    app_ui_msg_t message = counter_message(1U, 7);
    assert(app_ui_post(&message) == ESP_ERR_INVALID_STATE);
    assert(app_bridge_init() == ESP_OK);

    message.version = 0;
    assert(app_ui_post(&message) == ESP_ERR_INVALID_ARG);
    message = counter_message(1U, 7);
    message.size = 0;
    assert(app_ui_post(&message) == ESP_ERR_INVALID_ARG);
    message = counter_message(1U, 7);
    message.app_id = APP_ID_COUNT;
    assert(app_ui_post(&message) == ESP_ERR_INVALID_ARG);
    message = counter_message(1U, 7);
    message.type = APP_UI_STATE_COUNT;
    assert(app_ui_post(&message) == ESP_ERR_INVALID_ARG);
    assert(app_ui_post(NULL) == ESP_ERR_INVALID_ARG);
    assert(app_ui_receive(NULL, 0) == ESP_ERR_INVALID_ARG);
    app_bridge_diagnostics_t diagnostics;
    assert(app_bridge_diagnostics_get(&diagnostics) == ESP_OK);
    assert(diagnostics.ui_invalid == 5U);
    assert(app_bridge_deinit() == ESP_OK);
}

static void test_ui_command_reaches_business_handler(void)
{
    fake_runtime_reset();
    s_command_count = 0;
    memset(&s_last_command, 0, sizeof(s_last_command));
    assert(app_bridge_init() == ESP_OK);
    assert(app_event_handler_register(
               APP_EVT_UI_COMMAND, command_handler, NULL) == ESP_OK);

    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WEATHER, APP_UI_CMD_REQUEST_STATE);
    command.sequence = 42U;
    command.timestamp_ms = 12345U;
    assert(app_ui_command_post(&command) == ESP_OK);
    assert(s_command_count == 1U);
    assert(s_last_command.version == APP_UI_COMMAND_VERSION);
    assert(s_last_command.size == sizeof(s_last_command));
    assert(s_last_command.app_id == APP_ID_WEATHER);
    assert(s_last_command.type == APP_UI_CMD_REQUEST_STATE);
    assert(s_last_command.sequence == 42U);

    command.version = 0;
    assert(app_ui_command_post(&command) == ESP_ERR_INVALID_ARG);
    assert(app_ui_command_post(NULL) == ESP_ERR_INVALID_ARG);
    app_bridge_diagnostics_t diagnostics;
    assert(app_bridge_diagnostics_get(&diagnostics) == ESP_OK);
    assert(diagnostics.command_invalid == 2U);
    assert(app_bridge_deinit() == ESP_OK);
}

static void test_weather_session_payload_uses_final_abi(void)
{
    app_ui_msg_t message =
        APP_UI_MSG_INITIALIZER(APP_ID_WEATHER, APP_UI_STATE_WEATHER);
    message.payload.weather.condition = 6U;
    message.payload.weather.status = APP_UI_WEATHER_STATUS_READY;
    message.payload.weather.temperature_c = -12;
    message.payload.weather.humidity_percent = 93U;
    message.payload.weather.hold_active = 1U;
    message.payload.weather.hold_percent = 42U;
    message.payload.weather.exit_requested = 0U;
    memcpy(message.payload.weather.name, "Snow",
           sizeof("Snow"));

    assert(message.version == APP_UI_MSG_VERSION);
    assert(message.payload.weather.condition == 6U);
    assert(message.payload.weather.status == APP_UI_WEATHER_STATUS_READY);
    assert(message.payload.weather.temperature_c == -12);
    assert(message.payload.weather.humidity_percent == 93U);
    assert(message.payload.weather.hold_active == 1U);
    assert(message.payload.weather.hold_percent == 42U);
    assert(message.payload.weather.exit_requested == 0U);
    assert(strcmp(message.payload.weather.name, "Snow") == 0);

    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WEATHER,
                                   APP_UI_CMD_REQUEST_STATE);
    assert(command.version == APP_UI_COMMAND_VERSION);
    assert(command.type == APP_UI_CMD_REQUEST_STATE);
}

static void test_wallpaper_payload_is_a_bounded_value_contract(void)
{
    app_ui_msg_t message =
        APP_UI_MSG_INITIALIZER(APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    app_ui_wallpaper_state_t *wallpaper = &message.payload.wallpaper;
    wallpaper->carousel.catalog_revision = 41U;
    wallpaper->carousel.total_count = 9U;
    wallpaper->custom_capacity = 12U;
    wallpaper->carousel.selected_item_id = UINT32_C(0x10203040);
    wallpaper->carousel.selected_visible_index = 5U;
    wallpaper->navigation.active_session_epoch = UINT64_C(0x1020304050607080);
    wallpaper->navigation.selection =
        (app_ui_wallpaper_committed_selection_t){
            .generation = 9U,
            .item_id = UINT32_C(0x10203040),
            .catalog_revision = 55U,
            .visible_index = 5U,
            .reason = APP_UI_WALLPAPER_SELECTION_NAVIGATION,
        };
    wallpaper->ble_lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE;
    wallpaper->ble_status = APP_UI_WALLPAPER_BLE_STATUS_READY;
    memcpy(wallpaper->passkey_text, "042731", sizeof("042731"));
    wallpaper->rebind_error_code = 0U;
    wallpaper->rebind_state = APP_UI_WALLPAPER_REBIND_PAIRING;
    wallpaper->rebind_seconds_remaining = 17U;
    wallpaper->transfer_received_bytes = 1234U;
    wallpaper->transfer_total_bytes = 434312U;
    wallpaper->error_code = 17U;
    wallpaper->carousel.current.valid = 1U;
    wallpaper->carousel.current.visible_index = 5U;
    app_ui_wallpaper_item_t *item = &wallpaper->carousel.current.item;
    item->item_id = 77U;
    item->kind = APP_UI_WALLPAPER_ITEM_CUSTOM;
    item->available = 1U;
    item->media_kind = APP_UI_WALLPAPER_MEDIA_ANIMATION;
    item->package_version = 1U;
    item->frame_count = 2U;
    item->duration_ticks = 200U;
    item->byte_length = 434312U;
    memcpy(item->name, "Custom", sizeof("Custom"));
    memcpy(item->blob_key, "wp_0000004d.bin",
           sizeof("wp_0000004d.bin"));

    assert(message.version == APP_UI_MSG_VERSION);
    assert(wallpaper->carousel.selected_item_id == UINT32_C(0x10203040));
    assert(wallpaper->carousel.selected_visible_index == 5U);
    assert(wallpaper->navigation.active_session_epoch ==
           UINT64_C(0x1020304050607080));
    assert(wallpaper->navigation.selection.item_id ==
           UINT32_C(0x10203040));
    assert(strcmp(wallpaper->passkey_text, "042731") == 0);
    assert(wallpaper->rebind_error_code == 0U);
    assert(wallpaper->rebind_state ==
           APP_UI_WALLPAPER_REBIND_PAIRING);
    assert(wallpaper->rebind_seconds_remaining == 17U);
    assert(strcmp(item->name, "Custom") == 0);
    assert(strcmp(item->blob_key, "wp_0000004d.bin") == 0);
    assert(item->media_kind ==
           APP_UI_WALLPAPER_MEDIA_ANIMATION);
    assert(item->package_version == 1U);
    assert(item->frame_count == 2U);
    assert(item->duration_ticks == 200U);
    assert(item->byte_length == 434312U);

    app_ui_command_t playback = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    app_ui_command_t catalog = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    app_ui_command_t radio_start = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_RADIO_START);
    app_ui_command_t radio_stop = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_RADIO_STOP);
    playback.payload.wallpaper_item.item_id = UINT32_C(0x10203040);
    assert(playback.payload.wallpaper_item.item_id ==
           UINT32_C(0x10203040));
    assert(catalog.type == APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    assert(radio_start.type == APP_UI_CMD_WALLPAPER_RADIO_START);
    assert(radio_stop.type == APP_UI_CMD_WALLPAPER_RADIO_STOP);
}

static void test_wallpaper_payload_round_trips_through_real_queue(void)
{
    fake_runtime_reset();
    assert(app_bridge_init() == ESP_OK);
    app_ui_msg_t sent =
        APP_UI_MSG_INITIALIZER(APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    sent.sequence = 99U;
    sent.timestamp_ms = UINT64_C(123456789);
    sent.payload.wallpaper.carousel.catalog_revision = 55U;
    sent.payload.wallpaper.carousel.total_count = 5U;
    sent.payload.wallpaper.custom_capacity = 8U;
    sent.payload.wallpaper.carousel.selected_item_id = 70001U;
    sent.payload.wallpaper.carousel.selected_visible_index = 4U;
    sent.payload.wallpaper.navigation.selection.item_id = 70001U;
    sent.payload.wallpaper.navigation.selection.visible_index = 4U;
    sent.payload.wallpaper.navigation.selection.catalog_revision = 55U;
    sent.payload.wallpaper.navigation.selection.generation = 3U;
    sent.payload.wallpaper.rebind_error_code = 10U;
    sent.payload.wallpaper.rebind_state =
        APP_UI_WALLPAPER_REBIND_TERMINAL;
    sent.payload.wallpaper.rebind_seconds_remaining = 0U;
    sent.payload.wallpaper.carousel.current.valid = 1U;
    sent.payload.wallpaper.carousel.current.visible_index = 4U;
    app_ui_wallpaper_item_t *sent_item =
        &sent.payload.wallpaper.carousel.current.item;
    sent_item->item_id = 70001U;
    sent_item->kind =
        APP_UI_WALLPAPER_ITEM_CUSTOM;
    sent_item->available = 1U;
    sent_item->media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    sent_item->package_version = 1U;
    sent_item->frame_count = 2U;
    sent_item->duration_ticks = 200U;
    sent_item->byte_length = 434312U;
    memcpy(sent_item->name,
           "Round trip", sizeof("Round trip"));
    memcpy(sent_item->blob_key,
           "wp_00011171.bin", sizeof("wp_00011171.bin"));

    assert(app_ui_post(&sent) == ESP_OK);
    app_ui_msg_t received;
    memset(&received, 0xa5, sizeof(received));
    assert(app_ui_receive(&received, 0U) == ESP_OK);
    assert(memcmp(&received, &sent, sizeof(sent)) == 0);
    assert(app_bridge_deinit() == ESP_OK);
}

static void test_reserved_command_holes_are_invalid(void)
{
    fake_runtime_reset();
    assert(app_bridge_init() == ESP_OK);
    for (int value = 4; value <= 6; ++value) {
        app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
            APP_ID_WALLPAPER, (app_ui_command_type_t)value);
        assert(app_ui_command_post(&command) == ESP_ERR_INVALID_ARG);
    }
    assert(APP_UI_CMD_WALLPAPER_CORRUPT == 24);
    assert(APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN == 28);
    assert(APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END == 29);
    assert(APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT == 30);
    assert(APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS == 31);
    assert(APP_UI_CMD_WALLPAPER_REBIND_CANCEL == 32);
    assert(APP_UI_CMD_COUNT == 33);
    assert(app_bridge_deinit() == ESP_OK);
}

static void test_latest_value_snapshots_overwrite_without_queueing(void)
{
    fake_runtime_reset();
    assert(app_bridge_init() == ESP_OK);

    app_motion_t motion_out = {0};
    app_battery_t battery_out = {0};
    assert(app_snapshot_motion_get(&motion_out) == ESP_ERR_NOT_FOUND);
    assert(app_snapshot_battery_get(&battery_out) == ESP_ERR_NOT_FOUND);

    const app_motion_t first = {
        .accel_x = 1.0f,
        .gyro_z = 2.0f,
        .timestamp_ms = 10U,
    };
    const app_motion_t latest = {
        .accel_x = 3.0f,
        .gyro_z = 4.0f,
        .timestamp_ms = 20U,
    };
    assert(app_snapshot_motion_publish(&first) == ESP_OK);
    assert(app_snapshot_motion_publish(&latest) == ESP_OK);
    assert(app_snapshot_motion_get(&motion_out) == ESP_OK);
    assert(memcmp(&motion_out, &latest, sizeof(latest)) == 0);

    const app_battery_t battery = {
        .percent = 73,
        .timestamp_ms = 30U,
    };
    assert(app_snapshot_battery_publish(&battery) == ESP_OK);
    assert(app_snapshot_battery_get(&battery_out) == ESP_OK);
    assert(memcmp(&battery_out, &battery, sizeof(battery)) == 0);
    assert(app_bridge_deinit() == ESP_OK);
}

int main(void)
{
    test_battery_is_a_typed_system_state();
    test_lifecycle_is_idempotent_and_reentrant();
    test_preexisting_event_loop_is_not_deleted();
    test_failed_event_loop_creation_releases_queue();
    test_navigation_queue_create_failure_releases_ui_queue();
    test_wallpaper_navigation_digest_vectors();
    test_wallpaper_navigation_payload_validation();
    test_wallpaper_navigation_lane_is_fifo_and_non_overwrite();
    test_wallpaper_navigation_lane_rejects_invalid_values();
    test_wallpaper_navigation_lane_preserves_protocol_order();
    test_state_queue_is_fifo_and_rejects_newest_when_full();
    test_invalid_state_messages_are_rejected();
    test_ui_command_reaches_business_handler();
    test_weather_session_payload_uses_final_abi();
    test_wallpaper_payload_is_a_bounded_value_contract();
    test_wallpaper_payload_round_trips_through_real_queue();
    test_reserved_command_holes_are_invalid();
    test_latest_value_snapshots_overwrite_without_queueing();
    puts("EEBADGE_APP_BRIDGE_HOST_OK fifo=1 snapshots=latest reinit=1 command=1");
    return 0;
}
