#include "buzzer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include "driver/ledc.h"

#define BZ_TIMER     LEDC_TIMER_1
#define BZ_CHANNEL   LEDC_CHANNEL_1
#define BZ_RES       LEDC_TIMER_10_BIT
#define BZ_DUTY_ON   512                 /* 50 % of 2^10 */
#define BZ_FMIN      200
#define BZ_FMAX      8000
#define ALARM_BEEP_MS 60

typedef struct { uint16_t mult; uint16_t ms; } step_t;   /* mult: per-mille of base freq, 0 = rest */
typedef struct { const step_t *s; uint8_t n; } seq_t;

static const step_t S_BOOT[]   = { {1000,70},{0,30},{1260,70},{0,30},{1500,120} };
static const step_t S_STA[]    = { {1000,80},{0,40},{1500,140} };
static const step_t S_AP[]     = { {1500,80},{0,40},{1000,140} };
static const step_t S_CAL[]    = { {1000,60},{0,40},{1000,60} };
static const step_t S_LOCK[]   = { {1250,70},{0,30},{1670,110} };
static const step_t S_LOST[]   = { {1500,90},{0,30},{1000,90},{0,30},{670,160} };
static const step_t S_DETECT[] = { {1500,50},{0,30},{1500,50},{0,30},{1500,50} };

#define SEQ(a) { a, sizeof(a) / sizeof(a[0]) }
static const seq_t SEQS[BUZZER_EV_COUNT] = {
    [BUZZER_EV_BOOT]     = SEQ(S_BOOT),
    [BUZZER_EV_WIFI_STA] = SEQ(S_STA),
    [BUZZER_EV_WIFI_AP]  = SEQ(S_AP),
    [BUZZER_EV_CAL_DONE] = SEQ(S_CAL),
    [BUZZER_EV_LOCK]     = SEQ(S_LOCK),
    [BUZZER_EV_LOST]     = SEQ(S_LOST),
    [BUZZER_EV_DETECT]   = SEQ(S_DETECT),
};

typedef struct { int ev; int freq; int ms; } msg_t;   /* ev < 0 -> raw tone */

static QueueHandle_t s_q;
static volatile bool s_mute;
static volatile int  s_base = 2700;
static volatile int  s_alarm_ms;

static void silence(void)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, BZ_CHANNEL, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, BZ_CHANNEL);
}

static void play_tone(int freq, int ms)
{
    if (s_mute || freq <= 0) { vTaskDelay(pdMS_TO_TICKS(ms)); return; }
    ledc_set_freq(LEDC_LOW_SPEED_MODE, BZ_TIMER, (uint32_t)freq);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, BZ_CHANNEL, BZ_DUTY_ON);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, BZ_CHANNEL);
    vTaskDelay(pdMS_TO_TICKS(ms));
    silence();
}

static void play_seq(const seq_t *q)
{
    for (int i = 0; i < q->n; i++) {
        int f = (int)((int64_t)s_base * q->s[i].mult / 1000);
        play_tone(f, q->s[i].ms);
    }
}

static void buzzer_task(void *arg)
{
    (void)arg;
    int64_t last_alarm = 0;
    msg_t m;
    for (;;) {
        if (xQueueReceive(s_q, &m, pdMS_TO_TICKS(10)) == pdTRUE) {
            if (m.ev < 0) play_tone(m.freq, m.ms);
            else if (m.ev < BUZZER_EV_COUNT) play_seq(&SEQS[m.ev]);
            continue;
        }
        int iv = s_alarm_ms;
        if (iv > 0 && !s_mute) {
            int64_t now = esp_timer_get_time();
            if (now - last_alarm >= (int64_t)iv * 1000) {
                play_tone(s_base, ALARM_BEEP_MS);
                last_alarm = esp_timer_get_time();
            }
        }
    }
}

esp_err_t buzzer_init(int gpio, int base_freq_hz)
{
    s_base = base_freq_hz < BZ_FMIN ? BZ_FMIN : (base_freq_hz > BZ_FMAX ? BZ_FMAX : base_freq_hz);

    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = BZ_RES,
        .timer_num = BZ_TIMER,
        .freq_hz = (uint32_t)s_base,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t r = ledc_timer_config(&t);
    if (r != ESP_OK) return r;

    ledc_channel_config_t ch = {
        .gpio_num = gpio,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = BZ_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = BZ_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    r = ledc_channel_config(&ch);
    if (r != ESP_OK) return r;

    s_q = xQueueCreate(8, sizeof(msg_t));
    if (!s_q) return ESP_ERR_NO_MEM;
    xTaskCreate(buzzer_task, "buzzer", 3072, NULL, 3, NULL);
    return ESP_OK;
}

void buzzer_event(buzzer_event_t ev)
{
    if (s_mute || !s_q) return;
    msg_t m = { .ev = (int)ev, .freq = 0, .ms = 0 };
    xQueueSend(s_q, &m, 0);
}

void buzzer_tone(int freq_hz, int ms)
{
    if (s_mute || !s_q) return;
    if (freq_hz < BZ_FMIN) freq_hz = BZ_FMIN;
    if (freq_hz > BZ_FMAX) freq_hz = BZ_FMAX;
    if (ms < 20) ms = 20;
    if (ms > 1000) ms = 1000;
    msg_t m = { .ev = -1, .freq = freq_hz, .ms = ms };
    xQueueSend(s_q, &m, 0);
}

void buzzer_set_alarm_interval(int ms) { s_alarm_ms = ms < 0 ? 0 : ms; }

void buzzer_set_mute(bool mute)
{
    s_mute = mute;
    if (mute) {
        s_alarm_ms = 0;
        silence();
    }
}

bool buzzer_is_muted(void) { return s_mute; }

void buzzer_set_freq(int hz)
{
    s_base = hz < BZ_FMIN ? BZ_FMIN : (hz > BZ_FMAX ? BZ_FMAX : hz);
}

int buzzer_get_freq(void) { return s_base; }
