idf_component_register(SRCS "main.c"
                            "buttons_controller.c"
                            "console_cmds.c"
                       INCLUDE_DIRS "."
                       REQUIRES tranca esp_driver_gpio console)
