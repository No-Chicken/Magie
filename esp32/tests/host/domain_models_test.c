#include <assert.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "codex_usage_cache.h"
#include "codex_usage_format.h"
#include "codex_usage_service_fake.h"
#include "codex_usage_state.h"
#include "pomodoro_state.h"
#include "task_codex_usage.h"
#include "task_pomodoro.h"
#include "task_wallpaper.h"
#include "task_weather.h"
#include "wallpaper_repository.h"
#include "wallpaper_state.h"
#include "weather_cache.h"
#include "weather_content.h"
#include "weather_service_random.h"
#include "weather_scene.h"
#include "weather_state.h"

_Static_assert(
    sizeof(((task_wallpaper_t *)0)->catalog_epoch) == sizeof(uint64_t),
    "Wallpaper catalog epoch must be 64-bit");
_Static_assert(
    sizeof(((task_wallpaper_t *)0)->radio_epoch) == sizeof(uint64_t),
    "Wallpaper radio epoch must be 64-bit");

typedef struct {
    const uint32_t *values;
    size_t count;
    size_t index;
} random_sequence_t;

typedef struct {
    const char *name;
    const char *weather_code;
    weather_icon_t icon;
    int16_t temperature_min;
    int16_t temperature_max;
    uint8_t humidity_min;
    uint8_t humidity_max;
    uint8_t wind_level_min;
    uint8_t wind_level_max;
} weather_random_expectation_t;

typedef struct {
    size_t provider_calls;
    size_t draws_in_call;
} counting_random_t;

static uint32_t sequence_next(void *context)
{
    random_sequence_t *sequence = context;
    assert(sequence->index < sequence->count);
    return sequence->values[sequence->index++];
}

static uint32_t counting_next(void *context)
{
    enum { WEATHER_RANDOM_DRAWS_PER_SNAPSHOT = 30U };
    counting_random_t *counting = context;
    if (counting->draws_in_call == 0U) {
        ++counting->provider_calls;
    }
    ++counting->draws_in_call;
    if (counting->draws_in_call == WEATHER_RANDOM_DRAWS_PER_SNAPSHOT) {
        counting->draws_in_call = 0U;
    }
    return counting->draws_in_call == 1U
               ? (uint32_t)(counting->provider_calls - 1U)
               : 0U;
}

static void test_weather_random_provider_generates_each_condition(void)
{
    static const weather_random_expectation_t EXPECTATIONS[] = {
        {"Sunny", "100", WEATHER_ICON_SUN, 20, 36, 30U, 60U, 1U, 3U},
        {"Cloudy", "101", WEATHER_ICON_CLOUD, 15, 30, 45U, 75U, 1U, 4U},
        {"Overcast", "104", WEATHER_ICON_OVERCAST, 10, 26, 55U, 85U, 1U, 4U},
        {"Rain", "305", WEATHER_ICON_RAIN, 8, 24, 70U, 98U, 2U, 5U},
        {"Thunder", "302", WEATHER_ICON_THUNDER, 15, 30, 65U, 95U, 4U, 8U},
        {"Snow", "400", WEATHER_ICON_SNOW, -15, 3, 65U, 95U, 1U, 5U},
        {"Haze", "501", WEATHER_ICON_FOG_HAZE_SAND, 5, 30, 45U, 85U, 0U, 3U},
        {"Unknown", "999", WEATHER_ICON_UNKNOWN, 0, 35, 30U, 90U, 0U, 5U},
    };

    for (size_t index = 0; index < sizeof(EXPECTATIONS) / sizeof(EXPECTATIONS[0]);
         ++index) {
        uint32_t values[32] = {0U};
        random_sequence_t sequence = {
            .values = values,
            .count = sizeof(values) / sizeof(values[0]),
            .index = 0U,
        };
        weather_random_source_t random = {
            .next_u32 = sequence_next,
            .context = &sequence,
        };
        weather_snapshot_t snapshot;
        uint8_t wind_level = 0U;
        const weather_random_expectation_t *expectation = &EXPECTATIONS[index];

        values[0] = (uint32_t)index;
        assert(weather_random_provider_fetch(&random, &snapshot));
        assert(strcmp(snapshot.weather, expectation->name) == 0);
        assert(strcmp(snapshot.weather_code, expectation->weather_code) == 0);
        assert(weather_icon_from_code(snapshot.weather_code) == expectation->icon);
        assert(snapshot.temperature >= expectation->temperature_min);
        assert(snapshot.temperature <= expectation->temperature_max);
        assert(snapshot.has_feels_like);
        assert(abs(snapshot.feels_like - snapshot.temperature) <= 3);
        assert(snapshot.has_humidity);
        assert(snapshot.humidity >= expectation->humidity_min);
        assert(snapshot.humidity <= expectation->humidity_max);
        assert(sscanf(snapshot.wind_power, "Level %hhu", &wind_level) == 1);
        assert(wind_level >= expectation->wind_level_min);
        assert(wind_level <= expectation->wind_level_max);
        assert(strcmp(snapshot.province, "Generated") == 0);
        assert(strcmp(snapshot.city, "Current weather") == 0);
        assert(strcmp(snapshot.report_time, "Updated now") == 0);
        assert(strstr(snapshot.province, "Offline Demo") == NULL);
        assert(strstr(snapshot.city, "Scene") == NULL);
        assert(strstr(snapshot.report_time, "2026-07-25") == NULL);
        for (size_t day = 0U; day < WEATHER_DAY_COUNT; ++day) {
            assert(snapshot.days[day].date[0] != '\0');
            assert(snapshot.days[day].week[0] != '\0');
            assert(snapshot.days[day].temp_min <= snapshot.days[day].temp_max);
            assert(snapshot.days[day].weather_day[0] != '\0');
            assert(snapshot.days[day].weather_night[0] != '\0');
            assert(snapshot.days[day].wind_direction[0] != '\0');
            assert(snapshot.days[day].wind_power[0] != '\0');
        }
    }
}

static void test_weather_theme_is_derived_from_condition(void)
{
    assert(weather_theme_from_icon(WEATHER_ICON_UNKNOWN) ==
           WEATHER_THEME_NEUTRAL);
    assert(weather_theme_from_icon(WEATHER_ICON_SUN) ==
           WEATHER_THEME_SUNNY_WARM);
    assert(weather_theme_from_icon(WEATHER_ICON_CLOUD) ==
           WEATHER_THEME_CLOUDY);
    assert(weather_theme_from_icon(WEATHER_ICON_OVERCAST) ==
           WEATHER_THEME_CLOUDY);
    assert(weather_theme_from_icon(WEATHER_ICON_RAIN) ==
           WEATHER_THEME_RAINY);
    assert(weather_theme_from_icon(WEATHER_ICON_THUNDER) ==
           WEATHER_THEME_RAINY);
    assert(weather_theme_from_icon(WEATHER_ICON_SNOW) ==
           WEATHER_THEME_SNOWY_COLD);
    assert(weather_theme_from_icon(WEATHER_ICON_FOG_HAZE_SAND) ==
           WEATHER_THEME_HAZE);
}

static void test_weather_cache_is_atomic_and_bounded(void)
{
    const uint32_t values[32] = {0U};
    random_sequence_t sequence = {
        .values = values,
        .count = sizeof(values) / sizeof(values[0]),
        .index = 0U,
    };
    const weather_random_source_t random = {
        .next_u32 = sequence_next,
        .context = &sequence,
    };
    weather_cache_t cache;
    weather_snapshot_t snapshot;
    assert(weather_random_provider_fetch(&random, &snapshot));
    weather_cache_init(&cache);
    assert(!weather_cache_has_data(&cache));
    assert(weather_cache_store(&cache, &snapshot, 1000U));
    assert(weather_cache_has_data(&cache));
    assert(weather_cache_is_fresh(
        &cache, 1000U + WEATHER_CACHE_TTL_MS - 1U));
    assert(!weather_cache_is_fresh(
        &cache, 1000U + WEATHER_CACHE_TTL_MS));
}

static void test_pomodoro_state_machine_and_duration_setting(void)
{
    pomodoro_state_t state;
    pomodoro_state_init(&state, 100U);
    assert(state.phase == POMODORO_PHASE_FOCUS);
    assert(state.remaining_ms == POMODORO_FOCUS_MS);
    assert(pomodoro_state_set_phase_duration(
        &state, POMODORO_PHASE_FOCUS, 60000U, 200U));
    assert(state.remaining_ms == 60000U);
    assert(pomodoro_state_toggle_running(&state, 300U));
    assert(pomodoro_state_advance(&state, 30300U));
    assert(state.remaining_ms == 30000U);
    assert(pomodoro_state_pause(&state, 40300U));
    assert(!state.running);
    assert(state.remaining_ms == 20000U);
    assert(pomodoro_state_reset(&state, 40400U));
    assert(state.remaining_ms == 60000U);
}

static void complete_pomodoro_phase(
    pomodoro_state_t *state, uint64_t *now_ms)
{
    assert(state != NULL);
    assert(now_ms != NULL);
    assert(!state->running);
    assert(state->remaining_ms > 0U);
    assert(pomodoro_state_toggle_running(state, *now_ms));
    *now_ms += state->remaining_ms;
    assert(pomodoro_state_advance(state, *now_ms));
    assert(!state->running);
}

static void test_pomodoro_phase_duration_and_ordinal_matrix(void)
{
    pomodoro_state_t state;
    uint64_t now_ms = 10U;

    pomodoro_state_init(&state, now_ms);
    assert(state.phase == POMODORO_PHASE_FOCUS);
    assert(state.focus_ordinal == 1U);
    assert(!state.running);
    assert(pomodoro_state_set_phase_duration(
        &state, POMODORO_PHASE_FOCUS, 1U * 1000U, ++now_ms));
    assert(pomodoro_state_set_phase_duration(
        &state, POMODORO_PHASE_SHORT_BREAK, 1500U * 1000U, ++now_ms));
    assert(pomodoro_state_set_phase_duration(
        &state, POMODORO_PHASE_LONG_BREAK, 5999U * 1000U, ++now_ms));
    assert(state.phase == POMODORO_PHASE_FOCUS);
    assert(state.duration_ms == 1U * 1000U);
    assert(state.remaining_ms == 1U * 1000U);
    assert(pomodoro_state_configured_duration(
               &state, POMODORO_PHASE_FOCUS) == 1U * 1000U);
    assert(pomodoro_state_configured_duration(
               &state, POMODORO_PHASE_SHORT_BREAK) == 1500U * 1000U);
    assert(pomodoro_state_configured_duration(
               &state, POMODORO_PHASE_LONG_BREAK) == 5999U * 1000U);

    complete_pomodoro_phase(&state, &now_ms);
    assert(state.phase == POMODORO_PHASE_SHORT_BREAK);
    assert(state.focus_ordinal == 1U);
    assert(state.duration_ms == 1500U * 1000U);
    complete_pomodoro_phase(&state, &now_ms);
    assert(state.phase == POMODORO_PHASE_FOCUS);
    assert(state.focus_ordinal == 2U);
    assert(state.duration_ms == 1U * 1000U);

    complete_pomodoro_phase(&state, &now_ms);
    assert(state.phase == POMODORO_PHASE_SHORT_BREAK);
    assert(state.focus_ordinal == 2U);
    complete_pomodoro_phase(&state, &now_ms);
    assert(state.phase == POMODORO_PHASE_FOCUS);
    assert(state.focus_ordinal == 3U);

    complete_pomodoro_phase(&state, &now_ms);
    assert(state.phase == POMODORO_PHASE_SHORT_BREAK);
    assert(state.focus_ordinal == 3U);
    complete_pomodoro_phase(&state, &now_ms);
    assert(state.phase == POMODORO_PHASE_FOCUS);
    assert(state.focus_ordinal == 4U);

    complete_pomodoro_phase(&state, &now_ms);
    assert(state.phase == POMODORO_PHASE_LONG_BREAK);
    assert(state.focus_ordinal == 4U);
    assert(state.duration_ms == 5999U * 1000U);
    complete_pomodoro_phase(&state, &now_ms);
    assert(state.phase == POMODORO_PHASE_FOCUS);
    assert(state.focus_ordinal == 1U);
    assert(state.duration_ms == 1U * 1000U);
}

static void test_pomodoro_start_pause_reset_and_current_phase_update(void)
{
    pomodoro_state_t state;

    pomodoro_state_init(&state, 0U);
    assert(pomodoro_state_set_phase_duration(
        &state, POMODORO_PHASE_FOCUS, 1000U, 10U));
    assert(pomodoro_state_toggle_running(&state, 20U));
    assert(state.running);
    assert(pomodoro_state_advance(&state, 520U));
    assert(state.remaining_ms == 500U);
    assert(pomodoro_state_pause(&state, 620U));
    assert(!state.running);
    assert(state.remaining_ms == 400U);
    assert(pomodoro_state_reset(&state, 700U));
    assert(!state.running);
    assert(state.remaining_ms == 1000U);

    assert(pomodoro_state_toggle_running(&state, 800U));
    assert(pomodoro_state_advance(&state, 1000U));
    assert(state.running);
    assert(state.remaining_ms == 800U);
    assert(pomodoro_state_set_phase_duration(
        &state, POMODORO_PHASE_FOCUS, 1500U * 1000U, 1100U));
    assert(!state.running);
    assert(state.phase == POMODORO_PHASE_FOCUS);
    assert(state.duration_ms == 1500U * 1000U);
    assert(state.remaining_ms == 1500U * 1000U);

    assert(pomodoro_state_set_phase_duration(
        &state, POMODORO_PHASE_SHORT_BREAK, 5999U * 1000U, 1200U));
    assert(state.phase == POMODORO_PHASE_FOCUS);
    assert(state.duration_ms == 1500U * 1000U);
    assert(state.remaining_ms == 1500U * 1000U);
    assert(pomodoro_state_configured_duration(
               &state, POMODORO_PHASE_SHORT_BREAK) == 5999U * 1000U);
}

static void test_codex_demo_cache_and_formatting(void)
{
    char text[CODEX_USAGE_TOKEN_TEXT_CAPACITY];
    codex_usage_cache_t cache;
    codex_usage_snapshot_t snapshot;

    assert(codex_usage_format_tokens(999U, text, sizeof(text)));
    assert(strcmp(text, "999") == 0);
    assert(codex_usage_format_tokens(1500U, text, sizeof(text)));
    assert(strcmp(text, "1.50K") == 0);
    assert(codex_usage_format_tokens(
        UINT64_C(9876543210), text, sizeof(text)));
    assert(strcmp(text, "9.88B") == 0);

    assert(codex_usage_demo_count() == 4U);
    assert(codex_usage_demo_get(0U, &snapshot));
    assert(snapshot.status == CODEX_USAGE_STATUS_READY);
    codex_usage_cache_init(&cache);
    assert(codex_usage_cache_replace(&cache, &snapshot));
    assert(codex_usage_cache_has_data(&cache));
    assert(codex_usage_cache_snapshot(&cache)->primary.used_percent == 68U);

    codex_usage_state_t state;
    codex_usage_state_init(&state, 0U);
    assert(codex_usage_state_refresh_requested(&state));
    assert(codex_usage_state_page(&state) == CODEX_USAGE_PAGE_A);
    assert(codex_usage_state_swipe(&state, CODEX_USAGE_SWIPE_LEFT));
    assert(codex_usage_state_page(&state) == CODEX_USAGE_PAGE_B);
}

#if 0 /* Task 7 replaced page-window/session tests with typed-carousel tests. */
static void test_wallpaper_selection_and_repository(void)
{
    wallpaper_state_t state;
    wallpaper_state_init(&state);
    assert(state.total_count == 0U);
    assert(state.item_count == 0U);
    assert(wallpaper_state_set_repository_page(
        &state, 0U, 8U, 0U, NULL, 0U));

    app_ui_wallpaper_item_t bounded = {
        .item_id = 50U,
        .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
        .available = 1U,
    };
    memset(bounded.name, 'N', sizeof(bounded.name));
    memset(bounded.blob_key, 'B', sizeof(bounded.blob_key));
    assert(wallpaper_state_set_repository_page(
        &state, 1U, 8U, 0U, &bounded, 1U));
    assert(state.items[0].name[
               APP_UI_WALLPAPER_NAME_BYTES - 1U] == '\0');
    assert(state.items[0].blob_key[
               APP_UI_WALLPAPER_BLOB_KEY_BYTES - 1U] == '\0');

    const app_ui_wallpaper_item_t first_page[] = {
        {.item_id = 1U, .kind = APP_UI_WALLPAPER_ITEM_BUILT_IN,
         .available = 1U, .name = "EEPaki"},
        {.item_id = 101U, .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
         .available = 1U, .name = "First", .blob_key = "wp_00000065.bin"},
        {.item_id = 205U, .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
         .available = 0U, .name = "Missing", .blob_key = "wp_000000cd.bin"},
        {.item_id = 999U, .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
         .available = 1U, .name = "Third", .blob_key = "wp_000003e7.bin"},
    };

    for (uint16_t custom_count = 1U;
         custom_count <= 3U;
         ++custom_count) {
        assert(wallpaper_state_set_repository_page(
            &state, (uint16_t)(custom_count + 1U), 8U, 0U,
            first_page, (size_t)(custom_count + 1U)));
        assert(state.item_count == custom_count + 1U);
    }
    assert(wallpaper_state_set_repository_page(
        &state, 7U, 8U, 0U, first_page,
        sizeof(first_page) / sizeof(first_page[0])));
    assert(state.total_count == 7U);
    assert(state.custom_capacity == 8U);
    assert(state.page_offset == 0U);
    assert(state.item_count == APP_UI_WALLPAPER_PAGE_ITEMS);
    assert(state.items[0].kind == APP_UI_WALLPAPER_ITEM_BUILT_IN);
    assert(state.items[1].kind == APP_UI_WALLPAPER_ITEM_CUSTOM);
    assert(state.items[2].kind == APP_UI_WALLPAPER_ITEM_CUSTOM);
    assert(state.items[3].kind == APP_UI_WALLPAPER_ITEM_CUSTOM);
    assert(state.items[2].available == 0U);
    assert(wallpaper_state_open_app(&state));
    assert(!wallpaper_state_select_item(&state, 205U));
    assert(wallpaper_state_select_item(&state, 999U));
    assert(state.page == WALLPAPER_PAGE_CAROUSEL);
    assert(state.focused_item_id == 999U);
    assert(!wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_PAIRING, "12345",
        APP_UI_WALLPAPER_ERROR_NONE, 0U,
        APP_UI_WALLPAPER_REBIND_ARMED, 30U));
    assert(wallpaper_state_focus_next(&state));
    assert(state.transition_target_visible_index == 4U);
    assert(state.page_offset == 0U);
    wallpaper_state_cancel_transition(&state);
    assert(state.page_offset == 0U);
    assert(state.focused_item_id == 999U);
    assert(wallpaper_state_set_transfer_status(
        &state, 0U, 0U, APP_UI_WALLPAPER_ERROR_FLASH_IO));
    assert(state.ble_status == APP_UI_WALLPAPER_BLE_STATUS_ERROR);
    const wallpaper_state_t before_invalid_error = state;
    assert(!wallpaper_state_set_transfer_status(
        &state, 0U, 0U,
        (uint16_t)(APP_UI_WALLPAPER_ERROR_DELETE_FAILED + 1U)));
    assert(memcmp(&state, &before_invalid_error, sizeof(state)) == 0);
    assert(!wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_ERROR, "",
        (uint16_t)(APP_UI_WALLPAPER_ERROR_DELETE_FAILED + 1U),
        0U, APP_UI_WALLPAPER_REBIND_IDLE, 0U));
    assert(memcmp(&state, &before_invalid_error, sizeof(state)) == 0);
}

static void test_wallpaper_rebind_reducer_validates_and_preserves_state(void)
{
    wallpaper_state_t state;
    wallpaper_state_init(&state);
    const app_ui_wallpaper_item_t items[] = {
        {
            .item_id = 41U,
            .kind = APP_UI_WALLPAPER_ITEM_BUILT_IN,
            .available = 1U,
            .name = "EEPaki",
        },
        {
            .item_id = 77U,
            .kind = APP_UI_WALLPAPER_ITEM_CUSTOM,
            .available = 1U,
            .media_kind = APP_UI_WALLPAPER_MEDIA_ANIMATION,
            .package_version = 2U,
            .frame_count = 9U,
            .duration_ticks = 1200U,
            .name = "Motion",
            .blob_key = "wp_0000004d.bin",
        },
    };
    assert(wallpaper_state_set_repository_page(
        &state, 2U, 3U, 0U, items, 2U));
    assert(wallpaper_state_open_app(&state));
    assert(wallpaper_state_select_item(&state, 77U));
    assert(wallpaper_state_set_transfer_status(
        &state, 123U, 456U, APP_UI_WALLPAPER_ERROR_NONE));

    const wallpaper_state_t before_rebind = state;
    assert(!wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_PAIRING, "123456",
        APP_UI_WALLPAPER_ERROR_NONE, 0U, 5U, 30U));
    assert(memcmp(&state, &before_rebind, sizeof(state)) == 0);

    static const char *const invalid_passkeys[] = {
        "", "12345", "12345x", "1234567",
    };
    for (size_t index = 0U;
         index < sizeof(invalid_passkeys) / sizeof(invalid_passkeys[0]);
         ++index) {
        assert(!wallpaper_state_set_ble_status(
            &state, APP_UI_WALLPAPER_BLE_ACTIVE,
            APP_UI_WALLPAPER_BLE_STATUS_PAIRING,
            invalid_passkeys[index], APP_UI_WALLPAPER_ERROR_NONE,
            10U, APP_UI_WALLPAPER_REBIND_ARMED, 30U));
        assert(memcmp(&state, &before_rebind, sizeof(state)) == 0);
    }

    assert(wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_PAIRING, "000042",
        APP_UI_WALLPAPER_ERROR_NONE, 10U,
        APP_UI_WALLPAPER_REBIND_ARMED, 31U));
    assert(state.rebind_state == APP_UI_WALLPAPER_REBIND_ARMED);
    assert(state.rebind_seconds_remaining == 30U);
    assert(state.rebind_error_code == 0U);
    assert(strcmp(state.passkey_text, "000042") == 0);

    assert(wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_PAIRING, "999999",
        APP_UI_WALLPAPER_ERROR_NONE, 8U,
        APP_UI_WALLPAPER_REBIND_PAIRING, 12U));
    assert(state.rebind_state == APP_UI_WALLPAPER_REBIND_PAIRING);
    assert(state.rebind_seconds_remaining == 12U);
    assert(state.rebind_error_code == 0U);
    assert(strcmp(state.passkey_text, "999999") == 0);

    assert(wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_READY, "not-used",
        APP_UI_WALLPAPER_ERROR_NONE, 9U,
        APP_UI_WALLPAPER_REBIND_SUCCEEDED, 30U));
    assert(state.rebind_state == APP_UI_WALLPAPER_REBIND_SUCCEEDED);
    assert(state.rebind_seconds_remaining == 0U);
    assert(state.rebind_error_code == 0U);
    assert(state.passkey_text[0] == '\0');

    assert(wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_ERROR, "123456",
        APP_UI_WALLPAPER_ERROR_INTERNAL, 10U,
        APP_UI_WALLPAPER_REBIND_TERMINAL, 19U));
    assert(state.rebind_state == APP_UI_WALLPAPER_REBIND_TERMINAL);
    assert(state.rebind_seconds_remaining == 0U);
    assert(state.rebind_error_code == 10U);
    assert(state.passkey_text[0] == '\0');

    assert(wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_ADVERTISING, "654321",
        APP_UI_WALLPAPER_ERROR_NONE, 7U,
        APP_UI_WALLPAPER_REBIND_IDLE, 29U));
    assert(state.rebind_state == APP_UI_WALLPAPER_REBIND_IDLE);
    assert(state.rebind_seconds_remaining == 0U);
    assert(state.rebind_error_code == 0U);
    assert(state.passkey_text[0] == '\0');

    assert(state.total_count == before_rebind.total_count);
    assert(state.custom_capacity == before_rebind.custom_capacity);
    assert(state.page_offset == before_rebind.page_offset);
    assert(state.item_count == before_rebind.item_count);
    assert(memcmp(state.items, before_rebind.items,
                  sizeof(state.items)) == 0);
    assert(state.focused_item_id == before_rebind.focused_item_id);
    assert(state.focused_visible_index ==
           before_rebind.focused_visible_index);
    assert(state.page == before_rebind.page);
    assert(state.transfer_received_bytes ==
           before_rebind.transfer_received_bytes);
    assert(state.transfer_total_bytes ==
           before_rebind.transfer_total_bytes);
}

static void test_wallpaper_carousel_transition_refresh_and_hold(void)
{
    wallpaper_state_t state;
    wallpaper_state_init(&state);
    assert(state.page == WALLPAPER_PAGE_HOME);
    assert(wallpaper_state_is_empty(&state));
    assert(wallpaper_state_open_app(&state));
    assert(state.page == WALLPAPER_PAGE_CAROUSEL);

    const app_ui_wallpaper_item_t first_window[] = {
        {.item_id = 11U, .available = 1U, .name = "One"},
        {.item_id = 22U, .available = 1U, .name = "Two"},
        {.item_id = 33U, .available = 1U, .name = "Three"},
    };
    assert(wallpaper_state_set_repository_page(
        &state, 3U, 8U, 0U, first_window, 3U));
    assert(!wallpaper_state_is_empty(&state));
    assert(state.focused_item_id == 11U);
    assert(state.focused_visible_index == 0U);

    assert(wallpaper_state_focus_previous(&state));
    assert(state.focused_item_id == 11U);
    assert(state.focused_visible_index == 0U);
    assert(state.transition_target_visible_index == 2U);
    assert(state.transition_direction == -1);
    assert(state.transition_active);
    const app_ui_wallpaper_item_t noncanonical_target_window[] = {
        {.item_id = 22U, .available = 1U, .name = "Two"},
        {.item_id = 33U, .available = 1U, .name = "Three"},
    };
    const wallpaper_state_t before_noncanonical_window = state;
    assert(!wallpaper_state_set_repository_page(
        &state, 3U, 8U, 1U, noncanonical_target_window, 2U));
    assert(memcmp(
        &state, &before_noncanonical_window,
        sizeof(state)) == 0);
    wallpaper_state_cancel_transition(&state);
    assert(state.focused_item_id == 11U);
    assert(state.focused_visible_index == 0U);
    assert(!state.transition_active);

    assert(wallpaper_state_focus_next(&state));
    assert(state.focused_item_id == 11U);
    assert(state.focused_visible_index == 0U);
    assert(state.transition_target_visible_index == 1U);
    assert(wallpaper_state_finish_transition(&state, 22U));
    assert(state.focused_item_id == 22U);
    assert(state.focused_visible_index == 1U);
    assert(!state.transition_active);
    assert(wallpaper_state_select_item(&state, 33U));
    assert(state.focused_visible_index == 2U);
    assert(wallpaper_state_focus_next(&state));
    assert(state.transition_target_visible_index == 0U);
    wallpaper_state_cancel_transition(&state);
    assert(state.focused_item_id == 33U);
    assert(state.focused_visible_index == 2U);
    assert(wallpaper_state_select_item(&state, 22U));

    const app_ui_wallpaper_item_t retained_window[] = {
        {.item_id = 44U, .available = 1U, .name = "Four"},
        {.item_id = 22U, .available = 1U, .name = "Two"},
    };
    assert(wallpaper_state_set_repository_page(
        &state, 6U, 8U, 4U, retained_window, 2U));
    assert(state.focused_item_id == 22U);
    assert(state.focused_visible_index == 5U);

    const app_ui_wallpaper_item_t fallback_window[] = {
        {.item_id = 55U, .available = 1U, .name = "Five"},
        {.item_id = 66U, .available = 1U, .name = "Six"},
    };
    assert(wallpaper_state_set_repository_page(
        &state, 6U, 8U, 4U, fallback_window, 2U));
    assert(state.focused_item_id == 55U);
    assert(state.focused_visible_index == 4U);

    const app_ui_wallpaper_item_t oversized_refresh[5] = {
        {.item_id = 70U, .available = 1U},
        {.item_id = 71U, .available = 1U},
        {.item_id = 72U, .available = 1U},
        {.item_id = 73U, .available = 1U},
        {.item_id = 74U, .available = 1U},
    };
    const wallpaper_state_t before_invalid_delete_refresh = state;
    assert(!wallpaper_state_set_repository_page_after_delete(
        &state, 0U, 5U, 8U, 0U, oversized_refresh, 5U));
    assert(memcmp(
        &state, &before_invalid_delete_refresh,
        sizeof(state)) == 0);

    wallpaper_state_t shrinking;
    wallpaper_state_init(&shrinking);
    assert(wallpaper_state_open_app(&shrinking));
    assert(wallpaper_state_set_repository_page(
        &shrinking, 3U, 8U, 0U, first_window, 3U));
    assert(wallpaper_state_select_item(&shrinking, 22U));
    assert(wallpaper_state_focus_next(&shrinking));
    const wallpaper_state_t before_missing_shrink_fallback = shrinking;
    assert(!wallpaper_state_set_repository_page(
        &shrinking, 2U, 8U, 0U, NULL, 0U));
    assert(memcmp(
        &shrinking, &before_missing_shrink_fallback,
        sizeof(shrinking)) == 0);

    assert(wallpaper_state_begin_hold(&state));
    assert(wallpaper_state_update_hold(
        &state, WALLPAPER_HOLD_DURATION_MS - 1U));
    assert(!state.hold_ready);
    wallpaper_state_pointer_moved(&state);
    assert(!state.hold_active);
    assert(wallpaper_state_begin_hold(&state));
    assert(wallpaper_state_update_hold(
        &state, WALLPAPER_HOLD_DURATION_MS));
    assert(state.hold_ready);
    wallpaper_state_pointer_cancelled(&state);
    assert(!state.hold_active);

    assert(wallpaper_state_set_repository_page(
        &state, 0U, 8U, 0U, NULL, 0U));
    assert(wallpaper_state_is_empty(&state));
    assert(state.focused_item_id == WALLPAPER_NO_ITEM_ID);
    assert(state.focused_visible_index == 0U);
    assert(!state.transition_active);
}

static void test_wallpaper_task_bounds_worker_results_and_refreshes_after_commit(void)
{
    task_wallpaper_t task;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    app_ui_msg_t message;
    task_wallpaper_worker_command_t worker_command;

    task_wallpaper_init(&task);
    assert(task_wallpaper_session_epoch(&task) == 0U);
    const task_wallpaper_worker_result_t zero_epoch_result = {
        .session_epoch = 0U,
        .type = TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
    };
    assert(!task_wallpaper_enqueue_worker_result(
        &task, &zero_epoch_result));
    assert(task_wallpaper_handle_command(&task, &command, 1U));
    const uint64_t session_epoch =
        task_wallpaper_session_epoch(&task);
    assert(session_epoch != 0U);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_START);
    assert(worker_command.session_epoch == session_epoch);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);
    assert(worker_command.page_offset == 0U);
    assert(worker_command.session_epoch == session_epoch);

    task_wallpaper_worker_result_t repository = {
        .session_epoch = session_epoch,
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 1U,
            .custom_capacity = 8U,
            .page_offset = 0U,
            .item_count = 1U,
            .items = {{
                .item_id = 1U,
                .kind = APP_UI_WALLPAPER_ITEM_BUILT_IN,
                .available = 1U,
                .name = "EEPaki",
            }},
        },
    };
    task_wallpaper_worker_result_t ble = {
        .session_epoch = session_epoch,
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE,
            .status = APP_UI_WALLPAPER_BLE_STATUS_PAIRING,
            .passkey_text = "000042",
            .rebind_state = APP_UI_WALLPAPER_REBIND_ARMED,
            .rebind_seconds_remaining = 30U,
        },
    };
    task_wallpaper_worker_result_t transfer = {
        .session_epoch = session_epoch,
        .type = TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
        .payload.transfer = {
            .received_bytes = 2048U,
            .total_bytes = 434312U,
            .error_code = 0U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &repository));
    assert(task_wallpaper_enqueue_worker_result(&task, &ble));
    assert(task_wallpaper_enqueue_worker_result(&task, &transfer));
    assert(task_wallpaper_tick(&task, 2U));
    assert(
        atomic_load_explicit(
            &task.worker_result_queue.head, memory_order_acquire) -
        atomic_load_explicit(
            &task.worker_result_queue.tail, memory_order_acquire) == 1U);
    assert(task_wallpaper_take_state(&task, 2U, &message));
    assert(message.payload.wallpaper.total_count == 1U);
    assert(strcmp(message.payload.wallpaper.passkey_text, "000042") == 0);
    assert(message.payload.wallpaper.transfer_received_bytes == 0U);
    assert(task_wallpaper_tick(&task, 3U));
    assert(
        atomic_load_explicit(
            &task.worker_result_queue.head, memory_order_acquire) ==
        atomic_load_explicit(
            &task.worker_result_queue.tail, memory_order_acquire));
    assert(task_wallpaper_take_state(&task, 3U, &message));
    assert(message.payload.wallpaper.transfer_received_bytes == 2048U);

    task_wallpaper_worker_result_t committed = {
        .session_epoch = session_epoch,
        .type = TASK_WALLPAPER_RESULT_COMMIT_COMPLETE,
        .payload.commit = {.item_id = 9001U},
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &committed));
    assert(task_wallpaper_tick(&task, 4U));
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);

    assert(task_wallpaper_enqueue_worker_result(&task, &committed));
    assert(task_wallpaper_tick(&task, 4U));
    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_wallpaper_handle_command(&task, &command, 5U));
    const uint64_t closed_epoch =
        task_wallpaper_session_epoch(&task);
    assert(closed_epoch == session_epoch + 1U);
    assert(task_wallpaper_take_state(&task, 5U, &message));
    assert(message.payload.wallpaper.total_count == 1U);
    assert(message.payload.wallpaper.item_count == 1U);
    assert(message.payload.wallpaper.passkey_text[0] == '\0');
    assert(message.payload.wallpaper.transfer_received_bytes == 0U);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_CANCEL_TRANSFER);
    assert(worker_command.session_epoch == closed_epoch);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_STOP);
    assert(worker_command.session_epoch == closed_epoch);
    assert(!task_wallpaper_take_worker_command(&task, &worker_command));
}

static void test_wallpaper_spsc_epoch_interleaving_drops_stale_work(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    assert(task_wallpaper_handle_command(&task, &command, 1U));
    const uint64_t open_epoch =
        task_wallpaper_session_epoch(&task);

    task_wallpaper_worker_result_t stale = {
        .session_epoch = open_epoch,
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 1U,
            .custom_capacity = 8U,
            .page_offset = 0U,
            .item_count = 1U,
            .items = {{
                .item_id = 1U,
                .kind = APP_UI_WALLPAPER_ITEM_BUILT_IN,
                .available = 1U,
                .name = "EEPaki",
            }},
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &stale));

    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_wallpaper_handle_command(&task, &command, 2U));
    const uint64_t closed_epoch =
        task_wallpaper_session_epoch(&task);
    assert(closed_epoch == open_epoch + 1U);
    stale.session_epoch = closed_epoch;
    assert(!task_wallpaper_enqueue_worker_result(&task, &stale));

    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    const uint64_t reopened_epoch =
        task_wallpaper_session_epoch(&task);
    assert(reopened_epoch == closed_epoch + 1U);
    assert(reopened_epoch != open_epoch);
    assert(!task_wallpaper_tick(&task, 4U));
    assert(task.state.total_count == 0U);

    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_CANCEL_TRANSFER);
    assert(worker_command.session_epoch == closed_epoch);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_STOP);
    assert(worker_command.session_epoch == closed_epoch);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_START);
    assert(worker_command.session_epoch == reopened_epoch);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);
    assert(worker_command.session_epoch == reopened_epoch);
    assert(!task_wallpaper_take_worker_command(&task, &worker_command));

    stale.session_epoch = 0U;
    assert(!task_wallpaper_enqueue_worker_result(&task, &stale));
    stale.session_epoch = reopened_epoch;
    assert(task_wallpaper_enqueue_worker_result(&task, &stale));
    assert(task_wallpaper_tick(&task, 5U));
    assert(task.state.total_count == 1U);

    assert(task_wallpaper_configure_result_drain_limit(&task, 1U));
    task_wallpaper_worker_result_t ble = {
        .session_epoch = reopened_epoch,
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE,
            .status = APP_UI_WALLPAPER_BLE_STATUS_READY,
        },
    };
    for (uint32_t iteration = 0U;
         iteration < TASK_WALLPAPER_WORKER_RESULT_CAPACITY * 3U;
         ++iteration) {
        assert(task_wallpaper_enqueue_worker_result(&task, &ble));
        assert(task_wallpaper_tick(&task, 10U + iteration));
    }
    assert(atomic_load_explicit(
               &task.worker_result_queue.head,
               memory_order_acquire) >
           TASK_WALLPAPER_WORKER_RESULT_CAPACITY);
    assert(atomic_load_explicit(
               &task.worker_result_queue.head,
               memory_order_acquire) ==
           atomic_load_explicit(
               &task.worker_result_queue.tail,
               memory_order_acquire));
}

static void test_wallpaper_worker_revalidates_normal_command_before_side_effect(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    assert(task_wallpaper_handle_command(&task, &command, 1U));
    const uint64_t first_open_epoch =
        task_wallpaper_session_epoch(&task);

    task_wallpaper_worker_command_t old_start;
    assert(task_wallpaper_take_worker_command(&task, &old_start));
    assert(old_start.type == TASK_WALLPAPER_WORKER_RADIO_START);
    assert(task_wallpaper_worker_command_is_current(
        &task, &old_start));

    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_wallpaper_handle_command(&task, &command, 2U));
    const uint64_t close_epoch =
        task_wallpaper_session_epoch(&task);
    assert(close_epoch != first_open_epoch);
    assert(!atomic_load_explicit(
        &task.session_open, memory_order_acquire));

    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    const uint64_t second_open_epoch =
        task_wallpaper_session_epoch(&task);
    assert(second_open_epoch != close_epoch);
    assert(second_open_epoch != first_open_epoch);
    assert(!task_wallpaper_worker_command_is_current(
        &task, &old_start));

    task_wallpaper_worker_command_t command_to_run;
    assert(task_wallpaper_take_worker_command(
        &task, &command_to_run));
    assert(command_to_run.type ==
           TASK_WALLPAPER_WORKER_CANCEL_TRANSFER);
    assert(command_to_run.session_epoch == close_epoch);
    assert(task_wallpaper_take_worker_command(
        &task, &command_to_run));
    assert(command_to_run.type ==
           TASK_WALLPAPER_WORKER_RADIO_STOP);
    assert(command_to_run.session_epoch == close_epoch);
    assert(task_wallpaper_take_worker_command(
        &task, &command_to_run));
    assert(command_to_run.type ==
           TASK_WALLPAPER_WORKER_RADIO_START);
    assert(command_to_run.session_epoch == second_open_epoch);
    assert(task_wallpaper_worker_command_is_current(
        &task, &command_to_run));
    assert(task_wallpaper_take_worker_command(
        &task, &command_to_run));
    assert(command_to_run.type ==
           TASK_WALLPAPER_WORKER_LOAD_PAGE);
    assert(command_to_run.session_epoch == second_open_epoch);
    assert(task_wallpaper_worker_command_is_current(
        &task, &command_to_run));
}

static void test_wallpaper_epoch_and_spsc_counters_wrap_without_zero_session(void)
{
    task_wallpaper_t epoch_task;
    task_wallpaper_init(&epoch_task);
    atomic_store_explicit(
        &epoch_task.session_epoch, UINT64_MAX - 1U,
        memory_order_release);
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    assert(task_wallpaper_handle_command(&epoch_task, &command, 1U));
    assert(task_wallpaper_session_epoch(&epoch_task) == UINT64_MAX);
    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_wallpaper_handle_command(&epoch_task, &command, 2U));
    assert(task_wallpaper_session_epoch(&epoch_task) == 1U);
    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&epoch_task, &command, 3U));
    assert(task_wallpaper_session_epoch(&epoch_task) == 2U);

    task_wallpaper_t command_task;
    task_wallpaper_init(&command_task);
    atomic_store_explicit(
        &command_task.worker_command_queue.head,
        UINT32_MAX - 1U, memory_order_release);
    atomic_store_explicit(
        &command_task.worker_command_queue.tail,
        UINT32_MAX - 1U, memory_order_release);
    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&command_task, &command, 4U));
    assert(atomic_load_explicit(
               &command_task.worker_command_queue.head,
               memory_order_acquire) == 0U);
    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(
        &command_task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_START);
    assert(task_wallpaper_take_worker_command(
        &command_task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_PAGE);
    assert(atomic_load_explicit(
               &command_task.worker_command_queue.tail,
               memory_order_acquire) == 0U);

    task_wallpaper_t result_task;
    task_wallpaper_init(&result_task);
    assert(task_wallpaper_handle_command(&result_task, &command, 5U));
    atomic_store_explicit(
        &result_task.worker_result_queue.head,
        UINT32_MAX, memory_order_release);
    atomic_store_explicit(
        &result_task.worker_result_queue.tail,
        UINT32_MAX, memory_order_release);
    const task_wallpaper_worker_result_t result = {
        .session_epoch = task_wallpaper_session_epoch(&result_task),
        .type = TASK_WALLPAPER_RESULT_TRANSFER_STATUS,
    };
    assert(task_wallpaper_enqueue_worker_result(
        &result_task, &result));
    assert(atomic_load_explicit(
               &result_task.worker_result_queue.head,
               memory_order_acquire) == 0U);
    assert(task_wallpaper_tick(&result_task, 6U));
    assert(atomic_load_explicit(
               &result_task.worker_result_queue.tail,
               memory_order_acquire) == 0U);
}

static void test_wallpaper_command_backpressure_has_no_partial_transition(void)
{
    task_wallpaper_t task;
    task_wallpaper_init(&task);
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    assert(task_wallpaper_handle_command(&task, &command, 1U));
    const uint64_t epoch = task_wallpaper_session_epoch(&task);

    task_wallpaper_worker_result_t repository = {
        .session_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 9U,
            .custom_capacity = 8U,
            .page_offset = 0U,
            .item_count = 1U,
            .items = {{
                .item_id = 1U,
                .kind = APP_UI_WALLPAPER_ITEM_BUILT_IN,
                .available = 1U,
                .name = "EEPaki",
            }},
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &repository));
    assert(task_wallpaper_tick(&task, 2U));
    assert(task_wallpaper_selected_item_id(&task) ==
           task.state.focused_item_id);

    for (uint64_t now_ms = 3U; now_ms <= 6U; ++now_ms) {
        command.type = APP_UI_CMD_WALLPAPER_NEXT_PAGE;
        assert(task_wallpaper_handle_command(
            &task, &command, now_ms));
        assert(task.state.transition_active);
        command.type = APP_UI_CMD_WALLPAPER_SELECT;
        command.payload.wallpaper_select.item_id =
            task.state.focused_item_id;
        assert(task_wallpaper_handle_command(
            &task, &command, now_ms));
        assert(task_wallpaper_selected_item_id(&task) ==
               command.payload.wallpaper_select.item_id);
        assert(!task.state.transition_active);
    }
    const wallpaper_state_t state_before_full = task.state;
    command.type = APP_UI_CMD_WALLPAPER_NEXT_PAGE;
    assert(!task_wallpaper_handle_command(&task, &command, 7U));
    assert(memcmp(
        &task.state, &state_before_full,
        sizeof(state_before_full)) == 0);

    const task_wallpaper_worker_result_t committed = {
        .session_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_COMMIT_COMPLETE,
        .payload.commit = {.item_id = 55U},
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &committed));
    assert(task_wallpaper_tick(&task, 8U));
    assert(task.repository_refresh_pending);

    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(task_wallpaper_tick(&task, 9U));
    assert(!task.repository_refresh_pending);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_wallpaper_handle_command(&task, &command, 10U));
    assert(task_wallpaper_tick(
        &task, 10U + WALLPAPER_HOLD_DURATION_MS));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_wallpaper_handle_command(
        &task, &command, 10U + WALLPAPER_HOLD_DURATION_MS));
    const uint64_t closed_epoch =
        task_wallpaper_session_epoch(&task);
    assert(closed_epoch == epoch + 1U);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_CANCEL_TRANSFER);
    assert(worker_command.session_epoch == closed_epoch);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_STOP);
    assert(worker_command.session_epoch == closed_epoch);
    assert(!task_wallpaper_take_worker_command(&task, &worker_command));

    task_wallpaper_t open_blocked;
    task_wallpaper_init(&open_blocked);
    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&open_blocked, &command, 20U));
    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_wallpaper_handle_command(&open_blocked, &command, 21U));
    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&open_blocked, &command, 22U));
    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_wallpaper_handle_command(&open_blocked, &command, 23U));
    const wallpaper_state_t before_blocked_open = open_blocked.state;
    const uint32_t head_before_blocked_open = atomic_load_explicit(
        &open_blocked.worker_command_queue.head, memory_order_acquire);
    command.type = APP_UI_CMD_OPEN_APP;
    assert(!task_wallpaper_handle_command(&open_blocked, &command, 24U));
    assert(memcmp(&open_blocked.state, &before_blocked_open,
                  sizeof(open_blocked.state)) == 0);
    assert(atomic_load_explicit(
               &open_blocked.worker_command_queue.head,
               memory_order_acquire) == head_before_blocked_open);
}

static void open_wallpaper_with_builtin(
    task_wallpaper_t *task, uint64_t now_ms, app_ui_msg_t *message)
{
    const app_ui_command_t open = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_OPEN_APP);
    const task_wallpaper_worker_result_t repository = {
        .session_epoch = 0U,
        .type = TASK_WALLPAPER_RESULT_REPOSITORY_PAGE,
        .payload.repository = {
            .total_count = 1U,
            .custom_capacity = 8U,
            .page_offset = 0U,
            .item_count = 1U,
            .items = {{
                .item_id = 1U,
                .kind = APP_UI_WALLPAPER_ITEM_BUILT_IN,
                .available = 1U,
                .name = "EEPaki",
            }},
        },
    };
    task_wallpaper_worker_command_t ignored;

    task_wallpaper_init(task);
    assert(task_wallpaper_handle_command(task, &open, now_ms));
    assert(task_wallpaper_take_worker_command(task, &ignored));
    assert(task_wallpaper_take_worker_command(task, &ignored));
    task_wallpaper_worker_result_t current_repository = repository;
    current_repository.session_epoch =
        task_wallpaper_session_epoch(task);
    assert(task_wallpaper_enqueue_worker_result(
        task, &current_repository));
    assert(task_wallpaper_tick(task, now_ms));
    assert(task_wallpaper_take_state(task, now_ms, message));
}

static void test_wallpaper_task_rebind_copy_is_epoch_fenced(void)
{
    task_wallpaper_t task;
    app_ui_msg_t message;
    open_wallpaper_with_builtin(&task, 1U, &message);
    const uint64_t epoch = task_wallpaper_session_epoch(&task);
    task.state.transfer_received_bytes = 222U;
    task.state.transfer_total_bytes = 444U;
    task.playback_item_id = 1U;
    task.playback_request_sequence = 91U;
    task.playback_permission = APP_UI_WALLPAPER_PLAYBACK_ALLOWED;
    const wallpaper_state_t before_rebind = task.state;

    const task_wallpaper_worker_result_t armed = {
        .session_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_BLE_STATUS,
        .payload.ble = {
            .lifecycle = APP_UI_WALLPAPER_BLE_ACTIVE,
            .status = APP_UI_WALLPAPER_BLE_STATUS_PAIRING,
            .error_code = APP_UI_WALLPAPER_ERROR_NONE,
            .passkey_text = "123456",
            .rebind_error_code = 10U,
            .rebind_state = APP_UI_WALLPAPER_REBIND_ARMED,
            .rebind_seconds_remaining = 44U,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &armed));
    assert(task_wallpaper_tick(&task, 2U));
    assert(task.state.total_count == before_rebind.total_count);
    assert(task.state.custom_capacity == before_rebind.custom_capacity);
    assert(task.state.item_count == before_rebind.item_count);
    assert(memcmp(task.state.items, before_rebind.items,
                  sizeof(task.state.items)) == 0);
    assert(task.state.transfer_received_bytes == 222U);
    assert(task.state.transfer_total_bytes == 444U);
    assert(task.playback_item_id == 1U);
    assert(task.playback_request_sequence == 91U);
    assert(task.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_ALLOWED);
    assert(task_wallpaper_take_state(&task, 2U, &message));
    assert(message.payload.wallpaper.rebind_error_code == 0U);
    assert(message.payload.wallpaper.rebind_state ==
           APP_UI_WALLPAPER_REBIND_ARMED);
    assert(message.payload.wallpaper.rebind_seconds_remaining == 30U);
    assert(strcmp(message.payload.wallpaper.passkey_text, "123456") == 0);
    assert(message.payload.wallpaper.total_count == 1U);
    assert(message.payload.wallpaper.item_count == 1U);
    assert(message.payload.wallpaper.items[0].item_id == 1U);
    assert(message.payload.wallpaper.transfer_received_bytes == 222U);
    assert(message.payload.wallpaper.transfer_total_bytes == 444U);
    assert(message.payload.wallpaper.playback_item_id == 1U);
    assert(message.payload.wallpaper.playback_request_sequence == 91U);
    assert(message.payload.wallpaper.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_ALLOWED);

    const app_ui_wallpaper_state_t v1_snapshot =
        message.payload.wallpaper;
    task_wallpaper_worker_result_t pairing = armed;
    pairing.payload.ble.rebind_error_code = 9U;
    pairing.payload.ble.rebind_state =
        APP_UI_WALLPAPER_REBIND_PAIRING;
    pairing.payload.ble.rebind_seconds_remaining = 12U;
    assert(task_wallpaper_enqueue_worker_result(&task, &pairing));
    assert(task_wallpaper_tick(&task, 3U));
    assert(task_wallpaper_take_state(&task, 3U, &message));
    assert(memcmp(
        &message.payload.wallpaper, &v1_snapshot,
        offsetof(app_ui_wallpaper_state_t, rebind_error_code)) == 0);
    assert(message.payload.wallpaper.rebind_error_code == 0U);
    assert(message.payload.wallpaper.rebind_state ==
           APP_UI_WALLPAPER_REBIND_PAIRING);
    assert(message.payload.wallpaper.rebind_seconds_remaining == 12U);

    task_wallpaper_t stale_task;
    open_wallpaper_with_builtin(&stale_task, 10U, &message);
    task_wallpaper_worker_result_t stale = armed;
    stale.session_epoch = task_wallpaper_session_epoch(&stale_task);
    assert(task_wallpaper_enqueue_worker_result(&stale_task, &stale));
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_CLOSE_APP);
    assert(task_wallpaper_handle_command(&stale_task, &command, 11U));
    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&stale_task, &command, 12U));
    assert(!task_wallpaper_tick(&stale_task, 13U));
    assert(stale_task.state.rebind_error_code == 0U);
    assert(stale_task.state.rebind_state == APP_UI_WALLPAPER_REBIND_IDLE);
    assert(stale_task.state.rebind_seconds_remaining == 0U);
    assert(stale_task.state.passkey_text[0] == '\0');
}

#endif

static app_ui_wallpaper_item_t wallpaper_test_item(
    uint32_t item_id, uint8_t kind, uint8_t media_kind)
{
    app_ui_wallpaper_item_t item = {
        .item_id = item_id,
        .kind = kind,
        .available = 1U,
        .media_kind = media_kind,
        .package_version = media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION
            ? 1U : 0U,
        .frame_count = media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION
            ? 2U : 1U,
        .duration_ticks = media_kind == APP_UI_WALLPAPER_MEDIA_ANIMATION
            ? 200U : 0U,
        .byte_length = 434312U,
    };
    (void)snprintf(item.name, sizeof(item.name), "Wallpaper %u",
                   (unsigned)item_id);
    (void)snprintf(item.blob_key, sizeof(item.blob_key),
                   "wp_%08x.bin", (unsigned)item_id);
    return item;
}

static app_ui_wallpaper_carousel_state_t wallpaper_single_carousel(
    uint32_t revision, uint32_t item_id, uint8_t media_kind)
{
    const app_ui_wallpaper_item_t item = wallpaper_test_item(
        item_id, item_id >= 100U ? APP_UI_WALLPAPER_ITEM_CUSTOM
                                : APP_UI_WALLPAPER_ITEM_BUILT_IN,
        media_kind);
    const app_ui_wallpaper_slot_t slot = {
        .visible_index = 0U,
        .valid = 1U,
        .item = item,
    };
    return (app_ui_wallpaper_carousel_state_t){
        .catalog_revision = revision,
        .selected_item_id = item_id,
        .selected_visible_index = 0U,
        .total_count = 1U,
        .previous = slot,
        .current = slot,
        .next = slot,
        .transition_target_item_id = item_id,
        .transition_target_visible_index = 0U,
    };
}

static task_wallpaper_worker_result_t wallpaper_normalized_result(
    const task_wallpaper_worker_command_t *request, uint16_t custom_capacity,
    const app_ui_wallpaper_carousel_state_t *carousel)
{
    task_wallpaper_worker_result_t result = {
        .catalog_epoch = request->catalog_epoch,
        .type = TASK_WALLPAPER_RESULT_CATALOG,
        .payload.normalized_projection = {
            .worker_request_sequence = request->request_sequence,
            .projection_generation = request->projection_generation,
            .validated_catalog_revision = carousel->catalog_revision,
            .requested_item_id = request->item_id,
            .selected_item_id = carousel->current.item.item_id,
            .requested_former_visible_index = request->selected_visible_index,
            .selected_visible_index = carousel->current.visible_index,
            .replacement_visible_index = UINT16_MAX,
            .total_count = carousel->total_count,
            .custom_capacity = custom_capacity,
            .normalization_reason =
                carousel->current.item.item_id == request->item_id
                    ? TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM
                    : request->selected_visible_index <
                              carousel->total_count
                          ? TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_FORMER_INDEX
                          : TASK_WALLPAPER_NORMALIZATION_REPLACED_AT_LAST_INDEX,
            .previous = carousel->previous,
            .current = carousel->current,
            .next = carousel->next,
        },
    };
    if (result.payload.normalized_projection.normalization_reason !=
        TASK_WALLPAPER_NORMALIZATION_REQUESTED_ITEM) {
        result.payload.normalized_projection.replacement_item_id =
            carousel->current.item.item_id;
        result.payload.normalized_projection.replacement_visible_index =
            carousel->current.visible_index;
    }
    return result;
}

static app_ui_wallpaper_carousel_state_t wallpaper_three_carousel(void)
{
    const app_ui_wallpaper_slot_t previous = {
        .visible_index = 2U,
        .valid = 1U,
        .item = wallpaper_test_item(
            33U, APP_UI_WALLPAPER_ITEM_BUILT_IN,
            APP_UI_WALLPAPER_MEDIA_STATIC),
    };
    const app_ui_wallpaper_slot_t current = {
        .visible_index = 0U,
        .valid = 1U,
        .item = wallpaper_test_item(
            11U, APP_UI_WALLPAPER_ITEM_BUILT_IN,
            APP_UI_WALLPAPER_MEDIA_STATIC),
    };
    const app_ui_wallpaper_slot_t next = {
        .visible_index = 1U,
        .valid = 1U,
        .item = wallpaper_test_item(
            22U, APP_UI_WALLPAPER_ITEM_CUSTOM,
            APP_UI_WALLPAPER_MEDIA_ANIMATION),
    };
    return (app_ui_wallpaper_carousel_state_t){
        .catalog_revision = 7U,
        .selected_item_id = 11U,
        .selected_visible_index = 0U,
        .total_count = 3U,
        .previous = previous,
        .current = current,
        .next = next,
        .transition_target_item_id = 11U,
        .transition_target_visible_index = 0U,
    };
}

static void test_wallpaper_carousel_domain_v11(void)
{
    wallpaper_state_t state;
    wallpaper_state_init(&state);
    assert(wallpaper_state_is_empty(&state));

    const app_ui_wallpaper_carousel_state_t carousel =
        wallpaper_three_carousel();
    assert(wallpaper_state_set_carousel(&state, &carousel));
    assert(!wallpaper_state_is_empty(&state));
    assert(state.carousel.current.item.item_id == 11U);
    assert(state.carousel.previous.item.item_id == 33U);
    assert(state.carousel.next.item.item_id == 22U);
    assert(wallpaper_state_open_app(&state));
    assert(wallpaper_state_focus_next(&state));
    assert(state.carousel.transition_active == 1U);
    assert(state.carousel.transition_target_item_id == 22U);
    assert(!wallpaper_state_finish_transition(&state, 33U));
    assert(wallpaper_state_finish_transition(&state, 22U));
    wallpaper_state_cancel_transition(&state);

    const app_ui_wallpaper_carousel_state_t before_radio = state.carousel;
    assert(!wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_PAIRING, "12x456", 0U, 0U,
        APP_UI_WALLPAPER_REBIND_PAIRING, 12U));
    assert(wallpaper_state_set_ble_status(
        &state, APP_UI_WALLPAPER_BLE_ACTIVE,
        APP_UI_WALLPAPER_BLE_STATUS_PAIRING, "123456", 0U, 0U,
        APP_UI_WALLPAPER_REBIND_PAIRING, 12U));
    wallpaper_state_clear_radio(&state);
    assert(memcmp(&state.carousel, &before_radio,
                  sizeof(before_radio)) == 0);

    const app_ui_wallpaper_carousel_state_t single =
        wallpaper_single_carousel(
            8U, 101U, APP_UI_WALLPAPER_MEDIA_STATIC);
    assert(wallpaper_state_set_carousel(&state, &single));
    assert(state.carousel.previous.item.item_id == 101U);
    assert(state.carousel.current.item.item_id == 101U);
    assert(state.carousel.next.item.item_id == 101U);
}

static void open_wallpaper_with_builtin(
    task_wallpaper_t *task, uint64_t now_ms, app_ui_msg_t *message)
{
    task_wallpaper_init(task);
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);
    assert(task_wallpaper_handle_command(task, &command, now_ms));
    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    const app_ui_wallpaper_carousel_state_t carousel =
        wallpaper_single_carousel(1U, 1U, APP_UI_WALLPAPER_MEDIA_STATIC);
    const task_wallpaper_worker_result_t catalog =
        wallpaper_normalized_result(&worker_command, 8U, &carousel);
    assert(task_wallpaper_enqueue_worker_result(task, &catalog));
    assert(task_wallpaper_tick(task, now_ms));

    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(task, &command, now_ms));
    command.type = APP_UI_CMD_WALLPAPER_RADIO_START;
    assert(task_wallpaper_handle_command(task, &command, now_ms));
    assert(task_wallpaper_take_worker_command(task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_START);
    assert(!task_wallpaper_take_worker_command(task, &worker_command));
    assert(task_wallpaper_take_state(task, now_ms, message));
}

static void test_wallpaper_dual_epoch_task_v7(void)
{
    task_wallpaper_t task;
    app_ui_msg_t message;
    open_wallpaper_with_builtin(&task, 1U, &message);
    const uint64_t catalog_epoch = task_wallpaper_catalog_epoch(&task);
    const uint64_t radio_epoch = task_wallpaper_radio_epoch(&task);
    assert(catalog_epoch != 0U);
    assert(radio_epoch != 0U);
    assert(message.payload.wallpaper.carousel.current.item.item_id == 1U);

    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    command.sequence = 9U;
    command.payload.wallpaper_item.item_id = 1U;
    assert(task_wallpaper_handle_command(&task, &command, 2U));
    task_wallpaper_worker_command_t worker_command;
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_PLAYBACK_START);
    const task_wallpaper_worker_result_t allowed = {
        .catalog_epoch = catalog_epoch,
        .type = TASK_WALLPAPER_RESULT_PLAYBACK_GATE,
        .payload.playback_gate = {
            .item_id = 1U,
            .request_sequence = 9U,
            .allowed = true,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &allowed));
    assert(task_wallpaper_tick(&task, 3U));
    assert(task.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_ALLOWED);

    command.type = APP_UI_CMD_WALLPAPER_RADIO_STOP;
    assert(task_wallpaper_handle_command(&task, &command, 4U));
    assert(task_wallpaper_radio_epoch(&task) != radio_epoch);
    assert(task_wallpaper_catalog_epoch(&task) == catalog_epoch);
    assert(task.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_ALLOWED);
    assert(task.state.carousel.current.item.item_id == 1U);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_CANCEL_TRANSFER);
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_STOP);
}

static void test_weather_task_uses_one_snapshot_per_open_session(void)
{
    counting_random_t counting = {0};
    const weather_random_source_t random = {
        .next_u32 = counting_next,
        .context = &counting,
    };
    task_weather_t task;
    app_ui_msg_t message;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WEATHER, APP_UI_CMD_OPEN_APP);

    task_weather_init(&task, random);
    assert(counting.provider_calls == 0U);
    assert(!weather_state_is_open(&task.state));
    assert(weather_state_snapshot(&task.state) == NULL);
    assert(!weather_state_begin_hold(&task.state, 0U));
    assert(!task_weather_take_state(&task, 0U, &message));

    assert(task_weather_handle_command(&task, &command, 1U));
    assert(counting.provider_calls == 1U);
    assert(weather_state_is_open(&task.state));
    assert(weather_state_snapshot(&task.state) != NULL);
    assert(task_weather_take_state(&task, 1U, &message));
    assert(message.payload.weather.status == APP_UI_WEATHER_STATUS_READY);
    assert(message.payload.weather.condition == WEATHER_ICON_SUN);
    assert(message.payload.weather.theme == WEATHER_THEME_SUNNY_WARM);
    assert(strcmp(message.payload.weather.name, "Sunny") == 0);
    const app_ui_weather_state_t snapshot_a = message.payload.weather;

    assert(!task_weather_handle_command(&task, &command, 2U));
    assert(counting.provider_calls == 1U);
    assert(!task_weather_take_state(&task, 2U, &message));

    command.type = APP_UI_CMD_REQUEST_STATE;
    assert(task_weather_handle_command(&task, &command, 3U));
    assert(counting.provider_calls == 1U);
    assert(task_weather_take_state(&task, 3U, &message));
    assert(memcmp(&message.payload.weather, &snapshot_a,
                  sizeof(snapshot_a)) == 0);

    for (uint64_t now_ms = 4U; now_ms < 10004U; ++now_ms) {
        assert(!task_weather_tick(&task, now_ms));
        assert(!task_weather_take_state(&task, now_ms, &message));
    }
    assert(counting.provider_calls == 1U);

    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_weather_handle_command(&task, &command, 10005U));
    assert(!weather_state_is_open(&task.state));
    assert(weather_state_snapshot(&task.state) == NULL);
    assert(!task_weather_take_state(&task, 10005U, &message));

    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_weather_handle_command(&task, &command, 10006U));
    assert(counting.provider_calls == 2U);
    assert(task_weather_take_state(&task, 10006U, &message));
    assert(message.payload.weather.status == APP_UI_WEATHER_STATUS_READY);
    assert(message.payload.weather.condition == WEATHER_ICON_CLOUD);
    assert(message.payload.weather.theme == WEATHER_THEME_CLOUDY);
    assert(strcmp(message.payload.weather.name, "Cloudy") == 0);
    assert(memcmp(&message.payload.weather, &snapshot_a,
                  sizeof(snapshot_a)) != 0);
}

static void test_weather_task_publishes_error_for_invalid_source(void)
{
    const weather_random_source_t random = {0};
    task_weather_t task;
    app_ui_msg_t message;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WEATHER, APP_UI_CMD_OPEN_APP);

    task_weather_init(&task, random);
    assert(task_weather_handle_command(&task, &command, 1U));
    assert(weather_state_is_open(&task.state));
    assert(weather_state_snapshot(&task.state) == NULL);
    assert(task_weather_take_state(&task, 1U, &message));
    assert(message.payload.weather.status == APP_UI_WEATHER_STATUS_ERROR);
    assert(message.payload.weather.condition == WEATHER_ICON_UNKNOWN);
    assert(message.payload.weather.theme == WEATHER_THEME_NEUTRAL);
    assert(strcmp(message.payload.weather.name, "Weather unavailable") == 0);
    assert(message.payload.weather.hold_active == 0U);
    assert(message.payload.weather.hold_percent == 0U);
    assert(message.payload.weather.exit_requested == 0U);
}

static void test_weather_hold_pipeline_preserves_session_snapshot(void)
{
    counting_random_t counting = {0};
    const weather_random_source_t random = {
        .next_u32 = counting_next,
        .context = &counting,
    };
    task_weather_t task;
    app_ui_msg_t message;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WEATHER, APP_UI_CMD_OPEN_APP);

    task_weather_init(&task, random);
    assert(task_weather_handle_command(&task, &command, 100U));
    assert(counting.provider_calls == 1U);
    assert(task_weather_take_state(&task, 100U, &message));
    assert(message.payload.weather.hold_active == 0U);
    assert(message.payload.weather.hold_percent == 0U);
    assert(message.payload.weather.exit_requested == 0U);
    const weather_snapshot_t snapshot =
        *weather_state_snapshot(&task.state);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_weather_handle_command(&task, &command, 1000U));
    assert(!task_weather_handle_command(&task, &command, 1001U));
    assert(task_weather_take_state(&task, 1000U, &message));
    assert(message.payload.weather.hold_active == 1U);
    assert(message.payload.weather.hold_percent == 0U);
    assert(message.payload.weather.exit_requested == 0U);
    assert(!task_weather_tick(&task, 1001U));
    assert(!task_weather_take_state(&task, 1001U, &message));
    assert(task_weather_tick(&task, 2999U));
    assert(weather_state_hold_percent(&task.state) == 99U);
    assert(task_weather_take_state(&task, 2999U, &message));
    assert(message.payload.weather.hold_active == 1U);
    assert(message.payload.weather.hold_percent == 99U);
    assert(message.payload.weather.exit_requested == 0U);
    assert(memcmp(weather_state_snapshot(&task.state), &snapshot,
                  sizeof(snapshot)) == 0);
    assert(counting.provider_calls == 1U);

    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_weather_handle_command(&task, &command, 2999U));
    assert(!task.exit_requested);
    assert(task_weather_take_state(&task, 2999U, &message));
    assert(message.payload.weather.hold_active == 0U);
    assert(message.payload.weather.hold_percent == 0U);
    assert(message.payload.weather.exit_requested == 0U);
    assert(memcmp(weather_state_snapshot(&task.state), &snapshot,
                  sizeof(snapshot)) == 0);
    assert(counting.provider_calls == 1U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_weather_handle_command(&task, &command, 4000U));
    assert(task_weather_take_state(&task, 4000U, &message));
    assert(task_weather_tick(&task, 6000U));
    assert(weather_state_hold_percent(&task.state) == 100U);
    assert(!task.exit_requested);
    assert(task_weather_take_state(&task, 6000U, &message));
    assert(message.payload.weather.hold_active == 1U);
    assert(message.payload.weather.hold_percent == 100U);
    assert(message.payload.weather.exit_requested == 0U);
    assert(memcmp(weather_state_snapshot(&task.state), &snapshot,
                  sizeof(snapshot)) == 0);

    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_weather_handle_command(&task, &command, 6000U));
    assert(task.exit_requested);
    assert(task_weather_take_state(&task, 6000U, &message));
    assert(message.payload.weather.hold_active == 0U);
    assert(message.payload.weather.hold_percent == 0U);
    assert(message.payload.weather.exit_requested == 1U);
    assert(counting.provider_calls == 1U);

    command.type = APP_UI_CMD_REQUEST_STATE;
    assert(task_weather_handle_command(&task, &command, 6001U));
    assert(!task.exit_requested);
    assert(task_weather_take_state(&task, 6001U, &message));
    assert(message.payload.weather.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_weather_handle_command(&task, &command, 7000U));
    assert(task_weather_tick(&task, 8000U));
    command.type = APP_UI_CMD_HOLD_CANCEL;
    assert(task_weather_handle_command(&task, &command, 8000U));
    assert(!task.exit_requested);
    assert(task_weather_take_state(&task, 8000U, &message));
    assert(message.payload.weather.hold_active == 0U);
    assert(message.payload.weather.hold_percent == 0U);
    assert(message.payload.weather.exit_requested == 0U);
    assert(counting.provider_calls == 1U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_weather_handle_command(&task, &command, 9000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_weather_handle_command(&task, &command, 11000U));
    assert(task.exit_requested);
    assert(task_weather_take_state(&task, 11000U, &message));
    assert(message.payload.weather.exit_requested == 1U);
    assert(counting.provider_calls == 1U);

    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_weather_handle_command(&task, &command, 11001U));
    assert(!weather_state_is_open(&task.state));
    assert(weather_state_snapshot(&task.state) == NULL);
    assert(!task.state.hold_active);
    assert(weather_state_hold_percent(&task.state) == 0U);
    assert(!task.exit_requested);
    assert(!task_weather_take_state(&task, 11001U, &message));

    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_weather_handle_command(&task, &command, 12000U));
    assert(counting.provider_calls == 2U);
    assert(task_weather_take_state(&task, 12000U, &message));
    assert(message.payload.weather.hold_active == 0U);
    assert(message.payload.weather.hold_percent == 0U);
    assert(message.payload.weather.exit_requested == 0U);
}

static void test_weather_release_catches_up_and_error_state_holds(void)
{
    task_weather_t task;
    app_ui_msg_t message;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WEATHER, APP_UI_CMD_OPEN_APP);

    task_weather_init(&task, (weather_random_source_t){0});
    assert(task_weather_handle_command(&task, &command, 0U));
    assert(task_weather_take_state(&task, 0U, &message));

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_weather_handle_command(&task, &command, 100U));
    assert(task_weather_take_state(&task, 100U, &message));
    assert(message.payload.weather.status == APP_UI_WEATHER_STATUS_ERROR);
    assert(message.payload.weather.hold_active == 1U);
    assert(message.payload.weather.hold_percent == 0U);

    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_weather_handle_command(
        &task, &command, 100U + WEATHER_HOLD_DURATION_MS));
    assert(task.exit_requested);
    assert(task_weather_take_state(
        &task, 100U + WEATHER_HOLD_DURATION_MS, &message));
    assert(message.payload.weather.status == APP_UI_WEATHER_STATUS_ERROR);
    assert(message.payload.weather.hold_active == 0U);
    assert(message.payload.weather.hold_percent == 0U);
    assert(message.payload.weather.exit_requested == 1U);
}

static void test_pomodoro_task_commands_are_value_only(void)
{
    task_pomodoro_t task;
    app_ui_msg_t message;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_POMODORO, APP_UI_CMD_POMODORO_SET_DURATION);

    task_pomodoro_init(&task, 0U);
    command.payload.pomodoro_duration.phase = POMODORO_PHASE_FOCUS;
    command.payload.pomodoro_duration.seconds = 1U;
    assert(task_pomodoro_handle_command(&task, &command, 10U));
    assert(task_pomodoro_take_state(&task, 10U, &message));
    assert(message.payload.pomodoro.duration_seconds == 1U);
    assert(message.payload.pomodoro.remaining_seconds == 1U);
    assert(pomodoro_state_configured_duration(
               &task.state, POMODORO_PHASE_FOCUS) == 1000U);

    command.payload.pomodoro_duration.phase = POMODORO_PHASE_SHORT_BREAK;
    command.payload.pomodoro_duration.seconds = 1500U;
    assert(task_pomodoro_handle_command(&task, &command, 11U));
    assert(pomodoro_state_configured_duration(
               &task.state, POMODORO_PHASE_SHORT_BREAK) == 1500U * 1000U);
    assert(task_pomodoro_take_state(&task, 11U, &message));
    assert(message.payload.pomodoro.duration_seconds == 1U);

    command.payload.pomodoro_duration.phase = POMODORO_PHASE_LONG_BREAK;
    command.payload.pomodoro_duration.seconds = 5999U;
    assert(task_pomodoro_handle_command(&task, &command, 12U));
    assert(pomodoro_state_configured_duration(
               &task.state, POMODORO_PHASE_LONG_BREAK) == 5999U * 1000U);
    assert(task_pomodoro_take_state(&task, 12U, &message));
    assert(message.payload.pomodoro.duration_seconds == 1U);

    command.payload.pomodoro_duration.seconds = 536870972U;
    assert(!task_pomodoro_handle_command(&task, &command, 20U));

    command.type = APP_UI_CMD_POMODORO_START;
    assert(task_pomodoro_handle_command(&task, &command, 100U));
    assert(task_pomodoro_tick(&task, 600U));
    assert(task_pomodoro_take_state(&task, 600U, &message));
    assert(message.payload.pomodoro.remaining_seconds == 1U);

    command.type = APP_UI_CMD_POMODORO_PAUSE;
    assert(task_pomodoro_handle_command(&task, &command, 700U));
}

static void test_codex_and_wallpaper_tasks_publish_snapshots(void)
{
    task_codex_usage_t codex;
    task_wallpaper_t wallpaper;
    app_ui_msg_t message;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_CODEX_USAGE, APP_UI_CMD_CODEX_USAGE_REFRESH);

    task_codex_usage_init(&codex, 0U);
    assert(task_codex_usage_take_state(&codex, 0U, &message));
    assert(message.payload.codex_usage.session_percent == 68U);
    assert(task_codex_usage_handle_command(&codex, &command, 10U));
    assert(task_codex_usage_take_state(&codex, 10U, &message));
    assert(message.payload.codex_usage.session_percent == 99U);

    open_wallpaper_with_builtin(&wallpaper, 20U, &message);
    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_REQUEST_STATE);
    assert(task_wallpaper_handle_command(&wallpaper, &command, 20U));
    assert(task_wallpaper_take_state(&wallpaper, 20U, &message));
    assert(message.payload.wallpaper.carousel.selected_item_id == 1U);
}

static void test_pomodoro_hold_pipeline(void)
{
    app_ui_msg_t message;
    task_pomodoro_t pomodoro;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_POMODORO, APP_UI_CMD_HOLD_BEGIN);

    task_pomodoro_init(&pomodoro, 100U);
    assert(task_pomodoro_take_state(&pomodoro, 100U, &message));
    assert(task_pomodoro_handle_command(&pomodoro, &command, 100U));
    assert(task_pomodoro_take_state(&pomodoro, 100U, &message));
    assert(message.payload.pomodoro.hold_active == 1U);
    assert(message.payload.pomodoro.hold_percent == 0U);
    assert(message.payload.pomodoro.exit_requested == 0U);

    assert(task_pomodoro_tick(&pomodoro, 2099U));
    assert(task_pomodoro_take_state(&pomodoro, 2099U, &message));
    assert(message.payload.pomodoro.hold_percent == 99U);
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 2099U));
    assert(task_pomodoro_take_state(&pomodoro, 2099U, &message));
    assert(message.payload.pomodoro.hold_active == 0U);
    assert(message.payload.pomodoro.hold_percent == 0U);
    assert(message.payload.pomodoro.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 3000U));
    assert(task_pomodoro_take_state(&pomodoro, 3000U, &message));
    assert(task_pomodoro_tick(&pomodoro, 4000U));
    assert(task_pomodoro_take_state(&pomodoro, 4000U, &message));
    assert(message.payload.pomodoro.hold_percent == 50U);
    command.type = APP_UI_CMD_HOLD_CANCEL;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 4000U));
    assert(task_pomodoro_take_state(&pomodoro, 4000U, &message));
    assert(message.payload.pomodoro.hold_active == 0U);
    assert(message.payload.pomodoro.hold_percent == 0U);
    assert(message.payload.pomodoro.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 5000U));
    assert(task_pomodoro_take_state(&pomodoro, 5000U, &message));
    assert(task_pomodoro_tick(&pomodoro, 7000U));
    assert(task_pomodoro_take_state(&pomodoro, 7000U, &message));
    assert(message.payload.pomodoro.hold_percent == 100U);
    assert(message.payload.pomodoro.exit_requested == 0U);
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 7000U));
    assert(task_pomodoro_take_state(&pomodoro, 7000U, &message));
    assert(message.payload.pomodoro.hold_active == 0U);
    assert(message.payload.pomodoro.exit_requested == 1U);

    command.type = APP_UI_CMD_HOLD_CANCEL;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 7001U));
    assert(task_pomodoro_take_state(&pomodoro, 7001U, &message));
    assert(message.payload.pomodoro.hold_active == 0U);
    assert(message.payload.pomodoro.hold_percent == 0U);
    assert(message.payload.pomodoro.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 8000U));
    assert(task_pomodoro_tick(&pomodoro, 10000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 10000U));
    assert(task_pomodoro_take_state(&pomodoro, 10000U, &message));
    assert(message.payload.pomodoro.exit_requested == 1U);
    command.type = APP_UI_CMD_REQUEST_STATE;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 10001U));
    assert(task_pomodoro_take_state(&pomodoro, 10001U, &message));
    assert(message.payload.pomodoro.exit_requested == 0U);
}

static void test_pomodoro_release_confirmed_hold_matrix(void)
{
    app_ui_msg_t message;
    task_pomodoro_t task;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_POMODORO, APP_UI_CMD_HOLD_BEGIN);

    task_pomodoro_init(&task, 0U);
    assert(task_pomodoro_take_state(&task, 0U, &message));

    assert(task_pomodoro_handle_command(&task, &command, 100U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_pomodoro_handle_command(&task, &command, 2099U));
    assert(task_pomodoro_take_state(&task, 2099U, &message));
    assert(message.payload.pomodoro.hold_active == 0U);
    assert(message.payload.pomodoro.hold_percent == 0U);
    assert(message.payload.pomodoro.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_pomodoro_handle_command(&task, &command, 3000U));
    assert(task_pomodoro_tick(&task, 5000U));
    assert(task_pomodoro_take_state(&task, 5000U, &message));
    assert(message.payload.pomodoro.hold_active == 1U);
    assert(message.payload.pomodoro.hold_percent == 100U);
    assert(message.payload.pomodoro.exit_requested == 0U);
    command.type = APP_UI_CMD_HOLD_CANCEL;
    assert(task_pomodoro_handle_command(&task, &command, 5001U));
    assert(task_pomodoro_take_state(&task, 5001U, &message));
    assert(message.payload.pomodoro.hold_active == 0U);
    assert(message.payload.pomodoro.hold_percent == 0U);
    assert(message.payload.pomodoro.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_pomodoro_handle_command(&task, &command, 6000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_pomodoro_handle_command(&task, &command, 8000U));
    assert(task_pomodoro_take_state(&task, 8000U, &message));
    assert(message.payload.pomodoro.hold_active == 0U);
    assert(message.payload.pomodoro.hold_percent == 0U);
    assert(message.payload.pomodoro.exit_requested == 1U);

    command.type = APP_UI_CMD_HOLD_CANCEL;
    assert(task_pomodoro_handle_command(&task, &command, 8001U));
    assert(task_pomodoro_take_state(&task, 8001U, &message));
    assert(message.payload.pomodoro.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_pomodoro_handle_command(&task, &command, 9000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_pomodoro_handle_command(&task, &command, 11000U));
    assert(task_pomodoro_take_state(&task, 11000U, &message));
    assert(message.payload.pomodoro.exit_requested == 1U);
}

static void test_codex_usage_hold_pipeline(void)
{
    app_ui_msg_t message;
    task_codex_usage_t codex;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_CODEX_USAGE, APP_UI_CMD_HOLD_BEGIN);

    task_codex_usage_init(&codex, 100U);
    assert(task_codex_usage_take_state(&codex, 100U, &message));
    assert(task_codex_usage_handle_command(&codex, &command, 100U));
    assert(task_codex_usage_take_state(&codex, 100U, &message));
    assert(message.payload.codex_usage.hold_active == 1U);
    assert(message.payload.codex_usage.hold_percent == 0U);
    assert(message.payload.codex_usage.exit_requested == 0U);

    assert(task_codex_usage_tick(&codex, 2099U));
    assert(task_codex_usage_take_state(&codex, 2099U, &message));
    assert(message.payload.codex_usage.hold_percent == 99U);
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_codex_usage_handle_command(&codex, &command, 2099U));
    assert(task_codex_usage_take_state(&codex, 2099U, &message));
    assert(message.payload.codex_usage.hold_active == 0U);
    assert(message.payload.codex_usage.hold_percent == 0U);
    assert(message.payload.codex_usage.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_codex_usage_handle_command(&codex, &command, 3000U));
    assert(task_codex_usage_take_state(&codex, 3000U, &message));
    assert(task_codex_usage_tick(&codex, 4000U));
    assert(task_codex_usage_take_state(&codex, 4000U, &message));
    assert(message.payload.codex_usage.hold_percent == 50U);
    command.type = APP_UI_CMD_HOLD_CANCEL;
    assert(task_codex_usage_handle_command(&codex, &command, 4000U));
    assert(task_codex_usage_take_state(&codex, 4000U, &message));
    assert(message.payload.codex_usage.hold_active == 0U);
    assert(message.payload.codex_usage.hold_percent == 0U);
    assert(message.payload.codex_usage.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_codex_usage_handle_command(&codex, &command, 5000U));
    assert(task_codex_usage_take_state(&codex, 5000U, &message));
    assert(task_codex_usage_tick(&codex, 7000U));
    assert(task_codex_usage_take_state(&codex, 7000U, &message));
    assert(message.payload.codex_usage.hold_percent == 100U);
    assert(message.payload.codex_usage.exit_requested == 0U);
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_codex_usage_handle_command(&codex, &command, 7000U));
    assert(task_codex_usage_take_state(&codex, 7000U, &message));
    assert(message.payload.codex_usage.exit_requested == 1U);

    command.type = APP_UI_CMD_HOLD_CANCEL;
    assert(task_codex_usage_handle_command(&codex, &command, 7001U));
    assert(task_codex_usage_take_state(&codex, 7001U, &message));
    assert(message.payload.codex_usage.hold_active == 0U);
    assert(message.payload.codex_usage.hold_percent == 0U);
    assert(message.payload.codex_usage.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_codex_usage_handle_command(&codex, &command, 8000U));
    assert(task_codex_usage_tick(&codex, 10000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_codex_usage_handle_command(&codex, &command, 10000U));
    assert(task_codex_usage_take_state(&codex, 10000U, &message));
    assert(message.payload.codex_usage.exit_requested == 1U);
    command.type = APP_UI_CMD_REQUEST_STATE;
    assert(task_codex_usage_handle_command(&codex, &command, 10001U));
    assert(task_codex_usage_take_state(&codex, 10001U, &message));
    assert(message.payload.codex_usage.exit_requested == 0U);
}

static void test_wallpaper_hold_pipeline(void)
{
    app_ui_msg_t message;
    task_wallpaper_t wallpaper;
    task_wallpaper_worker_command_t worker_command;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_HOLD_BEGIN);

    open_wallpaper_with_builtin(&wallpaper, 0U, &message);
    assert(task_wallpaper_handle_command(&wallpaper, &command, 100U));
    assert(task_wallpaper_take_state(&wallpaper, 100U, &message));
    assert(message.payload.wallpaper.hold_active == 1U);
    assert(message.payload.wallpaper.hold_percent == 0U);
    assert(message.payload.wallpaper.exit_requested == 0U);

    assert(task_wallpaper_tick(&wallpaper, 2099U));
    assert(task_wallpaper_take_state(&wallpaper, 2099U, &message));
    assert(message.payload.wallpaper.hold_percent == 99U);
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 2099U));
    assert(task_wallpaper_take_state(&wallpaper, 2099U, &message));
    assert(message.payload.wallpaper.hold_active == 0U);
    assert(message.payload.wallpaper.hold_percent == 0U);
    assert(message.payload.wallpaper.exit_requested == 0U);
    assert(message.payload.wallpaper.page == WALLPAPER_PAGE_CAROUSEL);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 3000U));
    assert(task_wallpaper_take_state(&wallpaper, 3000U, &message));
    assert(task_wallpaper_tick(&wallpaper, 4000U));
    assert(task_wallpaper_take_state(&wallpaper, 4000U, &message));
    assert(message.payload.wallpaper.hold_percent == 50U);
    command.type = APP_UI_CMD_HOLD_CANCEL;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 4000U));
    assert(task_wallpaper_take_state(&wallpaper, 4000U, &message));
    assert(message.payload.wallpaper.hold_active == 0U);
    assert(message.payload.wallpaper.hold_percent == 0U);
    assert(message.payload.wallpaper.exit_requested == 0U);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 5000U));
    assert(task_wallpaper_take_state(&wallpaper, 5000U, &message));
    assert(task_wallpaper_tick(&wallpaper, 7000U));
    assert(task_wallpaper_take_state(&wallpaper, 7000U, &message));
    assert(message.payload.wallpaper.hold_percent == 100U);
    assert(message.payload.wallpaper.exit_requested == 0U);
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 7000U));
    assert(task_wallpaper_take_state(&wallpaper, 7000U, &message));
    assert(message.payload.wallpaper.page == WALLPAPER_PAGE_HOME);
    assert(message.payload.wallpaper.exit_requested == 1U);
    assert(!task_wallpaper_take_worker_command(
        &wallpaper, &worker_command));
    command.type = APP_UI_CMD_WALLPAPER_RADIO_STOP;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 7000U));
    assert(task_wallpaper_take_worker_command(
        &wallpaper, &worker_command));
    assert(worker_command.type ==
           TASK_WALLPAPER_WORKER_CANCEL_TRANSFER);
    assert(task_wallpaper_take_worker_command(
        &wallpaper, &worker_command));
    assert(worker_command.type ==
           TASK_WALLPAPER_WORKER_RADIO_STOP);

    command.type = APP_UI_CMD_HOLD_CANCEL;
    assert(!task_wallpaper_handle_command(&wallpaper, &command, 7001U));
    assert(task_wallpaper_take_state(&wallpaper, 7001U, &message));
    assert(message.payload.wallpaper.hold_active == 0U);
    assert(message.payload.wallpaper.hold_percent == 0U);
    assert(message.payload.wallpaper.exit_requested == 0U);

    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 8000U));
    command.type = APP_UI_CMD_WALLPAPER_RADIO_START;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 8000U));
    assert(task_wallpaper_take_worker_command(
        &wallpaper, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_RADIO_START);
    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 9000U));
    assert(task_wallpaper_tick(&wallpaper, 11000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 11000U));
    assert(task_wallpaper_take_state(&wallpaper, 11000U, &message));
    assert(message.payload.wallpaper.exit_requested == 1U);
    assert(!task_wallpaper_take_worker_command(
        &wallpaper, &worker_command));
    command.type = APP_UI_CMD_WALLPAPER_RADIO_STOP;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 11000U));
    assert(task_wallpaper_take_worker_command(
        &wallpaper, &worker_command));
    assert(worker_command.type ==
           TASK_WALLPAPER_WORKER_CANCEL_TRANSFER);
    assert(task_wallpaper_take_worker_command(
        &wallpaper, &worker_command));
    assert(worker_command.type ==
           TASK_WALLPAPER_WORKER_RADIO_STOP);
    command.type = APP_UI_CMD_REQUEST_STATE;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 11001U));
    assert(task_wallpaper_take_state(&wallpaper, 11001U, &message));
    assert(message.payload.wallpaper.exit_requested == 0U);

    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 12000U));
    assert(task_wallpaper_take_state(&wallpaper, 12000U, &message));
    assert(message.payload.wallpaper.page == WALLPAPER_PAGE_CAROUSEL);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 13000U));
    assert(task_wallpaper_tick(&wallpaper, 15000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 15000U));
    assert(task_wallpaper_take_state(&wallpaper, 15000U, &message));
    assert(message.payload.wallpaper.page == WALLPAPER_PAGE_HOME);
    assert(message.payload.wallpaper.hold_active == 0U);
    assert(message.payload.wallpaper.hold_percent == 0U);
    assert(message.payload.wallpaper.exit_requested == 1U);
}

static void test_hold_release_catches_up_without_tick(void)
{
    app_ui_msg_t message;
    app_ui_command_t command;

    task_pomodoro_t pomodoro;
    task_pomodoro_init(&pomodoro, 0U);
    assert(task_pomodoro_take_state(&pomodoro, 0U, &message));
    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_POMODORO, APP_UI_CMD_HOLD_BEGIN);
    assert(task_pomodoro_handle_command(&pomodoro, &command, 100U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 2099U));
    assert(task_pomodoro_take_state(&pomodoro, 2099U, &message));
    assert(message.payload.pomodoro.exit_requested == 0U);
    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 3000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_pomodoro_handle_command(&pomodoro, &command, 5000U));
    assert(task_pomodoro_take_state(&pomodoro, 5000U, &message));
    assert(message.payload.pomodoro.exit_requested == 1U);

    task_codex_usage_t codex;
    task_codex_usage_init(&codex, 0U);
    assert(task_codex_usage_take_state(&codex, 0U, &message));
    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_CODEX_USAGE, APP_UI_CMD_HOLD_BEGIN);
    assert(task_codex_usage_handle_command(&codex, &command, 100U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_codex_usage_handle_command(&codex, &command, 2099U));
    assert(task_codex_usage_take_state(&codex, 2099U, &message));
    assert(message.payload.codex_usage.exit_requested == 0U);
    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_codex_usage_handle_command(&codex, &command, 3000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_codex_usage_handle_command(&codex, &command, 5000U));
    assert(task_codex_usage_take_state(&codex, 5000U, &message));
    assert(message.payload.codex_usage.exit_requested == 1U);

    task_wallpaper_t wallpaper;
    open_wallpaper_with_builtin(&wallpaper, 0U, &message);
    command = (app_ui_command_t)APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_HOLD_BEGIN);
    assert(task_wallpaper_handle_command(&wallpaper, &command, 100U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 2099U));
    assert(task_wallpaper_take_state(&wallpaper, 2099U, &message));
    assert(message.payload.wallpaper.page == WALLPAPER_PAGE_CAROUSEL);
    assert(message.payload.wallpaper.exit_requested == 0U);
    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 3000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 5000U));
    assert(task_wallpaper_take_state(&wallpaper, 5000U, &message));
    assert(message.payload.wallpaper.page == WALLPAPER_PAGE_HOME);
    assert(message.payload.wallpaper.exit_requested == 1U);
}

static void test_codex_edge_swipe_publishes_cleared_hold_and_exit(void)
{
    task_codex_usage_t codex;
    app_ui_msg_t message;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_CODEX_USAGE, APP_UI_CMD_HOLD_BEGIN);

    task_codex_usage_init(&codex, 0U);
    assert(task_codex_usage_take_state(&codex, 0U, &message));
    assert(task_codex_usage_handle_command(&codex, &command, 100U));
    assert(task_codex_usage_take_state(&codex, 100U, &message));
    assert(task_codex_usage_tick(&codex, 1100U));
    assert(task_codex_usage_take_state(&codex, 1100U, &message));
    assert(message.payload.codex_usage.hold_active == 1U);
    assert(message.payload.codex_usage.hold_percent == 50U);

    command.type = APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE;
    assert(task_codex_usage_handle_command(&codex, &command, 1101U));
    assert(task_codex_usage_take_state(&codex, 1101U, &message));
    assert(message.payload.codex_usage.page == CODEX_USAGE_PAGE_A);
    assert(message.payload.codex_usage.hold_active == 0U);
    assert(message.payload.codex_usage.hold_percent == 0U);
    assert(message.payload.codex_usage.exit_requested == 0U);

    command.type = APP_UI_CMD_CODEX_USAGE_NEXT_PAGE;
    assert(task_codex_usage_handle_command(&codex, &command, 1200U));
    assert(task_codex_usage_take_state(&codex, 1200U, &message));
    assert(message.payload.codex_usage.page == CODEX_USAGE_PAGE_B);

    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_codex_usage_handle_command(&codex, &command, 2000U));
    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(task_codex_usage_handle_command(&codex, &command, 4000U));
    assert(task_codex_usage_take_state(&codex, 4000U, &message));
    assert(message.payload.codex_usage.exit_requested == 1U);

    command.type = APP_UI_CMD_CODEX_USAGE_NEXT_PAGE;
    assert(task_codex_usage_handle_command(&codex, &command, 4001U));
    assert(task_codex_usage_take_state(&codex, 4001U, &message));
    assert(message.payload.codex_usage.page == CODEX_USAGE_PAGE_B);
    assert(message.payload.codex_usage.hold_active == 0U);
    assert(message.payload.codex_usage.hold_percent == 0U);
    assert(message.payload.codex_usage.exit_requested == 0U);
}

static void test_wallpaper_close_cancels_fullscreen_hold(void)
{
    task_wallpaper_t wallpaper;
    app_ui_msg_t message;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_SELECT);

    open_wallpaper_with_builtin(&wallpaper, 0U, &message);
    command.type = APP_UI_CMD_HOLD_BEGIN;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 100U));
    assert(task_wallpaper_tick(&wallpaper, 1100U));
    assert(task_wallpaper_take_state(&wallpaper, 1100U, &message));
    assert(message.payload.wallpaper.page == WALLPAPER_PAGE_CAROUSEL);
    assert(message.payload.wallpaper.hold_active == 1U);
    assert(message.payload.wallpaper.hold_percent == 50U);

    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_wallpaper_handle_command(&wallpaper, &command, 1101U));
    assert(task_wallpaper_take_state(&wallpaper, 1101U, &message));
    assert(message.payload.wallpaper.page == WALLPAPER_PAGE_HOME);
    assert(message.payload.wallpaper.carousel.selected_item_id == 1U);
    assert(message.payload.wallpaper.carousel.total_count == 1U);
    assert(message.payload.wallpaper.carousel.current.valid == 1U);
    assert(message.payload.wallpaper.hold_active == 0U);
    assert(message.payload.wallpaper.hold_percent == 0U);
    assert(message.payload.wallpaper.exit_requested == 0U);
    assert(wallpaper.hold_started_ms == 0U);

    command.type = APP_UI_CMD_HOLD_RELEASE;
    assert(!task_wallpaper_handle_command(&wallpaper, &command, 2100U));
    assert(!task_wallpaper_take_state(&wallpaper, 2100U, &message));
}

static void test_wallpaper_playback_handshake_is_sequence_matched(void)
{
    task_wallpaper_t task;
    app_ui_msg_t message;
    task_wallpaper_worker_command_t worker_command;
    app_ui_command_t command = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_CMD_WALLPAPER_CATALOG_REQUEST);

    task_wallpaper_init(&task);
    assert(task_wallpaper_handle_command(&task, &command, 1U));
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_LOAD_CAROUSEL);
    const uint64_t epoch = worker_command.catalog_epoch;
    command.type = APP_UI_CMD_OPEN_APP;
    assert(task_wallpaper_handle_command(&task, &command, 1U));
    const app_ui_wallpaper_carousel_state_t carousel =
        wallpaper_single_carousel(
            1U, 77U, APP_UI_WALLPAPER_MEDIA_ANIMATION);
    const task_wallpaper_worker_result_t repository =
        wallpaper_normalized_result(&worker_command, 3U, &carousel);
    assert(task_wallpaper_enqueue_worker_result(&task, &repository));
    assert(task_wallpaper_tick(&task, 2U));
    assert(task_wallpaper_take_state(&task, 2U, &message));

    command.type = APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST;
    command.sequence = 41U;
    command.payload.wallpaper_item.item_id = 77U;
    assert(task_wallpaper_handle_command(&task, &command, 3U));
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_PLAYBACK_START);
    assert(worker_command.item_id == 77U);
    assert(worker_command.request_sequence == 41U);
    assert(task.playback_request_sequence == 41U);
    assert(task.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_PENDING);
    assert(!task_wallpaper_handle_command(&task, &command, 4U));

    command.sequence = 42U;
    assert(task_wallpaper_handle_command(&task, &command, 4U));
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_PLAYBACK_START);
    assert(worker_command.request_sequence == 42U);

    const task_wallpaper_worker_result_t allowed = {
        .catalog_epoch = epoch,
        .type = TASK_WALLPAPER_RESULT_PLAYBACK_GATE,
        .payload.playback_gate = {
            .item_id = 77U,
            .request_sequence = 41U,
            .allowed = true,
        },
    };
    assert(task_wallpaper_enqueue_worker_result(&task, &allowed));
    assert(!task_wallpaper_tick(&task, 5U));
    assert(task.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_PENDING);
    task_wallpaper_worker_result_t current_allowed = allowed;
    current_allowed.payload.playback_gate.request_sequence = 42U;
    assert(task_wallpaper_enqueue_worker_result(&task, &current_allowed));
    assert(task_wallpaper_tick(&task, 5U));
    assert(task_wallpaper_take_state(&task, 5U, &message));
    assert(message.payload.wallpaper.playback_item_id == 77U);
    assert(message.payload.wallpaper.playback_request_sequence == 42U);
    assert(message.payload.wallpaper.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_ALLOWED);

    command.type = APP_UI_CMD_WALLPAPER_PLAYBACK_STOP;
    assert(task_wallpaper_handle_command(&task, &command, 6U));
    assert(task_wallpaper_take_worker_command(&task, &worker_command));
    assert(worker_command.type == TASK_WALLPAPER_WORKER_PLAYBACK_STOP);
    assert(task.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_NONE);

    command.type = APP_UI_CMD_CLOSE_APP;
    assert(task_wallpaper_handle_command(&task, &command, 7U));
    const task_wallpaper_worker_result_t late = allowed;
    assert(task_wallpaper_enqueue_worker_result(&task, &late));
    assert(!task_wallpaper_tick(&task, 8U));
    assert(task.playback_permission ==
           APP_UI_WALLPAPER_PLAYBACK_NONE);
}

int main(void)
{
    test_weather_random_provider_generates_each_condition();
    test_weather_theme_is_derived_from_condition();
    test_weather_cache_is_atomic_and_bounded();
    test_pomodoro_state_machine_and_duration_setting();
    test_pomodoro_phase_duration_and_ordinal_matrix();
    test_pomodoro_start_pause_reset_and_current_phase_update();
    test_codex_demo_cache_and_formatting();
    test_wallpaper_carousel_domain_v11();
    test_wallpaper_dual_epoch_task_v7();
    test_weather_task_uses_one_snapshot_per_open_session();
    test_weather_task_publishes_error_for_invalid_source();
    test_weather_hold_pipeline_preserves_session_snapshot();
    test_weather_release_catches_up_and_error_state_holds();
    test_pomodoro_task_commands_are_value_only();
    test_codex_and_wallpaper_tasks_publish_snapshots();
    test_pomodoro_hold_pipeline();
    test_pomodoro_release_confirmed_hold_matrix();
    test_codex_usage_hold_pipeline();
    test_wallpaper_hold_pipeline();
    test_hold_release_catches_up_without_tick();
    test_codex_edge_swipe_publishes_cleared_hold_and_exit();
    test_wallpaper_close_cancels_fullscreen_hold();
    test_wallpaper_playback_handshake_is_sequence_matched();
    puts("EEBADGE_DOMAIN_MODELS_OK weather=8 sessions=2 pomodoro=1 codex_demo=4 wallpaper=1 hold=4");
    return 0;
}
