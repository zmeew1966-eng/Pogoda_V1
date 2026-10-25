#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int aqi;
    int pm2_5;
    int pm10;
    int no2;
    int o3;
    int so2;
    int co;
} ui_aqi_data_t;

uint32_t ui_aqi_get_color(int aqi);
void ui_aqi_init(void);
void ui_aqi_show(const ui_aqi_data_t *data);
void ui_aqi_hide(void);

#ifdef __cplusplus
}
#endif
