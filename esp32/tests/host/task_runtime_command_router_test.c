#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "task_runtime_command_router.h"

typedef struct {
    app_ui_command_t normal[2];
    size_t normal_count;
    app_ui_command_t page;
    bool page_valid;
    app_ui_command_t selection;
    bool selection_valid;
    app_ui_command_t playback;
    bool playback_valid;
    app_ui_command_t playback_stop;
    bool playback_stop_valid;
    app_ui_command_t radio;
    bool radio_valid;
    app_ui_command_t radio_stop;
    bool radio_stop_valid;
    uint64_t next_order;
} fake_sinks_t;

typedef struct {
    bool playback_active;
    bool radio_open;
} drained_state_t;

static drained_state_t drain_lifecycle(const fake_sinks_t *sinks)
{
    drained_state_t state = {0};
    state.playback_active =
        sinks->playback_valid &&
        (!sinks->playback_stop_valid ||
         task_runtime_command_order_after(
             sinks->playback.timestamp_ms,
             sinks->playback_stop.timestamp_ms));
    state.radio_open =
        sinks->radio_valid &&
        (!sinks->radio_stop_valid ||
         task_runtime_command_order_after(
             sinks->radio.timestamp_ms,
             sinks->radio_stop.timestamp_ms));
    return state;
}

static bool normal_enqueue(
    void *context, const app_ui_command_t *command)
{
    fake_sinks_t *sinks = context;
    if (sinks->normal_count >= 2U) {
        return false;
    }
    sinks->normal[sinks->normal_count++] = *command;
    return true;
}

static bool radio_overwrite(
    void *context, const app_ui_command_t *command)
{
    fake_sinks_t *sinks = context;
    sinks->radio = *command;
    sinks->radio_valid = true;
    return true;
}

static bool page_overwrite(
    void *context, const app_ui_command_t *command)
{
    fake_sinks_t *sinks = context;
    sinks->page = *command;
    sinks->page_valid = true;
    return true;
}

static bool selection_overwrite(
    void *context, const app_ui_command_t *command)
{
    fake_sinks_t *sinks = context;
    sinks->selection = *command;
    sinks->selection_valid = true;
    return true;
}

static bool playback_overwrite(
    void *context, const app_ui_command_t *command)
{
    fake_sinks_t *sinks = context;
    sinks->playback = *command;
    sinks->playback_valid = true;
    return true;
}

static bool playback_stop_overwrite(
    void *context, const app_ui_command_t *command)
{
    fake_sinks_t *sinks = context;
    sinks->playback_stop = *command;
    sinks->playback_stop_valid = true;
    return true;
}

static bool radio_stop_overwrite(
    void *context, const app_ui_command_t *command)
{
    fake_sinks_t *sinks = context;
    sinks->radio_stop = *command;
    sinks->radio_stop_valid = true;
    return true;
}

static app_ui_command_t command(app_ui_command_type_t type)
{
    app_ui_command_t value =
        APP_UI_COMMAND_INITIALIZER(APP_ID_WALLPAPER, type);
    return value;
}

static uint64_t next_lifecycle_order(void *context)
{
    fake_sinks_t *sinks = context;
    return ++sinks->next_order;
}

int main(void)
{
    fake_sinks_t sinks = {0};
    const task_runtime_command_sinks_t routes = {
        .normal_enqueue = normal_enqueue,
        .normal_context = &sinks,
        .page_overwrite = page_overwrite,
        .page_context = &sinks,
        .selection_overwrite = selection_overwrite,
        .selection_context = &sinks,
        .playback_overwrite = playback_overwrite,
        .playback_context = &sinks,
        .playback_stop_overwrite = playback_stop_overwrite,
        .playback_stop_context = &sinks,
        .radio_overwrite = radio_overwrite,
        .radio_context = &sinks,
        .radio_stop_overwrite = radio_stop_overwrite,
        .radio_stop_context = &sinks,
        .next_lifecycle_order = next_lifecycle_order,
        .lifecycle_order_context = &sinks,
    };

    const app_ui_command_type_t dedicated_types[] = {
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_BEGIN,
        APP_UI_CMD_WALLPAPER_NAVIGATION_SESSION_END,
        APP_UI_CMD_WALLPAPER_NAVIGATION_COMMIT,
        APP_UI_CMD_WALLPAPER_REQUEST_NAVIGATION_STATUS,
    };
    for (size_t index = 0U;
         index < sizeof(dedicated_types) / sizeof(dedicated_types[0]);
         ++index) {
        app_ui_command_t dedicated = command(dedicated_types[index]);
        assert(!task_runtime_route_ui_command(&dedicated, &routes));
        dedicated.app_id = APP_ID_WEATHER;
        assert(!task_runtime_route_ui_command(&dedicated, &routes));
    }
    assert(sinks.normal_count == 0U);
    assert(!sinks.page_valid);
    assert(!sinks.selection_valid);
    assert(!sinks.playback_valid);
    assert(!sinks.playback_stop_valid);
    assert(!sinks.radio_valid);
    assert(!sinks.radio_stop_valid);

    app_ui_command_t value = command(APP_UI_CMD_WALLPAPER_NEXT_PAGE);
    assert(task_runtime_route_ui_command(&value, &routes));
    assert(task_runtime_route_ui_command(&value, &routes));
    assert(!task_runtime_route_ui_command(&value, &routes));
    assert(sinks.normal_count == 2U);

    /* NEXT/PREV are advisory motion intents; SELECT is the authoritative
     * completion/cancellation and must survive normal queue saturation. */
    value = command(APP_UI_CMD_WALLPAPER_SELECT);
    value.payload.wallpaper_select.item_id = 101U;
    assert(task_runtime_route_ui_command(&value, &routes));
    assert(sinks.selection_valid);
    assert(sinks.selection.payload.wallpaper_select.item_id == 101U);

    /* Wallpaper page intent survives normal-queue overflow so RADIO_START
     * cannot be retained while its required OPEN_APP predecessor is lost. */
    value = command(APP_UI_CMD_OPEN_APP);
    assert(task_runtime_route_ui_command(&value, &routes));
    assert(sinks.page_valid);
    assert(sinks.page.type == APP_UI_CMD_OPEN_APP);

    value = command(APP_UI_CMD_WALLPAPER_RADIO_START);
    assert(task_runtime_route_ui_command(&value, &routes));
    assert(sinks.radio_valid);
    assert(sinks.radio.type == APP_UI_CMD_WALLPAPER_RADIO_START);

    /* Runtime drains page intent before radio intent. This models the
     * task's OPEN_APP prerequisite while the normal queue remains full. */
    bool page_carousel = false;
    bool radio_open = false;
    if (sinks.page_valid) {
        page_carousel = sinks.page.type == APP_UI_CMD_OPEN_APP;
    }
    if (sinks.radio_valid &&
        sinks.radio.type == APP_UI_CMD_WALLPAPER_RADIO_START) {
        radio_open = page_carousel;
    }
    assert(page_carousel);
    assert(radio_open);

    /* Playback lifecycle has an independent reliable mailbox: RADIO_STOP must
     * not overwrite it because radio teardown deliberately preserves the
     * catalog-domain playback session. Latest-wins also preserves a newer
     * request after an older stop. */
    value = command(APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    value.sequence = 40U;
    assert(task_runtime_route_ui_command(&value, &routes));
    value = command(APP_UI_CMD_WALLPAPER_PLAYBACK_STOP);
    value.sequence = 41U;
    assert(task_runtime_route_ui_command(&value, &routes));
    assert(sinks.playback_valid);
    assert(sinks.playback.type ==
           APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    assert(sinks.playback_stop_valid);
    assert(sinks.playback_stop.type ==
           APP_UI_CMD_WALLPAPER_PLAYBACK_STOP);
    assert(sinks.playback_stop.sequence == 41U);
    drained_state_t drained = drain_lifecycle(&sinks);
    assert(!drained.playback_active);

    value = command(APP_UI_CMD_WALLPAPER_RADIO_STOP);
    assert(task_runtime_route_ui_command(&value, &routes));
    assert(sinks.radio_stop_valid);
    assert(sinks.radio_stop.type == APP_UI_CMD_WALLPAPER_RADIO_STOP);
    assert(sinks.playback_stop_valid);
    assert(sinks.playback_stop.sequence == 41U);
    assert(sinks.normal_count == 2U);

    value = command(APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    value.sequence = 42U;
    assert(task_runtime_route_ui_command(&value, &routes));
    assert(sinks.playback.type ==
           APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    assert(sinks.playback.sequence == 42U);
    drained = drain_lifecycle(&sinks);
    assert(drained.playback_active);

    value = command(APP_UI_CMD_WALLPAPER_RADIO_STOP);
    assert(task_runtime_route_ui_command(&value, &routes));
    value = command(APP_UI_CMD_WALLPAPER_RADIO_START);
    assert(task_runtime_route_ui_command(&value, &routes));
    assert(sinks.radio_stop_valid);
    assert(sinks.radio_stop.type == APP_UI_CMD_WALLPAPER_RADIO_STOP);
    assert(sinks.radio.type == APP_UI_CMD_WALLPAPER_RADIO_START);
    drained = drain_lifecycle(&sinks);
    assert(drained.radio_open);

    fake_sinks_t leave_sinks = {0};
    const task_runtime_command_sinks_t leave_routes = {
        .normal_enqueue = normal_enqueue,
        .normal_context = &leave_sinks,
        .page_overwrite = page_overwrite,
        .page_context = &leave_sinks,
        .selection_overwrite = selection_overwrite,
        .selection_context = &leave_sinks,
        .playback_overwrite = playback_overwrite,
        .playback_context = &leave_sinks,
        .playback_stop_overwrite = playback_stop_overwrite,
        .playback_stop_context = &leave_sinks,
        .radio_overwrite = radio_overwrite,
        .radio_context = &leave_sinks,
        .radio_stop_overwrite = radio_stop_overwrite,
        .radio_stop_context = &leave_sinks,
        .next_lifecycle_order = next_lifecycle_order,
        .lifecycle_order_context = &leave_sinks,
    };
    value = command(APP_UI_CMD_WALLPAPER_PLAYBACK_REQUEST);
    assert(task_runtime_route_ui_command(&value, &leave_routes));
    value = command(APP_UI_CMD_WALLPAPER_PLAYBACK_STOP);
    assert(task_runtime_route_ui_command(&value, &leave_routes));
    value = command(APP_UI_CMD_WALLPAPER_RADIO_START);
    assert(task_runtime_route_ui_command(&value, &leave_routes));
    value = command(APP_UI_CMD_WALLPAPER_RADIO_STOP);
    assert(task_runtime_route_ui_command(&value, &leave_routes));
    drained = drain_lifecycle(&leave_sinks);
    assert(!drained.playback_active);
    assert(!drained.radio_open);

    value = command(APP_UI_CMD_CLOSE_APP);
    assert(task_runtime_route_ui_command(&value, &routes));
    value = command(APP_UI_CMD_OPEN_APP);
    assert(task_runtime_route_ui_command(&value, &routes));
    assert(sinks.page.type == APP_UI_CMD_OPEN_APP);
    assert(sinks.radio.type == APP_UI_CMD_WALLPAPER_RADIO_START);

    puts("EEBADGE_TASK_RUNTIME_ROUTER_OK page=latest selection=reliable playback=ordered radio=ordered normal_overflow=isolated");
    return 0;
}
