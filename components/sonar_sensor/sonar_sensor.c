#include "sonar_sensor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"
#include "soc/soc.h"
#include "soc/gpio_reg.h"

#define TRIGGER_PULSE_US    10
#define ECHO_MIN_US         116
#define ECHO_MAX_US         26500
#define ECHO_TIMEOUT_MS     80
#define MIN_TRIGGER_GAP_US  60000
#define MAX_SAMPLES         5

static int  s_trig;
static uint32_t s_echo_mask;
static SemaphoreHandle_t s_echo_sem;
static SemaphoreHandle_t s_mtx;

static volatile int64_t s_t_rise, s_t_fall;
static volatile bool    s_rise_seen, s_armed;
static int64_t          s_last_trig_us;

/* Minimal IRAM-safe ISR: timestamp edges, give the semaphore on the falling edge. */
static void IRAM_ATTR echo_isr(void *arg)
{
    (void)arg;
    int64_t now = esp_timer_get_time();
    bool level = (REG_READ(GPIO_IN_REG) & s_echo_mask) != 0;

    if (level) {
        s_t_rise = now;
        s_rise_seen = true;
    } else if (s_armed && s_rise_seen) {
        s_t_fall = now;
        s_armed = false;
        BaseType_t hp = pdFALSE;
        xSemaphoreGiveFromISR(s_echo_sem, &hp);
        if (hp) portYIELD_FROM_ISR();
    }
}

esp_err_t sonar_sensor_init(const sonar_sensor_config_t *cfg)
{
    s_trig = cfg->trig_gpio;
    s_echo_mask = 1U << cfg->echo_gpio;
    s_echo_sem = xSemaphoreCreateBinary();
    s_mtx = xSemaphoreCreateMutex();
    if (!s_echo_sem || !s_mtx) return ESP_ERR_NO_MEM;

    gpio_config_t trig = {
        .pin_bit_mask = 1ULL << cfg->trig_gpio,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t r = gpio_config(&trig);
    if (r != ESP_OK) return r;
    gpio_set_level(s_trig, 0);

    gpio_config_t echo = {
        .pin_bit_mask = 1ULL << cfg->echo_gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    r = gpio_config(&echo);
    if (r != ESP_OK) return r;

    r = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
    if (r != ESP_OK && r != ESP_ERR_INVALID_STATE) return r;
    return gpio_isr_handler_add(cfg->echo_gpio, echo_isr, NULL);
}

static bool read_once(float temp_c, float offset_cm, float *cm)
{
    int64_t gap = esp_timer_get_time() - s_last_trig_us;
    if (gap < MIN_TRIGGER_GAP_US) {
        int64_t wait = MIN_TRIGGER_GAP_US - gap;
        if (wait >= 1000) vTaskDelay(pdMS_TO_TICKS((wait + 999) / 1000));
        else esp_rom_delay_us((uint32_t)wait);
    }

    (void)xSemaphoreTake(s_echo_sem, 0);
    s_rise_seen = false;
    s_armed = true;

    s_last_trig_us = esp_timer_get_time();
    gpio_set_level(s_trig, 1);
    esp_rom_delay_us(TRIGGER_PULSE_US);
    gpio_set_level(s_trig, 0);

    if (xSemaphoreTake(s_echo_sem, pdMS_TO_TICKS(ECHO_TIMEOUT_MS)) != pdTRUE) {
        s_armed = false;
        return false;
    }

    int64_t pulse = s_t_fall - s_t_rise;
    if (pulse < ECHO_MIN_US || pulse > ECHO_MAX_US) return false;

    float c = 331.3f + 0.606f * temp_c;                 /* m/s */
    float d = (float)pulse * c / 20000.0f + offset_cm;  /* cm  */
    *cm = d < 0.0f ? 0.0f : d;
    return true;
}

bool sonar_sensor_measure(int samples, float temp_c, float offset_cm, float *cm)
{
    if (samples < 1) samples = 1;
    if (samples > MAX_SAMPLES) samples = MAX_SAMPLES;

    float v[MAX_SAMPLES];
    int n = 0;

    xSemaphoreTake(s_mtx, portMAX_DELAY);
    for (int i = 0; i < samples; i++) {
        float d;
        if (read_once(temp_c, offset_cm, &d)) v[n++] = d;
    }
    xSemaphoreGive(s_mtx);

    if (n == 0) return false;
    for (int i = 1; i < n; i++) {                       /* insertion sort */
        float k = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > k) { v[j + 1] = v[j]; j--; }
        v[j + 1] = k;
    }
    *cm = (n % 2) ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
    return true;
}
