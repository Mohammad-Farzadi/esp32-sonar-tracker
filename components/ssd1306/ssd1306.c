#include "ssd1306.h"
#include <string.h>
#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "ssd1306";

#define PAGES        (SSD1306_H / 8)
#define I2C_TIMEOUT  100      /* ms */

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
uint8_t g_ssd1306_fb[PAGES][SSD1306_W];     /* shared with ssd1306_gfx.c */

static esp_err_t send_cmds(const uint8_t *cmds, size_t n)
{
    uint8_t buf[48];                                 /* the init sequence is 24 bytes + control byte */
    if (n + 1 > sizeof(buf)) return ESP_ERR_INVALID_SIZE;
    buf[0] = 0x00;                                   /* control byte: commands */
    memcpy(buf + 1, cmds, n);
    return i2c_master_transmit(s_dev, buf, n + 1, I2C_TIMEOUT);
}

/* Diagnostics: list every device that answers on the bus. */
static void scan_bus(void)
{
    int found = 0;
    for (uint8_t a = 0x08; a < 0x78; a++) {
        if (i2c_master_probe(s_bus, a, 10) == ESP_OK) {
            ESP_LOGI(TAG, "I2C scan: device at 0x%02X", a);
            found++;
        }
    }
    if (!found) ESP_LOGW(TAG, "I2C scan: nothing answered. Check VCC (3V3), GND, SDA/SCL pins and that they are not swapped");
}

esp_err_t ssd1306_init(const ssd1306_config_t *cfg)
{
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = cfg->sda_gpio,
        .scl_io_num = cfg->scl_gpio,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,        /* most modules also have their own */
    };
    esp_err_t r = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (r != ESP_OK) return r;

    uint8_t addr = cfg->i2c_addr;
    r = i2c_master_probe(s_bus, addr, I2C_TIMEOUT);
    if (r != ESP_OK) {                              /* modules are strapped to 0x3C or 0x3D: try the other one */
        const uint8_t alt = (addr == 0x3C) ? 0x3D : 0x3C;
        if (i2c_master_probe(s_bus, alt, I2C_TIMEOUT) == ESP_OK) {
            ESP_LOGW(TAG, "display answers at 0x%02X, not 0x%02X: using it", alt, addr);
            addr = alt;
            r = ESP_OK;
        }
    }
    if (r != ESP_OK) {
        ESP_LOGW(TAG, "no display at 0x%02X (SDA=GPIO%d SCL=GPIO%d): %s", addr, cfg->sda_gpio, cfg->scl_gpio, esp_err_to_name(r));
        scan_bus();
        i2c_del_master_bus(s_bus);
        s_bus = NULL;
        return r;
    }

    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 400000,
    };
    r = i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev);
    if (r != ESP_OK) { ESP_LOGE(TAG, "add device failed: %s", esp_err_to_name(r)); return r; }

    const uint8_t init[] = {
        0xAE,             /* display off                         */
        0xD5, 0x80,       /* clock divide / oscillator           */
        0xA8, 0x3F,       /* multiplex ratio: 64 rows            */
        0xD3, 0x00,       /* display offset                      */
        0x40,             /* start line 0                        */
        0x8D, 0x14,       /* charge pump on                      */
        0x20, 0x02,       /* page addressing mode                */
        cfg->rotate_180 ? 0xA0 : 0xA1,    /* segment remap       */
        cfg->rotate_180 ? 0xC0 : 0xC8,    /* COM scan direction  */
        0xDA, 0x12,       /* COM pins                            */
        0x81, 0xCF,       /* contrast                            */
        0xD9, 0xF1,       /* pre-charge                          */
        0xDB, 0x40,       /* VCOMH level                         */
        0xA4,             /* follow RAM                          */
        0xA6,             /* normal (not inverted)               */
    };
    r = send_cmds(init, sizeof(init));
    if (r != ESP_OK) { ESP_LOGE(TAG, "init sequence failed: %s", esp_err_to_name(r)); return r; }

    ssd1306_clear();
    r = ssd1306_flush();
    if (r != ESP_OK) { ESP_LOGE(TAG, "first frame failed: %s", esp_err_to_name(r)); return r; }
    ssd1306_set_power(true);
    return ESP_OK;
}

esp_err_t ssd1306_flush(void)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    uint8_t buf[SSD1306_W + 1];
    buf[0] = 0x40;                                   /* control byte: data */
    for (int p = 0; p < PAGES; p++) {
        const uint8_t pos[] = { (uint8_t)(0xB0 | p), 0x00, 0x10 };   /* page, column 0 */
        esp_err_t r = send_cmds(pos, sizeof(pos));
        if (r != ESP_OK) return r;
        memcpy(buf + 1, g_ssd1306_fb[p], SSD1306_W);
        r = i2c_master_transmit(s_dev, buf, sizeof(buf), I2C_TIMEOUT);
        if (r != ESP_OK) return r;
    }
    return ESP_OK;
}

void ssd1306_set_power(bool on)
{
    if (!s_dev) return;
    const uint8_t c = on ? 0xAF : 0xAE;
    send_cmds(&c, 1);
}

void ssd1306_set_contrast(uint8_t level)
{
    if (!s_dev) return;
    const uint8_t c[] = { 0x81, level };
    send_cmds(c, sizeof(c));
}
