idf_component_register(SRCS "main.c" "monitor_controller.c" "ble_console_controller.c"
                            "nvs_controller.c" "buttons_controller.c" "console_cmds.c"
                            "wifi_controller.c" "cmd_verify.c" "cfg_handler.c" "mqtt_agent.c"
                       INCLUDE_DIRS "."
                       REQUIRES tranca esp_driver_gpio console nvs_flash bt
                                esp_wifi esp_netif esp_event mbedtls lwip
                                esp_timer esp_app_format)
