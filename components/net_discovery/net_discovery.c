#include "net_discovery.h"
#include <stdio.h>
#include "esp_log.h"
#include "mdns.h"

static const char *TAG = "discovery";
static char s_host[40] = "";

esp_err_t net_discovery_start(const char *hostname, const char *instance, uint16_t http_port)
{
    esp_err_t r = mdns_init();
    if (r != ESP_OK) { ESP_LOGE(TAG, "mdns_init: %s", esp_err_to_name(r)); return r; }

    r = mdns_hostname_set(hostname);
    if (r == ESP_OK) r = mdns_instance_name_set(instance);
    if (r == ESP_OK) r = mdns_service_add(instance, "_http", "_tcp", http_port, NULL, 0);
    if (r != ESP_OK) { ESP_LOGE(TAG, "mdns setup: %s", esp_err_to_name(r)); return r; }

    snprintf(s_host, sizeof(s_host), "%s.local", hostname);
    ESP_LOGI(TAG, "reachable as http://%s", s_host);
    return ESP_OK;
}

const char *net_discovery_host(void) { return s_host; }
