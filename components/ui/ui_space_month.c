#include "ui_space_month.h"
#include "ui_icons.h"
#include "space_weather.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

extern const lv_font_t montserrat_12;
extern const lv_font_t montserrat_14;
extern const lv_font_t montserrat_24;
extern const lv_font_t fa_solid_16;

#define COL_BG_TOP   0x0b1f1a
#define COL_BG_BOT   0x08121a
#define COL_CALM     0x00FF00
#define COL_EXCITED  0xFFCC00
#define COL_STORM    0xFF0000

static uint8_t   s_kp[31];
static time_t    s_t0 = 0;
static int       s_tz_h = 3;
static bool      s_have_data = false;

static lv_obj_t *s_root;
static lv_obj_t *s_chart_area;
static lv_obj_t *s_bars[31];
static lv_obj_t *s_title_lbl;
static lv_obj_t *s_month_lbl;
static bool      s_initialized = false;

static void close_cb(lv_event_t *e) { (void)e; ui_space_month_hide(); }

static uint32_t kp_color(int kp_x10) {
    if (kp_x10 >= 50) return COL_STORM;
    if (kp_x10 >= 40) return COL_EXCITED;
    return COL_CALM;
}

static void load_data(void) {
    uint8_t tmp[31];
    time_t t0 = 0;
    if (space_weather_get_month(tmp, &t0)) {
        memcpy(s_kp, tmp, 31);
        s_t0 = t0;
        s_tz_h = space_weather_get_month_tz();
        s_have_data = true;
    } else {
        memset(s_kp, 0, 31);
        s_t0 = 0;
        s_tz_h = 3;
        s_have_data = false;
    }
}

static void compute_month_label(char out[32]) {
    static const char *months[] = {
        "Январь","Февраль","Март","Апрель","Май","Июнь",
        "Июль","Август","Сентябрь","Октябрь","Ноябрь","Декабрь"
    };
    if (!s_have_data || s_t0 == 0) {
        strcpy(out, "--- ----");
        return;
    }
    struct tm tm;
    time_t t = s_t0 + s_tz_h * 3600;
    gmtime_r(&t, &tm);
    snprintf(out, 32, "%s %d", months[tm.tm_mon], tm.tm_year + 1900);
}

static void reposition_bars(void) {
    if (!s_chart_area) return;
    int32_t cw = lv_obj_get_content_width(s_chart_area);
    int32_t ch = lv_obj_get_content_height(s_chart_area);
    if (cw <= 0 || ch <= 0) return;
    for (int i = 0; i < 31; i++) {
        int x0 = (i * cw) / 31;
        int x1 = ((i + 1) * cw) / 31;
        int slot = x1 - x0;
        int bar_w = slot - 1;
        if (bar_w < 1) bar_w = 1;
        int x = x0 + (slot - bar_w) / 2;
        int bar_h = (ch * s_kp[i]) / 90;
        lv_obj_set_pos(s_bars[i], x, ch - bar_h);
        lv_obj_set_size(s_bars[i], bar_w, bar_h);
    }
}

static void chart_size_cb(lv_event_t *e) { (void)e; reposition_bars(); }

static void update_bars(void) {
    for (int i = 0; i < 31; i++) {
        lv_obj_set_style_bg_color(s_bars[i], lv_color_hex(kp_color(s_kp[i])), 0);
    }
    reposition_bars();
}

void ui_space_month_init(void) {
    if (s_initialized) return;
    s_initialized = true;

    s_root = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_HIDDEN);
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

    /* Header: centered title */
    lv_obj_t *header = lv_obj_create(s_root);
    lv_obj_remove_style_all(header);
    lv_obj_set_width(header, LV_PCT(100));
    lv_obj_set_height(header, 40);
    lv_obj_set_layout(header, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_title_lbl = lv_label_create(header);
    lv_label_set_text(s_title_lbl, "Магнитные бури за месяц");
    lv_obj_set_style_text_font(s_title_lbl, &montserrat_24, 0);
    lv_obj_set_style_text_color(s_title_lbl, lv_color_white(), 0);

    /* Chart row: only left Y-axis (Kp 9..0) */
    lv_obj_t *chart_row = lv_obj_create(s_root);
    lv_obj_remove_style_all(chart_row);
    lv_obj_set_width(chart_row, LV_PCT(100));
    lv_obj_set_flex_grow(chart_row, 1);
    lv_obj_set_layout(chart_row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(chart_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(chart_row, 4, 0);

    lv_obj_t *yl = lv_obj_create(chart_row);
    lv_obj_remove_style_all(yl);
    lv_obj_set_width(yl, 18);
    lv_obj_set_height(yl, LV_PCT(100));
    lv_obj_set_layout(yl, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(yl, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(yl, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    for (int i = 9; i >= 0; i--) {
        char buf[4]; snprintf(buf, sizeof(buf), "%d", i);
        lv_obj_t *l = lv_label_create(yl);
        lv_label_set_text(l, buf);
        lv_obj_set_style_text_font(l, &montserrat_12, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
    }

    s_chart_area = lv_obj_create(chart_row);
    lv_obj_remove_style_all(s_chart_area);
    lv_obj_set_flex_grow(s_chart_area, 1);
    lv_obj_set_height(s_chart_area, LV_PCT(100));
    lv_obj_set_style_border_side(s_chart_area, LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(s_chart_area, 1, 0);
    lv_obj_set_style_border_color(s_chart_area, lv_color_white(), 0);
    lv_obj_set_style_border_opa(s_chart_area, LV_OPA_40, 0);
    lv_obj_add_event_cb(s_chart_area, chart_size_cb, LV_EVENT_SIZE_CHANGED, NULL);

    for (int i = 0; i < 31; i++) {
        s_bars[i] = lv_obj_create(s_chart_area);
        lv_obj_remove_style_all(s_bars[i]);
        lv_obj_set_size(s_bars[i], 0, 0);
        lv_obj_set_style_bg_opa(s_bars[i], LV_OPA_COVER, 0);
    }

    /* X-axis: days 01..31 */
    lv_obj_t *xrow = lv_obj_create(s_root);
    lv_obj_remove_style_all(xrow);
    lv_obj_set_width(xrow, LV_PCT(100));
    lv_obj_set_height(xrow, 14);
    lv_obj_set_layout(xrow, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(xrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(xrow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(xrow, 22, 0);
    lv_obj_set_style_pad_right(xrow, 4, 0);
    for (int i = 1; i <= 31; i++) {
        char buf[4]; snprintf(buf, sizeof(buf), "%02d", i);
        lv_obj_t *l = lv_label_create(xrow);
        lv_label_set_text(l, buf);
        lv_obj_set_style_text_font(l, &montserrat_12, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
    }

    /* Month label */
    s_month_lbl = lv_label_create(s_root);
    lv_obj_set_style_text_font(s_month_lbl, &montserrat_14, 0);
    lv_obj_set_style_text_color(s_month_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_align(s_month_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_month_lbl, LV_PCT(100));

    /* Close button */
    lv_obj_t *back = lv_button_create(s_root);
    lv_obj_set_size(back, 26, 26);
    lv_obj_set_style_radius(back, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(back, lv_color_hex(0x3B82F6), 0);
    lv_obj_set_style_border_width(back, 0, 0);
    lv_obj_align(back, LV_ALIGN_TOP_RIGHT, -4, 4);
    lv_obj_add_flag(back, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_event_cb(back, close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, ICON_XMARK);
    lv_obj_set_style_text_font(bl, &fa_solid_16, 0);
    lv_obj_set_style_text_color(bl, lv_color_white(), 0);
    lv_obj_center(bl);
}

void ui_space_month_show(void) {
    if (!s_initialized) ui_space_month_init();
    load_data();
    update_bars();
    if (s_title_lbl) {
        char tbuf[64];
        snprintf(tbuf, sizeof(tbuf), "Магнитные бури за месяц  UTC%+d", s_tz_h);
        lv_label_set_text(s_title_lbl, tbuf);
    }
    if (s_month_lbl) {
        char mbuf[32];
        compute_month_label(mbuf);
        lv_label_set_text(s_month_lbl, mbuf);
    }
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
    lv_obj_update_layout(s_root);
    reposition_bars();
}

void ui_space_month_hide(void) {
    if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}