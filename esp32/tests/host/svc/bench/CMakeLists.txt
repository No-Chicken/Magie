add_executable(test_bench_console test_bench_console.c "${REPO}/components/svc/svc_apps_test.c")
target_include_directories(test_bench_console PRIVATE ../../fakes/include "${REPO}/components/svc/include" "${REPO}/components/svc" "${REPO}/components/app_bridge/include" "${REPO}/components/bsp_eebadge/include" "${REPO}/tinyrt/runtime/include")
target_compile_definitions(test_bench_console PRIVATE CONFIG_TINYRT_TEST_CONSOLE=1 FAKE_CRITICAL_OBSERVER=1 ftrylockfile=fake_console_ftrylockfile funlockfile=fake_console_funlockfile)
if(MSVC)
 target_compile_options(test_bench_console PRIVATE /W4 /WX /experimental:c11atomics /utf-8 /UNDEBUG /Z7 /FIfake_console_stdio.h)
else()
 target_compile_options(test_bench_console PRIVATE -Wall -Wextra -Werror -UNDEBUG -include fake_console_stdio.h)
endif()
add_test(NAME bench_console_output COMMAND test_bench_console)


target_link_libraries(test_bench_console PRIVATE lvgl)
