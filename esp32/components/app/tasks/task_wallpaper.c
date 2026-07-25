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
    task->sequence = 0U;
    task->dirty = true;
}

bool task_wallpaper_handle_command(task_wallpaper_t *task,
                                   const app_ui_command_t *command,
                                   uint64_t now_ms)
{
    (void)now_ms;
    if (task == NULL || command == NULL ||
        command->app_id != APP_ID_WALLPAPER) {
        return false;
    }
    bool changed = false;
    if (command->type == APP_UI_CMD_REQUEST_STATE) {
        task->dirty = true;
        return true;
    } else if (command->type == APP_UI_CMD_WALLPAPER_SELECT) {
        changed = wallpaper_state_select(
            &task->state, command->payload.wallpaper_select.index,
            wallpaper_repository_count());
    } else if (command->type == APP_UI_CMD_CLOSE_APP) {
        if (task->state.page == WALLPAPER_PAGE_FULLSCREEN) {
            task->state.page = WALLPAPER_PAGE_GALLERY;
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
    task->dirty = false;
    return true;
}
