#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "tracker.h"

/* HTTP server + WebSocket + embedded single-page UI. Start after Wi-Fi is up. */
esp_err_t web_ui_start(void);

/* Push messages to every connected WebSocket client (safe to call from any task). */
void web_ui_publish_status(void);
void web_ui_publish_point(int angle, float dist, bool ok, bool candidate);
void web_ui_publish_target(const tracker_target_t *t);     /* NULL = no target */
void web_ui_publish_background(const float *bg181);
