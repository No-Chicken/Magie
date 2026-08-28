idf_component_register(
    SRCS
        "app.c"
        "app_button.c"
        "tasks/task_runtime.c"
        "tasks/task_imu.c"
        "tasks/task_pmic.c"
        "tasks/task_runtime_command_router.c"
        "tasks/task_weather.c"
        "tasks/task_pomodoro.c"
        "tasks/task_codex_usage.c"
        "tasks/task_wallpaper.c"
        "domain/weather/weather_cache.c"
        "domain/weather/weather_content.c"
        "domain/weather/weather_scene.c"
        "domain/weather/weather_state.c"
        "domain/pomodoro/pomodoro_state.c"
        "domain/codex_usage/codex_usage_cache.c"
        "domain/codex_usage/codex_usage_format.c"
        "domain/codex_usage/codex_usage_state.c"
        "domain/wallpaper/wallpaper_state.c"
        "providers/random/weather/weather_service_random.c"
        "providers/random/weather/weather_random_esp32.c"
        "providers/demo/codex_usage/codex_usage_service_fake.c"
        "providers/ble/wallpaper/wallpaper_ble_transport.c"
        "providers/ble/wallpaper/wallpaper_ble_transport_readiness.c"
        "providers/ble/wallpaper/wallpaper_ble_disconnect_recovery.c"
        "providers/ble/wallpaper/wallpaper_ble_fence.c"
        "providers/ble/wallpaper/wallpaper_ble_notify_guard.c"
        "providers/ble/wallpaper/wallpaper_owner_store.c"
        "providers/ble/wallpaper/wallpaper_rebind_journal.c"
        "providers/storage/wallpaper/wallpaper_manifest.c"
        "providers/storage/wallpaper/wallpaper_repository.c"
        "services/wallpaper/wallpaper_protocol.c"
        "services/wallpaper/wallpaper_rebind_protocol.c"
        "services/wallpaper/wallpaper_rebind_session.c"
        "services/wallpaper/wallpaper_rebind_service.c"
        "services/wallpaper/wallpaper_io_reset_guard.c"
        "services/wallpaper/wallpaper_io_shutdown_guard.c"
        "services/wallpaper/wallpaper_io_radio_start.c"
        "services/wallpaper/wallpaper_io_auth_loss.c"
        "services/wallpaper/wallpaper_transfer_service.c"
        "services/wallpaper/wallpaper_io_worker.c"
        "services/wallpaper/wallpaper_io_worker_projection.c"
        "services/wallpaper/wallpaper_projection_normalizer.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS
        "."
        "domain/weather"
        "domain/pomodoro"
        "domain/codex_usage"
        "domain/wallpaper"
        "providers/random/weather"
        "providers/demo/codex_usage"
        "providers/ble/wallpaper"
        "providers/storage/wallpaper"
        "services/wallpaper"
    REQUIRES app_bridge eebadge_storage wallpaper_animation
    PRIV_REQUIRES
        bsp_eebadge
        esp_timer
        esp_hw_support
        bt
        nvs_flash
        spiffs)

# ESP-IDF v5.5.4 ble_store_nvs.c compares adjacent bond records behind a
# runtime count guard. GCC 14 previously promoted its singleton-capacity i+1
# diagnostic to -Werror=array-bounds. The product now reserves two bonds, but
# without clean-build evidence that the vendored warning has disappeared,
# retain the demotion only for that translation unit; application Bluetooth
# warnings remain strict.
idf_component_get_property(wallpaper_bt_component bt COMPONENT_LIB)
set_source_files_properties(
    "$ENV{IDF_PATH}/components/bt/host/nimble/nimble/nimble/host/store/config/src/ble_store_nvs.c"
    TARGET_DIRECTORY ${wallpaper_bt_component}
    PROPERTIES COMPILE_OPTIONS "-Wno-error=array-bounds")
