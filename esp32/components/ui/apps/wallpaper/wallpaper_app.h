#pragma once

#include "app_registry.h"

static inline bool wallpaper_app_state_valid(const app_ui_msg_t *message)
{
    return message != NULL &&
           message->version == APP_UI_MSG_VERSION &&
           message->size == sizeof(*message) &&
           message->app_id == APP_ID_WALLPAPER &&
           message->type == APP_UI_STATE_WALLPAPER;
}

extern const ui_app_descriptor_t wallpaper_app;
void wallpaper_app_state(const app_ui_msg_t *message);
