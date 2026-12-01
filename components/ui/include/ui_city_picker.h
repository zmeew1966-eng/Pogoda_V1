/* PATCH_V22_HDR_SYNC : synced with ui/ui_city_picker.h to avoid typedef mismatch */
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Callback invoked when user taps a city row. Called from LVGL thread. */
typedef void (*ui_city_picker_cb_t)(int idx, const char *name_ru,
                                    float lat, float lon,
                                    const char *alert_region_ru);

void ui_city_picker_init(void);                 /* create overlay once */
void ui_city_picker_set_callback(ui_city_picker_cb_t cb);
void ui_city_picker_show(void);
void ui_city_picker_hide(void);
void ui_city_picker_set_current(int idx);       /* highlight current, -1 = none */

#ifdef __cplusplus
}
#endif
