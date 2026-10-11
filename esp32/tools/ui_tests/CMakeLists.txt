cmake_minimum_required(VERSION 3.20)
project(eebadge_ui_tests C CXX)
set(CMAKE_C_STANDARD 11)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_LIST_DIR}/lv_conf.h" CACHE PATH "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
set(EEBADGE_LVGL_SOURCE_DIR "${REPO}/managed_components/lvgl__lvgl" CACHE PATH "Existing LVGL source checkout")
add_subdirectory("${EEBADGE_LVGL_SOURCE_DIR}" lvgl)
set(UI "${REPO}/components/ui")
add_executable(startup_anim_tests test_startup_anim.c ${UI}/common/lv_lib_animation.c)
target_include_directories(startup_anim_tests PRIVATE ${UI}/common)
target_link_libraries(startup_anim_tests PRIVATE lvgl)
if(MSVC)
    target_compile_options(startup_anim_tests PRIVATE /utf-8)
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(SIMULATOR_COVER "${CMAKE_CURRENT_BINARY_DIR}/generated/simulator_flappy_cover.h")
add_custom_command(OUTPUT "${SIMULATOR_COVER}"
    COMMAND "${Python3_EXECUTABLE}" "${REPO}/tools/codegen/generate_simulator_cover.py"
        "${REPO}/tinyrt-sdk/examples/flappy/cover.png" "${SIMULATOR_COVER}"
    DEPENDS "${REPO}/tools/codegen/generate_simulator_cover.py"
        "${REPO}/tinyrt-sdk/examples/flappy/cover.png"
    VERBATIM)
add_executable(ui_tests
    "${SIMULATOR_COVER}"
    test_ui.c
    test_font_pixels.c
    test_ui_events.c
    test_ui_apps.c
    ${UI}/pages/apps/ui_app_present.c
    test_ui_hall_carousel.c
    test_ui_hall_simple.c
    test_ui_mobile_dialog.c
    test_system_pages.c
    home_service_stubs.c
    ${REPO}/tinyrt/runtime/gfx/tinyrt_gfx.c
    ${UI}/pages/system/ui_page_shutdown.c
    ${UI}/pages/system/ui_page_charge.c
    ${UI}/fonts/ui_font_iconfont128.c
    ${UI}/pages/home/ui_page_home.c
    ${UI}/pages/home/ui_page_home_panel.c
    ${UI}/common/lv_lib_pm.c
    ${UI}/common/lv_lib_animation.c
    ${UI}/common/lv_lib_sheet.c
    ${UI}/common/ui_modal.c
    ${UI}/common/ui_helpers.c
    ${UI}/common/ui_apps_mobile_dialog.c
    ${UI}/ui_input.c
    ${UI}/common/ui_language.c
    ${UI}/common/lv_i18n.c
    ${UI}/fonts/ui_fonts.c
    ${UI}/fonts/font_cjk_18.c
    ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_28.c
    ${UI}/fonts/ui_font_settings28.c
    ${UI}/fonts/ui_font_settings48.c
    ${UI}/fonts/ui_font_settings60.c
    ${UI}/fonts/font_cjk_36.c
    ${UI}/fonts/font_cjk_48.c
    ${UI}/fonts/ui_font_iconfont96.c
    ${UI}/fonts/ui_font_iconfont32.c
    ${UI}/fonts/ui_font_iconfont36.c
    ${UI}/fonts/ui_font_iconfont48.c
    ${UI}/fonts/ui_font_volume48.c
    ${UI}/fonts/ui_font_iconfont60.c
    ${UI}/pages/menu/ui_menu_model.c
    ${UI}/pages/menu/ui_menu_host.c
    ${UI}/pages/menu/ui_menu_root.c
    ${UI}/pages/menu/views/ui_menu_views.c
    ${UI}/pages/menu/views/ui_menu_apps.c
    ${UI}/pages/apps/ui_page_apps.c
    ${UI}/fonts/ui_font_pairing64.c
    ${UI}/pages/apps/ui_page_app_install.c
    ${UI}/pages/apps/ui_app_draw.c
    ${UI}/pages/menu/views/ui_menu_settings.c
    ${UI}/pages/menu/views/ui_menu_transfer.c)
target_include_directories(ui_tests PRIVATE shims "${CMAKE_CURRENT_BINARY_DIR}/generated"
    ${UI} ${UI}/include ${UI}/common ${UI}/fonts ${UI}/pages ${REPO}/tinyrt/runtime/include
    ${REPO}/components/svc/include ${REPO}/components/asset_store/include
    ${REPO}/components/bsp_eebadge/include)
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
set_property(SOURCE test_ui_events.c APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_CURRENT_BINARY_DIR}/ui_events_under_test.h")
target_include_directories(ui_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
option(EEBADGE_HALL_SIMPLE "Test simple image hall" OFF)
if(EEBADGE_HALL_SIMPLE)
    target_compile_definitions(ui_tests PRIVATE CONFIG_TINYRT_HALL_SIMPLE=1)
else()
    target_compile_definitions(ui_tests PRIVATE CONFIG_TINYRT_HALL_SIMPLE=0)
endif()
set_property(SOURCE ${UI}/pages/menu/views/ui_menu_apps.c APPEND PROPERTY OBJECT_DEPENDS "${UI}/pages/menu/views/ui_menu_apps_simple.h")
target_link_libraries(ui_tests PRIVATE lvgl)

add_executable(app_draw_tests test_app_draw.c ${UI}/pages/apps/ui_app_draw.c
    ${UI}/fonts/ui_fonts.c ${UI}/fonts/font_cjk_18.c ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_28.c ${UI}/fonts/font_cjk_36.c ${UI}/fonts/font_cjk_48.c)
target_include_directories(app_draw_tests PRIVATE ${UI}/pages ${UI}/fonts
    ${REPO}/tinyrt/runtime/include)
target_link_libraries(app_draw_tests PRIVATE lvgl)

add_executable(app_present_tests test_ui_app_present.c ${UI}/pages/apps/ui_app_present.c
    ${UI}/pages/apps/ui_app_draw.c ${REPO}/tinyrt/runtime/gfx/tinyrt_gfx.c
    ${UI}/fonts/ui_fonts.c ${UI}/fonts/font_cjk_18.c ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_28.c ${UI}/fonts/font_cjk_36.c ${UI}/fonts/font_cjk_48.c)
target_compile_definitions(app_present_tests PRIVATE UI_APP_PRESENT_TEST=1)
target_include_directories(app_present_tests PRIVATE shims ${UI}/pages ${UI}/fonts
    ${REPO}/tinyrt/runtime/include ${REPO}/components/bsp_eebadge/include)
target_link_libraries(app_present_tests PRIVATE lvgl)
add_executable(app_present_fallback_tests test_ui_app_present_fallback.c ${UI}/pages/apps/ui_app_present.c)
target_include_directories(app_present_fallback_tests PRIVATE shims ${UI}/pages
    ${REPO}/tinyrt/runtime/include ${REPO}/components/bsp_eebadge/include)
target_link_libraries(app_present_fallback_tests PRIVATE lvgl)
set(BSP_DIRECT_TEST_HEADER "${CMAKE_CURRENT_BINARY_DIR}/bsp_direct_under_test.h")
add_custom_command(OUTPUT "${BSP_DIRECT_TEST_HEADER}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/extract_bsp_direct.py"
        "${REPO}/components/bsp_eebadge/bsp_display.c" "${BSP_DIRECT_TEST_HEADER}"
    DEPENDS "${REPO}/components/bsp_eebadge/bsp_display.c" extract_bsp_direct.py)
add_executable(bsp_direct_tests test_bsp_direct_buffers.c "${BSP_DIRECT_TEST_HEADER}")
target_include_directories(bsp_direct_tests PRIVATE shims "${CMAKE_CURRENT_BINARY_DIR}"
    ${REPO}/components/bsp_eebadge/include)
target_link_libraries(bsp_direct_tests PRIVATE lvgl)
if(MSVC)
    target_compile_options(bsp_direct_tests PRIVATE /utf-8 /W3 /UNDEBUG /experimental:c11atomics)
endif()
if(MSVC)
    target_compile_options(app_present_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    target_compile_options(app_present_fallback_tests PRIVATE /utf-8 /W3 /UNDEBUG)
endif()

# 独立冻结的原渲染器提供像素基准；测试包装仍执行真实 LVGL 绘制。
add_executable(draw_prefix_tests test_draw_prefix.c fixtures/ui_app_draw_reference.c
    ${UI}/fonts/ui_fonts.c ${UI}/fonts/font_cjk_18.c ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_28.c ${UI}/fonts/font_cjk_36.c ${UI}/fonts/font_cjk_48.c)
set_property(SOURCE test_draw_prefix.c APPEND PROPERTY
    OBJECT_DEPENDS "${UI}/pages/apps/ui_app_draw.c")
target_include_directories(draw_prefix_tests PRIVATE ${UI}/pages ${UI}/fonts
    ${REPO}/tinyrt/runtime/include)
target_link_libraries(draw_prefix_tests PRIVATE lvgl)
foreach(NATIVE_DRAW_TARGET IN ITEMS app_draw_tests draw_prefix_tests)
    target_include_directories(${NATIVE_DRAW_TARGET} PRIVATE shims)
    target_sources(${NATIVE_DRAW_TARGET} PRIVATE native_draw_test_stubs.c
        ${REPO}/tinyrt/runtime/gfx/tinyrt_gfx.c)
endforeach()

add_executable(power_service_tests test_power_service.c ${REPO}/components/svc/svc_power.c)
add_executable(low_power_tests test_low_power.c ${REPO}/components/svc/svc_power_mode.c)
target_include_directories(low_power_tests PRIVATE ${REPO}/components/app_bridge/include shims
    ${REPO}/components/svc/include ${REPO}/components/bsp_eebadge/include
    )
if(MSVC)
    target_compile_options(low_power_tests PRIVATE /utf-8 /W4 /WX /experimental:c11atomics)
endif()
target_include_directories(power_service_tests PRIVATE shims
    ${REPO}/components/svc/include ${REPO}/components/bsp_eebadge/include)

add_executable(asset_picker_tests test_asset_picker.c
    ${UI}/fonts/ui_font_settings60.c
    ${UI}/pages/gif/ui_page_gif.c ${UI}/common/lv_lib_pm.c
    ${UI}/common/ui_asset_picker.c ${UI}/common/ui_modal.c ${UI}/common/ui_helpers.c
    ${UI}/common/lv_i18n.c ${UI}/fonts/ui_fonts.c
    ${UI}/fonts/font_cjk_18.c ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_28.c
    ${UI}/fonts/font_cjk_36.c ${UI}/fonts/font_cjk_48.c)
target_include_directories(asset_picker_tests PRIVATE shims
    ${UI}/common ${UI}/fonts ${UI}/pages
    ${REPO}/components/svc/include ${REPO}/components/asset_store/include
    ${REPO}/components/gif_player/include)
target_link_libraries(asset_picker_tests PRIVATE lvgl)

# 新词条会改变枚举编号；即使 MSVC 的头依赖扫描为空，也要同步重编翻译使用方。
foreach(UI_TEST_TARGET IN ITEMS ui_tests asset_picker_tests)
    get_target_property(UI_TEST_SOURCES ${UI_TEST_TARGET} SOURCES)
    set_property(SOURCE ${UI_TEST_SOURCES} APPEND PROPERTY
        OBJECT_DEPENDS "${UI}/common/lv_i18n.h")
endforeach()

# MSVC 的本机头扫描可能为空；帧布局变化时生产绘制器与服务替身必须同批重编。
foreach(APP_UI_TARGET IN ITEMS ui_tests app_draw_tests draw_prefix_tests)
    get_target_property(APP_UI_SOURCES ${APP_UI_TARGET} SOURCES)
    set_property(SOURCE ${APP_UI_SOURCES} APPEND PROPERTY OBJECT_DEPENDS
        "${REPO}/tinyrt/runtime/include/tinyrt_runtime.h"
        "${REPO}/tinyrt/runtime/include/tinyrt_package.h"
        "${REPO}/tinyrt/runtime/include/tinyrt_store.h"
        "${REPO}/components/app_bridge/include/app_frame.h"
        "${REPO}/components/svc/include/svc_apps.h")
endforeach()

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

# 抽取生产 host/start/stop 执行失败与关闭时序测试；不编入射频驱动。
set(BLE_SOURCE "${REPO}/components/ble_ota/ble_ota.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BLE_SOURCE}")
file(READ "${BLE_SOURCE}" BLE_CODE)
string(FIND "${BLE_CODE}" "static struct ble_npl_event s_host_stop_event;" STOP_BEGIN)
string(FIND "${BLE_CODE}" "esp_err_t ble_ota_pairing_recover(uint32_t" STOP_END)
if(STOP_BEGIN LESS 0 OR STOP_END LESS STOP_BEGIN)
    message(FATAL_ERROR "Cannot locate production ble_ota_stop for host test")
endif()
math(EXPR STOP_LENGTH "${STOP_END} - ${STOP_BEGIN}")
string(SUBSTRING "${BLE_CODE}" ${STOP_BEGIN} ${STOP_LENGTH} STOP_CODE)
# Compile the actual service retry gate with the transport lifecycle.
string(FIND "${BLE_CODE}" "bool ble_ota_is_enabled(void)" ENABLED_BEGIN)
string(FIND "${BLE_CODE}" "bool ble_ota_is_connected(void)" ENABLED_END)
math(EXPR ENABLED_LENGTH "${ENABLED_END} - ${ENABLED_BEGIN}")
string(SUBSTRING "${BLE_CODE}" ${ENABLED_BEGIN} ${ENABLED_LENGTH} ENABLED_CODE)
get_filename_component(BLE_COMPONENT_DIR "${BLE_SOURCE}" DIRECTORY)
set(OTA_SOURCE "${BLE_COMPONENT_DIR}/../svc/svc_ota.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${OTA_SOURCE}")
file(READ "${OTA_SOURCE}" OTA_CODE)
string(FIND "${OTA_CODE}" "esp_err_t svc_ota_disable(void)" DISABLE_BEGIN)
string(FIND "${OTA_CODE}" "esp_err_t svc_ota_status_get(" DISABLE_END)
math(EXPR DISABLE_LENGTH "${DISABLE_END} - ${DISABLE_BEGIN}")
string(SUBSTRING "${OTA_CODE}" ${DISABLE_BEGIN} ${DISABLE_LENGTH} DISABLE_CODE)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ble_stop_under_test.h" "${STOP_CODE}\n${ENABLED_CODE}\n${DISABLE_CODE}")
add_executable(ble_stop_tests test_ble_stop.c)
find_package(Threads REQUIRED)
target_link_libraries(ble_stop_tests PRIVATE Threads::Threads)
set_source_files_properties(test_ble_stop.c PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/ble_stop_under_test.h")
target_include_directories(ble_stop_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
string(FIND "${BLE_CODE}" "static void management_disconnect(void)" MGMT_BEGIN)
string(FIND "${BLE_CODE}" "static void xfer_abort(void)" MGMT_END)
if(MGMT_BEGIN LESS 0 OR MGMT_END LESS MGMT_BEGIN)
    message(FATAL_ERROR "Cannot locate production management transport for host test")
endif()
math(EXPR MGMT_LENGTH "${MGMT_END} - ${MGMT_BEGIN}")
string(SUBSTRING "${BLE_CODE}" ${MGMT_BEGIN} ${MGMT_LENGTH} MGMT_CODE)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ble_management_under_test.h" "${MGMT_CODE}")
add_executable(ble_management_tests test_ble_management.c "${REPO}/tinyrt/protocol/tinyrt_transport.c")
set_source_files_properties(test_ble_management.c PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/ble_management_under_test.h")
target_include_directories(ble_management_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}"
    "${REPO}/tinyrt/protocol")
# 完整编译生产 settings 的函数体，仅在测试中替换平台头/外部 API。
set(SETTINGS_SOURCE "${REPO}/components/svc/svc_settings.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SETTINGS_SOURCE}")
file(READ "${SETTINGS_SOURCE}" SETTINGS_CODE)
string(REGEX REPLACE "#include[^\n]*\n" "" SETTINGS_CODE "${SETTINGS_CODE}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/settings_under_test.h" "${SETTINGS_CODE}")
add_executable(settings_tests test_settings.c)
set_source_files_properties(test_settings.c PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/settings_under_test.h")
target_include_directories(settings_tests PRIVATE shims "${CMAKE_CURRENT_BINARY_DIR}" "${REPO}/components/svc/include")

# 编译整个生产 OTA 所有者；仅替换平台边界，覆盖通道和写入并发。
string(REGEX REPLACE "#include[^\n]*\n" "" OTA_SERVICE_CODE "${OTA_CODE}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ota_under_test.h" "${OTA_SERVICE_CODE}")
add_executable(ota_session_tests test_ota_session.c)
set_source_files_properties(test_ota_session.c PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/ota_under_test.h")
target_include_directories(ota_session_tests PRIVATE shims "${CMAKE_CURRENT_BINARY_DIR}"
    "${REPO}/components/svc/include" "${REPO}/components/svc"
    "${REPO}/components/ble_ota/include")
target_link_libraries(ota_session_tests PRIVATE Threads::Threads)
set(OTA_WIRE_SOURCE "${REPO}/components/svc/svc_ota_wire.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${OTA_WIRE_SOURCE}")
file(READ "${OTA_WIRE_SOURCE}" OTA_WIRE_CODE)
string(REGEX REPLACE "#include[^\n]*\n" "" OTA_WIRE_CODE "${OTA_WIRE_CODE}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ota_wire_under_test.h" "${OTA_WIRE_CODE}")
add_executable(ota_wire_tests test_ota_wire.c)
set_source_files_properties(test_ota_wire.c PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/ota_wire_under_test.h")
target_include_directories(ota_wire_tests PRIVATE shims "${CMAKE_CURRENT_BINARY_DIR}"
    "${REPO}/components/svc/include" "${REPO}/components/svc")
# Compile the complete production version service with isolated platform shims.
add_executable(device_info_tests test_device_info.c "${REPO}/components/svc/svc_device_info.c")
target_include_directories(device_info_tests PRIVATE device_info_shims "${REPO}/components/svc/include")
if(MSVC)
    target_compile_options(device_info_tests PRIVATE /utf-8 /W4 /WX /wd4996 /UNDEBUG)
    target_compile_options(app_draw_tests PRIVATE /utf-8 /W4 /WX /wd4996)
    target_compile_options(draw_prefix_tests PRIVATE /utf-8 /W4 /WX /wd4996)
    target_compile_options(power_service_tests PRIVATE /utf-8 /W3)
    target_compile_options(asset_picker_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    target_compile_options(assets_service_tests PRIVATE /utf-8 /W3)
    target_compile_options(settings_tests PRIVATE /utf-8 /W3)
    target_compile_options(ota_session_tests PRIVATE /utf-8 /W3 /experimental:c11atomics)
    target_compile_options(ota_wire_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    target_compile_options(ui_tests PRIVATE /utf-8 /W3 /UNDEBUG)
    target_compile_options(lvgl PRIVATE /utf-8)
    target_compile_options(ble_stop_tests PRIVATE /utf-8 /W3)
    target_compile_options(ble_management_tests PRIVATE /utf-8 /W3)
endif()
