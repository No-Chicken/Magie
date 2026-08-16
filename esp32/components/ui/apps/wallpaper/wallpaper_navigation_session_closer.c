#include "wallpaper_navigation_session_closer.h"

#include <limits.h>
#include <string.h>

#include "app_events.h"

#define WALLPAPER_SESSION_CLOSER_RETRY_MS 20U
#define WALLPAPER_SESSION_CLOSER_ECHO_MS 500U
#define WALLPAPER_SESSION_CLOSER_MAX_ATTEMPTS 3U

static wallpaper_navigation_session_closer_state_t s_state;
static uint64_t s_timer_counter;
static bool s_terminal_observed;

static uint64_t deadline_after(uint64_t now_ms, uint64_t delay_ms)
{
    return now_ms > UINT64_MAX - delay_ms
        ? UINT64_MAX : now_ms + delay_ms;
}

static uint64_t next_timer_identity(void)
{
    ++s_timer_counter;
    if (s_timer_counter == 0U) {
        ++s_timer_counter;
    }
    return s_timer_counter;
}

static void arm_deadline(uint64_t due_ms)
{
    s_state.timer_identity = next_timer_identity();
    s_state.next_due_ms = due_ms;
}

static app_ui_command_t session_command(
    app_ui_command_type_t type, uint64_t session_epoch)
{
    app_ui_command_t command =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    command.payload.wallpaper_navigation_session.session_epoch =
        session_epoch;
    return command;
}

static void attempt_begin(uint64_t now_ms)
{
    ++s_state.attempts;
    const app_ui_command_t command = session_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN,
        s_state.successor_epoch);
    if (app_wallpaper_navigation_enqueue(&command) == ESP_OK) {
        s_state.phase = WALLPAPER_SESSION_CLOSER_WAIT_BEGIN_ECHO;
        arm_deadline(deadline_after(
            now_ms, WALLPAPER_SESSION_CLOSER_ECHO_MS));
        return;
    }
    if (s_state.attempts >= WALLPAPER_SESSION_CLOSER_MAX_ATTEMPTS) {
        s_state.phase = WALLPAPER_SESSION_CLOSER_UNAVAILABLE;
        s_terminal_observed = false;
        return;
    }
    s_state.phase = WALLPAPER_SESSION_CLOSER_BEGIN_RETRY;
    arm_deadline(deadline_after(
        now_ms, WALLPAPER_SESSION_CLOSER_RETRY_MS));
}

static void gate_successor_begin(uint64_t now_ms)
{
    if (s_state.successor_epoch == 0U) {
        s_state.phase = WALLPAPER_SESSION_CLOSER_IDLE;
        return;
    }
    s_state.phase = WALLPAPER_SESSION_CLOSER_BEGIN_RETRY;
    s_state.attempts = 0U;
    attempt_begin(now_ms);
}

static void attempt_end(uint64_t now_ms)
{
    ++s_state.attempts;
    const app_ui_command_t command = session_command(
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END,
        s_state.ending_epoch);
    if (app_wallpaper_navigation_enqueue(&command) == ESP_OK ||
        s_state.attempts >= WALLPAPER_SESSION_CLOSER_MAX_ATTEMPTS) {
        gate_successor_begin(now_ms);
        return;
    }
    s_state.phase = WALLPAPER_SESSION_CLOSER_END_RETRY;
    arm_deadline(deadline_after(
        now_ms, WALLPAPER_SESSION_CLOSER_RETRY_MS));
}

void wallpaper_navigation_session_closer_init(void)
{
    memset(&s_state, 0, sizeof(s_state));
    s_state.phase = WALLPAPER_SESSION_CLOSER_IDLE;
    s_terminal_observed = false;
}

bool wallpaper_navigation_session_closer_request_end(
    uint64_t ending_epoch, uint64_t now_ms)
{
    if (ending_epoch == 0U) {
        return false;
    }
    if (s_state.ending_epoch != 0U) {
        return s_state.ending_epoch == ending_epoch;
    }
    if (s_state.phase != WALLPAPER_SESSION_CLOSER_IDLE ||
        s_state.successor_epoch != 0U) {
        return false;
    }
    s_state.ending_epoch = ending_epoch;
    s_state.phase = WALLPAPER_SESSION_CLOSER_END_RETRY;
    s_state.attempts = 0U;
    attempt_end(now_ms);
    return true;
}

bool wallpaper_navigation_session_closer_request_begin(
    uint64_t successor_epoch, uint64_t now_ms)
{
    if (successor_epoch == 0U) {
        return false;
    }
    if (s_state.successor_epoch != 0U) {
        if (s_state.successor_epoch == successor_epoch) {
            return true;
        }
        if (s_state.phase != WALLPAPER_SESSION_CLOSER_UNAVAILABLE ||
            !s_terminal_observed) {
            return false;
        }
        memset(&s_state, 0, sizeof(s_state));
        s_state.phase = WALLPAPER_SESSION_CLOSER_IDLE;
        s_terminal_observed = false;
    }
    if (s_state.phase == WALLPAPER_SESSION_CLOSER_END_RETRY) {
        s_state.successor_epoch = successor_epoch;
        return true;
    }
    if (s_state.phase != WALLPAPER_SESSION_CLOSER_IDLE) {
        return false;
    }
    s_state.successor_epoch = successor_epoch;
    s_state.phase = WALLPAPER_SESSION_CLOSER_BEGIN_RETRY;
    s_state.attempts = 0U;
    attempt_begin(now_ms);
    return true;
}

void wallpaper_navigation_session_closer_tick(uint64_t now_ms)
{
    if (now_ms < s_state.next_due_ms) {
        return;
    }
    if (s_state.phase == WALLPAPER_SESSION_CLOSER_END_RETRY) {
        attempt_end(now_ms);
    } else if (s_state.phase == WALLPAPER_SESSION_CLOSER_BEGIN_RETRY) {
        attempt_begin(now_ms);
    } else if (s_state.phase ==
               WALLPAPER_SESSION_CLOSER_WAIT_BEGIN_ECHO) {
        s_state.phase = WALLPAPER_SESSION_CLOSER_UNAVAILABLE;
        s_terminal_observed = false;
    }
}

void wallpaper_navigation_session_closer_observe_active(
    uint64_t active_session_epoch, uint64_t now_ms)
{
    if (s_state.phase != WALLPAPER_SESSION_CLOSER_WAIT_BEGIN_ECHO ||
        active_session_epoch != s_state.successor_epoch ||
        now_ms > s_state.next_due_ms) {
        return;
    }
    memset(&s_state, 0, sizeof(s_state));
    s_state.phase = WALLPAPER_SESSION_CLOSER_IDLE;
    s_terminal_observed = false;
}

wallpaper_navigation_session_closer_state_t
wallpaper_navigation_session_closer_get_state(void)
{
    if (s_state.phase == WALLPAPER_SESSION_CLOSER_UNAVAILABLE) {
        s_terminal_observed = true;
    }
    return s_state;
}
