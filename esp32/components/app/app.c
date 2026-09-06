#include "app.h"
#include "app_button.h"
#include "tasks/task_imu.h"
#include "tasks/task_pmic.h"

void app_start(void)
{
    /* 起业务任务。以后长出新的就加在这里。 */
    task_pmic_start();
    task_imu_start();

    /* 不是任务：按键由 BSP 在轮询，这里只是注册它的事件往哪走。 */
    app_button_start();
}
