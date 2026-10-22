#include "ui_space_buri.h"
#include "ui_icons.h"
#include "space_weather.h"
#include "esp_log.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>

extern const lv_font_t montserrat_12;
extern const lv_font_t montserrat_14;
extern const lv_font_t montserrat_16;
extern const lv_font_t fa_solid_16;
extern const lv_font_t fa_solid_24;

#define COL_BG_TOP   0x0b1f1a
#define COL_BG_BOT   0x08121a
#define COL_TEXT_DIM 0x8ca39b
#define COL_CALM     0x00FF00
#define COL_EXCITED  0xFFCC00
#define COL_STORM    0xFF0000

/* Fallback Kp when xras forecast unavailable */
static const uint8_t s_fallback_kp[24] = {
    1, 1, 1, 1, 2, 2, 3, 3,
    3, 4, 5, 2, 2, 2, 3, 4,
    5, 2, 3, 3, 2, 0, 0, 0,
};
static uint8_t   s_kp[24];
static time_t    s_forecast_t0 = 0;
static bool      s_have_forecast = false;

static bool      s_initialized = false;
static lv_obj_t *s_root;
static lv_obj_t *s_chart_area;
static lv_obj_t *s_bars[24];

static void close_cb(lv_event_t *e) { (void)e; ui_space_buri_hide(); }

static uint32_t kp_color(int kp) {
    if (kp >= 6) return COL_STORM;
    if (kp == 5) return COL_EXCITED;
    return COL_CALM;
}

static void compute_dates(char dates[3][24]) {
    time_t base;
    if (s_have_forecast && s_forecast_t0 != 0) {
        base = s_forecast_t0;
    } else {
        base = time(NULL);
        struct tm tm_now;
        localtime_r(&base, &tm_now);
        if (tm_now.tm_year < 120) {
            strcpy(dates[0], "-- ---");
            strcpy(dates[1], "-- ---");
            strcpy(dates[2], "-- ---");
            return;
        }
        struct tm t0 = tm_now;
        t0.tm_hour = 0; t0.tm_min = 0; t0.tm_sec = 0;
        base = mktime(&t0);
    }
    static const char *months[] = {
        "января","февраля","марта","апреля","мая","июня",
        "июля","августа","сентября","октября","ноября","декабря"
    };
    for (int i = 0; i < 3; i++) {
        time_t t = base + (time_t)i * 86400;
        struct tm tm_d;
        localtime_r(&t, &tm_d);
        // %c сдвигает первый байт UTF-8 кириллицы в верхний регистр (о -> О)
        snprintf(dates[i], 24, "%d %c%s %d", tm_d.tm_mday, (char)(months[tm_d.tm_mon][0] - 32), months[tm_d.tm_mon] + 1, tm_d.tm_year + 1900);
    }
}

static void reposition_bars(void) {
    if (!s_chart_area) return;
    int32_t cw = lv_obj_get_content_width(s_chart_area);
    int32_t ch = lv_obj_get_content_height(s_chart_area);
    if (cw <= 0 || ch <= 0) return;
    int slot_w = cw / 24;
    if (slot_w < 2) slot_w = 2;
    int bar_w = slot_w - 1;
    if (bar_w < 1) bar_w = 1;
    int x_pad = (slot_w - bar_w) / 2;
    for (int i = 0; i < 24; i++) {
        int kp = s_kp[i];
        int bar_h = (ch * kp) / 9;
        int x = i * slot_w + x_pad;
        lv_obj_set_pos(s_bars[i], x, ch - bar_h);
        lv_obj_set_size(s_bars[i], bar_w, bar_h);
    }
}

static void chart_size_cb(lv_event_t *e) { (void)e; reposition_bars(); }

static void load_forecast_or_fallback(void) {
    uint8_t tmp[24];
    time_t t0 = 0;
    if (space_weather_get_history(tmp, &t0)) {
        memcpy(s_kp, tmp, 24);
        s_forecast_t0 = t0;
        s_have_forecast = true;
    } else {
        memcpy(s_kp, s_fallback_kp, 24);
        s_forecast_t0 = 0;
        s_have_forecast = false;
    }
}

static void update_bars_from_data(void) {
    for (int i = 0; i < 24; i++) {
        lv_obj_set_style_bg_color(s_bars[i], lv_color_hex(kp_color(s_kp[i])), 0);
    }
    reposition_bars();
}

void ui_space_buri_init(void)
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
    lv_obj_set_style_pad_all(s_root, 4, 0);
    lv_obj_set_style_pad_row(s_root, 2, 0);
    lv_obj_set_layout(s_root, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(s_root, LV_FLEX_FLOW_COLUMN);

    /* ---- Header ---- */
    lv_obj_t *header = lv_obj_create(s_root);
    lv_obj_remove_style_all(header);
    lv_obj_set_width(header, LV_PCT(100));
    lv_obj_set_height(header, 54); 
    lv_obj_set_layout(header, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);

    /* Left: title + magnetosphere legend (Правую текстовую легенду убрали) */
    lv_obj_t *hleft = lv_obj_create(header);
    lv_obj_remove_style_all(hleft);
    lv_obj_set_flex_grow(hleft, 1);
    lv_obj_set_height(hleft, LV_PCT(100));
    lv_obj_set_layout(hleft, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(hleft, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(hleft, 2, 0);

    lv_obj_t *title = lv_label_create(hleft);
    lv_label_set_text(title, "Магнитные бури (UTC+03)");
    lv_obj_set_style_text_font(title, &montserrat_14, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);

    lv_obj_t *mag_title = lv_label_create(hleft);
    lv_label_set_text(mag_title, "Магнитосфера");
    lv_obj_set_style_text_font(mag_title, &montserrat_12, 0);
    lv_obj_set_style_text_color(mag_title, lv_color_hex(COL_TEXT_DIM), 0);

    lv_obj_t *legend_row = lv_obj_create(hleft);
    lv_obj_remove_style_all(legend_row);
    lv_obj_set_width(legend_row, LV_PCT(100));
    lv_obj_set_height(legend_row, LV_SIZE_CONTENT);
    lv_obj_set_layout(legend_row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(legend_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(legend_row, 8, 0);
    lv_obj_set_flex_align(legend_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    struct { uint32_t c; const char *t; } items[] = {
        { COL_CALM,    "спокойная" },
        { COL_EXCITED, "возбужденная" },
        { COL_STORM,   "магнитная буря" },
    };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *it = lv_obj_create(legend_row);
        lv_obj_remove_style_all(it);
        lv_obj_set_size(it, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_layout(it, LV_LAYOUT_FLEX);
        lv_obj_set_flex_flow(it, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(it, 3, 0);
        lv_obj_set_flex_align(it, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *dot = lv_obj_create(it);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 8, 8);
        lv_obj_set_style_bg_color(dot, lv_color_hex(items[i].c), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);

        lv_obj_t *l = lv_label_create(it);
        lv_label_set_text(l, items[i].t);
        lv_obj_set_style_text_font(l, &montserrat_12, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(COL_TEXT_DIM), 0);
    }

    /* ---- Chart row (с правой шкалой G5..G1) ---- */
    lv_obj_t *chart_row = lv_obj_create(s_root);
    lv_obj_remove_style_all(chart_row);
    lv_obj_set_width(chart_row, LV_PCT(100));
    lv_obj_set_flex_grow(chart_row, 1);
    lv_obj_set_layout(chart_row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(chart_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(chart_row, 4, 0);

    /* Y-left: Kp 9..0 */
    lv_obj_t *yl = lv_obj_create(chart_row);
    lv_obj_remove_style_all(yl);
    lv_obj_set_width(yl, 18);
    lv_obj_set_height(yl, LV_PCT(100));
    lv_obj_set_layout(yl, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(yl, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(yl, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    for (int i = 9; i >= 0; i--) {
        char buf[4];
        snprintf(buf, sizeof(buf), "%d", i);
        lv_obj_t *l = lv_label_create(yl);
        lv_label_set_text(l, buf);
        lv_obj_set_style_text_font(l, &montserrat_12, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
    }

    /* Chart area */
    s_chart_area = lv_obj_create(chart_row);
    lv_obj_remove_style_all(s_chart_area);
    lv_obj_set_flex_grow(s_chart_area, 1);
    lv_obj_set_height(s_chart_area, LV_PCT(100));
    lv_obj_set_style_border_side(s_chart_area, LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(s_chart_area, 1, 0);
    lv_obj_set_style_border_color(s_chart_area, lv_color_white(), 0);
    lv_obj_set_style_border_opa(s_chart_area, LV_OPA_40, 0);
    lv_obj_add_event_cb(s_chart_area, chart_size_cb, LV_EVENT_SIZE_CHANGED, NULL);

    for (int i = 0; i < 24; i++) {
        s_bars[i] = lv_obj_create(s_chart_area);
        lv_obj_remove_style_all(s_bars[i]);
        lv_obj_set_size(s_bars[i], 0, 0);
        lv_obj_set_style_bg_color(s_bars[i], lv_color_hex(kp_color(s_fallback_kp[i])), 0);
        lv_obj_set_style_bg_opa(s_bars[i], LV_OPA_COVER, 0);
    }

    /* Y-right: G5..G1 + empty (ОСТАВЛЯЕМ) */
    lv_obj_t *yr = lv_obj_create(chart_row);
    lv_obj_remove_style_all(yr);
    lv_obj_set_width(yr, 20);
    lv_obj_set_height(yr, LV_PCT(100));
    lv_obj_set_layout(yr, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(yr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(yr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    static const char *g_axis[] = { "G5", "G4", "G3", "G2", "G1" };
    for (int i = 0; i < 10; i++) {
        lv_obj_t *l = lv_label_create(yr);
        if (i < 5) {
            lv_label_set_text(l, g_axis[i]);
            lv_obj_set_style_text_color(l, lv_color_white(), 0);
        } else {
            lv_label_set_text(l, " ");
        }
        lv_obj_set_style_text_font(l, &montserrat_12, 0);
    }

    /* ---- X-axis (7 меток) ---- */
    static const char *x_lbl[] = { "00:00","12:00","00:00","12:00","00:00","12:00","00:00" };
    lv_obj_t *xrow = lv_obj_create(s_root);
    lv_obj_remove_style_all(xrow);
    lv_obj_set_width(xrow, LV_PCT(100));
    lv_obj_set_height(xrow, 14);
    lv_obj_set_layout(xrow, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(xrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(xrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(xrow, 22, 0);
    lv_obj_set_style_pad_right(xrow, 24, 0); /* Вернули 24, так как ось G5..G1 справа осталась */
    for (int i = 0; i < 7; i++) {
        lv_obj_t *l = lv_label_create(xrow);
        lv_label_set_text(l, x_lbl[i]);
        lv_obj_set_style_text_font(l, &montserrat_12, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
    }

    /* ---- Dates ---- */
    char dates[3][24];
    compute_dates(dates);
    lv_obj_t *drow = lv_obj_create(s_root);
    lv_obj_remove_style_all(drow);
    lv_obj_set_width(drow, LV_PCT(100));
    lv_obj_set_height(drow, 16);
    lv_obj_set_layout(drow, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(drow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(drow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(drow, 22, 0);
    lv_obj_set_style_pad_right(drow, 24, 0); /* Вернули 24 */
    for (int i = 0; i < 3; i++) {
        lv_obj_t *cell = lv_obj_create(drow);
        lv_obj_remove_style_all(cell);
        lv_obj_set_flex_grow(cell, 1);
        lv_obj_t *l = lv_label_create(cell);
        lv_label_set_text(l, dates[i]);
        lv_obj_set_style_text_font(l, &montserrat_12, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(l, LV_PCT(100));
    }

    /* ---- Close button ---- */
    lv_obj_t *back = lv_button_create(s_root);
    lv_obj_set_size(back, 26, 26); 
    lv_obj_set_style_radius(back, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(back, lv_color_hex(0x3B82F6), 0);
    lv_obj_set_style_border_width(back, 0, 0);
    lv_obj_align(back, LV_ALIGN_TOP_RIGHT, -4, 4); 
    lv_obj_add_flag(back, LV_OBJ_FLAG_IGNORE_LAYOUT); /* Важно для угла */
    lv_obj_add_event_cb(back, close_cb, LV_EVENT_CLICKED, NULL);
    
    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, ICON_XMARK);
    lv_obj_set_style_text_font(bl, &fa_solid_16, 0);
    lv_obj_set_style_text_color(bl, lv_color_white(), 0);
    lv_obj_center(bl);
}

void ui_space_buri_show(void)
{
    if (!s_initialized) ui_space_buri_init();
    load_forecast_or_fallback();
    update_bars_from_data();
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
    lv_obj_update_layout(s_root);
    reposition_bars();
}

void ui_space_buri_hide(void)
{
    if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}