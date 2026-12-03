# 开发版的 EEDB 与 Opus 共用 OTA 槽。对应用组件跨文件优化并共享函数序言。
if(CONFIG_IDF_TARGET_ESP32S31 AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
    foreach(_component lvgl__lvgl ui svc tinyrt_wamr tinyrt_core tinyrt_port ble_ota
            lwip wpa_supplicant esp_http_client tcp_transport esp-tls espressif__esp_websocket_client)
        idf_component_get_property(_target ${_component} COMPONENT_LIB)
        target_compile_options(${_target} PRIVATE "$<$<COMPILE_LANGUAGE:C>:-Oz;-msave-restore;-flto=auto;-ffat-lto-objects>")
    endforeach()
    # IDF 对蓝牙宿主按原始 archive 放置专用 section，保留其目标文件边界。
    idf_component_get_property(_dev_bt bt COMPONENT_LIB)
    foreach(_target ${_dev_bt} tfpsacrypto mbedx509 mbedtls)
        target_compile_options(${_target} PRIVATE "$<$<COMPILE_LANGUAGE:C>:-Oz;-msave-restore>")
    endforeach()
    # IDF 6.1 在可执行目标上显式禁用 LTO；链接插件需要处理上述组件的 IR。
    idf_build_get_property(_executable EXECUTABLE)
    get_target_property(_dev_link_options ${_executable} LINK_OPTIONS)
    list(REMOVE_ITEM _dev_link_options "-fno-lto")
    set_property(TARGET ${_executable} PROPERTY LINK_OPTIONS "${_dev_link_options}")
    target_link_options(${_executable} PRIVATE -flto=4 -fuse-linker-plugin -Oz -msave-restore)
endif()
