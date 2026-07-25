cmake_minimum_required(VERSION 3.16)
project(eebadge_host_tests C)

if(NOT DEFINED EEBADGE_PROJECT_ROOT)
    message(FATAL_ERROR "EEBADGE_PROJECT_ROOT is required")
endif()

add_executable(app_events_test
    app_events_test.c
    fakes/fake_runtime.c
    ${EEBADGE_PROJECT_ROOT}/components/app_events/app_events.c)

target_compile_features(app_events_test PRIVATE c_std_11)
target_compile_options(app_events_test PRIVATE -Wall -Wextra -Werror)
target_include_directories(app_events_test PRIVATE
    fakes/include
    ${EEBADGE_PROJECT_ROOT}/components/app_events/include)
