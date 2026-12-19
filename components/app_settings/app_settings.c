#include "app_settings.h"
#include <stdint.h>
#include "esp_log.h"
#include "nvs.h"
#include "tracker.h"
#include "buzzer.h"
#include "rgb_led.h"
#include "temp_sensor.h"
#include "oled_ui.h"

static const char *TAG = "settings";

#define MAGIC 0x534E5235u     /* "SNR5": bump when the blob layout or an enum in it changes */

typedef struct {
    uint32_t magic;
    tracker_params_t p;
    int32_t mode, mute, bfreq, led;
    int32_t temp_source;      /* temp_source_t */
    float   temp_manual;      /* manual air temperature, C */
    int32_t oled_sleep_s;
} blob_t;

void app_settings_load_apply(void)
{
    nvs_handle_t h;
    if (nvs_open("sonar", NVS_READONLY, &h) != ESP_OK) return;

    blob_t b;
    size_t len = sizeof(b);
    esp_err_t r = nvs_get_blob(h, "cfg", &b, &len);
    nvs_close(h);
    if (r != ESP_OK || len != sizeof(b) || b.magic != MAGIC) {
        ESP_LOGI(TAG, "no stored settings, using defaults");
        return;
    }
    tracker_params_set(&b.p);
    tracker_set_mode(b.mode == TRACKER_MODE_DETECT ? TRACKER_MODE_DETECT : TRACKER_MODE_RADAR);
    buzzer_set_freq(b.bfreq);
    buzzer_set_mute(b.mute != 0);
    rgb_led_set_enabled(b.led != 0);

    temp_sensor_set_manual(b.temp_manual);
    temp_sensor_set_source(b.temp_source >= 0 && b.temp_source < TEMP_SRC_COUNT
                           ? (temp_source_t)b.temp_source : TEMP_SRC_MANUAL);
    oled_ui_set_sleep_s(b.oled_sleep_s);
    ESP_LOGI(TAG, "settings restored (mode=%s, temperature=%s)", tracker_mode_name(tracker_get_mode()),
             temp_sensor_source_name(temp_sensor_get_source()));
}

esp_err_t app_settings_save(void)
{
    blob_t b = { .magic = MAGIC };
    tracker_params_get(&b.p);
    b.mode  = (int32_t)tracker_get_mode();
    b.mute  = buzzer_is_muted() ? 1 : 0;
    b.bfreq = buzzer_get_freq();
    b.led   = rgb_led_is_enabled() ? 1 : 0;
    b.temp_source  = (int32_t)temp_sensor_get_source();
    b.temp_manual  = temp_sensor_get_manual();
    b.oled_sleep_s = oled_ui_get_sleep_s();

    nvs_handle_t h;
    esp_err_t r = nvs_open("sonar", NVS_READWRITE, &h);
    if (r != ESP_OK) return r;
    r = nvs_set_blob(h, "cfg", &b, sizeof(b));
    if (r == ESP_OK) r = nvs_commit(h);
    nvs_close(h);
    if (r != ESP_OK) ESP_LOGW(TAG, "save failed: %s", esp_err_to_name(r));
    return r;
}
