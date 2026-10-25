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

static bool s_initialized = false;
static lv_obj_t *s_root;
static lv_obj_t *s_slider;
static lv_obj_t *s_val_lbl;
static TaskHandle_t s_nvs_task_handle = NULL;
static uint8_t s_pending_brightness = 50;
static uint8_t s_saved_brightness = 50;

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

    display_set_backlight((uint8_t)val);
}

/* Безопасная фоновая задача для записи в NVS */
static void nvs_writer_task(void *arg) {
    (void)arg;
    while (1) {
        /* Ждем уведомления от кнопки */
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        nvs_handle_t nvs_h;
        if (nvs_open("storage", NVS_READWRITE, &nvs_h) == ESP_OK) {
            nvs_set_u8(nvs_h, "brightness", s_pending_brightness);
            nvs_commit(nvs_h);
            nvs_close(nvs_h);
            ESP_LOGI(TAG, "Saved brightness: %d%%", s_pending_brightness);
        }
    }
}

/* Закрытие окна (сохранение уже произошло по RELASED) */
static void save_btn_cb(lv_event_t *e) {
    (void)e;
    ui_brightness_hide();
}

/* Сохранение при отпускании ползунка (как у громкости) */
static void slider_release_cb(lv_event_t *e) {
    (void)e;
    s_pending_brightness = lv_slider_get_value(s_slider);
    if (s_nvs_task_handle) {
        xTaskNotifyGive(s_nvs_task_handle);
        ESP_LOGI(TAG, "Brightness released, saving %d%%", s_pending_brightness);
    }
}


void ui_brightness_load(void) {
    nvs_handle_t nvs_h;
    if (nvs_open("storage", NVS_READONLY, &nvs_h) == ESP_OK) {
        nvs_get_u8(nvs_h, "brightness", &s_saved_brightness);
        nvs_close(nvs_h);
    }
    if (s_saved_brightness < 10) s_saved_brightness = 10;
    display_set_backlight(s_saved_brightness);
    ESP_LOGI(TAG, "Loaded brightness: %d%%", s_saved_brightness);
}
void ui_brightness_init(void) {
    if (s_initialized) return;
    s_initialized = true;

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
    
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", s_saved_brightness);
    lv_label_set_text(s_val_lbl, buf);

    /* Стилизация ползунка */
    lv_obj_set_style_bg_color(s_slider, lv_color_hex(0x0F2A42), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_slider, lv_color_hex(0x7FD4FF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_slider, lv_color_hex(0xFFFFFF), LV_PART_KNOB);

    lv_obj_add_event_cb(s_slider, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_slider, slider_release_cb, LV_EVENT_RELEASED, NULL);

    /* Кнопка "ОК" */
    lv_obj_t *ok_btn = lv_btn_create(panel);
    lv_obj_set_size(ok_btn, 100, 30);
    lv_obj_set_style_bg_color(ok_btn, lv_color_hex(0x22C55E), 0);
    lv_obj_set_style_radius(ok_btn, 8, 0);
    lv_obj_add_event_cb(ok_btn, save_btn_cb, LV_EVENT_CLICKED, NULL);
    
    lv_obj_t *ok_lbl = lv_label_create(ok_btn);
    lv_label_set_text(ok_lbl, "Готово");
    lv_obj_set_style_text_font(ok_lbl, &montserrat_16, 0);
    lv_obj_center(ok_lbl);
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