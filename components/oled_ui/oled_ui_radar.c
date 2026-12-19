#include "oled_ui.h"
#include "oled_ui_internal.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

/* Half-circle radar, 0 deg = right, 90 deg = straight ahead (same convention as the web UI). */
#define CX          64
#define CY          63
#define RAD         57
#define MAX_PTS     48
#define PT_NEW_MS   800
#define PT_FADE_MS  2500
#define BG_POLL_MS  1000

typedef struct {
    uint8_t  a;
    uint16_t d10;        /* distance in 0.1 cm */
    uint32_t t_ms;
    bool     cand;       /* moving candidate (radar mode) */
} pt_t;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static pt_t   s_pts[MAX_PTS];
static int    s_head;
static int    s_cur_a = 90;
static struct { bool valid; tracker_target_t t; } s_tgt;

static float    s_cos[181], s_sin[181];
static bool     s_trig_ready;
static uint16_t s_bg[181];                 /* cm, 0 = no wall at that angle */
static bool     s_bg_valid;
static int      s_bg_poll_ms;
static tracker_state_t s_prev_state = TRK_CAL;
static unsigned s_frame;

/* ---------------- data coming from the tracker task ---------------- */

void oled_ui_push_point(int angle, float dist, bool ok, bool candidate)
{
    if (angle < 0) angle = 0;
    if (angle > 180) angle = 180;
    portENTER_CRITICAL(&s_mux);
    s_cur_a = angle;
    if (ok && dist > 0.0f) {
        float d10 = dist * 10.0f;
        s_pts[s_head] = (pt_t){ .a = (uint8_t)angle, .d10 = (uint16_t)(d10 > 65000.0f ? 65000.0f : d10),
                                .t_ms = (uint32_t)ui_now_ms(), .cand = candidate };
        s_head = (s_head + 1) % MAX_PTS;
    }
    portEXIT_CRITICAL(&s_mux);
}

void oled_ui_push_target(const tracker_target_t *t)
{
    portENTER_CRITICAL(&s_mux);
    if (t) { s_tgt.valid = true; s_tgt.t = *t; }
    else   { s_tgt.valid = false; }
    portEXIT_CRITICAL(&s_mux);
}

bool ui_target_get(tracker_target_t *out)
{
    portENTER_CRITICAL(&s_mux);
    const bool v = s_tgt.valid;
    if (v) *out = s_tgt.t;
    portEXIT_CRITICAL(&s_mux);
    return v;
}

/* ---------------- drawing ---------------- */

static void trig_init(void)
{
    for (int a = 0; a <= 180; a++) {
        const float r = (float)a * 0.01745329252f;
        s_cos[a] = cosf(r);
        s_sin[a] = sinf(r);
    }
    s_trig_ready = true;
}

static void polar(int a, float r, int *x, int *y)
{
    if (a < 0) a = 0;
    if (a > 180) a = 180;
    *x = CX + (int)lroundf(r * s_cos[a]);
    *y = CY - (int)lroundf(r * s_sin[a]);
}

static void clear_data(void)
{
    portENTER_CRITICAL(&s_mux);
    memset(s_pts, 0, sizeof(s_pts));
    s_tgt.valid = false;
    portEXIT_CRITICAL(&s_mux);
    s_bg_valid = false;
}

static void refresh_background(const tracker_params_t *p, int now)
{
    if (tracker_get_mode() != TRACKER_MODE_RADAR || !tracker_bg_ready()) { s_bg_valid = false; return; }
    if (s_bg_valid && now - s_bg_poll_ms < BG_POLL_MS) return;
    float bg[181];
    if (!tracker_get_background(bg)) { s_bg_valid = false; return; }
    for (int a = 0; a <= 180; a++) {
        s_bg[a] = (bg[a] >= 999.0f || bg[a] > (float)p->rng) ? 0 : (uint16_t)lroundf(bg[a]);
    }
    s_bg_valid = true;
    s_bg_poll_ms = now;
}

static void draw_grid(void)
{
    for (int a = 0; a <= 180; a++) {                 /* outer ring */
        int x, y;
        polar(a, RAD, &x, &y);
        ssd1306_pixel(x, y, true);
        if (a % 3 == 0) { polar(a, RAD / 2, &x, &y); ssd1306_pixel(x, y, true); }   /* dotted half ring */
    }
    ssd1306_line(CX - RAD, CY, CX + RAD, CY, true);
    for (int a = 0; a <= 180; a += 30) {             /* bearing ticks */
        int x0, y0, x1, y1;
        polar(a, RAD, &x0, &y0);
        polar(a, RAD - 4, &x1, &y1);
        ssd1306_line(x0, y0, x1, y1, true);
    }
}

void ui_radar_draw(void)
{
    if (!s_trig_ready) trig_init();

    const int now = ui_now_ms();
    s_frame++;

    tracker_params_t p;
    tracker_params_get(&p);
    const tracker_state_t st = tracker_get_state();
    if (st == TRK_CAL && s_prev_state != TRK_CAL) clear_data();      /* new calibration */
    s_prev_state = st;
    refresh_background(&p, now);

    /* snapshot of the data written by the tracker task */
    pt_t pts[MAX_PTS];
    int cur_a;
    bool tv;
    tracker_target_t tg;
    portENTER_CRITICAL(&s_mux);
    memcpy(pts, s_pts, sizeof(pts));
    cur_a = s_cur_a;
    tv = s_tgt.valid;
    tg = s_tgt.t;
    portEXIT_CRITICAL(&s_mux);
    const float ta = tg.a, td = tg.d;
    const int tmiss = tg.miss;

    draw_grid();

    /* background map: the walls found during calibration */
    if (s_bg_valid) {
        int px = 0, py = 0;
        bool pen = false;
        for (int a = 0; a <= 180; a++) {
            if (s_bg[a] == 0) { pen = false; continue; }
            int x, y;
            polar(a, (float)s_bg[a] / (float)p.rng * RAD, &x, &y);
            if (pen) ssd1306_line(px, py, x, y, true); else ssd1306_pixel(x, y, true);
            px = x; py = y; pen = true;
        }
    }

    /* echoes, fading with age */
    for (int i = 0; i < MAX_PTS; i++) {
        if (pts[i].t_ms == 0) continue;
        const int age = now - (int)pts[i].t_ms;
        if (age < 0 || age > PT_FADE_MS) continue;
        float d = (float)pts[i].d10 / 10.0f;
        if (d > (float)p.rng) continue;
        int x, y;
        polar(pts[i].a, d / (float)p.rng * RAD, &x, &y);
        if (age < PT_NEW_MS || pts[i].cand) ssd1306_fill_rect(x, y, 2, 2, true);
        else                                ssd1306_pixel(x, y, true);
    }

    /* sweep line */
    if (tracker_is_running()) {
        int x, y;
        polar(cur_a, RAD, &x, &y);
        ssd1306_line(CX, CY, x, y, true);
    }

    /* tracked target: a box, blinking while the target is temporarily missing */
    char l1[16], l2[16];
    if (tv) {
        int x, y;
        polar((int)lroundf(ta), (td > (float)p.rng ? (float)p.rng : td) / (float)p.rng * RAD, &x, &y);
        if (tmiss == 0 || (s_frame & 4)) ssd1306_rect(x - 3, y - 3, 7, 7, true);
        snprintf(l2, sizeof(l2), "%.0fCM", (double)td);
    } else {
        snprintf(l2, sizeof(l2), "---");
    }

    /* corner texts (outside the half circle) */
    ssd1306_text(0, 0, ui_state_short(), 1);
    ssd1306_text(0, 9, l2, 1);
    snprintf(l1, sizeof(l1), "%dCM", p.rng);
    ssd1306_text(SSD1306_W - ssd1306_text_width(l1, 1), 0, l1, 1);
    if (tv) snprintf(l1, sizeof(l1), "%.0f^", (double)ta); else snprintf(l1, sizeof(l1), "---");
    ssd1306_text(SSD1306_W - ssd1306_text_width(l1, 1), 9, l1, 1);
}
