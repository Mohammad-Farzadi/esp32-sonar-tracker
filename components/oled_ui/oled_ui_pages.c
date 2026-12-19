#include "oled_ui.h"
#include "oled_ui_internal.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "temp_sensor.h"
#include "wifi_manager.h"
#include "net_discovery.h"

#define ROW_H      8
#define VALUE_X    48          /* left edge of the value column (8 characters of label) */
#define COLS       21

const char *ui_state_short(void)
{
    if (!tracker_is_running()) return "STOPPED";
    switch (tracker_get_state()) {
    case TRK_CAL:    return "CALIB";
    case TRK_SCAN:   return "SCAN";
    case TRK_TRACK:  return "TRACK";
    case TRK_LOST:   return "LOST";
    case TRK_DETECT: return "WATCH";
    case TRK_ALERT:  return "ALERT";
    }
    return "?";
}

const char *ui_state_long(void)
{
    if (!tracker_is_running()) return "STOPPED";
    switch (tracker_get_state()) {
    case TRK_CAL:    return "CALIBRATING";
    case TRK_SCAN:   return "SCANNING";
    case TRK_TRACK:  return "TRACKING";
    case TRK_LOST:   return "TARGET LOST";
    case TRK_DETECT: return "WATCHING";
    case TRK_ALERT:  return "OBJECT FOUND";
    }
    return "?";
}

void ui_header(const char *title, int page_idx, int page_count)
{
    char right[8];
    snprintf(right, sizeof(right), "%d/%d", page_idx, page_count);
    ssd1306_text(2, 0, title, 1);
    ssd1306_text(SSD1306_W - 2 - ssd1306_text_width(right, 1), 0, right, 1);
    ssd1306_invert_rect(0, 0, SSD1306_W, ROW_H);
}

/* one "LABEL    value" line on text row `row` (0..7) */
static void row_kv(int row, const char *label, const char *value)
{
    ssd1306_text(0, row * ROW_H, label, 1);
    ssd1306_text(VALUE_X, row * ROW_H, value, 1);
}

void ui_info_draw(int page_idx, int page_count)
{
    char b[24];

    ui_header("INFO", page_idx, page_count);
    row_kv(1, "MODE", tracker_get_mode() == TRACKER_MODE_RADAR ? "RADAR" : "DETECT");
    row_kv(2, "STATE", ui_state_long());

    tracker_target_t t;
    if (tracker_is_running() && ui_target_get(&t)) {
        snprintf(b, sizeof(b), "%.0fCM %.0f^", (double)t.d, (double)t.a);
        row_kv(3, "TARGET", b);
        if (tracker_get_mode() == TRACKER_MODE_RADAR) {
            /* same maths as the web UI: radial speed and bearing speed combined */
            const float ar = t.a * 0.01745329252f, var = t.va * 0.01745329252f;
            const float vx = t.vd * cosf(ar) - t.d * var * sinf(ar);
            const float vy = t.vd * sinf(ar) + t.d * var * cosf(ar);
            snprintf(b, sizeof(b), "%.0fCM/S", (double)sqrtf(vx * vx + vy * vy));
        } else {
            snprintf(b, sizeof(b), "---");
        }
        row_kv(4, "SPEED", b);
    } else {
        row_kv(3, "TARGET", "---");
        row_kv(4, "SPEED", "---");
    }

    const temp_source_t src = temp_sensor_get_source();
    float live_t;
    const bool live = temp_sensor_get_live(&live_t);
    const char *src_txt = src == TEMP_SRC_MANUAL ? "MANUAL"
                        : !live                  ? "NO READ" : "LM35";
    snprintf(b, sizeof(b), "%.1fC %s", (double)temp_sensor_get_effective(), src_txt);
    row_kv(5, "TEMP", b);

    ssd1306_text(0, 7 * ROW_H, "OK RUN/STOP HOLD MENU", 1);
}

void ui_network_draw(int page_idx, int page_count)
{
    char b[COLS + 1];
    ui_header("NETWORK", page_idx, page_count);

    const net_mode_t m = wifi_mgr_mode();
    row_kv(1, "MODE", m == NET_STA ? "STATION" : (m == NET_AP ? "ACCESS POINT" : "OFFLINE"));

    snprintf(b, sizeof(b), "%.15s", wifi_mgr_ssid());
    row_kv(2, "WIFI", b);
    row_kv(3, "IP", wifi_mgr_ip());

    const char *host = net_discovery_host();
    row_kv(4, "HOST", host[0] ? host : "---");

    if (m == NET_AP) {
        ssd1306_text(0, 6 * ROW_H, "JOIN THE WIFI ABOVE,", 1);
        ssd1306_text(0, 7 * ROW_H, "THEN OPEN THE IP", 1);
    }
}
