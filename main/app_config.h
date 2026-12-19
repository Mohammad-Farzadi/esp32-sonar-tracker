#pragma once
/* ============================================================================
 *  Board / project configuration. Everything you may want to change lives here.
 * ========================================================================== */

/* ---- Pins (ESP32-C6 SuperMini) ---- */
/* Distance sensor, servo, status outputs */
#define PIN_TRIG            0     /* ultrasonic TRIG                                      */
#define PIN_ECHO            1     /* ECHO through a 1k/2k divider (sensor on 5V)          */
#define PIN_BUZZER          2     /* PASSIVE buzzer (+) -> GPIO, (-) -> GND               */
#define PIN_SERVO           4     /* servo signal (servo powered separately, common GND)  */
#define PIN_RGB             8     /* onboard WS2812 of the ESP32-C6 SuperMini             */

/* Temperature sensor (optional: the UI can also use a manual temperature) */
#define PIN_LM35            3     /* LM35 OUT -> 1k -> GPIO (+100 nF to GND), ADC1_CH3    */

/* OLED SSD1306 128x64, I2C */
#define PIN_OLED_SDA        6
#define PIN_OLED_SCL        7
#define OLED_I2C_ADDR       0x3C  /* 0x3D on some modules                                 */
#define OLED_ROTATE_180     0     /* 1 = mount the display upside down                    */

/* Buttons, active low (internal pull-up, other leg to GND).
 * Any free GPIO works: check your board's silkscreen and change these if needed. */
#define PIN_BTN_PREV        20    /* up / previous / decrease                             */
#define PIN_BTN_NEXT        18    /* down / next / increase                               */
#define PIN_BTN_OK          19    /* select / confirm (hold = menu / back)                */

/* ---- Distance sensor ---- */
/* Additive distance correction (cm). Changeable at runtime from the UI ("Offset"). */
#define DEF_OFFSET_CM       (-0.8f)

/* ---- Servo (use servo_align to find the right values) ---- */
#define SERVO_MIN_US        500
#define SERVO_MAX_US        2400
#define SERVO_INVERT        false

/* ---- Default runtime parameters (changeable from the UI, then stored in NVS) ---- */
#define DEF_THRESH_CM       15.0f
#define DEF_GATE_CM         25.0f
#define DEF_SWEEP_DEG       9
#define DEF_STEP_DEG        3
#define DEF_TRACK_STEP_DEG  3
#define DEF_MAX_RANGE_CM    200
#define DEF_TEMP_C          20.0f   /* manual air temperature default */
#define DEF_TEMP_SOURCE     TEMP_SRC_MANUAL   /* TEMP_SRC_MANUAL or TEMP_SRC_LM35 */
#define LM35_OFFSET_C       0.0f    /* add a correction after comparing with a reference thermometer */
#define TEMP_READ_PERIOD_MS 2000    /* time between LM35 readings */
#define DEF_SETTLE_MS       45
#define DEF_LOST_SWEEPS     4

/* ---- RGB LED / buzzer ---- */
#define LED_BRIGHTNESS      64    /* 0..255; 24 is hard to see in daylight, raise it if the LED looks dim */
#define DEF_BUZZER_FREQ_HZ  2700  /* typical resonance of a passive buzzer                */

/* ---- Wi-Fi ---- */
/* External network used at boot. Leave empty to start straight in access-point mode.
 * It can also be set from the web UI (stored in NVS, overrides these values). */
#define WIFI_STA_SSID       ""
#define WIFI_STA_PASS       ""
#define WIFI_STA_TIMEOUT_MS 10000     /* give up and become an AP after this long          */
#define WIFI_STA_LOST_MS    30000     /* external network gone this long -> become an AP   */

#define AP_SSID             "SonarTest"
#define AP_PASS             "12345678"
#define AP_CHANNEL          1

/* ---- mDNS: reach the UI at http://<MDNS_HOSTNAME>.local ---- */
#define MDNS_HOSTNAME       "sonar"
#define MDNS_INSTANCE       "Sonar Radar"
