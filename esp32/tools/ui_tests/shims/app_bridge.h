#pragma once
#include <stddef.h>
#define APP_EVT_LANG_CHANGED 1
int app_event_post(int id, const void *data, size_t size);
