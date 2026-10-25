#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float temp_c;
    float feels_like_c;
    int   humidity;          /* % */
    int   pressure_mmhg;     /* converted from hPa */
    float wind_ms;
    float precip_mm;         /* rain.1h or snow.1h */
    float visibility_km;
    int   aqi;               /* mapped to 0..200 scale */
    char  aqi_text[32];      /* UTF-8 */
    int   pm2_5;
    int   pm10;
    int   no2;
    int   o3;
    int   so2;
    int   co;
    int   uvi;               /* UV Index */
    char  alert_event[64];   /* Заголовок алерта */
    char  alert_desc[256];   /* Описание алерта */
    char  condition[48];     /* OWM description, UTF-8, capitalized */
    char  icon_code[8];      /* "01d", "02n", ... */
    char  city[48];
    int64_t sunrise;
    int64_t sunset;
} owm_weather_t;

/* Структура для истории графиков */
typedef struct {
    int humidity[72];
    int pressure[72];
    int count;
} owm_history_t;

#define FORECAST_DAYS 5
typedef struct {
    char    date[8];
    char    dow[8];
    int8_t  tmax;
    int8_t  tmin;
    uint8_t precip;
    uint8_t wind_ms;
    uint8_t humidity;
    char    icon_code[8];
    bool    is_today;
} forecast_day_t;

esp_err_t owm_client_fetch_history(const char *api_key, double lat, double lon, owm_history_t *out);
esp_err_t owm_client_fetch_by_coord(const char *api_key, double lat, double lon,
                           const char *lang, owm_weather_t *out);

esp_err_t owm_client_fetch(const char *api_key,
                           const char *city,
                           const char *lang,
                           owm_weather_t *out);

esp_err_t owm_client_fetch_forecast(const char *api_key, double lat, double lon,
                                     const char *lang, forecast_day_t *out,
                                     int count, int *got);

#ifdef __cplusplus
}
#endif