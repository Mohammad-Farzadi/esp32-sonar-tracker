#include "buttons.h"
#include "driver/gpio.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#define POLL_MS          10
#define DEBOUNCE_SAMPLES 3        /* 30 ms */
#define REPEAT_START_MS  450
#define REPEAT_PERIOD_MS 120
#define LONG_PRESS_MS    700

typedef struct {
    int     gpio;
    bool    down;          /* debounced state */
    uint8_t diff;          /* consecutive samples that differ from `down` */
    int     held_ms;
    int     next_repeat_ms;
    bool    consumed;      /* a LONG/REPEAT was sent: suppress the CLICK on release */
} btn_t;

static btn_t        s_btn[BTN_COUNT];
static QueueHandle_t s_q;

static void emit(button_id_t id, button_evt_type_t type)
{
    const button_event_t ev = { .id = id, .type = type };
    xQueueSend(s_q, &ev, 0);                    /* drop the event if the queue is full */
}

static void poll_task(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(POLL_MS));
        for (int i = 0; i < BTN_COUNT; i++) {
            btn_t *b = &s_btn[i];
            const bool raw = gpio_get_level(b->gpio) == 0;

            if (raw == b->down) {
                b->diff = 0;
            } else if (++b->diff >= DEBOUNCE_SAMPLES) {
                b->down = raw;
                b->diff = 0;
                if (raw) {
                    b->held_ms = 0;
                    b->consumed = false;
                    b->next_repeat_ms = REPEAT_START_MS;
                } else if (!b->consumed) {
                    emit((button_id_t)i, BTN_EVT_CLICK);
                }
            }

            if (b->down) {
                b->held_ms += POLL_MS;
                if (i == BTN_OK) {
                    if (!b->consumed && b->held_ms >= LONG_PRESS_MS) {
                        b->consumed = true;
                        emit(BTN_OK, BTN_EVT_LONG);
                    }
                } else if (b->held_ms >= b->next_repeat_ms) {
                    b->consumed = true;
                    b->next_repeat_ms += REPEAT_PERIOD_MS;
                    emit((button_id_t)i, BTN_EVT_REPEAT);
                }
            }
        }
    }
}

esp_err_t buttons_init(const buttons_config_t *cfg)
{
    if (!cfg || s_q) return ESP_ERR_INVALID_STATE;
    s_q = xQueueCreate(8, sizeof(button_event_t));
    if (!s_q) return ESP_ERR_NO_MEM;

    for (int i = 0; i < BTN_COUNT; i++) {
        s_btn[i].gpio = cfg->gpio[i];
        const gpio_config_t io = {
            .pin_bit_mask = 1ULL << cfg->gpio[i],
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
        };
        esp_err_t r = gpio_config(&io);
        if (r != ESP_OK) return r;
    }
    return xTaskCreate(poll_task, "buttons", 2048, NULL, 4, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

bool buttons_wait_event(button_event_t *ev, TickType_t timeout)
{
    return s_q && xQueueReceive(s_q, ev, timeout) == pdTRUE;
}
