#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef enum {
    RGB_PAT_OFF = 0,
    RGB_PAT_BOOT,             /* white, steady          */
    RGB_PAT_WIFI_CONNECTING,  /* magenta, blinking      */
    RGB_PAT_STOPPED,          /* dim white              */
    RGB_PAT_CALIBRATING,      /* yellow, blinking       */
    RGB_PAT_SCANNING,         /* blue, breathing        */
    RGB_PAT_TRACKING,         /* green, steady          */
    RGB_PAT_LOST,             /* orange, fast blink     */
    RGB_PAT_DETECT_IDLE,      /* cyan, slow breathing   */
    RGB_PAT_DETECT_ALERT,     /* red, fast blink        */
} rgb_pattern_t;

/* WS2812 on `gpio`, driven through RMT. brightness 0..255 scales every colour. */
esp_err_t rgb_led_init(int gpio, uint8_t brightness);

/* Persistent background pattern. */
void rgb_led_set_pattern(rgb_pattern_t p);

/* One-shot notification: blink (r,g,b) `blinks` times, then go back to the pattern. */
void rgb_led_notify(uint8_t r, uint8_t g, uint8_t b, int blinks);

void rgb_led_set_enabled(bool on);
bool rgb_led_is_enabled(void);
