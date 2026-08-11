# EEBadge board profile selected before ESP-IDF's early component expansion.
# Kconfig is not available during that pass, so this cache value is the single
# source of truth used to construct the component dependency graph.
if(DEFINED EEBADGE_BOARD_PROFILE)
    set(EEBADGE_BOARD_PROFILE "${EEBADGE_BOARD_PROFILE}" CACHE STRING
        "EEBadge board profile (eebadge_v1 or eebadge_s3)")
else()
    set(EEBADGE_BOARD_PROFILE "eebadge_v1" CACHE STRING
        "EEBadge board profile (eebadge_v1 or eebadge_s3)")
endif()
set_property(CACHE EEBADGE_BOARD_PROFILE PROPERTY STRINGS
    eebadge_v1 eebadge_s3)

function(eebadge_require_known_profile)
    if(NOT EEBADGE_BOARD_PROFILE STREQUAL "eebadge_v1" AND
       NOT EEBADGE_BOARD_PROFILE STREQUAL "eebadge_s3")
        message(FATAL_ERROR
            "Unknown EEBadge board profile '${EEBADGE_BOARD_PROFILE}'; expected eebadge_v1 or eebadge_s3")
    endif()
endfunction()

function(eebadge_select_touch_driver output_variable)
    eebadge_require_known_profile()
    if(EEBADGE_BOARD_PROFILE STREQUAL "eebadge_v1")
        set(selected_driver
            eebadge_touch_cst820 esp_lcd_touch_cst816s)
    else()
        set(selected_driver esp_lcd_touch_cst9217)
    endif()
    set(${output_variable} "${selected_driver}" PARENT_SCOPE)
endfunction()

function(eebadge_select_excluded_touch_driver output_variable)
    eebadge_require_known_profile()
    if(EEBADGE_BOARD_PROFILE STREQUAL "eebadge_v1")
        set(excluded_driver esp_lcd_touch_cst9217)
    else()
        set(excluded_driver eebadge_touch_cst820)
    endif()
    set(${output_variable} "${excluded_driver}" PARENT_SCOPE)
endfunction()

function(eebadge_validate_requested_profile)
    eebadge_require_known_profile()

    if(EEBADGE_BOARD_PROFILE STREQUAL "eebadge_v1")
        set(expected_board CONFIG_EEBADGE_BOARD_EEBADGE_V1)
        set(unexpected_board CONFIG_EEBADGE_BOARD_EEBADGE_S3)
        set(expected_flash CONFIG_ESPTOOLPY_FLASHSIZE_16MB)
        set(unexpected_flash CONFIG_ESPTOOLPY_FLASHSIZE_32MB)
        set(expected_partition "partitions/partitions_16mb.csv")
    else()
        set(expected_board CONFIG_EEBADGE_BOARD_EEBADGE_S3)
        set(unexpected_board CONFIG_EEBADGE_BOARD_EEBADGE_V1)
        set(expected_flash CONFIG_ESPTOOLPY_FLASHSIZE_32MB)
        set(unexpected_flash CONFIG_ESPTOOLPY_FLASHSIZE_16MB)
        set(expected_partition "partitions/partitions_32mb_v2.csv")
    endif()

    if(NOT ${expected_board} OR ${unexpected_board})
        message(FATAL_ERROR
            "Invalid EEBadge profile: requested ${EEBADGE_BOARD_PROFILE} but the generated sdkconfig selects another board; remove or correct the selected SDKCONFIG")
    endif()
    if(NOT ${expected_flash} OR ${unexpected_flash})
        message(FATAL_ERROR
            "Invalid EEBadge profile: requested ${EEBADGE_BOARD_PROFILE} has the wrong flash size in the generated sdkconfig")
    endif()
    if(NOT CONFIG_PARTITION_TABLE_CUSTOM)
        message(FATAL_ERROR
            "Invalid EEBadge profile: requested ${EEBADGE_BOARD_PROFILE} requires custom partition mode")
    endif()
    if(NOT CONFIG_PARTITION_TABLE_FILENAME STREQUAL expected_partition OR
       NOT CONFIG_PARTITION_TABLE_CUSTOM_FILENAME STREQUAL expected_partition)
        message(FATAL_ERROR
            "Invalid EEBadge profile: requested ${EEBADGE_BOARD_PROFILE} requires effective partition file ${expected_partition}")
    endif()
endfunction()
