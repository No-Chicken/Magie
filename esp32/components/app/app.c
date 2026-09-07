#include "app.h"
#include "app_button.h"
#include "tasks/task_imu.h"
#include "tasks/task_pmic.h"

void app_start(void)
{
    /* 启动业务采集任务和按键事件转换。 */
    task_pmic_start();
    task_imu_start();

    /* 不是任务：按键由 BSP 在轮询，这里只是注册它的事件往哪走。 */
    app_button_start();
}
