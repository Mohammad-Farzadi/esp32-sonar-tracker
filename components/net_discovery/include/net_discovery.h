#pragma once
#include <stdint.h>
#include "esp_err.h"

/* mDNS: makes the device reachable as http://<hostname>.local on the station and the
 * access-point interface. Call after the network stack and the default event loop exist
 * (i.e. after wifi_mgr_start). Works on Windows 10+, macOS, iOS and Linux with Avahi;
 * some Android browsers do not resolve .local names, use the IP address there. */
esp_err_t net_discovery_start(const char *hostname, const char *instance, uint16_t http_port);

/* "sonar.local" (valid after a successful start, empty string otherwise). */
const char *net_discovery_host(void);
