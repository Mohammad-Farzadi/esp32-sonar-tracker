idf_component_register(SRCS "web_ui.c"
                       INCLUDE_DIRS "include"
                       REQUIRES tracker
                       PRIV_REQUIRES esp_http_server esp_timer esp_system
                                     buzzer rgb_led wifi_manager app_settings
                                     temp_sensor net_discovery oled_ui
                       EMBED_TXTFILES "index.html")
