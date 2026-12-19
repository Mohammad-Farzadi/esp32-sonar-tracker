#pragma once
#include <stddef.h>
#include "esp_err.h"

typedef enum { NET_NONE = 0, NET_STA, NET_AP } net_mode_t;

typedef struct {
    const char *default_ssid;   /* used when nothing is stored in NVS; "" = none */
    const char *default_pass;
    const char *ap_ssid;
    const char *ap_pass;
    int         ap_channel;
    int         sta_timeout_ms; /* how long to wait for the external network at boot */
    int         sta_lost_ms;    /* external network lost for this long -> fall back to AP */
} wifi_mgr_config_t;

/* Tries the external network first (stored credentials, else defaults). If it cannot
 * connect within sta_timeout_ms it starts its own SoftAP instead. Also falls back to the
 * SoftAP later if the external network stays lost for sta_lost_ms.
 * Blocks until one of the two is up; returns the resulting mode.
 * Requires NVS to be initialised. Creates the default event loop. */
net_mode_t wifi_mgr_start(const wifi_mgr_config_t *cfg);

net_mode_t  wifi_mgr_mode(void);
const char *wifi_mgr_ip(void);          /* "192.168.4.1" in AP mode */
const char *wifi_mgr_ssid(void);        /* network we are on / AP we host */

esp_err_t wifi_mgr_save_credentials(const char *ssid, const char *pass);
esp_err_t wifi_mgr_forget_credentials(void);
/* Stored external SSID ("" when none). */
void wifi_mgr_saved_ssid(char *out, size_t n);
