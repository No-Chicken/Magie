idf_component_register(
    SRCS
        "app.c"
        "app_button.c"
        "tasks/task_imu.c"
        "tasks/task_pmic.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    # 依赖 bsp_eebadge 是因为这些任务要读硬件（IMU 采样、PMIC 状态、按键事件）——
    # app 是唯一被允许做「读」这类 BSP 调用的层，边界规则见根目录 README。
    REQUIRES app_bridge
    # 低电量阈值读取 svc_power 的内存策略，不在采集任务中持有另一份默认值。
    PRIV_REQUIRES bsp_eebadge esp_timer svc)
