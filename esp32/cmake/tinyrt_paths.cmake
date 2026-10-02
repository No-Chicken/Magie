# One product binding point for the independently versioned runtime.
include_guard(GLOBAL)
get_filename_component(_tinyrt_default "${CMAKE_CURRENT_LIST_DIR}/../tinyrt" ABSOLUTE)
set(TINYRT_ROOT "${_tinyrt_default}" CACHE PATH "TinyRT core checkout")
get_filename_component(TINYRT_ROOT "${TINYRT_ROOT}" ABSOLUTE)
if(NOT EXISTS "${TINYRT_ROOT}/runtime/include/tinyrt_runtime.h")
    message(FATAL_ERROR "TinyRT checkout missing: initialize the esp32/tinyrt submodule or set TINYRT_ROOT")
endif()
set(WAMR_SOURCE_DIR "${TINYRT_ROOT}/third_party/wamr" CACHE PATH "Pinned WAMR checkout")
