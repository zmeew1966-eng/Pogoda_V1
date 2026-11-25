#include "ui_city_picker.h"
#include "lvgl.h"
static void (*s_cb)(int, const char*, float, float, const char*) = NULL;
void ui_city_picker_init(void) {}
void ui_city_picker_show(void) {}
void ui_city_picker_hide(void) {}
void ui_city_picker_set_callback(void (*cb)(int, const char*, float, float, const char*)) { s_cb = cb; }
void ui_city_picker_set_current(int idx) { (void)idx; }
