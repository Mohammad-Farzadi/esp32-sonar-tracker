idf_component_register(SRCS "sonar_sensor.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_driver_gpio esp_timer esp_rom soc)
