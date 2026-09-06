#include "ui_subapps.h"

#include <stddef.h>

#include "pomodoro/ui_menu_pomodoro.h"
#include "codex_usage/ui_menu_codex_usage.h"
#include "weather/ui_menu_weather.h"

const ui_menu_view_t *ui_subapps_entry(app_id_t app_id)
{
    switch (app_id) {
    case APP_ID_POMODORO: return &ui_menu_pomodoro_view;
    case APP_ID_CODEX_USAGE: return &ui_menu_codex_usage_view;
    case APP_ID_WEATHER: return &ui_menu_weather_view;
    default: return NULL;
    }
}

void ui_subapps_state(const app_ui_msg_t *message)
{
    if (!message || message->version != APP_UI_MSG_VERSION ||
        message->size != sizeof(*message)) return;

    switch (message->app_id) {
    case APP_ID_POMODORO: ui_menu_pomodoro_state(message); break;
    case APP_ID_CODEX_USAGE: ui_menu_codex_usage_state(message); break;
    case APP_ID_WEATHER: ui_menu_weather_state(message); break;
    default: break;
    }
}
