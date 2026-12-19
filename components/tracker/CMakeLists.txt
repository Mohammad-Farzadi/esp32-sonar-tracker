idf_component_register(SRCS "tracker.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES servo_ctrl sonar_sensor esp_timer)
