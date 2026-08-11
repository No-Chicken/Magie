#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_events.h"
#include "eebadge/events/app_event_ids.h"
#include "eebadge/events/ui_command.h"
#include "eebadge/events/ui_state.h"
#include "fake_runtime.h"

_Static_assert(APP_UI_MSG_VERSION == 10U,
               "Wallpaper rebind message ABI must be version 10");
_Static_assert(APP_UI_COMMAND_VERSION == 6U,
               "Animated wallpaper command ABI must be version 6");
_Static_assert(APP_EVT_SETTINGS_CHANGED > APP_EVT_UI_COMMAND,
               "Settings changes must remain a typed notification");
_Static_assert(APP_UI_WALLPAPER_PAGE_ITEMS == 4U,
               "Wallpaper pages must remain bounded");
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
_Static_assert(sizeof(app_ui_wallpaper_item_t) == 80U,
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
_Static_assert(offsetof(app_ui_wallpaper_item_t, name) == 16U,
               "Wallpaper item name offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_item_t, blob_key) == 48U,
               "Wallpaper item blob-key offset must remain exact");
_Static_assert(sizeof(app_ui_wallpaper_state_t) == 380U,
               "Wallpaper state ABI size must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, selected_item_id) == 0U,
               "Wallpaper selection offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, playback_item_id) == 4U,
               "Wallpaper playback item offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t,
                        playback_request_sequence) == 8U,
               "Wallpaper playback sequence offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t,
                        playback_permission) == 12U,
               "Wallpaper playback permission offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, transfer_received_bytes) == 16U,
    "Wallpaper received-byte offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, transfer_total_bytes) == 20U,
    "Wallpaper total-byte offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, total_count) == 24U,
               "Wallpaper total-count offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, custom_capacity) == 26U,
               "Wallpaper custom-capacity offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, page_offset) == 28U,
               "Wallpaper page offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, error_code) == 30U,
               "Wallpaper error offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, item_count) == 32U,
               "Wallpaper item-count offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, page) == 33U,
               "Wallpaper page offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, hold_active) == 34U,
               "Wallpaper hold-active offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, hold_percent) == 35U,
               "Wallpaper hold-percent offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, exit_requested) == 36U,
               "Wallpaper exit offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, ble_lifecycle) == 37U,
               "Wallpaper BLE lifecycle offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, ble_status) == 38U,
               "Wallpaper BLE status offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, passkey_text) == 39U,
               "Wallpaper passkey offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, items) == 48U,
               "Wallpaper items offset must remain exact");
_Static_assert(offsetof(app_ui_wallpaper_state_t, delete_state) == 368U,
               "Wallpaper delete-state offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, focused_visible_index) == 370U,
    "Wallpaper focused index offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t,
             transition_target_visible_index) == 372U,
    "Wallpaper transition target offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, transition_direction) == 374U,
    "Wallpaper transition direction offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, transition_active) == 375U,
    "Wallpaper transition-active offset must remain exact");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, rebind_error_code) == 376U,
    "Wallpaper rebind error must append after v9 fields");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, rebind_state) == 378U,
    "Wallpaper rebind state must append after its error");
_Static_assert(
    offsetof(app_ui_wallpaper_state_t, rebind_seconds_remaining) == 379U,
    "Wallpaper rebind countdown must append after its state");
_Static_assert(sizeof(app_ui_msg_t) == 408U,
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
_Static_assert(sizeof(app_ui_command_t) == 32U,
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
_Static_assert(
    offsetof(app_ui_command_t, payload.wallpaper_select.item_id) == 24U,
    "Wallpaper selection command offset must remain exact");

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
    assert(app_events_init() == ESP_OK);
    assert(app_events_init() == ESP_OK);
    assert(fake_queue_create_count() == 1U);
    assert(fake_event_loop_create_count() == 1U);

    assert(app_events_deinit() == ESP_OK);
    assert(fake_queue_delete_count() == 1U);
    assert(fake_event_loop_delete_count() == 1U);
    assert(app_events_deinit() == ESP_OK);

    assert(app_events_init() == ESP_OK);
    assert(fake_queue_create_count() == 2U);
    assert(fake_event_loop_create_count() == 2U);
    assert(app_events_deinit() == ESP_OK);
}

static void test_preexisting_event_loop_is_not_deleted(void)
{
    fake_runtime_reset();
    fake_event_loop_create_result(ESP_ERR_INVALID_STATE);
    assert(app_events_init() == ESP_OK);
    assert(app_events_deinit() == ESP_OK);
    assert(fake_event_loop_delete_count() == 0U);
}

static void test_failed_event_loop_creation_releases_queue(void)
{
    fake_runtime_reset();
    fake_event_loop_create_result(ESP_FAIL);
    assert(app_events_init() == ESP_FAIL);
    assert(fake_queue_create_count() == 1U);
    assert(fake_queue_delete_count() == 1U);
    assert(app_events_deinit() == ESP_OK);
}

static void test_state_queue_is_fifo_and_rejects_newest_when_full(void)
{
    fake_runtime_reset();
    assert(app_events_init() == ESP_OK);

    for (uint32_t index = 0; index < APP_UI_QUEUE_CAPACITY; ++index) {
        app_ui_msg_t message = counter_message(index, (int32_t)index);
        assert(app_ui_post(&message) == ESP_OK);
    }
    app_ui_msg_t overflow = counter_message(999U, 999);
    assert(app_ui_post(&overflow) == ESP_ERR_NO_MEM);
    app_events_diagnostics_t diagnostics;
    assert(app_events_diagnostics_get(&diagnostics) == ESP_OK);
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
    assert(app_events_diagnostics_get(&diagnostics) == ESP_OK);
    assert(diagnostics.ui_received == APP_UI_QUEUE_CAPACITY);
    assert(app_events_deinit() == ESP_OK);
}

static void test_invalid_state_messages_are_rejected(void)
{
    fake_runtime_reset();
    app_ui_msg_t message = counter_message(1U, 7);
    assert(app_ui_post(&message) == ESP_ERR_INVALID_STATE);
    assert(app_events_init() == ESP_OK);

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
    app_events_diagnostics_t diagnostics;
    assert(app_events_diagnostics_get(&diagnostics) == ESP_OK);
    assert(diagnostics.ui_invalid == 5U);
    assert(app_events_deinit() == ESP_OK);
}

static void test_ui_command_reaches_business_handler(void)
{
    fake_runtime_reset();
    s_command_count = 0;
    memset(&s_last_command, 0, sizeof(s_last_command));
    assert(app_events_init() == ESP_OK);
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
    app_events_diagnostics_t diagnostics;
    assert(app_events_diagnostics_get(&diagnostics) == ESP_OK);
    assert(diagnostics.command_invalid == 2U);
    assert(app_events_deinit() == ESP_OK);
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
    wallpaper->total_count = 9U;
    wallpaper->custom_capacity = 12U;
    wallpaper->page_offset = 4U;
    wallpaper->item_count = APP_UI_WALLPAPER_PAGE_ITEMS;
    wallpaper->selected_item_id = UINT32_C(0x10203040);
    wallpaper->focused_visible_index = 5U;
    wallpaper->transition_target_visible_index = 6U;
    wallpaper->transition_direction = 1;
    wallpaper->transition_active = 1U;
    wallpaper->ble_lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE;
    wallpaper->ble_status = APP_UI_WALLPAPER_BLE_STATUS_READY;
    memcpy(wallpaper->passkey_text, "042731", sizeof("042731"));
    wallpaper->rebind_error_code = 0U;
    wallpaper->rebind_state = APP_UI_WALLPAPER_REBIND_PAIRING;
    wallpaper->rebind_seconds_remaining = 17U;
    wallpaper->transfer_received_bytes = 1234U;
    wallpaper->transfer_total_bytes = 434312U;
    wallpaper->error_code = 17U;
    wallpaper->items[0].item_id = 77U;
    wallpaper->items[0].kind = APP_UI_WALLPAPER_ITEM_CUSTOM;
    wallpaper->items[0].available = 1U;
    wallpaper->items[0].media_kind = APP_UI_WALLPAPER_MEDIA_ANIMATION;
    wallpaper->items[0].package_version = 1U;
    wallpaper->items[0].frame_count = 2U;
    wallpaper->items[0].duration_ticks = 200U;
    memcpy(wallpaper->items[0].name, "Custom", sizeof("Custom"));
    memcpy(wallpaper->items[0].blob_key, "wp_0000004d.bin",
           sizeof("wp_0000004d.bin"));

    assert(message.version == APP_UI_MSG_VERSION);
    assert(wallpaper->selected_item_id == UINT32_C(0x10203040));
    assert(wallpaper->focused_visible_index == 5U);
    assert(wallpaper->transition_target_visible_index == 6U);
    assert(wallpaper->transition_direction == 1);
    assert(wallpaper->transition_active == 1U);
    assert(strcmp(wallpaper->passkey_text, "042731") == 0);
    assert(wallpaper->rebind_error_code == 0U);
    assert(wallpaper->rebind_state ==
           APP_UI_WALLPAPER_REBIND_PAIRING);
    assert(wallpaper->rebind_seconds_remaining == 17U);
    assert(strcmp(wallpaper->items[0].name, "Custom") == 0);
    assert(strcmp(wallpaper->items[0].blob_key, "wp_0000004d.bin") == 0);
    assert(wallpaper->items[0].media_kind ==
           APP_UI_WALLPAPER_MEDIA_ANIMATION);
    assert(wallpaper->items[0].package_version == 1U);
    assert(wallpaper->items[0].frame_count == 2U);
    assert(wallpaper->items[0].duration_ticks == 200U);

    app_ui_command_t select = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_SELECT);
    select.payload.wallpaper_select.item_id = UINT32_C(0x10203040);
    assert(select.version == APP_UI_COMMAND_VERSION);
    assert(select.payload.wallpaper_select.item_id ==
           UINT32_C(0x10203040));

    app_ui_command_t next = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_NEXT_PAGE);
    app_ui_command_t previous = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE);
    app_ui_command_t playback = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    playback.payload.wallpaper_item.item_id = UINT32_C(0x10203040);
    assert(next.type == APP_UI_CMD_WALLPAPER_NEXT_PAGE);
    assert(previous.type == APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE);
    assert(playback.payload.wallpaper_item.item_id ==
           UINT32_C(0x10203040));
}

static void test_wallpaper_payload_round_trips_through_real_queue(void)
{
    fake_runtime_reset();
    assert(app_events_init() == ESP_OK);
    app_ui_msg_t sent =
        APP_UI_MSG_INITIALIZER(APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    sent.sequence = 99U;
    sent.timestamp_ms = UINT64_C(123456789);
    sent.payload.wallpaper.total_count = 5U;
    sent.payload.wallpaper.custom_capacity = 8U;
    sent.payload.wallpaper.page_offset = 4U;
    sent.payload.wallpaper.item_count = 1U;
    sent.payload.wallpaper.selected_item_id = 70001U;
    sent.payload.wallpaper.rebind_error_code = 10U;
    sent.payload.wallpaper.rebind_state =
        APP_UI_WALLPAPER_REBIND_TERMINAL;
    sent.payload.wallpaper.rebind_seconds_remaining = 0U;
    sent.payload.wallpaper.items[0].item_id = 70001U;
    sent.payload.wallpaper.items[0].kind =
        APP_UI_WALLPAPER_ITEM_CUSTOM;
    sent.payload.wallpaper.items[0].available = 1U;
    sent.payload.wallpaper.items[0].media_kind =
        APP_UI_WALLPAPER_MEDIA_ANIMATION;
    sent.payload.wallpaper.items[0].package_version = 1U;
    sent.payload.wallpaper.items[0].frame_count = 2U;
    sent.payload.wallpaper.items[0].duration_ticks = 200U;
    memcpy(sent.payload.wallpaper.items[0].name,
           "Round trip", sizeof("Round trip"));
    memcpy(sent.payload.wallpaper.items[0].blob_key,
           "wp_00011171.bin", sizeof("wp_00011171.bin"));

    assert(app_ui_post(&sent) == ESP_OK);
    app_ui_msg_t received;
    memset(&received, 0xa5, sizeof(received));
    assert(app_ui_receive(&received, 0U) == ESP_OK);
    assert(memcmp(&received, &sent, sizeof(sent)) == 0);
    assert(app_events_deinit() == ESP_OK);
}

int main(void)
{
    test_battery_is_a_typed_system_state();
    test_lifecycle_is_idempotent_and_reentrant();
    test_preexisting_event_loop_is_not_deleted();
    test_failed_event_loop_creation_releases_queue();
    test_state_queue_is_fifo_and_rejects_newest_when_full();
    test_invalid_state_messages_are_rejected();
    test_ui_command_reaches_business_handler();
    test_weather_session_payload_uses_final_abi();
    test_wallpaper_payload_is_a_bounded_value_contract();
    test_wallpaper_payload_round_trips_through_real_queue();
    puts("EEBADGE_APP_EVENTS_HOST_OK fifo=1 full=reject_newest reinit=1 command=1");
    return 0;
}
