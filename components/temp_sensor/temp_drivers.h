#pragma once
#include "esp_err.h"

/* Low-level sensor drivers used by temp_sensor.c (private to this component). */

/* LM35 on an ADC1 pin: 10 mV per degree C. The first call sets up the ADC. */
esp_err_t lm35_read(int gpio, float *temp_c);
