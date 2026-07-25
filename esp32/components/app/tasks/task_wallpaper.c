#include "task_wallpaper.h"

#include <stddef.h>

#include "wallpaper_repository.h"

void task_wallpaper_init(task_wallpaper_t *task)
{
    if (task == NULL) {
        return;
    }
    wallpaper_state_init(&task->state);
    (void)wallpaper_state_open_app(&task->state);
    task->hold_started_ms = 0U;
    task->sequence = 0U;
    task->dirty = true;
    task->exit_requested = false;
}

bool task_wallpaper_tick(task_wallpaper_t *task, uint64_t now_ms)
{
    if (task == NULL || !task->state.hold_active) {
        return false;
    }
    const uint8_t before = wallpaper_state_hold_percent(&task->state);
    const uint64_t elapsed =
        now_ms >= task->hold_started_ms ? now_ms - task->hold_started_ms : 0U;
    (void)wallpaper_state_update_hold(
        &task->state, elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed);
    if (wallpaper_state_hold_percent(&task->state) == before) {
        return false;
    }
    task->dirty = true;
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
            task->hold_started_ms = 0U;
            changed = true;
        }
    } else if (command->type == APP_UI_CMD_HOLD_CANCEL) {
        changed = task->state.hold_active || task->exit_requested;
        wallpaper_state_cancel_hold(&task->state);
        task->hold_started_ms = 0U;
        task->exit_requested = false;
    } else if (command->type == APP_UI_CMD_WALLPAPER_SELECT) {
        changed = wallpaper_state_select(
            &task->state, command->payload.wallpaper_select.index,
            wallpaper_repository_count());
    } else if (command->type == APP_UI_CMD_CLOSE_APP) {
        if (task->state.page == WALLPAPER_PAGE_FULLSCREEN) {
            task->state.page = WALLPAPER_PAGE_GALLERY;
            wallpaper_state_cancel_hold(&task->state);
            task->hold_started_ms = 0U;
            task->exit_requested = false;
            changed = true;
        } else {
            changed = wallpaper_state_back_home(&task->state);
        }
    } else if (command->type == APP_UI_CMD_OPEN_APP &&
               task->state.page == WALLPAPER_PAGE_APP_HOME) {
        changed = wallpaper_state_open_app(&task->state);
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
    message->payload.wallpaper.selected_index =
        task->state.selected_index == WALLPAPER_NO_SELECTION
            ? UINT8_MAX
            : (uint8_t)task->state.selected_index;
    message->payload.wallpaper.count =
        (uint8_t)wallpaper_repository_count();
    message->payload.wallpaper.page = (uint8_t)task->state.page;
    message->payload.wallpaper.hold_active =
        task->state.hold_active ? 1U : 0U;
    message->payload.wallpaper.hold_percent =
        wallpaper_state_hold_percent(&task->state);
    message->payload.wallpaper.exit_requested =
        task->exit_requested ? 1U : 0U;
    task->dirty = false;
    return true;
}
