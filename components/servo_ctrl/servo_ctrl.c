#include "servo_ctrl.h"
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/ledc.h"

#define SERVO_FREQ_HZ   50
#define SERVO_TIMER     LEDC_TIMER_0
#define SERVO_CHANNEL   LEDC_CHANNEL_0
#define SERVO_RES       LEDC_TIMER_14_BIT
#define FAR_JUMP_DEG    6     /* jumps larger than this get extra settle time */
#define MS_PER_DEG      2

static servo_config_t s_cfg;
static int s_angle = -1;

esp_err_t servo_init(const servo_config_t *cfg)
{
    s_cfg = *cfg;

    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = SERVO_RES,
        .timer_num = SERVO_TIMER,
        .freq_hz = SERVO_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t r = ledc_timer_config(&t);
    if (r != ESP_OK) return r;

    ledc_channel_config_t ch = {
        .gpio_num = s_cfg.gpio,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = SERVO_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = SERVO_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    return ledc_channel_config(&ch);
}

void servo_move(int angle, int settle_ms)
{
    if (angle < 0) angle = 0;
    if (angle > 180) angle = 180;

    int hw = s_cfg.invert ? (180 - angle) : angle;
    uint32_t us = (uint32_t)(s_cfg.min_us + hw * (s_cfg.max_us - s_cfg.min_us) / 180);
    uint32_t duty = (uint32_t)((float)us * (float)(1u << 14) * (float)SERVO_FREQ_HZ / 1e6f + 0.5f);

    ledc_set_duty(LEDC_LOW_SPEED_MODE, SERVO_CHANNEL, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, SERVO_CHANNEL);

    int delta = (s_angle < 0) ? 180 : abs(angle - s_angle);
    s_angle = angle;

    int wait = 0;
    if (delta > 0) {
        wait = settle_ms;
        if (delta > FAR_JUMP_DEG) wait += delta * MS_PER_DEG;
    }
    if (wait > 0) vTaskDelay(pdMS_TO_TICKS(wait));
}

int servo_get_angle(void) { return s_angle; }
