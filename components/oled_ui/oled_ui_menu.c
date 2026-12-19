#include "oled_ui.h"
#include "oled_ui_internal.h"
#include <stdio.h>
#include <string.h>
#include "buzzer.h"
#include "rgb_led.h"
#include "temp_sensor.h"

/* Settings menu: a table of items, each with a value formatter and a step function.
 *   ACTION  runs once on OK
 *   CYCLE   OK steps to the next value (on/off, mode, temperature source ...)
 *   NUMBER  OK starts editing, PREV / NEXT change the value, OK confirms */

typedef enum { K_ACTION, K_CYCLE, K_NUMBER } kind_t;

typedef struct {
    const char *label;
    kind_t      kind;
    void      (*value)(char *buf, size_t n);   /* current value as text (CYCLE, NUMBER) */
    void      (*step)(int dir);                /* dir = +1 / -1 (times the repeat multiplier) */
    bool      (*visible)(void);                /* NULL = always shown */
    bool        persist;                       /* store the change in NVS */
    int         repeat_mult;                   /* NUMBER: step multiplier while a button is held */
    const char *toast;                         /* ACTION: message shown after running */
} item_t;

#define MAX_ITEMS  16
#define TOAST_MS   1500

static bool s_active, s_editing;
static int  s_cursor;
static char s_toast[22];
static int  s_toast_until_ms;

/* ---------------- items ---------------- */

static bool radar_only(void) { return tracker_get_mode() == TRACKER_MODE_RADAR; }

static void v_run(char *b, size_t n)  { snprintf(b, n, "%s", tracker_is_running() ? "ON" : "OFF"); }
static void s_run(int d)              { (void)d; if (tracker_is_running()) tracker_stop(); else tracker_start(); }

static void v_mode(char *b, size_t n) { snprintf(b, n, "%s", tracker_get_mode() == TRACKER_MODE_RADAR ? "RADAR" : "DETECT"); }
static void s_mode(int d)             { (void)d; tracker_set_mode(tracker_get_mode() == TRACKER_MODE_RADAR ? TRACKER_MODE_DETECT : TRACKER_MODE_RADAR); }

static void s_recal(int d)            { (void)d; tracker_recal(); }

static void v_range(char *b, size_t n)     { tracker_params_t p; tracker_params_get(&p); snprintf(b, n, "%dCM", p.rng); }
static void s_range(int d)                 { tracker_params_t p; tracker_params_get(&p); p.rng += d * 50; tracker_params_set(&p); }

static void v_thr(char *b, size_t n)       { tracker_params_t p; tracker_params_get(&p); snprintf(b, n, "%.0fCM", (double)p.thr); }
static void s_thr(int d)                   { tracker_params_t p; tracker_params_get(&p); p.thr += (float)d; tracker_params_set(&p); }

static void v_tol(char *b, size_t n)       { tracker_params_t p; tracker_params_get(&p); snprintf(b, n, "%.0fCM", (double)p.gate); }
static void s_tol(int d)                   { tracker_params_t p; tracker_params_get(&p); p.gate += (float)d; tracker_params_set(&p); }

static void v_step(char *b, size_t n)      { tracker_params_t p; tracker_params_get(&p); snprintf(b, n, "%d^", p.step); }
static void s_step(int d)                  { tracker_params_t p; tracker_params_get(&p); p.step += d; tracker_params_set(&p); }

static void v_tsrc(char *b, size_t n)
{
    const char *name = temp_sensor_source_name(temp_sensor_get_source());
    size_t i = 0;
    for (; name[i] && i + 1 < n; i++) b[i] = (char)((name[i] >= 'a' && name[i] <= 'z') ? name[i] - 32 : name[i]);
    b[i] = 0;
}
static void s_tsrc(int d)
{
    (void)d;
    temp_sensor_set_source((temp_source_t)((temp_sensor_get_source() + 1) % TEMP_SRC_COUNT));
}

static void v_tman(char *b, size_t n)      { snprintf(b, n, "%.1fC", (double)temp_sensor_get_manual()); }
static void s_tman(int d)                  { temp_sensor_set_manual(temp_sensor_get_manual() + 0.5f * (float)d); }

static void v_sound(char *b, size_t n)     { snprintf(b, n, "%s", buzzer_is_muted() ? "OFF" : "ON"); }
static void s_sound(int d)                 { (void)d; buzzer_set_mute(!buzzer_is_muted()); }

static void v_led(char *b, size_t n)       { snprintf(b, n, "%s", rgb_led_is_enabled() ? "ON" : "OFF"); }
static void s_led(int d)                   { (void)d; rgb_led_set_enabled(!rgb_led_is_enabled()); }

static const int k_sleep_s[] = { 0, 30, 60, 120 };
static void v_sleep(char *b, size_t n)
{
    const int s = oled_ui_get_sleep_s();
    if (s == 0) snprintf(b, n, "NEVER"); else snprintf(b, n, "%dS", s);
}
static void s_sleep(int d)
{
    (void)d;
    const int cur = oled_ui_get_sleep_s();
    int next = k_sleep_s[0];
    for (size_t i = 0; i < sizeof(k_sleep_s) / sizeof(k_sleep_s[0]); i++) {
        if (k_sleep_s[i] == cur) { next = k_sleep_s[(i + 1) % (sizeof(k_sleep_s) / sizeof(k_sleep_s[0]))]; break; }
    }
    oled_ui_set_sleep_s(next);
}

static void s_exit(int d)                  { (void)d; s_active = false; }

static const item_t k_items[] = {
    { "RUN",         K_CYCLE,  v_run,   s_run,   NULL,       false, 1, NULL },
    { "MODE",        K_CYCLE,  v_mode,  s_mode,  NULL,       true,  1, NULL },
    { "RECALIBRATE", K_ACTION, NULL,    s_recal, radar_only, false, 1, "RECALIBRATING..." },
    { "RANGE",       K_NUMBER, v_range, s_range, NULL,       true,  1, NULL },
    { "THRESHOLD",   K_NUMBER, v_thr,   s_thr,   radar_only, true,  3, NULL },
    { "TOLERANCE",   K_NUMBER, v_tol,   s_tol,   NULL,       true,  3, NULL },
    { "SCAN STEP",   K_NUMBER, v_step,  s_step,  NULL,       true,  1, NULL },
    { "TEMP SOURCE", K_CYCLE,  v_tsrc,  s_tsrc,  NULL,       true,  1, NULL },
    { "MANUAL TEMP", K_NUMBER, v_tman,  s_tman,  NULL,       true,  4, NULL },
    { "SOUND",       K_CYCLE,  v_sound, s_sound, NULL,       true,  1, NULL },
    { "LED",         K_CYCLE,  v_led,   s_led,   NULL,       true,  1, NULL },
    { "DISPLAY OFF", K_CYCLE,  v_sleep, s_sleep, NULL,       true,  1, NULL },
    { "EXIT MENU",   K_ACTION, NULL,    s_exit,  NULL,       false, 1, NULL },
};
#define ITEM_COUNT ((int)(sizeof(k_items) / sizeof(k_items[0])))

/* indexes of the items that are currently visible */
static int visible_items(int out[MAX_ITEMS])
{
    int n = 0;
    for (int i = 0; i < ITEM_COUNT && n < MAX_ITEMS; i++) {
        if (!k_items[i].visible || k_items[i].visible()) out[n++] = i;
    }
    return n;
}

/* ---------------- input ---------------- */

bool ui_menu_active(void) { return s_active; }

void ui_menu_open(void)
{
    s_active = true;
    s_editing = false;
    s_cursor = 0;
    s_toast[0] = 0;
}

static void end_edit(const item_t *it)
{
    s_editing = false;
    ui_notify_change(it->persist);
}

void ui_menu_handle(const button_event_t *ev)
{
    int vis[MAX_ITEMS];
    const int n = visible_items(vis);
    if (s_cursor >= n) s_cursor = n - 1;
    if (s_cursor < 0) s_cursor = 0;
    const item_t *it = &k_items[vis[s_cursor]];

    const bool click  = ev->type == BTN_EVT_CLICK;
    const bool repeat = ev->type == BTN_EVT_REPEAT;

    if (ev->id == BTN_OK && ev->type == BTN_EVT_LONG) {      /* hold OK: finish editing / leave the menu */
        if (s_editing) end_edit(it); else s_active = false;
        return;
    }

    if (s_editing) {
        if ((click || repeat) && (ev->id == BTN_PREV || ev->id == BTN_NEXT)) {
            const int dir = ev->id == BTN_NEXT ? 1 : -1;
            it->step(dir * (repeat ? it->repeat_mult : 1));
        } else if (click && ev->id == BTN_OK) {
            end_edit(it);
        }
        return;
    }

    if ((click || repeat) && ev->id == BTN_PREV) { s_cursor = (s_cursor + n - 1) % n; return; }
    if ((click || repeat) && ev->id == BTN_NEXT) { s_cursor = (s_cursor + 1) % n;     return; }

    if (click && ev->id == BTN_OK) {
        switch (it->kind) {
        case K_NUMBER:
            s_editing = true;
            break;
        case K_CYCLE:
            it->step(1);
            ui_notify_change(it->persist);
            break;
        case K_ACTION:
            it->step(1);
            if (it->toast) {
                snprintf(s_toast, sizeof(s_toast), "%s", it->toast);
                s_toast_until_ms = ui_now_ms() + TOAST_MS;
            }
            ui_notify_change(it->persist);
            break;
        }
    }
}

/* ---------------- drawing ---------------- */

void ui_menu_draw(void)
{
    int vis[MAX_ITEMS];
    const int n = visible_items(vis);
    if (s_cursor >= n) s_cursor = n - 1;
    if (s_cursor < 0) s_cursor = 0;

    ui_header("MENU", s_cursor + 1, n);

    const int rows = 7;
    int first = s_cursor <= 3 ? 0 : s_cursor - 3;
    if (first > n - rows) first = n - rows;
    if (first < 0) first = 0;

    for (int r = 0; r < rows && first + r < n; r++) {
        const item_t *it = &k_items[vis[first + r]];
        const int y = (r + 1) * 8;
        const bool sel = (first + r == s_cursor);

        if (sel) ssd1306_text(0, y, ">", 1);
        ssd1306_text(8, y, it->label, 1);
        if (it->value) {
            char v[16];
            it->value(v, sizeof(v));
            ssd1306_text(SSD1306_W - 2 - ssd1306_text_width(v, 1), y, v, 1);
        }
        if (sel && s_editing) ssd1306_invert_rect(0, y, SSD1306_W, 8);   /* editing: inverted row */
    }

    if (s_toast[0] && ui_now_ms() < s_toast_until_ms) {
        ssd1306_fill_rect(0, 56, SSD1306_W, 8, false);
        ssd1306_text(2, 56, s_toast, 1);
        ssd1306_invert_rect(0, 56, SSD1306_W, 8);
    }
}
