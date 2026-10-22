#pragma once
#include "lvgl.h"
#include "space_weather.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_kp_init(void);
void ui_kp_show(const space_weather_t *data);
void ui_kp_hide(void);

#ifdef __cplusplus
}
#endif