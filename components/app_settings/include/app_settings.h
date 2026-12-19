#pragma once
#include "esp_err.h"

/* Persists tracker parameters, mode, buzzer mute/frequency, LED on/off, temperature source
 * and manual temperature and the OLED sleep time in one NVS blob.
 * NVS must be initialised first. */
void      app_settings_load_apply(void);   /* call after tracker/buzzer/led/temp init, before tasks run */
esp_err_t app_settings_save(void);         /* snapshot the current values of all modules */
