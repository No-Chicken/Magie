#include "ui_menu_apps.h"
#include "ui_menu_pomodoro.h"
#include "ui_menu_codex_usage.h"
#include "ui_menu_weather.h"

/* Each current View owns its widgets and filters its typed state. */
void ui_menu_apps_state(const app_ui_msg_t *message)
{
    ui_menu_pomodoro_state(message);
    ui_menu_codex_usage_state(message);
    ui_menu_weather_state(message);
}
