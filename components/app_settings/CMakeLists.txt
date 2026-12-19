idf_component_register(SRCS "app_settings.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES nvs_flash tracker buzzer rgb_led temp_sensor oled_ui)
