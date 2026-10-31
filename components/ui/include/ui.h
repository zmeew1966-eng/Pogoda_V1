#pragma once

#include "lvgl.h"
#include "ui_fonts.h"
#include "ui_icons.h"
#include "owm_client.h"
#include "space_weather.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_init(void);

/* ===== Card status dots ===== */
typedef enum {
    UI_CARD_HUM = 0,
    UI_CARD_PRESS,
    UI_CARD_WIND,
    UI_CARD_UV,
    UI_CARD_KP,
    UI_CARD_AQI,
    UI_CARD_COUNT
} ui_card_t;

typedef enum {
    UI_DOT_BOOT = 0,     /* blue: boot / WiFi up but fetch in flight */
    UI_DOT_OK,           /* green: WiFi up, data OK */
    UI_DOT_FETCH_FAIL,   /* red: WiFi up, fetch failed */
    UI_DOT_OFFLINE,      /* red: WiFi down for long (all cards) */
} ui_dot_state_t;

#define UI_DOT_COLOR_BOOT      0x7FD4FF
#define UI_DOT_COLOR_OK        0x00FF00
#define UI_DOT_COLOR_FAIL      0xFF0000
#define UI_DOT_COLOR_OFFLINE   0xFF0000

void ui_set_dot_state_all(ui_dot_state_t s);
void ui_set_dot_state_card(ui_card_t card, ui_dot_state_t s);

/* Map OWM icon code ("01d", "02n", ...) to an ICON_* macro */
const char *ui_weather_icon_from_owm(const char *owm_code);

/* Update all labels from a freshly-fetched OWM result */
void ui_update_weather(const owm_weather_t *w);

/* Update WiFi RSSI label (dBm, negative) */
void ui_update_wifi_rssi(int8_t rssi);

void ui_update_city(const char *city);
void ui_update_wifi_state(bool connected, int8_t rssi);
void ui_set_cards_dots_color(lv_color_t c);   /* legacy alias */
void ui_update_kp(const space_weather_t *sw);
void ui_set_kp_dot_error(void);               /* legacy alias */

/* Update clock and date labels (UTF-8 strings) */
void ui_update_time(const char *hhmm);
void ui_update_date(const char *d_mmm);

#ifdef __cplusplus
}
#endif

/* ===== Overlays: Wi-Fi list / password / confirm ===== */
void ui_overlays_init(void);
void ui_wifi_overlay_open(void);
void ui_wifi_overlay_close(void);
void ui_show_pass_error(void);
void ui_wifi_connect_success(void);
/* ===== Forecast overlay ===== */
void ui_forecast_overlay_open(void);
void ui_forecast_overlay_close(void);

/* Coords + OWM key for forecast (set after geo/IP-detect) */
void ui_set_coords(double lat, double lon, const char *owm_api_key);
