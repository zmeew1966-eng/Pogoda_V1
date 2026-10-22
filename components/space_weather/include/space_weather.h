#pragma once
#include <stdint.h>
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

#ifdef __cplusplus
}
#endif