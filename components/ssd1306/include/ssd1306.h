#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* SSD1306 128x64 monochrome OLED over I2C (new i2c_master driver), with a RAM framebuffer
 * and a few drawing primitives. Drawing never touches the bus: call ssd1306_flush() to
 * send the framebuffer to the panel. Not thread-safe: use it from one task only. */

#define SSD1306_W 128
#define SSD1306_H 64

typedef struct {
    int     sda_gpio;
    int     scl_gpio;
    uint8_t i2c_addr;       /* 0x3C or 0x3D */
    bool    rotate_180;
} ssd1306_config_t;

/* ---- panel ---- */
esp_err_t ssd1306_init(const ssd1306_config_t *cfg);   /* fails if the display does not answer */
esp_err_t ssd1306_flush(void);
void      ssd1306_set_power(bool on);                  /* false = display off (sleep) */
void      ssd1306_set_contrast(uint8_t level);

/* ---- drawing (framebuffer only) ---- */
void ssd1306_clear(void);
void ssd1306_pixel(int x, int y, bool on);
void ssd1306_line(int x0, int y0, int x1, int y1, bool on);
void ssd1306_rect(int x, int y, int w, int h, bool on);          /* outline */
void ssd1306_fill_rect(int x, int y, int w, int h, bool on);
void ssd1306_invert_rect(int x, int y, int w, int h);

/* 5x7 font, scale 1 = 6 px per character. Supports 0-9, A-Z (lower case is drawn as
 * upper case), space and  ! % ( ) * + , - . / : < = > ? [ ] _  and '^' as the degree sign.
 * Returns the x position after the last character. */
int ssd1306_text(int x, int y, const char *s, int scale);
int ssd1306_text_width(const char *s, int scale);
