idf_component_register(SRCS "network.c" "weather.c" "weather_code.c" "weather_parse.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common storage json esp_http_client esp_wifi esp_netif esp_timer
                                esp_event nvs_flash mbedtls lwip)