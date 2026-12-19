#pragma once
#include <stdbool.h>
#include "esp_err.h"

/* Air temperature for the speed-of-sound compensation.
 * The temperature comes from one of two sources, selectable at runtime:
 *   MANUAL  the value typed in by the user
 *   LM35    analog sensor read by the ADC
 * If the LM35 has no valid reading yet, the manual value is used. */

typedef enum {
    TEMP_SRC_MANUAL = 0,
    TEMP_SRC_LM35,
    TEMP_SRC_COUNT
} temp_source_t;

typedef struct {
    int           lm35_gpio;
    float         lm35_offset_c;      /* correction added to every LM35 reading */
    int           period_ms;          /* time between LM35 readings */
    float         default_manual_c;
    temp_source_t default_source;
} temp_sensor_config_t;

/* Called (from the sensor task) when the effective temperature changes by >= 0.1 C. */
typedef void (*temp_sensor_cb_t)(float effective_c);

esp_err_t temp_sensor_init(const temp_sensor_config_t *cfg);
void      temp_sensor_set_callback(temp_sensor_cb_t cb);

void          temp_sensor_set_source(temp_source_t src);
temp_source_t temp_sensor_get_source(void);
const char   *temp_sensor_source_name(temp_source_t src);                 /* "manual","lm35" */
bool          temp_sensor_source_from_name(const char *name, temp_source_t *out);

void  temp_sensor_set_manual(float c);       /* clamped to -30..60 */
float temp_sensor_get_manual(void);

/* Temperature actually used for compensation. */
float temp_sensor_get_effective(void);

/* Last good LM35 reading.
 * Returns false for MANUAL, or while the sensor has not delivered a valid value. */
bool  temp_sensor_get_live(float *temp_c);
