#include <assert.h>
#include <stdio.h>

#include "eebadge/events/ui_command.h"
#include "eebadge/events/ui_state.h"

_Static_assert(APP_UI_COMMAND_VERSION == 2U,
               "Weather command ABI must remain version 2 until Task 3");

int main(void)
{
    app_ui_weather_state_t weather = {
        .scene_index = 3U,
        .scene_count = 8U,
        .icon = 3U,
        .condition = 3U,
    };
    app_ui_command_t next = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WEATHER, APP_UI_CMD_WEATHER_NEXT);
    app_ui_command_t previous = APP_UI_COMMAND_INITIALIZER(
        APP_ID_WEATHER, APP_UI_CMD_WEATHER_PREVIOUS);

    assert(weather.scene_index == weather.condition);
    assert(weather.scene_count == 8U);
    assert(weather.icon == weather.condition);
    assert(next.type == APP_UI_CMD_WEATHER_NEXT);
    assert(previous.type == APP_UI_CMD_WEATHER_PREVIOUS);
    puts("EEBADGE_WEATHER_ABI_COMPATIBILITY_OK payload=legacy+session commands=2");
    return 0;
}
