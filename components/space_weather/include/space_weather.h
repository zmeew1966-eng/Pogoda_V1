#pragma once
#include <stdint.h>
#include <time.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int      kp;          /* current Kp index 0..9 */
    float    max_kp;      /* daily maximum Kp */
    int      ap;          /* planetary Ap index */
    int      f10;         /* F10.7 solar flux */
    int      sn;          /* sunspot number */
    char     date[12];    /* "2026-10-21" */
    char     level[64];   /* human-readable level text */
    uint32_t color;       /* RGB888 level color */
} space_weather_t;

esp_err_t space_weather_fetch(space_weather_t *out);
esp_err_t space_weather_fetch_forecast(void);
/* get_forecast/get_history: out[i] = Kp * 10 (tenths, 0..90) */
bool      space_weather_get_forecast(uint8_t out[24], time_t *t0_utc);
bool      space_weather_get_history(uint8_t out[24], time_t *t0_local);
int       space_weather_get_forecast_tz(void);   /* source tzone hour: +9, -6, ... */
int       space_weather_get_history_tz(void);

/* Month Kp (kpm_RAL5): out[i] = Kp * 10, 0..90, 31 days */
esp_err_t space_weather_fetch_month(void);
bool      space_weather_get_month(uint8_t out[31], time_t *t0_local);
int       space_weather_get_month_tz(void);

#ifdef __cplusplus
}
#endif