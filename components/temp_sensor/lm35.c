#include "temp_drivers.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include <stdint.h>
#include "esp_log.h"

static const char *TAG = "lm35";

#define LM35_ATTEN     ADC_ATTEN_DB_6     /* ~0..1.3 V: LM35 stays below 1.1 V up to 110 C */
#define LM35_SAMPLES   64                 /* oversampling: ADC noise is the limiting factor */

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t         s_cali;
static adc_channel_t             s_chan;
static int                       s_gpio = -1;

static esp_err_t setup(int gpio)
{
    if (s_gpio == gpio) return ESP_OK;

    adc_unit_t unit;
    esp_err_t r = adc_oneshot_io_to_channel(gpio, &unit, &s_chan);
    if (r != ESP_OK) { ESP_LOGE(TAG, "GPIO%d is not an ADC pin", gpio); return r; }

    const adc_oneshot_unit_init_cfg_t ucfg = { .unit_id = unit };
    r = adc_oneshot_new_unit(&ucfg, &s_adc);
    if (r != ESP_OK) return r;

    const adc_oneshot_chan_cfg_t ccfg = { .atten = LM35_ATTEN, .bitwidth = ADC_BITWIDTH_DEFAULT };
    r = adc_oneshot_config_channel(s_adc, s_chan, &ccfg);
    if (r != ESP_OK) return r;

    const adc_cali_curve_fitting_config_t cc = {
        .unit_id = unit, .chan = s_chan, .atten = LM35_ATTEN, .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_cali_create_scheme_curve_fitting(&cc, &s_cali) != ESP_OK) {
        ESP_LOGW(TAG, "ADC calibration unavailable, using a linear estimate");
        s_cali = NULL;
    }
    s_gpio = gpio;
    return ESP_OK;
}

esp_err_t lm35_read(int gpio, float *temp_c)
{
    esp_err_t r = setup(gpio);
    if (r != ESP_OK) return r;

    int64_t sum = 0;
    int n = 0;
    for (int i = 0; i < LM35_SAMPLES; i++) {
        int raw;
        if (adc_oneshot_read(s_adc, s_chan, &raw) == ESP_OK) { sum += raw; n++; }
    }
    if (n == 0) return ESP_FAIL;
    int raw_avg = (int)(sum / n);

    int mv;
    if (s_cali) {
        if (adc_cali_raw_to_voltage(s_cali, raw_avg, &mv) != ESP_OK) return ESP_FAIL;
    } else {
        mv = raw_avg * 1300 / 4095;
    }

    /* 10 mV per degree C. A floating or shorted pin lands outside this window. */
    if (mv < 10 || mv > 1250) return ESP_ERR_INVALID_RESPONSE;
    *temp_c = (float)mv / 10.0f;
    return ESP_OK;
}
