cmake_minimum_required(VERSION 3.20)
project(eebadge_ui_tests C CXX)
set(CMAKE_C_STANDARD 11)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_LIST_DIR}/lv_conf.h" CACHE PATH "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
add_subdirectory("${REPO}/managed_components/lvgl__lvgl" lvgl)
set(UI "${REPO}/components/ui")
add_executable(ui_tests
    test_ui.c
    test_menu_features.c
    test_font_pixels.c
    test_ui_events.c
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
    ${UI}/pages/menu/views/ui_menu_views.c
    ${UI}/pages/menu/views/ui_menu_pomodoro.c
    ${UI}/pages/menu/views/ui_menu_codex_usage.c
    ${UI}/pages/menu/views/ui_menu_weather.c
    ${UI}/pages/menu/views/weather_art/weather_art.c
    ${REPO}/components/svc/svc_pomodoro.c
    ${REPO}/components/svc/svc_weather.c
    ${REPO}/components/svc/svc_codex_usage.c
    ${UI}/pages/menu/views/ui_menu_transfer.c)
target_include_directories(ui_tests PRIVATE shims
    ${UI} ${UI}/common ${UI}/fonts ${UI}/pages
    ${REPO}/components/svc/include ${REPO}/components/asset_store/include)
set(UI_EVENTS_SOURCE "${UI}/ui.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${UI_EVENTS_SOURCE}")
file(READ "${UI_EVENTS_SOURCE}" UI_EVENTS_CODE)
string(FIND "${UI_EVENTS_CODE}" "static const char *TAG" UI_EVENTS_BEGIN)
string(FIND "${UI_EVENTS_CODE}" "void ui_init(void)" UI_EVENTS_END)
if(UI_EVENTS_BEGIN LESS 0 OR UI_EVENTS_END LESS UI_EVENTS_BEGIN)
    message(FATAL_ERROR "Cannot locate production UI event/idle handlers")
endif()
math(EXPR UI_EVENTS_LENGTH "${UI_EVENTS_END} - ${UI_EVENTS_BEGIN}")
string(SUBSTRING "${UI_EVENTS_CODE}" ${UI_EVENTS_BEGIN} ${UI_EVENTS_LENGTH} UI_EVENTS_BODY)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ui_events_under_test.h" "${UI_EVENTS_BODY}")
target_include_directories(ui_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(ui_tests PRIVATE lvgl)

# 天气图片复用工程已经锁定的 zlib 解码，主机也编译同一份实现。
set(ZLIB "${REPO}/managed_components/espressif__zlib/zlib")
add_library(weather_zlib STATIC ${ZLIB}/adler32.c ${ZLIB}/crc32.c
    ${ZLIB}/inflate.c ${ZLIB}/inffast.c ${ZLIB}/inftrees.c
    ${ZLIB}/uncompr.c ${ZLIB}/zutil.c)
target_include_directories(weather_zlib PUBLIC ${ZLIB})
target_link_libraries(ui_tests PRIVATE weather_zlib)

add_executable(menu_service_tests test_menu_services.c
    ${REPO}/components/svc/svc_pomodoro.c
    ${REPO}/components/svc/svc_weather.c
    ${REPO}/components/svc/svc_codex_usage.c)
target_include_directories(menu_service_tests PRIVATE shims ${REPO}/components/svc/include)

add_executable(asset_picker_tests test_asset_picker.c
    ${UI}/pages/gif/ui_page_gif.c ${UI}/common/lv_lib_pm.c
    ${UI}/common/ui_asset_picker.c ${UI}/common/ui_helpers.c
    ${UI}/common/lv_i18n.c ${UI}/fonts/ui_fonts.c
    ${UI}/fonts/font_cjk_18.c ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_36.c ${UI}/fonts/font_cjk_48.c)
target_include_directories(asset_picker_tests PRIVATE shims
    ${UI}/common ${UI}/fonts ${UI}/pages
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
    target_compile_options(menu_service_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    target_compile_options(asset_picker_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    target_compile_options(assets_service_tests PRIVATE /utf-8 /W3)
    target_compile_options(settings_tests PRIVATE /utf-8 /W3)
    target_compile_options(ui_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    target_compile_options(lvgl PRIVATE /utf-8)
    target_compile_options(ble_stop_tests PRIVATE /utf-8 /W3)
endif()
