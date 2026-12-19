#pragma once
#include <stdbool.h>
#include "esp_err.h"

typedef struct {
    int  gpio;
    int  min_us;      /* pulse for 0 deg   */
    int  max_us;      /* pulse for 180 deg */
    bool invert;      /* mirror direction  */
} servo_config_t;

/* LEDC timer 0 / channel 0, 50 Hz. */
esp_err_t servo_init(const servo_config_t *cfg);

/* Move to angle (0..180) and block for the settle time. Large jumps wait longer.
 * Call from one task only. */
void servo_move(int angle_deg, int settle_ms);

int servo_get_angle(void);
