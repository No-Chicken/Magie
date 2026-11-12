idf_component_register(SRCS "tinyrt_port.c" INCLUDE_DIRS "include"
    REQUIRES tinyrt_core PRIV_REQUIRES bsp_magie nvs_flash mbedtls)
