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
bool      space_weather_get_forecast(uint8_t out[24], time_t *t0_utc);
bool      space_weather_get_history(uint8_t out[24], time_t *t0_local);

#ifdef __cplusplus
}
#endif