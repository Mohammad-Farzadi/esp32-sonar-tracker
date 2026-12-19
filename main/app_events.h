#pragma once
#include <stdbool.h>

/* Glue between the tracker / sensors and everything that reacts to them
 * (web UI, OLED, RGB LED, buzzer, settings storage).
 * The individual components know nothing about each other. */
void app_events_init(void);                  /* register the tracker and temperature callbacks */
void app_events_refresh(void);               /* re-apply LED / alarm / web status for the current state */
void app_events_oled_changed(bool persist);  /* OLED menu changed something: sync and optionally save */
