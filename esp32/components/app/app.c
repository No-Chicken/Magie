#include "app.h"
#include "tasks/task_demo.h"

void app_start(void)
{
    /* Spawn business tasks. Add more here as the app grows. */
    task_demo_start();
}
