idf_component_register(SRCS "tinyrt_port.c" "wifi_station.c" "net_session.c" "https.c" "http.c" "ws.c" "sock.c" "peer.c" "opus.c"
    INCLUDE_DIRS "include"
    REQUIRES tinyrt_core PRIV_REQUIRES bsp_magie nvs_flash mbedtls esp_wifi esp_event esp_netif
    lwip esp_http_client http_parser esp_timer pthread esp_hw_support heap tcp_transport esp-tls)
