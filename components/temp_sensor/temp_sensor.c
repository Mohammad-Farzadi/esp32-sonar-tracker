#include "temp_sensor.h"
#include <math.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "temp_drivers.h"

static const char *TAG = "temp";

#define TEMP_MIN_C   (-30.0f)
#define TEMP_MAX_C   (60.0f)
#define NOTIFY_DELTA 0.1f

static const char *const k_names[TEMP_SRC_COUNT] = { "manual", "lm35" };

static temp_sensor_config_t s_cfg;
static temp_sensor_cb_t     s_cb;
static TaskHandle_t         s_task;
static portMUX_TYPE         s_mux = portMUX_INITIALIZER_UNLOCKED;

/* shared state, guarded by s_mux */
static temp_source_t s_src = TEMP_SRC_MANUAL;
static float s_manual = 20.0f;
static float s_live_t;
static bool  s_live_ok;
static float s_effective = 20.0f;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* Recompute the effective temperature; fire the callback when it moved. */
static void update_effective(void)
{
    float eff, prev;
    portENTER_CRITICAL(&s_mux);
    eff = (s_src != TEMP_SRC_MANUAL && s_live_ok) ? s_live_t : s_manual;
    eff = clampf(eff, TEMP_MIN_C, TEMP_MAX_C);
    prev = s_effective;
    bool changed = fabsf(eff - prev) >= NOTIFY_DELTA;
    if (changed) s_effective = eff;
    portEXIT_CRITICAL(&s_mux);

    if (changed && s_cb) s_cb(eff);
}

static void read_active_source(void)
{
    temp_source_t src;
    portENTER_CRITICAL(&s_mux);
    src = s_src;
    portEXIT_CRITICAL(&s_mux);
    if (src == TEMP_SRC_MANUAL) return;

    float t = 0;
    esp_err_t r = lm35_read(s_cfg.lm35_gpio, &t);
    if (r == ESP_OK) t += s_cfg.lm35_offset_c;

    portENTER_CRITICAL(&s_mux);
    if (s_src == src) {                  /* source may have changed while we were reading */
        if (r == ESP_OK) { s_live_t = t; s_live_ok = true; }
        else             { s_live_ok = false; }
    }
    portEXIT_CRITICAL(&s_mux);

    if (r != ESP_OK) ESP_LOGW(TAG, "%s read failed: %s", k_names[src], esp_err_to_name(r));
    update_effective();
}

static void temp_task(void *arg)
{
    (void)arg;
    for (;;) {
        read_active_source();
        /* a source change wakes the task immediately */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(s_cfg.period_ms));
    }
}

esp_err_t temp_sensor_init(const temp_sensor_config_t *cfg)
{
    if (!cfg || s_task) return ESP_ERR_INVALID_STATE;
    s_cfg = *cfg;
    if (s_cfg.period_ms < 100) s_cfg.period_ms = 100;

    s_manual = clampf(cfg->default_manual_c, TEMP_MIN_C, TEMP_MAX_C);
    s_effective = s_manual;
    s_src = (cfg->default_source < TEMP_SRC_COUNT) ? cfg->default_source : TEMP_SRC_MANUAL;

    return xTaskCreate(temp_task, "temp", 5120, NULL, 3, &s_task) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void temp_sensor_set_callback(temp_sensor_cb_t cb) { s_cb = cb; }

void temp_sensor_set_source(temp_source_t src)
{
    if (src >= TEMP_SRC_COUNT) return;
    portENTER_CRITICAL(&s_mux);
    bool changed = (s_src != src);
    s_src = src;
    if (changed) s_live_ok = false;      /* forget the old sensor's value */
    portEXIT_CRITICAL(&s_mux);

    update_effective();                  /* falls back to manual until the first reading */
    if (changed && s_task) xTaskNotifyGive(s_task);
}

temp_source_t temp_sensor_get_source(void)
{
    portENTER_CRITICAL(&s_mux);
    temp_source_t s = s_src;
    portEXIT_CRITICAL(&s_mux);
    return s;
}

const char *temp_sensor_source_name(temp_source_t src)
{
    return src < TEMP_SRC_COUNT ? k_names[src] : "manual";
}

bool temp_sensor_source_from_name(const char *name, temp_source_t *out)
{
    if (!name) return false;
    for (int i = 0; i < TEMP_SRC_COUNT; i++) {
        if (strcmp(name, k_names[i]) == 0) { *out = (temp_source_t)i; return true; }
    }
    return false;
}

void temp_sensor_set_manual(float c)
{
    portENTER_CRITICAL(&s_mux);
    s_manual = clampf(c, TEMP_MIN_C, TEMP_MAX_C);
    portEXIT_CRITICAL(&s_mux);
    update_effective();
}

float temp_sensor_get_manual(void)
{
    portENTER_CRITICAL(&s_mux);
    float v = s_manual;
    portEXIT_CRITICAL(&s_mux);
    return v;
}

float temp_sensor_get_effective(void)
{
    portENTER_CRITICAL(&s_mux);
    float v = s_effective;
    portEXIT_CRITICAL(&s_mux);
    return v;
}

bool temp_sensor_get_live(float *temp_c)
{
    portENTER_CRITICAL(&s_mux);
    bool ok = (s_src != TEMP_SRC_MANUAL) && s_live_ok;
    float t = s_live_t;
    portEXIT_CRITICAL(&s_mux);
    if (!ok) return false;
    if (temp_c) *temp_c = t;
    return true;
}
