idf_component_register(SRCS "temp_sensor.c" "lm35.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_adc)
