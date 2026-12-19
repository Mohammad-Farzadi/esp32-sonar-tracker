idf_component_register(SRCS "oled_ui.c" "oled_ui_radar.c" "oled_ui_pages.c" "oled_ui_menu.c" "oled_ui_qr.c"
                       INCLUDE_DIRS "include"
                       REQUIRES tracker ssd1306 buttons
                       PRIV_REQUIRES buzzer rgb_led temp_sensor wifi_manager net_discovery esp_timer qrcode)
