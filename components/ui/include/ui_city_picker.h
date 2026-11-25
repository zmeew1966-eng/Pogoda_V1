#pragma once
#ifdef __cplusplus
extern "C" {
#endif
void ui_city_picker_init(void);
void ui_city_picker_show(void);
void ui_city_picker_hide(void);
void ui_city_picker_set_callback(void (*cb)(int, const char*, float, float, const char*));
void ui_city_picker_set_current(int idx);
#ifdef __cplusplus
}
#endif
