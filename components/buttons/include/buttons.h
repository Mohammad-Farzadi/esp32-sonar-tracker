#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

/* Three active-low push buttons (internal pull-up, other leg to GND), debounced in a
 * small polling task. Events are delivered through a queue.
 *
 *   PREV / NEXT : CLICK on release; REPEAT every 120 ms while held (after 450 ms)
 *   OK          : CLICK on release (short press); LONG once after 700 ms of holding */

typedef enum { BTN_PREV = 0, BTN_NEXT, BTN_OK, BTN_COUNT } button_id_t;
typedef enum { BTN_EVT_CLICK = 0, BTN_EVT_LONG, BTN_EVT_REPEAT } button_evt_type_t;

typedef struct {
    button_id_t       id;
    button_evt_type_t type;
} button_event_t;

typedef struct {
    int gpio[BTN_COUNT];     /* indexed by button_id_t */
} buttons_config_t;

esp_err_t buttons_init(const buttons_config_t *cfg);

/* Wait for the next event. Returns false on timeout. */
bool buttons_wait_event(button_event_t *ev, TickType_t timeout);
