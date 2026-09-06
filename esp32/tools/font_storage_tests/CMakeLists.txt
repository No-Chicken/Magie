cmake_minimum_required(VERSION 3.20)
project(eebadge_font_storage_tests C CXX)
set(CMAKE_C_STANDARD 11)

set(FONT_REFERENCE_DIR "" CACHE PATH "Absolute directory containing uncompressed font_cjk_18/24/36/48.c")
if(NOT FONT_REFERENCE_DIR OR NOT IS_ABSOLUTE "${FONT_REFERENCE_DIR}")
    message(FATAL_ERROR "Pass -DFONT_REFERENCE_DIR=<absolute directory of uncompressed font_cjk_N.c>")
endif()
file(TO_CMAKE_PATH "${FONT_REFERENCE_DIR}" FONT_REFERENCE_DIR_NORMALIZED)
get_filename_component(ESP32_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(LV_BUILD_CONF_PATH "${ESP32_ROOT}/tools/ui_tests/lv_conf.h" CACHE PATH "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
add_subdirectory("${ESP32_ROOT}/managed_components/lvgl__lvgl" lvgl)

add_executable(font_storage_tests test_font_storage.c)
foreach(SIZE 18 24 36 48)
    set(REFERENCE "${FONT_REFERENCE_DIR_NORMALIZED}/font_cjk_${SIZE}.c")
    if(NOT EXISTS "${REFERENCE}")
        message(FATAL_ERROR "Missing uncompressed reference: ${REFERENCE}")
    endif()
    # Separate translation units preserve the generated file's private arrays.
    # Only the public font symbol is renamed; reference files remain untouched.
    set(WRAPPER "${CMAKE_CURRENT_BINARY_DIR}/baseline_font_cjk_${SIZE}.c")
    file(WRITE "${WRAPPER}"
        "#define font_cjk_${SIZE} baseline_font_cjk_${SIZE}\n#include \"${REFERENCE}\"\n")
    target_sources(font_storage_tests PRIVATE
        "${ESP32_ROOT}/components/ui/fonts/font_cjk_${SIZE}.c"
        "${WRAPPER}")
endforeach()
target_link_libraries(font_storage_tests PRIVATE lvgl)
if(MSVC)
    target_compile_options(font_storage_tests PRIVATE /utf-8 /W3)
else()
    target_compile_options(font_storage_tests PRIVATE -Wall -Wextra)
endif()

enable_testing()
add_test(NAME font_storage_tests COMMAND font_storage_tests)
