include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/tinyrt_paths.cmake")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
 set(WAMR_ROOT_DIR "${WAMR_SOURCE_DIR}")
 set(WAMR_BUILD_PLATFORM "esp-idf")
 if(CONFIG_IDF_TARGET_ARCH_RISCV)
  set(WAMR_BUILD_TARGET "RISCV32_ILP32F")
 else()
  set(WAMR_BUILD_TARGET "XTENSA")
 endif()
 if(CONFIG_TINYRT_AOT)
  set(TINYRT_ENABLE_AOT ON)
 else()
  set(TINYRT_ENABLE_AOT OFF)
 endif()
 include("${TINYRT_ROOT}/runtime/wasm/wamr_options.cmake")
 if(CONFIG_TINYRT_AOT)
  set(WAMR_BUILD_AOT 1)
 endif()
 include("${WAMR_ROOT_DIR}/build-scripts/runtime_lib.cmake")
 if(CONFIG_TINYRT_AOT)
  list(FILTER WAMR_RUNTIME_LIB_SOURCE EXCLUDE REGEX "/espidf_memmap\\.c$")
  list(APPEND WAMR_RUNTIME_LIB_SOURCE "${TINYRT_ROOT}/ports/esp-idf/tinyrt_esp_exec_memory.c")
 endif()
 set_source_files_properties(
  "${WAMR_ROOT_DIR}/core/shared/platform/esp-idf/espidf_file.c"
  "${WAMR_ROOT_DIR}/core/shared/platform/esp-idf/espidf_platform.c"
  PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_CURRENT_LIST_DIR}/idf61_posix_compat.h")
endif()
if(CMAKE_BUILD_EARLY_EXPANSION)
 set(WAMR_ROOT_DIR "${WAMR_SOURCE_DIR}")
endif()
idf_component_register(SRCS ${WAMR_RUNTIME_LIB_SOURCE} "${TINYRT_ROOT}/runtime/wasm/tinyrt_runtime.c"
 "${TINYRT_ROOT}/runtime/gfx/tinyrt_gfx.c"
 "${TINYRT_ROOT}/ports/esp-idf/tinyrt_esp_execution_guard.c"
 INCLUDE_DIRS "${WAMR_ROOT_DIR}/core/iwasm/include" "${TINYRT_ROOT}/runtime/include" "${TINYRT_ROOT}/ports/esp-idf"
 REQUIRES pthread lwip esp_timer esp_mm esp_psram)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
 # 栅格化热循环单独使用性能优化，保留其他组件的体积优化配置。
 set_source_files_properties("${TINYRT_ROOT}/runtime/gfx/tinyrt_gfx.c"
  PROPERTIES COMPILE_OPTIONS "-O2")
 target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-format)
 if(CONFIG_TINYRT_AOT)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE WASM_MEM_DUAL_BUS_MIRROR=1)
 endif()
endif()
