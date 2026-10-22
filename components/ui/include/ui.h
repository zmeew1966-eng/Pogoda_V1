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

/* Map OWM icon code ("01d", "02n", ...) to an ICON_* macro */
const char *ui_weather_icon_from_owm(const char *owm_code);

/* Update all labels from a freshly-fetched OWM result */
void ui_update_weather(const owm_weather_t *w);

/* Update WiFi RSSI label (dBm, negative) */
void ui_update_wifi_rssi(int8_t rssi);

void ui_update_city(const char *city);
void ui_update_wifi_state(bool connected, int8_t rssi);
void ui_set_cards_dots_color(lv_color_t c);
void ui_update_kp(const space_weather_t *sw);
void ui_set_kp_dot_error(void);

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
