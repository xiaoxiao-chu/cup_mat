idf_component_register(SRCS "main.c" "wifi_provision.c" INCLUDE_DIRS "."
    PRIV_REQUIRES bt nvs_flash esp_hw_support esp_wifi esp_event esp_netif)
