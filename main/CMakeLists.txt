idf_component_register(
    SRCS "main.c" "app_events.c"
    INCLUDE_DIRS "."
    REQUIRES nvs_flash servo_ctrl sonar_sensor temp_sensor rgb_led buzzer
             ssd1306 buttons oled_ui wifi_manager net_discovery
             tracker app_settings web_ui
)
