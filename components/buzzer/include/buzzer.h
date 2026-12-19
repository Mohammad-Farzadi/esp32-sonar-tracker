#pragma once
#include <stdbool.h>
#include "esp_err.h"

typedef enum {
    BUZZER_EV_BOOT = 0,
    BUZZER_EV_WIFI_STA,       /* joined the external network   */
    BUZZER_EV_WIFI_AP,        /* fell back to own access point */
    BUZZER_EV_CAL_DONE,       /* background map ready          */
    BUZZER_EV_LOCK,           /* target locked                 */
    BUZZER_EV_LOST,           /* target lost                   */
    BUZZER_EV_DETECT,         /* object detected (detect mode) */
    BUZZER_EV_COUNT
} buzzer_event_t;

/* Passive buzzer on `gpio`, driven by LEDC timer 1 / channel 1 (50 % duty). */
esp_err_t buzzer_init(int gpio, int base_freq_hz);

/* Queue a short melody (non-blocking). All melodies are built around the base frequency. */
void buzzer_event(buzzer_event_t ev);

/* Queue a single test tone (non-blocking). */
void buzzer_tone(int freq_hz, int ms);

/* Periodic short beeps; 0 = off. Used as a proximity alarm in detect mode. */
void buzzer_set_alarm_interval(int ms);

void buzzer_set_mute(bool mute);
bool buzzer_is_muted(void);
void buzzer_set_freq(int hz);        /* base frequency, 200..8000 Hz */
int  buzzer_get_freq(void);
