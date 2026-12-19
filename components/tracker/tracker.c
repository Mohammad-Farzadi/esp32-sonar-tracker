#include "tracker.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "servo_ctrl.h"
#include "sonar_sensor.h"

static const char *TAG = "tracker";

/* ---- compile-time tuning ---- */
#define RADAR_SAMPLES       3       /* median of 3 per angle in radar mode          */
#define DETECT_SAMPLES      1       /* single reading per angle in detect mode      */
#define SCAN_CONFIRM        2       /* consecutive candidate readings to lock       */
#define DETECT_CONFIRM      2       /* consecutive hits to declare an object        */
#define DETECT_HOLD_MS      2000    /* object stays "present" this long after last hit */
#define DETECT_MIN_CM       5.0f    /* ignore echoes closer than this               */
#define TRK_ALPHA_A         0.60f   /* alpha-beta filter, angle                     */
#define TRK_BETA_A          0.15f
#define TRK_ALPHA_D         0.60f   /* alpha-beta filter, distance                  */
#define TRK_BETA_D          0.15f
#define TRK_CLUSTER_CM      3.0f    /* readings within this of the closest form the target face */
#define TRK_MAX_VA          60.0f   /* deg/s clamp  */
#define TRK_MAX_VD          150.0f  /* cm/s clamp   */
#define TRK_MISS_VEL_DECAY  0.5f
#define BG_FAR_CM           1000.0f /* background value for "no echo" */

/* ---- state ---- */
static tracker_params_t s_p;
static portMUX_TYPE s_pmux = portMUX_INITIALIZER_UNLOCKED;
static tracker_events_t s_ev;

static volatile bool            s_running = true;
static volatile bool            s_cmd_recal;
static volatile bool            s_bg_ready;
static volatile int             s_manual = -1;
static volatile tracker_state_t s_state = TRK_CAL;
static volatile tracker_mode_t  s_mode = TRACKER_MODE_RADAR;
static volatile bool            s_mode_dirty;

static float s_bg[181];

static tracker_target_t s_tgt;
static bool   s_tgt_valid;
static double s_tgt_t;                 /* time of last filter update, s */
static float  s_pred_a, s_pred_d;
static float  s_pass_dur = 1.5f;
static int    s_trk_dir = 1;

static int    s_scan_angle, s_scan_dir = 1;
static int    s_conf_n;
static float  s_conf_asum, s_conf_dsum, s_conf_dlast;
static int64_t s_last_hit_us;

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline int   clampi(int v, int lo, int hi)       { return v < lo ? lo : (v > hi ? hi : v); }

/* ---------------- parameters ---------------- */
static void sanitize(tracker_params_t *p)
{
    p->thr    = clampf(p->thr, 3.0f, 100.0f);
    p->gate   = clampf(p->gate, 5.0f, 100.0f);
    p->temp   = clampf(p->temp, -30.0f, 60.0f);
    p->off    = clampf(p->off, -20.0f, 20.0f);
    p->sw     = clampi(p->sw, 3, 45);
    p->step   = clampi(p->step, 1, 10);
    p->tstep  = clampi(p->tstep, 1, 10);
    p->rng    = clampi(p->rng, 50, 450);
    p->lost   = clampi(p->lost, 1, 30);
    p->settle = clampi(p->settle, 10, 300);
}

void tracker_params_get(tracker_params_t *out)
{
    portENTER_CRITICAL(&s_pmux);
    *out = s_p;
    portEXIT_CRITICAL(&s_pmux);
}

void tracker_params_set(const tracker_params_t *in)
{
    tracker_params_t p = *in;
    sanitize(&p);
    portENTER_CRITICAL(&s_pmux);
    s_p = p;
    portEXIT_CRITICAL(&s_pmux);
}

void tracker_set_air_temp(float temp_c)
{
    portENTER_CRITICAL(&s_pmux);
    s_p.temp = clampf(temp_c, -30.0f, 60.0f);
    portEXIT_CRITICAL(&s_pmux);
}

/* ---------------- small helpers ---------------- */
static void set_state(tracker_state_t s)
{
    s_state = s;
    if (s_ev.on_state) s_ev.on_state();
}

static void emit_target(void)
{
    if (s_ev.on_target) s_ev.on_target(s_tgt_valid ? &s_tgt : NULL);
}

static void emit_point(int a, float d, bool ok, bool cand)
{
    if (s_ev.on_point) s_ev.on_point(a, ok ? d : 0.0f, ok, cand);
}

static inline bool abort_requested(void) { return !s_running || s_cmd_recal; }

static void conf_reset(void)
{
    s_conf_n = 0;
    s_conf_asum = s_conf_dsum = s_conf_dlast = 0.0f;
}

/* One angle: servo to `a`, median of `samples` readings. apply_range rejects echoes beyond max range. */
static bool measure_at(int a, int samples, bool apply_range, float *d)
{
    tracker_params_t p;
    tracker_params_get(&p);
    servo_move(a, p.settle);
    float v;
    if (!sonar_sensor_measure(samples, p.temp, p.off, &v)) return false;
    if (apply_range && v > (float)p.rng) return false;
    *d = v;
    return true;
}

/* ping-pong 0-180-0; returns true when an edge was reached and the direction flipped */
static bool scan_advance(int step)
{
    int next = clampi(s_scan_angle + s_scan_dir * step, 0, 180);
    s_scan_angle = next;
    if (next == 180 && s_scan_dir > 0) { s_scan_dir = -1; return true; }
    if (next == 0 && s_scan_dir < 0)   { s_scan_dir = 1;  return true; }
    return false;
}

/* ---------------- RADAR: calibrate ---------------- */
static bool run_calibration(void)
{
    tracker_params_t p;
    tracker_params_get(&p);

    s_bg_ready = false;
    s_tgt_valid = false;
    emit_target();

    float raw[181];
    for (int i = 0; i <= 180; i++) raw[i] = -1.0f;

    int a = 0;
    for (;;) {
        if (abort_requested()) return false;
        float d = 0.0f;
        bool ok = measure_at(a, RADAR_SAMPLES, false, &d);
        raw[a] = ok ? d : BG_FAR_CM;
        emit_point(a, d, ok, false);
        if (a >= 180) break;
        a = clampi(a + p.step, 0, 180);
    }

    for (int i = 0; i <= 180; i++) {            /* nearest sampled angle fills the gaps */
        for (int k = 0; k <= 180; k++) {
            if (i - k >= 0 && raw[i - k] >= 0.0f) { s_bg[i] = raw[i - k]; break; }
            if (i + k <= 180 && raw[i + k] >= 0.0f) { s_bg[i] = raw[i + k]; break; }
        }
    }
    s_bg_ready = true;
    if (s_ev.on_background) s_ev.on_background(s_bg);
    return true;
}

/* ---------------- RADAR: scan / lost ---------------- */
static void lock_target(float a, float d)
{
    s_tgt.a = a; s_tgt.d = d; s_tgt.va = 0; s_tgt.vd = 0; s_tgt.miss = 0;
    s_tgt_valid = true;
    s_tgt_t = (double)esp_timer_get_time() * 1e-6;
    s_pred_a = a; s_pred_d = d;
    s_pass_dur = 1.5f;
    s_trk_dir = 1;
    conf_reset();
    set_state(TRK_TRACK);
    emit_target();
    ESP_LOGI(TAG, "target locked: a=%.1f d=%.1f", (double)a, (double)d);
}

static void enter_lost(void)
{
    ESP_LOGI(TAG, "target lost, rescanning from %.0f deg", (double)s_tgt.a);
    s_tgt_valid = false;
    emit_target();
    s_scan_angle = clampi((int)lroundf(s_tgt.a), 0, 180);
    if (s_tgt.va < -0.5f) s_scan_dir = -1;
    else if (s_tgt.va > 0.5f) s_scan_dir = 1;
    conf_reset();
    set_state(TRK_LOST);
}

static void scan_step(void)
{
    tracker_params_t p;
    tracker_params_get(&p);

    int a = s_scan_angle;
    float d = 0.0f;
    bool ok = measure_at(a, RADAR_SAMPLES, true, &d);
    bool cand = ok && s_bg_ready && (s_bg[a] - d) > p.thr;
    emit_point(a, d, ok, cand);

    if (cand) {
        if (s_conf_n > 0 && fabsf(d - s_conf_dlast) > p.gate) conf_reset();
        s_conf_n++;
        s_conf_asum += (float)a;
        s_conf_dsum += d;
        s_conf_dlast = d;
        if (s_conf_n >= SCAN_CONFIRM) {
            lock_target(s_conf_asum / (float)s_conf_n, s_conf_dsum / (float)s_conf_n);
            return;
        }
    } else {
        conf_reset();
    }

    if (scan_advance(p.step) && s_state == TRK_LOST) set_state(TRK_SCAN);
}

/* ---------------- RADAR: track ---------------- */
static void track_pass(void)
{
    tracker_params_t p;
    tracker_params_get(&p);

    int center = (int)lroundf(s_pred_a);
    int lo = clampi(center - p.sw, 0, 180);
    int hi = clampi(center + p.sw, 0, 180);

    int ang[181];
    int n = 0;
    for (int a = lo; a <= hi && n < 181; a += p.tstep) ang[n++] = a;
    if (n == 0) ang[n++] = clampi(center, 0, 180);
    if (s_trk_dir < 0) {
        for (int i = 0; i < n / 2; i++) { int t = ang[i]; ang[i] = ang[n - 1 - i]; ang[n - 1 - i] = t; }
    }

    int   ca[181];
    float cd[181];
    int   nc = 0;

    int64_t t0 = esp_timer_get_time();
    for (int i = 0; i < n; i++) {
        if (abort_requested()) return;
        float d = 0.0f;
        bool ok = measure_at(ang[i], RADAR_SAMPLES, true, &d);
        bool in_gate = ok && fabsf(d - s_pred_d) <= p.gate;
        emit_point(ang[i], d, ok, in_gate);
        if (in_gate) { ca[nc] = ang[i]; cd[nc] = d; nc++; }
    }
    int64_t t1 = esp_timer_get_time();
    s_trk_dir = -s_trk_dir;

    double tm = ((double)t0 + (double)t1) * 0.5e-6;
    float dt = clampf((float)(tm - s_tgt_t), 0.1f, 10.0f);
    float pa = s_tgt.a + s_tgt.va * dt;
    float pd = s_tgt.d + s_tgt.vd * dt;

    if (nc > 0) {
        /* best reading = closest inside the gate; refine with the cluster of readings near it */
        int best = 0;
        for (int i = 1; i < nc; i++) if (cd[i] < cd[best]) best = i;
        float sa = 0, sd = 0;
        int m = 0;
        for (int i = 0; i < nc; i++) {
            if (cd[i] <= cd[best] + TRK_CLUSTER_CM) { sa += (float)ca[i]; sd += cd[i]; m++; }
        }
        float ra = sa / (float)m - pa;
        float rd = sd / (float)m - pd;
        s_tgt.a  = pa + TRK_ALPHA_A * ra;
        s_tgt.va = clampf(s_tgt.va + TRK_BETA_A * ra / dt, -TRK_MAX_VA, TRK_MAX_VA);
        s_tgt.d  = pd + TRK_ALPHA_D * rd;
        s_tgt.vd = clampf(s_tgt.vd + TRK_BETA_D * rd / dt, -TRK_MAX_VD, TRK_MAX_VD);
        s_tgt.miss = 0;
    } else {
        s_tgt.a = pa;
        s_tgt.d = pd;
        s_tgt.va *= TRK_MISS_VEL_DECAY;
        s_tgt.vd *= TRK_MISS_VEL_DECAY;
        s_tgt.miss++;
    }
    s_tgt.a = clampf(s_tgt.a, 0.0f, 180.0f);
    s_tgt.d = clampf(s_tgt.d, 2.0f, (float)p.rng);
    s_tgt_t = tm;
    s_pass_dur = clampf((float)(t1 - t0) * 1e-6f, 0.3f, 10.0f);

    s_pred_a = clampf(s_tgt.a + s_tgt.va * s_pass_dur, 0.0f, 180.0f);
    s_pred_d = clampf(s_tgt.d + s_tgt.vd * s_pass_dur, 2.0f, (float)p.rng);

    emit_target();
    if (s_tgt.miss >= p.lost) enter_lost();
}

/* ---------------- DETECT mode ---------------- */
static void detect_step(void)
{
    tracker_params_t p;
    tracker_params_get(&p);

    int a = s_scan_angle;
    float d = 0.0f;
    bool ok = measure_at(a, DETECT_SAMPLES, true, &d) && d >= DETECT_MIN_CM;
    emit_point(a, d, ok, ok);

    int64_t now = esp_timer_get_time();
    if (ok) {
        if (s_conf_n > 0 && fabsf(d - s_conf_dlast) > p.gate) s_conf_n = 0;
        s_conf_n++;
        s_conf_dlast = d;
        if (s_conf_n >= DETECT_CONFIRM) {
            s_tgt.a = (float)a; s_tgt.d = d; s_tgt.va = 0; s_tgt.vd = 0; s_tgt.miss = 0;
            s_tgt_valid = true;
            s_last_hit_us = now;
            if (s_state == TRK_DETECT) set_state(TRK_ALERT);
            emit_target();
        }
    } else {
        s_conf_n = 0;
    }

    if (s_state == TRK_ALERT && now - s_last_hit_us > (int64_t)DETECT_HOLD_MS * 1000) {
        s_tgt_valid = false;
        emit_target();
        set_state(TRK_DETECT);
    }
    scan_advance(p.step);
}

/* ---------------- task ---------------- */
static void tracker_task(void *arg)
{
    (void)arg;
    servo_move(0, 100);

    for (;;) {
        if (s_mode_dirty) {
            s_mode_dirty = false;
            s_tgt_valid = false;
            emit_target();
            conf_reset();
            if (s_mode == TRACKER_MODE_RADAR) set_state(s_bg_ready ? TRK_SCAN : TRK_CAL);
            else                              set_state(TRK_DETECT);
        }

        if (!s_running) {
            int ma = s_manual;
            if (ma >= 0) {
                s_manual = -1;
                float d = 0.0f;
                bool ok = measure_at(ma, RADAR_SAMPLES, true, &d);
                emit_point(ma, d, ok, false);
            } else {
                vTaskDelay(pdMS_TO_TICKS(30));
            }
            continue;
        }

        if (s_cmd_recal) {
            s_cmd_recal = false;
            s_tgt_valid = false;
            conf_reset();
            set_state(TRK_CAL);
        }

        switch (s_state) {
        case TRK_CAL:
            if (run_calibration()) {
                s_scan_angle = 180;
                s_scan_dir = -1;
                conf_reset();
                set_state(TRK_SCAN);
            }
            break;
        case TRK_SCAN:
        case TRK_LOST:   scan_step();   break;
        case TRK_TRACK:  track_pass();  break;
        case TRK_DETECT:
        case TRK_ALERT:  detect_step(); break;
        }
    }
}

/* ---------------- public API ---------------- */
void tracker_init(const tracker_params_t *defaults, tracker_mode_t mode)
{
    tracker_params_set(defaults);
    s_mode = mode;
    s_state = (mode == TRACKER_MODE_RADAR) ? TRK_CAL : TRK_DETECT;
}

void tracker_set_events(const tracker_events_t *ev) { s_ev = *ev; }

void tracker_start_task(void)
{
    xTaskCreate(tracker_task, "tracker", 8192, NULL, 5, NULL);
}

void tracker_start(void)
{
    if (s_running) return;
    if (s_mode == TRACKER_MODE_RADAR && !s_bg_ready) s_state = TRK_CAL;
    s_running = true;
    if (s_ev.on_state) s_ev.on_state();
}

void tracker_stop(void)
{
    if (!s_running) return;
    s_running = false;
    if (s_ev.on_state) s_ev.on_state();
}

void tracker_recal(void)
{
    if (s_mode != TRACKER_MODE_RADAR) return;
    s_bg_ready = false;
    s_cmd_recal = true;
    s_running = true;
    if (s_ev.on_state) s_ev.on_state();
}

void tracker_set_mode(tracker_mode_t m)
{
    if (m == s_mode) return;
    s_mode = m;
    s_mode_dirty = true;
}

bool tracker_manual_angle(int deg)
{
    if (s_running) return false;
    s_manual = clampi(deg, 0, 180);
    return true;
}

tracker_state_t tracker_get_state(void) { return s_state; }
tracker_mode_t  tracker_get_mode(void)  { return s_mode; }
bool tracker_is_running(void)           { return s_running; }
bool tracker_bg_ready(void)             { return s_bg_ready; }

const char *tracker_state_name(void)
{
    if (!s_running) return "stop";
    switch (s_state) {
    case TRK_CAL:    return "cal";
    case TRK_SCAN:   return "scan";
    case TRK_TRACK:  return "track";
    case TRK_LOST:   return "lost";
    case TRK_DETECT: return "detect";
    case TRK_ALERT:  return "alert";
    }
    return "scan";
}

const char *tracker_mode_name(tracker_mode_t m) { return m == TRACKER_MODE_DETECT ? "detect" : "radar"; }

bool tracker_get_background(float out181[181])
{
    if (!s_bg_ready) return false;
    memcpy(out181, s_bg, sizeof(s_bg));
    return true;
}
