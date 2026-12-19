#include "wifi_manager.h"
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "nvs.h"

static const char *TAG = "wifi_mgr";

#define NVS_NS        "wifi"
#define BIT_GOT_IP    BIT0

static wifi_mgr_config_t s_cfg;
static EventGroupHandle_t s_evt;
static esp_timer_handle_t s_lost_timer;
static volatile net_mode_t s_mode = NET_NONE;
static volatile bool s_sta_wanted;
static char s_ip[16] = "";
static char s_ssid[33] = "";

/* ---------------- credentials in NVS ---------------- */
static bool load_creds(char *ssid, size_t ns, char *pass, size_t np)
{
    ssid[0] = pass[0] = 0;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t l = ns;
        if (nvs_get_str(h, "ssid", ssid, &l) != ESP_OK) ssid[0] = 0;
        l = np;
        if (nvs_get_str(h, "pass", pass, &l) != ESP_OK) pass[0] = 0;
        nvs_close(h);
    }
    if (!ssid[0] && s_cfg.default_ssid && s_cfg.default_ssid[0]) {
        strlcpy(ssid, s_cfg.default_ssid, ns);
        strlcpy(pass, s_cfg.default_pass ? s_cfg.default_pass : "", np);
    }
    return ssid[0] != 0;
}

esp_err_t wifi_mgr_save_credentials(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t r = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (r != ESP_OK) return r;
    r = nvs_set_str(h, "ssid", ssid);
    if (r == ESP_OK) r = nvs_set_str(h, "pass", pass ? pass : "");
    if (r == ESP_OK) r = nvs_commit(h);
    nvs_close(h);
    return r;
}

esp_err_t wifi_mgr_forget_credentials(void)
{
    nvs_handle_t h;
    esp_err_t r = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (r != ESP_OK) return r;
    nvs_erase_key(h, "ssid");
    nvs_erase_key(h, "pass");
    r = nvs_commit(h);
    nvs_close(h);
    return r;
}

void wifi_mgr_saved_ssid(char *out, size_t n)
{
    out[0] = 0;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t l = n;
        if (nvs_get_str(h, "ssid", out, &l) != ESP_OK) out[0] = 0;
        nvs_close(h);
    }
}

/* ---------------- SoftAP ---------------- */
static void start_ap(void)
{
    s_sta_wanted = false;
    esp_wifi_stop();                                   /* ignore errors: may not be started */

    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    strlcpy((char *)wc.ap.ssid, s_cfg.ap_ssid, sizeof(wc.ap.ssid));
    wc.ap.ssid_len = (uint8_t)strlen(s_cfg.ap_ssid);
    strlcpy((char *)wc.ap.password, s_cfg.ap_pass, sizeof(wc.ap.password));
    wc.ap.channel = (uint8_t)s_cfg.ap_channel;
    wc.ap.max_connection = 4;
    wc.ap.authmode = strlen(s_cfg.ap_pass) >= 8 ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.ap.pmf_cfg.required = false;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    strlcpy(s_ip, "192.168.4.1", sizeof(s_ip));
    strlcpy(s_ssid, s_cfg.ap_ssid, sizeof(s_ssid));
    s_mode = NET_AP;
    ESP_LOGI(TAG, "SoftAP \"%s\" up, http://%s", s_ssid, s_ip);
}

/* external network lost for too long -> become an access point */
static void lost_timer_cb(void *arg)
{
    (void)arg;
    ESP_LOGW(TAG, "external network lost, falling back to SoftAP");
    start_ap();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_DISCONNECTED) {
            wifi_event_sta_disconnected_t *d = (wifi_event_sta_disconnected_t *)data;
            ESP_LOGW(TAG, "STA disconnected, reason=%d", d->reason);
        }
        if (id == WIFI_EVENT_STA_DISCONNECTED && s_sta_wanted) {
            esp_wifi_connect();
            if (s_mode == NET_STA && !esp_timer_is_active(s_lost_timer)) {
                esp_timer_start_once(s_lost_timer, (uint64_t)s_cfg.sta_lost_ms * 1000ULL);
            }
        } else if (id == WIFI_EVENT_AP_STACONNECTED) {
            wifi_event_ap_staconnected_t *e = (wifi_event_ap_staconnected_t *)data;
            ESP_LOGI(TAG, "station " MACSTR " joined", MAC2STR(e->mac));
        } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
            wifi_event_ap_stadisconnected_t *e = (wifi_event_ap_stadisconnected_t *)data;
            ESP_LOGI(TAG, "station " MACSTR " left", MAC2STR(e->mac));
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        s_mode = NET_STA;
        esp_timer_stop(s_lost_timer);
        xEventGroupSetBits(s_evt, BIT_GOT_IP);
        ESP_LOGI(TAG, "joined \"%s\", IP %s", s_ssid, s_ip);
    }
}

net_mode_t wifi_mgr_start(const wifi_mgr_config_t *cfg)
{
    s_cfg = *cfg;
    s_evt = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t icfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&icfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));

    const esp_timer_create_args_t targs = { .callback = lost_timer_cb, .name = "wifi_lost" };
    ESP_ERROR_CHECK(esp_timer_create(&targs, &s_lost_timer));

    char ssid[33], pass[65];
    if (!load_creds(ssid, sizeof(ssid), pass, sizeof(pass))) {
        ESP_LOGI(TAG, "no external network configured");
        start_ap();
        return NET_AP;
    }

    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    strlcpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, pass, sizeof(wc.sta.password));
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;
    strlcpy(s_ssid, ssid, sizeof(s_ssid));

    ESP_LOGI(TAG, "connecting to \"%s\" ...", ssid);
    s_sta_wanted = true;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_connect();

    EventBits_t bits = xEventGroupWaitBits(s_evt, BIT_GOT_IP, pdFALSE, pdFALSE,
                                           pdMS_TO_TICKS(s_cfg.sta_timeout_ms));
    if (bits & BIT_GOT_IP) {
        esp_wifi_set_ps(WIFI_PS_NONE);
        return NET_STA;
    }

    ESP_LOGW(TAG, "could not join \"%s\", starting own access point", ssid);
    start_ap();
    return NET_AP;
}

net_mode_t  wifi_mgr_mode(void) { return s_mode; }
const char *wifi_mgr_ip(void)   { return s_ip; }
const char *wifi_mgr_ssid(void) { return s_ssid; }
