#include "ui_chart.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* Project custom fonts from components/ui/fonts */
extern const lv_font_t montserrat_14;
extern const lv_font_t montserrat_16;
extern const lv_font_t jetbrains_mono_14;

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define CHART_POINTS   432
#define X_AXIS_LABELS  4

#define HUM_VALID(h)    ((h) > 0 && (h) <= 100)
#define PRESS_VALID(p)  ((p) >= 500 && (p) <= 1100)

/* Colors matching HTML mock-up */
#define COL_BG_TOP     0x132a45
#define COL_BG_BOT     0x0a1727
#define COL_TEXT       0xffffff
#define COL_TEXT_DIM   0xa0b8cc
#define COL_GRID       0x7fd4ff

typedef struct {
    const char *title;
    const char *legend_name;
    const char *unit;
    uint32_t    color_hex;
    int32_t     y_min;
    int32_t     y_max;
    int32_t     y_ticks[5];
} metric_desc_t;

static const metric_desc_t s_metrics[UI_CHART_METRIC_COUNT] = {
    [UI_CHART_METRIC_HUMIDITY] = {
        .title       = "Влажность",
        .legend_name = "относительная влажность",
        .unit        = "%",
        .color_hex   = 0x38BDF8, /* Голубой */
        .y_min       = 0,
        .y_max       = 100,
        .y_ticks     = { 0, 25, 50, 75, 100 },
    },
    [UI_CHART_METRIC_PRESSURE] = {
        .title       = "Давление",
        .legend_name = "атмосферное давление",
        .unit        = "мм рт.ст.",
        .color_hex   = 0x22C55E, /* Зеленый */
        .y_min       = 720,
        .y_max       = 790,
        .y_ticks     = { 720, 737, 755, 772, 790 },
    },
};

static int32_t s_humidity[CHART_POINTS];
static int32_t s_pressure[CHART_POINTS];

static bool              s_initialized = false;
static lv_obj_t         *s_root;
static lv_obj_t         *s_chart;
static lv_chart_series_t *s_series;
static lv_obj_t         *s_title_lbl;
static lv_obj_t         *s_y_labels[5];
static lv_obj_t         *s_legend_stats;
static int32_t s_hist_count = 0;
static TaskHandle_t s_chart_nvs_task = NULL;
static ui_chart_metric_t s_current_metric = UI_CHART_METRIC_HUMIDITY;

/* Guide lines overlay (analogous to ui_space_buri.c) */
#define CHART_G_LINES 5
#define CHART_V_LINES 4
static lv_obj_t *s_g_line[CHART_G_LINES];
static lv_obj_t *s_v_line[CHART_V_LINES];
static lv_obj_t *s_axis_x;




static void style_chart(lv_obj_t *chart, uint32_t color_hex)
{
    lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(chart, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(chart, 0, LV_PART_MAIN);

    lv_obj_set_style_line_color(chart, lv_color_hex(COL_GRID), LV_PART_MAIN);
    lv_obj_set_style_line_opa(chart, LV_OPA_10, LV_PART_MAIN);
    lv_obj_set_style_line_width(chart, 1, LV_PART_MAIN);

    lv_obj_set_style_line_width(chart, 2, LV_PART_ITEMS);
    lv_obj_set_style_line_color(chart, lv_color_hex(color_hex), LV_PART_ITEMS);

    lv_obj_set_style_width(chart, 0, LV_PART_INDICATOR);
    lv_obj_set_style_height(chart, 0, LV_PART_INDICATOR);
    lv_obj_set_style_radius(chart, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(chart, lv_color_hex(color_hex), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(chart, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(chart, 0, LV_PART_INDICATOR);
}

static void chart_layout_lines(void)
{
    if (!s_chart) return;
    int32_t cw = lv_obj_get_content_width(s_chart);
    int32_t ch = lv_obj_get_content_height(s_chart);
    if (cw <= 0 || ch <= 0) return;

    const metric_desc_t *m = &s_metrics[s_current_metric];
    int32_t span = m->y_max - m->y_min;
    if (span <= 0) span = 1;

    /* Horizontal guide lines aligned with y-tick labels */
    for (int i = 0; i < CHART_G_LINES; i++) {
        int32_t v = m->y_ticks[i];
        int y = ch - (int)(((int64_t)ch * (v - m->y_min)) / span);
        if (y < 0) y = 0;
        if (y >= ch) y = ch - 1;
        lv_obj_set_pos(s_g_line[i], 0, y);
        lv_obj_set_size(s_g_line[i], cw, 1);
    }

    /* Vertical separators: left edge, day1/day2 split, day2/day3 split, right edge */
    int xs[CHART_V_LINES] = { 0, cw / 3, (2 * cw) / 3, cw - 1 };
    for (int i = 0; i < CHART_V_LINES; i++) {
        lv_obj_set_pos(s_v_line[i], xs[i], 0);
        lv_obj_set_size(s_v_line[i], 1, ch);
    }

    /* X-axis: bottom horizontal white line (1px) */
    if (s_axis_x) {
        lv_obj_set_pos(s_axis_x, 0, ch - 1);
        lv_obj_set_size(s_axis_x, cw, 1);
    }
}

static void chart_layout_cb(lv_event_t *e) { (void)e; chart_layout_lines(); }

static void draw_event_cb(lv_event_t *e) {
    lv_obj_t *chart = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    
    lv_area_t content_coords;
    lv_obj_get_content_coords(chart, &content_coords);
    int32_t bottom_y = content_coords.y2;
    int32_t cw = lv_obj_get_content_width(chart);
    
    const metric_desc_t *m = &s_metrics[s_current_metric];
    
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_hex(m->color_hex);
    dsc.bg_opa = LV_OPA_40;
    
    for (int x = 0; x < cw; x++) {
        int i = (x * CHART_POINTS) / cw;
        if (i >= CHART_POINTS) i = CHART_POINTS - 1;
        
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

static void apply_metric(ui_chart_metric_t metric)
{
    if (metric >= UI_CHART_METRIC_COUNT) metric = UI_CHART_METRIC_HUMIDITY;
    s_current_metric = metric;
    const metric_desc_t *m = &s_metrics[metric];
    const int32_t *data = (metric == UI_CHART_METRIC_HUMIDITY)
                          ? s_humidity : s_pressure;

    lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, m->y_min, m->y_max);
    lv_chart_set_series_color(s_chart, s_series, lv_color_hex(m->color_hex));

    /* Оптимизация: скрываем график на время заполнения, чтобы избежать 432 перерисовок */
    lv_obj_add_flag(s_chart, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < CHART_POINTS; i++) {
        lv_chart_set_next_value(s_chart, s_series, data[i]);
    }
    lv_obj_remove_flag(s_chart, LV_OBJ_FLAG_HIDDEN);
    style_chart(s_chart, m->color_hex);

    lv_label_set_text(s_title_lbl, m->title);

    char buf[96];
    for (int i = 0; i < 5; i++) {
        int32_t v = m->y_ticks[4 - i];
        if (strcmp(m->unit, "%") == 0)
            snprintf(buf, sizeof(buf), "%d%%", (int)v);
        else
            snprintf(buf, sizeof(buf), "%d", (int)v);
        lv_label_set_text(s_y_labels[i], buf);
    }

        if (s_hist_count == 0) {
        snprintf(buf, sizeof(buf), "нет данных");
        lv_label_set_text(s_legend_stats, buf);
        return;
    }
    int32_t vmin = INT32_MAX, vmax = INT32_MIN, sum = 0;
    int cnt = 0;
    for (int i = 0; i < CHART_POINTS; i++) {
        if (data[i] < vmin) vmin = data[i];
        if (data[i] > vmax) vmax = data[i];
        sum += data[i];
        cnt++;
    }
    if (cnt > 0) {
        snprintf(buf, sizeof(buf), "мин %d | макс %d | ср %d %s",
                 (int)vmin, (int)vmax, (int)(sum / cnt), m->unit);
    } else {
        snprintf(buf, sizeof(buf), "нет данных");
    }
    lv_label_set_text(s_legend_stats, buf);
    chart_layout_lines();
}

static void close_cb(lv_event_t *e)
{
    (void)e;
    ui_chart_hide();
}


void ui_chart_set_data(const int32_t *hum, const int32_t *press)
{
    if (hum) memcpy(s_humidity, hum, sizeof(int32_t) * CHART_POINTS);
    if (press) memcpy(s_pressure, press, sizeof(int32_t) * CHART_POINTS);
    /* Apply to LVGL chart if it's already created AND visible */
    if (s_chart && s_series && s_root && !lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN)) {
        apply_metric(s_current_metric);
    }
}

/* Фоновая задача для сохранения истории в NVS */
static void chart_nvs_task(void *arg) {
    (void)arg;
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        nvs_handle_t nvs_h;
        if (nvs_open("storage", NVS_READWRITE, &nvs_h) == ESP_OK) {
            nvs_set_blob(nvs_h, "chart_hum", s_humidity, sizeof(s_humidity));
            nvs_set_blob(nvs_h, "chart_prs", s_pressure, sizeof(s_pressure));
            nvs_set_i32(nvs_h, "chart_cnt", s_hist_count);
            nvs_commit(nvs_h);
            nvs_close(nvs_h);
            ESP_LOGI("CHART", "History saved to NVS");
        }
    }
}

void ui_chart_load_history(void) {
    if (s_chart_nvs_task == NULL) {
        xTaskCreate(chart_nvs_task, "chart_nvs", 3072, NULL, 5, &s_chart_nvs_task);
    }
    
    nvs_handle_t nvs_h;
    if (nvs_open("storage", NVS_READONLY, &nvs_h) == ESP_OK) {
        size_t len = sizeof(s_humidity);
        nvs_get_blob(nvs_h, "chart_hum", s_humidity, &len);
        len = sizeof(s_pressure);
        nvs_get_blob(nvs_h, "chart_prs", s_pressure, &len);
        nvs_get_i32(nvs_h, "chart_cnt", &s_hist_count);
        nvs_close(nvs_h);
        ESP_LOGI("CHART", "Loaded %d points from NVS", s_hist_count);

        /* Hold-last: replace zeros/invalid with previous valid value */
        int32_t lh = 50;
        for (int i = 0; i < CHART_POINTS; i++) {
            if (HUM_VALID(s_humidity[i])) lh = s_humidity[i];
            else s_humidity[i] = lh;
        }
        int32_t lp = 750;
        for (int i = 0; i < CHART_POINTS; i++) {
            if (PRESS_VALID(s_pressure[i])) lp = s_pressure[i];
            else s_pressure[i] = lp;
        }
    } else {
        for (int i = 0; i < CHART_POINTS; i++) {
            s_humidity[i] = 50;
            s_pressure[i] = 750;
        }
        s_hist_count = 0;
    }
    ui_chart_set_data(s_humidity, s_pressure);
}

void ui_chart_add_point(int32_t hum, int32_t press) {
    /* Hold-last: invalid input -> carry forward previous valid */
    if (!HUM_VALID(hum)) {
        int32_t v = 50;
        for (int i = CHART_POINTS - 1; i >= 0; i--) {
            if (HUM_VALID(s_humidity[i])) { v = s_humidity[i]; break; }
        }
        hum = v;
    }
    if (!PRESS_VALID(press)) {
        int32_t v = 750;
        for (int i = CHART_POINTS - 1; i >= 0; i--) {
            if (PRESS_VALID(s_pressure[i])) { v = s_pressure[i]; break; }
        }
        press = v;
    }

    for (int i = 0; i < CHART_POINTS - 1; i++) {
        s_humidity[i] = s_humidity[i + 1];
        s_pressure[i] = s_pressure[i + 1];
    }
    s_humidity[CHART_POINTS - 1] = hum;
    s_pressure[CHART_POINTS - 1] = press;
    if (s_hist_count < CHART_POINTS) s_hist_count++;
    
    ui_chart_set_data(s_humidity, s_pressure);
    
    if (s_chart_nvs_task) {
        xTaskNotifyGive(s_chart_nvs_task);
    }
}
void ui_chart_init(void)
{
    if (s_initialized) return;
    s_initialized = true;

    /* Preserve data loaded from NVS by ui_chart_load_history() BEFORE init.
       Only wipe arrays on first boot (no saved history). */
    if (s_hist_count == 0) {
        for (int i = 0; i < CHART_POINTS; i++) {
            s_humidity[i] = 50;
            s_pressure[i] = 750;
        }
    }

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

    /* head */
    lv_obj_t *head = lv_obj_create(s_root);
    lv_obj_remove_style_all(head);
    lv_obj_set_width(head, LV_PCT(100));
    lv_obj_set_height(head, LV_SIZE_CONTENT);
    lv_obj_set_layout(head, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_bottom(head, 8, 0);
    lv_obj_set_style_border_side(head, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(head, 1, 0);
    lv_obj_set_style_border_color(head, lv_color_hex(COL_GRID), 0);
    lv_obj_set_style_border_opa(head, LV_OPA_20, 0);

    lv_obj_t *spacer = lv_obj_create(head);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_size(spacer, 28, 28);

    lv_obj_t *title_box = lv_obj_create(head);
    lv_obj_remove_style_all(title_box);
    lv_obj_set_size(title_box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_layout(title_box, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(title_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(title_box, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(title_box, 10, 0);

    s_title_lbl = lv_label_create(title_box);
    lv_label_set_text(s_title_lbl, "Влажность");
    lv_obj_set_style_text_color(s_title_lbl, lv_color_hex(COL_TEXT), 0);
    lv_obj_set_style_text_font(s_title_lbl, &montserrat_16, 0);

    lv_obj_t *sub = lv_label_create(title_box);
    lv_label_set_text(sub, "последние 3 дня");
    lv_obj_set_style_text_color(sub, lv_color_hex(COL_TEXT), 0);
    lv_obj_set_style_text_font(sub, &montserrat_16, 0);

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

    /* body: [y-labels | chart] */
    lv_obj_t *body = lv_obj_create(s_root);
    lv_obj_remove_style_all(body);
    lv_obj_set_width(body, LV_PCT(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_layout(body, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(body, 6, 0);

    lv_obj_t *y_col = lv_obj_create(body);
    lv_obj_remove_style_all(y_col);
    lv_obj_set_width(y_col, 42);
    lv_obj_set_height(y_col, LV_PCT(100));
    lv_obj_set_layout(y_col, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(y_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(y_col, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_ver(y_col, 4, 0);

    for (int i = 0; i < 5; i++) {
        s_y_labels[i] = lv_label_create(y_col);
        lv_label_set_text(s_y_labels[i], "");
        lv_obj_set_style_text_color(s_y_labels[i], lv_color_hex(COL_TEXT_DIM), 0);
        lv_obj_set_style_text_font(s_y_labels[i], &jetbrains_mono_14, 0);
    }

    s_chart = lv_chart_create(body);
    lv_obj_set_flex_grow(s_chart, 1);
    lv_obj_set_height(s_chart, LV_PCT(100));
    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(s_chart, CHART_POINTS);
    lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    lv_chart_set_div_line_count(s_chart, 3, 2);
    s_series = lv_chart_add_series(s_chart, lv_color_hex(0xffffff),
                                   LV_CHART_AXIS_PRIMARY_Y);

    /* Guide lines: horizontal at y-ticks (OPA_40), vertical day separators (opaque).
       Children of s_chart - created after series so they render on top. */
    for (int i = 0; i < CHART_G_LINES; i++) {
        s_g_line[i] = lv_obj_create(s_chart);
        lv_obj_remove_style_all(s_g_line[i]);
        lv_obj_set_style_bg_color(s_g_line[i], lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_g_line[i], LV_OPA_40, 0);
        lv_obj_set_size(s_g_line[i], 0, 1);
        lv_obj_remove_flag(s_g_line[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(s_g_line[i], LV_OBJ_FLAG_SCROLLABLE);
    }
    for (int i = 0; i < CHART_V_LINES; i++) {
        s_v_line[i] = lv_obj_create(s_chart);
        lv_obj_remove_style_all(s_v_line[i]);
        lv_obj_set_style_bg_color(s_v_line[i], lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_v_line[i], LV_OPA_COVER, 0);
        lv_obj_set_size(s_v_line[i], 1, 0);
        lv_obj_remove_flag(s_v_line[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(s_v_line[i], LV_OBJ_FLAG_SCROLLABLE);
    }

    /* X-axis: bottom horizontal line (1px white) */
    s_axis_x = lv_obj_create(s_chart);
    lv_obj_remove_style_all(s_axis_x);
    lv_obj_set_style_bg_color(s_axis_x, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_axis_x, LV_OPA_COVER, 0);
    lv_obj_set_size(s_axis_x, 0, 1);
    lv_obj_remove_flag(s_axis_x, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_axis_x, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_add_event_cb(s_chart, chart_layout_cb, LV_EVENT_SIZE_CHANGED, NULL);
    lv_obj_add_event_cb(s_chart, draw_event_cb, LV_EVENT_DRAW_MAIN_BEGIN, NULL);

    /* x-labels */
    lv_obj_t *x_row = lv_obj_create(s_root);
    lv_obj_remove_style_all(x_row);
    lv_obj_set_width(x_row, LV_PCT(100));
    lv_obj_set_height(x_row, LV_SIZE_CONTENT);
    lv_obj_set_layout(x_row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(x_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(x_row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(x_row, 48, 0);

    static const char *x_txt[X_AXIS_LABELS] = { "-72ч", "-48ч", "-24ч", "сейчас" };
    for (int i = 0; i < X_AXIS_LABELS; i++) {
        lv_obj_t *l = lv_label_create(x_row);
        lv_label_set_text(l, x_txt[i]);
        lv_obj_set_style_text_color(l, lv_color_hex(COL_TEXT_DIM), 0);
        lv_obj_set_style_text_font(l, &jetbrains_mono_14, 0);
    }

    /* legend */
    lv_obj_t *legend = lv_obj_create(s_root);
    lv_obj_remove_style_all(legend);
    lv_obj_set_width(legend, LV_PCT(100));
    lv_obj_set_height(legend, LV_SIZE_CONTENT);
    lv_obj_set_layout(legend, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(legend, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(legend, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(legend, 4, 0);

        s_legend_stats = lv_label_create(legend);
    lv_label_set_text(s_legend_stats, "");
    lv_obj_set_style_text_color(s_legend_stats, lv_color_hex(COL_TEXT_DIM), 0);
    lv_obj_set_style_text_font(s_legend_stats, &jetbrains_mono_14, 0);

    apply_metric(UI_CHART_METRIC_HUMIDITY);
}

void ui_chart_show(ui_chart_metric_t metric)
{
    if (!s_initialized) ui_chart_init();
    apply_metric(metric);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
    lv_obj_update_layout(s_root);
    chart_layout_lines();
}

void ui_chart_hide(void)
{
    if (!s_initialized || !s_root) return;
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}
