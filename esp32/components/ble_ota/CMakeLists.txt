include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/tinyrt_paths.cmake")
# ble_ota —— BLE 固件传输通道（GATT server）。
#
# bt 放 PRIV_REQUIRES：公共头 (include/ble_ota.h) 只用 esp_err_t 和自己定义的
# 类型，不暴露任何 NimBLE 的类型。这样依赖本组件的 svc_ota 不会顺带看到
# host/ble_hs.h —— 那一整套 mbuf/GATT 的类型不该泄进业务层。
#
# 这里刻意没有 app / app_bridge / esp_https_ota：本组件只搬字节，写 flash 是
# sink 那一侧的事（理由见 include/ble_ota.h 顶部）。
idf_component_register(
    SRCS "ble_ota.c" "ble_acc.c" "ble_security_policy.c" "ble_pairing_store.c" "${TINYRT_ROOT}/protocol/tinyrt_transport.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "${TINYRT_ROOT}/protocol"
    PRIV_REQUIRES acc_proto bt esp_timer esp_rom nvs_flash)
