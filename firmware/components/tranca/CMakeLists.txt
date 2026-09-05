idf_component_register(SRCS "lock_events.c" "lock_params.c" "lock_api.c"
                            "lock_keyboard_controller.c"
                            "lock_sensor.c"
                            "tranca_selftest.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_gpio esp_timer esp_hw_support)
