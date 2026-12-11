idf_component_register(SRCS "screen.c" "ui_renderer.c"
    INCLUDE_DIRS "include"
    REQUIRES common bsp_lcd input network storage voice)
