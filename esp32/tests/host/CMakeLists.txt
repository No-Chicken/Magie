cmake_minimum_required(VERSION 3.20)
project(magie_host_tests C CXX)
enable_testing()
set(CMAKE_C_STANDARD 11)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(HOST_UI "${CMAKE_CURRENT_LIST_DIR}/ui")
set(LV_BUILD_CONF_PATH "${HOST_UI}/lv_conf.h" CACHE PATH "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
set(MAGIE_LVGL_SOURCE_DIR "${REPO}/managed_components/lvgl__lvgl" CACHE PATH "Existing LVGL source checkout")
add_subdirectory("${MAGIE_LVGL_SOURCE_DIR}" lvgl)
set(UI "${REPO}/components/ui")
set(HOST_UI "${CMAKE_CURRENT_LIST_DIR}/ui")
add_executable(startup_anim_tests ${HOST_UI}/test_startup_anim.c ${UI}/common/lv_lib_animation.c)
target_include_directories(startup_anim_tests PRIVATE ${UI}/common)
target_link_libraries(startup_anim_tests PRIVATE lvgl)
if(MSVC)
    target_compile_options(startup_anim_tests PRIVATE /utf-8)
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(SIMULATOR_COVER "${CMAKE_CURRENT_BINARY_DIR}/generated/simulator_fixtures.h")
add_custom_command(OUTPUT "${SIMULATOR_COVER}"
    COMMAND "${Python3_EXECUTABLE}" "${REPO}/tools/codegen/generate_simulator_cover.py"
        "${REPO}/tinyrt-sdk/examples/flappy/cover.png" "${REPO}/assets/demo/demopic1.png" "${SIMULATOR_COVER}"
    DEPENDS "${REPO}/tools/codegen/generate_simulator_cover.py"
        "${REPO}/tinyrt-sdk/examples/flappy/cover.png" "${REPO}/assets/demo/demopic1.png"
    VERBATIM)
add_executable(app_draw_tests ${HOST_UI}/test_app_draw.c ${UI}/pages/apps/ui_app_draw.c
    ${UI}/fonts/ui_fonts.c ${UI}/fonts/font_cjk_18.c ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_28.c ${UI}/fonts/font_cjk_36.c ${UI}/fonts/font_cjk_48.c)
target_include_directories(app_draw_tests PRIVATE ${UI}/pages ${UI}/fonts
    ${REPO}/tinyrt/runtime/include)
target_link_libraries(app_draw_tests PRIVATE lvgl)

add_executable(app_present_tests ${HOST_UI}/test_ui_app_present.c ${UI}/pages/apps/ui_app_present.c
    ${UI}/pages/apps/ui_app_draw.c ${REPO}/tinyrt/runtime/gfx/tinyrt_gfx.c
    ${UI}/fonts/ui_fonts.c ${UI}/fonts/font_cjk_18.c ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_28.c ${UI}/fonts/font_cjk_36.c ${UI}/fonts/font_cjk_48.c)
target_compile_definitions(app_present_tests PRIVATE UI_APP_PRESENT_TEST=1)
target_include_directories(app_present_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/fakes/include" ${UI}/pages ${UI}/fonts
    ${REPO}/tinyrt/runtime/include ${REPO}/components/bsp_magie/include)
target_link_libraries(app_present_tests PRIVATE lvgl)
add_executable(app_present_fallback_tests ${HOST_UI}/test_ui_app_present_fallback.c ${UI}/pages/apps/ui_app_present.c)
target_include_directories(app_present_fallback_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/fakes/include" ${UI}/pages
    ${REPO}/tinyrt/runtime/include ${REPO}/components/bsp_magie/include)
target_link_libraries(app_present_fallback_tests PRIVATE lvgl)
# 独立冻结的原渲染器提供像素基准；测试包装仍执行真实 LVGL 绘制。
add_executable(draw_prefix_tests ${HOST_UI}/test_draw_prefix.c ${HOST_UI}/fixtures/ui_app_draw_reference.c
    ${UI}/fonts/ui_fonts.c ${UI}/fonts/font_cjk_18.c ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_28.c ${UI}/fonts/font_cjk_36.c ${UI}/fonts/font_cjk_48.c)
set_property(SOURCE ${HOST_UI}/test_draw_prefix.c APPEND PROPERTY
    OBJECT_DEPENDS "${UI}/pages/apps/ui_app_draw.c")
target_include_directories(draw_prefix_tests PRIVATE ${UI}/pages ${UI}/fonts
    ${REPO}/tinyrt/runtime/include)
target_link_libraries(draw_prefix_tests PRIVATE lvgl)
foreach(NATIVE_DRAW_TARGET IN ITEMS app_draw_tests draw_prefix_tests)
    target_include_directories(${NATIVE_DRAW_TARGET} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/fakes/include")
    target_sources(${NATIVE_DRAW_TARGET} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/fakes/src/native_draw_test_stubs.c
        ${REPO}/tinyrt/runtime/gfx/tinyrt_gfx.c)
endforeach()

add_executable(power_service_tests ${HOST_UI}/test_power_service.c ${REPO}/components/svc/system/svc_power.c)
add_executable(low_power_tests ${HOST_UI}/test_low_power.c ${REPO}/components/svc/system/svc_power_mode.c)
target_include_directories(low_power_tests PRIVATE ${REPO}/components/app_bridge/include "${CMAKE_CURRENT_LIST_DIR}/fakes/include"
    ${REPO}/components/svc/include ${REPO}/components/bsp_magie/include
    )
if(MSVC)
    target_compile_options(low_power_tests PRIVATE /utf-8 /W4 /WX /experimental:c11atomics)
endif()
target_include_directories(power_service_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/fakes/include"
    ${REPO}/components/svc/include ${REPO}/components/bsp_magie/include)

add_executable(asset_picker_tests ${HOST_UI}/test_asset_picker.c
    ${UI}/fonts/ui_font_settings60.c
    ${UI}/pages/gif/ui_page_gif.c ${UI}/common/lv_lib_pm.c
    ${UI}/common/ui_asset_picker.c ${UI}/common/ui_modal.c ${UI}/common/ui_helpers.c
    ${UI}/common/lv_i18n.c ${UI}/fonts/ui_fonts.c
    ${UI}/fonts/font_cjk_18.c ${UI}/fonts/font_cjk_24.c
    ${UI}/fonts/font_cjk_28.c
    ${UI}/fonts/font_cjk_36.c ${UI}/fonts/font_cjk_48.c)
target_include_directories(asset_picker_tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/fakes/include"
    ${UI}/common ${UI}/fonts ${UI}/pages
    ${REPO}/components/svc/include ${REPO}/components/asset_store/include
    ${REPO}/components/gif_player/include)
target_link_libraries(asset_picker_tests PRIVATE lvgl)

# 新词条会改变枚举编号；即使 MSVC 的头依赖扫描为空，也要同步重编翻译使用方。
foreach(UI_TEST_TARGET IN ITEMS asset_picker_tests)
    get_target_property(UI_TEST_SOURCES ${UI_TEST_TARGET} SOURCES)
    set_property(SOURCE ${UI_TEST_SOURCES} APPEND PROPERTY
        OBJECT_DEPENDS "${UI}/common/lv_i18n.h")
endforeach()

# MSVC 的本机头扫描可能为空；帧布局变化时生产绘制器与服务替身必须同批重编。
foreach(APP_UI_TARGET IN ITEMS app_draw_tests draw_prefix_tests)
    get_target_property(APP_UI_SOURCES ${APP_UI_TARGET} SOURCES)
    set_property(SOURCE ${APP_UI_SOURCES} APPEND PROPERTY OBJECT_DEPENDS
        "${REPO}/tinyrt/runtime/include/tinyrt_runtime.h"
        "${REPO}/tinyrt/runtime/include/tinyrt_package.h"
        "${REPO}/tinyrt/runtime/include/tinyrt_store.h"
        "${REPO}/components/app_bridge/include/app_frame.h"
        "${REPO}/components/svc/include/svc_apps.h")
endforeach()

# Compile the complete production version service with isolated platform shims.
add_executable(device_info_tests ${HOST_UI}/test_device_info.c "${REPO}/components/svc/system/svc_device_info.c")
target_include_directories(device_info_tests PRIVATE "${REPO}/tinyrt/runtime/include" "${CMAKE_CURRENT_LIST_DIR}/fakes/include" "${REPO}/components/svc/include")
if(MSVC)
    foreach(t device_info_tests app_draw_tests draw_prefix_tests)
        target_compile_options(${t} PRIVATE /utf-8 /W4 /WX /wd4996 /UNDEBUG)
    endforeach()
    foreach(t startup_anim_tests app_present_tests app_present_fallback_tests power_service_tests asset_picker_tests)
        target_compile_options(${t} PRIVATE /utf-8 /W3 /UNDEBUG)
    endforeach()
    target_compile_options(lvgl PRIVATE /utf-8)
endif()

foreach(t startup_anim_tests app_draw_tests app_present_tests app_present_fallback_tests draw_prefix_tests power_service_tests low_power_tests asset_picker_tests device_info_tests)
    add_test(NAME ${t} COMMAND ${t})
    set_tests_properties(${t} PROPERTIES WORKING_DIRECTORY "${REPO}" TIMEOUT 60)
    if(NOT MSVC)
        target_compile_options(${t} PRIVATE -Wall -Wextra -UNDEBUG)
    endif()
endforeach()

target_sources(asset_picker_tests PRIVATE fakes/src/fake_heap_caps.c)

add_library(draw_prefix_product OBJECT "${UI}/pages/apps/ui_app_draw.c")
target_include_directories(draw_prefix_product PRIVATE fakes/include ${UI}/pages ${UI}/fonts ${REPO}/tinyrt/runtime/include)
target_link_libraries(draw_prefix_product PRIVATE lvgl)
target_compile_definitions(draw_prefix_product PRIVATE lv_draw_rect=counted_rect lv_draw_image=counted_image lv_draw_arc=counted_arc lv_draw_label=counted_label)
target_sources(draw_prefix_tests PRIVATE $<TARGET_OBJECTS:draw_prefix_product>)
add_executable(ota_wire_tests svc/test_ota_wire.c "${REPO}/components/svc/transfer/svc_ota_wire.c")
target_include_directories(ota_wire_tests PRIVATE "${REPO}/components/ble_ota/include" fakes/include "${REPO}/components/svc/include" "${REPO}/components/svc/transfer" "${REPO}/components/svc/private")
if(MSVC)
    target_compile_options(ota_wire_tests PRIVATE /utf-8 /W3 /UNDEBUG /FIhost_compat.h)
else()
    target_compile_options(ota_wire_tests PRIVATE -Wall -Wextra -UNDEBUG)
endif()
add_test(NAME ota_wire_tests COMMAND ota_wire_tests)

add_executable(settings_tests svc/test_settings.c fakes/src/fake_settings.c "${REPO}/components/svc/system/svc_settings.c")
target_include_directories(settings_tests PRIVATE fakes/include "${REPO}/components/svc/include" "${REPO}/components/svc/system" "${REPO}/components/bsp_magie/include")
target_link_libraries(settings_tests PRIVATE lvgl)
if(MSVC)
    target_compile_options(settings_tests PRIVATE /utf-8 /W3 /UNDEBUG /experimental:c11atomics)
else()
    target_compile_options(settings_tests PRIVATE -Wall -Wextra -UNDEBUG)
endif()
add_test(NAME settings_tests COMMAND settings_tests)

add_executable(ota_session_tests svc/test_ota_session.c fakes/src/fake_ota_platform.c fakes/src/fake_ota_radio.c fakes/src/fake_ota_clock.c fakes/src/fake_ota_freertos.c "${REPO}/components/svc/transfer/svc_ota.c" "${REPO}/components/svc/transfer/svc_transfer.c" "${REPO}/components/svc/transfer/svc_ota_wire.c")
target_include_directories(ota_session_tests PRIVATE fakes/include "${REPO}/components/svc/include" "${REPO}/components/svc/transfer" "${REPO}/components/svc/private" "${REPO}/components/ble_ota/include" "${REPO}/tinyrt/runtime/include")
if(MSVC)
    target_compile_options(ota_session_tests PRIVATE /utf-8 /W3 /UNDEBUG /experimental:c11atomics /FIhost_compat.h)
else()
    target_compile_options(ota_session_tests PRIVATE -Wall -Wextra -UNDEBUG)
endif()
add_test(NAME ota_session_tests COMMAND ota_session_tests)
set_tests_properties(ota_session_tests PROPERTIES TIMEOUT 30)

include("${CMAKE_CURRENT_LIST_DIR}/svc/CMakeLists-ota-pairing.txt")
set(LINK_ACC "${REPO}/components/acc_proto")
add_executable(link_tests svc/test_link.c "${REPO}/components/svc/system/svc_link.c"
    "${REPO}/components/svc/transfer/svc_transfer.c"
    "${LINK_ACC}/acc_host_session.c" "${LINK_ACC}/acc_frame.c" "${LINK_ACC}/acc_msg.c")
target_compile_definitions(link_tests PRIVATE CONFIG_MAGIE_EEDB=1)
target_include_directories(link_tests PRIVATE fakes/include "${REPO}/components/svc/include"
    "${REPO}/components/svc/private" "${REPO}/components/svc/apps"
    "${REPO}/components/ble_ota/include" "${LINK_ACC}/include" "${REPO}/tinyrt/runtime/include")
if(MSVC)
    target_compile_options(link_tests PRIVATE /utf-8 /W4 /WX /UNDEBUG /experimental:c11atomics /FIhost_compat.h)
else()
    target_compile_options(link_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)
endif()
add_test(NAME link_tests COMMAND link_tests)
add_executable(usb_input_tests svc/test_usb_input.c "${REPO}/components/svc/system/svc_usb_input.c"
    "${LINK_ACC}/acc_host_session.c" "${LINK_ACC}/acc_frame.c" "${LINK_ACC}/acc_msg.c")
target_include_directories(usb_input_tests PRIVATE fakes/include "${REPO}/components/svc/include"
    "${REPO}/components/svc/private" "${REPO}/components/svc/apps"
    "${REPO}/components/ble_ota/include" "${LINK_ACC}/include" "${REPO}/tinyrt/runtime/include")
if(MSVC)
    target_compile_options(usb_input_tests PRIVATE /utf-8 /W4 /WX /UNDEBUG /experimental:c11atomics /FIhost_compat.h)
else()
    target_compile_options(usb_input_tests PRIVATE -Wall -Wextra -Werror -UNDEBUG)
endif()
add_test(NAME usb_input_tests COMMAND usb_input_tests)
# 真实 USB 接收器：传输应答不夹带输入帧，输入期拒收 START 能自行结束。
add_executable(ota_usb_input_tests svc/test_ota_usb_input.c "${REPO}/components/svc/transfer/svc_ota_usb.c"
    "${REPO}/components/svc/transfer/svc_ota_wire.c" "${REPO}/components/svc/system/svc_usb_input.c"
    "${LINK_ACC}/acc_host_session.c" "${LINK_ACC}/acc_frame.c" "${LINK_ACC}/acc_msg.c")
target_include_directories(ota_usb_input_tests PRIVATE fakes/include "${REPO}/components/svc/include"
    "${REPO}/components/svc/private" "${REPO}/components/svc/transfer" "${REPO}/components/svc/apps"
    "${REPO}/components/ble_ota/include" "${LINK_ACC}/include" "${REPO}/tinyrt/runtime/include")
if(MSVC)
    target_compile_options(ota_usb_input_tests PRIVATE /utf-8 /W3 /UNDEBUG /experimental:c11atomics /FIhost_compat.h)
else()
    target_compile_options(ota_usb_input_tests PRIVATE -Wall -Wextra -UNDEBUG)
endif()
add_test(NAME ota_usb_input_tests COMMAND ota_usb_input_tests)
add_executable(assets_service_tests svc/test_assets_service.c fakes/src/fake_assets.c "${REPO}/components/svc/transfer/svc_assets.c" "${REPO}/components/asset_store/asset_store.c")
target_include_directories(assets_service_tests PRIVATE fakes/include "${REPO}/components/svc/include" "${REPO}/components/svc/transfer" "${REPO}/components/ble_ota/include" "${REPO}/components/asset_store/include")
if(MSVC)
    target_compile_options(assets_service_tests PRIVATE /utf-8 /W3 /UNDEBUG /experimental:c11atomics /FIhost_compat.h)
else()
    target_compile_options(assets_service_tests PRIVATE -Wall -Wextra -UNDEBUG)
endif()
add_test(NAME assets_service_tests COMMAND assets_service_tests)

add_subdirectory(bsp)
add_subdirectory(ble)
add_subdirectory(acc_proto)
add_subdirectory(eedb)
add_executable(ui_tests
    "${SIMULATOR_COVER}"
    ${HOST_UI}/test_ui.c
    ${HOST_UI}/test_ui_debug_privacy.c
    ${UI}/ui_debug.c
    ${REPO}/components/app_bridge/app_debug.c
    ${HOST_UI}/test_font_pixels.c
    "${CMAKE_CURRENT_LIST_DIR}/ui/test_ui_events.c"
    ${HOST_UI}/test_ui_apps.c
    ${UI}/ui.c
    fakes/src/fake_ui_events.c
    ${UI}/pages/apps/ui_app_present.c
    ${HOST_UI}/test_ui_hall.c
    ${HOST_UI}/test_ui_mobile_dialog.c
    ${HOST_UI}/test_system_pages.c
    ${CMAKE_CURRENT_LIST_DIR}/fakes/src/home_service_stubs.c
    ${REPO}/tinyrt/runtime/gfx/tinyrt_gfx.c
    ${UI}/pages/system/ui_page_shutdown.c
    ${UI}/pages/system/ui_page_charge.c ${UI}/common/ui_charge_ring.c
    ${UI}/fonts/ui_font_iconfont128.c
    ${UI}/pages/home/ui_page_home.c
    ${UI}/pages/home/ui_page_home_panel.c
    ${UI}/common/lv_lib_pm.c
    ${UI}/common/lv_lib_animation.c
    ${UI}/common/lv_lib_sheet.c
    ${UI}/common/ui_modal.c
    ${UI}/common/ui_helpers.c
    ${UI}/common/ui_apps_mobile_dialog.c
    ${UI}/common/ui_app_title.c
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
    ${UI}/pages/menu/views/ui_menu_transfer.c
    ${UI}/pages/menu/views/ui_menu_hwtest.c)
target_include_directories(ui_tests PRIVATE fakes/include "${CMAKE_CURRENT_BINARY_DIR}/generated"
    ${UI} ${UI}/include ${UI}/common ${UI}/fonts ${UI}/pages ${REPO}/tinyrt/runtime/include
    ${REPO}/components/svc/include ${REPO}/components/asset_store/include
    ${REPO}/components/bsp_magie/include)

foreach(APP_FONT_TARGET IN ITEMS app_draw_tests app_present_tests draw_prefix_tests ui_tests)
    target_sources(${APP_FONT_TARGET} PRIVATE ${UI}/pages/apps/ui_app_font.c
        ${REPO}/components/app_bridge/app_font.c)
    target_include_directories(${APP_FONT_TARGET} PRIVATE ${REPO}/components/app_bridge/include)
    if(MSVC)
        target_compile_options(${APP_FONT_TARGET} PRIVATE /experimental:c11atomics)
    endif()
endforeach()
target_include_directories(app_present_fallback_tests PRIVATE ${REPO}/components/app_bridge/include)
target_include_directories(draw_prefix_product PRIVATE ${REPO}/components/app_bridge/include)
target_link_libraries(ui_tests PRIVATE lvgl)
set_source_files_properties(${HOST_UI}/test_ui_debug_privacy.c ${UI}/ui_debug.c
    ${REPO}/components/app_bridge/app_debug.c PROPERTIES COMPILE_DEFINITIONS CONFIG_MAGIE_EEDB=1)
get_target_property(UI_TEST_SOURCES ui_tests SOURCES)
set_property(SOURCE ${UI_TEST_SOURCES} APPEND PROPERTY OBJECT_DEPENDS
    "${UI}/common/lv_i18n.h" "${REPO}/components/svc/include/svc_apps.h"
    "${REPO}/tinyrt/runtime/include/tinyrt_package.h"
    "${REPO}/tinyrt/runtime/include/tinyrt_runtime.h")
if(MSVC)
    target_compile_options(ui_tests PRIVATE /utf-8 /W3 /UNDEBUG /experimental:c11atomics /FIhost_compat.h)
endif()
add_test(NAME ui_tests COMMAND ui_tests)
add_test(NAME ui_wallpaper_restore COMMAND "${CMAKE_COMMAND}" -E env MAGIE_UI_TEST=wallpaper $<TARGET_FILE:ui_tests> WORKING_DIRECTORY "${REPO}")
add_test(NAME ui_eedb_privacy COMMAND "${CMAKE_COMMAND}" -E env MAGIE_UI_TEST=eedb-privacy $<TARGET_FILE:ui_tests> WORKING_DIRECTORY "${REPO}")
set_tests_properties(ui_tests PROPERTIES WORKING_DIRECTORY "${REPO}" TIMEOUT 120)
add_test(NAME ui_hall_initial_catalog COMMAND "${CMAKE_COMMAND}" -E env MAGIE_UI_TEST=hall-initial-catalog $<TARGET_FILE:ui_tests> WORKING_DIRECTORY "${REPO}")

add_test(NAME ui_font_coverage COMMAND ui_tests)
set_tests_properties(ui_font_coverage PROPERTIES ENVIRONMENT "MAGIE_UI_TEST=fonts" WORKING_DIRECTORY "${REPO}")
add_subdirectory(svc/apps)
include("${CMAKE_CURRENT_LIST_DIR}/svc/CMakeLists-bsp.txt")
add_subdirectory(tinyrt_port)
add_subdirectory(eegf)
