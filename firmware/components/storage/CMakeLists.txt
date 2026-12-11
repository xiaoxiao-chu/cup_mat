idf_component_register(SRCS "storage.c" "resource_format.c" "diskio_w25q64.c"
                       INCLUDE_DIRS "include"
                       REQUIRES nvs_flash common bsp_spi_master bsp_w25q64 fatfs)