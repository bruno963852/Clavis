idf_component_register(SRCS "ble_console_controller.c" "nvs_controller.c" "main.c"
                            "buttons_controller.c"
                            "console_cmds.c"
                       INCLUDE_DIRS "."
                       REQUIRES tranca esp_driver_gpio console nvs_flash bt)
