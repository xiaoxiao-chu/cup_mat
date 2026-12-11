idf_component_register(SRCS "light.c" "light_pattern.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common bsp_ws2812)