#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_events.h"
#include "eebadge/events/app_event_ids.h"
#include "eebadge/events/ui_command.h"
#include "eebadge/events/ui_state.h"
#include "fake_runtime.h"

_Static_assert(APP_UI_MSG_VERSION == 5U,
               "Weather hold message ABI must be version 5");
_Static_assert(APP_UI_COMMAND_VERSION == 3U,
               "Final Weather command ABI must be version 3");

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

    assert(message.version == 5U);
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
    assert(command.version == 3U);
    assert(command.type == APP_UI_CMD_REQUEST_STATE);
}

int main(void)
{
    test_lifecycle_is_idempotent_and_reentrant();
    test_preexisting_event_loop_is_not_deleted();
    test_failed_event_loop_creation_releases_queue();
    test_state_queue_is_fifo_and_rejects_newest_when_full();
    test_invalid_state_messages_are_rejected();
    test_ui_command_reaches_business_handler();
    test_weather_session_payload_uses_final_abi();
    puts("EEBADGE_APP_EVENTS_HOST_OK fifo=1 full=reject_newest reinit=1 command=1");
    return 0;
}
