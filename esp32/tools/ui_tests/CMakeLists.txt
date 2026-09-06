cmake_minimum_required(VERSION 3.20)
project(eebadge_ui_tests C CXX)
set(CMAKE_C_STANDARD 11)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_LIST_DIR}/lv_conf.h" CACHE PATH "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
add_subdirectory("${REPO}/managed_components/lvgl__lvgl" lvgl)
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory("${REPO}/managed_components/espressif__zlib/zlib" zlib)
set(UI "${REPO}/components/ui")
add_executable(ui_tests
    test_ui.c
    test_menu_apps.c
    test_subapp_navigation.c
    test_pomodoro_visual.c
    test_codex_visual.c
    test_weather_visual.c
    ${UI}/subapps/pomodoro/ui_menu_pomodoro.c
    ${UI}/subapps/codex_usage/ui_menu_codex_usage.c
    ${UI}/subapps/weather/ui_menu_weather.c
    ${UI}/subapps/weather/weather_art/weather_art.c
    ${UI}/subapps/fonts/ui_app_visual.c
    ${UI}/subapps/fonts/ui_app_font_16.c
    ${UI}/subapps/fonts/ui_app_font_18.c
    ${UI}/subapps/fonts/ui_app_font_20.c
    ${UI}/subapps/fonts/ui_app_font_28.c
    ${UI}/subapps/fonts/ui_app_font_38.c
    ${UI}/subapps/fonts/ui_app_font_58.c
    test_system_pages.c
    home_service_stubs.c
    ${UI}/pages/system/ui_page_shutdown.c
    ${UI}/pages/system/ui_page_charge.c
    ${UI}/fonts/ui_font_iconfont128.c
    ${UI}/pages/home/ui_page_home.c
    ${UI}/pages/home/ui_page_home_panel.c
    ${UI}/common/lv_lib_pm.c
    ${UI}/common/lv_lib_animation.c
    ${UI}/common/lv_lib_sheet.c
    ${UI}/common/ui_helpers.c
    ${UI}/ui_input.c
    ${UI}/common/ui_language.c
    ${UI}/common/lv_i18n.c
    ${UI}/fonts/ui_fonts.c
    ${UI}/fonts/font_cjk_18.c
    ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_36.c
    ${UI}/fonts/font_cjk_48.c
    ${UI}/fonts/ui_font_iconfont96.c
    ${UI}/fonts/ui_font_iconfont32.c
    ${UI}/fonts/ui_font_iconfont36.c
    ${UI}/fonts/ui_font_iconfont48.c
    ${UI}/pages/menu/ui_menu_model.c
    ${UI}/pages/menu/ui_menu_host.c
    ${UI}/pages/menu/ui_menu_root.c
    ${UI}/subapps/ui_subapps.c
    ${UI}/subapps/ui_subapp_icons.c
    ${UI}/pages/menu/views/ui_menu_views.c
    ${UI}/pages/menu/views/ui_menu_transfer.c)
target_include_directories(ui_tests PRIVATE shims
    ${REPO}/components/app_bridge/include
    ${UI} ${UI}/common ${UI}/fonts ${UI}/subapps/fonts ${UI}/pages
    ${REPO}/components/svc/include ${REPO}/components/asset_store/include)
target_link_libraries(ui_tests PRIVATE lvgl ZLIB::ZLIBSTATIC)

add_executable(asset_picker_tests test_asset_picker.c
    ${UI}/pages/gif/ui_page_gif.c ${UI}/common/lv_lib_pm.c
    ${UI}/common/ui_asset_picker.c ${UI}/common/ui_helpers.c
    ${UI}/common/lv_i18n.c ${UI}/fonts/ui_fonts.c
    ${UI}/fonts/font_cjk_18.c ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_36.c ${UI}/fonts/font_cjk_48.c)
target_include_directories(asset_picker_tests PRIVATE shims
    ${REPO}/components/app_bridge/include
    ${UI}/common ${UI}/fonts ${UI}/subapps/fonts ${UI}/pages
    ${REPO}/components/svc/include ${REPO}/components/asset_store/include
    ${REPO}/components/gif_player/include)
target_link_libraries(asset_picker_tests PRIVATE lvgl)

foreach(PAIR "svc/svc_assets.c|assets_under_test.h" "asset_store/asset_store.c|asset_store_under_test.h")
    string(REPLACE "|" ";" PARTS "${PAIR}")
    list(GET PARTS 0 SOURCE_PATH)
    list(GET PARTS 1 OUTPUT_NAME)
    set(SERVICE_SOURCE "${REPO}/components/${SOURCE_PATH}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SERVICE_SOURCE}")
    file(READ "${SERVICE_SOURCE}" SERVICE_CODE)
    string(REGEX REPLACE "#include[^\n]*\n" "" SERVICE_CODE "${SERVICE_CODE}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${OUTPUT_NAME}" "${SERVICE_CODE}")
endforeach()
add_executable(assets_service_tests test_assets_service.c)
target_include_directories(assets_service_tests PRIVATE shims "${CMAKE_CURRENT_BINARY_DIR}"
    "${REPO}/components/svc/include" "${REPO}/components/asset_store/include"
    "${REPO}/components/ble_ota/include")

# 只抽取生产 stop 函数执行确定性的关闭时序测试；不复制实现，也不编入射频驱动。
set(BLE_SOURCE "${REPO}/components/ble_ota/ble_ota.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BLE_SOURCE}")
file(READ "${BLE_SOURCE}" BLE_CODE)
string(FIND "${BLE_CODE}" "esp_err_t ble_ota_stop(void)" STOP_BEGIN)
string(FIND "${BLE_CODE}" "bool ble_ota_is_enabled(void)" STOP_END)
if(STOP_BEGIN LESS 0 OR STOP_END LESS STOP_BEGIN)
    message(FATAL_ERROR "Cannot locate production ble_ota_stop for host test")
endif()
math(EXPR STOP_LENGTH "${STOP_END} - ${STOP_BEGIN}")
string(SUBSTRING "${BLE_CODE}" ${STOP_BEGIN} ${STOP_LENGTH} STOP_CODE)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ble_stop_under_test.h" "${STOP_CODE}")
add_executable(ble_stop_tests test_ble_stop.c)
target_include_directories(ble_stop_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
# 完整编译生产 settings 的函数体，仅在测试中替换平台头/外部 API。
set(SETTINGS_SOURCE "${REPO}/components/svc/svc_settings.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SETTINGS_SOURCE}")
file(READ "${SETTINGS_SOURCE}" SETTINGS_CODE)
string(REGEX REPLACE "#include[^\n]*\n" "" SETTINGS_CODE "${SETTINGS_CODE}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/settings_under_test.h" "${SETTINGS_CODE}")
add_executable(settings_tests test_settings.c)
target_include_directories(settings_tests PRIVATE shims "${CMAKE_CURRENT_BINARY_DIR}" "${REPO}/components/svc/include")
if(MSVC)
    target_compile_options(asset_picker_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    target_compile_options(assets_service_tests PRIVATE /utf-8 /W3)
    target_compile_options(settings_tests PRIVATE /utf-8 /W3)
    target_compile_options(ui_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    target_compile_options(lvgl PRIVATE /utf-8)
    target_compile_options(ble_stop_tests PRIVATE /utf-8 /W3)
endif()
