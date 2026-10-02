cmake_minimum_required(VERSION 3.16)

get_filename_component(EEBADGE_ESP32_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(WAMR_SOURCE_DIR "${EEBADGE_ESP32_ROOT}/../tmp/app-runtime-spike/deps/wamr"
    CACHE PATH "Pinned upstream WAMR checkout")
set(SDKCONFIG "${CMAKE_CURRENT_LIST_DIR}/build/sdkconfig")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/build")
set(probe_paths "${CMAKE_CURRENT_LIST_DIR}/build/sdkconfig.defaults.paths")
file(WRITE "${probe_paths}"
    "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"${EEBADGE_ESP32_ROOT}/partitions/partitions_16mb.csv\"\n"
    "CONFIG_SECURE_BOOT_SIGNING_KEY=\"${EEBADGE_ESP32_ROOT}/secure_boot_signing_key.pem\"\n")
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${probe_paths}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(wasm_host_probe)

if(NOT CONFIG_IDF_TARGET_ESP32S3 OR NOT CONFIG_ESP_SYSTEM_MEMPROT
        OR NOT CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT)
    message(FATAL_ERROR "Probe requires ESP32-S3, MEMPROT and the existing app signing policy")
endif()
