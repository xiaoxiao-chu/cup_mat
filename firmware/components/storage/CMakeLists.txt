idf_component_register(SRCS "storage.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common bsp_spi_master bsp_w25q64)