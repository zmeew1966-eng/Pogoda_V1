#include "ui_kp.h"
#include "ui_icons.h"
#include "esp_log.h"
#include "ui_space_buri.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>

extern const lv_font_t montserrat_14;
extern const lv_font_t montserrat_16;
extern const lv_font_t montserrat_20;
extern const lv_font_t montserrat_24;
extern const lv_font_t montserrat_bold_80;
extern const lv_font_t jetbrains_mono_14;
extern const lv_font_t jetbrains_mono_18;
extern const lv_font_t fa_solid_24;

#define COL_BG_TOP   0x0b1f1a
#define COL_BG_BOT   0x08121a
#define COL_TEXT_DIM 0x8ca39b
#define COL_PANEL_BG 0x142c24

static bool      s_initialized = false;
static lv_obj_t *s_root;
static lv_obj_t *s_badge;
static lv_obj_t *s_badge_lbl;
static lv_obj_t *s_level_lbl;
static void close_cb(lv_event_t *e) { (void)e; ui_kp_hide(); }

/* --- Info card click callbacks (placeholder log; screens wired later) --- */
static void card_buri_cb(lv_event_t *e)       { (void)e; ui_space_buri_show(); }
static void card_buri_month_cb(lv_event_t *e) { (void)e; ESP_LOGI("KP_UI", "Tap: storms_month"); }
static void card_forecast_cb(lv_event_t *e)   { (void)e; ESP_LOGI("KP_UI", "Tap: storm_forecast"); }
static void card_sun_cb(lv_event_t *e)        { (void)e; ESP_LOGI("KP_UI", "Tap: solar_activity"); }

/* --- Info card factory: button + centered wrapping title --- */
static lv_obj_t *create_info_card(lv_obj_t *parent, const char *title, lv_event_cb_t cb)
{
    lv_obj_t *card = lv_button_create(parent);
    lv_obj_set_flex_grow(card, 1);
    lv_obj_set_height(card, LV_PCT(100));
    lv_obj_set_style_bg_color(card, lv_color_hex(COL_PANEL_BG), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 8, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x2a4a3a), 0);
    lv_obj_set_style_border_opa(card, LV_OPA_50, 0);
    lv_obj_set_style_pad_all(card, 4, 0);
    lv_obj_set_layout(card, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(card, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *t = lv_label_create(card);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_font(t, &montserrat_16, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(t, LV_PCT(100));
    return card;
}
void ui_kp_init(void)
{
    if (s_initialized) return;
    s_initialized = true;

    s_root = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_root, lv_color_hex(COL_BG_TOP), 0);
    lv_obj_set_style_bg_grad_color(s_root, lv_color_hex(COL_BG_BOT), 0);
    lv_obj_set_style_bg_grad_dir(s_root, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_root, 0, 0);
    lv_obj_set_style_border_width(s_root, 0, 0);
    lv_obj_set_style_pad_all(s_root, 8, 0);   /* Уменьшили отступы */
    lv_obj_set_style_pad_row(s_root, 4, 0);   /* Уменьшили отступы между строками */
    lv_obj_set_layout(s_root, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(s_root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    /* Header */
    lv_obj_t *head = lv_obj_create(s_root);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, LV_PCT(100), 32);
    lv_obj_set_layout(head, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    /* Spacer слева для центрирования заголовка */
    lv_obj_t *spacer = lv_obj_create(head);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_size(spacer, 32, 32);
    lv_obj_remove_flag(spacer, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *title = lv_label_create(head);
    lv_label_set_text(title, "Космическая погода");
    lv_obj_set_style_text_font(title, &montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_flex_grow(title, 1);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);

    /* Кнопка закрытия (крестик справа) */
    lv_obj_t *back = lv_button_create(head);
    lv_obj_set_size(back, 32, 32);
    lv_obj_set_style_radius(back, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(back, lv_color_hex(0x3B82F6), 0);
    lv_obj_set_style_border_width(back, 0, 0);
    lv_obj_add_event_cb(back, close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, ICON_XMARK);
    lv_obj_set_style_text_font(bl, &fa_solid_24, 0); /* FontAwesome ��� ������ */
    lv_obj_set_style_text_color(bl, lv_color_white(), 0);
    lv_obj_center(bl);

    /* Badge */
    s_badge = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_badge);
    lv_obj_set_size(s_badge, 96, 96); /* Уменьшили размер */
    lv_obj_set_style_radius(s_badge, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_badge, lv_color_hex(0x22c55e), 0);
    lv_obj_set_style_bg_opa(s_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(s_badge, 12, 0);
    lv_obj_set_style_shadow_color(s_badge, lv_color_hex(0x22c55e), 0);
    lv_obj_set_style_shadow_opa(s_badge, LV_OPA_60, 0);

    s_badge_lbl = lv_label_create(s_badge);
    lv_label_set_text(s_badge_lbl, "0");
    lv_obj_set_style_text_font(s_badge_lbl, &montserrat_bold_80, 0);
    lv_obj_set_style_text_color(s_badge_lbl, lv_color_white(), 0);
    lv_obj_center(s_badge_lbl);

    /* Level */
    s_level_lbl = lv_label_create(s_root);
    lv_label_set_text(s_level_lbl, "Спокойно");
    lv_obj_set_style_text_font(s_level_lbl, &montserrat_20, 0);
    lv_obj_set_style_text_color(s_level_lbl, lv_color_hex(0x22c55e), 0);


    /* --- Info cards: 2 columns x 2 rows --- */
    lv_obj_t *grid = lv_obj_create(s_root);
    lv_obj_remove_style_all(grid);
    lv_obj_set_width(grid, LV_PCT(100));
    lv_obj_set_flex_grow(grid, 1);
    lv_obj_set_layout(grid, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(grid, 4, 0);

    lv_obj_t *row1 = lv_obj_create(grid);
    lv_obj_remove_style_all(row1);
    lv_obj_set_width(row1, LV_PCT(100));
    lv_obj_set_flex_grow(row1, 1);
    lv_obj_set_layout(row1, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(row1, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row1, 4, 0);
    create_info_card(row1, "Магнитные бури", card_buri_cb);
    create_info_card(row1, "Магнитные бури\nза месяц", card_buri_month_cb);

    lv_obj_t *row2 = lv_obj_create(grid);
    lv_obj_remove_style_all(row2);
    lv_obj_set_width(row2, LV_PCT(100));
    lv_obj_set_flex_grow(row2, 1);
    lv_obj_set_layout(row2, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(row2, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row2, 4, 0);
    create_info_card(row2, "Прогноз\nмагнитных бурь", card_forecast_cb);
    create_info_card(row2, "Солнечная\nактивность", card_sun_cb);
}

void ui_kp_show(const space_weather_t *data)
{
    if (!s_initialized) ui_kp_init();
    if (!data) return;

    char buf[32];

    lv_obj_set_style_bg_color(s_badge, lv_color_hex(data->color), 0);
    lv_obj_set_style_shadow_color(s_badge, lv_color_hex(data->color), 0);

    snprintf(buf, sizeof(buf), "%d", data->kp);
    lv_label_set_text(s_badge_lbl, buf);
    lv_label_set_text(s_level_lbl, data->level);
    lv_obj_set_style_text_color(s_level_lbl, lv_color_hex(data->color), 0);

    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_kp_hide(void)
{
    if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}