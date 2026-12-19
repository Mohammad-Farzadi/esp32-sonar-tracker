#include "app_events.h"
#include "app_settings.h"
#include "buzzer.h"
#include "oled_ui.h"
#include "rgb_led.h"
#include "temp_sensor.h"
#include "tracker.h"
#include "web_ui.h"

static tracker_state_t s_prev = TRK_CAL;

static void apply_led(tracker_state_t st, bool run)
{
    if (!run) { rgb_led_set_pattern(RGB_PAT_STOPPED); return; }
    switch (st) {
    case TRK_CAL:    rgb_led_set_pattern(RGB_PAT_CALIBRATING);  break;
    case TRK_SCAN:   rgb_led_set_pattern(RGB_PAT_SCANNING);     break;
    case TRK_TRACK:  rgb_led_set_pattern(RGB_PAT_TRACKING);     break;
    case TRK_LOST:   rgb_led_set_pattern(RGB_PAT_LOST);         break;
    case TRK_DETECT: rgb_led_set_pattern(RGB_PAT_DETECT_IDLE);  break;
    case TRK_ALERT:  rgb_led_set_pattern(RGB_PAT_DETECT_ALERT); break;
    }
}

/* ---------------- tracker events ---------------- */

static void on_state(void)
{
    tracker_state_t st = tracker_get_state();
    bool run = tracker_is_running();

    apply_led(st, run);

    if (run && st != s_prev) {
        if (s_prev == TRK_CAL && st == TRK_SCAN)            buzzer_event(BUZZER_EV_CAL_DONE);
        else if (st == TRK_TRACK)                           buzzer_event(BUZZER_EV_LOCK);
        else if (st == TRK_LOST && s_prev == TRK_TRACK)     buzzer_event(BUZZER_EV_LOST);
        else if (st == TRK_ALERT)                           buzzer_event(BUZZER_EV_DETECT);
    }
    if (!run || st != TRK_ALERT) buzzer_set_alarm_interval(0);

    s_prev = st;
    web_ui_publish_status();
}

static void on_point(int a, float d, bool ok, bool cand)
{
    web_ui_publish_point(a, d, ok, cand);
    oled_ui_push_point(a, d, ok, cand);
}

static void on_target(const tracker_target_t *t)
{
    web_ui_publish_target(t);
    oled_ui_push_target(t);

    /* detect mode: parking-sensor style beeping, faster when the object is closer */
    if (tracker_get_mode() == TRACKER_MODE_DETECT && t) {
        tracker_params_t p;
        tracker_params_get(&p);
        float r = t->d / (float)p.rng;
        if (r < 0.0f) r = 0.0f;
        if (r > 1.0f) r = 1.0f;
        buzzer_set_alarm_interval(100 + (int)(r * 800.0f));
    } else if (!t) {
        buzzer_set_alarm_interval(0);
    }
}

static void on_background(const float *bg)
{
    web_ui_publish_background(bg);
}

/* ---------------- temperature ---------------- */

/* The effective temperature (manual or sensor) always ends up in the tracker parameters. */
static void on_temperature(float effective_c)
{
    tracker_set_air_temp(effective_c);
    web_ui_publish_status();
}

/* ---------------- OLED menu ---------------- */

void app_events_oled_changed(bool persist)
{
    tracker_set_air_temp(temp_sensor_get_effective());
    if (persist) app_settings_save();
    web_ui_publish_status();
}

/* ---------------- public ---------------- */

void app_events_init(void)
{
    const tracker_events_t ev = {
        .on_state = on_state,
        .on_point = on_point,
        .on_target = on_target,
        .on_background = on_background,
    };
    tracker_set_events(&ev);

    temp_sensor_set_callback(on_temperature);
    tracker_set_air_temp(temp_sensor_get_effective());
}

void app_events_refresh(void)
{
    on_state();
}
