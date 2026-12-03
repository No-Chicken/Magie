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
