#include "app.h"
#include "tasks/task_runtime.h"

/* Reserved independent domain for future non-wallpaper application state. */
#define APP_STATE_NVS_NAMESPACE "app_state"

static bool s_persistence_available;

void app_set_persistence_available(bool available)
{
    s_persistence_available = available;
}

void app_start(void)
{
    (void)APP_STATE_NVS_NAMESPACE;
    (void)task_runtime_start(s_persistence_available);
}
