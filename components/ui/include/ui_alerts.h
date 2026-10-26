#pragma once
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_alerts_init(void);
void ui_alerts_show(void);
void ui_alerts_hide(void);
void ui_update_alert_icon(void);

#ifdef __cplusplus
}
#endif