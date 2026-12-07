idf_component_register(SRCS "bsp_audio.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common esp_driver_dac esp_driver_gpio esp_timer)