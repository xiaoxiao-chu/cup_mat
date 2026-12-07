idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES bsp_ds18b20 bsp_lcd ble common cup control input light voice screen network storage
                                bsp_w25q64 bsp_ws2812 bsp_ir bsp_joystick driver)