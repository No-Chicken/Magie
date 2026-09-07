# svc 保存业务状态，不依赖 LVGL；定时器使用 esp_timer。
# 公共头使用 asset_kind_t，因此 asset_store 为公开依赖。
# BSP、NVS、BLE 和升级接口仅供实现使用，放在 PRIV_REQUIRES。
# app_bridge 用于广播设置和素材变化，不依赖 svc，依赖方向无环。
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
