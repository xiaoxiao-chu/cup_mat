idf_component_register(SRCS "bsp_ds18b20.c" "ds18b20_convert.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common esp_driver_gpio)