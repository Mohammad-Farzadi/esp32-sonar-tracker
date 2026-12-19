#include "web_ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_http_server.h"
#include "buzzer.h"
#include "rgb_led.h"
#include "wifi_manager.h"
#include "app_settings.h"
#include "temp_sensor.h"
#include "net_discovery.h"
#include "oled_ui.h"

static const char *TAG = "web_ui";

extern const uint8_t index_html_start[] asm("_binary_index_html_start");

#define WS_MAX_CLIENTS 8
#define DEG2RAD        0.01745329252f

static httpd_handle_t    s_server;
static SemaphoreHandle_t s_ws_mtx;

/* ========================================================================== */
/*                         JSON + WebSocket publishing                        */
/* ========================================================================== */

static void ws_broadcast(const char *msg, size_t len)
{
    if (!s_server || !s_ws_mtx) return;

    int fds[WS_MAX_CLIENTS];
    size_t n = WS_MAX_CLIENTS;

    xSemaphoreTake(s_ws_mtx, portMAX_DELAY);
    if (httpd_get_client_list(s_server, &n, fds) == ESP_OK) {
        httpd_ws_frame_t frame = {
            .final = true,
            .fragmented = false,
            .type = HTTPD_WS_TYPE_TEXT,
            .payload = (uint8_t *)msg,
            .len = len,
        };
        for (size_t i = 0; i < n; i++) {
            if (httpd_ws_get_fd_info(s_server, fds[i]) == HTTPD_WS_CLIENT_WEBSOCKET) {
                httpd_ws_send_frame_async(s_server, fds[i], &frame);
            }
        }
    }
    xSemaphoreGive(s_ws_mtx);
}

static void json_str(char *dst, size_t n, const char *src)
{
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 8 < n; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') { dst[j++] = '\\'; dst[j++] = (char)c; }
        else if (c < 0x20)         { j += (size_t)snprintf(dst + j, n - j, "\\u%04x", c); }
        else                       { dst[j++] = (char)c; }
    }
    dst[j] = 0;
}

static int bg_int(const float *bg, int i) { return bg[i] >= 999.0f ? -1 : (int)lroundf(bg[i]); }

static int build_status(char *b, size_t n, bool with_bg)
{
    tracker_params_t p;
    tracker_params_get(&p);

    char saved_raw[40], saved[100], ssid_e[100];
    wifi_mgr_saved_ssid(saved_raw, sizeof(saved_raw));
    json_str(ssid_e, sizeof(ssid_e), wifi_mgr_ssid());
    json_str(saved, sizeof(saved), saved_raw);

    const char *net = wifi_mgr_mode() == NET_STA ? "sta" : (wifi_mgr_mode() == NET_AP ? "ap" : "none");

    /* live reading of the active temperature sensor (null when manual or not yet valid) */
    char live[40] = "null";
    float lt;
    if (temp_sensor_get_live(&lt)) snprintf(live, sizeof(live), "%.1f", (double)lt);
    const temp_source_t tsrc = temp_sensor_get_source();

    int len = snprintf(b, n,
        "{\"t\":\"st\",\"st\":\"%s\",\"run\":%d,\"mode\":\"%s\",\"bg\":%d,"
        "\"thr\":%.1f,\"gate\":%.1f,\"sw\":%d,\"step\":%d,\"tstep\":%d,"
        "\"rng\":%d,\"temp\":%.1f,\"off\":%.2f,\"lost\":%d,\"settle\":%d,"
        "\"tsrc\":\"%s\",\"tman\":%.1f,\"tlive\":%s,"
        "\"mute\":%d,\"bfreq\":%d,\"led\":%d,\"dsleep\":%d,"
        "\"net\":\"%s\",\"ip\":\"%s\",\"host\":\"%s\",\"ssid\":\"%s\",\"saved\":\"%s\"",
        tracker_state_name(), tracker_is_running() ? 1 : 0,
        tracker_mode_name(tracker_get_mode()), tracker_bg_ready() ? 1 : 0,
        (double)p.thr, (double)p.gate, p.sw, p.step, p.tstep,
        p.rng, (double)temp_sensor_get_effective(), (double)p.off, p.lost, p.settle,
        temp_sensor_source_name(tsrc), (double)temp_sensor_get_manual(), live,
        buzzer_is_muted() ? 1 : 0, buzzer_get_freq(), rgb_led_is_enabled() ? 1 : 0, oled_ui_get_sleep_s(),
        net, wifi_mgr_ip(), net_discovery_host(), ssid_e, saved);

    if (with_bg && len > 0 && (size_t)len < n) {
        float bg[181];
        if (tracker_get_background(bg)) {
            len += snprintf(b + len, n - len, ",\"bgd\":[");
            for (int i = 0; i <= 180 && (size_t)len < n; i++) {
                len += snprintf(b + len, n - len, "%s%d", i ? "," : "", bg_int(bg, i));
            }
            if ((size_t)len < n) len += snprintf(b + len, n - len, "]");
        }
    }
    if ((size_t)len < n) len += snprintf(b + len, n - len, "}");
    return len;
}

void web_ui_publish_status(void)
{
    char b[1200];
    int n = build_status(b, sizeof(b), false);
    if (n > 0 && (size_t)n < sizeof(b)) ws_broadcast(b, (size_t)n);
}

void web_ui_publish_point(int a, float d, bool ok, bool cand)
{
    char b[112];
    int n = snprintf(b, sizeof(b),
        "{\"t\":\"pt\",\"a\":%d,\"d\":%.1f,\"ok\":%d,\"st\":\"%s\",\"m\":%d}",
        a, ok ? (double)d : 0.0, ok ? 1 : 0, tracker_state_name(), cand ? 1 : 0);
    if (n > 0 && (size_t)n < sizeof(b)) ws_broadcast(b, (size_t)n);
}

void web_ui_publish_target(const tracker_target_t *t)
{
    if (!t) {
        static const char none[] = "{\"t\":\"tgt\",\"ok\":0}";
        ws_broadcast(none, sizeof(none) - 1);
        return;
    }
    float ar = t->a * DEG2RAD, var = t->va * DEG2RAD;
    float vx = t->vd * cosf(ar) - t->d * var * sinf(ar);
    float vy = t->vd * sinf(ar) + t->d * var * cosf(ar);

    char b[160];
    int n = snprintf(b, sizeof(b),
        "{\"t\":\"tgt\",\"ok\":1,\"a\":%.1f,\"d\":%.1f,\"vx\":%.1f,\"vy\":%.1f,"
        "\"sp\":%.1f,\"va\":%.1f,\"miss\":%d}",
        (double)t->a, (double)t->d, (double)vx, (double)vy,
        (double)sqrtf(vx * vx + vy * vy), (double)t->va, t->miss);
    if (n > 0 && (size_t)n < sizeof(b)) ws_broadcast(b, (size_t)n);
}

void web_ui_publish_background(const float *bg)
{
    char *b = malloc(1536);
    if (!b) return;
    int len = snprintf(b, 1536, "{\"t\":\"bg\",\"d\":[");
    for (int i = 0; i <= 180; i++) {
        len += snprintf(b + len, 1536 - len, "%s%d", i ? "," : "", bg_int(bg, i));
    }
    len += snprintf(b + len, 1536 - len, "]}");
    ws_broadcast(b, (size_t)len);
    free(b);
}

/* ========================================================================== */
/*                                 HTTP helpers                               */
/* ========================================================================== */

static esp_err_t send_json(httpd_req_t *req, const char *s)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, s, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t send_status(httpd_req_t *req)
{
    char *b = malloc(2560);
    if (!b) return httpd_resp_send_500(req);
    build_status(b, 2560, true);
    esp_err_t r = send_json(req, b);
    free(b);
    return r;
}

/* after a settings change: persist, tell every client, answer the caller */
static esp_err_t commit_and_reply(httpd_req_t *req)
{
    app_settings_save();
    web_ui_publish_status();
    return send_status(req);
}

static bool get_query(httpd_req_t *req, char *q, size_t n)
{
    q[0] = 0;
    return httpd_req_get_url_query_str(req, q, n) == ESP_OK;
}

static bool qf(const char *q, const char *k, float *out)
{
    char v[24];
    if (httpd_query_key_value(q, k, v, sizeof(v)) != ESP_OK) return false;
    *out = strtof(v, NULL);
    return true;
}

static bool qi(const char *q, const char *k, int *out)
{
    char v[24];
    if (httpd_query_key_value(q, k, v, sizeof(v)) != ESP_OK) return false;
    *out = atoi(v);
    return true;
}

static void url_decode(const char *src, char *dst, size_t n)
{
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < n; i++) {
        if (src[i] == '+') dst[j++] = ' ';
        else if (src[i] == '%' && src[i + 1] && src[i + 2]) {
            char h[3] = { src[i + 1], src[i + 2], 0 };
            dst[j++] = (char)strtol(h, NULL, 16);
            i += 2;
        } else dst[j++] = src[i];
    }
    dst[j] = 0;
}

static void restart_cb(void *arg) { (void)arg; esp_restart(); }

static void schedule_restart(int ms)
{
    static esp_timer_handle_t t;
    const esp_timer_create_args_t a = { .callback = restart_cb, .name = "restart" };
    if (!t && esp_timer_create(&a, &t) != ESP_OK) return;
    esp_timer_start_once(t, (uint64_t)ms * 1000ULL);
}

/* ========================================================================== */
/*                                  HTTP handlers                             */
/* ========================================================================== */

static esp_err_t h_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)index_html_start, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_favicon(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t h_status(httpd_req_t *req) { return send_status(req); }

static esp_err_t h_start(httpd_req_t *req) { tracker_start(); web_ui_publish_status(); return send_status(req); }
static esp_err_t h_stop(httpd_req_t *req)  { tracker_stop();  web_ui_publish_status(); return send_status(req); }
static esp_err_t h_recal(httpd_req_t *req) { tracker_recal(); web_ui_publish_status(); return send_status(req); }

static esp_err_t h_mode(httpd_req_t *req)
{
    char q[64], v[16];
    if (get_query(req, q, sizeof(q)) && httpd_query_key_value(q, "m", v, sizeof(v)) == ESP_OK) {
        tracker_set_mode(strcmp(v, "detect") == 0 ? TRACKER_MODE_DETECT : TRACKER_MODE_RADAR);
    }
    return commit_and_reply(req);
}

static esp_err_t h_set(httpd_req_t *req)
{
    char q[256];
    tracker_params_t p;
    tracker_params_get(&p);
    float f; int i;

    if (get_query(req, q, sizeof(q))) {
        if (qf(q, "thr", &f))    p.thr = f;
        if (qf(q, "gate", &f))   p.gate = f;
        if (qi(q, "sw", &i))     p.sw = i;
        if (qi(q, "step", &i))   p.step = i;
        if (qi(q, "tstep", &i))  p.tstep = i;
        if (qi(q, "rng", &i))    p.rng = i;
        if (qf(q, "temp", &f))   temp_sensor_set_manual(f);    /* kept for compatibility: manual value */
        if (qf(q, "off", &f))    p.off = f;
        if (qi(q, "lost", &i))   p.lost = i;
        if (qi(q, "settle", &i)) p.settle = i;
        tracker_params_set(&p);          /* clamps every value */
        tracker_set_air_temp(temp_sensor_get_effective());
    }
    return commit_and_reply(req);
}

/* GET /api/temp?src=manual|lm35[&manual=<C>] */
static esp_err_t h_temp(httpd_req_t *req)
{
    char q[96], v[16];
    float f;
    if (get_query(req, q, sizeof(q))) {
        temp_source_t src;
        if (httpd_query_key_value(q, "src", v, sizeof(v)) == ESP_OK && temp_sensor_source_from_name(v, &src)) {
            temp_sensor_set_source(src);
        }
        if (qf(q, "manual", &f)) temp_sensor_set_manual(f);
        tracker_set_air_temp(temp_sensor_get_effective());
    }
    return commit_and_reply(req);
}

/* GET /api/display?sleep=<seconds, 0 = never> */
static esp_err_t h_display(httpd_req_t *req)
{
    char q[32];
    int i;
    if (get_query(req, q, sizeof(q)) && qi(q, "sleep", &i)) oled_ui_set_sleep_s(i);
    return commit_and_reply(req);
}

static esp_err_t h_servo(httpd_req_t *req)
{
    char q[64];
    int a;
    if (!get_query(req, q, sizeof(q)) || !qi(q, "a", &a)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"err\":\"missing a\"}");
    }
    if (!tracker_manual_angle(a)) {
        httpd_resp_set_status(req, "409 Conflict");
        return send_json(req, "{\"err\":\"running\"}");
    }
    return send_status(req);
}

static esp_err_t h_audio(httpd_req_t *req)
{
    char q[64];
    int i;
    if (get_query(req, q, sizeof(q))) {
        if (qi(q, "freq", &i)) buzzer_set_freq(i);
        if (qi(q, "mute", &i)) buzzer_set_mute(i != 0);
    }
    return commit_and_reply(req);
}

static esp_err_t h_beep(httpd_req_t *req)
{
    char q[64];
    int f = buzzer_get_freq(), ms = 250;
    if (get_query(req, q, sizeof(q))) { qi(q, "f", &f); qi(q, "ms", &ms); }
    buzzer_tone(f, ms);
    return send_status(req);
}

static esp_err_t h_led(httpd_req_t *req)
{
    char q[32];
    int i;
    if (get_query(req, q, sizeof(q)) && qi(q, "on", &i)) rgb_led_set_enabled(i != 0);
    return commit_and_reply(req);
}

/* POST /api/wifi  body: ssid=...&pass=...  (url-encoded) */
static esp_err_t h_wifi(httpd_req_t *req)
{
    char body[320];
    int total = (int)req->content_len;
    if (total <= 0 || total >= (int)sizeof(body)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"err\":\"bad body\"}");
    }
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, body + got, total - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (r <= 0) return ESP_FAIL;
        got += r;
    }
    body[got] = 0;

    char raw_s[128], raw_p[200], ssid[33], pass[65];
    if (httpd_query_key_value(body, "ssid", raw_s, sizeof(raw_s)) != ESP_OK) raw_s[0] = 0;
    if (httpd_query_key_value(body, "pass", raw_p, sizeof(raw_p)) != ESP_OK) raw_p[0] = 0;
    url_decode(raw_s, ssid, sizeof(ssid));
    url_decode(raw_p, pass, sizeof(pass));
    if (!ssid[0]) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_json(req, "{\"err\":\"empty ssid\"}");
    }
    if (wifi_mgr_save_credentials(ssid, pass) != ESP_OK) return httpd_resp_send_500(req);

    ESP_LOGI(TAG, "new Wi-Fi credentials saved for \"%s\", restarting", ssid);
    esp_err_t r = send_json(req, "{\"ok\":1,\"restart\":1}");
    schedule_restart(1500);
    return r;
}

static esp_err_t h_wifi_forget(httpd_req_t *req)
{
    wifi_mgr_forget_credentials();
    esp_err_t r = send_json(req, "{\"ok\":1,\"restart\":1}");
    schedule_restart(1500);
    return r;
}

static esp_err_t h_ws(httpd_req_t *req)
{
    if (req->method == HTTP_GET) {
        ESP_LOGI(TAG, "websocket client connected");
        return ESP_OK;                                  /* handshake is done by httpd */
    }
    httpd_ws_frame_t frame;
    memset(&frame, 0, sizeof(frame));
    frame.type = HTTPD_WS_TYPE_TEXT;
    esp_err_t r = httpd_ws_recv_frame(req, &frame, 0);
    if (r != ESP_OK) return r;
    if (frame.len > 0) {
        if (frame.len > 256) return ESP_FAIL;
        uint8_t *buf = calloc(1, frame.len + 1);
        if (!buf) return ESP_ERR_NO_MEM;
        frame.payload = buf;
        r = httpd_ws_recv_frame(req, &frame, frame.len);   /* incoming messages are ignored */
        free(buf);
    }
    return r;
}

esp_err_t web_ui_start(void)
{
    s_ws_mtx = xSemaphoreCreateMutex();
    if (!s_ws_mtx) return ESP_ERR_NO_MEM;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 24;
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    cfg.send_wait_timeout = 2;
    cfg.recv_wait_timeout = 5;

    esp_err_t r = httpd_start(&s_server, &cfg);
    if (r != ESP_OK) return r;

    const httpd_uri_t uris[] = {
        { .uri = "/",                .method = HTTP_GET,  .handler = h_index },
        { .uri = "/favicon.ico",     .method = HTTP_GET,  .handler = h_favicon },
        { .uri = "/api/status",      .method = HTTP_GET,  .handler = h_status },
        { .uri = "/api/start",       .method = HTTP_GET,  .handler = h_start },
        { .uri = "/api/stop",        .method = HTTP_GET,  .handler = h_stop },
        { .uri = "/api/recal",       .method = HTTP_GET,  .handler = h_recal },
        { .uri = "/api/mode",        .method = HTTP_GET,  .handler = h_mode },
        { .uri = "/api/set",         .method = HTTP_GET,  .handler = h_set },
        { .uri = "/api/temp",        .method = HTTP_GET,  .handler = h_temp },
        { .uri = "/api/display",     .method = HTTP_GET,  .handler = h_display },
        { .uri = "/api/servo",       .method = HTTP_GET,  .handler = h_servo },
        { .uri = "/api/audio",       .method = HTTP_GET,  .handler = h_audio },
        { .uri = "/api/beep",        .method = HTTP_GET,  .handler = h_beep },
        { .uri = "/api/led",         .method = HTTP_GET,  .handler = h_led },
        { .uri = "/api/wifi",        .method = HTTP_POST, .handler = h_wifi },
        { .uri = "/api/wifi_forget", .method = HTTP_GET,  .handler = h_wifi_forget },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        r = httpd_register_uri_handler(s_server, &uris[i]);
        if (r != ESP_OK) return r;
    }

    const httpd_uri_t ws = {
        .uri = "/ws",
        .method = HTTP_GET,
        .handler = h_ws,
        .user_ctx = NULL,
        .is_websocket = true,
        .handle_ws_control_frames = false,
        .supported_subprotocol = NULL,
    };
    return httpd_register_uri_handler(s_server, &ws);
}
