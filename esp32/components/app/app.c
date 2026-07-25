#include "app.h"
#include "tasks/task_runtime.h"

void app_start(void)
{
    (void)task_runtime_start();
}
