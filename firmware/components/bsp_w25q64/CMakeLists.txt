idf_component_register(SRCS "bsp_w25q64.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common bsp_spi_master driver)