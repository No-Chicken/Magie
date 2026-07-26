#include "task_wallpaper.h"

#include <stddef.h>
#include <string.h>

static bool enqueue_worker_command(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_type_t type,
    uint16_t page_offset)
{
    if (task->worker_command_count >=
        TASK_WALLPAPER_WORKER_COMMAND_CAPACITY) {
        return false;
    }
    const uint8_t tail = (uint8_t)(
        (task->worker_command_head + task->worker_command_count) %
        TASK_WALLPAPER_WORKER_COMMAND_CAPACITY);
    task->worker_commands[tail] = (task_wallpaper_worker_command_t){
        .type = type,
        .page_offset = page_offset,
    };
    ++task->worker_command_count;
    return true;
}

void task_wallpaper_init(task_wallpaper_t *task)
{
    if (task == NULL) {
        return;
    }
    memset(task, 0, sizeof(*task));
    wallpaper_state_init(&task->state);
    task->worker_results_per_tick =
        TASK_WALLPAPER_DEFAULT_RESULTS_PER_TICK;
}

bool task_wallpaper_configure_result_drain_limit(
    task_wallpaper_t *task, uint8_t results_per_tick)
{
    if (task == NULL || results_per_tick == 0U ||
        results_per_tick > TASK_WALLPAPER_WORKER_RESULT_CAPACITY) {
        return false;
    }
    task->worker_results_per_tick = results_per_tick;
    return true;
}

bool task_wallpaper_enqueue_worker_result(
    task_wallpaper_t *task,
    const task_wallpaper_worker_result_t *result)
{
    if (task == NULL || result == NULL ||
        result->type > TASK_WALLPAPER_RESULT_COMMIT_COMPLETE ||
        task->worker_result_count >=
            TASK_WALLPAPER_WORKER_RESULT_CAPACITY) {
        return false;
    }
    const uint8_t tail = (uint8_t)(
        (task->worker_result_head + task->worker_result_count) %
        TASK_WALLPAPER_WORKER_RESULT_CAPACITY);
    task->worker_results[tail] = *result;
    ++task->worker_result_count;
    return true;
}

bool task_wallpaper_take_worker_command(
    task_wallpaper_t *task,
    task_wallpaper_worker_command_t *command)
{
    if (task == NULL || command == NULL ||
        task->worker_command_count == 0U) {
        return false;
    }
    *command = task->worker_commands[task->worker_command_head];
    task->worker_command_head = (uint8_t)(
        (task->worker_command_head + 1U) %
        TASK_WALLPAPER_WORKER_COMMAND_CAPACITY);
    --task->worker_command_count;
    return true;
}

bool task_wallpaper_take_status_ready(
    task_wallpaper_t *task,
    task_wallpaper_status_ready_t *status)
{
    if (task == NULL || status == NULL || !task->status_ready) {
        return false;
    }
    *status = task->pending_status;
    task->status_ready = false;
    return true;
}

static bool apply_worker_result(
    task_wallpaper_t *task,
    const task_wallpaper_worker_result_t *result)
{
    if (result->type == TASK_WALLPAPER_RESULT_REPOSITORY_PAGE) {
        const task_wallpaper_repository_page_t *repository =
            &result->payload.repository;
        return wallpaper_state_set_repository_page(
            &task->state, repository->total_count,
            repository->custom_capacity, repository->page_offset,
            repository->items, repository->item_count);
    }
    if (result->type == TASK_WALLPAPER_RESULT_BLE_STATUS) {
        const task_wallpaper_ble_result_t *ble = &result->payload.ble;
        return wallpaper_state_set_ble_status(
            &task->state, ble->lifecycle, ble->status,
            ble->passkey_text, ble->error_code);
    }
    if (result->type == TASK_WALLPAPER_RESULT_TRANSFER_STATUS) {
        const task_wallpaper_transfer_result_t *transfer =
            &result->payload.transfer;
        if (transfer->status_ready == 0U ||
            !wallpaper_state_set_transfer_status(
                &task->state, transfer->received_bytes,
                transfer->total_bytes, transfer->error_code)) {
            return false;
        }
        task->pending_grant_token = transfer->grant_token;
        task->pending_status = (task_wallpaper_status_ready_t){
            .grant_token = transfer->grant_token,
            .transfer_id = transfer->transfer_id,
            .next_offset = transfer->next_offset,
        };
        task->status_ready = true;
        return true;
    }
    if (result->type == TASK_WALLPAPER_RESULT_COMMIT_COMPLETE) {
        if (result->payload.commit.item_id == WALLPAPER_NO_ITEM_ID) {
            return false;
        }
        return enqueue_worker_command(
            task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
            task->state.page_offset);
    }
    return false;
}

static bool drain_worker_results(task_wallpaper_t *task)
{
    bool changed = false;
    uint8_t drained = 0U;
    while (task->worker_result_count != 0U &&
           drained < task->worker_results_per_tick) {
        const task_wallpaper_worker_result_t result =
            task->worker_results[task->worker_result_head];
        task->worker_result_head = (uint8_t)(
            (task->worker_result_head + 1U) %
            TASK_WALLPAPER_WORKER_RESULT_CAPACITY);
        --task->worker_result_count;
        ++drained;
        changed = apply_worker_result(task, &result) || changed;
    }
    return changed;
}

bool task_wallpaper_tick(task_wallpaper_t *task, uint64_t now_ms)
{
    if (task == NULL) {
        return false;
    }
    bool changed = drain_worker_results(task);
    if (!task->state.hold_active) {
        task->dirty = task->dirty || changed;
        return changed;
    }
    const uint8_t before = wallpaper_state_hold_percent(&task->state);
    const uint64_t elapsed =
        now_ms >= task->hold_started_ms ? now_ms - task->hold_started_ms : 0U;
    (void)wallpaper_state_update_hold(
        &task->state, elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed);
    if (wallpaper_state_hold_percent(&task->state) != before) {
        changed = true;
    }
    task->dirty = task->dirty || changed;
    return changed;
}

static bool open_session(task_wallpaper_t *task)
{
    if (!wallpaper_state_open_app(&task->state)) {
        return false;
    }
    (void)wallpaper_state_set_ble_status(
        &task->state, APP_UI_WALLPAPER_BLE_STARTING,
        APP_UI_WALLPAPER_BLE_STATUS_IDLE, "", 0U);
    return enqueue_worker_command(
               task, TASK_WALLPAPER_WORKER_RADIO_START, 0U) &&
           enqueue_worker_command(
               task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
               task->state.page_offset);
}

static bool close_session(task_wallpaper_t *task)
{
    if (task->state.page == WALLPAPER_PAGE_APP_HOME) {
        return false;
    }
    task->state.page = WALLPAPER_PAGE_APP_HOME;
    wallpaper_state_clear_transient(&task->state);
    task->hold_started_ms = 0U;
    task->pending_grant_token = 0U;
    task->pending_status = (task_wallpaper_status_ready_t){0};
    task->status_ready = false;
    task->worker_command_head = 0U;
    task->worker_command_count = 0U;
    (void)enqueue_worker_command(
        task, TASK_WALLPAPER_WORKER_CANCEL_TRANSFER, 0U);
    (void)enqueue_worker_command(
        task, TASK_WALLPAPER_WORKER_RADIO_STOP, 0U);
    return true;
}

bool task_wallpaper_handle_command(task_wallpaper_t *task,
                                   const app_ui_command_t *command,
                                   uint64_t now_ms)
{
    if (task == NULL || command == NULL ||
        command->app_id != APP_ID_WALLPAPER) {
        return false;
    }
    bool changed = false;
    if (command->type == APP_UI_CMD_REQUEST_STATE) {
        task->exit_requested = false;
        task->dirty = true;
        return true;
    } else if (command->type == APP_UI_CMD_OPEN_APP) {
        task->exit_requested = false;
        changed = open_session(task);
    } else if (command->type == APP_UI_CMD_HOLD_BEGIN) {
        task->exit_requested = false;
        changed = wallpaper_state_begin_hold(&task->state);
        if (changed) {
            task->hold_started_ms = now_ms;
        }
    } else if (command->type == APP_UI_CMD_HOLD_RELEASE) {
        if (task->state.hold_active) {
            const uint64_t elapsed =
                now_ms >= task->hold_started_ms
                    ? now_ms - task->hold_started_ms : 0U;
            (void)wallpaper_state_update_hold(
                &task->state,
                elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed);
            const bool ready = task->state.hold_ready;
            const wallpaper_page_t page = task->state.page;
            (void)wallpaper_state_release_hold(&task->state);
            task->exit_requested =
                ready && page == WALLPAPER_PAGE_GALLERY;
            if (task->exit_requested) {
                wallpaper_state_clear_transient(&task->state);
                (void)enqueue_worker_command(
                    task, TASK_WALLPAPER_WORKER_CANCEL_TRANSFER, 0U);
                (void)enqueue_worker_command(
                    task, TASK_WALLPAPER_WORKER_RADIO_STOP, 0U);
            }
            task->hold_started_ms = 0U;
            changed = true;
        }
    } else if (command->type == APP_UI_CMD_HOLD_CANCEL) {
        changed = task->state.hold_active || task->exit_requested;
        wallpaper_state_cancel_hold(&task->state);
        task->hold_started_ms = 0U;
        task->exit_requested = false;
    } else if (command->type == APP_UI_CMD_WALLPAPER_SELECT) {
        changed = wallpaper_state_select_item(
            &task->state, command->payload.wallpaper_select.item_id);
    } else if (command->type == APP_UI_CMD_WALLPAPER_NEXT_PAGE) {
        changed = wallpaper_state_next_page(&task->state);
        if (changed) {
            (void)enqueue_worker_command(
                task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
                task->state.page_offset);
        }
    } else if (command->type ==
               APP_UI_CMD_WALLPAPER_PREVIOUS_PAGE) {
        changed = wallpaper_state_previous_page(&task->state);
        if (changed) {
            (void)enqueue_worker_command(
                task, TASK_WALLPAPER_WORKER_LOAD_PAGE,
                task->state.page_offset);
        }
    } else if (command->type == APP_UI_CMD_CLOSE_APP) {
        task->exit_requested = false;
        changed = close_session(task);
    }
    task->dirty = task->dirty || changed;
    return changed;
}

bool task_wallpaper_take_state(task_wallpaper_t *task, uint64_t now_ms,
                               app_ui_msg_t *message)
{
    if (task == NULL || message == NULL || !task->dirty) {
        return false;
    }
    *message = (app_ui_msg_t)APP_UI_MSG_INITIALIZER(
        APP_ID_WALLPAPER, APP_UI_STATE_WALLPAPER);
    message->sequence = task->sequence++;
    message->timestamp_ms = now_ms;
    message->payload.wallpaper.selected_item_id =
        task->state.selected_item_id;
    message->payload.wallpaper.transfer_received_bytes =
        task->state.transfer_received_bytes;
    message->payload.wallpaper.transfer_total_bytes =
        task->state.transfer_total_bytes;
    message->payload.wallpaper.total_count =
        task->state.total_count;
    message->payload.wallpaper.custom_capacity =
        task->state.custom_capacity;
    message->payload.wallpaper.page_offset =
        task->state.page_offset;
    message->payload.wallpaper.error_code =
        task->state.error_code;
    message->payload.wallpaper.item_count =
        task->state.item_count;
    message->payload.wallpaper.page = (uint8_t)task->state.page;
    message->payload.wallpaper.hold_active =
        task->state.hold_active ? 1U : 0U;
    message->payload.wallpaper.hold_percent =
        wallpaper_state_hold_percent(&task->state);
    message->payload.wallpaper.exit_requested =
        task->exit_requested ? 1U : 0U;
    message->payload.wallpaper.ble_lifecycle =
        task->state.ble_lifecycle;
    message->payload.wallpaper.ble_status =
        task->state.ble_status;
    memcpy(message->payload.wallpaper.passkey_text,
           task->state.passkey_text,
           sizeof(message->payload.wallpaper.passkey_text));
    memcpy(message->payload.wallpaper.items, task->state.items,
           sizeof(message->payload.wallpaper.items));
    task->dirty = false;
    return true;
}
