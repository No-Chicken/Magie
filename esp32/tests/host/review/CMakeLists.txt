set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
get_filename_component(TINYRT_ROOT "${REPO}/tinyrt" ABSOLUTE)
include("${TINYRT_ROOT}/cmake/HostWamr.cmake")
add_executable(test_bulk_meter test_bulk_meter.c
  "${TINYRT_ROOT}/runtime/package/package.c"
  "${TINYRT_ROOT}/runtime/package/package_bcrypt.c")
target_link_libraries(test_bulk_meter PRIVATE tinyrt_runtime bcrypt)
if(MSVC)
  target_compile_options(test_bulk_meter PRIVATE /W4 /WX /utf-8 /wd4996)
endif()

add_test(NAME signed_bulk_memory_rejection COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/run_bulk_probe.py" "$<TARGET_FILE:test_bulk_meter>" "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
set_tests_properties(signed_bulk_memory_rejection PROPERTIES TIMEOUT 30)
