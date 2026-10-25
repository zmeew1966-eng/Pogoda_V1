#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_CHART_METRIC_HUMIDITY = 0,
    UI_CHART_METRIC_PRESSURE,
    UI_CHART_METRIC_COUNT
} ui_chart_metric_t;

void ui_chart_set_data(const int32_t *hum, const int32_t *press);
void ui_chart_add_point(int32_t hum, int32_t press);
void ui_chart_load_history(void);
void ui_chart_init(void);
void ui_chart_show(ui_chart_metric_t metric);
void ui_chart_hide(void);

#ifdef __cplusplus
}
#endif
