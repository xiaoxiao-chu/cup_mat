idf_component_register(SRCS "bsp_lcd.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common esp_driver_spi esp_driver_gpio esp_driver_ledc)