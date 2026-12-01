# The pinned IDF 6.1 compatibility source and the badge's cold-start bond
# check must agree on the test namespace.
set(MAGIE_HIL_BOND_NAMESPACE "magie_hil_bond")
idf_component_get_property(_hil_ble ble_ota COMPONENT_LIB)
idf_component_get_property(_hil_tls mbedtls COMPONENT_LIB)
target_compile_definitions(${_hil_ble} PRIVATE MAGIE_BLE_HIL_NAMESPACE="${MAGIE_HIL_BOND_NAMESPACE}")
target_sources(${_hil_ble} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../components/ble_ota/ble_hil_identity.c")
target_link_libraries(${_hil_ble} PRIVATE ${_hil_tls})
set(_hil_key_asm "${CMAKE_BINARY_DIR}/magie_hil_key.S")
configure_file("${CMAKE_CURRENT_LIST_DIR}/ble_hil_key.S.in" "${_hil_key_asm}" @ONLY)
target_sources(${_hil_ble} PRIVATE "${_hil_key_asm}")
set_property(SOURCE "${_hil_key_asm}" TARGET_DIRECTORY ${_hil_ble}
    APPEND PROPERTY OBJECT_DEPENDS "${MAGIE_BLE_HIL_KEY_FILE}")

# HIL 的 EEDB 与 Opus 共用 OTA 槽。对应用组件跨文件优化并共享函数序言。
if(CONFIG_IDF_TARGET_ESP32S31 AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
    foreach(_component lvgl__lvgl ui svc tinyrt_wamr tinyrt_core tinyrt_port ble_ota
            lwip wpa_supplicant esp_http_client tcp_transport esp-tls espressif__esp_websocket_client)
        idf_component_get_property(_target ${_component} COMPONENT_LIB)
        target_compile_options(${_target} PRIVATE "$<$<COMPILE_LANGUAGE:C>:-Oz;-msave-restore;-flto=auto;-ffat-lto-objects>")
    endforeach()
    # IDF 对蓝牙宿主按原始 archive 放置专用 section，保留其目标文件边界。
    idf_component_get_property(_hil_bt bt COMPONENT_LIB)
    foreach(_target ${_hil_bt} tfpsacrypto mbedx509 mbedtls)
        target_compile_options(${_target} PRIVATE "$<$<COMPILE_LANGUAGE:C>:-Oz;-msave-restore>")
    endforeach()
    # IDF 6.1 在可执行目标上显式禁用 LTO；链接插件需要处理上述组件的 IR。
    idf_build_get_property(_executable EXECUTABLE)
    get_target_property(_hil_link_options ${_executable} LINK_OPTIONS)
    list(REMOVE_ITEM _hil_link_options "-fno-lto")
    set_property(TARGET ${_executable} PROPERTY LINK_OPTIONS "${_hil_link_options}")
    target_link_options(${_executable} PRIVATE -flto=4 -fuse-linker-plugin -Oz -msave-restore)
endif()
