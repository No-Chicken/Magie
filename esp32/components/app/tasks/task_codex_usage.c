#include "task_codex_usage.h"

#include <stddef.h>
#include <stdio.h>

#include "codex_usage_format.h"
#include "codex_usage_service_fake.h"

static bool load_demo(task_codex_usage_t *task, size_t index)
{
    if (!codex_usage_demo_get(index, &task->snapshot)) {
        return false;
    }
    task->demo_index = index;
    task->dirty = true;
    return true;
}

void task_codex_usage_init(task_codex_usage_t *task, uint64_t now_ms)
{
    if (task == NULL) {
        return;
    }
    codex_usage_state_init(&task->state, now_ms);
    task->sequence = 0U;
    task->dirty = false;
    task->exit_requested = false;
    (void)load_demo(task, 0U);
}

bool task_codex_usage_tick(task_codex_usage_t *task, uint64_t now_ms)
{
    if (task == NULL || !task->state.hold_active) {
        return false;
    }
    const uint8_t before = codex_usage_state_hold_percent(&task->state);
    (void)codex_usage_state_update_hold(&task->state, now_ms);
    if (codex_usage_state_hold_percent(&task->state) == before) {
        return false;
    }
    task->dirty = true;
    return true;
}

bool task_codex_usage_handle_command(task_codex_usage_t *task,
                                     const app_ui_command_t *command,
                                     uint64_t now_ms)
{
    if (task == NULL || command == NULL ||
        command->app_id != APP_ID_CODEX_USAGE) {
        return false;
    }
    if (command->type == APP_UI_CMD_REQUEST_STATE) {
        task->exit_requested = false;
        task->dirty = true;
        return true;
    }
    if (command->type == APP_UI_CMD_CODEX_USAGE_REFRESH) {
        return load_demo(
            task, (task->demo_index + 1U) % codex_usage_demo_count());
    }
    bool changed = false;
    if (command->type == APP_UI_CMD_HOLD_BEGIN) {
        task->exit_requested = false;
        changed = codex_usage_state_begin_hold(&task->state, now_ms);
    } else if (command->type == APP_UI_CMD_HOLD_RELEASE) {
        if (task->state.hold_active) {
            (void)codex_usage_state_update_hold(&task->state, now_ms);
            task->exit_requested =
                codex_usage_state_release_hold(&task->state);
            changed = true;
        }
    } else if (command->type == APP_UI_CMD_HOLD_CANCEL) {
        changed = task->state.hold_active || task->exit_requested;
        codex_usage_state_cancel_hold(&task->state);
        task->exit_requested = false;
    } else if (command->type == APP_UI_CMD_CODEX_USAGE_NEXT_PAGE) {
        const bool had_hold = task->state.hold_active;
        const bool had_exit = task->exit_requested;
        task->exit_requested = false;
        changed = codex_usage_state_swipe(
            &task->state, CODEX_USAGE_SWIPE_LEFT) ||
            had_hold || had_exit;
    } else if (command->type == APP_UI_CMD_CODEX_USAGE_PREVIOUS_PAGE) {
        const bool had_hold = task->state.hold_active;
        const bool had_exit = task->exit_requested;
        task->exit_requested = false;
        changed = codex_usage_state_swipe(
            &task->state, CODEX_USAGE_SWIPE_RIGHT) ||
            had_hold || had_exit;
    }
    task->dirty = task->dirty || changed;
    return changed;
}

bool task_codex_usage_take_state(task_codex_usage_t *task, uint64_t now_ms,
                                 app_ui_msg_t *message)
{
    if (task == NULL || message == NULL || !task->dirty) {
        return false;
    }
    *message = (app_ui_msg_t)APP_UI_MSG_INITIALIZER(
        APP_ID_CODEX_USAGE, APP_UI_STATE_CODEX_USAGE);
    message->sequence = task->sequence++;
    message->timestamp_ms = now_ms;
    message->payload.codex_usage.session_percent =
        task->snapshot.primary.available
            ? task->snapshot.primary.used_percent
            : 0U;
    message->payload.codex_usage.weekly_percent =
        task->snapshot.secondary.available
            ? task->snapshot.secondary.used_percent
            : 0U;
    message->payload.codex_usage.status = (uint8_t)task->snapshot.status;
    message->payload.codex_usage.page =
        (uint8_t)codex_usage_state_page(&task->state);
    message->payload.codex_usage.has_today =
        task->snapshot.today.available ? 1U : 0U;
    message->payload.codex_usage.hold_active =
        task->state.hold_active ? 1U : 0U;
    message->payload.codex_usage.hold_percent =
        codex_usage_state_hold_percent(&task->state);
    message->payload.codex_usage.exit_requested =
        task->exit_requested ? 1U : 0U;
    snprintf(message->payload.codex_usage.plan,
             sizeof(message->payload.codex_usage.plan), "%s",
             task->snapshot.has_plan_type
                 ? task->snapshot.plan_type
                 : "Offline Demo");
    if (task->snapshot.today.available) {
        (void)codex_usage_format_tokens(
            task->snapshot.today.total_tokens,
            message->payload.codex_usage.token_text,
            sizeof(message->payload.codex_usage.token_text));
    }
    task->dirty = false;
    return true;
}
