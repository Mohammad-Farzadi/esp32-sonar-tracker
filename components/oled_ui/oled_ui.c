#include "oled_ui.h"
#include "oled_ui_internal.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "oled_ui";

typedef enum { PAGE_RADAR = 0, PAGE_INFO, PAGE_NETWORK, PAGE_QR, PAGE_COUNT } page_t;

static oled_ui_config_t s_cfg;
static page_t           s_page = PAGE_RADAR;
static volatile int     s_sleep_s = 60;
static bool             s_asleep;
static int              s_last_input_ms;

int ui_now_ms(void) { return (int)(esp_timer_get_time() / 1000); }

void ui_notify_change(bool persist)
{
    if (s_cfg.on_change) s_cfg.on_change(persist);
}

int  oled_ui_get_sleep_s(void) { return s_sleep_s; }

void oled_ui_set_sleep_s(int seconds)
{
    if (seconds < 0) seconds = 0;
    if (seconds > 3600) seconds = 3600;
    s_sleep_s = seconds;
}

static void handle_event(const button_event_t *ev)
{
    s_last_input_ms = ui_now_ms();

    if (s_asleep) {                       /* the first press only wakes the display up */
        s_asleep = false;
        ssd1306_set_power(true);
        return;
    }
    if (ui_menu_active()) { ui_menu_handle(ev); return; }

    if (ev->type == BTN_EVT_CLICK) {
        switch (ev->id) {
        case BTN_PREV: s_page = (page_t)((s_page + PAGE_COUNT - 1) % PAGE_COUNT); break;
        case BTN_NEXT: s_page = (page_t)((s_page + 1) % PAGE_COUNT);               break;
        case BTN_OK:
            if (s_page == PAGE_QR) { ui_qr_toggle(); break; }      /* QR page: switch the code */
            if (tracker_is_running()) tracker_stop(); else tracker_start();
            ui_notify_change(false);
            break;
        default: break;
        }
    } else if (ev->type == BTN_EVT_LONG && ev->id == BTN_OK) {
        ui_menu_open();
    }
}

static void render(void)
{
    ssd1306_clear();
    if (ui_menu_active()) {
        ui_menu_draw();
    } else {
        switch (s_page) {
        case PAGE_RADAR:   ui_radar_draw();                             break;
        case PAGE_INFO:    ui_info_draw(s_page + 1, PAGE_COUNT);        break;
        case PAGE_NETWORK: ui_network_draw(s_page + 1, PAGE_COUNT);     break;
        case PAGE_QR:      ui_qr_draw();                                break;
        default: break;
        }
    }
    ssd1306_flush();
}

static void ui_task(void *arg)
{
    (void)arg;
    s_last_input_ms = ui_now_ms();
    for (;;) {
        button_event_t ev;
        TickType_t wait = pdMS_TO_TICKS(UI_FRAME_MS);
        while (buttons_wait_event(&ev, wait)) {      /* handle everything that is queued */
            handle_event(&ev);
            wait = 0;
        }

        const int idle_s = (ui_now_ms() - s_last_input_ms) / 1000;
        if (!s_asleep && s_sleep_s > 0 && idle_s >= s_sleep_s) {
            s_asleep = true;
            ssd1306_set_power(false);
        }
        if (!s_asleep) render();
    }
}

esp_err_t oled_ui_start(const oled_ui_config_t *cfg)
{
    s_cfg = *cfg;
    ui_qr_set_ap(cfg->ap_ssid, cfg->ap_pass);

    esp_err_t r = ssd1306_init(&cfg->display);
    if (r != ESP_OK) return r;
    r = buttons_init(&cfg->buttons);
    if (r != ESP_OK) return r;

    if (xTaskCreate(ui_task, "oled_ui", 6144, NULL, 2, NULL) != pdPASS) return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "display and buttons ready");
    return ESP_OK;
}
