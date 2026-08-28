#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "app_bridge.h"
#include "wallpaper_navigation_session_closer.h"

#define LOG_CAPACITY 32U

void wallpaper_navigation_session_closer_test_seed_timer_identity(
    uint64_t timer_identity);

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

static void test_request_end_phase_epoch_matrix(void)
{
    /* IDLE: zero is invalid; a nonzero epoch starts END ownership. Once the
     * END is terminal, only the same diagnostic epoch is idempotent. */
    reset_fake();
    wallpaper_navigation_session_closer_init();
    assert(!wallpaper_navigation_session_closer_request_end(0U, 0U));
    assert(wallpaper_navigation_session_closer_request_end(101U, 0U));
    assert(wallpaper_navigation_session_closer_request_end(101U, 1U));
    assert(!wallpaper_navigation_session_closer_request_end(102U, 1U));
    assert(s_count == 1U);

    /* END_RETRY: ending is idempotent, foreign is refused, and the registered
     * successor can cancel before BEGIN without orphaning a BEGIN command. */
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_end(201U, 10U));
    assert(wallpaper_navigation_session_closer_request_begin(202U, 10U));
    assert(!wallpaper_navigation_session_closer_request_end(0U, 11U));
    assert(wallpaper_navigation_session_closer_request_end(201U, 11U));
    assert(!wallpaper_navigation_session_closer_request_end(203U, 11U));
    assert(wallpaper_navigation_session_closer_request_end(202U, 11U));
    wallpaper_navigation_session_closer_tick(30U);
    assert(s_count == 2U);
    assert(s_log[0].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[1].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);

    /* BEGIN_RETRY: only the epoch whose BEGIN is being attempted can leave;
     * a later successful BEGIN is immediately paired with END. */
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_begin(301U, 20U));
    assert(!wallpaper_navigation_session_closer_request_end(0U, 21U));
    assert(!wallpaper_navigation_session_closer_request_end(302U, 21U));
    assert(wallpaper_navigation_session_closer_request_end(301U, 21U));
    assert(wallpaper_navigation_session_closer_request_begin(303U, 21U));
    assert(wallpaper_navigation_session_closer_request_end(303U, 21U));
    wallpaper_navigation_session_closer_tick(40U);
    assert(s_count == 3U);
    assert(s_log[1].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[2].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);

    /* WAIT_BEGIN_ECHO: exact BEGIN ownership transfers to exact END; zero and
     * foreign epochs remain rejected. */
    reset_fake();
    wallpaper_navigation_session_closer_init();
    assert(wallpaper_navigation_session_closer_request_begin(401U, 30U));
    assert(!wallpaper_navigation_session_closer_request_end(0U, 31U));
    assert(!wallpaper_navigation_session_closer_request_end(402U, 31U));
    assert(wallpaper_navigation_session_closer_request_end(401U, 31U));
    assert(s_count == 2U);
    assert(s_log[1].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);

    /* UNAVAILABLE: the exact uncertain BEGIN can still be closed, while zero
     * and a foreign epoch cannot claim ownership. */
    reset_fake();
    wallpaper_navigation_session_closer_init();
    assert(wallpaper_navigation_session_closer_request_begin(501U, 40U));
    wallpaper_navigation_session_closer_tick(540U);
    assert(wallpaper_navigation_session_closer_get_state().phase ==
           WALLPAPER_SESSION_CLOSER_UNAVAILABLE);
    assert(!wallpaper_navigation_session_closer_request_end(0U, 541U));
    assert(!wallpaper_navigation_session_closer_request_end(502U, 541U));
    assert(wallpaper_navigation_session_closer_request_end(501U, 541U));
    assert(s_count == 2U);
    assert(s_log[1].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
}

static void test_successor_leave_before_echo_after_predecessor_end_success(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_end(11U, 100U));
    assert(wallpaper_navigation_session_closer_request_begin(12U, 100U));
    wallpaper_navigation_session_closer_tick(120U);
    assert(wallpaper_navigation_session_closer_request_end(12U, 121U));
    assert(s_count == 4U);
    assert(s_log[2].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[2].payload.wallpaper_navigation_session.session_epoch ==
           12U);
    assert(s_log[3].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[3].payload.wallpaper_navigation_session.session_epoch ==
           12U);
}

static void test_successor_leave_before_predecessor_end_cancels_begin(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_end(21U, 200U));
    assert(wallpaper_navigation_session_closer_request_begin(22U, 200U));
    assert(wallpaper_navigation_session_closer_request_end(22U, 201U));
    wallpaper_navigation_session_closer_tick(220U);
    assert(s_count == 2U);
    assert(s_log[0].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[1].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    wallpaper_navigation_session_closer_state_t state =
        wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_IDLE);
    assert(state.successor_epoch == 0U);
}

static void test_successor_leave_after_predecessor_end_exhaustion(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 3U;
    assert(wallpaper_navigation_session_closer_request_end(31U, 300U));
    assert(wallpaper_navigation_session_closer_request_begin(32U, 300U));
    wallpaper_navigation_session_closer_tick(320U);
    wallpaper_navigation_session_closer_tick(340U);
    assert(wallpaper_navigation_session_closer_request_end(32U, 341U));
    assert(s_count == 5U);
    assert(s_log[3].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[3].payload.wallpaper_navigation_session.session_epoch ==
           32U);
    assert(s_log[4].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[4].payload.wallpaper_navigation_session.session_epoch ==
           32U);
}

static void test_delayed_successor_can_end_after_predecessor_terminal(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    assert(wallpaper_navigation_session_closer_request_begin(11U, 100U));
    wallpaper_navigation_session_closer_observe_active(11U, 101U);
    assert(wallpaper_navigation_session_closer_request_end(11U, 102U));
    wallpaper_navigation_session_closer_state_t state =
        wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_IDLE);
    assert(state.ending_epoch == 11U);
    assert(state.successor_epoch == 0U);

    assert(wallpaper_navigation_session_closer_request_begin(12U, 200U));
    const bool accepted =
        wallpaper_navigation_session_closer_request_end(12U, 201U);
    assert(s_count == 4U);
    assert(accepted);
    assert(s_log[0].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[0].payload.wallpaper_navigation_session.session_epoch ==
           11U);
    assert(s_log[1].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[1].payload.wallpaper_navigation_session.session_epoch ==
           11U);
    assert(s_log[2].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[2].payload.wallpaper_navigation_session.session_epoch ==
           12U);
    assert(s_log[3].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[3].payload.wallpaper_navigation_session.session_epoch ==
           12U);
}

static void test_leave_during_begin_retry_closes_before_reentry(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_begin(13U, 100U));
    assert(s_count == 1U);
    assert(s_log[0].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(wallpaper_navigation_session_closer_request_end(13U, 101U));
    assert(wallpaper_navigation_session_closer_request_begin(14U, 101U));

    wallpaper_navigation_session_closer_state_t state =
        wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_BEGIN_RETRY);
    assert(state.ending_epoch == 13U);
    assert(state.successor_epoch == 14U);

    wallpaper_navigation_session_closer_tick(119U);
    assert(s_count == 1U);
    wallpaper_navigation_session_closer_tick(120U);
    assert(s_count == 4U);
    assert(s_log[1].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[1].payload.wallpaper_navigation_session.session_epoch ==
           13U);
    assert(s_log[2].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[2].payload.wallpaper_navigation_session.session_epoch ==
           13U);
    assert(s_log[3].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[3].payload.wallpaper_navigation_session.session_epoch ==
           14U);
    wallpaper_navigation_session_closer_observe_active(14U, 121U);
    assert(wallpaper_navigation_session_closer_get_state().phase ==
           WALLPAPER_SESSION_CLOSER_IDLE);
}

static void test_leave_during_begin_echo_closes_before_reentry(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    assert(wallpaper_navigation_session_closer_request_begin(23U, 100U));
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_end(23U, 101U));
    assert(wallpaper_navigation_session_closer_request_begin(24U, 101U));
    assert(s_count == 2U);
    assert(s_log[0].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[1].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);

    wallpaper_navigation_session_closer_tick(120U);
    assert(s_count == 2U);
    wallpaper_navigation_session_closer_tick(121U);
    assert(s_count == 4U);
    assert(s_log[2].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[2].payload.wallpaper_navigation_session.session_epoch ==
           23U);
    assert(s_log[3].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[3].payload.wallpaper_navigation_session.session_epoch ==
           24U);
}

static void test_echo_timeout_destroy_and_reentry_closes_old_visit(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    assert(wallpaper_navigation_session_closer_request_begin(33U, 100U));
    wallpaper_navigation_session_closer_tick(600U);
    assert(wallpaper_navigation_session_closer_get_state().phase ==
           WALLPAPER_SESSION_CLOSER_UNAVAILABLE);

    assert(wallpaper_navigation_session_closer_request_end(33U, 600U));
    assert(wallpaper_navigation_session_closer_request_begin(34U, 600U));
    assert(s_count == 3U);
    assert(s_log[0].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[1].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(s_log[1].payload.wallpaper_navigation_session.session_epoch ==
           33U);
    assert(s_log[2].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN);
    assert(s_log[2].payload.wallpaper_navigation_session.session_epoch ==
           34U);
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
    assert(state.ending_epoch == 0U);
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

static void test_begin_echo_at_500_ms_times_out_in_either_order(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    assert(wallpaper_navigation_session_closer_request_begin(43U, 100U));
    wallpaper_navigation_session_closer_observe_active(43U, 600U);
    wallpaper_navigation_session_closer_tick(600U);
    assert(wallpaper_navigation_session_closer_get_state().phase ==
           WALLPAPER_SESSION_CLOSER_UNAVAILABLE);

    reset_fake();
    wallpaper_navigation_session_closer_init();
    assert(wallpaper_navigation_session_closer_request_begin(44U, 100U));
    wallpaper_navigation_session_closer_tick(600U);
    wallpaper_navigation_session_closer_observe_active(44U, 600U);
    assert(wallpaper_navigation_session_closer_get_state().phase ==
           WALLPAPER_SESSION_CLOSER_UNAVAILABLE);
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

static void test_timer_identity_exhaustion_is_permanent_and_aba_safe(void)
{
    reset_fake();
    wallpaper_navigation_session_closer_init();
    wallpaper_navigation_session_closer_test_seed_timer_identity(
        UINT64_MAX - 1U);
    s_failures_remaining = 1U;
    assert(wallpaper_navigation_session_closer_request_begin(91U, 100U));
    wallpaper_navigation_session_closer_state_t state =
        wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_BEGIN_RETRY);
    assert(state.timer_identity == UINT64_MAX);
    assert(state.timer_identity != 1U);

    wallpaper_navigation_session_closer_tick(120U);
    state = wallpaper_navigation_session_closer_get_state();
    assert(s_count == 2U);
    assert(state.phase == WALLPAPER_SESSION_CLOSER_UNAVAILABLE);
    assert(state.timer_identity == UINT64_MAX);
    assert(state.timer_identity != 1U);

    assert(wallpaper_navigation_session_closer_request_end(91U, 121U));
    assert(s_count == 3U);
    assert(s_log[2].type ==
           APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END);
    assert(!wallpaper_navigation_session_closer_request_begin(92U, 121U));

    wallpaper_navigation_session_closer_init();
    state = wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_UNAVAILABLE);
    wallpaper_navigation_session_closer_tick(120U);
    wallpaper_navigation_session_closer_observe_active(91U, 120U);
    assert(!wallpaper_navigation_session_closer_request_begin(93U, 122U));
    state = wallpaper_navigation_session_closer_get_state();
    assert(state.phase == WALLPAPER_SESSION_CLOSER_UNAVAILABLE);
    assert(state.timer_identity != 1U);
    assert(s_count == 3U);
}

int main(void)
{
    test_end_retry_gates_successor_begin();
    test_request_end_phase_epoch_matrix();
    test_successor_leave_before_echo_after_predecessor_end_success();
    test_successor_leave_before_predecessor_end_cancels_begin();
    test_successor_leave_after_predecessor_end_exhaustion();
    test_delayed_successor_can_end_after_predecessor_terminal();
    test_leave_during_begin_retry_closes_before_reentry();
    test_leave_during_begin_echo_closes_before_reentry();
    test_echo_timeout_destroy_and_reentry_closes_old_visit();
    test_end_exhaustion_still_gates_successor();
    test_begin_exhaustion_uses_exact_retry_schedule();
    test_begin_echo_deadline_is_500_ms();
    test_begin_echo_at_500_ms_times_out_in_either_order();
    test_equal_requests_are_idempotent_and_different_are_refused();
    test_unavailable_retains_diagnostics_and_late_echo_is_inert();
    test_timer_identity_is_process_lifetime_monotonic();
    test_timer_identity_exhaustion_is_permanent_and_aba_safe();
    puts("EEBADGE_WALLPAPER_SESSION_CLOSER_OK retries=3 cadence=20ms echo=500ms");
    return 0;
}
