#include "ui_brightness.h"
#include <stdio.h>
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
static const char *TAG = "BRIGHT";
extern void display_set_backlight(uint8_t pct);
extern const lv_font_t montserrat_16;
extern const lv_font_t montserrat_14;
#define BRIGHT_MIN       10
#define BRIGHT_DEFAULT   50
#define NVS_DEBOUNCE_MS 300

/* PATCH_SMOOTH_SLIDER_BRIGHT: плавное сглаживание яркости */
static int32_t  s_bright_target  = 0;
static int32_t  s_bright_current = 0;
static lv_timer_t *s_bright_timer = NULL;

static void s_bright_apply(int32_t v) {
    display_set_backlight((uint8_t)v);
}

static void s_bright_smooth_tick(lv_timer_t *tmr) {
    int32_t diff = s_bright_target - s_bright_current;
    if (diff == 0) { lv_timer_pause(tmr); return; }
    int32_t step = (int32_t)(diff * 0.18f);
    if (step == 0) step = (diff > 0) ? 1 : -1;
    s_bright_current += step;
    s_bright_apply(s_bright_current);
}

static void s_bright_start_smooth(int32_t val) {
    s_bright_target = val;
    if (!s_bright_timer) {
        s_bright_timer = lv_timer_create(s_bright_smooth_tick, 16, NULL);
        lv_timer_pause(s_bright_timer);
    }
    lv_timer_resume(s_bright_timer);
}

static void s_bright_stop_smooth(int32_t final_val) {
    if (s_bright_timer) lv_timer_pause(s_bright_timer);
    s_bright_current = final_val;
    s_bright_target  = final_val;
    s_bright_apply(final_val);
}

static bool s_initialized = false;
static bool s_loaded      = false;
static lv_obj_t *s_root;
static lv_obj_t *s_slider;
static lv_obj_t *s_val_lbl;
static TaskHandle_t s_nvs_task_handle = NULL;
static volatile int32_t s_pending_brightness = BRIGHT_DEFAULT;
static volatile int32_t s_saved_brightness   = BRIGHT_DEFAULT;
static void close_cb(lv_event_t *e) {
    (void)e;
    ui_brightness_hide();
}
/* Обновление яркости в реальном времени (без записи в NVS) */
static void slider_cb(lv_event_t *e) {
    lv_obj_t *slider = lv_event_get_target(e);
    int val = lv_slider_get_value(slider);
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", val);
    lv_label_set_text(s_val_lbl, buf);
    s_pending_brightness = (int32_t)val;
    s_bright_start_smooth((int32_t)val);
}
/* Безопасная фоновая задача для записи в NVS */
/* DRAM-stack NVS writer with 300 ms debounce (mirrors nvs_save_worker
   in audio_player.c). One notification per release -> one write. */
static void nvs_writer_task(void *arg) {
    (void)arg;
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        /* Debounce: drain notifications within 300 ms. */
        while (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(NVS_DEBOUNCE_MS)) > 0) { /* drain */ }
        nvs_handle_t nvs_h;
        if (nvs_open("storage", NVS_READWRITE, &nvs_h) == ESP_OK) {
            nvs_set_i32(nvs_h, "brightness", s_pending_brightness);
            nvs_commit(nvs_h);
            nvs_close(nvs_h);
            s_saved_brightness = s_pending_brightness;
            ESP_LOGI(TAG, "Saved brightness: %d%%", (int)s_pending_brightness);
        }
    }
}
/* Public save trigger - mirrors audio_player_save_volume() */
void ui_brightness_save(void) {
    if (s_nvs_task_handle) xTaskNotifyGive(s_nvs_task_handle);
}
/* Save on release (same trigger as volume slider) */
static void slider_release_cb(lv_event_t *e) {
    (void)e;
    s_bright_stop_smooth((int32_t)lv_slider_get_value(s_slider));
    s_pending_brightness = (int32_t)lv_slider_get_value(s_slider);
    ui_brightness_save();
    ESP_LOGI(TAG, "Brightness released, saving %d%%", (int)s_pending_brightness);
}
void ui_brightness_load(void) {
    if (s_loaded) return;
    int32_t v = BRIGHT_DEFAULT;
    nvs_handle_t nvs_h;
    if (nvs_open("storage", NVS_READONLY, &nvs_h) == ESP_OK) {
        nvs_get_i32(nvs_h, "brightness", &v);
        nvs_close(nvs_h);
    }
    if (v < BRIGHT_MIN) v = BRIGHT_MIN;
    if (v > 100)        v = 100;
    s_saved_brightness   = v;
    s_pending_brightness = v;
    display_set_backlight((uint8_t)v);
    s_loaded = true;
    ESP_LOGI(TAG, "Loaded brightness: %d%%", (int)v);
}
void ui_brightness_init(void) {
    if (s_initialized) return;
    s_initialized = true;
    /* Ensure NVS value is loaded before building the slider. */
    ui_brightness_load();
    /* Создаем задачу для NVS (стек 3072 байта в Internal RAM) */
    if (s_nvs_task_handle == NULL) {
        xTaskCreate(nvs_writer_task, "nvs_bright", 3072, NULL, 5, &s_nvs_task_handle);
    }
    /* Затемненный фон на весь экран */
    s_root = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(s_root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_50, 0);
    lv_obj_set_style_border_width(s_root, 0, 0);
    lv_obj_set_style_radius(s_root, 0, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_root, close_cb, LV_EVENT_CLICKED, NULL);
    /* Центральная панель */
    lv_obj_t *panel = lv_obj_create(s_root);
    lv_obj_set_size(panel, 280, 140);
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x1B3A5C), 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0x4A7BA6), 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_radius(panel, 12, 0);
    lv_obj_set_style_pad_all(panel, 10, 0);
    lv_obj_set_layout(panel, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(panel, close_cb, LV_EVENT_CLICKED, NULL);
    /* Заголовок и значение */
    lv_obj_t *row = lv_obj_create(panel);
    lv_obj_remove_style_all(row);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_layout(row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *title = lv_label_create(row);
    lv_label_set_text(title, "Яркость");
    lv_obj_set_style_text_font(title, &montserrat_16, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);
    s_val_lbl = lv_label_create(row);
    lv_obj_set_style_text_font(s_val_lbl, &montserrat_16, 0);
    lv_obj_set_style_text_color(s_val_lbl, lv_color_hex(0x7FD4FF), 0);
    /* Ползунок */
    s_slider = lv_slider_create(panel);
    lv_obj_set_width(s_slider, LV_PCT(100));
    lv_slider_set_range(s_slider, 10, 100);
    s_pending_brightness = s_saved_brightness;
    lv_slider_set_value(s_slider, s_saved_brightness, LV_ANIM_OFF);
    s_bright_current = s_saved_brightness;
    s_bright_target  = s_saved_brightness;
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", (int)s_saved_brightness);
    lv_label_set_text(s_val_lbl, buf);
    /* Стилизация ползунка */
    lv_obj_set_style_bg_color(s_slider, lv_color_hex(0x0F2A42), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_slider, lv_color_hex(0x7FD4FF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_slider, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
    lv_obj_add_event_cb(s_slider, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_slider, slider_release_cb, LV_EVENT_RELEASED, NULL);
}
void ui_brightness_show(void) {
    if (!s_initialized) ui_brightness_init();
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}
void ui_brightness_hide(void) {
    if (!s_initialized || !s_root) return;
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}