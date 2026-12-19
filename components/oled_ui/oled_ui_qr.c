#include "oled_ui.h"
#include "oled_ui_internal.h"
#include <stdio.h>
#include <string.h>
#include "qrcode.h"
#include "wifi_manager.h"
#include "net_discovery.h"

/* QR page: left a 64x64 white square holding the code (dark modules = unlit pixels, so
 * phone cameras see the usual dark-on-light polarity), right the matching text.
 * OK cycles through the codes that make sense right now:
 *   Wi-Fi QR  WIFI:T:WPA;S:<ssid>;P:<pass>;;   (only in access-point mode)
 *   name QR   http://sonar.local                (needs mDNS, not every phone resolves it)
 *   IP QR     http://<ip>                       (works everywhere)
 * Version 3 is the largest code that still fits at 2 pixels per module. */

#define QR_VERSION_MAX  3
#define QR_MAX_N        29            /* modules per side of version 3 */
#define BOX             64
#define TEXT_X          66

typedef struct {
    char    text[176];                /* what the cached matrix encodes */
    int     n;                        /* modules per side, 0 = failed / empty */
    uint8_t m[QR_MAX_N][QR_MAX_N];
} qr_cache_t;

typedef enum { VIEW_WIFI = 0, VIEW_NAME, VIEW_IP, VIEW_COUNT } view_t;

static qr_cache_t  s_cache[VIEW_COUNT];
static const char *s_ap_ssid, *s_ap_pass;
static int         s_sel;             /* which of the available codes is shown */

void ui_qr_set_ap(const char *ssid, const char *pass)
{
    s_ap_ssid = ssid;
    s_ap_pass = pass;
}

/* The QR library calls this with the finished code. Version 0.1.0 of the library has no
 * user-data argument, so the target cache is passed through a file-level pointer
 * (only the UI task ever calls ensure(), so this is safe). */
static qr_cache_t *s_target;

static void capture(esp_qrcode_handle_t q)
{
    qr_cache_t *c = s_target;
    if (!c) return;
    const int n = esp_qrcode_get_size(q);
    if (n > QR_MAX_N) { c->n = 0; return; }
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) c->m[y][x] = esp_qrcode_get_module(q, x, y) ? 1 : 0;
    c->n = n;
}

/* (re)encode only when the text changed */
static void ensure(qr_cache_t *c, const char *text)
{
    if (strcmp(c->text, text) == 0) return;
    snprintf(c->text, sizeof(c->text), "%s", text);
    c->n = 0;

    esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
    cfg.display_func = capture;                 /* works with qrcode 0.1.x and 0.2.x */
    cfg.max_qrcode_version = QR_VERSION_MAX;
    s_target = c;
    if (esp_qrcode_generate(&cfg, text) != ESP_OK) c->n = 0;
    s_target = NULL;
}

static void wifi_escape(char *dst, size_t n, const char *s)      /* \ ; , : " must be escaped */
{
    size_t j = 0;
    for (; *s && j + 2 < n; s++) {
        if (strchr("\\;,:\"", *s)) dst[j++] = '\\';
        dst[j++] = *s;
    }
    dst[j] = 0;
}

static bool ap_available(void)
{
    return wifi_mgr_mode() == NET_AP && s_ap_ssid && s_ap_ssid[0];
}

/* the codes that make sense right now, in cycling order */
static int available_views(view_t out[VIEW_COUNT])
{
    int n = 0;
    if (ap_available())          out[n++] = VIEW_WIFI;     /* first thing to do in AP mode: join the network */
    if (net_discovery_host()[0]) out[n++] = VIEW_NAME;
    if (wifi_mgr_ip()[0])        out[n++] = VIEW_IP;
    return n;
}

void ui_qr_toggle(void)
{
    view_t v[VIEW_COUNT];
    const int n = available_views(v);
    if (n > 0) s_sel = (s_sel + 1) % n;
}

static void draw_code(const qr_cache_t *c)
{
    ssd1306_fill_rect(0, 0, BOX, BOX, true);                      /* white square */
    const int scale = 2, off = (BOX - c->n * scale) / 2;
    for (int y = 0; y < c->n; y++)
        for (int x = 0; x < c->n; x++)
            if (c->m[y][x]) ssd1306_fill_rect(off + x * scale, off + y * scale, scale, scale, false);
}

static void line(int y, const char *s)
{
    char b[12];
    snprintf(b, sizeof(b), "%.10s", s);
    ssd1306_text(TEXT_X, y, b, 1);
}

void ui_qr_draw(void)
{
    view_t v[VIEW_COUNT];
    const int n = available_views(v);
    if (n == 0) {                                                /* nothing to point at yet */
        ssd1306_text((SSD1306_W - ssd1306_text_width("NO NETWORK YET", 1)) / 2, 28, "NO NETWORK YET", 1);
        return;
    }
    const int idx = s_sel % n;
    const view_t view = v[idx];
    const char *ip = wifi_mgr_ip();
    const char *host = net_discovery_host();

    char payload[176];                                           /* 13 + 71 + 3 + 71 + 2 + NUL at most */
    if (view == VIEW_WIFI) {
        char ssid[72], pass[72];
        wifi_escape(ssid, sizeof(ssid), s_ap_ssid);
        if (s_ap_pass && s_ap_pass[0]) {
            wifi_escape(pass, sizeof(pass), s_ap_pass);
            snprintf(payload, sizeof(payload), "WIFI:T:WPA;S:%s;P:%s;;", ssid, pass);
        } else {
            snprintf(payload, sizeof(payload), "WIFI:T:nopass;S:%s;;", ssid);
        }
    } else {
        snprintf(payload, sizeof(payload), "http://%.100s", view == VIEW_NAME ? host : ip);
    }

    qr_cache_t *c = &s_cache[view];
    ensure(c, payload);
    if (c->n > 0) draw_code(c);
    else          ssd1306_text(TEXT_X, 28, "QR ERROR", 1);

    /* text column */
    line(0, "SCAN TO");
    if (n > 1) {                                                 /* position, e.g. 2/3, top right */
        char pos[24];
        snprintf(pos, sizeof(pos), "%d/%d", idx + 1, n);
        ssd1306_text(SSD1306_W - ssd1306_text_width(pos, 1), 0, pos, 1);
    }
    line(9, view == VIEW_WIFI ? "JOIN WIFI" : "OPEN UI");

    if (view == VIEW_WIFI) {
        line(21, "SSID");
        line(30, s_ap_ssid);
        line(39, "PASS");
        line(48, s_ap_pass && s_ap_pass[0] ? s_ap_pass : "NONE");
    } else if (view == VIEW_NAME) {
        char a[16], b[16] = "";                                  /* "sonar" + ".local" */
        const char *dot = strchr(host, '.');
        if (dot) { snprintf(a, sizeof(a), "%.*s", (int)(dot - host), host); snprintf(b, sizeof(b), "%.10s", dot); }
        else     { snprintf(a, sizeof(a), "%.10s", host); }
        line(21, "NAME");
        line(30, a);
        line(39, b);
    } else {
        char a[16], b[16] = "";                                  /* split the IP after the 2nd dot to fit */
        const char *p = strchr(ip, '.');
        p = p ? strchr(p + 1, '.') : NULL;
        if (p) { snprintf(a, sizeof(a), "%.*s", (int)(p + 1 - ip), ip); snprintf(b, sizeof(b), "%.10s", p + 1); }
        else   { snprintf(a, sizeof(a), "%.10s", ip); }
        line(21, "ADDRESS");
        line(30, a);
        line(39, b);
    }
    if (n > 1) line(57, "OK:NEXT");
}
