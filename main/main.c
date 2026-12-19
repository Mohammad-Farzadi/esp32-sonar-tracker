/*
 * Sonar radar v5 - ESP-IDF v5.5 and v6.1, ESP32-C6 SuperMini.
 *
 * main.c only wires the modules together; the logic lives in components/:
 *   servo_ctrl    hobby servo on LEDC
 *   sonar_sensor  ultrasonic distance driver (ISR timestamps, median, temperature compensation)
 *   temp_sensor   air temperature: manual or LM35
 *   tracker       radar mode (calibrate/scan/track) and detect mode
 *   rgb_led       WS2812 status LED (RMT)
 *   buzzer        passive buzzer (LEDC) with melodies, mute and proximity alarm
 *   ssd1306       128x64 I2C OLED driver + drawing primitives
 *   buttons       three debounced push buttons
 *   oled_ui       radar view, info pages and settings menu on the OLED
 *   wifi_manager  external Wi-Fi first, SoftAP fallback, credentials in NVS
 *   net_discovery mDNS (http://sonar.local)
 *   app_settings  runtime settings persisted in NVS
 *   web_ui        HTTP + WebSocket + embedded single-page UI
 */

#include <stdio.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "app_config.h"
#include "app_events.h"
#include "app_settings.h"
#include "buzzer.h"
#include "net_discovery.h"
#include "oled_ui.h"
#include "rgb_led.h"
#include "servo_ctrl.h"
#include "sonar_sensor.h"
#include "temp_sensor.h"
#include "tracker.h"
#include "web_ui.h"
#include "wifi_manager.h"
#include "qrcode.h"

static const char *TAG = "main";

void app_main(void)
{
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        r = nvs_flash_init();
    }
    ESP_ERROR_CHECK(r);

    /* user feedback first, so boot progress is visible/audible */
    if (rgb_led_init(PIN_RGB, LED_BRIGHTNESS) != ESP_OK) ESP_LOGW(TAG, "RGB LED not available");
    rgb_led_set_pattern(RGB_PAT_BOOT);
    /* LED self-test: red, green, blue. If you see nothing here, the problem is the LED pin/hardware, not the logic */
    rgb_led_notify(255, 0, 0, 1);   vTaskDelay(pdMS_TO_TICKS(330));
    rgb_led_notify(0, 255, 0, 1);   vTaskDelay(pdMS_TO_TICKS(330));
    rgb_led_notify(0, 0, 255, 1);   vTaskDelay(pdMS_TO_TICKS(330));
    if (buzzer_init(PIN_BUZZER, DEF_BUZZER_FREQ_HZ) != ESP_OK) ESP_LOGW(TAG, "buzzer not available");
    buzzer_event(BUZZER_EV_BOOT);

    /* measurement hardware */
    const sonar_sensor_config_t scfg = { .trig_gpio = PIN_TRIG, .echo_gpio = PIN_ECHO };
    ESP_ERROR_CHECK(sonar_sensor_init(&scfg));
    const servo_config_t vcfg = {
        .gpio = PIN_SERVO, .min_us = SERVO_MIN_US, .max_us = SERVO_MAX_US, .invert = SERVO_INVERT,
    };
    ESP_ERROR_CHECK(servo_init(&vcfg));

    /* air temperature */
    const temp_sensor_config_t tcfg = {
        .lm35_gpio = PIN_LM35, .lm35_offset_c = LM35_OFFSET_C,
        .period_ms = TEMP_READ_PERIOD_MS, .default_manual_c = DEF_TEMP_C, .default_source = DEF_TEMP_SOURCE,
    };
    ESP_ERROR_CHECK(temp_sensor_init(&tcfg));

    /* tracker + stored settings */
    const tracker_params_t defaults = {
        .thr = DEF_THRESH_CM, .gate = DEF_GATE_CM, .temp = DEF_TEMP_C, .off = DEF_OFFSET_CM,
        .sw = DEF_SWEEP_DEG, .step = DEF_STEP_DEG, .tstep = DEF_TRACK_STEP_DEG,
        .rng = DEF_MAX_RANGE_CM, .lost = DEF_LOST_SWEEPS, .settle = DEF_SETTLE_MS,
    };
    tracker_init(&defaults, TRACKER_MODE_RADAR);
    app_settings_load_apply();
    app_events_init();

    /* network: external Wi-Fi first, own access point as fallback */
    rgb_led_set_pattern(RGB_PAT_WIFI_CONNECTING);
    const wifi_mgr_config_t wcfg = {
        .default_ssid = WIFI_STA_SSID, .default_pass = WIFI_STA_PASS,
        .ap_ssid = AP_SSID, .ap_pass = AP_PASS, .ap_channel = AP_CHANNEL,
        .sta_timeout_ms = WIFI_STA_TIMEOUT_MS, .sta_lost_ms = WIFI_STA_LOST_MS,
    };
    net_mode_t net = wifi_mgr_start(&wcfg);
    if (net == NET_STA) {
        rgb_led_notify(0, 255, 0, 3);          /* 3 green blinks */
        buzzer_event(BUZZER_EV_WIFI_STA);
    } else {
        rgb_led_notify(0, 80, 255, 3);         /* 3 blue blinks  */
        buzzer_event(BUZZER_EV_WIFI_AP);
    }

    if (net_discovery_start(MDNS_HOSTNAME, MDNS_INSTANCE, 80) != ESP_OK) {
        ESP_LOGW(TAG, "mDNS not available, use the IP address");
    }
    ESP_ERROR_CHECK(web_ui_start());
    ESP_LOGI(TAG, "UI: http://%s  or  http://%s  (%s \"%s\")", wifi_mgr_ip(), net_discovery_host(),
             net == NET_STA ? "network" : "access point", wifi_mgr_ssid());

    /* OLED + buttons (optional: the radar works without them) */
    const oled_ui_config_t ocfg = {
        .display = { .sda_gpio = PIN_OLED_SDA, .scl_gpio = PIN_OLED_SCL,
                     .i2c_addr = OLED_I2C_ADDR, .rotate_180 = OLED_ROTATE_180 },
        .buttons = { .gpio = { [BTN_PREV] = PIN_BTN_PREV, [BTN_NEXT] = PIN_BTN_NEXT, [BTN_OK] = PIN_BTN_OK } },
        .ap_ssid = AP_SSID, .ap_pass = AP_PASS,
        .on_change = app_events_oled_changed,
    };
    if (oled_ui_start(&ocfg) != ESP_OK) ESP_LOGW(TAG, "OLED not found, continuing without it");

    {
        esp_qrcode_config_t qcfg = ESP_QRCODE_CONFIG_DEFAULT();
        if (net == NET_AP) {
            ESP_LOGI(TAG, "QR 1/2: join Wi-Fi \"%s\"", AP_SSID);
            esp_qrcode_generate(&qcfg, "WIFI:T:WPA;S:" AP_SSID ";P:" AP_PASS ";;");
        }
        char url[40];
        snprintf(url, sizeof url, "http://%s", wifi_mgr_ip());
        ESP_LOGI(TAG, "QR %s: open %s", net == NET_AP ? "2/2" : "1/1", url);
        esp_qrcode_generate(&qcfg, url);
    }

    app_events_refresh();
    tracker_start_task();
}
