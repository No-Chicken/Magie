#include "task_pomodoro.h"

#include <stddef.h>

void task_pomodoro_init(task_pomodoro_t *task, uint64_t now_ms)
{
    if (task == NULL) {
        return;
    }
    pomodoro_state_init(&task->state, now_ms);
    task->sequence = 0U;
    task->dirty = true;
    task->exit_requested = false;
}

bool task_pomodoro_tick(task_pomodoro_t *task, uint64_t now_ms)
{
    if (task == NULL) {
        return false;
    }
    /* The domain keeps millisecond precision; the View only displays seconds.
       Commands still mark dirty independently, including paused editor ACKs. */
    const uint32_t seconds = (task->state.remaining_ms + 999U) / 1000U;
    const pomodoro_phase_t phase = task->state.phase;
    const bool running = task->state.running;
    (void)pomodoro_state_advance(&task->state, now_ms);
    bool changed = seconds != (task->state.remaining_ms + 999U) / 1000U ||
                   phase != task->state.phase || running != task->state.running;
    changed = pomodoro_state_hold_update(&task->state, now_ms) || changed;
    if (!changed) {
        return false;
    }
    task->dirty = true;
    return true;
}

bool task_pomodoro_handle_command(task_pomodoro_t *task,
                                  const app_ui_command_t *command,
                                  uint64_t now_ms)
{
    if (task == NULL || command == NULL ||
        command->app_id != APP_ID_POMODORO) {
        return false;
    }
    bool changed = false;
    switch (command->type) {
        case APP_UI_CMD_REQUEST_STATE:
            task->exit_requested = false;
            task->dirty = true;
            return true;
        case APP_UI_CMD_HOLD_BEGIN:
            task->exit_requested = false;
            changed = pomodoro_state_hold_begin(&task->state, now_ms);
            break;
        case APP_UI_CMD_HOLD_RELEASE:
            if (task->state.hold_active) {
                (void)pomodoro_state_hold_update(&task->state, now_ms);
                task->exit_requested =
                    pomodoro_state_hold_release(&task->state);
                changed = true;
            }
            break;
        case APP_UI_CMD_HOLD_CANCEL:
            changed = task->state.hold_active || task->exit_requested;
            pomodoro_state_hold_cancel(&task->state);
            task->exit_requested = false;
            break;
        case APP_UI_CMD_POMODORO_SET_DURATION:
            if (command->payload.pomodoro_duration.seconds >
                POMODORO_MAX_DURATION_MS / 1000U) {
                break;
            }
            changed = pomodoro_state_set_phase_duration(
                &task->state,
                (pomodoro_phase_t)command->payload.pomodoro_duration.phase,
                command->payload.pomodoro_duration.seconds * 1000U,
                now_ms);
            break;
        case APP_UI_CMD_POMODORO_START:
        case APP_UI_CMD_POMODORO_RESUME:
            changed = !task->state.running &&
                      pomodoro_state_toggle_running(&task->state, now_ms);
            break;
        case APP_UI_CMD_POMODORO_PAUSE:
            changed = pomodoro_state_pause(&task->state, now_ms);
            break;
        case APP_UI_CMD_POMODORO_RESET:
            changed = pomodoro_state_reset(&task->state, now_ms);
            break;
        default:
            break;
    }
    task->dirty = task->dirty || changed;
    return changed;
}

bool task_pomodoro_take_state(task_pomodoro_t *task, uint64_t now_ms,
                              app_ui_msg_t *message)
{
    if (task == NULL || message == NULL || !task->dirty) {
        return false;
    }
    *message = (app_ui_msg_t)APP_UI_MSG_INITIALIZER(
        APP_ID_POMODORO, APP_UI_STATE_POMODORO);
    message->sequence = task->sequence++;
    message->timestamp_ms = now_ms;
    message->payload.pomodoro.remaining_seconds =
        (task->state.remaining_ms + 999U) / 1000U;
    message->payload.pomodoro.duration_seconds =
        (task->state.duration_ms + 999U) / 1000U;
    message->payload.pomodoro.phase = (uint8_t)task->state.phase;
    message->payload.pomodoro.running = task->state.running ? 1U : 0U;
    message->payload.pomodoro.focus_ordinal = task->state.focus_ordinal;
    message->payload.pomodoro.hold_active =
        task->state.hold_active ? 1U : 0U;
    message->payload.pomodoro.hold_percent = task->state.hold_percent;
    message->payload.pomodoro.exit_requested =
        task->exit_requested ? 1U : 0U;
    task->dirty = false;
    return true;
}
