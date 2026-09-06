# svc — 业务服务层：拥有设置项状态和固件升级流程。
#
# 除 asset_store 之外的依赖都放 PRIV_REQUIRES：svc 的公共头只用 esp_err_t 和自己
# 定义的类型，不暴露任何硬件、存储或协议栈类型。这样依赖 svc 的组件不会顺带看到
# BSP 头文件，也不会看到 esp_ota_handle_t / NimBLE 那一套。
#
# asset_store 是唯一的例外，在 REQUIRES 里：svc_assets.h 的删除接口按
# asset_kind_t 取参（UI 说的是「第 2 张图片」而不是「第 2 个 slot」，那个区别
# 只有 kind 表达得出来）。这不算漏抽象 —— asset_kind_t 是素材格式的一部分，
# 而 UI 本来就直接读目录（ui_wallpaper.c 里的 asset_store_get），所以这条依赖
# 已经存在，写出来只是让它可见。
#
# ble_ota 在 PRIV 里：UI 只该通过 svc_ota_* 开关升级通道，让它能 #include
# ble_ota.h 就等于给了它绕过 svc 直接操作 GATT 的机会。
#
# app_update 提供 esp_ota_*（begin/write/end/set_boot_partition/mark_app_valid）。
# esp_system 提供 esp_restart()。
#
# app_bridge 在 PRIV 里，只为 svc_assets 广播 APP_EVT_ASSETS_CHANGED：素材是在
# BLE 任务里收完的，只有 svc_assets 知道目录变了，而首页必须丢掉解码缓存（缓存
# 按「第 n 张」索引，增删一个会让后面全部挪位）。README 的 R4.4 说过「svc 不依赖
# app_bridge」是现状而非铁律，解除时要确认不成环 —— app_bridge 只依赖 esp_event
# 和 esp_timer，不认识 svc，所以 svc -> app_bridge 是无环的。
# 放 PRIV 是因为这条依赖不出现在 svc 的任何公共头里。
#
# 这里刻意没有 lvgl：svc 是业务层，不许知道 UI 框架的存在（防抖因此用
# esp_timer 而不是 lv_timer；OTA 进度因此是被 UI 拉取的快照，不是回调）。
idf_component_register(
    SRCS "svc_settings.c" "svc_power.c" "svc_time.c" "svc_ota.c" "svc_assets.c"
         "svc_pomodoro.c" "svc_weather.c" "svc_codex_usage.c"
    INCLUDE_DIRS "include"
    # "." 是给 svc_assets_internal.h 的：sink 只在 svc 内部从 svc_assets 传到
    # svc_ota，不进公开的 include/。
    PRIV_INCLUDE_DIRS "."
    REQUIRES asset_store
    PRIV_REQUIRES bsp_eebadge nvs_flash esp_timer esp_hw_support
                  ble_ota app_update esp_system esp_partition app_bridge)
