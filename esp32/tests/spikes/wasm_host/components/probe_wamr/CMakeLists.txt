if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    set(WAMR_ROOT_DIR "${WAMR_SOURCE_DIR}")
    set(WAMR_BUILD_PLATFORM "esp-idf")
    set(WAMR_BUILD_TARGET "XTENSA")
    include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/wamr_options.cmake")
    include("${WAMR_ROOT_DIR}/build-scripts/runtime_lib.cmake")

    # WAMR 2.4.5 的文件适配层依赖旧 libc 间接引入的 stat 声明。
    # IDF 6.1 默认 picolibc 不再提供该间接包含；仅为受影响源文件补齐。
    set_source_files_properties(
        "${WAMR_ROOT_DIR}/core/shared/platform/esp-idf/espidf_file.c"
        "${WAMR_ROOT_DIR}/core/shared/platform/esp-idf/espidf_platform.c"
        PROPERTIES COMPILE_OPTIONS
        "-include;${CMAKE_CURRENT_LIST_DIR}/idf61_posix_compat.h")
endif()

idf_component_register(SRCS ${WAMR_RUNTIME_LIB_SOURCE}
    INCLUDE_DIRS "${WAMR_SOURCE_DIR}/core/iwasm/include"
    REQUIRES pthread lwip esp_timer esp_mm esp_psram)

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-format)
endif()
