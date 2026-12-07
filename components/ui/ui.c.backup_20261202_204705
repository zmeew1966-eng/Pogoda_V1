#include "ui.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
static void wifi_btn_open_cb(lv_event_t *e);
static void forecast_btn_cb(lv_event_t *e);
#include "ui_fonts.h"
#include "ui_icons.h"
#include "esp_log.h"
#include <string.h>
#include <time.h>
#include "lvgl.h"

static const char *TAG = "UI";

#define COL_NO_DATA  0x808080   /* gray: no data yet (boot) */
#define S_MOSCOW    "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2\xD0\xB0"
#define S_OKT       "\xD0\xBE\xD0\xBA\xD1\x82"
#define S_CLOUDY    "\xD0\x9E\xD0\xB1\xD0\xBB\xD0\xB0\xD1\x87\xD0\xBD\xD0\xBE"
#define S_FEELS     "\xD0\xBE\xD1\x89\xD1\x83\xD1\x89\xD0\xB0\xD0\xB5\xD1\x82\xD1\x81\xD1\x8F +5\xC2\xB0"
#include "ui_chart.h"
#include "ui_kp.h"
#include "owm_client.h"
#include "ui_aqi.h"
#include "ui_brightness.h"
#include "ui_radio.h"
#include "audio_player.h"
#include "ui_alerts.h"
#include "ui_city_picker.h"
#include "alert_client.h"
static void radio_btn_cb(lv_event_t *e) {
    (void)e;
    ui_radio_show();
}
static void bright_click_cb(lv_event_t *e) {
    (void)e;
    ui_brightness_show();
}
static owm_weather_t s_last_weather;

#define S_HUMIDITY  "\xD0\x92\xD0\xBB\xD0\xB0\xD0\xB6\xD0\xBD\xD0\xBE\xD1\x81\xD1\x82\xD1\x8C"
#define S_PRESSURE  "\xD0\x94\xD0\xB0\xD0\xB2\xD0\xBB\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xB5"
/* AQI test data (from HTML mock) */
static void aqi_click_cb(lv_event_t *e) {
    (void)e;
    ui_aqi_data_t data = {
        .aqi = s_last_weather.aqi,
        .pm2_5 = s_last_weather.pm2_5,
        .pm10 = s_last_weather.pm10,
        .no2 = s_last_weather.no2,
        .o3 = s_last_weather.o3,
        .so2 = s_last_weather.so2,
        .co = s_last_weather.co
    };
    ui_aqi_show(&data);
}

/* Chart overlay click handlers (humidity / pressure cards) */
static void hum_click_cb(lv_event_t *e) { ESP_LOGI("chart", "hum_click fired"); (void)e; ui_chart_show(UI_CHART_METRIC_HUMIDITY); }
static void prs_click_cb(lv_event_t *e) { ESP_LOGI("chart", "prs_click fired"); (void)e; ui_chart_show(UI_CHART_METRIC_PRESSURE); }
/* Enable clickable+event-bubble recursively on all descendants (root excluded) */
static void enable_click_bubble_tree(lv_obj_t *root)
{
    uint32_t n = lv_obj_get_child_count(root);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(root, i);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
        enable_click_bubble_tree(c);
    }
}
#define S_WIND      "\xD0\x92\xD0\xB5\xD1\x82\xD0\xB5\xD1\x80"
#define S_PRECIP    "\xD0\x9E\xD1\x81\xD0\xB0\xD0\xB4\xD0\xBA\xD0\xB8"
#define S_VISIB     "\xD0\x92\xD0\xB8\xD0\xB4\xD0\xB8\xD0\xBC\xD0\xBE\xD1\x81\xD1\x82\xD1\x8C"
#define S_KP        "Kp"
#define S_GOOD      "\xD0\xA5\xD0\xBE\xD1\x80\xD0\xBE\xD1\x88\xD0\xBE"

#define U_PERCENT   "%"
#define U_MM        "\xD0\xBC\xD0\xBC"
#define U_MMHG      "\xD0\xBC\xD0\xBC.\xD1\x80\xD1\x82.\xD1\x81\xD1\x82."
#define U_MS        "\xD0\xBC/\xD1\x81"
#define U_KM        "\xD0\xBA\xD0\xBC"

static lv_obj_t *s_lbl_time;
static lv_obj_t *s_lbl_date;
static lv_obj_t *s_lbl_icon;
static lv_obj_t *s_lbl_uvi;
static lv_obj_t *s_lbl_temp;


static lv_obj_t *s_uv_circle = NULL;
static lv_obj_t *s_uv_dot = NULL;
static lv_obj_t *s_alert_banner = NULL;
lv_obj_t *s_alert_icon = NULL;
static lv_obj_t *s_top_center = NULL;
static lv_obj_t *s_sun_btn = NULL;
static lv_obj_t *s_alert_icon_lbl = NULL;
lv_timer_t *s_alert_blink_timer = NULL;
static bool s_alert_blink_state = false;
static lv_obj_t *s_lbl_cond;
static lv_obj_t *s_lbl_feels;
static lv_obj_t *s_lbl_wifi_signal;

/* ---- forecast overlay ---- */
static lv_obj_t *s_forecast_ovl = NULL;
static lv_obj_t *s_hero_hint    = NULL;
static volatile uint32_t s_forecast_gen = 0;
static double s_lat = 55.7522, s_lon = 37.6156;
static char   s_owm_key[64] = {0};
typedef struct {
    lv_obj_t *lbl_day, *lbl_date, *lbl_icon, *lbl_temp_day, *lbl_temp_night, *lbl_temp_val;
    lv_obj_t *icon_precip, *lbl_precip, *icon_humidity, *lbl_humidity, *icon_wind, *lbl_wind;
} forecast_row_t;
static forecast_row_t s_forecast_rows[5];
static lv_obj_t *s_lbl_humid_val;
static lv_obj_t *s_lbl_press_val;
static lv_obj_t *s_lbl_wind_val;
static lv_obj_t *s_lbl_precip_val;
static lv_obj_t *s_lbl_kp_val;
static lv_obj_t *s_kp_circle = NULL;
static lv_obj_t *s_kp_dot = NULL;
static space_weather_t s_last_kp;

static void alert_blink_cb(lv_timer_t *t) {
    (void)t;
    if (!s_alert_icon) return;
    s_alert_blink_state = !s_alert_blink_state;
    lv_obj_set_style_opa(s_alert_icon, s_alert_blink_state ? LV_OPA_COVER : LV_OPA_30, 0);
}
static void alert_click_cb(lv_event_t *e) {
    (void)e;
    ESP_LOGI("UI", "alert_click_cb fired");
    ui_alerts_show();
}
static void kp_click_cb(lv_event_t *e)
{
    (void)e;
    ui_kp_show(&s_last_kp);
}
static lv_obj_t *s_lbl_aqi_badge;
static lv_obj_t *s_lbl_aqi_status;

/* --- auto-added by patch_C2 --- */
static lv_obj_t *s_lbl_city = NULL;
static lv_obj_t *s_lbl_wifi_icon = NULL;
static lv_obj_t *s_card_dot[UI_CARD_COUNT];
static lv_obj_t *s_dot_hint[8];
static int       s_dot_hint_n = 0;

static lv_obj_t *make_transparent(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

/* --- hint dot helper (added by patch_card_hints) --- */
static lv_obj_t *make_hint_dot(lv_obj_t *parent)
{
    lv_obj_t *dot = lv_obj_create(parent);
    lv_obj_set_size(dot, 6, 6);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(UI_DOT_COLOR_BOOT), 0);
    lv_obj_set_style_bg_opa(dot, 255, 0);
    lv_obj_set_style_border_width(dot, 0, 0);
    lv_obj_set_style_shadow_width(dot, 0, 0);
    lv_obj_set_style_shadow_color(dot, lv_color_hex(UI_DOT_COLOR_BOOT), 0);
    lv_obj_set_style_shadow_opa(dot, 160, 0);
    lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(dot, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_flag(dot, LV_OBJ_FLAG_FLOATING);
    lv_obj_align(dot, LV_ALIGN_TOP_RIGHT, -4, 4);
    if (s_dot_hint_n < (int)(sizeof(s_dot_hint)/sizeof(s_dot_hint[0]))) {
        s_dot_hint[s_dot_hint_n++] = dot;
    }
    return dot;
}
/* --------------------------------------------------- */

static lv_obj_t *make_card(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x2A5580), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_30, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(c, LV_OPA_20, 0);
    lv_obj_set_style_radius(c, 10, 0);
    lv_obj_set_style_pad_all(c, 6, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER,
                             LV_FLEX_ALIGN_CENTER,
                             LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text,
                            const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

static void build_card_ext(lv_obj_t *cards, int x, int y, int w, int h,
                           const char *title, lv_obj_t **out_value,
                           const char *default_value, const char *unit, bool has_hint, ui_card_t card_id)
{
    lv_obj_t *c = make_card(cards);
    lv_obj_set_size(c, w, h);
    lv_obj_set_pos(c, x, y);

    make_label(c, title, &montserrat_16, lv_color_hex(0xB0C8E0));

    lv_obj_t *row = make_transparent(c);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER,
                               LV_FLEX_ALIGN_END,
                               LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_gap(row, 3, 0);

    *out_value = make_label(row, default_value, &montserrat_24, lv_color_hex(COL_NO_DATA)); /* value: gray until first fetch */

    if (unit && unit[0]) {
        lv_obj_t *u = make_label(row, unit, &montserrat_14, lv_color_hex(0xB0C8E0));
        lv_obj_set_style_pad_bottom(u, 4, 0);
    }

    if (has_hint) {
        lv_obj_t *dot = make_hint_dot(c);
        if (card_id < UI_CARD_COUNT) s_card_dot[card_id] = dot;
    }
}

static void radio_clicked_cb(lv_event_t *e)
{
    (void)e;
    ESP_LOGI(TAG, "Radio button clicked - TODO: switch to radio stations screen");
}
static lv_obj_t *s_aqi_badge_main = NULL;



static void city_picker_click_cb(lv_event_t *e) {
    (void)e;
    ui_city_picker_show();
}
static void build_main_screen(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x1B3A5C), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(scr, 10, 0);
    lv_obj_set_style_pad_gap(scr, 8, 0);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_START,
                               LV_FLEX_ALIGN_CENTER,
                               LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* ===== TOP BAR (explicit align, no flex between blocks) ===== */
    lv_obj_t *top = lv_obj_create(scr);
    lv_obj_set_size(top, LV_PCT(100), 45);
    lv_obj_set_style_bg_opa(top, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(top, 0, 0);
    lv_obj_set_style_pad_all(top, 0, 0);
    lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE);
    /* PATCH_V19_TOP_OVERFLOW: don't clip the alert icon if it sticks out. */
    lv_obj_add_flag(top, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    static int32_t top_col_dsc[] = { LV_GRID_FR(1), LV_GRID_CONTENT, LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
    static int32_t top_row_dsc[] = { LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
    lv_obj_set_grid_dsc_array(top, top_col_dsc, top_row_dsc);

    /* --- Left: Moscow --- */
    lv_obj_t *lbl_city = make_label(top, S_MOSCOW, &montserrat_20, lv_color_white());
    lv_label_set_long_mode(lbl_city, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lbl_city, 160);
    lv_obj_set_height(lbl_city, LV_SIZE_CONTENT);
    lv_obj_set_style_translate_y(lbl_city, 0, 0); /* PATCH_J_OFFSET: lift city label up */
    s_lbl_city = lbl_city;  /* [patch_C2] */
    lv_obj_add_flag(lbl_city, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(lbl_city, 6);
    lv_obj_add_event_cb(lbl_city, city_picker_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_grid_cell(lbl_city, LV_GRID_ALIGN_START,  0, 1, LV_GRID_ALIGN_CENTER, 0, 1);

    /* --- Center: time | date --- */
    lv_obj_t *center = make_transparent(top);
    /* PATCH_V19_CENTER_OVERFLOW: allow alert icon to stick out to the left
     * without being clipped by the LV_SIZE_CONTENT bounding box. */
    lv_obj_add_flag(center, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_flex_flow(center, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(center, LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(center, 6, 0);
        /* ALERTICON_REPARENT_TO_TOP: parent = top (РЅРµ center), Р±РµР· FLOATING, СЃ С„РёРєСЃ. РїРѕР·РёС†РёРµР№.
       LVGL 9.2 РЅРµ С„Р»Р°С€РёС‚ FLOATING-СЂРµР±С‘РЅРєР°, РІС‹РµР·Р¶Р°СЋС‰РµРіРѕ Р·Р° ext_draw parentР°. */
    /* v18.5: s_alert_icon вЂ” РЅРѕСЂРјР°Р»СЊРЅС‹Р№ flex-СЂРµР±С‘РЅРѕРє center, СЃС‚РѕРёС‚ РџР•Р Р•Р” sun.
       РќРёРєР°РєРёС… IGNORE_LAYOUT/FLOATING/align_to вЂ” flex СЃР°Рј РїРѕСЃС‚Р°РІРёС‚ СЃР»РµРІР° РѕС‚ sun. */
    /* v18.6: s_alert_icon вЂ” flex-СЂРµР±С‘РЅРѕРє center СЃ IGNORE_LAYOUT.
       РќРµ СѓС‡Р°СЃС‚РІСѓРµС‚ РІ СЂР°СЃРєР»Р°РґРєРµ (РЅРµ СЂР°СЃС‚СЏРіРёРІР°РµС‚ center в†’ РЅРµ СЃРґРІРёРіР°РµС‚ date/Radio).
       set_pos(-30, 2) вЂ” РЅР° 30px Р»РµРІРµРµ center, РІ Р·Р°Р·РѕСЂРµ city|center. */
    /* PATCH_N: s_alert_icon removed from top, moved to end of build_main_screen */
    /* Sun icon for brightness control */
    lv_obj_t *sun_btn = lv_obj_create(center);
    lv_obj_set_size(sun_btn, 24, 24);
    lv_obj_set_style_bg_opa(sun_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sun_btn, 0, 0);
    lv_obj_set_style_pad_all(sun_btn, 0, 0);
    lv_obj_remove_flag(sun_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(sun_btn, LV_OBJ_FLAG_CLICKABLE);
    
    lv_obj_t *sun_icon = lv_label_create(sun_btn);
    lv_label_set_text(sun_icon, "\xEF\x86\x85"); /* FontAwesome Sun */
    lv_obj_set_style_text_font(sun_icon, &fa_solid_16, 0);
    lv_obj_set_style_text_color(sun_icon, lv_color_white(), 0);
    lv_obj_center(sun_icon);
    s_sun_btn = sun_btn;
    lv_obj_add_event_cb(sun_btn, bright_click_cb, LV_EVENT_CLICKED, NULL);
s_lbl_time = make_label(center, "12:45", &montserrat_18, lv_color_white());
    make_label(center, "|", &montserrat_14, lv_color_hex(0x88AACC));
    s_lbl_date = make_label(center, "12 " S_OKT, &montserrat_14,
                                     lv_color_hex(0xDCE8F5));
    lv_obj_set_grid_cell(center,   LV_GRID_ALIGN_CENTER, 1, 1, LV_GRID_ALIGN_CENTER, 0, 1);
    s_top_center = center;

    /* --- Right: Radio + WiFi --- */
    lv_obj_t *right = make_transparent(top);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END,
                                 LV_FLEX_ALIGN_CENTER,
                                 LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(right, 4, 0);
    lv_obj_set_style_pad_right(right, 2, 0);
    lv_obj_set_size(right, 150, 24);

    /* Radio button (auto-size, font 16) */
    {
        lv_obj_t *rb = lv_obj_create(right);
        lv_obj_add_flag(rb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(rb, radio_btn_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_set_size(rb, LV_SIZE_CONTENT, 24);
        lv_obj_set_style_pad_all(rb, 4, 0);
        lv_obj_set_style_pad_left(rb, 10, 0);
        lv_obj_set_style_pad_right(rb, 12, 0);
        lv_obj_set_style_pad_column(rb, 6, 0);
        lv_obj_set_style_radius(rb, 8, 0);
        lv_obj_set_style_bg_color(rb, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(rb, 36, 0);
        lv_obj_set_style_border_color(rb, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_border_opa(rb, 46, 0);
        lv_obj_set_style_border_width(rb, 1, 0);
        lv_obj_remove_flag(rb, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(rb, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(rb, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *rdot = lv_obj_create(rb);
        lv_obj_set_size(rdot, 6, 6);
        lv_obj_set_style_radius(rdot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(rdot, lv_color_hex(0x4ADE80), 0);
        lv_obj_set_style_bg_opa(rdot, 255, 0);
        lv_obj_set_style_border_width(rdot, 0, 0);
        lv_obj_remove_flag(rdot, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *txt = lv_label_create(rb);
        lv_label_set_text(txt, "Radio");
        lv_obj_set_style_text_font(txt, &montserrat_16, 0);
        lv_obj_set_style_text_color(txt, lv_color_white(), 0);

        lv_obj_add_event_cb(rb, radio_clicked_cb, LV_EVENT_CLICKED, NULL);
    }

/* WiFi indicator */
    lv_obj_t *wifi = make_transparent(right);
    lv_obj_set_flex_flow(wifi, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(wifi, LV_FLEX_ALIGN_CENTER,
                                LV_FLEX_ALIGN_CENTER,
                                LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(wifi, 3, 0);
    make_label(wifi, ICON_WIFI, &fa_solid_16, lv_color_white());
    s_lbl_wifi_signal = make_label(wifi, "-52", &jetbrains_mono_14,
                                          lv_color_hex(0xDCE8F5));

    lv_obj_set_grid_cell(right,    LV_GRID_ALIGN_END,    2, 1, LV_GRID_ALIGN_CENTER, 0, 1);

    /* ===== HERO ===== */
    lv_obj_t *hero = make_transparent(scr);
    lv_obj_set_size(hero, LV_PCT(100), 93); /* PATCH_O: was 108, reduced to compensate top 30->45 */
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hero, LV_FLEX_ALIGN_CENTER,
                                LV_FLEX_ALIGN_CENTER,
                                LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(hero, 16, 0);

    
    /* UV Index label moved to cards */
s_lbl_temp = make_label(hero, "0\xC2\xB0",
                            &montserrat_bold_80, lv_color_hex(COL_NO_DATA));

    lv_obj_t *wcol = make_transparent(hero);
    lv_obj_set_flex_flow(wcol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(wcol, LV_FLEX_ALIGN_CENTER,
                                LV_FLEX_ALIGN_CENTER,
                                LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(wcol, 4, 0);

    s_lbl_icon = make_label(wcol, ICON_CLOUD, &fa_solid_48, lv_color_hex(COL_NO_DATA));
    s_lbl_cond  = make_label(wcol, "\xE2\x80\x94", &montserrat_16, lv_color_hex(COL_NO_DATA));
    lv_label_set_long_mode(s_lbl_cond, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(s_lbl_cond, 260);
    lv_obj_set_style_text_align(s_lbl_cond, LV_TEXT_ALIGN_CENTER, 0);
    s_lbl_feels = make_label(wcol, "\xD0\xBE\xD1\x89\xD1\x83\xD1\x89\xD0\xB0\xD0\xB5\xD1\x82\xD1\x81\xD1\x8F 0\xC2\xB0", &montserrat_16,
                                   lv_color_hex(COL_NO_DATA));

    /* Hero hint "prognoz ->" (added by patch_hero_hint) */
    {
        lv_obj_t *hh = lv_label_create(hero);
        s_hero_hint = hh;
        lv_label_set_text(hh, "\xD0\xBF\xD1\x80\xD0\xBE\xD0\xB3\xD0\xBD\xD0\xBE\xD0\xB7 >");
        lv_obj_set_style_text_font(hh, &montserrat_14, 0);
        lv_obj_set_style_text_color(hh, lv_color_white(), 0);
        lv_obj_set_style_text_opa(hh, 220, 0);
        lv_obj_add_flag(hh, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_add_flag(hh, LV_OBJ_FLAG_FLOATING);
        lv_obj_set_style_bg_color(hh, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(hh, 36, 0);
    lv_obj_set_style_border_color(hh, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(hh, 46, 0);
    lv_obj_set_style_border_width(hh, 1, 0);
    lv_obj_set_style_radius(hh, 8, 0);
    lv_obj_set_style_pad_left(hh, 10, 0);
    lv_obj_set_style_pad_right(hh, 10, 0);
    lv_obj_set_style_pad_top(hh, 3, 0);
    lv_obj_set_style_pad_bottom(hh, 3, 0);
    lv_obj_align(hh, LV_ALIGN_TOP_RIGHT, -6, 4);
        lv_obj_add_flag(hh, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(hh, 6);
        lv_obj_add_event_cb(hh, forecast_btn_cb, LV_EVENT_CLICKED, NULL);
    }
    /* ===== CARDS ===== */
    lv_obj_t *cards = lv_obj_create(scr);
    lv_obj_set_size(cards, LV_PCT(100), 144);
    lv_obj_set_style_bg_opa(cards, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cards, 0, 0);
    lv_obj_set_style_pad_all(cards, 0, 0);
    lv_obj_remove_flag(cards, LV_OBJ_FLAG_SCROLLABLE);

    const int cw = 148, ch = 68, gap = 8;
    const int x1 = 0, x2 = x1 + cw + gap, x3 = x2 + cw + gap;
    const int y1 = 0, y2 = y1 + ch + gap;

    build_card_ext(cards, x1, y1, cw, ch, S_HUMIDITY, &s_lbl_humid_val,  "0",    U_PERCENT, true, UI_CARD_HUM);
    build_card_ext(cards, x2, y1, cw, ch, S_PRESSURE, &s_lbl_press_val,  "0",    U_MMHG,    true, UI_CARD_PRESS);
    build_card_ext(cards, x3, y1, cw, ch, S_WIND,     &s_lbl_wind_val,   "0",    U_MS,      true, UI_CARD_WIND);
    lv_obj_t *uv_card = make_card(cards);
    lv_obj_set_size(uv_card, cw, ch);
    lv_obj_set_pos(uv_card, x1, y2);
    make_label(uv_card, "\xD0\xA3\xD0\xA4-\xD0\xB8\xD0\xBD\xD0\xB4\xD0\xB5\xD0\xBA\xD1\x81", &montserrat_16, lv_color_hex(0xB0C8E0));
    
    lv_obj_t *uv_row = make_transparent(uv_card);
    lv_obj_set_flex_flow(uv_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(uv_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    
    s_uv_circle = lv_obj_create(uv_row);
    lv_obj_set_size(s_uv_circle, 34, 34);
    lv_obj_set_style_radius(s_uv_circle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_uv_circle, lv_color_hex(COL_NO_DATA), 0); /* gray until first fetch */
    lv_obj_set_style_bg_opa(s_uv_circle, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_uv_circle, 0, 0);
    lv_obj_set_style_pad_all(s_uv_circle, 0, 0);
    lv_obj_remove_flag(s_uv_circle, LV_OBJ_FLAG_SCROLLABLE);
    
    s_lbl_uvi = make_label(s_uv_circle, "0", &montserrat_24, lv_color_white());
    lv_obj_center(s_lbl_uvi);

    /* РЎРµСЂР°СЏ С‚РѕС‡РєР° РІ СѓРіР»Сѓ */
    s_uv_dot = lv_obj_create(uv_card);
    lv_obj_set_size(s_uv_dot, 6, 6);
    lv_obj_set_style_radius(s_uv_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_uv_dot, lv_color_hex(0x808080), 0);
    lv_obj_set_style_bg_opa(s_uv_dot, 255, 0);
    lv_obj_set_style_border_width(s_uv_dot, 0, 0);
    lv_obj_set_style_shadow_width(s_uv_dot, 0, 0);
    lv_obj_remove_flag(s_uv_dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_uv_dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_uv_dot, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_flag(s_uv_dot, LV_OBJ_FLAG_FLOATING);
    lv_obj_align(s_uv_dot, LV_ALIGN_TOP_RIGHT, -4, 4);
    s_card_dot[UI_CARD_UV] = s_uv_dot;
    lv_obj_t *kp_card = make_card(cards);
    lv_obj_set_size(kp_card, cw, ch);
    lv_obj_set_pos(kp_card, x2, y2);
    make_label(kp_card, S_KP, &montserrat_16, lv_color_hex(0xB0C8E0));
    
    lv_obj_t *row = make_transparent(kp_card);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    
    s_kp_circle = lv_obj_create(row);
    lv_obj_set_size(s_kp_circle, 34, 34);
    lv_obj_set_style_radius(s_kp_circle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_kp_circle, lv_color_hex(COL_NO_DATA), 0);
    lv_obj_set_style_bg_opa(s_kp_circle, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_kp_circle, 0, 0);
    lv_obj_set_style_pad_all(s_kp_circle, 0, 0);
    lv_obj_remove_flag(s_kp_circle, LV_OBJ_FLAG_SCROLLABLE);
    
    s_lbl_kp_val = make_label(s_kp_circle, "0", &montserrat_24, lv_color_hex(0x000000));
    lv_obj_center(s_lbl_kp_val);
    
    s_kp_dot = make_hint_dot(kp_card);
    s_card_dot[UI_CARD_KP] = s_kp_dot;

    /* Hooked to chart overlay: attach click handlers to humidity/pressure cards. */
    {
        lv_obj_t *p;
        p = s_lbl_humid_val;
        while (p && lv_obj_get_parent(p) != cards) p = lv_obj_get_parent(p);
        if (p) { lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE); enable_click_bubble_tree(p); lv_obj_add_event_cb(p, hum_click_cb, LV_EVENT_CLICKED, NULL); ESP_LOGI("chart", "hum hook attached"); } else { ESP_LOGW("chart", "hum hook FAILED: card not found"); }
        p = s_lbl_press_val;
        while (p && lv_obj_get_parent(p) != cards) p = lv_obj_get_parent(p);
        if (p) { lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE); enable_click_bubble_tree(p); lv_obj_add_event_cb(p, prs_click_cb, LV_EVENT_CLICKED, NULL); ESP_LOGI("chart", "prs hook attached"); } else { ESP_LOGW("chart", "prs hook FAILED: card not found"); }
    }

    /* AQI card */
    lv_obj_t *aqi = make_card(cards);
    lv_obj_add_flag(aqi, LV_OBJ_FLAG_CLICKABLE);
        /* Kp card click -> overlay */
    {
        lv_obj_t *p = s_lbl_kp_val;
        while (p && lv_obj_get_parent(p) != cards) p = lv_obj_get_parent(p);
        if (p) {
            lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
            enable_click_bubble_tree(p);
            lv_obj_add_event_cb(p, kp_click_cb, LV_EVENT_CLICKED, NULL);
        }
    }
    lv_obj_add_event_cb(aqi, aqi_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_size(aqi, cw, ch);
    lv_obj_set_pos(aqi, x3, y2);

    make_label(aqi, "AQI", &montserrat_16, lv_color_hex(0xB0C8E0));

    lv_obj_t *aqi_row = make_transparent(aqi);
    lv_obj_set_flex_flow(aqi_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(aqi_row, LV_FLEX_ALIGN_CENTER,
                                   LV_FLEX_ALIGN_CENTER,
                                   LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(aqi_row, 6, 0);

    lv_obj_t *badge = lv_obj_create(aqi_row);
    s_aqi_badge_main = badge;
        lv_obj_set_size(badge, 34, 34);
    lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(badge, lv_color_hex(COL_NO_DATA), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(badge, 0, 0);
    lv_obj_set_style_pad_all(badge, 0, 0);
    lv_obj_remove_flag(badge, LV_OBJ_FLAG_SCROLLABLE);

    s_lbl_aqi_badge = make_label(badge, "0",  &montserrat_24, lv_color_white());
    lv_obj_center(s_lbl_aqi_badge);

    s_lbl_aqi_status = make_label(aqi_row, "\xE2\x80\x94", &montserrat_16,
                                          lv_color_hex(COL_NO_DATA));
    s_card_dot[UI_CARD_AQI] = make_hint_dot(aqi);
    enable_click_bubble_tree(aqi);

    /* PATCH_N_ALERT_ICON: Alert icon as child of scr, floating, positioned near weather icon */
    s_alert_icon = lv_obj_create(scr);
    lv_obj_set_size(s_alert_icon, 32, 32);
    lv_obj_set_style_bg_color(s_alert_icon, lv_color_hex(0xFACC15), 0);
    lv_obj_set_style_bg_opa(s_alert_icon, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_alert_icon, 0, 0);
    lv_obj_set_style_shadow_width(s_alert_icon, 0, 0);
    lv_obj_set_style_radius(s_alert_icon, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(s_alert_icon, 0, 0);
    lv_obj_remove_flag(s_alert_icon, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_alert_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_alert_icon, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_alert_icon, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_flag(s_alert_icon, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_event_cb(s_alert_icon, alert_click_cb, LV_EVENT_CLICKED, NULL);

    s_alert_icon_lbl = lv_label_create(s_alert_icon);
    lv_label_set_text(s_alert_icon_lbl, "!");
    lv_obj_set_style_text_font(s_alert_icon_lbl, &montserrat_20, 0);
    lv_obj_set_style_text_color(s_alert_icon_lbl, lv_color_hex(0x000000), 0);
    lv_obj_center(s_alert_icon_lbl);

}
/* ---------- OWM icon mapping ---------- */
const char *ui_weather_icon_from_owm(const char *code)
{
    if (!code || !code[0]) return ICON_CLOUD;
    if (!strcmp(code, "01d")) return ICON_SUN;
    if (!strcmp(code, "01n")) return ICON_MOON;
    if (!strcmp(code, "02d")) return ICON_CLOUD_SUN;
    if (!strcmp(code, "02n")) return ICON_CLOUD_MOON;
    if (!strcmp(code, "03d") || !strcmp(code, "03n")) return ICON_CLOUD;
    if (!strcmp(code, "04d") || !strcmp(code, "04n")) return ICON_CLOUD;
    if (!strcmp(code, "09d") || !strcmp(code, "09n")) return ICON_CLOUD_RAIN;
    if (!strcmp(code, "10d")) return ICON_CLOUD_SUN_RAIN;
    if (!strcmp(code, "10n")) return ICON_CLOUD_MOON_RAIN;
    if (!strcmp(code, "11d") || !strcmp(code, "11n")) return ICON_CLOUD_BOLT;
    if (!strcmp(code, "13d") || !strcmp(code, "13n")) return ICON_SNOWFLAKE;
    if (!strcmp(code, "50d") || !strcmp(code, "50n")) return ICON_SMOG;
    return ICON_CLOUD;
}

void ui_update_weather(const owm_weather_t *w)
{
    if (!w) return;
    
    /* Add local history point (every 10 minutes) */
    static uint32_t last_chart_update = 0;
    if (xTaskGetTickCount() - last_chart_update > pdMS_TO_TICKS(540000)) {
        last_chart_update = xTaskGetTickCount();
        ui_chart_add_point(w->humidity, w->pressure_mmhg);
        ESP_LOGI("UI", "Chart point added: hum=%d, press=%d", w->humidity, w->pressure_mmhg);
    }


    /* 1. Update UV Index */
    if (s_lbl_uvi) {
        char uv_buf[16];
        snprintf(uv_buf, sizeof(uv_buf), "%d", w->uvi);
        lv_label_set_text(s_lbl_uvi, uv_buf);
        
        /* Р¦РІРµС‚ РїРѕ С€РєР°Р»Рµ Р’РћР—: 0-2 Р·РµР»С‘РЅС‹Р№, 3-5 Р¶С‘Р»С‚С‹Р№, 6-7 РѕСЂР°РЅР¶РµРІС‹Р№, 8+ РєСЂР°СЃРЅС‹Р№ */
        uint32_t uv_col = 0x22C55E; /* Р—РµР»С‘РЅС‹Р№ */
        lv_color_t txt_col = lv_color_hex(0x000000); /* Р§С‘СЂРЅС‹Р№ С‚РµРєСЃС‚ */
        
        if (w->uvi >= 8) {
            uv_col = 0xEF4444; /* РљСЂР°СЃРЅС‹Р№ */
            txt_col = lv_color_white();
        } else if (w->uvi >= 6) {
            uv_col = 0xFB923C; /* РћСЂР°РЅР¶РµРІС‹Р№ */
            txt_col = lv_color_white();
        } else if (w->uvi >= 3) {
            uv_col = 0xFACC15; /* Р–С‘Р»С‚С‹Р№ */
            txt_col = lv_color_hex(0x000000);
        }
        
        if (s_uv_circle) {
            lv_obj_set_style_bg_color(s_uv_circle, lv_color_hex(uv_col), 0);
        }
        lv_obj_set_style_text_color(s_lbl_uvi, txt_col, 0);


    }

    /* 2. Alert Banner */
    if (s_alert_banner) {
        if (w->alert_event[0] != 0) {
            lv_obj_t *child = lv_obj_get_child(s_alert_banner, 0);
            if (child) lv_label_set_text(child, w->alert_event);
            lv_obj_remove_flag(s_alert_banner, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(s_alert_banner);
        } else {
            lv_obj_add_flag(s_alert_banner, LV_OBJ_FLAG_HIDDEN);
        }
    }



    if (w && w->aqi > 0) {
        uint32_t aqi_col = ui_aqi_get_color(w->aqi);
        if (s_aqi_badge_main) {
            lv_obj_set_style_bg_color(s_aqi_badge_main, lv_color_hex(aqi_col), 0);
            lv_obj_set_style_shadow_color(s_aqi_badge_main, lv_color_hex(aqi_col), 0);
            lv_color_t txt_col = (w->aqi > 150) ? lv_color_hex(0xffffff) : lv_color_hex(0x000000);
            if (s_lbl_aqi_badge) lv_obj_set_style_text_color(s_lbl_aqi_badge, txt_col, 0);
        }
        if (s_lbl_aqi_status) {
            lv_obj_set_style_text_color(s_lbl_aqi_status, lv_color_hex(aqi_col), 0);
        }
    }

    if (s_last_weather.aqi > 0) {
        uint32_t col = ui_aqi_get_color(s_last_weather.aqi);
        lv_color_t c = lv_color_hex(col);
        
        // РћР±РЅРѕРІР»СЏРµРј С†РІРµС‚ Р±РµР№РґР¶Р° AQI РЅР° РіР»Р°РІРЅРѕРј СЌРєСЂР°РЅРµ
        // (РС‰РµРј РµРіРѕ С‡РµСЂРµР· СЂРѕРґРёС‚РµР»СЏ С‚РµРєСЃС‚Р°, РµСЃР»Рё РЅРµС‚ РїСЂСЏРјРѕР№ РїРµСЂРµРјРµРЅРЅРѕР№)
                if (s_aqi_badge_main) {
            lv_obj_set_style_bg_color(s_aqi_badge_main, c, 0);
            lv_obj_set_style_shadow_color(s_aqi_badge_main, c, 0);
            lv_color_t txt = (s_last_weather.aqi > 150) ? lv_color_hex(0xffffff) : lv_color_hex(0x000000);
            lv_obj_set_style_text_color(s_aqi_badge_main, txt, 0);
        }
    }
    if (!w) return;
    s_last_weather = *w; // РЎРѕС…СЂР°РЅСЏРµРј РґР»СЏ AQI
    if (w) s_last_weather = *w;
    if (!w) return;
    char buf[64];

    if (s_lbl_temp) {
        snprintf(buf, sizeof(buf), "%+d\xC2\xB0", (int)(w->temp_c + (w->temp_c >= 0 ? 0.5f : -0.5f)));
        if (strcmp(lv_label_get_text(s_lbl_temp), buf) != 0) {
            lv_label_set_text(s_lbl_temp, buf);
        }
    }
    
    
    if (s_lbl_cond && w->condition[0]) {
        if (strcmp(lv_label_get_text(s_lbl_cond), w->condition) != 0) {
            lv_label_set_text(s_lbl_cond, w->condition);
        }
    }
    if (s_lbl_feels) {
        snprintf(buf, sizeof(buf),
                 "\xD0\xBE\xD1\x89\xD1\x83\xD1\x89\xD0\xB0\xD0\xB5\xD1\x82\xD1\x81\xD1\x8F %+d\xC2\xB0",
                 (int)(w->feels_like_c + (w->feels_like_c >= 0 ? 0.5f : -0.5f)));
        lv_label_set_text(s_lbl_feels, buf);
    }
    if (s_lbl_humid_val) {
        snprintf(buf, sizeof(buf), "%d", w->humidity);
        lv_label_set_text(s_lbl_humid_val, buf);
    }
    if (s_lbl_press_val) {
        snprintf(buf, sizeof(buf), "%d", w->pressure_mmhg);
        lv_label_set_text(s_lbl_press_val, buf);
    }
    if (s_lbl_wind_val) {
        snprintf(buf, sizeof(buf), "%.1f", w->wind_ms);
        lv_label_set_text(s_lbl_wind_val, buf);
    }
    if (s_lbl_precip_val) {
        snprintf(buf, sizeof(buf), "%.1f", w->precip_mm);
        lv_label_set_text(s_lbl_precip_val, buf);
    }
    /* (visibility no longer shown вЂ” replaced by Kp card) */
    if (s_lbl_aqi_badge) {
        snprintf(buf, sizeof(buf), "%d", w->aqi);
        lv_label_set_text(s_lbl_aqi_badge, buf);
    }
    if (s_lbl_aqi_status && w->aqi_text[0]) {
        lv_label_set_text(s_lbl_aqi_status, w->aqi_text);
    }
    if (s_lbl_icon && w->icon_code[0]) {
        lv_label_set_text(s_lbl_icon, ui_weather_icon_from_owm(w->icon_code));
    }
    /* data-arrived: restore normal colors */
    if (s_lbl_temp)  lv_obj_set_style_text_color(s_lbl_temp,  lv_color_white(), 0);
    if (s_lbl_cond)  lv_obj_set_style_text_color(s_lbl_cond,  lv_color_white(), 0);
    if (s_lbl_feels) lv_obj_set_style_text_color(s_lbl_feels, lv_color_hex(0xA8C0D8), 0);
    if (s_lbl_humid_val) lv_obj_set_style_text_color(s_lbl_humid_val, lv_color_white(), 0);
    if (s_lbl_press_val) lv_obj_set_style_text_color(s_lbl_press_val, lv_color_white(), 0);
    if (s_lbl_wind_val)  lv_obj_set_style_text_color(s_lbl_wind_val,  lv_color_white(), 0);
    if (s_lbl_icon)      lv_obj_set_style_text_color(s_lbl_icon,      lv_color_hex(0xFFE066), 0);
    ESP_LOGI(TAG, "ui_update_weather applied");
}

void ui_update_wifi_rssi(int8_t rssi)
{
    if (!s_lbl_wifi_signal) return;
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", rssi);
    lv_label_set_text(s_lbl_wifi_signal, buf);
}

void ui_update_time(const char *hhmm)
{
    if (s_lbl_time && hhmm) lv_label_set_text(s_lbl_time, hhmm);
}

void ui_update_date(const char *d_mmm)
{
    if (s_lbl_date && d_mmm) lv_label_set_text(s_lbl_date, d_mmm);
}

static void resolve_wifi_icon(void)
{
    if (!s_lbl_wifi_signal) return;
    lv_obj_t *parent = lv_obj_get_parent(s_lbl_wifi_signal);
    if (!parent) return;
    uint32_t n = lv_obj_get_child_count(parent);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *ch = lv_obj_get_child(parent, i);
        if (ch && ch != s_lbl_wifi_signal) {
            s_lbl_wifi_icon = ch;
        if (s_lbl_wifi_icon && lv_obj_get_event_count(s_lbl_wifi_icon) == 0) {
            lv_obj_add_flag(s_lbl_wifi_icon, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_pad_all(s_lbl_wifi_icon, 4, 0);
            lv_obj_add_event_cb(s_lbl_wifi_icon, wifi_btn_open_cb, LV_EVENT_CLICKED, NULL);
        }
            return;
        }
    }
}


/* Alert banner overlay (hidden by default) */
static void build_alert_banner(void) {
    s_alert_banner = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_alert_banner, LV_PCT(90), 40);
    lv_obj_align(s_alert_banner, LV_ALIGN_TOP_MID, 0, 10);
    lv_obj_set_style_bg_color(s_alert_banner, lv_color_hex(0xEF4444), 0);
    lv_obj_set_style_border_color(s_alert_banner, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(s_alert_banner, 2, 0);
    lv_obj_set_style_radius(s_alert_banner, 8, 0);
    lv_obj_add_flag(s_alert_banner, LV_OBJ_FLAG_HIDDEN);
    
    lv_obj_t *lbl = lv_label_create(s_alert_banner);
    lv_label_set_text(lbl, "\xD0\x92\xD0\xBD\xD0\xB8\xD0\xBC\xD0\xB0\xD0\xBD\xD0\xB8\xD0\xB5!");
    lv_obj_set_style_text_font(lbl, &montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, lv_color_white(), 0);
    lv_obj_center(lbl);
}
void ui_update_alert_icon_color(int severity);
static void alert_poll_timer_cb(lv_timer_t *t) {
    (void)t;
    /* v18.7: align_to РІ С‚Р°Р№РјРµСЂРµ (РїРѕСЃР»Рµ layout) вЂ” СЃР»РµРІР° РѕС‚ center, РІРїР»РѕС‚РЅСѓСЋ Рє sun */
    if (s_alert_icon && s_top_center) {
        lv_obj_align_to(s_alert_icon, s_lbl_icon, LV_ALIGN_OUT_LEFT_MID, -27, 0); /* PATCH_K: alert icon at city top-right */
    }
    if (alert_client_consume_ui_dirty()) {
        ui_update_alert_icon();
        if (alert_client_has_unread()) {
            ESP_LOGI("UI", "alert: showing overlay (unread detected)");
            ui_alerts_show();
        }
    }
}
/* PATCH_L_DYNAMIC_COLOR: Change alert icon color based on severity */
void ui_update_alert_icon_color(int severity) {
    if (!s_alert_icon_lbl) return;
    uint32_t col = 0xFACC15; /* Default Yellow */
    switch (severity) {
        case 4: col = 0xEF4444; break; /* Extreme - Red */
        case 3: col = 0xF97316; break; /* Severe - Orange */
        case 2: col = 0xFACC15; break; /* Moderate - Yellow */
        case 1: col = 0x3B82F6; break; /* Minor - Blue */
        default: col = 0xFACC15; break;
    }
    lv_obj_set_style_text_color(s_alert_icon_lbl, lv_color_hex(col), 0);
}
void ui_init(void)
{
    ui_brightness_load();
    audio_player_init(15, 16, 17);
    audio_player_load_volume();
    ui_chart_load_history();
    ESP_LOGI(TAG, "ui_init() started");
    lv_obj_t *scr = lv_scr_act();
    build_main_screen(scr);
    build_alert_banner();
    ui_update_city("");
    resolve_wifi_icon();
    lv_obj_invalidate(scr);
    ESP_LOGI(TAG, "ui_init() done");
    ui_alerts_init();
    lv_timer_create(alert_poll_timer_cb, 1000, NULL);
    ui_update_alert_icon();
    ui_overlays_init();
    ui_city_picker_init();
    
    s_alert_blink_timer = lv_timer_create(alert_blink_cb, 2000, NULL);
    lv_timer_pause(s_alert_blink_timer);
    ui_kp_init();
    ui_set_dot_state_all(UI_DOT_BOOT);
}
/* --- public functions added by patch_C2 --- */
void ui_update_city(const char *city)
{
    if (!s_lbl_city) return; /* PATCH_V18_CITY_FALLBACK */
    if (!city || !city[0]) city = S_MOSCOW;
    
    static char buf[128];
    strncpy(buf, city, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    
    /* PATCH_J_MULTILINE: split on first space if no newline already present */
    if (!strchr(buf, '\n')) {
        char *sp = strchr(buf, ' ');
        if (sp && sp[1] != 0) {
            *sp = '\n';
        }
    }
    
    lv_label_set_text(s_lbl_city, buf);
}

void ui_update_wifi_state(bool connected, int8_t rssi)
{
    lv_color_t c = connected ? lv_color_hex(0x00FF00) : lv_color_hex(0xFF0000);
    if (s_lbl_wifi_signal) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d", (int)rssi);
        lv_label_set_text(s_lbl_wifi_signal, buf);
        lv_obj_set_style_text_color(s_lbl_wifi_signal, c, 0);
    }
    if (s_lbl_wifi_icon) {
        lv_obj_set_style_text_color(s_lbl_wifi_icon, c, 0);
    }
}

static uint32_t dot_state_to_color(ui_dot_state_t s)
{
    switch (s) {
        case UI_DOT_OK:         return UI_DOT_COLOR_OK;
        case UI_DOT_FETCH_FAIL: return UI_DOT_COLOR_FAIL;
        case UI_DOT_OFFLINE:    return UI_DOT_COLOR_OFFLINE;
        case UI_DOT_BOOT:
        default:                return UI_DOT_COLOR_BOOT;
    }
}

void ui_set_dot_state_card(ui_card_t card, ui_dot_state_t s)
{
    if (card >= UI_CARD_COUNT) return;
    lv_obj_t *dot = s_card_dot[card];
    if (!dot) return;
    lv_color_t c = lv_color_hex(dot_state_to_color(s));
    lv_obj_set_style_bg_color(dot, c, 0);
    lv_obj_set_style_shadow_color(dot, c, 0);
}

void ui_set_dot_state_all(ui_dot_state_t s)
{
    for (int i = 0; i < UI_CARD_COUNT; i++) {
        ui_set_dot_state_card((ui_card_t)i, s);
    }
}

/* legacy aliases */
void ui_set_cards_dots_color(lv_color_t c)
{
    for (int i = 0; i < UI_CARD_COUNT; i++) {
        if (!s_card_dot[i]) continue;
        lv_obj_set_style_bg_color(s_card_dot[i], c, 0);
        lv_obj_set_style_shadow_color(s_card_dot[i], c, 0);
    }
}

void ui_update_kp(const space_weather_t *sw)
{


    if (!sw) return;
    s_last_kp = *sw;
    if (s_lbl_kp_val) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d", sw->kp);
        lv_label_set_text(s_lbl_kp_val, buf);
    }
    uint32_t kp_col = sw->color;
    if (kp_col == 0) {
        if (sw->kp >= 5) kp_col = 0xFF0000;
        else if (sw->kp >= 4) kp_col = 0xFFCC00;
        else kp_col = 0x00FF00;
    }
    
    if (s_kp_circle) {
        lv_obj_set_style_bg_color(s_kp_circle, lv_color_hex(kp_col), 0);
    }

}

void ui_set_kp_dot_error(void)
{
    ui_set_dot_state_card(UI_CARD_KP, UI_DOT_FETCH_FAIL);
}

/* ============================================================
 * Overlays: Wi-Fi list / password / confirm
 * ============================================================ */
#include "freertos/semphr.h"
#include "esp_wifi.h"
#include "wifi_manager.h"
#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <stdio.h>

extern SemaphoreHandle_t s_lvgl_mutex;

#define RU_WIFI_TITLE     "Wi-Fi \xD1\x81\xD0\xB5\xD1\x82\xD0\xB8"
#define RU_CONNECT_HINT   "\xD0\xBD\xD0\xB0\xD0\xB6\xD0\xBC\xD0\xB8\xD1\x82\xD0\xB5 \xD0\xB4\xD0\xBB\xD1\x8F \xD0\xBF\xD0\xBE\xD0\xB4\xD0\xBA\xD0\xBB\xD1\x8E\xD1\x87\xD0\xB5\xD0\xBD\xD0\xB8\xD1\x8F"
#define RU_CONNECTED      "\xD0\xBF\xD0\xBE\xD0\xB4\xD0\xBA\xD0\xBB\xD1\x8E\xD1\x87\xD0\xB5\xD0\xBD\xD0\xBE"
#define RU_NO_NETS        "\xD0\xA1\xD0\xB5\xD1\x82\xD0\xB8 \xD0\xBD\xD0\xB5 \xD0\xBD\xD0\xB0\xD0\xB9\xD0\xB4\xD0\xB5\xD0\xBD\xD1\x8B"
#define RU_SCANNING       "\xD0\xA1\xD0\xBA\xD0\xB0\xD0\xBD\xD0\xB8\xD1\x80\xD0\xBE\xD0\xB2\xD0\xB0\xD0\xBD\xD0\xB8\xD0\xB5..."
#define RU_DISCONNECT_Q   "\xD0\x9E\xD1\x82\xD0\xBA\xD0\xBB\xD1\x8E\xD1\x87\xD0\xB8\xD1\x82\xD1\x8C\xD1\x81\xD1\x8F \xD0\xBE\xD1\x82 \xD1\x81\xD0\xB5\xD1\x82\xD0\xB8?"
#define RU_NET_WILL_DIS   "\xD0\xA1\xD0\xB5\xD1\x82\xD1\x8C %s \xD0\xB1\xD1\x83\xD0\xB4\xD0\xB5\xD1\x82 \xD0\xBE\xD1\x82\xD0\xBA\xD0\xBB\xD1\x8E\xD1\x87\xD0\xB5\xD0\xBD\xD0\xB0."
#define RU_CANCEL         "\xD0\x9E\xD1\x82\xD0\xBC\xD0\xB5\xD0\xBD\xD0\xB0"
#define RU_DELETE         "\xD0\xA3\xD0\xB4\xD0\xB0\xD0\xBB\xD0\xB8\xD1\x82\xD1\x8C"
#define RU_ENTER_PASS     "\xD0\x92\xD0\xB2\xD0\xB5\xD0\xB4\xD0\xB8\xD1\x82\xD0\xB5 \xD0\xBF\xD0\xB0\xD1\x80\xD0\xBE\xD0\xBB\xD1\x8C"
#define RU_PASS_HINT      "\xD0\xBF\xD0\xB0\xD1\x80\xD0\xBE\xD0\xBB\xD1\x8C \xD1\x81\xD0\xB5\xD1\x82\xD0\xB8..."
#define RU_CONNECT_BTN    "\xD0\x9F\xD0\xBE\xD0\xB4\xD0\xBA\xD0\xBB\xD1\x8E\xD1\x87\xD0\xB8\xD1\x82\xD1\x8C"
#define RU_SPACE_BTN      "\xD0\xBF\xD1\x80\xD0\xBE\xD0\xB1\xD0\xB5\xD0\xBB"

typedef struct { lv_obj_t *lbl; char ch; } key_ref_t;
typedef struct {
    uint32_t gen;
    uint16_t count;
    wifi_scan_result_t results[WIFI_MAX_SCAN];
} scan_payload_t;

#define WIFI_ROWS_PER_PAGE 5

static lv_obj_t *s_wifi_ovl  = NULL;
static lv_obj_t *s_wifi_list = NULL;
static lv_obj_t *s_wifi_lbl_page = NULL;
static lv_obj_t *s_wifi_btn_prev = NULL;
static lv_obj_t *s_wifi_btn_next = NULL;
static int s_wifi_page = 0;
static int s_wifi_total_pages = 1;

static wifi_scan_result_t s_wifi_results[WIFI_MAX_SCAN];
static uint16_t s_wifi_results_n = 0;
static char s_wifi_conn_ssid[33] = {0};

static lv_obj_t *s_confirm_ovl   = NULL;
static lv_obj_t *s_confirm_title = NULL;
static lv_obj_t *s_confirm_text  = NULL;
static char      s_confirm_ssid[33];

static lv_obj_t *s_pass_ovl       = NULL;
static lv_obj_t *s_pass_field_lbl = NULL;
static lv_obj_t *s_pass_error_lbl = NULL;
static lv_obj_t *s_pass_ssid_lbl  = NULL;

static lv_obj_t *s_pass_cursor    = NULL;
static lv_obj_t *s_pass_shift[2]  = {0};
static lv_timer_t *s_pass_cur_tm  = NULL;

static char s_pass_buf[64];
static int  s_pass_len  = 0;
static bool s_pass_caps = false;
static char s_pass_target_ssid[33];

static volatile uint32_t s_scan_gen = 0;
static key_ref_t   s_keys[64];
static int         s_keys_n = 0;

static void net_clicked_cb(lv_event_t *e);
static void wifi_refresh_list(void);
static void wifi_prev_page_cb(lv_event_t *e) {
    if (s_wifi_page > 0) { s_wifi_page--; wifi_refresh_list(); }
}
static void wifi_next_page_cb(lv_event_t *e) {
    if (s_wifi_page < s_wifi_total_pages - 1) { s_wifi_page++; wifi_refresh_list(); }
}
static void show_confirm_forget(const char *ssid);

static void pass_update_field(void)
{
    if (s_pass_field_lbl) {
        if (s_pass_len == 0) {
            lv_label_set_text(s_pass_field_lbl, "\xD0\x92\xD0\xB2\xD0\xB5\xD0\xB4\xD0\xB8\xD1\x82\xD0\xB5 \xD0\xBF\xD0\xB0\xD1\x80\xD0\xBE\xD0\xBB\xD1\x8C...");
            lv_obj_set_style_text_color(s_pass_field_lbl, lv_color_hex(0x808080), 0);
        } else {
            lv_label_set_text(s_pass_field_lbl, s_pass_buf);
            lv_obj_set_style_text_color(s_pass_field_lbl, lv_color_white(), 0);
        }
    }
    if (s_pass_error_lbl) {
        lv_obj_add_flag(s_pass_error_lbl, LV_OBJ_FLAG_HIDDEN);
    }
}

static void pass_error_async_cb(void *arg)
{
    if (s_pass_error_lbl) {
        if (s_pass_ovl) {
            /* Р’РѕР·РІСЂР°С‰Р°РµРј РѕРєРЅРѕ РїР°СЂРѕР»СЏ РЅР° СЌРєСЂР°РЅ */
            lv_obj_remove_flag(s_pass_ovl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(s_pass_ovl);
        }
        lv_obj_remove_flag(s_pass_error_lbl, LV_OBJ_FLAG_HIDDEN);
    }
}

static void wifi_connect_success_cb(void *arg)
{
    ESP_LOGI("UI", ">>> wifi_connect_success_cb: \xD0\xA1\xD0\x9A\xD0\xA0\xD0\xAB\xD0\x92\xD0\x90\xD0\x95\xD0\x9C \xD0\x9E\xD0\x9A\xD0\x9D\xD0\x90 <<<");
    if (s_pass_ovl) lv_obj_add_flag(s_pass_ovl, LV_OBJ_FLAG_HIDDEN);
    if (s_wifi_ovl) lv_obj_add_flag(s_wifi_ovl, LV_OBJ_FLAG_HIDDEN);
}

void ui_wifi_connect_success(void)
{
    ESP_LOGI("UI", ">>> ui_wifi_connect_success \xD0\x92\xD0\xAB\xD0\x97\xD0\x92\xD0\x90\xD0\x9D\xD0\x90 <<<");
    if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
        lv_async_call(wifi_connect_success_cb, NULL);
        xSemaphoreGive(s_lvgl_mutex);
    }
}

void ui_show_pass_error(void)
{
    if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
        lv_async_call(pass_error_async_cb, NULL);
        xSemaphoreGive(s_lvgl_mutex);
    }
}
static void show_password_for(const char *ssid);
static void wifi_scan_task(void *arg);
static void wifi_scan_apply(void *arg);

static lv_obj_t *make_fullscreen_overlay(void)
{
    lv_obj_t *o = lv_obj_create(lv_layer_top());
    lv_obj_set_size(o, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(o, lv_color_hex(0x0b1420), 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}

static void make_header(lv_obj_t *parent, const char *title,
                        bool with_back, lv_event_cb_t back_cb, lv_event_cb_t close_cb)
{
    lv_obj_t *head = lv_obj_create(parent);
    lv_obj_set_size(head, LV_PCT(100), 36);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(head, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(head, 0, 0);
    lv_obj_set_style_pad_all(head, 0, 0);
    lv_obj_remove_flag(head, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *left = lv_obj_create(head);
    lv_obj_set_size(left, 28, 28);
    lv_obj_set_style_bg_color(left, lv_color_hex(0x1A2634), 0);
    lv_obj_set_style_bg_opa(left, with_back ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(left, 7, 0);
    lv_obj_set_style_border_width(left, 0, 0);
    lv_obj_remove_flag(left, LV_OBJ_FLAG_SCROLLABLE);
    if (with_back) {
        lv_obj_add_flag(left, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(left, back_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *lb = lv_label_create(left);
        lv_label_set_text(lb, ICON_ARROW_L);
        lv_obj_set_style_text_font(lb, &fa_solid_16, 0);
        lv_obj_set_style_text_color(lb, lv_color_hex(0xCFE3F2), 0);
        lv_obj_center(lb);
    }

    lv_obj_t *tl = lv_label_create(head);
    lv_label_set_text(tl, title);
    lv_obj_set_style_text_font(tl, &montserrat_16, 0);
    lv_obj_set_style_text_color(tl, lv_color_hex(0xFFFFFF), 0);

    lv_obj_t *right = lv_obj_create(head);
    lv_obj_set_size(right, 28, 28);
    lv_obj_set_style_bg_color(right, lv_color_hex(0x1A2634), 0);
    lv_obj_set_style_bg_opa(right, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(right, 7, 0);
    lv_obj_set_style_border_width(right, 0, 0);
    lv_obj_remove_flag(right, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(right, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(right, close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *rx = lv_label_create(right);
    lv_label_set_text(rx, ICON_XMARK);
    lv_obj_set_style_text_font(rx, &fa_solid_16, 0);
    lv_obj_set_style_text_color(rx, lv_color_hex(0xCFE3F2), 0);
    lv_obj_center(rx);
}

/* ---------- Wi-Fi overlay ---------- */
static int rssi_to_bars(int8_t rssi)
{
    if (rssi >= -55) return 4;
    if (rssi >= -70) return 3;
    if (rssi >= -80) return 2;
    if (rssi >= -90) return 1;
    return 0;
}

static void wifi_close_cb(lv_event_t *e) { ui_wifi_overlay_close(); }

static void create_wifi_overlay(void)
{
    s_wifi_ovl = make_fullscreen_overlay();
    make_header(s_wifi_ovl, RU_WIFI_TITLE, false, NULL, wifi_close_cb);

    s_wifi_list = lv_obj_create(s_wifi_ovl);
    lv_obj_set_width(s_wifi_list, LV_PCT(100));
    lv_obj_set_height(s_wifi_list, 244); /* 280 - 36 РґР»СЏ РЅР°РІРёРіР°С†РёРё */
    lv_obj_align(s_wifi_list, LV_ALIGN_TOP_MID, 0, 36);
    lv_obj_set_flex_flow(s_wifi_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_wifi_list, 5, 0);
    lv_obj_set_style_pad_column(s_wifi_list, 5, 0);
    lv_obj_set_style_pad_all(s_wifi_list, 0, 0);
    lv_obj_set_style_bg_opa(s_wifi_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_wifi_list, 0, 0);
    lv_obj_remove_flag(s_wifi_list, LV_OBJ_FLAG_SCROLLABLE);

    /* РџР°РЅРµР»СЊ РЅР°РІРёРіР°С†РёРё */
    lv_obj_t *nav = lv_obj_create(s_wifi_ovl);
    lv_obj_remove_style_all(nav);
    lv_obj_set_width(nav, LV_PCT(100));
    lv_obj_set_height(nav, 36);
    lv_obj_align(nav, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_flex_flow(nav, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(nav, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_wifi_btn_prev = lv_button_create(nav);
    lv_obj_set_size(s_wifi_btn_prev, 100, 32);
    lv_obj_set_style_bg_color(s_wifi_btn_prev, lv_color_hex(0x3B82F6), 0);
    lv_obj_set_style_radius(s_wifi_btn_prev, 8, 0);
    lv_obj_set_style_border_width(s_wifi_btn_prev, 0, 0);
    lv_obj_add_event_cb(s_wifi_btn_prev, wifi_prev_page_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *pl = lv_label_create(s_wifi_btn_prev);
    lv_label_set_text(pl, "<");
    lv_obj_set_style_text_font(pl, &montserrat_24, 0);
    lv_obj_set_style_text_color(pl, lv_color_white(), 0);
    lv_obj_center(pl);

    s_wifi_lbl_page = lv_label_create(nav);
    lv_label_set_text(s_wifi_lbl_page, "1/1");
    lv_obj_set_style_text_font(s_wifi_lbl_page, &jetbrains_mono_14, 0);
    lv_obj_set_style_text_color(s_wifi_lbl_page, lv_color_hex(0xCCCCCC), 0);

    s_wifi_btn_next = lv_button_create(nav);
    lv_obj_set_size(s_wifi_btn_next, 100, 32);
    lv_obj_set_style_bg_color(s_wifi_btn_next, lv_color_hex(0x3B82F6), 0);
    lv_obj_set_style_radius(s_wifi_btn_next, 8, 0);
    lv_obj_set_style_border_width(s_wifi_btn_next, 0, 0);
    lv_obj_add_event_cb(s_wifi_btn_next, wifi_next_page_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *nl = lv_label_create(s_wifi_btn_next);
    lv_label_set_text(nl, ">");
    lv_obj_set_style_text_font(nl, &montserrat_24, 0);
    lv_obj_set_style_text_color(nl, lv_color_white(), 0);
    lv_obj_center(nl);
}

/* ---------- Forecast overlay ---------- */
static void forecast_close_cb(lv_event_t *e) { ui_forecast_overlay_close(); }

static void create_forecast_overlay(void)
{
    s_forecast_ovl = make_fullscreen_overlay();
    make_header(s_forecast_ovl, "\xD0\x9F\xD1\x80\xD0\xBE\xD0\xB3\xD0\xBD\xD0\xBE\xD0\xB7",
                false, NULL, forecast_close_cb);

    lv_obj_t *rows = lv_obj_create(s_forecast_ovl);
    lv_obj_set_width(rows, LV_PCT(100));
    lv_obj_set_height(rows, 264);
    lv_obj_align(rows, LV_ALIGN_TOP_MID, 0, 36);
    lv_obj_set_flex_flow(rows, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rows, 6, 0);
    lv_obj_set_style_pad_all(rows, 6, 0);
    lv_obj_set_style_bg_opa(rows, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(rows, 0, 0);
    lv_obj_remove_flag(rows, LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < 5; i++) {
        lv_obj_t *row = lv_obj_create(rows);
        lv_obj_set_size(row, LV_PCT(100), 46);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 8, 0);
        lv_obj_set_style_pad_all(row, 4, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(row, i == 0 ? LV_OPA_20 : LV_OPA_10, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_border_opa(row, LV_OPA_10, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_radius(row, 10, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *dg = lv_obj_create(row);
        lv_obj_set_size(dg, 56, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(dg, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(dg, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(dg, 2, 0);
        lv_obj_set_style_pad_all(dg, 0, 0);
        lv_obj_set_style_bg_opa(dg, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(dg, 0, 0);
        lv_obj_remove_flag(dg, LV_OBJ_FLAG_SCROLLABLE);
        
        s_forecast_rows[i].lbl_day = lv_label_create(dg);
        lv_obj_set_style_text_font(s_forecast_rows[i].lbl_day, &montserrat_16, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].lbl_day, lv_color_white(), 0);
        lv_label_set_text(s_forecast_rows[i].lbl_day, "\xE2\x80\x94");
        
        s_forecast_rows[i].lbl_date = lv_label_create(dg);
        lv_obj_set_style_text_font(s_forecast_rows[i].lbl_date, &montserrat_12, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].lbl_date, lv_color_hex(0xA8C0D8), 0);
        lv_label_set_text(s_forecast_rows[i].lbl_date, "");

        s_forecast_rows[i].lbl_icon = lv_label_create(row);
        lv_obj_set_size(s_forecast_rows[i].lbl_icon, 36, 36);
        lv_obj_set_style_text_font(s_forecast_rows[i].lbl_icon, &fa_solid_28, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].lbl_icon, lv_color_hex(0xFFE066), 0);
        lv_obj_set_style_text_align(s_forecast_rows[i].lbl_icon, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(s_forecast_rows[i].lbl_icon, ICON_CLOUD);

        lv_obj_t *tg = lv_obj_create(row);
        lv_obj_set_flex_grow(tg, 1);
        lv_obj_set_height(tg, LV_PCT(100));
        lv_obj_set_flex_flow(tg, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(tg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(tg, 0, 0);
        lv_obj_set_style_pad_column(tg, 8, 0);
        lv_obj_set_style_bg_opa(tg, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(tg, 0, 0);
        lv_obj_remove_flag(tg, LV_OBJ_FLAG_SCROLLABLE);

        /* РљРѕР»РѕРЅРєР° СЃ РїРѕРґРїРёСЃСЏРјРё РґРЅС‘Рј/РЅРѕС‡СЊСЋ */
        lv_obj_t *tg_labels = lv_obj_create(tg);
        lv_obj_set_size(tg_labels, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(tg_labels, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(tg_labels, 0, 0);
        lv_obj_set_style_pad_row(tg_labels, 0, 0);
        lv_obj_set_style_bg_opa(tg_labels, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(tg_labels, 0, 0);
        lv_obj_remove_flag(tg_labels, LV_OBJ_FLAG_SCROLLABLE);

        s_forecast_rows[i].lbl_temp_day = lv_label_create(tg_labels);
        lv_obj_set_style_text_font(s_forecast_rows[i].lbl_temp_day, &jetbrains_mono_14, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].lbl_temp_day, lv_color_white(), 0);
        lv_label_set_text(s_forecast_rows[i].lbl_temp_day, "\xD0\xB4\xD0\xBD\xD1\x91\xD0\xBC");
        
        s_forecast_rows[i].lbl_temp_night = lv_label_create(tg_labels);
        lv_obj_set_style_text_font(s_forecast_rows[i].lbl_temp_night, &jetbrains_mono_14, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].lbl_temp_night, lv_color_hex(0xCFE3F2), 0);
        lv_label_set_text(s_forecast_rows[i].lbl_temp_night, "\xD0\xBD\xD0\xBE\xD1\x87\xD1\x8C\xD1\x8E");

        /* РћР±СЉРµРґРёРЅРµРЅРЅР°СЏ С‚РµРјРїРµСЂР°С‚СѓСЂР° */
        s_forecast_rows[i].lbl_temp_val = lv_label_create(tg);
        lv_obj_set_style_text_font(s_forecast_rows[i].lbl_temp_val, &jetbrains_mono_18, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].lbl_temp_val, lv_color_white(), 0);
        lv_label_set_text(s_forecast_rows[i].lbl_temp_val, "+16/+9");

        /* РџСЂР°РІР°СЏ РіСЂСѓРїРїР° */
        lv_obj_t *rg = lv_obj_create(row);
        lv_obj_set_size(rg, 170, LV_PCT(100));
        lv_obj_set_flex_flow(rg, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(rg, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(rg, 0, 0);
        lv_obj_set_style_pad_column(rg, 16, 0);
        lv_obj_set_style_bg_opa(rg, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(rg, 0, 0);
        lv_obj_remove_flag(rg, LV_OBJ_FLAG_SCROLLABLE);

        /* РћСЃР°РґРєРё */
        lv_obj_t *pg = lv_obj_create(rg);
        lv_obj_set_size(pg, LV_SIZE_CONTENT, LV_PCT(100));
        lv_obj_set_flex_flow(pg, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(pg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(pg, 0, 0); lv_obj_set_style_pad_column(pg, 2, 0);
        lv_obj_set_style_bg_opa(pg, LV_OPA_TRANSP, 0); lv_obj_set_style_border_width(pg, 0, 0);
        s_forecast_rows[i].icon_precip = lv_label_create(pg);
        lv_obj_set_style_text_font(s_forecast_rows[i].icon_precip, &fa_solid_16, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].icon_precip, lv_color_hex(0xA5D8FF), 0);
        lv_label_set_text(s_forecast_rows[i].icon_precip, ICON_CLOUD_RAIN);
        s_forecast_rows[i].lbl_precip = lv_label_create(pg);
        lv_obj_set_style_text_font(s_forecast_rows[i].lbl_precip, &jetbrains_mono_18, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].lbl_precip, lv_color_hex(0xA5D8FF), 0);

        /* Р’Р»Р°Р¶РЅРѕСЃС‚СЊ */
        lv_obj_t *hg = lv_obj_create(rg);
        lv_obj_set_size(hg, LV_SIZE_CONTENT, LV_PCT(100));
        lv_obj_set_flex_flow(hg, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(hg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(hg, 0, 0); lv_obj_set_style_pad_column(hg, 2, 0);
        lv_obj_set_style_bg_opa(hg, LV_OPA_TRANSP, 0); lv_obj_set_style_border_width(hg, 0, 0);
        s_forecast_rows[i].icon_humidity = lv_label_create(hg);
        lv_obj_set_style_text_font(s_forecast_rows[i].icon_humidity, &fa_solid_16, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].icon_humidity, lv_color_hex(0x7EE7FF), 0);
        lv_label_set_text(s_forecast_rows[i].icon_humidity, ICON_DROPLET);
        s_forecast_rows[i].lbl_humidity = lv_label_create(hg);
        lv_obj_set_style_text_font(s_forecast_rows[i].lbl_humidity, &jetbrains_mono_18, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].lbl_humidity, lv_color_hex(0x7EE7FF), 0);

        /* Р’РµС‚РµСЂ */
        lv_obj_t *wg = lv_obj_create(rg);
        lv_obj_set_size(wg, LV_SIZE_CONTENT, LV_PCT(100));
        lv_obj_set_flex_flow(wg, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(wg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(wg, 0, 0); lv_obj_set_style_pad_column(wg, 2, 0);
        lv_obj_set_style_bg_opa(wg, LV_OPA_TRANSP, 0); lv_obj_set_style_border_width(wg, 0, 0);
        s_forecast_rows[i].icon_wind = lv_label_create(wg);
        lv_obj_set_style_text_font(s_forecast_rows[i].icon_wind, &fa_solid_16, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].icon_wind, lv_color_hex(0xCFE3F2), 0);
        lv_label_set_text(s_forecast_rows[i].icon_wind, ICON_WIND);
        s_forecast_rows[i].lbl_wind = lv_label_create(wg);
        lv_obj_set_style_text_font(s_forecast_rows[i].lbl_wind, &jetbrains_mono_18, 0);
        lv_obj_set_style_text_color(s_forecast_rows[i].lbl_wind, lv_color_hex(0xCFE3F2), 0);
    }
}

typedef struct {
    uint32_t gen;
    int got;
    forecast_day_t days[5];
} forecast_async_t;

static void forecast_populate_cb(void *arg)
{
    forecast_async_t *pl = (forecast_async_t *)arg;
    if (!pl) return;
    if (pl->gen == s_forecast_gen && s_forecast_ovl) {
        for (int i = 0; i < 5; i++) {
            forecast_row_t *r = &s_forecast_rows[i];
            if (i < pl->got) {
                forecast_day_t *d = &pl->days[i];
                char buf[40];
                if (r->lbl_day)  lv_label_set_text(r->lbl_day, d->dow);
                if (r->lbl_date) lv_label_set_text(r->lbl_date, d->date);
                if (r->lbl_icon) lv_label_set_text(r->lbl_icon, ui_weather_icon_from_owm(d->icon_code));

                if (r->lbl_temp_day)   lv_label_set_text(r->lbl_temp_day, "\xD0\xB4\xD0\xBD\xD1\x91\xD0\xBC");
                if (r->lbl_temp_night) lv_label_set_text(r->lbl_temp_night, "\xD0\xBD\xD0\xBE\xD1\x87\xD1\x8C\xD1\x8E");
                if (r->lbl_temp_val) {
                    snprintf(buf, sizeof(buf), "%+d/%+d", (int)d->tmax, (int)d->tmin);
                    lv_label_set_text(r->lbl_temp_val, buf);
                }

                if (r->lbl_precip) {
                    snprintf(buf, sizeof(buf), "%u%%", (unsigned)d->precip);
                    lv_label_set_text(r->lbl_precip, buf);
                    
                    if (d->precip == 0) {
                        lv_label_set_text(r->icon_precip, ICON_CLOUD);
                        lv_obj_set_style_text_color(r->icon_precip, lv_color_hex(0x808080), 0);
                        lv_obj_set_style_text_color(r->lbl_precip, lv_color_hex(0x808080), 0);
                    } else if (d->precip <= 50) {
                        /* Р›РµРіРєРёР№ РґРѕР¶РґСЊ (1-50%): РѕР±С‹С‡РЅР°СЏ С‚СѓС‡Р°, РЅРѕ РіРѕР»СѓР±Р°СЏ (С‚.Рє. РёРєРѕРЅРєРё СЃ 1 РєР°РїР»РµР№ РЅРµС‚ РІ Free-РІРµСЂСЃРёРё) */
                        lv_label_set_text(r->icon_precip, ICON_CLOUD);
                        lv_obj_set_style_text_color(r->icon_precip, lv_color_hex(0xA5D8FF), 0);
                        lv_obj_set_style_text_color(r->lbl_precip, lv_color_hex(0xA5D8FF), 0);
                    } else if (d->precip <= 75) {
                        lv_label_set_text(r->icon_precip, ICON_CLOUD_RAIN);
                        lv_obj_set_style_text_color(r->icon_precip, lv_color_hex(0x7FD4FF), 0);
                        lv_obj_set_style_text_color(r->lbl_precip, lv_color_hex(0x7FD4FF), 0);
                    } else {
                        lv_label_set_text(r->icon_precip, ICON_CLOUD_HEAVY_RAIN);
                        lv_obj_set_style_text_color(r->icon_precip, lv_color_hex(0x3B82F6), 0);
                        lv_obj_set_style_text_color(r->lbl_precip, lv_color_hex(0x3B82F6), 0);
                    }
                }
                
                if (r->lbl_humidity) {
                    snprintf(buf, sizeof(buf), "%u%%", (unsigned)d->humidity);
                    lv_label_set_text(r->lbl_humidity, buf);
                }
                if (r->lbl_wind) {
                    snprintf(buf, sizeof(buf), "%u", (unsigned)d->wind_ms);
                    lv_label_set_text(r->lbl_wind, buf);
                }
            } else {
                if (r->lbl_day)  lv_label_set_text(r->lbl_day, "\xE2\x80\x94");
                if (r->lbl_date) lv_label_set_text(r->lbl_date, "");
                if (r->lbl_icon) lv_label_set_text(r->lbl_icon, "");
                if (r->lbl_temp_day)   lv_label_set_text(r->lbl_temp_day, "");
                if (r->lbl_temp_night) lv_label_set_text(r->lbl_temp_night, "");
                if (r->lbl_temp_val)   lv_label_set_text(r->lbl_temp_val, "\xD0\xBD\xD0\xB5\xD1\x82 \xD0\xB4\xD0\xB0\xD0\xBD\xD0\xBD\xD1\x8B\xD1\x85");
                if (r->lbl_precip)     lv_label_set_text(r->lbl_precip, "");
                if (r->lbl_humidity)   lv_label_set_text(r->lbl_humidity, "");
                if (r->lbl_wind)       lv_label_set_text(r->lbl_wind, "");
            }
        }
    }
    free(pl);
}

static void forecast_fetch_task(void *arg)
{
    uint32_t gen = (uint32_t)(intptr_t)arg;
    forecast_async_t *pl = calloc(1, sizeof(*pl));
    if (!pl) { vTaskDelete(NULL); return; }
    pl->gen = gen;
    if (s_owm_key[0]) {
        esp_err_t err = owm_client_fetch_forecast(s_owm_key, s_lat, s_lon, "ru",
                                                   pl->days, 5, &pl->got);
        if (err != ESP_OK) pl->got = 0;
    }
    if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
        lv_async_call(forecast_populate_cb, pl);
        xSemaphoreGive(s_lvgl_mutex);
    } else {
        free(pl);
    }
    vTaskDelete(NULL);
}

void ui_forecast_overlay_open(void)
{
    if (!s_forecast_ovl) return;
    if (!lv_obj_has_flag(s_forecast_ovl, LV_OBJ_FLAG_HIDDEN)) return;
    lv_obj_clear_flag(s_forecast_ovl, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 5; i++) {
        forecast_row_t *r = &s_forecast_rows[i];
        if (r->lbl_day)  lv_label_set_text(r->lbl_day, "\xE2\x80\xA6");
        if (r->lbl_date) lv_label_set_text(r->lbl_date, "");
        if (r->lbl_icon) lv_label_set_text(r->lbl_icon, ICON_CLOUD);
        if (r->lbl_temp_day)   lv_label_set_text(r->lbl_temp_day, "\xD0\xB7\xD0\xB0\xD0\xB3\xD1\x80\xD1\x83\xD0\xB7\xD0\xBA\xD0\xB0\xE2\x80\xA6");
        if (r->lbl_temp_night) lv_label_set_text(r->lbl_temp_night, "");
        if (r->lbl_precip)     lv_label_set_text(r->lbl_precip, "");
    }
    uint32_t gen = ++s_forecast_gen;
    xTaskCreate(forecast_fetch_task, "fc_fetch", 8192, (void*)(intptr_t)gen, 5, NULL);
}

void ui_forecast_overlay_close(void)
{
    if (!s_forecast_ovl) return;
    s_forecast_gen++;
    lv_obj_add_flag(s_forecast_ovl, LV_OBJ_FLAG_HIDDEN);
}

void ui_set_coords(double lat, double lon, const char *owm_api_key)
{
    s_lat = lat; s_lon = lon;
    if (owm_api_key) {
        strncpy(s_owm_key, owm_api_key, sizeof(s_owm_key) - 1);
        s_owm_key[sizeof(s_owm_key) - 1] = 0;
    }
}

static void create_signal_bars(lv_obj_t *parent, int bars, bool connected)
{
    static const int h[4] = { 4, 8, 11, 14 };
    lv_obj_t *sig = lv_obj_create(parent);
    lv_obj_set_size(sig, 22, 16);
    lv_obj_set_style_bg_opa(sig, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sig, 0, 0);
    lv_obj_set_style_pad_all(sig, 0, 0);
    lv_obj_remove_flag(sig, LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = lv_obj_create(sig);
        lv_obj_set_size(b, 3, h[i]);
        lv_color_t col = (i < bars)
            ? (connected ? lv_color_hex(0x4ADE80) : lv_color_hex(0x7FD4FF))
            : lv_color_hex(0x2A2E3A);
        lv_obj_set_style_bg_color(b, col, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_radius(b, 1, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(b, i * 5, 14 - h[i]);
    }
}

static void create_net_item(lv_obj_t *parent, const wifi_scan_result_t *ap, bool connected, int global_idx)
{
    int bars = rssi_to_bars(ap->rssi);

    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, LV_PCT(100), 40);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(row, 4, 0);
    lv_obj_set_style_pad_row(row, 10, 0);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_set_style_bg_color(row, connected ? lv_color_hex(0x14301F)
                                             : lv_color_hex(0x0F1E2E), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(row, connected ? lv_color_hex(0x2C6B41)
                                                 : lv_color_hex(0x1E3048), 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_radius(row, 8, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, net_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)global_idx);

    create_signal_bars(row, bars, connected);

    lv_obj_t *meta = lv_obj_create(row);
    lv_obj_set_flex_grow(meta, 1);
    lv_obj_set_height(meta, LV_PCT(100));
    lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_opa(meta, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(meta, 0, 0);
    lv_obj_set_style_pad_all(meta, 0, 0);
    lv_obj_set_style_pad_row(meta, 1, 0);
    lv_obj_remove_flag(meta, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *sr = lv_obj_create(meta);
    lv_obj_set_size(sr, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(sr, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_bg_opa(sr, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sr, 0, 0);
    lv_obj_set_style_pad_all(sr, 0, 0);
    lv_obj_set_style_pad_column(sr, 6, 0);
    lv_obj_remove_flag(sr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ssid = lv_label_create(sr);
    lv_label_set_text(ssid, ap->ssid);
    lv_obj_set_style_text_font(ssid, &montserrat_14, 0);
    lv_obj_set_style_text_color(ssid, lv_color_hex(0xFFFFFF), 0);

    if (ap->secure) {
        lv_obj_t *lk = lv_label_create(sr);
        lv_label_set_text(lk, ICON_LOCK);
        lv_obj_set_style_text_font(lk, &fa_solid_16, 0);
        lv_obj_set_style_text_color(lk, lv_color_hex(0x8B93A7), 0);
    }

    lv_obj_t *sub = lv_label_create(meta);
    lv_label_set_text(sub, connected ? RU_CONNECTED : RU_CONNECT_HINT);
    lv_obj_set_style_text_font(sub, &montserrat_12, 0);
    lv_obj_set_style_text_color(sub, connected ? lv_color_hex(0x4ADE80)
                                               : lv_color_hex(0x707A8F), 0);

    lv_obj_t *act = lv_label_create(row);
    lv_label_set_text(act, connected ? ICON_CHECK : ICON_CHEVRON_R);
    lv_obj_set_style_text_font(act, &fa_solid_16, 0);
    lv_obj_set_style_text_color(act, connected ? lv_color_hex(0x4ADE80)
                                               : lv_color_hex(0x666E80), 0);
}

static void wifi_refresh_list(void)
{
    lv_obj_clean(s_wifi_list);

    s_wifi_total_pages = (s_wifi_results_n + WIFI_ROWS_PER_PAGE - 1) / WIFI_ROWS_PER_PAGE;
    if (s_wifi_total_pages < 1) s_wifi_total_pages = 1;
    if (s_wifi_page >= s_wifi_total_pages) s_wifi_page = s_wifi_total_pages - 1;

    if (s_wifi_lbl_page) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%d/%d", s_wifi_page + 1, s_wifi_total_pages);
        lv_label_set_text(s_wifi_lbl_page, buf);
    }
    if (s_wifi_btn_prev) {
        bool on = (s_wifi_page > 0);
        lv_obj_set_style_opa(s_wifi_btn_prev, on ? LV_OPA_COVER : LV_OPA_30, 0);
        if (on) lv_obj_remove_state(s_wifi_btn_prev, LV_STATE_DISABLED);
        else    lv_obj_add_state(s_wifi_btn_prev, LV_STATE_DISABLED);
    }
    if (s_wifi_btn_next) {
        bool on = (s_wifi_page < s_wifi_total_pages - 1);
        lv_obj_set_style_opa(s_wifi_btn_next, on ? LV_OPA_COVER : LV_OPA_30, 0);
        if (on) lv_obj_remove_state(s_wifi_btn_next, LV_STATE_DISABLED);
        else    lv_obj_add_state(s_wifi_btn_next, LV_STATE_DISABLED);
    }

    if (s_wifi_results_n == 0) {
        lv_obj_t *e = lv_label_create(s_wifi_list);
        lv_label_set_text(e, RU_NO_NETS);
        lv_obj_set_style_text_font(e, &montserrat_14, 0);
        lv_obj_set_style_text_color(e, lv_color_hex(0xAAAAAA), 0);
        lv_obj_center(e);
        return;
    }

    int start = s_wifi_page * WIFI_ROWS_PER_PAGE;
    int end = start + WIFI_ROWS_PER_PAGE;
    if (end > s_wifi_results_n) end = s_wifi_results_n;

    for (int i = start; i < end; i++) {
        bool is_conn = (s_wifi_conn_ssid[0] && strcmp(s_wifi_results[i].ssid, s_wifi_conn_ssid) == 0);
        create_net_item(s_wifi_list, &s_wifi_results[i], is_conn, i);
    }
}

static void wifi_scan_apply(void *arg)
{
    scan_payload_t *pl = (scan_payload_t *)arg;
    if (pl->gen == s_scan_gen) {
        s_wifi_results_n = pl->count;
        if (s_wifi_results_n > WIFI_MAX_SCAN) s_wifi_results_n = WIFI_MAX_SCAN;
        memcpy(s_wifi_results, pl->results, s_wifi_results_n * sizeof(wifi_scan_result_t));
        
        const char *conn = wifi_manager_get_connected_ssid();
        if (conn) {
            strncpy(s_wifi_conn_ssid, conn, 32);
            s_wifi_conn_ssid[32] = 0;
        } else {
            s_wifi_conn_ssid[0] = 0;
        }
        
        s_wifi_page = 0;
        wifi_refresh_list();
    }
    free(pl);
}

static void wifi_scan_task(void *arg)
{
    uint32_t gen = (uint32_t)(intptr_t)arg;
    scan_payload_t *pl = (scan_payload_t *)malloc(sizeof(scan_payload_t));
    if (!pl) { vTaskDelete(NULL); return; }
    pl->gen = gen;
    pl->count = 0;
    esp_err_t err = wifi_manager_scan(pl->results, WIFI_MAX_SCAN, &pl->count);
    if (err != ESP_OK) pl->count = 0;

    if (xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
        lv_async_call(wifi_scan_apply, pl);
        xSemaphoreGive(s_lvgl_mutex);
    } else {
        free(pl);
    }
    vTaskDelete(NULL);
}

void ui_wifi_overlay_open(void)
{
    if (s_wifi_ovl && !lv_obj_has_flag(s_wifi_ovl, LV_OBJ_FLAG_HIDDEN)) return; /* already visible, skip */
    if (!s_wifi_ovl) return;
    lv_obj_clear_flag(s_wifi_ovl, LV_OBJ_FLAG_HIDDEN);

    s_wifi_page = 0;
    lv_obj_clean(s_wifi_list);
    lv_obj_t *scan = lv_label_create(s_wifi_list);
    lv_label_set_text(scan, RU_SCANNING);
    lv_obj_set_style_text_font(scan, &montserrat_14, 0);
    lv_obj_set_style_text_color(scan, lv_color_hex(0x808080), 0);
    lv_obj_center(scan);

    uint32_t gen = ++s_scan_gen;
    xTaskCreate(wifi_scan_task, "wifi_scan", 6144, (void *)(intptr_t)gen, 5, NULL);
}

void ui_wifi_overlay_close(void)
{
    if (!s_wifi_ovl) return;
    s_scan_gen++;
    lv_obj_add_flag(s_wifi_ovl, LV_OBJ_FLAG_HIDDEN);
}

static void wifi_btn_open_cb(lv_event_t *e) { ui_wifi_overlay_open(); }
static void forecast_btn_cb(lv_event_t *e) { ui_forecast_overlay_open(); }

/* ---------- Confirm overlay ---------- */
static void confirm_cancel_cb(lv_event_t *e)
{
    lv_obj_add_flag(s_confirm_ovl, LV_OBJ_FLAG_HIDDEN);
}
static void reopen_wifi_timer_cb(lv_timer_t *t)
{
    ui_wifi_overlay_close();
    ui_wifi_overlay_open();
    lv_timer_del(t);
}

static void confirm_delete_cb(lv_event_t *e)
{
    if (s_confirm_ssid[0]) {
        wifi_manager_forget();
        s_confirm_ssid[0] = 0;
    }
    lv_obj_add_flag(s_confirm_ovl, LV_OBJ_FLAG_HIDDEN);
    
    /* Р–РґРµРј 600 РјСЃ, РїРѕРєР° forget_worker Р·Р°РІРµСЂС€РёС‚ СЂР°Р±РѕС‚Сѓ СЃ РґСЂР°Р№РІРµСЂРѕРј Wi-Fi, 
       Р·Р°С‚РµРј РїРµСЂРµРѕС‚РєСЂС‹РІР°РµРј РѕРєРЅРѕ Рё Р·Р°РїСѓСЃРєР°РµРј СЃРєР°РЅРёСЂРѕРІР°РЅРёРµ */
    lv_timer_create(reopen_wifi_timer_cb, 600, NULL);
}

static void create_confirm_overlay(void)
{
    s_confirm_ovl = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_confirm_ovl, LV_PCT(100), LV_PCT(100));
    lv_obj_add_flag(s_confirm_ovl, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_pos(s_confirm_ovl, 0, 0);
    lv_obj_set_style_bg_color(s_confirm_ovl, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_confirm_ovl, LV_OPA_70, 0);
    lv_obj_set_style_border_width(s_confirm_ovl, 0, 0);
    lv_obj_add_flag(s_confirm_ovl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_confirm_ovl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_confirm_ovl, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *box = lv_obj_create(s_confirm_ovl);
    lv_obj_set_size(box, 320, 150);
    lv_obj_center(box);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(box, 14, 0);
    lv_obj_set_style_pad_row(box, 8, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x101F30), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(0x1F2F45), 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_radius(box, 14, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    s_confirm_title = lv_label_create(box);
    lv_label_set_text(s_confirm_title, RU_DISCONNECT_Q);
    lv_obj_set_style_text_font(s_confirm_title, &montserrat_16, 0);
    lv_obj_set_style_text_color(s_confirm_title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_align(s_confirm_title, LV_ALIGN_TOP_MID);

    s_confirm_text = lv_label_create(box);
    lv_label_set_text(s_confirm_text, "");
    lv_label_set_long_mode(s_confirm_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_confirm_text, LV_PCT(100));
    lv_obj_set_style_text_font(s_confirm_text, &montserrat_14, 0);
    lv_obj_set_style_text_color(s_confirm_text, lv_color_hex(0xB8C2D0), 0);
    lv_obj_set_style_text_align(s_confirm_text, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *actions = lv_obj_create(box);
    lv_obj_set_size(actions, LV_PCT(100), 38);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(actions, 8, 0);
    lv_obj_set_style_pad_all(actions, 0, 0);
    lv_obj_set_style_bg_opa(actions, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(actions, 0, 0);
    lv_obj_remove_flag(actions, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *b1 = lv_obj_create(actions);
    lv_obj_set_height(b1, LV_PCT(100));
    lv_obj_set_flex_grow(b1, 1);
    lv_obj_set_style_bg_color(b1, lv_color_hex(0x1E2A3A), 0);
    lv_obj_set_style_bg_opa(b1, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b1, 10, 0);
    lv_obj_set_style_border_width(b1, 0, 0);
    lv_obj_add_flag(b1, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b1, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b1, confirm_cancel_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l1 = lv_label_create(b1);
    lv_label_set_text(l1, RU_CANCEL);
    lv_obj_set_style_text_font(l1, &montserrat_14, 0);
    lv_obj_set_style_text_color(l1, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(l1);

    lv_obj_t *b2 = lv_obj_create(actions);
    lv_obj_set_height(b2, LV_PCT(100));
    lv_obj_set_flex_grow(b2, 1);
    lv_obj_set_style_bg_color(b2, lv_color_hex(0xB91C1C), 0);
    lv_obj_set_style_bg_opa(b2, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b2, 10, 0);
    lv_obj_set_style_border_width(b2, 0, 0);
    lv_obj_add_flag(b2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b2, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b2, confirm_delete_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l2 = lv_label_create(b2);
    lv_label_set_text(l2, RU_DELETE);
    lv_obj_set_style_text_font(l2, &montserrat_14, 0);
    lv_obj_set_style_text_color(l2, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(l2);
}

/* ---------- Password overlay ---------- */

static void pass_cursor_tm_cb(lv_timer_t *t)
{
    if (!s_pass_cursor) return;
    if (lv_obj_has_flag(s_pass_cursor, LV_OBJ_FLAG_HIDDEN))
        lv_obj_remove_flag(s_pass_cursor, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(s_pass_cursor, LV_OBJ_FLAG_HIDDEN);
}

static void pass_close_internal(void)
{
    if (!s_pass_ovl) return;
    lv_obj_add_flag(s_pass_ovl, LV_OBJ_FLAG_HIDDEN);
    if (s_pass_cur_tm) { lv_timer_delete(s_pass_cur_tm); s_pass_cur_tm = NULL; }
    s_pass_buf[0] = 0; s_pass_len = 0; s_pass_caps = false;
    s_pass_target_ssid[0] = 0;
}

static void pass_back_cb(lv_event_t *e)      { pass_close_internal(); }
static void pass_close_btn_cb(lv_event_t *e) { pass_close_internal(); }

static void pass_update_key_labels(void)
{
    for (int i = 0; i < s_keys_n; i++) {
        char ch = s_keys[i].ch;
        if (!ch) continue;
        char buf[2] = { s_pass_caps ? (char)(ch - 32) : ch, 0 };
        lv_label_set_text(s_keys[i].lbl, buf);
    }
    for (int k = 0; k < 2; k++) if (s_pass_shift[k]) {
        lv_obj_set_style_bg_color(s_pass_shift[k],
            s_pass_caps ? lv_color_hex(0x3B5978) : lv_color_hex(0x1E2A3A), 0);
    }
}

static void key_letter_cb(lv_event_t *e)
{
    char ch = (char)(intptr_t)lv_event_get_user_data(e);
    if (s_pass_caps) ch -= 32;
    if (s_pass_len < 63) { s_pass_buf[s_pass_len++] = ch; s_pass_buf[s_pass_len] = 0; }
    pass_update_field();
}
static void key_digit_cb(lv_event_t *e)
{
    char ch = (char)(intptr_t)lv_event_get_user_data(e);
    if (s_pass_len < 63) { s_pass_buf[s_pass_len++] = ch; s_pass_buf[s_pass_len] = 0; }
    pass_update_field();
}
static void key_shift_cb(lv_event_t *e)  { s_pass_caps = !s_pass_caps; pass_update_key_labels(); }
static void key_bksp_cb(lv_event_t *e)   { if (s_pass_len > 0) { s_pass_buf[--s_pass_len] = 0; pass_update_field(); } }
static void key_clear_cb(lv_event_t *e)  { s_pass_len = 0; s_pass_buf[0] = 0; pass_update_field(); }
static void key_space_cb(lv_event_t *e)  { if (s_pass_len < 63) { s_pass_buf[s_pass_len++] = ' '; s_pass_buf[s_pass_len] = 0; } pass_update_field(); }
static void key_hyphen_cb(lv_event_t *e) { if (s_pass_len < 63) { s_pass_buf[s_pass_len++] = '-'; s_pass_buf[s_pass_len] = 0; } pass_update_field(); }
static void key_dot_cb(lv_event_t *e)    { if (s_pass_len < 63) { s_pass_buf[s_pass_len++] = '.'; s_pass_buf[s_pass_len] = 0; } pass_update_field(); }
static void key_ok_cb(lv_event_t *e)
{
    /* РЎРєСЂС‹РІР°РµРј РѕРєРЅРѕ РІРІРѕРґР° РїР°СЂРѕР»СЏ, С‡С‚РѕР±С‹ РїРѕРєР°Р·Р°С‚СЊ СЃРїРёСЃРѕРє СЃРµС‚РµР№ */
    if (s_pass_ovl) lv_obj_add_flag(s_pass_ovl, LV_OBJ_FLAG_HIDDEN);
    
    /* РћС‚РїСЂР°РІР»СЏРµРј РїР°СЂРѕР»СЊ РІ Wi-Fi РјРµРЅРµРґР¶РµСЂ */
    wifi_manager_connect(s_pass_target_ssid, s_pass_buf);
}

static lv_obj_t *make_key(lv_obj_t *row, const char *txt, int grow,
                          lv_color_t bg, lv_event_cb_t cb, void *user,
                          lv_obj_t **out_lbl)
{
    lv_obj_t *b = lv_obj_create(row);
    lv_obj_set_height(b, LV_PCT(100));
    lv_obj_set_style_flex_grow(b, grow, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &montserrat_14, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(l);
    if (out_lbl) *out_lbl = l;
    return b;
}

static lv_obj_t *make_row(lv_obj_t *parent)
{
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_flex_grow(r, 1);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r, 4, 0);
    lv_obj_set_style_pad_all(r, 0, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    return r;
}

static void create_pass_overlay(void)
{
    s_pass_ovl = make_fullscreen_overlay();
    lv_obj_set_flex_flow(s_pass_ovl, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(s_pass_ovl, 10, 0);

    make_header(s_pass_ovl, "\xD0\x92\xD0\xB2\xD0\xB5\xD0\xB4\xD0\xB8\xD1\x82\xD0\xB5 \xD0\xBF\xD0\xB0\xD1\x80\xD0\xBE\xD0\xBB\xD1\x8C", false, pass_back_cb, pass_close_btn_cb);

    lv_obj_t *ssid_row = lv_obj_create(s_pass_ovl);
    lv_obj_set_size(ssid_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ssid_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ssid_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(ssid_row, 4, 0);
    lv_obj_set_style_bg_opa(ssid_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ssid_row, 0, 0);
    lv_obj_remove_flag(ssid_row, LV_OBJ_FLAG_SCROLLABLE);

    s_pass_ssid_lbl = lv_label_create(ssid_row);
    lv_obj_set_style_text_font(s_pass_ssid_lbl, &montserrat_14, 0);
    lv_obj_set_style_text_color(s_pass_ssid_lbl, lv_color_white(), 0);
    lv_label_set_text(s_pass_ssid_lbl, "Network");

    lv_obj_t *lock = lv_label_create(ssid_row);
    lv_obj_set_style_text_font(lock, &fa_solid_16, 0);
    lv_obj_set_style_text_color(lock, lv_color_hex(0x808080), 0);
    lv_obj_set_style_pad_left(lock, 6, 0);
    lv_label_set_text(lock, ICON_LOCK);

    lv_obj_t *field = lv_obj_create(s_pass_ovl);
    lv_obj_set_size(field, LV_PCT(100), 40);
    lv_obj_set_flex_flow(field, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(field, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(field, 14, 0);
    lv_obj_set_style_bg_color(field, lv_color_hex(0x7FD4FF), 0);
    lv_obj_set_style_bg_opa(field, LV_OPA_10, 0);
    lv_obj_set_style_border_color(field, lv_color_hex(0x7FD4FF), 0);
    lv_obj_set_style_border_opa(field, LV_OPA_20, 0);
    lv_obj_set_style_border_width(field, 1, 0);
    lv_obj_set_style_radius(field, 10, 0);
    lv_obj_remove_flag(field, LV_OBJ_FLAG_SCROLLABLE);

    s_pass_field_lbl = lv_label_create(field);
    lv_obj_set_style_text_font(s_pass_field_lbl, &montserrat_16, 0);
    lv_obj_set_style_text_color(s_pass_field_lbl, lv_color_white(), 0);
    lv_label_set_text(s_pass_field_lbl, "");

    s_pass_error_lbl = lv_label_create(s_pass_ovl);
    /* Р Р°Р·РґРµР»СЏРµРј С‚РµРєСЃС‚ РЅР° РґРІРµ СЃС‚СЂРѕРєРё СЃ РїРѕРјРѕС‰СЊСЋ \n */
    lv_label_set_text(s_pass_error_lbl, "\xD0\x9D\xD0\xB5\xD0\xB2\xD0\xB5\xD1\x80\xD0\xBD\xD1\x8B\xD0\xB9\n\xD0\xBF\xD0\xB0\xD1\x80\xD0\xBE\xD0\xBB\xD1\x8C");
    lv_obj_set_style_text_font(s_pass_error_lbl, &montserrat_14, 0);
    lv_obj_set_style_text_color(s_pass_error_lbl, lv_color_hex(0xEF4444), 0);
    lv_obj_add_flag(s_pass_error_lbl, LV_OBJ_FLAG_FLOATING);
    lv_obj_align(s_pass_error_lbl, LV_ALIGN_TOP_LEFT, 14, 14);
    lv_obj_clear_flag(s_pass_error_lbl, LV_OBJ_FLAG_CLICKABLE); /* РќРµ РїРµСЂРµРєСЂС‹РІР°РµС‚ РєРЅРѕРїРєРё */
    lv_obj_add_flag(s_pass_error_lbl, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *kb = lv_obj_create(s_pass_ovl);
    lv_obj_set_width(kb, LV_PCT(100));
    lv_obj_set_flex_grow(kb, 1);
    lv_obj_set_flex_flow(kb, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(kb, 0, 0);
    lv_obj_set_style_pad_row(kb, 4, 0);
    lv_obj_set_style_bg_opa(kb, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(kb, 0, 0);
    lv_obj_remove_flag(kb, LV_OBJ_FLAG_SCROLLABLE);

    lv_color_t key_bg = lv_color_hex(0x1A2634);
    lv_color_t act_bg = lv_color_hex(0x2E4A68);
    s_keys_n = 0;

    lv_obj_t *r = make_row(kb);
    const char *row1 = "1234567890";
    for (int i = 0; row1[i]; i++) {
        char s[2] = { row1[i], 0 };
        make_key(r, s, 10, key_bg, key_digit_cb, (void *)(intptr_t)row1[i], &s_keys[s_keys_n].lbl);
        s_keys[s_keys_n].ch = row1[i];
        s_keys_n++;
    }

    r = make_row(kb);
    const char *row2 = "qwertyuiop";
    for (int i = 0; row2[i]; i++) {
        char s[2] = { row2[i], 0 };
        make_key(r, s, 10, key_bg, key_letter_cb, (void *)(intptr_t)row2[i], &s_keys[s_keys_n].lbl);
        s_keys[s_keys_n].ch = row2[i];
        s_keys_n++;
    }

    r = make_row(kb);
    s_pass_shift[0] = make_key(r, "SHIFT", 15, key_bg, key_shift_cb, NULL, NULL);
    const char *row3 = "asdfghjkl";
    for (int i = 0; row3[i]; i++) {
        char s[2] = { row3[i], 0 };
        make_key(r, s, 7, key_bg, key_letter_cb, (void *)(intptr_t)row3[i], &s_keys[s_keys_n].lbl);
        s_keys[s_keys_n].ch = row3[i];
        s_keys_n++;
    }
    make_key(r, "BKSP", 15, key_bg, key_bksp_cb, NULL, NULL);

    r = make_row(kb);
    make_key(r, "CLR", 15, key_bg, key_clear_cb, NULL, NULL);
    const char *row4 = "zxcvbnm";
    for (int i = 0; row4[i]; i++) {
        char s[2] = { row4[i], 0 };
        make_key(r, s, 10, key_bg, key_letter_cb, (void *)(intptr_t)row4[i], &s_keys[s_keys_n].lbl);
        s_keys[s_keys_n].ch = row4[i];
        s_keys_n++;
    }
    s_pass_shift[1] = make_key(r, "SHIFT", 15, key_bg, key_shift_cb, NULL, NULL);

    r = make_row(kb);
    make_key(r, RU_CONNECT_BTN, 25, act_bg, key_ok_cb, NULL, NULL);
    make_key(r, RU_SPACE_BTN, 50, key_bg, key_space_cb, NULL, NULL);
    make_key(r, "-", 15, key_bg, key_hyphen_cb, NULL, NULL);
    make_key(r, ".", 15, key_bg, key_dot_cb, NULL, NULL);
}

/* ---------- public ---------- */
void ui_overlays_init(void)
{
    if (s_wifi_ovl) return;
    create_wifi_overlay();
    create_pass_overlay();
    create_confirm_overlay();
    create_forecast_overlay();

    if (s_lbl_wifi_icon) {
        lv_obj_add_flag(s_lbl_wifi_icon, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_pad_all(s_lbl_wifi_icon, 4, 0);
        lv_obj_add_event_cb(s_lbl_wifi_icon, wifi_btn_open_cb, LV_EVENT_CLICKED, NULL);
    }
    if (s_lbl_wifi_signal) {
        lv_obj_add_flag(s_lbl_wifi_signal, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_pad_all(s_lbl_wifi_signal, 4, 0);
        lv_obj_add_event_cb(s_lbl_wifi_signal, wifi_btn_open_cb, LV_EVENT_CLICKED, NULL);
    }
}

static void show_confirm_forget(const char *ssid)
{
    strncpy(s_confirm_ssid, ssid, 32); s_confirm_ssid[32] = 0;
    lv_label_set_text(s_confirm_title, RU_DISCONNECT_Q);
    static char buf[128];
    snprintf(buf, sizeof(buf), RU_NET_WILL_DIS, ssid);
    lv_label_set_text(s_confirm_text, buf);
    lv_obj_clear_flag(s_confirm_ovl, LV_OBJ_FLAG_HIDDEN);
}

static void show_password_for(const char *ssid)
{
    strncpy(s_pass_target_ssid, ssid, 32); s_pass_target_ssid[32] = 0;
    lv_label_set_text(s_pass_ssid_lbl, ssid);
    s_pass_len = 0; s_pass_buf[0] = 0; s_pass_caps = false;
    if (s_pass_error_lbl) lv_obj_add_flag(s_pass_error_lbl, LV_OBJ_FLAG_HIDDEN);
    pass_update_field();
    pass_update_key_labels();
    lv_obj_clear_flag(s_pass_ovl, LV_OBJ_FLAG_HIDDEN);
    if (s_pass_cur_tm) lv_timer_delete(s_pass_cur_tm);
    s_pass_cur_tm = lv_timer_create(pass_cursor_tm_cb, 500, NULL);
}

static void net_clicked_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= s_wifi_results_n) return;
    
    wifi_scan_result_t *ap = &s_wifi_results[idx];
    bool connected = (s_wifi_conn_ssid[0] && strcmp(ap->ssid, s_wifi_conn_ssid) == 0);
    
    if (connected) {
        show_confirm_forget(ap->ssid);
    } else if (!ap->secure) {
        wifi_manager_connect(ap->ssid, "");
        ui_wifi_overlay_close();
    } else {
        show_password_for(ap->ssid);
    }
}

