idf_component_register(
    SRCS
        "app.c"
        "app_button.c"
        "tasks/task_imu.c"
        "tasks/task_pmic.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    # bsp_eebadge because the tasks read the hardware (IMU samples, PMIC status,
    # key events) -- app is the only layer allowed to do the read class of BSP
    # calls, see the boundary rules in the root README.
    REQUIRES app_bridge
    PRIV_REQUIRES bsp_eebadge esp_timer)
