# svc 保存业务状态，不依赖 LVGL；定时器使用 esp_timer。
# 公共头使用 asset_kind_t，因此 asset_store 为公开依赖。
# BSP、NVS、BLE 和升级接口仅供实现使用，放在 PRIV_REQUIRES。
# app_bridge 用于广播设置和素材变化，不依赖 svc，依赖方向无环。
idf_component_register(
    SRCS
        "devtools/svc_crashlog.c"
        "devtools/svc_eedb.c"
        "devtools/svc_eedb_frame.c"
        "system/svc_settings.c"
        "system/svc_power.c"
        "system/svc_time.c"
        "transfer/svc_ota.c"
        "transfer/svc_assets.c"
        "apps/svc_apps.c"
        "apps/svc_apps_init.c"
        "apps/svc_apps_install.c"
        "apps/svc_apps_state.c"
        "apps/svc_apps_session.c"
        "apps/svc_apps_mgmt.c"
        "apps/svc_apps_cover.c"
        "apps/svc_apps_title_font.c"
        "apps/svc_apps_transport.c"
        "apps/svc_apps_receive.c"
        "apps/svc_apps_recovery.c"
        "apps/svc_apps_imu.c"
        "apps/svc_apps_device.c"
        "apps/svc_apps_text.c"
        "audio/svc_apps_audio.c"
        "audio/svc_audio_session.c"
        "audio/svc_apps_mic.c"
        "apps/svc_apps_runtime_profile.c"
        "apps/svc_apps_wire.c"
        "transfer/svc_transfer.c"
        "transfer/svc_ota_usb.c"
        "transfer/svc_ota_wire.c"
        "system/svc_device_info.c"
        "system/svc_power_mode.c"
        "system/svc_accessory.c"
        "system/svc_link.c"
        "system/svc_usb_input.c"
        "devtools/svc_hwtest.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private" "apps"
    REQUIRES asset_store tinyrt_core
    # 串口与 BLE 输入共用 acc_proto。协议层不依赖系统传输与设置。
    PRIV_REQUIRES acc_proto bsp_magie nvs_flash esp_timer esp_hw_support
                  ble_ota app_update esp_system esp_partition app_bridge tinyrt_port tinyrt_wamr pthread esp_driver_usb_serial_jtag vfs
                  esp_app_format mbedtls)

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
 idf_build_get_property(TINYRT_PYTHON PYTHON)
 set(DEVICE_VERSIONS_GENERATOR "${CMAKE_CURRENT_LIST_DIR}/../../tools/codegen/generate_device_versions.py")
 set(DEVICE_FIRMWARE_VERSION "${CMAKE_CURRENT_LIST_DIR}/../../VERSION")
 set(DEVICE_TINYRT_VERSION "${TINYRT_ROOT}/VERSION")
 set(DEVICE_SDK_VERSION "${CMAKE_CURRENT_LIST_DIR}/../../tinyrt-sdk/VERSION")
 set(DEVICE_LVGL_VERSION "${CMAKE_CURRENT_LIST_DIR}/../../managed_components/lvgl__lvgl/lv_version.h")
 foreach(DEVICE_VERSION_INPUT DEVICE_VERSIONS_GENERATOR DEVICE_FIRMWARE_VERSION DEVICE_TINYRT_VERSION DEVICE_SDK_VERSION DEVICE_LVGL_VERSION)
  get_filename_component(${DEVICE_VERSION_INPUT} "${${DEVICE_VERSION_INPUT}}" ABSOLUTE)
 endforeach()
 execute_process(COMMAND "${TINYRT_PYTHON}" "${DEVICE_VERSIONS_GENERATOR}"
     --firmware "${DEVICE_FIRMWARE_VERSION}" --tinyrt "${DEVICE_TINYRT_VERSION}"
     --sdk "${DEVICE_SDK_VERSION}" --lvgl "${DEVICE_LVGL_VERSION}"
     --output "${CMAKE_CURRENT_BINARY_DIR}/device_versions.h"
     RESULT_VARIABLE DEVICE_VERSIONS_RESULT ERROR_VARIABLE DEVICE_VERSIONS_ERROR)
 if(NOT DEVICE_VERSIONS_RESULT EQUAL 0)
  message(FATAL_ERROR "Device version generation failed: ${DEVICE_VERSIONS_ERROR}")
 endif()
 set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
     "${DEVICE_VERSIONS_GENERATOR}" "${DEVICE_FIRMWARE_VERSION}" "${DEVICE_TINYRT_VERSION}"
     "${DEVICE_SDK_VERSION}" "${DEVICE_LVGL_VERSION}")
 target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
 # One immutable firmware profile must match the SDK's pinned compiler.
 set(TINYRT_PROFILE_GENERATOR "${CMAKE_CURRENT_LIST_DIR}/../../tools/codegen/generate_tinyrt_profile.py")
 set(TINYRT_PROFILE_ARGS --output "${CMAKE_CURRENT_BINARY_DIR}/tinyrt_aot_profile.h"
     --dependency-list "${CMAKE_CURRENT_BINARY_DIR}/tinyrt_profile_inputs.txt")
 if(CONFIG_TINYRT_AOT)
  list(APPEND TINYRT_PROFILE_ARGS --enable-aot
       --pin "${CMAKE_CURRENT_LIST_DIR}/../../tinyrt-sdk/tools/toolchains/esp32s31.json"
       --source-lock "${TINYRT_ROOT}/tools/toolchain/source-lock-esp32s31.json"
       --target-arch "riscv32" --target-cpu "generic-rv32")
  foreach(TINYRT_PATCH 0001-exec-env-cancellation.patch 0002-aot-dbus-writes.patch 0003-aot-mapping-budget.patch 0004-esp-idf-native-stack.patch)
   list(APPEND TINYRT_PROFILE_ARGS --runtime-patch "${TINYRT_ROOT}/patches/wamr/${TINYRT_PATCH}")
  endforeach()
 endif()
 execute_process(COMMAND "${TINYRT_PYTHON}" "${TINYRT_PROFILE_GENERATOR}" ${TINYRT_PROFILE_ARGS}
     RESULT_VARIABLE TINYRT_PROFILE_RESULT OUTPUT_VARIABLE TINYRT_PROFILE_LOG ERROR_VARIABLE TINYRT_PROFILE_ERROR)
 if(NOT TINYRT_PROFILE_RESULT EQUAL 0)
  message(FATAL_ERROR "${TINYRT_PROFILE_ERROR}")
 endif()
 file(STRINGS "${CMAKE_CURRENT_BINARY_DIR}/tinyrt_profile_inputs.txt" TINYRT_PROFILE_INPUTS)
 set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${TINYRT_PROFILE_GENERATOR}" ${TINYRT_PROFILE_INPUTS})
 message(STATUS "${TINYRT_PROFILE_LOG}")
endif()
