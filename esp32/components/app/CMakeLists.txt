idf_component_register(
    SRCS
        "app.c"
        "tasks/task_demo.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    REQUIRES app_events)
