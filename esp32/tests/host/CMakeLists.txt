cmake_minimum_required(VERSION 3.16)
project(eebadge_host_tests C)
enable_testing()

if(WIN32)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# Keep generated MinGW dependency paths below the legacy Windows limit even
# when this linked worktree has a long absolute name.
set(CMAKE_OBJECT_PATH_MAX 240)

if(NOT DEFINED EEBADGE_PROJECT_ROOT)
    message(FATAL_ERROR "EEBADGE_PROJECT_ROOT is required")
endif()

add_executable(app_bridge_test
    app_bridge_test.c
    fakes/fake_runtime.c
    ${EEBADGE_PROJECT_ROOT}/components/app_bridge/app_bridge.c)
target_sources(app_bridge_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app_bridge/wallpaper_navigation.c)

target_compile_features(app_bridge_test PRIVATE c_std_11)
target_compile_options(app_bridge_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(app_bridge_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app_bridge/include
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include)
add_custom_target(app_bridge_test_run
    COMMAND $<TARGET_FILE:app_bridge_test>
    DEPENDS app_bridge_test)

add_executable(display_disc_mask_test
    display_disc_mask_test.c
    ${EEBADGE_PROJECT_ROOT}/components/bsp_eebadge/bsp_display_mask.c)
target_compile_features(display_disc_mask_test PRIVATE c_std_11)
target_compile_options(display_disc_mask_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(display_disc_mask_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/bsp_eebadge/include)
add_custom_target(display_disc_mask_test_run ALL
    COMMAND $<TARGET_FILE:display_disc_mask_test>
    DEPENDS display_disc_mask_test)

add_executable(wallpaper_catalog_task_test
    wallpaper_catalog_task_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/wallpaper/wallpaper_state.c
    ${EEBADGE_PROJECT_ROOT}/components/app/tasks/task_wallpaper.c)
target_sources(wallpaper_catalog_task_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app_bridge/wallpaper_navigation.c)
target_compile_features(wallpaper_catalog_task_test PRIVATE c_std_11)
target_compile_options(wallpaper_catalog_task_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_catalog_task_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/tasks
    ${EEBADGE_PROJECT_ROOT}/components/app_bridge/include)
add_custom_target(wallpaper_catalog_task_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_catalog_task_test>
    DEPENDS wallpaper_catalog_task_test)

add_executable(wallpaper_projection_normalizer_test
    wallpaper_projection_normalizer_test.c)
target_sources(wallpaper_projection_normalizer_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_projection_normalizer.c)
target_compile_features(wallpaper_projection_normalizer_test PRIVATE c_std_11)
target_compile_options(wallpaper_projection_normalizer_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_projection_normalizer_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app_bridge/include)
add_custom_target(wallpaper_projection_normalizer_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_projection_normalizer_test>
    DEPENDS wallpaper_projection_normalizer_test)

add_executable(wallpaper_io_worker_projection_test
    wallpaper_io_worker_projection_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_io_worker_projection.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_projection_normalizer.c)
target_compile_features(wallpaper_io_worker_projection_test PRIVATE c_std_11)
target_compile_options(wallpaper_io_worker_projection_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_io_worker_projection_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app_bridge/include)
add_custom_target(wallpaper_io_worker_projection_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_io_worker_projection_test>
    DEPENDS wallpaper_io_worker_projection_test)

add_executable(task_runtime_command_router_test
    task_runtime_command_router_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/tasks/task_runtime_command_router.c)
target_compile_features(task_runtime_command_router_test PRIVATE c_std_11)
target_compile_options(task_runtime_command_router_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(task_runtime_command_router_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app/tasks
    ${EEBADGE_PROJECT_ROOT}/components/app_bridge/include)
add_custom_target(task_runtime_command_router_test_run ALL
    COMMAND $<TARGET_FILE:task_runtime_command_router_test>
    DEPENDS task_runtime_command_router_test)

add_executable(domain_models_test
    domain_models_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/weather/weather_cache.c
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/weather/weather_content.c
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/weather/weather_scene.c
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/weather/weather_state.c
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/pomodoro/pomodoro_state.c
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/codex_usage/codex_usage_cache.c
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/codex_usage/codex_usage_format.c
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/codex_usage/codex_usage_state.c
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/wallpaper/wallpaper_state.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/random/weather/weather_service_random.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/demo/codex_usage/codex_usage_service_fake.c
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/storage_spiffs.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper/wallpaper_manifest.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper/wallpaper_repository.c
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/wallpaper_animation.c
    ${EEBADGE_PROJECT_ROOT}/components/app/tasks/task_weather.c
    ${EEBADGE_PROJECT_ROOT}/components/app/tasks/task_pomodoro.c
    ${EEBADGE_PROJECT_ROOT}/components/app/tasks/task_codex_usage.c
    ${EEBADGE_PROJECT_ROOT}/components/app/tasks/task_wallpaper.c)
target_sources(domain_models_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app_bridge/wallpaper_navigation.c)

target_compile_features(domain_models_test PRIVATE c_std_11)
target_compile_options(domain_models_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(domain_models_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/weather
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/pomodoro
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/codex_usage
    ${EEBADGE_PROJECT_ROOT}/components/app/domain/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/random/weather
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/demo/codex_usage
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/include
    ${EEBADGE_PROJECT_ROOT}/components/app/tasks
    ${EEBADGE_PROJECT_ROOT}/components/app_bridge/include)
add_custom_target(domain_models_test_run
    COMMAND $<TARGET_FILE:domain_models_test>
    DEPENDS domain_models_test)

add_executable(lvgl_timer_ownership_test
    lvgl_timer_ownership_test.c
    fakes/fake_lvgl.c
    ${EEBADGE_PROJECT_ROOT}/components/ui/common/lv_lib_pm.c)

target_compile_features(lvgl_timer_ownership_test PRIVATE c_std_11)
target_compile_options(lvgl_timer_ownership_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(lvgl_timer_ownership_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/ui/common)

add_executable(wallpaper_bsp_image_test
    wallpaper_bsp_image_test.c
    ${EEBADGE_PROJECT_ROOT}/components/bsp_eebadge/bsp_wallpaper_image.c
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/storage_spiffs.c)
target_compile_definitions(
    wallpaper_bsp_image_test PRIVATE WALLPAPER_BSP_HOST_TEST=1)
target_compile_features(wallpaper_bsp_image_test PRIVATE c_std_11)
target_compile_options(
    wallpaper_bsp_image_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_bsp_image_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/bsp_eebadge/include
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include)
add_custom_target(wallpaper_bsp_image_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_bsp_image_test>
    DEPENDS wallpaper_bsp_image_test)

add_executable(wallpaper_protocol_test
    wallpaper_protocol_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_protocol.c)

target_compile_features(wallpaper_protocol_test PRIVATE c_std_11)
target_compile_options(wallpaper_protocol_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_protocol_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper)

add_custom_target(wallpaper_protocol_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_protocol_test>
    DEPENDS wallpaper_protocol_test)

add_executable(wallpaper_rebind_protocol_test
    wallpaper_rebind_protocol_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_rebind_protocol.c)
target_compile_features(wallpaper_rebind_protocol_test PRIVATE c_std_11)
target_compile_options(wallpaper_rebind_protocol_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_rebind_protocol_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper)
add_custom_target(wallpaper_rebind_protocol_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_rebind_protocol_test>
    DEPENDS wallpaper_rebind_protocol_test)

add_executable(wallpaper_rebind_session_test
    wallpaper_rebind_session_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_rebind_session.c)
target_compile_features(wallpaper_rebind_session_test PRIVATE c_std_11)
target_compile_options(wallpaper_rebind_session_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_rebind_session_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include)
add_custom_target(wallpaper_rebind_session_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_rebind_session_test>
    DEPENDS wallpaper_rebind_session_test)

add_executable(wallpaper_rebind_service_test
    wallpaper_rebind_service_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_rebind_protocol.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_rebind_session.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_rebind_service.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_owner_store.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.c)
target_compile_features(wallpaper_rebind_service_test PRIVATE c_std_11)
target_compile_options(
    wallpaper_rebind_service_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_rebind_service_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper)
add_custom_target(wallpaper_rebind_service_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_rebind_service_test>
    DEPENDS wallpaper_rebind_service_test)

add_library(wp_xfer_repo_support STATIC
    fakes/fake_wallpaper_storage.c
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/storage_spiffs.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper/wallpaper_manifest.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper/wallpaper_repository.c
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/wallpaper_animation.c)
target_compile_features(wp_xfer_repo_support PRIVATE c_std_11)
target_compile_options(wp_xfer_repo_support PRIVATE -Wall -Wextra -Werror)
target_include_directories(wp_xfer_repo_support PRIVATE
    fakes
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/include)

add_executable(wallpaper_transfer_service_test
    wallpaper_transfer_service_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_protocol.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_transfer_service.c)

target_compile_features(wallpaper_transfer_service_test PRIVATE c_std_11)
target_compile_options(wallpaper_transfer_service_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_transfer_service_test PRIVATE
    fakes
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/include)
target_link_libraries(
    wallpaper_transfer_service_test PRIVATE wp_xfer_repo_support)

add_custom_target(wallpaper_transfer_service_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_transfer_service_test>
    DEPENDS wallpaper_transfer_service_test)

add_executable(wallpaper_rebind_worker_test
    wallpaper_rebind_worker_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_protocol.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_transfer_service.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_rebind_protocol.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_rebind_session.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_rebind_service.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_owner_store.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.c
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/wallpaper_animation.c)
target_compile_features(wallpaper_rebind_worker_test PRIVATE c_std_11)
target_compile_options(wallpaper_rebind_worker_test PRIVATE
    -Wall -Wextra -Werror -Wno-unused-function)
target_include_directories(wallpaper_rebind_worker_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/include
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper)
add_custom_target(wallpaper_rebind_worker_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_rebind_worker_test>
    DEPENDS wallpaper_rebind_worker_test)

add_executable(wallpaper_owner_test
    wallpaper_owner_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_owner_store.c)

target_compile_features(wallpaper_owner_test PRIVATE c_std_11)
target_compile_options(wallpaper_owner_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_owner_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper)

add_custom_target(wallpaper_owner_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_owner_test>
    DEPENDS wallpaper_owner_test)

add_executable(wallpaper_io_radio_start_test
    wallpaper_io_radio_start_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_io_radio_start.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_owner_store.c)
target_compile_features(wallpaper_io_radio_start_test PRIVATE c_std_11)
target_compile_options(wallpaper_io_radio_start_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_io_radio_start_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper)
add_custom_target(wallpaper_io_radio_start_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_io_radio_start_test>
    DEPENDS wallpaper_io_radio_start_test)

add_executable(wallpaper_rebind_journal_test
    wallpaper_rebind_journal_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_rebind_journal.c)
target_compile_features(wallpaper_rebind_journal_test PRIVATE c_std_11)
target_compile_options(
    wallpaper_rebind_journal_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_rebind_journal_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper)
add_custom_target(wallpaper_rebind_journal_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_rebind_journal_test>
    DEPENDS wallpaper_rebind_journal_test)

add_executable(wallpaper_ble_fence_test
    wallpaper_ble_fence_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_fence.c)
target_compile_features(wallpaper_ble_fence_test PRIVATE c_std_11)
target_compile_options(wallpaper_ble_fence_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_ble_fence_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper)
add_custom_target(wallpaper_ble_fence_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_ble_fence_test>
    DEPENDS wallpaper_ble_fence_test)

add_executable(wallpaper_io_reset_guard_test
    wallpaper_io_reset_guard_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_io_reset_guard.c)
target_compile_features(wallpaper_io_reset_guard_test PRIVATE c_std_11)
target_compile_options(wallpaper_io_reset_guard_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_io_reset_guard_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper)
add_custom_target(wallpaper_io_reset_guard_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_io_reset_guard_test>
    DEPENDS wallpaper_io_reset_guard_test)

add_executable(wallpaper_io_shutdown_guard_test
    wallpaper_io_shutdown_guard_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_io_shutdown_guard.c)
target_compile_features(wallpaper_io_shutdown_guard_test PRIVATE c_std_11)
target_compile_options(wallpaper_io_shutdown_guard_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_io_shutdown_guard_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper)
add_custom_target(wallpaper_io_shutdown_guard_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_io_shutdown_guard_test>
    DEPENDS wallpaper_io_shutdown_guard_test)

add_executable(wallpaper_ble_notify_guard_test
    wallpaper_ble_notify_guard_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_notify_guard.c)
target_compile_features(wallpaper_ble_notify_guard_test PRIVATE c_std_11)
target_compile_options(wallpaper_ble_notify_guard_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_ble_notify_guard_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper)
add_custom_target(wallpaper_ble_notify_guard_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_ble_notify_guard_test>
    DEPENDS wallpaper_ble_notify_guard_test)

find_package(Threads REQUIRED)
add_executable(wallpaper_ble_transport_test
    wallpaper_ble_transport_test.c
    fakes/fake_ble_runtime.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_transport.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_fence.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_notify_guard.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_disconnect_recovery.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_transport_readiness.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_io_auth_loss.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_transfer_service.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_protocol.c)
target_compile_features(wallpaper_ble_transport_test PRIVATE c_std_11)
target_compile_options(wallpaper_ble_transport_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_ble_transport_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper)
target_link_libraries(wallpaper_ble_transport_test PRIVATE Threads::Threads)
add_custom_target(wallpaper_ble_transport_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_ble_transport_test>
    DEPENDS wallpaper_ble_transport_test)

add_executable(wallpaper_io_auth_loss_test
    wallpaper_io_auth_loss_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_io_auth_loss.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_transfer_service.c
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper/wallpaper_protocol.c)
target_compile_features(wallpaper_io_auth_loss_test PRIVATE c_std_11)
target_compile_options(wallpaper_io_auth_loss_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_io_auth_loss_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/services/wallpaper)
add_custom_target(wallpaper_io_auth_loss_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_io_auth_loss_test>
    DEPENDS wallpaper_io_auth_loss_test)

target_link_libraries(wallpaper_ble_notify_guard_test PRIVATE
    Threads::Threads)
add_executable(wallpaper_ble_disconnect_recovery_test
    wallpaper_ble_disconnect_recovery_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_disconnect_recovery.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_notify_guard.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_transport_readiness.c)
target_compile_features(wallpaper_ble_disconnect_recovery_test PRIVATE c_std_11)
target_compile_options(wallpaper_ble_disconnect_recovery_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_ble_disconnect_recovery_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper)
target_link_libraries(wallpaper_ble_disconnect_recovery_test PRIVATE
    Threads::Threads)
add_custom_target(wallpaper_ble_disconnect_recovery_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_ble_disconnect_recovery_test>
    DEPENDS wallpaper_ble_disconnect_recovery_test)

add_executable(wallpaper_ble_transport_readiness_test
    wallpaper_ble_transport_readiness_test.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper/wallpaper_ble_transport_readiness.c)
target_compile_features(wallpaper_ble_transport_readiness_test PRIVATE c_std_11)
target_compile_options(wallpaper_ble_transport_readiness_test PRIVATE
    -Wall -Wextra -Werror)
target_include_directories(wallpaper_ble_transport_readiness_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/ble/wallpaper)
target_link_libraries(wallpaper_ble_transport_readiness_test PRIVATE
    Threads::Threads)
add_custom_target(wallpaper_ble_transport_readiness_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_ble_transport_readiness_test>
    DEPENDS wallpaper_ble_transport_readiness_test)

add_executable(wallpaper_repository_test
    wallpaper_repository_test.c
    fakes/fake_wallpaper_storage.c
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/storage_spiffs.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper/wallpaper_manifest.c
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper/wallpaper_repository.c
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/wallpaper_animation.c)

target_compile_features(wallpaper_repository_test PRIVATE c_std_11)
target_compile_options(wallpaper_repository_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_repository_test PRIVATE
    fakes
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/app/providers/storage/wallpaper
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/include)

add_custom_target(wallpaper_repository_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_repository_test>
    DEPENDS wallpaper_repository_test)

add_executable(storage_adapter_test
    storage_adapter_test.c
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/storage_spiffs.c)
target_compile_features(storage_adapter_test PRIVATE c_std_11)
target_compile_options(storage_adapter_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(storage_adapter_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include)
add_custom_target(storage_adapter_test_run ALL
    COMMAND $<TARGET_FILE:storage_adapter_test>
    DEPENDS storage_adapter_test)

add_executable(spiffs_mount_test
    spiffs_mount_test.c
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/storage_spiffs.c
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/storage_spiffs_reclaim.c)
target_compile_definitions(spiffs_mount_test PRIVATE ESP_PLATFORM=1)
target_compile_features(spiffs_mount_test PRIVATE c_std_11)
target_compile_options(spiffs_mount_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(spiffs_mount_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include)
add_custom_target(spiffs_mount_test_run ALL
    COMMAND $<TARGET_FILE:spiffs_mount_test>
    DEPENDS spiffs_mount_test)

add_executable(spiffs_reclaim_test
    spiffs_reclaim_test.c
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/storage_spiffs_reclaim.c)
target_compile_definitions(spiffs_reclaim_test PRIVATE ESP_PLATFORM=1)
target_compile_features(spiffs_reclaim_test PRIVATE c_std_11)
target_compile_options(spiffs_reclaim_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(spiffs_reclaim_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include)
add_custom_target(spiffs_reclaim_test_run ALL
    COMMAND $<TARGET_FILE:spiffs_reclaim_test>
    DEPENDS spiffs_reclaim_test)

add_executable(wallpaper_animation_package_test
    wallpaper_animation_package_test.c
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/wallpaper_animation.c)
target_compile_features(wallpaper_animation_package_test PRIVATE c_std_11)
target_compile_options(wallpaper_animation_package_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_animation_package_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/include)
set(WALLPAPER_ANIMATION_VALID_FIXTURE
    "${EEBADGE_PROJECT_ROOT}/tests/fixtures/wallpaper-animation/eepa-two-frame-valid.bin")
set(WALLPAPER_ANIMATION_BAD_CRC_FIXTURE
    "${EEBADGE_PROJECT_ROOT}/tests/fixtures/wallpaper-animation/eepa-bad-frame-crc.bin")
add_custom_target(wallpaper_animation_package_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_animation_package_test>
        "${WALLPAPER_ANIMATION_VALID_FIXTURE}"
        "${WALLPAPER_ANIMATION_BAD_CRC_FIXTURE}"
    DEPENDS
        wallpaper_animation_package_test
        "${WALLPAPER_ANIMATION_VALID_FIXTURE}"
        "${WALLPAPER_ANIMATION_BAD_CRC_FIXTURE}"
    VERBATIM)
add_test(NAME wallpaper_animation_package_test
    COMMAND $<TARGET_FILE:wallpaper_animation_package_test>
        "${WALLPAPER_ANIMATION_VALID_FIXTURE}"
        "${WALLPAPER_ANIMATION_BAD_CRC_FIXTURE}")

add_executable(wallpaper_animation_core_test
    wallpaper_animation_core_test.c
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/wallpaper_animation_player_core.c)
target_compile_features(wallpaper_animation_core_test PRIVATE c_std_11)
target_compile_options(wallpaper_animation_core_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_animation_core_test PRIVATE
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation)
add_custom_target(wallpaper_animation_core_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_animation_core_test>
    DEPENDS wallpaper_animation_core_test)

add_library(wap_spiffs OBJECT
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/storage_spiffs.c)
target_compile_features(wap_spiffs PRIVATE c_std_11)
target_compile_options(wap_spiffs PRIVATE -Wall -Wextra -Werror)
target_include_directories(wap_spiffs PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include)

add_executable(wallpaper_animation_player_test
    wallpaper_animation_player_test.c
    fakes/fake_runtime.c
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/wallpaper_animation_player.c
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/wallpaper_animation_player_core.c
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/wallpaper_animation.c)
target_compile_features(wallpaper_animation_player_test PRIVATE c_std_11)
target_compile_options(wallpaper_animation_player_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(wallpaper_animation_player_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/eebadge_storage/include
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation/include
    ${EEBADGE_PROJECT_ROOT}/components/wallpaper_animation)
add_custom_target(wallpaper_animation_player_test_run ALL
    COMMAND $<TARGET_FILE:wallpaper_animation_player_test>
    DEPENDS wallpaper_animation_player_test)
