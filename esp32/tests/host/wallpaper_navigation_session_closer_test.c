#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_events.h"
#include "wallpaper_navigation_session_closer.h"

#define LOG_CAPACITY 32U

static app_ui_command_t s_log[LOG_CAPACITY];
static size_t s_count;
static size_t s_failures_remaining;

esp_err_t app_wallpaper_navigation_enqueue(
    const app_ui_command_t *command)
{
    assert(command != NULL);
    assert(s_count < LOG_CAPACITY);
    s_log[s_count++] = *command;
    if (s_failures_remaining != 0U) {
        --s_failures_remaining;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static void reset_fake(void)
{
    memset(s_log, 0, sizeof(s_log));
    s_count = 0U;
    s_failures_remaining = 0U;
}

static void assert_reserved_zero(
    wallpaper_navigation_session_closer_state_t state)
{
    for (size_t index = 0U; index < sizeof(state.reserved); ++index) {
        assert(state.reserved[index] == 0U);
    }
}

static void test_end_retry_gates_successor_begin(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_end(11U, 100U));
    assert(wallpaper_navigation_session_closer_request_begin(12U, 100U));
    assert(s_count == 1U &&
           s_log[0].type ==
               APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[0].payload.wallpaper_navigation_session.session_epoch ==
           11U);
    wallpaper_navigation_session_closer_tick(119U);
    assert(s_count == 1U);
    wallpaper_navigation_session_closer_tick(120U);
    assert(s_count == 3U);
    assert(s_log[1].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[2].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[2].payload.wallpaper_navigation_session.session_epoch ==
           12U);
    wallpaper_navigation_session_closer_observe_active(12U, 121U);
    assert(wallpaper_navigation_session_closer_get_state().phase ==
           WALLPAPER_SESSION_CLOSER_IDLE);
}

static void test_end_exhaustion_still_gates_successor(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 3U;
    assert(wallpaper_navigation_session_closer_request_end(21U, 10U));
    assert(wallpaper_navigation_session_closer_request_begin(22U, 10U));
    wallpaper_navigation_session_closer_tick(29U);
    assert(s_count == 1U);
    wallpaper_navigation_session_closer_tick(30U);
    assert(s_count == 2U);
    wallpaper_navigation_session_closer_tick(49U);
    assert(s_count == 2U);
    wallpaper_navigation_session_closer_tick(50U);
    assert(s_count == 4U);
    assert(s_log[0].type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[1].type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[2].type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[3].type == APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    wallpaper_navigation_session_closer_state_t state =
        wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_WAIT_BEGIN_ECHO);
    assert(state.ending_epoch == 21U);
    assert(state.successor_epoch == 22U);
    assert(state.attempts == 1U);
    assert(state.next_due_ms == 550U);
    assert_reserved_zero(state);
}

static void test_begin_exhaustion_uses_exact_retry_schedule(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 3U;
    assert(wallpaper_navigation_session_closer_request_begin(31U, 200U));
    wallpaper_navigation_session_closer_tick(219U);
    assert(s_count == 1U);
    wallpaper_navigation_session_closer_tick(220U);
    assert(s_count == 2U);
    wallpaper_navigation_session_closer_tick(239U);
    assert(s_count == 2U);
    wallpaper_navigation_session_closer_tick(240U);
    assert(s_count == 3U);
    wallpaper_navigation_session_closer_state_t state =
        wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_UNAVAILABLE);
    assert(state.successor_epoch == 31U);
    assert(state.attempts == 3U);
    assert(state.next_due_ms == 240U);
    assert(state.timer_identity != 0U);
    assert_reserved_zero(state);
}

static void test_begin_echo_deadline_is_500_ms(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    assert(wallpaper_navigation_session_closer_request_begin(41U, 100U));
    wallpaper_navigation_session_closer_tick(599U);
    assert(wallpaper_navigation_session_closer_get_state().phase ==
           WALLPAPER_SESSION_CLOSER_WAIT_BEGIN_ECHO);
    wallpaper_navigation_session_closer_observe_active(41U, 599U);
    assert(wallpaper_navigation_session_closer_get_state().phase ==
           WALLPAPER_SESSION_CLOSER_IDLE);

    reset_fake();
    wallpaper_navigation_session_closer_init();
    assert(wallpaper_navigation_session_closer_request_begin(42U, 100U));
    wallpaper_navigation_session_closer_tick(599U);
    assert(wallpaper_navigation_session_closer_get_state().phase ==
           WALLPAPER_SESSION_CLOSER_WAIT_BEGIN_ECHO);
    wallpaper_navigation_session_closer_tick(600U);
    wallpaper_navigation_session_closer_state_t state =
        wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_UNAVAILABLE);
    assert(state.successor_epoch == 42U);
    assert(state.next_due_ms == 600U);
}

static void test_equal_requests_are_idempotent_and_different_are_refused(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_end(51U, 10U));
    assert(s_count == 1U);
    assert(wallpaper_navigation_session_closer_request_end(51U, 11U));
    assert(!wallpaper_navigation_session_closer_request_end(52U, 11U));
    assert(s_count == 1U);
    assert(wallpaper_navigation_session_closer_request_begin(53U, 11U));
    assert(wallpaper_navigation_session_closer_request_begin(53U, 12U));
    assert(!wallpaper_navigation_session_closer_request_begin(54U, 12U));
    assert(s_count == 1U);

    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_begin(61U, 20U));
    assert(wallpaper_navigation_session_closer_request_begin(61U, 21U));
    assert(!wallpaper_navigation_session_closer_request_begin(62U, 21U));
    assert(s_count == 1U);
}

static void test_unavailable_retains_diagnostics_and_late_echo_is_inert(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 3U;
    assert(wallpaper_navigation_session_closer_request_begin(71U, 0U));
    wallpaper_navigation_session_closer_tick(20U);
    wallpaper_navigation_session_closer_tick(40U);
    wallpaper_navigation_session_closer_state_t state =
        wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_UNAVAILABLE);
    const uint64_t timer_identity = state.timer_identity;
    const uint64_t next_due_ms = state.next_due_ms;
    const uint8_t attempts = state.attempts;

    wallpaper_navigation_session_closer_observe_active(71U, 41U);
    state = wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_UNAVAILABLE);
    assert(state.successor_epoch == 71U);
    assert(state.timer_identity == timer_identity);
    assert(state.next_due_ms == next_due_ms);
    assert(state.attempts == attempts);
    assert(wallpaper_navigation_session_closer_request_begin(71U, 42U));
    assert(s_count == 3U);

    assert(wallpaper_navigation_session_closer_request_begin(72U, 42U));
    assert(s_count == 4U);
    state = wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_WAIT_BEGIN_ECHO);
    assert(state.successor_epoch == 72U);
}

static void test_timer_identity_is_process_lifetime_monotonic(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_begin(81U, 0U));
    const uint64_t first =
        wallpaper_navigation_session_closer_get_state().timer_identity;
    assert(first != 0U);

    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_begin(82U, 0U));
    const uint64_t second =
        wallpaper_navigation_session_closer_get_state().timer_identity;
    assert(second > first);
}

int main(void)
{
    test_end_retry_gates_successor_begin();
    test_end_exhaustion_still_gates_successor();
    test_begin_exhaustion_uses_exact_retry_schedule();
    test_begin_echo_deadline_is_500_ms();
    test_equal_requests_are_idempotent_and_different_are_refused();
    test_unavailable_retains_diagnostics_and_late_echo_is_inert();
    test_timer_identity_is_process_lifetime_monotonic();
    puts("EEBADGE_WALLPAPER_SESSION_CLOSER_OK retries=3 cadence=20ms echo=500ms");
    return 0;
}
