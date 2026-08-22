#include "app.h"
#include "app_button.h"
#include "tasks/task_imu.h"
#include "tasks/task_pmic.h"

void app_start(void)
{
    /* Spawn business tasks. Add more here as the app grows. */
    task_pmic_start();
    task_imu_start();

    /* Not a task: the BSP already polls the key, so this only registers where
       its events go. */
    app_button_start();
}
