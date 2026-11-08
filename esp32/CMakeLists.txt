# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

set(EEBADGE_VERSION_FILE "${CMAKE_CURRENT_LIST_DIR}/VERSION")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${EEBADGE_VERSION_FILE}")
file(READ "${EEBADGE_VERSION_FILE}" PROJECT_VER)
string(STRIP "${PROJECT_VER}" PROJECT_VER)
string(LENGTH "${PROJECT_VER}" EEBADGE_VERSION_LENGTH)
if(NOT PROJECT_VER MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+" OR EEBADGE_VERSION_LENGTH GREATER 31)
    message(FATAL_ERROR "VERSION must contain one semantic version (maximum 31 ASCII bytes)")
endif()

# 开发配置：叠加 sdkconfig.dev（打开 EEDB 调试桥），版本号带 -dev。发布构建永远不设它。
option(EEBADGE_DEV "Development profile with the EEDB USB debug bridge (never ship)" OFF)
if(EEBADGE_DEV)
    set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.dev")
    string(APPEND PROJECT_VER "-dev")
else()
    list(APPEND SDKCONFIG_DEFAULTS "sdkconfig.defaults" "sdkconfig.release")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

add_compile_options(-Wno-format -Wno-error=attributes)
project(eebadge)
if(CONFIG_EEBADGE_EEDB AND NOT EEBADGE_DEV)
    message(FATAL_ERROR "CONFIG_EEBADGE_EEDB is development-only: configure a separate build directory with -DEEBADGE_DEV=ON")
endif()
option(EEBADGE_LVGL_O2 "Evaluate LVGL speed optimization independently of global optimization" OFF)
if(EEBADGE_LVGL_O2)
    idf_component_get_property(_eebadge_lvgl_lib lvgl__lvgl COMPONENT_LIB)
    target_compile_options(${_eebadge_lvgl_lib} PRIVATE -O2)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/cmake/tinyrt_idf61_compat.cmake")
idf_component_get_property(_tinyrt_core_lib tinyrt_core COMPONENT_LIB)
target_compile_definitions(${_tinyrt_core_lib} PUBLIC TINYRT_STORE_SIZE=${CONFIG_EEBADGE_PACKAGE_BYTES})
# 运行时按同一包上限检查 section，须与包库大小一致。
idf_component_get_property(_tinyrt_wamr_lib tinyrt_wamr COMPONENT_LIB)
target_compile_definitions(${_tinyrt_wamr_lib} PRIVATE TINYRT_STORE_SIZE=${CONFIG_EEBADGE_PACKAGE_BYTES})
