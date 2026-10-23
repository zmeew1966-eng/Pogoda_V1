#pragma once
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_space_buri_init(void);
void ui_space_buri_show(void);    /* history 3 days (kp_RAL5) */
void ui_space_buri_hide(void);

void ui_space_fc_show(void);      /* forecast 3 days (kpf_G0NM) */
void ui_space_fc_hide(void);

#ifdef __cplusplus
}
#endif