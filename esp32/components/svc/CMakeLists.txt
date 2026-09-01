# svc — 业务服务层：拥有设置项状态和固件升级流程。
#
# 所有依赖都放 PRIV_REQUIRES：svc 的公共头只用 esp_err_t 和自己定义的类型，
# 不暴露任何硬件、存储或协议栈类型。这样依赖 svc 的组件不会顺带看到 BSP 头文件，
# 也不会看到 esp_ota_handle_t / NimBLE 那一套。
#
# ble_ota 也在 PRIV 里：UI 只该通过 svc_ota_* 开关升级通道，让它能 #include
# ble_ota.h 就等于给了它绕过 svc 直接操作 GATT 的机会。
#
# app_update 提供 esp_ota_*（begin/write/end/set_boot_partition/mark_app_valid）。
# esp_system 提供 esp_restart()。
#
# 这里刻意没有 lvgl：svc 是业务层，不许知道 UI 框架的存在（防抖因此用
# esp_timer 而不是 lv_timer；OTA 进度因此是被 UI 拉取的快照，不是回调）。
idf_component_register(
    SRCS "svc_settings.c" "svc_power.c" "svc_time.c" "svc_ota.c" "svc_assets.c"
    INCLUDE_DIRS "include"
    # "." 是给 svc_assets_internal.h 的：sink 只在 svc 内部从 svc_assets 传到
    # svc_ota，不进公开的 include/。
    PRIV_INCLUDE_DIRS "."
    PRIV_REQUIRES bsp_eebadge nvs_flash esp_timer esp_hw_support
                  ble_ota app_update esp_system asset_store esp_partition)
