idf_component_register(SRCS "ble_service.c" "ble_frame.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common storage network json bt nvs_flash esp_timer esp_hw_support)
