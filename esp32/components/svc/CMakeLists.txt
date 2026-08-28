# svc — 业务服务层：拥有设置项状态。
#
# bsp_eebadge / nvs_flash / esp_timer 都放 PRIV_REQUIRES：svc 的公共头
# (include/svc_settings.h) 只用 esp_err_t，不暴露任何硬件或存储类型。这样
# 依赖 svc 的组件不会顺带看到 BSP 头文件。
#
# 这里刻意没有 lvgl：svc 是业务层，不许知道 UI 框架的存在（防抖因此用
# esp_timer 而不是 lv_timer）。
idf_component_register(
    SRCS "svc_settings.c" "svc_power.c" "svc_time.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bsp_eebadge eebadge_storage esp_timer esp_hw_support)
