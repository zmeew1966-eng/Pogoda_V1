#include "ui_aqi.h"
#include "esp_log.h"
extern const lv_font_t montserrat_12;
extern const lv_font_t montserrat_14;
extern const lv_font_t montserrat_16;
extern const lv_font_t montserrat_18;
extern const lv_font_t montserrat_20;
extern const lv_font_t montserrat_32;
extern const lv_font_t montserrat_40;
extern const lv_font_t montserrat_48;
extern const lv_font_t montserrat_bold_80;
extern const lv_font_t jetbrains_mono_14;
extern const lv_font_t jetbrains_mono_18;

#include <stdio.h>
#include <string.h>
#include <stdbool.h>

/* Project custom fonts */

/* Colors from HTML */
#define COL_BG_TOP     0x0b1f1a
#define COL_BG_BOT     0x08121a
#define COL_TEXT       0xeaf6f1
#define COL_TEXT_DIM   0x8ca39b
#define COL_PANEL_BG   0x142c24
#define COL_WHITE      0xffffff

typedef struct {
    int max;
    uint32_t color;
    const char *label;
    const char *desc;
    int seg_idx;
} aqi_level_t;

static const aqi_level_t levels[] = {
    { 50, 0x22c55e, "Хорошо",      "Воздух чистый. Можно гулять.", 0 },
    { 100, 0xfacc15, "Умеренно",   "Приемлемо для большинства.", 1 },
    { 150, 0xfb923c, "Чувств.",    "Чувствительным - ограничить время на улице.", 2 },
    { 200, 0xef4444, "Вредно",     "Сократите время на улице.", 3 },
    { 300, 0xa855f7, "Оч. вредно", "Оставайтесь в помещении.", 4 },
    { 9999, 0x7f1d1d, "Опасно",    "Не выходите на улицу.", 5 }
};

static const uint32_t seg_colors[6] = { 0x22c55e, 0xfacc15, 0xfb923c, 0xef4444, 0xa855f7, 0x7f1d1d };
static const char *scale_labels[6] = { "Хорошо", "Умеренно", "Чувств.", "Вредно", "Оч. вр.", "Опасно" };

uint32_t ui_aqi_get_color(int aqi) {
    if (aqi <= 50)  return 0x22c55e;
    if (aqi <= 100) return 0xfacc15;
    if (aqi <= 150) return 0xfb923c;
    if (aqi <= 200) return 0xef4444;
    if (aqi <= 300) return 0xa855f7;
    return 0x7f1d1d;
}

static bool s_initialized = false;
static lv_obj_t *s_root;

static lv_obj_t *s_badge;
static lv_obj_t *s_badge_lbl;
static lv_obj_t *s_status_lbl;
static lv_obj_t *s_desc_lbl;
static lv_obj_t *s_p_vals[6];
static lv_obj_t *s_p_cards[6];
static lv_obj_t *s_p_names[6];
static lv_obj_t *s_segs[6];

static uint32_t get_pollutant_color(int idx, int val) {
    /* Пороги EU CAQI (µg/m³) — 6 уровней включая "Опасно" */
    switch (idx) {
    case 0: /* PM2.5: Good<10, Fair<20, Mod<25, Poor<50, VeryPoor<75, Hazardous>=75 */
        if (val < 10) return 0x22c55e;
        if (val < 20) return 0xfacc15;
        if (val < 25) return 0xfb923c;
        if (val < 50) return 0xef4444;
        if (val < 75) return 0xa855f7;
        return 0x7f1d1d;
    case 1: /* PM10: Good<20, Fair<40, Mod<50, Poor<100, VeryPoor<150, Hazardous>=150 */
        if (val < 20) return 0x22c55e;
        if (val < 40) return 0xfacc15;
        if (val < 50) return 0xfb923c;
        if (val < 100) return 0xef4444;
        if (val < 150) return 0xa855f7;
        return 0x7f1d1d;
    case 2: /* NO2: Good<40, Fair<70, Mod<150, Poor<200, VeryPoor<200, Hazardous>=200 */
        if (val < 40) return 0x22c55e;
        if (val < 70) return 0xfacc15;
        if (val < 150) return 0xfb923c;
        if (val < 200) return 0xef4444;
        if (val < 200) return 0xa855f7;
        return 0x7f1d1d;
    case 3: /* O3: Good<50, Fair<100, Mod<130, Poor<240, VeryPoor<240, Hazardous>=240 */
        if (val < 50) return 0x22c55e;
        if (val < 100) return 0xfacc15;
        if (val < 130) return 0xfb923c;
        if (val < 240) return 0xef4444;
        if (val < 240) return 0xa855f7;
        return 0x7f1d1d;
    case 4: /* SO2: Good<20, Fair<80, Mod<250, Poor<350, VeryPoor<350, Hazardous>=350 */
        if (val < 20) return 0x22c55e;
        if (val < 80) return 0xfacc15;
        if (val < 250) return 0xfb923c;
        if (val < 350) return 0xef4444;
        if (val < 350) return 0xa855f7;
        return 0x7f1d1d;
    case 5: /* CO: Good<2500, Fair<5000, Mod<7500, Poor<10000, VeryPoor<10000, Hazardous>=10000 */
        if (val < 2500) return 0x22c55e;
        if (val < 5000) return 0xfacc15;
        if (val < 7500) return 0xfb923c;
        if (val < 10000) return 0xef4444;
        if (val < 10000) return 0xa855f7;
        return 0x7f1d1d;
    }
    return 0xffffff;
}

static void close_cb(lv_event_t *e)
{
    (void)e;
    ui_aqi_hide();
}

static void apply_data(const ui_aqi_data_t *data)
{
    if (!data) return;

    int aqi = data->aqi;
    const aqi_level_t *lvl = &levels[5];
    for (int i = 0; i < 6; i++) {
        if (aqi <= levels[i].max) {
            lvl = &levels[i];
            break;
        }
    }

    char buf[32];

    /* Badge */
    lv_obj_set_style_bg_color(s_badge, lv_color_hex(lvl->color), 0);
    lv_obj_set_style_shadow_color(s_badge, lv_color_hex(lvl->color), 0);
    lv_color_t text_col = (lvl->seg_idx <= 2) ? lv_color_hex(0x000000) : lv_color_hex(0xffffff);
    lv_obj_set_style_text_color(s_badge_lbl, text_col, 0);
    snprintf(buf, sizeof(buf), "%d", aqi);
    lv_label_set_text(s_badge_lbl, buf);

    /* Логируем общий AQI */
    ESP_LOGI("AQI", "Total AQI = %d (color: 0x%06X)", aqi, lvl->color);

    /* Text */
    lv_label_set_text(s_status_lbl, lvl->label);
    lv_obj_set_style_text_color(s_status_lbl, lv_color_hex(lvl->color), 0);
    lv_label_set_text(s_desc_lbl, lvl->desc);

    /* Pollutants */
    int vals[6] = { data->pm2_5, data->pm10, data->no2, data->o3, data->so2, data->co };
    for (int i = 0; i < 6; i++) {
        snprintf(buf, sizeof(buf), "%d", vals[i]);
        lv_label_set_text(s_p_vals[i], buf);
        
        /* Логируем сырые значения для диагностики */
        ESP_LOGI("AQI", "Pol[%d]: val=%d -> color=0x%06X", i, vals[i], get_pollutant_color(i, vals[i]));

        /* Красим фон и рамку карточки в зависимости от концентрации */
        if (s_p_cards[i]) {
            uint32_t c = get_pollutant_color(i, vals[i]);
            lv_obj_set_style_bg_color(s_p_cards[i], lv_color_hex(c), 0);
            lv_obj_set_style_bg_opa(s_p_cards[i], LV_OPA_60, 0);      /* Увеличили плотность до 60% */
            lv_obj_set_style_border_color(s_p_cards[i], lv_color_hex(c), 0);
            lv_obj_set_style_border_opa(s_p_cards[i], LV_OPA_COVER, 0);
            
            /* Контрастный текст: черный для светлых, белый для темных */
            lv_color_t txt = (c == 0xEF4444 || c == 0xA855F7) ? lv_color_white() : lv_color_black();
            if (s_p_vals[i]) lv_obj_set_style_text_color(s_p_vals[i], txt, 0);
            if (s_p_names[i]) lv_obj_set_style_text_color(s_p_names[i], txt, 0);
        }
    }

    /* Scale bar highlight */
    for (int i = 0; i < 6; i++) {
        lv_obj_set_style_bg_color(s_segs[i], lv_color_hex(seg_colors[i]), 0);
        if (i == lvl->seg_idx) {
            lv_obj_set_style_outline_width(s_segs[i], 2, 0);
            lv_obj_set_style_outline_color(s_segs[i], lv_color_hex(0xffffff), 0);
            lv_obj_set_style_outline_opa(s_segs[i], LV_OPA_COVER, 0);
        } else {
            lv_obj_set_style_outline_width(s_segs[i], 0, 0);
        }
    }
}

void ui_aqi_init(void)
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
    lv_obj_set_style_pad_all(s_root, 10, 0);
    lv_obj_set_style_pad_row(s_root, 6, 0);
    lv_obj_set_layout(s_root, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(s_root, LV_FLEX_FLOW_COLUMN);

    /* Head */
    lv_obj_t *head = lv_obj_create(s_root);
    lv_obj_remove_style_all(head);
    lv_obj_set_width(head, LV_PCT(100));
    lv_obj_set_height(head, LV_SIZE_CONTENT);
    lv_obj_set_layout(head, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_bottom(head, 8, 0);
    lv_obj_set_style_border_side(head, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(head, 1, 0);
    lv_obj_set_style_border_color(head, lv_color_hex(0x22c55e), 0);
    lv_obj_set_style_border_opa(head, LV_OPA_20, 0);

    lv_obj_t *title = lv_label_create(head);
    lv_obj_set_flex_grow(title, 1);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(title, "Качество воздуха");
    lv_obj_set_style_text_color(title, lv_color_hex(COL_TEXT), 0);
    lv_obj_set_style_text_font(title, &montserrat_16, 0);

    lv_obj_t *close_btn = lv_button_create(head);
    lv_obj_set_size(close_btn, 28, 28);
    lv_obj_set_style_bg_opa(close_btn, LV_OPA_10, 0);
    lv_obj_set_style_radius(close_btn, 8, 0);
    lv_obj_set_style_border_width(close_btn, 1, 0);
    lv_obj_set_style_border_color(close_btn, lv_color_hex(COL_TEXT), 0);
    lv_obj_set_style_border_opa(close_btn, LV_OPA_20, 0);
    lv_obj_set_style_text_color(close_btn, lv_color_hex(COL_TEXT), 0);
    lv_obj_add_event_cb(close_btn, close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *close_lbl = lv_label_create(close_btn);
    lv_label_set_text(close_lbl, LV_SYMBOL_CLOSE);
    lv_obj_center(close_lbl);

    /* Body (Row) */
    lv_obj_t *body = lv_obj_create(s_root);
    lv_obj_remove_style_all(body);
    lv_obj_set_width(body, LV_PCT(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_layout(body, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(body, 12, 0);

    /* Body Left (Badge) */
    lv_obj_t *left = lv_obj_create(body);
    lv_obj_remove_style_all(left);
    lv_obj_set_width(left, 145);
    lv_obj_set_height(left, LV_PCT(100));
    lv_obj_set_layout(left, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(left, 6, 0);
    lv_obj_set_style_pad_row(left, 2, 0);

    s_badge = lv_obj_create(left);
    lv_obj_remove_style_all(s_badge);
    lv_obj_set_size(s_badge, 110, 110);
    lv_obj_set_style_radius(s_badge, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_badge, lv_color_hex(0x22c55e), 0);
    lv_obj_set_style_shadow_width(s_badge, 0, 0);
    lv_obj_set_style_shadow_opa(s_badge, LV_OPA_40, 0);

    s_badge_lbl = lv_label_create(s_badge); if (!s_badge_lbl) { ESP_LOGE("AQI", "OOM badge_lbl"); return; }
    lv_label_set_text(s_badge_lbl, "0");
    lv_obj_set_style_text_color(s_badge_lbl, lv_color_hex(0x000000), 0);
    lv_obj_set_style_text_font(s_badge_lbl, &montserrat_48, 0); 
    lv_obj_center(s_badge_lbl);

    s_status_lbl = lv_label_create(left); if (!s_status_lbl) { ESP_LOGE("AQI", "OOM status_lbl"); return; }
    lv_label_set_text(s_status_lbl, "");
    lv_obj_set_style_text_font(s_status_lbl, &montserrat_16, 0);

    s_desc_lbl = lv_label_create(left); if (!s_desc_lbl) { ESP_LOGE("AQI", "OOM desc_lbl"); return; }
    lv_label_set_text(s_desc_lbl, "");
    lv_obj_set_style_text_color(s_desc_lbl, lv_color_hex(COL_TEXT_DIM), 0);
        lv_obj_set_style_text_align(s_desc_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_desc_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_desc_lbl, 130);
    lv_obj_set_style_pad_hor(s_desc_lbl, 0, 0);
    lv_obj_set_style_text_font(s_desc_lbl, &montserrat_14, 0); // Чуть крупнее для читаемости
    lv_obj_set_flex_grow(s_desc_lbl, 1);
    lv_obj_set_style_pad_left(s_desc_lbl, 6, 0);

    /* Body Right (Grid 2x3) */
    lv_obj_t *right = lv_obj_create(body);
    lv_obj_remove_style_all(right);
    lv_obj_set_flex_grow(right, 1);
    lv_obj_set_height(right, LV_PCT(100));
    lv_obj_set_style_pad_right(right, 4, 0); /* Чтобы 3-я колонка не прилипала к краю */
    lv_obj_set_style_pad_right(right, 4, 0); /* Чтобы 3-я колонка не прилипала к краю */
    
    static lv_coord_t col_dsc[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
    static lv_coord_t row_dsc[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
    lv_obj_set_grid_dsc_array(right, col_dsc, row_dsc);
    lv_obj_set_style_pad_gap(right, 6, 0);

    const char *p_names[6] = { "PM 2.5", "PM 10", "NO2", "O3", "SO2", "CO" };
    
    for (int i = 0; i < 6; i++) {
        int col = i % 2;
        int row = i / 2;

        lv_obj_t *p = lv_obj_create(right);
        s_p_cards[i] = p;
        lv_obj_remove_style_all(p);
        lv_obj_set_grid_cell(p, LV_GRID_ALIGN_STRETCH, col, 1, LV_GRID_ALIGN_STRETCH, row, 1);
        lv_obj_set_style_bg_color(p, lv_color_hex(COL_WHITE), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_10, 0);
        lv_obj_set_style_border_width(p, 1, 0);
        lv_obj_set_style_border_color(p, lv_color_hex(COL_WHITE), 0);
        lv_obj_set_style_border_opa(p, LV_OPA_10, 0);
        lv_obj_set_style_radius(p, 8, 0);
        lv_obj_set_style_pad_left(p, 8, 0);
        lv_obj_set_style_pad_top(p, 4, 0);
        lv_obj_set_style_pad_bottom(p, 4, 0);
        lv_obj_set_layout(p, LV_LAYOUT_FLEX);
        lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);

        // 1. Название (сверху)
        lv_obj_t *name = lv_label_create(p);
        s_p_names[i] = name;
        lv_label_set_text(name, p_names[i]);
        lv_obj_set_style_text_color(name, lv_color_hex(COL_TEXT_DIM), 0);
        lv_obj_set_style_text_font(name, &montserrat_18, 0);
        lv_obj_set_style_pad_top(name, 2, 0);

        // 2. Контейнер для значения и единиц (снизу, в строку)
        lv_obj_t *val_row = lv_obj_create(p);
        lv_obj_remove_style_all(val_row);
        lv_obj_set_width(val_row, LV_PCT(100));
        lv_obj_set_flex_grow(val_row, 1);
        lv_obj_set_layout(val_row, LV_LAYOUT_FLEX);
        lv_obj_set_flex_flow(val_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(val_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        lv_obj_set_style_pad_bottom(val_row, 2, 0); /* Отступ снизу для всей строки */
        lv_obj_set_style_pad_column(val_row, 4, 0);

        // Значение (крупный шрифт)
        s_p_vals[i] = lv_label_create(val_row);
        lv_label_set_text(s_p_vals[i], "-");
        lv_obj_set_style_text_color(s_p_vals[i], lv_color_hex(COL_WHITE), 0);
        lv_obj_set_style_text_font(s_p_vals[i], &montserrat_32, 0);
        
        // Единицы измерения (мелкий шрифт)
                lv_obj_t *unit = lv_label_create(val_row);
        lv_label_set_text(unit, "мкг/м3");
        lv_obj_set_style_text_color(unit, lv_color_hex(COL_TEXT_DIM), 0);
        lv_obj_set_style_text_font(unit, &montserrat_18, 0);
        lv_obj_set_style_pad_bottom(unit, 6, 0); /* Выравнивание по базовой линии цифры */
        lv_label_set_text(unit, "мкг/м3");
        lv_obj_set_style_text_color(unit, lv_color_hex(COL_TEXT_DIM), 0);
        lv_obj_set_style_text_font(unit, &montserrat_18, 0);
        lv_obj_set_style_pad_bottom(unit, 6, 0); /* Прижимаем к низу */
        lv_obj_set_style_pad_left(unit, 2, 0); // Выравнивание по базовой линии
    }

    /* Bottom scale */
    lv_obj_t *bottom = lv_obj_create(s_root);
    lv_obj_remove_style_all(bottom);
    lv_obj_set_width(bottom, LV_PCT(100));
    lv_obj_set_height(bottom, LV_SIZE_CONTENT);
    lv_obj_set_layout(bottom, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(bottom, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(bottom, 6, 0);
    lv_obj_set_style_border_side(bottom, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(bottom, 1, 0);
    lv_obj_set_style_border_color(bottom, lv_color_hex(COL_WHITE), 0);
    lv_obj_set_style_border_opa(bottom, LV_OPA_10, 0);

    lv_obj_t *bar = lv_obj_create(bottom);
    lv_obj_remove_style_all(bar);
    lv_obj_set_width(bar, LV_PCT(100));
    lv_obj_set_height(bar, 8);
    lv_obj_set_layout(bar, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(bar, 1, 0);

    for (int i = 0; i < 6; i++) {
        s_segs[i] = lv_obj_create(bar);
        lv_obj_remove_style_all(s_segs[i]);
        lv_obj_set_flex_grow(s_segs[i], 1);
        lv_obj_set_height(s_segs[i], LV_PCT(100));
        lv_obj_set_style_bg_color(s_segs[i], lv_color_hex(seg_colors[i]), 0);
        lv_obj_set_style_bg_opa(s_segs[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s_segs[i], 2, 0);
    }

    lv_obj_t *lbls = lv_obj_create(bottom);
    lv_obj_remove_style_all(lbls);
    lv_obj_set_width(lbls, LV_PCT(100));
    lv_obj_set_height(lbls, LV_SIZE_CONTENT);
    lv_obj_set_layout(lbls, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(lbls, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(lbls, 1, 0);
    lv_obj_set_style_pad_top(lbls, 4, 0);

    for (int i = 0; i < 6; i++) {
        lv_obj_t *l = lv_label_create(lbls);
        if (!l) { ESP_LOGE("AQI", "OOM scale_label[%d]", i); s_initialized = false; return; }
        lv_label_set_text(l, scale_labels[i]);
        lv_obj_set_flex_grow(l, 1);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(COL_TEXT_DIM), 0);
        lv_obj_set_style_text_font(l, &montserrat_14, 0);
    }
}

void ui_aqi_show(const ui_aqi_data_t *data)
{
    if (!s_initialized) ui_aqi_init();
    apply_data(data);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_aqi_hide(void)
{
    if (!s_initialized || !s_root) return;
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}
