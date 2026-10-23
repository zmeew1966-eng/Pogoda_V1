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
extern const lv_font_t montserrat_24;
extern const lv_font_t montserrat_32;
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
    10, 10, 10, 10, 20, 20, 30, 30,
    30, 40, 50, 20, 20, 20, 30, 40,
    50, 20, 30, 30, 20,  0,  0,  0,
};
static uint8_t   s_kp[24];
static time_t    s_forecast_t0 = 0;
static bool      s_have_forecast = false;

static bool      s_initialized = false;
static lv_obj_t *s_root;
static lv_obj_t *s_chart_area;
static lv_obj_t *s_bars[24];
static lv_obj_t *s_day_line[4];
static lv_obj_t *s_date_lbl[3];
static lv_obj_t *s_g_line[5];
static lv_obj_t *s_title_lbl;
static int       s_mode = 0;   /* 0=history, 1=forecast */
static int       s_tz_h = 3;   /* source tzone hour */

static void close_cb(lv_event_t *e) { (void)e; ui_space_buri_hide(); }

static uint32_t kp_color(int kp_x10) {
    /* Match xras.ru: Kp<4 calm, 4<=Kp<5 unsettled, Kp>=5 storm */
    if (kp_x10 >= 50) return COL_STORM;
    if (kp_x10 >= 40) return COL_EXCITED;
    return COL_CALM;
}

static void compute_dates(char dates[3][32]) {
    static const char *months_cap[] = {
        "Января","Февраля","Марта","Апреля","Мая","Июня",
        "Июля","Августа","Сентября","Октября","Ноября","Декабря"
    };
    if (s_have_forecast && s_forecast_t0 != 0) {
        /* Show dates in source TZ (same as xras.ru) */
        for (int i = 0; i < 3; i++) {
            time_t t = s_forecast_t0 + (time_t)i * 86400 + (time_t)s_tz_h * 3600;
            struct tm tm_d;
            gmtime_r(&t, &tm_d);
            snprintf(dates[i], 32, "%d %s %d", tm_d.tm_mday, months_cap[tm_d.tm_mon], tm_d.tm_year + 1900);
        }
        return;
    }
    time_t base = time(NULL);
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
    for (int i = 0; i < 3; i++) {
        time_t t = base + (time_t)i * 86400;
        struct tm tm_d;
        localtime_r(&t, &tm_d);
        snprintf(dates[i], 32, "%d %s %d", tm_d.tm_mday, months_cap[tm_d.tm_mon], tm_d.tm_year + 1900);
    }
}

static void reposition_bars(void) {
    if (!s_chart_area) return;
    int32_t cw = lv_obj_get_content_width(s_chart_area);
    int32_t ch = lv_obj_get_content_height(s_chart_area);
    if (cw <= 0 || ch <= 0) return;
    for (int i = 0; i < 24; i++) {
        int x0 = (i * cw) / 24;
        int x1 = ((i + 1) * cw) / 24;
        int slot = x1 - x0;
        int bar_w = slot - 1;
        if (bar_w < 1) bar_w = 1;
        int x = x0 + (slot - bar_w) / 2;
        int kp = s_kp[i];
        int bar_h = (ch * kp) / 90;
        lv_obj_set_pos(s_bars[i], x, ch - bar_h);
        lv_obj_set_size(s_bars[i], bar_w, bar_h);
    }
    /* Day separators: left edge, bar 8 boundary, bar 16 boundary, right edge */
    for (int d = 0; d < 4; d++) {
        if (!s_day_line[d]) continue;
        int x;
        if (d == 0)      x = 0;
        else if (d == 1) x = (8 * cw) / 24 - 1;
        else if (d == 2) x = (16 * cw) / 24 - 1;
        else             x = cw - 1;
        if (x < 0) x = 0;
        lv_obj_set_pos(s_day_line[d], x, 0);
        lv_obj_set_size(s_day_line[d], 1, ch);
    }

    /* G1..G5 horizontal guide lines at Kp = 5..9 */
    for (int i = 0; i < 5; i++) {
        if (!s_g_line[i]) continue;
        int kp = 5 + i;
        int y = ch - (ch * kp) / 9;
        if (y < 0) y = 0;
        if (y >= ch) y = ch - 1;
        lv_obj_set_pos(s_g_line[i], 0, y);
        lv_obj_set_size(s_g_line[i], cw, 1);
    }
    /* Dates: center under each day (bars 0-7, 8-15, 16-23) */
    for (int d = 0; d < 3; d++) {
        if (!s_date_lbl[d]) continue;
        int cx = 1 + ((2 * d + 1) * cw) / 6; /* center of day d, +1 for chart's 1px left border */
        int lw = lv_obj_get_width(s_date_lbl[d]);
        int lh = lv_obj_get_height(s_date_lbl[d]);
        lv_obj_set_pos(s_date_lbl[d], cx - lw / 2, (16 - lh) / 2);
    }
}

static void chart_size_cb(lv_event_t *e) { (void)e; reposition_bars(); }

static void load_data(void) {
    uint8_t tmp[24];
    time_t t0 = 0;
    bool got;
    if (s_mode == 1) {
        got = space_weather_get_forecast(tmp, &t0);
        s_tz_h = space_weather_get_forecast_tz();
    } else {
        got = space_weather_get_history(tmp, &t0);
        s_tz_h = space_weather_get_history_tz();
    }
    if (got) {
        memcpy(s_kp, tmp, 24);
        s_forecast_t0 = t0;
        s_have_forecast = true;
    } else {
        memcpy(s_kp, s_fallback_kp, 24);
        s_forecast_t0 = 0;
        s_have_forecast = false;
    }
    /* History only: zero bars for hours not yet arrived (needs SNTP) */
    if (s_mode == 0 && s_have_forecast) {
        time_t now = time(NULL);
        struct tm tm_now;
        localtime_r(&now, &tm_now);
        if (tm_now.tm_year >= 120 && s_forecast_t0 > 0) {
            for (int i = 0; i < 24; i++) {
                time_t bar_start = s_forecast_t0 + (time_t)i * 3 * 3600;
                if (bar_start > now) {
                    s_kp[i] = 0;
                }
            }
        }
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
    lv_obj_set_height(header, 64);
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
    lv_obj_set_flex_align(hleft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_title_lbl = lv_label_create(hleft);
    lv_label_set_text(s_title_lbl, "Магнитные бури");
    lv_obj_set_style_text_font(s_title_lbl, &montserrat_24, 0);
    lv_obj_set_style_text_color(s_title_lbl, lv_color_white(), 0);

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

    /* G1..G5 horizontal guide lines (created BEFORE bars -> behind them) */
    for (int i = 0; i < 5; i++) {
        s_g_line[i] = lv_obj_create(s_chart_area);
        lv_obj_remove_style_all(s_g_line[i]);
        lv_obj_set_style_bg_color(s_g_line[i], lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_g_line[i], LV_OPA_40, 0);
        lv_obj_set_size(s_g_line[i], 0, 1);
    }

    for (int i = 0; i < 24; i++) {
        s_bars[i] = lv_obj_create(s_chart_area);
        lv_obj_remove_style_all(s_bars[i]);
        lv_obj_set_size(s_bars[i], 0, 0);
        lv_obj_set_style_bg_color(s_bars[i], lv_color_hex(kp_color(s_fallback_kp[i])), 0);
        lv_obj_set_style_bg_opa(s_bars[i], LV_OPA_COVER, 0);
    }

    /* Day separator lines (created AFTER bars -> on top): left, 8, 16, right */
    for (int i = 0; i < 4; i++) {
        s_day_line[i] = lv_obj_create(s_chart_area);
        lv_obj_remove_style_all(s_day_line[i]);
        lv_obj_set_style_bg_color(s_day_line[i], lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_day_line[i], LV_OPA_COVER, 0);
        lv_obj_set_size(s_day_line[i], 1, 0);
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

    /* ---- Dates (absolute-positioned, centered under each day's bars) ---- */
    char dates[3][32];
    compute_dates(dates);
    lv_obj_t *drow = lv_obj_create(s_root);
    lv_obj_remove_style_all(drow);
    lv_obj_set_width(drow, LV_PCT(100));
    lv_obj_set_height(drow, 16);
    lv_obj_set_style_pad_left(drow, 22, 0);
    lv_obj_set_style_pad_right(drow, 24, 0);
    for (int i = 0; i < 3; i++) {
        s_date_lbl[i] = lv_label_create(drow);
        lv_label_set_text(s_date_lbl[i], dates[i]);
        lv_obj_set_style_text_font(s_date_lbl[i], &montserrat_12, 0);
        lv_obj_set_style_text_color(s_date_lbl[i], lv_color_white(), 0);
        lv_obj_set_size(s_date_lbl[i], LV_SIZE_CONTENT, LV_SIZE_CONTENT);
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

static void show_impl(int mode)
{
    if (!s_initialized) ui_space_buri_init();
    s_mode = mode;
    load_data();
    update_bars_from_data();
    if (s_title_lbl) {
        char tbuf[96];
        snprintf(tbuf, sizeof(tbuf), "%s (UTC%+d)",
                 (mode == 1) ? "Прогноз магнитных бурь" : "Магнитные бури",
                 s_tz_h);
        lv_label_set_text(s_title_lbl, tbuf);
    }
    {
        char dates[3][32];
        compute_dates(dates);
        for (int i = 0; i < 3; i++) {
            if (s_date_lbl[i]) lv_label_set_text(s_date_lbl[i], dates[i]);
        }
    }
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
    lv_obj_update_layout(s_root);
    reposition_bars();
}

void ui_space_buri_show(void) { show_impl(0); }
void ui_space_fc_show(void)   { show_impl(1); }

void ui_space_buri_hide(void)
{
    if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

void ui_space_fc_hide(void) { ui_space_buri_hide(); }