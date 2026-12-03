if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
 cmake_minimum_required(VERSION 3.20)
 project(magie_apps_tests C)
 enable_testing()
 set(CMAKE_C_STANDARD 11)
endif()
get_filename_component(APPS_REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
set(APPS_SVC "${APPS_REPO}/components/svc")
set(APPS_FAKES "${APPS_REPO}/tests/host/fakes/include")
set_property(SOURCE session_fixture.c APPEND PROPERTY OBJECT_DEPENDS "${APPS_SVC}/apps/svc_apps_session.c")
function(apps_target target)
 add_executable(${target} ${ARGN})
 # MSVC's NMake scanner may skip headers from submodules. Keep the shared
 # manager metadata and service snapshots on one layout after an ABI update.
 set_property(SOURCE ${ARGN} APPEND PROPERTY OBJECT_DEPENDS
  "${APPS_REPO}/tinyrt/runtime/include/tinyrt_manager.h"
  "${APPS_REPO}/tinyrt/runtime/include/tinyrt_package.h"
  "${APPS_REPO}/tinyrt/runtime/include/tinyrt_runtime.h"
  "${APPS_REPO}/tinyrt/runtime/include/tinyrt_store.h"
  "${APPS_SVC}/include/svc_apps.h")
 target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
 target_include_directories(${target} PRIVATE "${APPS_FAKES}" "${CMAKE_CURRENT_LIST_DIR}/fakes"
  "${APPS_SVC}/private" "${APPS_SVC}/apps" "${APPS_SVC}/include" "${APPS_REPO}/tinyrt/runtime/include"
  "${APPS_REPO}/tinyrt/ports/esp-idf" "${APPS_REPO}/components/tinyrt_port/include"
  "${APPS_REPO}/components/bsp_magie/include" "${APPS_REPO}/components/ble_ota/include"
  "${APPS_REPO}/components/app_bridge/include" "${APPS_REPO}/components/acc_proto/include")
 if(MSVC)
  target_compile_options(${target} PRIVATE /W4 /utf-8 /FIhost_compat.h /Z7 /experimental:c11atomics)
 else()
  target_compile_options(${target} PRIVATE -Wall -Wextra)
 endif()
endfunction()
apps_target(test_service test_service.c "${APPS_SVC}/apps/svc_apps_state.c" session_fixture.c
 "${APPS_SVC}/apps/svc_apps_mgmt.c" "${APPS_SVC}/apps/svc_apps_cover.c" "${APPS_SVC}/apps/svc_apps_install.c"
 "${APPS_SVC}/apps/svc_apps_wire.c" "${APPS_SVC}/apps/svc_apps_runtime_profile.c" session_boundaries.c "${APPS_REPO}/tests/host/fakes/src/fake_heap_caps.c")
apps_target(test_service_review test_service_review.c "${APPS_SVC}/apps/svc_apps_state.c" session_fixture.c session_boundaries.c)
apps_target(test_service_init test_service_init.c "${APPS_SVC}/apps/svc_apps_state.c" "${APPS_SVC}/apps/svc_apps_init.c")
apps_target(test_service_wire test_service_wire.c "${APPS_SVC}/apps/svc_apps_state.c" "${APPS_SVC}/apps/svc_apps_mgmt.c"
 "${APPS_SVC}/apps/svc_apps_wire.c" "${APPS_SVC}/apps/svc_apps_runtime_profile.c" wire_boundaries.c)
target_compile_definitions(test_service_wire PRIVATE HAVE_WIRE_HELPERS=1)
apps_target(test_receive test_receive.c "${APPS_SVC}/apps/svc_apps_receive.c" "${APPS_SVC}/transfer/svc_transfer.c")
target_compile_definitions(test_receive PRIVATE FAKE_CRITICAL_OBSERVER=1)
apps_target(test_recovery test_recovery.c "${APPS_SVC}/apps/svc_apps_recovery.c")
apps_target(test_input_queue test_input_queue.c)
apps_target(test_gamepad_queue test_gamepad_queue.c)
apps_target(test_text_queue test_text_queue.c "${APPS_SVC}/apps/svc_apps_text.c" "${APPS_REPO}/components/acc_proto/acc_msg.c")
target_compile_definitions(test_text_queue PRIVATE CONFIG_MAGIE_EEDB=1)
if(MSVC)
 target_compile_options(test_text_queue PRIVATE /UNDEBUG)
else()
 target_compile_options(test_text_queue PRIVATE -UNDEBUG)
endif()
add_test(NAME app_text_queue_lifecycle COMMAND test_text_queue)
apps_target(test_mobile_policy test_mobile_policy.c)
apps_target(test_rpc_budget test_rpc_budget.c "${APPS_SVC}/apps/svc_apps_state.c" "${APPS_SVC}/apps/svc_apps_transport.c")
foreach(target test_service test_service_review test_service_init test_service_wire)
 if(MSVC)
  target_compile_options(${target} PRIVATE /WX)
 elseif(NOT target STREQUAL "test_service")
  target_compile_options(${target} PRIVATE -Werror)
 endif()
endforeach()
add_test(NAME service COMMAND test_service)
add_test(NAME service_session_review COMMAND test_service_review)
add_test(NAME service_init_allocation_cleanup COMMAND test_service_init)
add_test(NAME service_wire COMMAND test_service_wire)
add_test(NAME app_receive_lifecycle COMMAND test_receive)
add_test(NAME durable_guest_recovery COMMAND test_recovery)
add_test(NAME input_queue_lifecycle COMMAND test_input_queue)
add_test(NAME gamepad_queue_lifecycle COMMAND test_gamepad_queue)
add_test(NAME mobile_confirmation_scope COMMAND test_mobile_policy)
add_test(NAME usb_package_prepare_rpc_budget COMMAND test_rpc_budget)
set_tests_properties(service_session_review service_init_allocation_cleanup PROPERTIES TIMEOUT 10)

apps_target(test_cover_cache test_cover_cache.c "${APPS_SVC}/apps/svc_apps_state.c" "${APPS_SVC}/apps/svc_apps_cover.c")
add_test(NAME app_cover_cache_lifecycle COMMAND test_cover_cache)

apps_target(test_apps_imu test_apps_imu.c "${APPS_SVC}/apps/svc_apps_imu.c")
if(UNIX)
 target_link_libraries(test_apps_imu PRIVATE m)
endif()
add_test(NAME app_imu_samples_and_gestures COMMAND test_apps_imu)

apps_target(test_acc_inbox test_acc_inbox.c)
target_include_directories(test_acc_inbox PRIVATE "${APPS_SVC}/system" "${APPS_REPO}/components/acc_proto/include")
add_test(NAME app_accessory_inbox COMMAND test_acc_inbox)

apps_target(test_apps_device test_apps_device.c "${APPS_SVC}/apps/svc_apps_device.c"
 "${APPS_SVC}/apps/svc_apps_text.c" "${APPS_REPO}/components/acc_proto/acc_msg.c")
target_compile_definitions(test_apps_device PRIVATE CONFIG_MAGIE_EEDB=1)
foreach(target test_service test_service_review test_apps_device)
 target_sources(${target} PRIVATE "${APPS_REPO}/components/app_bridge/app_font.c")
endforeach()
add_test(NAME app_time_battery_screen COMMAND test_apps_device)
if(MSVC)
 target_compile_options(test_apps_device PRIVATE /UNDEBUG)
else()
 target_compile_options(test_apps_device PRIVATE -UNDEBUG)
endif()
