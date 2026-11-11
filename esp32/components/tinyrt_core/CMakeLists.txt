include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/tinyrt_paths.cmake")
idf_component_register(
    SRCS "${TINYRT_ROOT}/runtime/store/tinyrt_store.c"
         "${TINYRT_ROOT}/runtime/store/tinyrt_directory.c"
         "${TINYRT_ROOT}/runtime/package/package.c"
         "${TINYRT_ROOT}/runtime/package/package_psa.c"
         "${TINYRT_ROOT}/runtime/manager/tinyrt_manager.c"
         "${TINYRT_ROOT}/runtime/audio/tinyrt_mic_features.c"
    INCLUDE_DIRS "${TINYRT_ROOT}/runtime/include" "${TINYRT_ROOT}/runtime/audio"
    PRIV_INCLUDE_DIRS "${TINYRT_ROOT}/runtime/package"
    REQUIRES tinyrt_wamr
    PRIV_REQUIRES mbedtls)
