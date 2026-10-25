#include "ui_space_sun.h"
#include "xray_client.h"
#include "ui_icons.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdint.h>

extern const lv_font_t montserrat_12;
extern const lv_font_t montserrat_24;

#define COL_BG_TOP   0x0b1f1a
#define COL_BG_BOT   0x08121a
#define COL_LINE     0xFF3333
#define COL_FILL     0xFF3333

static bool      s_initialized = false;
static lv_obj_t *s_root;
static lv_obj_t *s_chart;
static lv_chart_series_t *s_series;
static lv_obj_t *s_title_lbl;
static lv_obj_t *s_dates[2];
static lv_obj_t *s_g_line[6];
static lv_obj_t *s_v_line[3];
static lv_obj_t *s_xrow;
static lv_obj_t *s_spinner;
static volatile bool s_fetching = false;

static int32_t  s_flux_raw[XRAY_MAX_POINTS];
static time_t   s_times[XRAY_MAX_POINTS];
static int      s_count_raw = 0;
static time_t   s_stime = 0;
static int      s_tz = 3;

#define CHART_BINS 576 /* 48h / 5min */
static int32_t s_chart_bins[CHART_BINS];
static int s_valid_bins = 0;

static void close_cb(lv_event_t *e) { (void)e; ui_space_sun_hide(); }

/* Рисуем сплошную заливку под линией (1px колонками) */
static void draw_event_cb(lv_event_t *e) {
    lv_obj_t *chart = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    
    lv_area_t content_coords;
    lv_obj_get_content_coords(chart, &content_coords);
    int32_t bottom_y = content_coords.y2;
    int32_t cw = lv_obj_get_content_width(chart);
    
    if (s_valid_bins <= 0) return;
    
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_hex(COL_FILL);
    dsc.bg_opa = LV_OPA_40;
    
    int max_x = (cw * s_valid_bins) / CHART_BINS;
    for (int x = 0; x < max_x; x++) {
        int i = (x * CHART_BINS) / cw;
        if (i >= s_valid_bins) i = s_valid_bins - 1;
        
        if (s_chart_bins[i] == LV_CHART_POINT_NONE) continue;
        
        lv_point_t p;
        lv_chart_get_point_pos_by_id(chart, s_series, i, &p);
        
        lv_area_t rect_area;
        rect_area.x1 = content_coords.x1 + x;
        rect_area.x2 = rect_area.x1;
        rect_area.y1 = content_coords.y1 + p.y;
        rect_area.y2 = bottom_y;
        
        lv_draw_rect(layer, &dsc, &rect_area);
    }
}

static void layout_lines(void) {
    if (!s_chart) return;
    int32_t cw = lv_obj_get_content_width(s_chart);
    int32_t ch = lv_obj_get_content_height(s_chart);
    if (cw <= 0 || ch <= 0) return;

    for (int i = 0; i < 6; i++) {
        /* 6 уровней = 5 интервалов. i=0 это A (низ), i=5 это X10 (верх) */
        int y = ch - (ch * i) / 5;
        lv_obj_set_pos(s_g_line[i], 0, y);
        lv_obj_set_size(s_g_line[i], cw, 1);
    }

    int xs[3] = { 0, cw / 2, cw - 1 };
    for (int i = 0; i < 3; i++) {
        lv_obj_set_pos(s_v_line[i], xs[i], 0);
        lv_obj_set_size(s_v_line[i], 1, ch);
    }

    if (s_dates[0] && s_dates[1]) {
        lv_obj_align_to(s_dates[0], s_chart, LV_ALIGN_OUT_BOTTOM_MID, -cw/4, 18);
        lv_obj_align_to(s_dates[1], s_chart, LV_ALIGN_OUT_BOTTOM_MID,  cw/4, 18);
    }

    if (s_xrow) {
        int32_t xcw = lv_obj_get_content_width(s_xrow);
        for (int i = 0; i < 5; i++) {
            lv_obj_t *l = lv_obj_get_child(s_xrow, i);
            if (l) {
                int cx = (xcw * i) / 4;
                lv_obj_set_pos(l, cx - 20, 0);
            }
        }
    }

    if (s_spinner) {
        lv_obj_align_to(s_spinner, s_chart, LV_ALIGN_CENTER, 0, 0);
    }
}

static void chart_size_cb(lv_event_t *e) { (void)e; layout_lines(); }

static void load_data(void) {
    s_valid_bins = 0;
    if (xray_client_fetch(s_flux_raw, s_times, &s_count_raw, &s_stime, &s_tz)) {
        for (int i = 0; i < CHART_BINS; i++) s_chart_bins[i] = -810;
        for (int i = 0; i < s_count_raw; i++) {
            if (s_times[i] < s_stime) continue;
            int bucket = (int)((s_times[i] - s_stime) / 300);
            if (bucket >= 0 && bucket < CHART_BINS) {
                if (s_chart_bins[bucket] == -810 || s_flux_raw[i] > s_chart_bins[bucket]) {
                    s_chart_bins[bucket] = s_flux_raw[i];
                }
            }
        }

        int first = -1, last = -1;
        for (int i = 0; i < CHART_BINS; i++) {
            if (s_chart_bins[i] != -810) {
                if (first == -1) first = i;
                last = i;
            }
        }

        if (first != -1) {
            for (int i = 0; i < first; i++) s_chart_bins[i] = s_chart_bins[first];
            for (int i = first + 1; i <= last; i++) {
                if (s_chart_bins[i] == -810) s_chart_bins[i] = s_chart_bins[i-1];
            }
            s_valid_bins = last + 1; if (s_valid_bins > 0) s_valid_bins--;
            for (int i = s_valid_bins; i < CHART_BINS; i++) s_chart_bins[i] = LV_CHART_POINT_NONE;
        } else {
            for (int i = 0; i < CHART_BINS; i++) s_chart_bins[i] = LV_CHART_POINT_NONE;
        }
    } else {
        s_count_raw = 0;
        for (int i = 0; i < CHART_BINS; i++) s_chart_bins[i] = LV_CHART_POINT_NONE;
    }
}

static void compute_dates(void) {
    static const char *months[] = {
        "Января","Февраля","Марта","Апреля","Мая","Июня",
        "Июля","Августа","Сентября","Октября","Ноября","Декабря"
    };
    if (s_stime == 0) {
        for (int i = 0; i < 2; i++) lv_label_set_text(s_dates[i], "---");
        return;
    }
    for (int i = 0; i < 2; i++) {
        time_t t = s_stime + (i * 86400) + (s_tz * 3600);
        struct tm tm;
        gmtime_r(&t, &tm);
        char buf[32];
        snprintf(buf, sizeof(buf), "%d %s %d", tm.tm_mday, months[tm.tm_mon], tm.tm_year + 1900);
        lv_label_set_text(s_dates[i], buf);
    }
}

static void update_chart_ui(void) {
    compute_dates();
    lv_chart_set_point_count(s_chart, CHART_BINS);
    lv_obj_add_flag(s_chart, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < CHART_BINS; i++) {
        lv_chart_set_next_value(s_chart, s_series, s_chart_bins[i]);
    }
    lv_obj_remove_flag(s_chart, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(s_root);
    layout_lines();
}

static void fetch_done_cb(void *arg) {
    (void)arg;
    s_fetching = false;
    if (s_spinner) lv_obj_add_flag(s_spinner, LV_OBJ_FLAG_HIDDEN);
    update_chart_ui();
}

static void fetch_task(void *arg) {
    (void)arg;
    load_data();
    lv_async_call(fetch_done_cb, NULL);
    vTaskDelete(NULL);
}

void ui_space_sun_init(void) {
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

    lv_obj_t *header = lv_obj_create(s_root);
    lv_obj_remove_style_all(header);
    lv_obj_set_width(header, LV_PCT(100));
    lv_obj_set_height(header, 40);
    lv_obj_set_layout(header, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_title_lbl = lv_label_create(header);
    lv_label_set_text(s_title_lbl, "Вспышки на Солнце");
    lv_obj_set_style_text_font(s_title_lbl, &montserrat_24, 0);
    lv_obj_set_style_text_color(s_title_lbl, lv_color_white(), 0);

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

    static const char *labels[] = { "X10", "X", "M", "C", "B", "A" };
    for (int i = 0; i < 6; i++) {
        lv_obj_t *l = lv_label_create(yl);
        lv_label_set_text(l, labels[i]);
        lv_obj_set_style_text_font(l, &montserrat_12, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
    }

    s_chart = lv_chart_create(chart_row);
    lv_obj_remove_style_all(s_chart);
    lv_obj_set_flex_grow(s_chart, 1);
    lv_obj_set_height(s_chart, LV_PCT(100));
    lv_obj_set_style_pad_all(s_chart, 0, 0);
    lv_obj_set_style_border_side(s_chart, LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(s_chart, 1, 0);
    lv_obj_set_style_border_color(s_chart, lv_color_white(), 0);
    lv_obj_set_style_border_opa(s_chart, LV_OPA_40, 0);
    lv_obj_add_event_cb(s_chart, chart_size_cb, LV_EVENT_SIZE_CHANGED, NULL);
    lv_obj_add_event_cb(s_chart, draw_event_cb, LV_EVENT_DRAW_MAIN_BEGIN, NULL);

    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, -800, -300);
    lv_chart_set_div_line_count(s_chart, 0, 0);
    s_series = lv_chart_add_series(s_chart, lv_color_hex(COL_LINE), LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_set_style_line_width(s_chart, 2, LV_PART_ITEMS);
    lv_obj_set_style_width(s_chart, 0, LV_PART_INDICATOR);
    lv_obj_set_style_height(s_chart, 0, LV_PART_INDICATOR);

    for (int i = 0; i < 6; i++) {
        s_g_line[i] = lv_obj_create(s_chart);
        lv_obj_remove_style_all(s_g_line[i]);
        lv_obj_set_style_bg_color(s_g_line[i], lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_g_line[i], LV_OPA_40, 0);
        lv_obj_remove_flag(s_g_line[i], LV_OBJ_FLAG_CLICKABLE);
    }
    for (int i = 0; i < 3; i++) {
        s_v_line[i] = lv_obj_create(s_chart);
        lv_obj_remove_style_all(s_v_line[i]);
        lv_obj_set_style_bg_color(s_v_line[i], lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_v_line[i], LV_OPA_COVER, 0);
        lv_obj_remove_flag(s_v_line[i], LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_t *yr = lv_obj_create(chart_row);
    lv_obj_remove_style_all(yr);
    lv_obj_set_width(yr, 18);
    lv_obj_set_height(yr, LV_PCT(100));

    s_xrow = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_xrow);
    lv_obj_set_width(s_xrow, LV_PCT(100));
    lv_obj_set_height(s_xrow, 14);
    lv_obj_set_style_pad_left(s_xrow, 22, 0);
    lv_obj_set_style_pad_right(s_xrow, 22, 0);
    lv_obj_add_event_cb(s_xrow, chart_size_cb, LV_EVENT_SIZE_CHANGED, NULL);
    
    const char *xl[] = { "00:00", "12:00", "00:00", "12:00", "00:00" };
    for (int i = 0; i < 5; i++) {
        lv_obj_t *l = lv_label_create(s_xrow);
        lv_label_set_text(l, xl[i]);
        lv_obj_set_style_text_font(l, &montserrat_12, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(l, 40, 14);
    }

    lv_obj_t *drow = lv_obj_create(s_root);
    lv_obj_remove_style_all(drow);
    lv_obj_set_width(drow, LV_PCT(100));
    lv_obj_set_height(drow, 18);

    for (int i = 0; i < 2; i++) {
        s_dates[i] = lv_label_create(s_root);
        lv_label_set_text(s_dates[i], "---");
        lv_obj_set_style_text_font(s_dates[i], &montserrat_12, 0);
        lv_obj_set_style_text_color(s_dates[i], lv_color_white(), 0);
        lv_obj_add_flag(s_dates[i], LV_OBJ_FLAG_IGNORE_LAYOUT);
    }

    /* Loading spinner */
    s_spinner = lv_spinner_create(s_root);
    lv_obj_set_size(s_spinner, 60, 60);
    lv_obj_add_flag(s_spinner, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_flag(s_spinner, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_arc_color(s_spinner, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(s_spinner, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_spinner, 6, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_spinner, lv_color_hex(COL_LINE), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(s_spinner, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_spinner, 6, LV_PART_INDICATOR);

    lv_obj_t *back = lv_button_create(s_root);
    lv_obj_set_size(back, 28, 28);
    lv_obj_set_style_bg_opa(back, LV_OPA_10, 0);
    lv_obj_set_style_radius(back, 8, 0);
    lv_obj_set_style_border_width(back, 1, 0);
    lv_obj_set_style_border_color(back, lv_color_white(), 0);
    lv_obj_set_style_border_opa(back, LV_OPA_20, 0);
    lv_obj_set_style_text_color(back, lv_color_white(), 0);
    lv_obj_align(back, LV_ALIGN_TOP_RIGHT, -4, 4);
    lv_obj_add_flag(back, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_event_cb(back, close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, LV_SYMBOL_CLOSE);
    lv_obj_center(bl);
}

void ui_space_sun_show(void) {
    if (!s_initialized) ui_space_sun_init();

    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
    lv_obj_update_layout(s_root);
    layout_lines();

    if (s_fetching) return;
    s_fetching = true;

    if (s_spinner) lv_obj_remove_flag(s_spinner, LV_OBJ_FLAG_HIDDEN);

    BaseType_t ok = xTaskCreate(fetch_task, "sun_fetch", 6144, NULL, 5, NULL);
    if (ok != pdPASS) {
        ESP_LOGW("SUN", "Task create failed, using sync fetch");
        s_fetching = false;
        load_data();
        update_chart_ui();
        if (s_spinner) lv_obj_add_flag(s_spinner, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_space_sun_hide(void) {
    if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}