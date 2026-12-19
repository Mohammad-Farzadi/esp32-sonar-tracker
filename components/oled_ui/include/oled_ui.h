#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "ssd1306.h"
#include "buttons.h"
#include "tracker.h"

/* OLED user interface: a radar view, an info page, a network page and a settings menu,
 * operated with three buttons.
 *
 *   Pages        PREV / NEXT switch page (Radar, Info, Network, QR), OK = start / stop,
 *                hold OK = menu. On the QR page OK cycles Wi-Fi (AP only) -> sonar.local -> IP
 *   Menu         PREV / NEXT move, OK = select / edit / confirm, hold OK = back
 *
 * The module only knows the public APIs of tracker, buzzer, rgb_led, temp_sensor and
 * wifi_manager. Persistence and web notifications are delegated through on_change. */

typedef struct {
    ssd1306_config_t display;
    buttons_config_t buttons;
    /* Access-point credentials, only used to draw the "join Wi-Fi" QR code (NULL = no such QR) */
    const char *ap_ssid;
    const char *ap_pass;
    /* Called after the user changed something. persist = true when the change should be
     * stored in NVS (settings), false for transient actions (start / stop). */
    void (*on_change)(bool persist);
} oled_ui_config_t;

/* Fails (and starts nothing) when the display does not answer on the I2C bus. */
esp_err_t oled_ui_start(const oled_ui_config_t *cfg);

/* Feed from the tracker callbacks. Non-blocking, safe to call from the tracker task. */
void oled_ui_push_point(int angle, float dist, bool ok, bool candidate);
void oled_ui_push_target(const tracker_target_t *t);     /* NULL = no target */

/* Auto-off of the display after this many idle seconds (0 = never). */
int  oled_ui_get_sleep_s(void);
void oled_ui_set_sleep_s(int seconds);
