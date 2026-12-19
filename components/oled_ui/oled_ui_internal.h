#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "buttons.h"
#include "tracker.h"

/* Private interface between the files of the oled_ui component. */

#define UI_FRAME_MS 66

void ui_notify_change(bool persist);          /* oled_ui.c: forwards to the configured callback */
int  ui_now_ms(void);                         /* oled_ui.c: monotonic milliseconds */

/* oled_ui_radar.c */
void ui_radar_draw(void);
bool ui_target_get(tracker_target_t *out);    /* latest target pushed by the tracker */

/* oled_ui_pages.c */
void ui_header(const char *title, int page_idx, int page_count);   /* inverted title bar */
void ui_info_draw(int page_idx, int page_count);
void ui_network_draw(int page_idx, int page_count);
const char *ui_state_short(void);             /* max 7 chars, for the radar corner */
const char *ui_state_long(void);

/* oled_ui_qr.c */
void ui_qr_set_ap(const char *ssid, const char *pass);   /* NULL ssid = no Wi-Fi QR */
void ui_qr_draw(void);
void ui_qr_toggle(void);                                  /* OK on the QR page: web QR <-> Wi-Fi QR */

/* oled_ui_menu.c */
void ui_menu_open(void);
bool ui_menu_active(void);
void ui_menu_handle(const button_event_t *ev);
void ui_menu_draw(void);
