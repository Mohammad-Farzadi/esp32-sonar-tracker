#include "rgb_led.h"
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"

static const char *TAG = "rgb_led";

#define RMT_RES_HZ     10000000        /* 0.1 us per tick */
#define NOTIFY_STEP_MS 150
#define TICK_MS        40

/* ---------------- WS2812 RMT encoder (bytes + reset) ---------------- */
typedef struct {
    rmt_encoder_t base;                /* must stay the first member */
    rmt_encoder_t *bytes_encoder;
    rmt_encoder_t *copy_encoder;
    int state;
    rmt_symbol_word_t reset_code;
} ws_encoder_t;

static size_t ws_encode(rmt_encoder_t *encoder, rmt_channel_handle_t channel,
                        const void *data, size_t size, rmt_encode_state_t *ret_state)
{
    ws_encoder_t *e = (ws_encoder_t *)encoder;
    rmt_encode_state_t session = RMT_ENCODING_RESET;
    rmt_encode_state_t state = RMT_ENCODING_RESET;
    size_t encoded = 0;

    switch (e->state) {
    case 0:
        encoded += e->bytes_encoder->encode(e->bytes_encoder, channel, data, size, &session);
        if (session & RMT_ENCODING_COMPLETE) e->state = 1;
        if (session & RMT_ENCODING_MEM_FULL) { state |= RMT_ENCODING_MEM_FULL; goto out; }
        /* fall through */
    case 1:
        encoded += e->copy_encoder->encode(e->copy_encoder, channel, &e->reset_code,
                                           sizeof(e->reset_code), &session);
        if (session & RMT_ENCODING_COMPLETE) { e->state = 0; state |= RMT_ENCODING_COMPLETE; }
        if (session & RMT_ENCODING_MEM_FULL) { state |= RMT_ENCODING_MEM_FULL; goto out; }
    }
out:
    *ret_state = state;
    return encoded;
}

static esp_err_t ws_del(rmt_encoder_t *encoder)
{
    ws_encoder_t *e = (ws_encoder_t *)encoder;
    rmt_del_encoder(e->bytes_encoder);
    rmt_del_encoder(e->copy_encoder);
    free(e);
    return ESP_OK;
}

static esp_err_t ws_reset(rmt_encoder_t *encoder)
{
    ws_encoder_t *e = (ws_encoder_t *)encoder;
    rmt_encoder_reset(e->bytes_encoder);
    rmt_encoder_reset(e->copy_encoder);
    e->state = 0;
    return ESP_OK;
}

static esp_err_t ws_encoder_new(rmt_encoder_handle_t *out)
{
    ws_encoder_t *e = calloc(1, sizeof(*e));
    if (!e) return ESP_ERR_NO_MEM;
    e->base.encode = ws_encode;
    e->base.del = ws_del;
    e->base.reset = ws_reset;

    rmt_bytes_encoder_config_t bc = {
        .bit0 = { .level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9 },   /* 0.3 / 0.9 us */
        .bit1 = { .level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3 },   /* 0.9 / 0.3 us */
        .flags.msb_first = 1,
    };
    esp_err_t r = rmt_new_bytes_encoder(&bc, &e->bytes_encoder);
    if (r != ESP_OK) { free(e); return r; }
    rmt_copy_encoder_config_t cc = {};
    r = rmt_new_copy_encoder(&cc, &e->copy_encoder);
    if (r != ESP_OK) { rmt_del_encoder(e->bytes_encoder); free(e); return r; }

    e->reset_code = (rmt_symbol_word_t){ .level0 = 0, .duration0 = 250, .level1 = 0, .duration1 = 250 };  /* 50 us low */
    *out = &e->base;
    return ESP_OK;
}

/* ---------------- state ---------------- */
static rmt_channel_handle_t s_chan;
static rmt_encoder_handle_t s_enc;
static uint8_t s_bright = 24;
static volatile rgb_pattern_t s_pat = RGB_PAT_BOOT;
static volatile bool s_enabled = true;

static volatile int64_t s_notify_start_ms;
static volatile int     s_notify_blinks;
static volatile uint8_t s_notify_r, s_notify_g, s_notify_b;

static uint8_t s_grb[3];

static void show(uint8_t r, uint8_t g, uint8_t b)
{
    s_grb[0] = (uint8_t)((unsigned)g * s_bright / 255);
    s_grb[1] = (uint8_t)((unsigned)r * s_bright / 255);
    s_grb[2] = (uint8_t)((unsigned)b * s_bright / 255);
    rmt_transmit_config_t tx = { .loop_count = 0 };
    if (rmt_transmit(s_chan, s_enc, s_grb, sizeof(s_grb), &tx) == ESP_OK) {
        rmt_tx_wait_all_done(s_chan, 100);
    }
}

/* level 0..100 */
static void shade(uint8_t r, uint8_t g, uint8_t b, int level, uint8_t *o)
{
    o[0] = (uint8_t)(r * level / 100);
    o[1] = (uint8_t)(g * level / 100);
    o[2] = (uint8_t)(b * level / 100);
}

static int breathe(int64_t now_ms, int period_ms)       /* 8..100 % triangle */
{
    int t = (int)(now_ms % period_ms);
    int tri = t < period_ms / 2 ? t * 2 : (period_ms - t) * 2;    /* 0..period */
    return 8 + 92 * tri / period_ms;
}

static void compute(int64_t now_ms, uint8_t *c)
{
    c[0] = c[1] = c[2] = 0;
    if (!s_enabled) return;

    if (s_notify_blinks > 0) {
        int64_t idx = (now_ms - s_notify_start_ms) / NOTIFY_STEP_MS;
        if (idx < 2 * s_notify_blinks) {
            if ((idx & 1) == 0) { c[0] = s_notify_r; c[1] = s_notify_g; c[2] = s_notify_b; }
            return;
        }
        s_notify_blinks = 0;
    }

    switch (s_pat) {
    case RGB_PAT_OFF:             break;
    case RGB_PAT_BOOT:            shade(255, 255, 255, 40, c); break;
    case RGB_PAT_WIFI_CONNECTING: if ((now_ms / 250) & 1) shade(255, 0, 255, 100, c); break;
    case RGB_PAT_STOPPED:         shade(255, 255, 255, 30, c); break;
    case RGB_PAT_CALIBRATING:     if ((now_ms / 300) & 1) shade(255, 160, 0, 100, c); break;
    case RGB_PAT_SCANNING:        shade(0, 70, 255, breathe(now_ms, 2000), c); break;
    case RGB_PAT_TRACKING:        shade(0, 255, 40, 100, c); break;
    case RGB_PAT_LOST:            if ((now_ms / 125) & 1) shade(255, 80, 0, 100, c); break;
    case RGB_PAT_DETECT_IDLE:     shade(0, 200, 200, breathe(now_ms, 3200), c); break;
    case RGB_PAT_DETECT_ALERT:    if ((now_ms / 100) & 1) shade(255, 0, 0, 100, c); break;
    }
}

static void led_task(void *arg)
{
    (void)arg;
    uint8_t last[3] = { 1, 1, 1 };        /* force the first update */
    for (;;) {
        uint8_t c[3];
        compute(esp_timer_get_time() / 1000, c);
        /* only talk to the LED when the colour actually changes */
        if (c[0] != last[0] || c[1] != last[1] || c[2] != last[2]) {
            show(c[0], c[1], c[2]);
            last[0] = c[0]; last[1] = c[1]; last[2] = c[2];
        }
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
    }
}

esp_err_t rgb_led_init(int gpio, uint8_t brightness)
{
    s_bright = brightness;

    rmt_tx_channel_config_t tc = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .gpio_num = gpio,
        .mem_block_symbols = 64,
        .resolution_hz = RMT_RES_HZ,
        .trans_queue_depth = 2,
    };
    esp_err_t r = rmt_new_tx_channel(&tc, &s_chan);
    if (r != ESP_OK) { ESP_LOGE(TAG, "rmt channel: %s", esp_err_to_name(r)); return r; }
    r = ws_encoder_new(&s_enc);
    if (r != ESP_OK) return r;
    r = rmt_enable(s_chan);
    if (r != ESP_OK) return r;

    xTaskCreate(led_task, "rgb_led", 3072, NULL, 2, NULL);
    return ESP_OK;
}

void rgb_led_set_pattern(rgb_pattern_t p) { s_pat = p; }

void rgb_led_notify(uint8_t r, uint8_t g, uint8_t b, int blinks)
{
    s_notify_r = r; s_notify_g = g; s_notify_b = b;
    s_notify_start_ms = esp_timer_get_time() / 1000;
    s_notify_blinks = blinks;
}

void rgb_led_set_enabled(bool on) { s_enabled = on; }
bool rgb_led_is_enabled(void)     { return s_enabled; }
