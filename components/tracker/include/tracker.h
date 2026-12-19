#pragma once
#include <stdbool.h>

typedef enum {
    TRACKER_MODE_RADAR = 0,   /* calibrate background -> scan -> track a moving target */
    TRACKER_MODE_DETECT,      /* open-space object detection only (no background, no tracking) */
} tracker_mode_t;

typedef enum {
    TRK_CAL = 0,   /* building the background map          (radar)  */
    TRK_SCAN,      /* sweeping, looking for a moving target (radar)  */
    TRK_TRACK,     /* following the target                  (radar)  */
    TRK_LOST,      /* rescanning from the last angle        (radar)  */
    TRK_DETECT,    /* sweeping, nothing in range            (detect) */
    TRK_ALERT,     /* object present                        (detect) */
} tracker_state_t;

typedef struct {
    float thr;      /* radar: detect threshold vs background, cm */
    float gate;     /* radar: tracking gate; detect: max distance jump between confirming readings, cm */
    float temp;     /* air temperature used for compensation, C (fed by temp_sensor) */
    float off;      /* distance offset, cm */
    int   sw;       /* radar: tracking window half-width, deg */
    int   step;     /* scan / calibration / detect step, deg */
    int   tstep;    /* tracking step, deg */
    int   rng;      /* max range, cm */
    int   lost;     /* radar: sweeps without detection before LOST */
    int   settle;   /* servo settle per step, ms */
} tracker_params_t;

typedef struct {
    float a, d;     /* angle (deg), distance (cm); 0 deg = right, 90 = straight ahead */
    float va, vd;   /* velocity: deg/s, cm/s (0 in detect mode) */
    int   miss;     /* consecutive sweeps without a detection (radar) */
} tracker_target_t;

/* Callbacks run in the tracker task: keep them short. Any pointer may be NULL. */
typedef struct {
    void (*on_state)(void);                                   /* state / run / mode changed */
    void (*on_point)(int angle, float dist, bool ok, bool candidate);
    void (*on_target)(const tracker_target_t *t);             /* NULL = no target */
    void (*on_background)(const float *bg181);                /* new background map ready */
} tracker_events_t;

void tracker_init(const tracker_params_t *defaults, tracker_mode_t mode);
void tracker_set_events(const tracker_events_t *ev);
void tracker_start_task(void);

/* control (thread-safe, non-blocking) */
void tracker_start(void);
void tracker_stop(void);
void tracker_recal(void);                    /* radar mode only */
void tracker_set_mode(tracker_mode_t m);
bool tracker_manual_angle(int deg);          /* false if scanning is running */

/* parameters are clamped to sane ranges by tracker_params_set() */
void tracker_params_get(tracker_params_t *out);
void tracker_params_set(const tracker_params_t *in);
void tracker_set_air_temp(float temp_c);     /* atomic update of params.temp only (used by temp_sensor glue) */

/* state */
tracker_state_t tracker_get_state(void);
tracker_mode_t  tracker_get_mode(void);
bool            tracker_is_running(void);
const char     *tracker_state_name(void);    /* "stop","cal","scan","track","lost","detect","alert" */
const char     *tracker_mode_name(tracker_mode_t m);   /* "radar","detect" */
bool            tracker_bg_ready(void);
bool            tracker_get_background(float out181[181]);   /* false if not ready */
