# svc 保存业务状态，不依赖 LVGL；定时器使用 esp_timer。
# 公共头使用 asset_kind_t，因此 asset_store 为公开依赖。
# BSP、NVS、BLE 和升级接口仅供实现使用，放在 PRIV_REQUIRES。
# app_bridge 用于广播设置和素材变化，不依赖 svc，依赖方向无环。
idf_component_register(
    SRCS "svc_settings.c" "svc_power.c" "svc_time.c" "svc_ota.c" "svc_assets.c" "svc_apps.c" "svc_apps_init.c" "svc_apps_state.c" "svc_apps_session.c" "svc_apps_mgmt.c" "svc_apps_cover.c" "svc_apps_transport.c" "svc_apps_receive.c" "svc_apps_test.c" "svc_apps_recovery.c"
         "svc_apps_audio.c" "svc_apps_runtime_profile.c" "svc_apps_wire.c"
         "svc_transfer.c" "svc_ota_usb.c" "svc_ota_wire.c" "svc_device_info.c" "svc_power_mode.c" "svc_accessory.c"
    INCLUDE_DIRS "include"
    # "." 是给 svc_assets_internal.h 的：sink 只在 svc 内部从 svc_assets 传到
    # svc_ota，不进公开的 include/。
    PRIV_INCLUDE_DIRS "."
    REQUIRES asset_store tinyrt_core
    # acc_proto 只给 svc_accessory 用；它不得依赖 svc_transfer、OTA、设置与管理协议。
    PRIV_REQUIRES acc_proto bsp_eebadge nvs_flash esp_timer esp_hw_support
                  ble_ota app_update esp_system esp_partition app_bridge tinyrt_port pthread esp_driver_usb_serial_jtag vfs
                  esp_app_format)

# Explicit application signing authority. No development trust is implicit.
set(TINYRT_TRUSTED_PUBLIC_KEY "" CACHE FILEPATH "65-byte SEC1 application signing public key")
set(TINYRT_TRUSTED_KEY_ID "1" CACHE STRING "Application signing key identifier")
set(TINYRT_TRUSTED_APP_PREFIX "" CACHE STRING "Allowed app ID or trailing-dot namespace (empty: central publisher)")
set(TINYRT_COMMUNITY_TRUST_DIR "${CMAKE_CURRENT_LIST_DIR}/../../config/community")
set(TINYRT_DEFAULT_TRUST_MANIFEST "")
if(CONFIG_IDF_TARGET_ESP32S31)
 set(TINYRT_DEFAULT_TRUST_MANIFEST "${TINYRT_COMMUNITY_TRUST_DIR}/trust.json")
endif()
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
 set(TINYRT_TRUST_MANIFEST "${TINYRT_DEFAULT_TRUST_MANIFEST}" CACHE FILEPATH "JSON public-key authorities and app scopes")
endif()
option(TINYRT_ALLOW_DEVELOPMENT_KEY "Explicitly trust the public demonstration signing key (test devices only)" OFF)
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
 set(TINYRT_TRUST_HEADER "${CMAKE_CURRENT_BINARY_DIR}/tinyrt_trust.h")
 set(TINYRT_TRUST_GENERATOR "${CMAKE_CURRENT_LIST_DIR}/../../tools/codegen/generate_tinyrt_trust.py")
 set(TINYRT_TRUST_ARGS --output "${TINYRT_TRUST_HEADER}"
     --dependency-list "${CMAKE_CURRENT_BINARY_DIR}/tinyrt_trust_inputs.txt")
 if(TINYRT_TRUST_MANIFEST AND TINYRT_TRUSTED_PUBLIC_KEY)
  message(FATAL_ERROR "Choose TINYRT_TRUST_MANIFEST or TINYRT_TRUSTED_PUBLIC_KEY, not both")
 elseif(TINYRT_TRUST_MANIFEST)
  list(APPEND TINYRT_TRUST_ARGS --manifest "${TINYRT_TRUST_MANIFEST}")
 elseif(TINYRT_TRUSTED_PUBLIC_KEY)
  list(APPEND TINYRT_TRUST_ARGS --public-key "${TINYRT_TRUSTED_PUBLIC_KEY}"
       --key-id "${TINYRT_TRUSTED_KEY_ID}" "--app-prefix=${TINYRT_TRUSTED_APP_PREFIX}")
 endif()
 if(TINYRT_ALLOW_DEVELOPMENT_KEY)
  list(APPEND TINYRT_TRUST_ARGS --allow-development-key)
  message(WARNING "TinyRT public development-key opt-in enabled; test devices only")
 endif()
 if(CONFIG_IDF_TARGET_ESP32S31)
  list(APPEND TINYRT_TRUST_ARGS --require-community-public-key "${TINYRT_COMMUNITY_TRUST_DIR}/community-app-signing.sec1")
 endif()
 idf_build_get_property(TINYRT_PYTHON PYTHON)
 execute_process(COMMAND "${TINYRT_PYTHON}" "${TINYRT_TRUST_GENERATOR}" ${TINYRT_TRUST_ARGS}
     RESULT_VARIABLE TINYRT_TRUST_RESULT OUTPUT_VARIABLE TINYRT_TRUST_LOG ERROR_VARIABLE TINYRT_TRUST_ERROR)
 if(NOT TINYRT_TRUST_RESULT EQUAL 0)
  message(FATAL_ERROR "${TINYRT_TRUST_ERROR}")
 endif()
 file(STRINGS "${CMAKE_CURRENT_BINARY_DIR}/tinyrt_trust_inputs.txt" TINYRT_TRUST_INPUTS)
 set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${TINYRT_TRUST_GENERATOR}" ${TINYRT_TRUST_INPUTS})
 message(STATUS "${TINYRT_TRUST_LOG}")
 target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
 # One immutable firmware profile must match the trusted compilation pipeline.
 set(TINYRT_AOT_PROVENANCE "" CACHE FILEPATH "Self-built compiler provenance JSON")
 set(TINYRT_AOT_RELEASE_PROFILE "" CACHE FILEPATH "Approved AOT release profile JSON")
 set(TINYRT_PROFILE_GENERATOR "${CMAKE_CURRENT_LIST_DIR}/../../tools/codegen/generate_tinyrt_profile.py")
 set(TINYRT_PROFILE_ARGS --output "${CMAKE_CURRENT_BINARY_DIR}/tinyrt_aot_profile.h"
     --dependency-list "${CMAKE_CURRENT_BINARY_DIR}/tinyrt_profile_inputs.txt")
 if(CONFIG_TINYRT_AOT)
  if(NOT TINYRT_AOT_PROVENANCE OR NOT TINYRT_AOT_RELEASE_PROFILE)
   message(FATAL_ERROR "AOT requires explicit compiler provenance and approved release profile")
  endif()
  if(CONFIG_IDF_TARGET_ESP32S31)
   set(TINYRT_SOURCE_LOCK "${TINYRT_ROOT}/tools/toolchain/source-lock-esp32s31.json")
   set(TINYRT_TARGET_ARCH riscv32)
   set(TINYRT_TARGET_CPU generic-rv32)
  else()
   set(TINYRT_SOURCE_LOCK "${TINYRT_ROOT}/tools/toolchain/source-lock.json")
   set(TINYRT_TARGET_ARCH xtensa)
   set(TINYRT_TARGET_CPU esp32s3)
  endif()
  list(APPEND TINYRT_PROFILE_ARGS --enable-aot
       --source-lock "${TINYRT_SOURCE_LOCK}"
       --provenance "${TINYRT_AOT_PROVENANCE}"
       --release-profile "${TINYRT_AOT_RELEASE_PROFILE}"
       --target-arch "${TINYRT_TARGET_ARCH}" --target-cpu "${TINYRT_TARGET_CPU}")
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
