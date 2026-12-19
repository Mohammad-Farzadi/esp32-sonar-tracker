idf_component_register(SRCS "ssd1306.c" "ssd1306_gfx.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_driver_i2c)
