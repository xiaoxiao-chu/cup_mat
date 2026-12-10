idf_component_register(SRCS "control.c" "control_logic.c"
                       INCLUDE_DIRS "include"
                       REQUIRES common storage network cup light voice screen esp_timer)