#pragma once
#include <stdbool.h>
#include "esp_err.h"

typedef struct {
    int trig_gpio;
    int echo_gpio;     /* through a 1k/2k divider when the sensor runs on 5V */
} sonar_sensor_config_t;

esp_err_t sonar_sensor_init(const sonar_sensor_config_t *cfg);

/* Median of up to `samples` (1..5) readings, speed of sound compensated by temp_c,
 * offset_cm added to the result. Returns false when no valid echo was received.
 * Thread-safe: a mutex guarantees the sensor is never triggered from two places
 * at once, and the 60 ms minimum trigger gap is enforced internally. */
bool sonar_sensor_measure(int samples, float temp_c, float offset_cm, float *cm);
