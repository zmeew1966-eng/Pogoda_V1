#include "ui_radio.h"
#include "station_store.h"
#include "audio_player.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "ui_fonts.h"
#include "ui_icons.h"

static const char *TAG = "RADIO";

/* PATCH_SMOOTH_SLIDER_RADIO: smooth slider state + timer */
static void s_vol_apply(int32_t v);
static void s_vol_apply(int32_t v) {
    audio_player_set_volume(v);
}
static int32_t s_vol_target = 0;
static int32_t s_vol_current = 0;
static lv_timer_t *s_vol_timer = NULL;

static void s_vol_smooth_tick(lv_timer_t *tmr) {
    int32_t diff = s_vol_target - s_vol_current;
    if (diff == 0) {
        lv_timer_pause(tmr);
        return;
    }
    /* Коэффициент сглаживания: 0.18 — плавно, но отзывчиво */
    int32_t step = (int32_t)(diff * 0.18f);
    if (step == 0) step = (diff > 0) ? 1 : -1;
    s_vol_current += step;
    s_vol_apply(s_vol_current);
}

static void s_vol_start_smooth(int32_t val) {
    s_vol_target = val;
    if (!s_vol_timer) {
        s_vol_timer = lv_timer_create(s_vol_smooth_tick, 16, NULL);
        lv_timer_pause(s_vol_timer);
    }
    lv_timer_resume(s_vol_timer);
}

static void s_vol_stop_smooth(int32_t final_val) {
    if (s_vol_timer) lv_timer_pause(s_vol_timer);
    s_vol_current = final_val;
    s_vol_target = final_val;
    s_vol_apply(final_val);
}


#define RADIO_ROWS_PER_PAGE   5

/* ============================================================
 * State
 * ============================================================ */
static bool       s_initialized  = false;

static lv_obj_t  *s_root         = NULL;
static lv_obj_t  *s_head         = NULL;
static lv_obj_t  *s_lbl_title    = NULL;

/* Stations view */
static lv_obj_t  *s_view_stations = NULL;
static lv_obj_t  *s_list_container = NULL;
static lv_obj_t  *s_lbl_page      = NULL;
static lv_obj_t  *s_btn_prev      = NULL;
static lv_obj_t  *s_btn_next      = NULL;
static int        s_current_page  = 0;
static int        s_total_pages   = 1;
static int        s_total_stations = 0;

/* Player view */
static lv_obj_t  *s_view_player   = NULL;
static lv_obj_t  *s_player_name   = NULL;
static lv_obj_t  *s_player_sub    = NULL;
static lv_obj_t  *s_lbl_pp        = NULL;
static lv_obj_t  *s_vol_slider    = NULL;
static lv_obj_t  *s_lbl_vol_val   = NULL;
static int        s_current_index = -1;
static bool       s_playing       = false;

/* NVS async worker state */
static bool s_store_ready   = false;
static bool s_store_pending = false;

/* Toast */
static lv_obj_t  *s_toast         = NULL;
static lv_timer_t *s_toast_tmr    = NULL;

/* ============================================================
 * Forward decls
 * ============================================================ */
static void refresh_station_list(void);
static void schedule_store_init(void);

/* ============================================================
 * Toast
 * ============================================================ */
static void toast_hide_cb(lv_timer_t *t)
{
    (void)t;
    if (s_toast) { lv_obj_delete(s_toast); s_toast = NULL; }
    s_toast_tmr = NULL;
}

static void radio_toast(const char *msg)
{
    if (!s_toast) {
        s_toast = lv_label_create(lv_layer_top());
        lv_obj_set_style_bg_color(s_toast, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(s_toast, 220, 0);
        lv_obj_set_style_pad_all(s_toast, 8, 0);
        lv_obj_set_style_radius(s_toast, 8, 0);
        lv_obj_set_style_text_font(s_toast, &montserrat_14, 0);
        lv_obj_set_style_text_color(s_toast, lv_color_white(), 0);
        lv_obj_add_flag(s_toast, LV_OBJ_FLAG_FLOATING);
        lv_obj_add_flag(s_toast, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -18);
    }
    lv_label_set_text(s_toast, msg);
    lv_obj_move_foreground(s_toast);
    if (s_toast_tmr) lv_timer_delete(s_toast_tmr);
    s_toast_tmr = lv_timer_create(toast_hide_cb, 2200, NULL);
}

/* ============================================================
 * Player sub-label helpers + audio-player event bridge
 * (registered in ui_radio_init; called from audio-task context,
 *  so everything is marshalled to LVGL thread via lv_async_call).
 * ============================================================ */
static void set_player_sub_codec(void)
{
    if (!s_player_sub) return;
    audio_player_codec_t c = audio_player_get_codec();
    const char *cs = (c == AUDIO_CODEC_AAC) ? "AAC"
                    : (c == AUDIO_CODEC_MP3) ? "MP3" : "?";
    char buf[32];
    snprintf(buf, sizeof(buf), "%s | LIVE", cs);
    lv_label_set_text(s_player_sub, buf);
    lv_obj_set_style_text_color(s_player_sub, lv_color_hex(0xA78BFA), 0);
}

static void set_player_sub_error(const char *reason)
{
    if (!s_player_sub) return;
    lv_label_set_text(s_player_sub, "Error");
    lv_obj_set_style_text_color(s_player_sub, lv_color_hex(0xEF4444), 0);
    if (reason && reason[0]) radio_toast(reason);
}

typedef struct {
    audio_player_event_t evt;
    char *reason;
} radio_evt_t;

static void radio_evt_async(void *arg)
{
    radio_evt_t *e = (radio_evt_t *)arg;
    if (!e) return;
    switch (e->evt) {
    case AUDIO_PLAYER_EVT_PLAYING:
        s_playing = true;
        if (s_lbl_pp) lv_label_set_text(s_lbl_pp, "||");
        set_player_sub_codec();
        break;
    case AUDIO_PLAYER_EVT_STOPPED:
        /* user-initiated; UI already updated by caller */
        break;
    case AUDIO_PLAYER_EVT_ERROR:
        s_playing = false;
        if (s_lbl_pp) lv_label_set_text(s_lbl_pp, ">");
        set_player_sub_error(e->reason);
        refresh_station_list();
        ESP_LOGW(TAG, "Audio error: %s", e->reason ? e->reason : "?");
        break;
    }
    free(e->reason);
    free(e);
}

static void audio_event_cb(audio_player_event_t evt, const char *reason)
{
    radio_evt_t *e = (radio_evt_t *)calloc(1, sizeof(*e));
    if (!e) return;
    e->evt = evt;
    e->reason = reason ? strdup(reason) : NULL;
    if (lv_async_call(radio_evt_async, e) != LV_RESULT_OK) {
        free(e->reason);
        free(e);
    }
}

/* ============================================================
 * NVS async init (must run in a task with DRAM stack — LVGL
 * handler task stack is in PSRAM, calling nvs_* from there
 * triggers assert in spi_flash_disable_interrupts_caches).
 * Only INIT is needed here; add/remove/update go through the
 * web server, which runs in its own task (internal stack).
 * ============================================================ */
static void store_init_done_cb(void *arg)
{
    (void)arg;
    s_store_ready = true;
    s_store_pending = false;
    refresh_station_list();
    ESP_LOGI(TAG, "NVS init done, %d stations", station_store_get_count());
}

static void store_init_task(void *arg)
{
    (void)arg;
    station_store_init();
    lv_async_call(store_init_done_cb, NULL);
    vTaskDelete(NULL);
}

static void schedule_store_init(void)
{
    if (s_store_ready || s_store_pending) return;
    s_store_pending = true;
    BaseType_t ok = xTaskCreate(store_init_task, "store_init", 6144, NULL, 5, NULL);
    if (ok != pdPASS) {
        s_store_pending = false;
        ESP_LOGE(TAG, "store_init_task create failed");
    }
}

/* ============================================================
 * Stations list
 * ============================================================ */
static void populate_stations_page(void)
{
    if (!s_list_container) return;
    lv_obj_clean(s_list_container);

    if (s_total_stations == 0) {
        lv_obj_t *empty = lv_label_create(s_list_container);
        lv_label_set_text(empty, s_store_ready
            ? "\xD0\xA1\xD0\xBF\xD0\xB8\xD1\x81\xD0\xBE\xD0\xBA \xD0\xBF\xD1\x83\xD1\x81\xD1\x82. \xD0\x94\xD0\xBE\xD0\xB1\xD0\xB0\xD0\xB2\xD1\x8C\xD1\x82\xD0\xB5 \xD1\x87\xD0\xB5\xD1\x80\xD0\xB5\xD0\xB7 web."
            : "\xD0\x97\xD0\xB0\xD0\xB3\xD1\x80\xD1\x83\xD0\xB7\xD0\xBA\xD0\xB0...");
        lv_obj_set_style_text_font(empty, &montserrat_14, 0);
        lv_obj_set_style_text_color(empty, lv_color_hex(0x888888), 0);
        lv_obj_center(empty);
        return;
    }

    int start = s_current_page * RADIO_ROWS_PER_PAGE;
    int end   = start + RADIO_ROWS_PER_PAGE;
    if (end > s_total_stations) end = s_total_stations;

    for (int i = start; i < end; i++) {
        bool is_playing = (i == s_current_index) && s_playing;

        lv_obj_t *row = lv_obj_create(s_list_container);
        lv_obj_set_size(row, LV_PCT(100), 38);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(is_playing ? 0x1e2a4a : 0x2a2a2a), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_pad_all(row, 6, 0);
        lv_obj_set_style_pad_left(row, 10, 0);
        lv_obj_set_style_pad_right(row, 10, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 6, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_user_data(row, (void *)(intptr_t)i);

        if (is_playing) {
            lv_obj_t *strip = lv_obj_create(row);
            lv_obj_set_size(strip, 3, 24);
            lv_obj_set_style_bg_color(strip, lv_color_hex(0x3B82F6), 0);
            lv_obj_set_style_bg_opa(strip, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(strip, 0, 0);
            lv_obj_set_style_radius(strip, 1, 0);
            lv_obj_remove_flag(strip, LV_OBJ_FLAG_SCROLLABLE);
        }

        lv_obj_t *lbl = lv_label_create(row);
        const char *nm = station_store_get_name(i);
        lv_label_set_text(lbl, (nm && nm[0]) ? nm : "?");
        lv_obj_set_style_text_font(lbl, &montserrat_14, 0);
        lv_obj_set_style_text_color(lbl, lv_color_white(), 0);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_flex_grow(lbl, 1);

        lv_obj_t *badge = lv_label_create(row);
        const char *surl = station_store_get_url(i);
        audio_player_codec_t bcodec = audio_player_url_codec(surl ? surl : "");
        const char *bcs = (bcodec == AUDIO_CODEC_AAC) ? "AAC" : "MP3";
        char bbuf[24];
        if (is_playing) snprintf(bbuf, sizeof(bbuf), "%s | ON AIR", bcs);
        else            snprintf(bbuf, sizeof(bbuf), "%s", bcs);
        lv_label_set_text(badge, bbuf);
        lv_obj_set_style_text_font(badge, &jetbrains_mono_14, 0);
        lv_obj_set_style_text_color(badge, lv_color_hex(is_playing ? 0x60a5fa : 0x93c5fd), 0);
        lv_obj_set_style_text_opa(badge, is_playing ? LV_OPA_COVER : LV_OPA_70, 0);
    }
}

static void update_page_controls(void)
{
    if (s_lbl_page) {
        char buf[32];
        int total = s_total_pages > 0 ? s_total_pages : 1;
        snprintf(buf, sizeof(buf), "%d/%d", s_current_page + 1, total);
        lv_label_set_text(s_lbl_page, buf);
    }
    if (s_btn_prev) {
        bool on = (s_current_page > 0);
        lv_obj_set_style_opa(s_btn_prev, on ? LV_OPA_COVER : LV_OPA_30, 0);
        if (on) lv_obj_remove_state(s_btn_prev, LV_STATE_DISABLED);
        else    lv_obj_add_state(s_btn_prev, LV_STATE_DISABLED);
    }
    if (s_btn_next) {
        bool on = (s_current_page < s_total_pages - 1);
        lv_obj_set_style_opa(s_btn_next, on ? LV_OPA_COVER : LV_OPA_30, 0);
        if (on) lv_obj_remove_state(s_btn_next, LV_STATE_DISABLED);
        else    lv_obj_add_state(s_btn_next, LV_STATE_DISABLED);
    }
}

/* Attach click handlers after populate (user_data must be set per row) */
static void attach_row_handlers(void);

static void refresh_station_list(void)
{
    s_total_stations = station_store_get_count();
    s_total_pages = (s_total_stations + RADIO_ROWS_PER_PAGE - 1) / RADIO_ROWS_PER_PAGE;
    if (s_total_pages < 1) s_total_pages = 1;
    if (s_current_page >= s_total_pages) s_current_page = s_total_pages - 1;
    if (s_current_page < 0) s_current_page = 0;

    /* If current index points past end (e.g. playing station was removed via web),
       drop it. We can't know if a station BEFORE the current one was removed
       (index shifted), so play will keep going until STOP/tap. */
    if (s_current_index >= s_total_stations) {
        s_current_index = -1;
        s_playing = false;
    }

    populate_stations_page();
    update_page_controls();
    attach_row_handlers();
}

static void station_click_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= station_store_get_count()) return;

    const char *url = station_store_get_url(idx);
    const char *nm  = station_store_get_name(idx);
    if (!url || !url[0]) {
        radio_toast("URL \xD0\xBF\xD1\x83\xD1\x81\xD1\x82");
        return;
    }
    ESP_LOGI(TAG, "PLAY idx=%d name=%s url=%s", idx, nm ? nm : "?", url);

    s_current_index = idx;
    esp_err_t perr = audio_player_play(url);

    if (s_player_name) lv_label_set_text(s_player_name, (nm && nm[0]) ? nm : "?");
    if (perr == ESP_OK) {
        s_playing = true;
        if (s_lbl_pp) lv_label_set_text(s_lbl_pp, "||");
        set_player_sub_codec();
    } else {
        s_playing = false;
        if (s_lbl_pp) lv_label_set_text(s_lbl_pp, ">");
        set_player_sub_error("Play failed");
    }

    lv_obj_add_flag(s_view_stations, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_view_player, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_lbl_title, "\xD0\xA1\xD0\xB5\xD0\xB9\xD1\x87\xD0\xB0\xD1\x81 \xD0\xB8\xD0\xB3\xD1\x80\xD0\xB0\xD0\xB5\xD1\x82");
}

static void attach_row_handlers(void)
{
    int start = s_current_page * RADIO_ROWS_PER_PAGE;
    int end   = start + RADIO_ROWS_PER_PAGE;
    if (end > s_total_stations) end = s_total_stations;

    uint32_t n = lv_obj_get_child_count(s_list_container);
    int idx = start;
    for (uint32_t k = 0; k < n && idx < end; k++) {
        lv_obj_t *row = lv_obj_get_child(s_list_container, k);
        if (!row) continue;
        lv_obj_add_event_cb(row, station_click_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
        idx++;
    }
}

static void prev_page_cb(lv_event_t *e)
{
    (void)e;
    if (s_current_page > 0) {
        s_current_page--;
        refresh_station_list();
    }
}

static void next_page_cb(lv_event_t *e)
{
    (void)e;
    if (s_current_page < s_total_pages - 1) {
        s_current_page++;
        refresh_station_list();
    }
}

/* ============================================================
 * Player
 * ============================================================ */
static void update_player_ui(void)
{
    if (s_lbl_pp) lv_label_set_text(s_lbl_pp, s_playing ? "||" : ">");
}

static void toggle_play_pause(void)
{
    if (s_current_index < 0) return;
    if (s_playing) {
        audio_player_stop();
        s_playing = false;
    } else {
        const char *url = station_store_get_url(s_current_index);
        if (!url || !url[0]) return;
        esp_err_t perr = audio_player_play(url);
        if (perr != ESP_OK) {
            s_playing = false;
            set_player_sub_error("Play failed");
        } else {
            s_playing = true;
            set_player_sub_codec();
        }
    }
    update_player_ui();
    refresh_station_list();
}

static void play_pause_cb(lv_event_t *e) { (void)e; toggle_play_pause(); }

static void stop_cb(lv_event_t *e)
{
    (void)e;
    audio_player_stop();
    s_playing = false;
    s_current_index = -1;
    if (s_lbl_pp) lv_label_set_text(s_lbl_pp, ">");
    lv_obj_add_flag(s_view_player, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_view_stations, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_lbl_title, "\xD0\xA0\xD0\xB0\xD0\xB4\xD0\xB8\xD0\xBE");
    refresh_station_list();
}

/* PATCH_VOL_MAP_80: слайдер 0..100 -> реальная громкость 0..80 */
static int32_t vol_map(int32_t slider_val) { return (slider_val * 80) / 100; }
static int32_t vol_unmap(int32_t real_vol) { return (real_vol * 100) / 80; }

static void vol_slider_cb(lv_event_t *e)

{
    lv_obj_t *sl = lv_event_get_target(e);
    int val = lv_slider_get_value(sl);
    if (s_lbl_vol_val) {
        char buf[8]; snprintf(buf, sizeof(buf), "%d%%", val);
        lv_label_set_text(s_lbl_vol_val, buf);
    }
s_vol_start_smooth(vol_map((int32_t)val));
}

static void vol_slider_release_cb(lv_event_t *e)
{
(void)e;
s_vol_stop_smooth(vol_map((int32_t)lv_slider_get_value(s_vol_slider)));
audio_player_save_volume();
}

/* ============================================================
 * Header back
 * ============================================================ */
static void header_back_cb(lv_event_t *e)
{
    (void)e;
    if (s_view_player && !lv_obj_has_flag(s_view_player, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(s_view_player, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_view_stations, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_lbl_title, "\xD0\xA0\xD0\xB0\xD0\xB4\xD0\xB8\xD0\xBE");
        refresh_station_list();
        return;
    }
    ui_radio_hide();
}

/* ============================================================
 * init
 * ============================================================ */
void ui_radio_init(void)
{
    if (s_initialized) return;
    s_initialized = true;

    audio_player_set_event_cb(audio_event_cb);

    /* NVS init deferred to ui_radio_show() via schedule_store_init() */

    /* Root */
    s_root = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_root, lv_color_hex(0x1a0e2e), 0);
    lv_obj_set_style_bg_grad_color(s_root, lv_color_hex(0x0d0619), 0);
    lv_obj_set_style_bg_grad_dir(s_root, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_root, 0, 0);
    lv_obj_set_style_border_width(s_root, 0, 0);
    lv_obj_set_style_pad_all(s_root, 10, 0);
    lv_obj_set_style_pad_row(s_root, 6, 0);
    lv_obj_set_layout(s_root, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(s_root, LV_FLEX_FLOW_COLUMN);

    /* Header (back + title) */
    s_head = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_head);
    lv_obj_set_width(s_head, LV_PCT(100));
    lv_obj_set_height(s_head, 32);
    lv_obj_set_layout(s_head, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(s_head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(s_head, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *btn_back = lv_button_create(s_head);
    lv_obj_set_size(btn_back, 28, 28);
    lv_obj_set_style_bg_opa(btn_back, LV_OPA_20, 0);
    lv_obj_set_style_radius(btn_back, 8, 0);
    lv_obj_set_style_border_width(btn_back, 0, 0);
    lv_obj_add_event_cb(btn_back, header_back_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *b_lbl = lv_label_create(btn_back);
    lv_label_set_text(b_lbl, ICON_ARROW_L);
    lv_obj_set_style_text_font(b_lbl, &fa_solid_16, 0);
    lv_obj_set_style_text_color(b_lbl, lv_color_white(), 0);
    lv_obj_center(b_lbl);

    s_lbl_title = lv_label_create(s_head);
    lv_label_set_text(s_lbl_title, "\xD0\xA0\xD0\xB0\xD0\xB4\xD0\xB8\xD0\xBE");
    lv_obj_set_style_text_font(s_lbl_title, &montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_title, lv_color_white(), 0);
    lv_obj_set_flex_grow(s_lbl_title, 1);
    lv_obj_set_style_text_align(s_lbl_title, LV_TEXT_ALIGN_CENTER, 0);

    /* Spacer to balance the back button */
    lv_obj_t *spacer = lv_obj_create(s_head);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_size(spacer, 28, 28);
    lv_obj_remove_flag(spacer, LV_OBJ_FLAG_SCROLLABLE);

    /* ---- Stations view ---- */
    s_view_stations = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_view_stations);
    lv_obj_set_width(s_view_stations, LV_PCT(100));
    lv_obj_set_flex_grow(s_view_stations, 1);
    lv_obj_set_layout(s_view_stations, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(s_view_stations, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_view_stations, 4, 0);

    s_list_container = lv_obj_create(s_view_stations);
    lv_obj_remove_style_all(s_list_container);
    lv_obj_set_style_bg_opa(s_list_container, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_list_container, lv_color_hex(0x0d1117), 0);
    lv_obj_set_width(s_list_container, LV_PCT(100));
    lv_obj_set_height(s_list_container, 5 * 38 + 4 * 4 + 2 * 2);
    lv_obj_set_style_pad_all(s_list_container, 2, 0);
    lv_obj_set_style_pad_row(s_list_container, 4, 0);
    lv_obj_set_style_radius(s_list_container, 8, 0);
    lv_obj_remove_flag(s_list_container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_list_container, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_layout(s_list_container, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(s_list_container, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *nav = lv_obj_create(s_view_stations);
    lv_obj_remove_style_all(nav);
    lv_obj_set_width(nav, LV_PCT(100));
    lv_obj_set_height(nav, 36);
    lv_obj_set_layout(nav, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(nav, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(nav, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(nav, LV_OBJ_FLAG_SCROLLABLE);

    s_btn_prev = lv_button_create(nav);
    lv_obj_set_size(s_btn_prev, 100, 32);
    lv_obj_set_style_bg_color(s_btn_prev, lv_color_hex(0x3B82F6), 0);
    lv_obj_set_style_radius(s_btn_prev, 8, 0);
    lv_obj_set_style_border_width(s_btn_prev, 0, 0);
    lv_obj_add_event_cb(s_btn_prev, prev_page_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *pl = lv_label_create(s_btn_prev);
    lv_label_set_text(pl, "<");
    lv_obj_set_style_text_font(pl, &montserrat_24, 0);
    lv_obj_set_style_text_color(pl, lv_color_white(), 0);
    lv_obj_center(pl);

    s_lbl_page = lv_label_create(nav);
    lv_label_set_text(s_lbl_page, "1/1");
    lv_obj_set_style_text_font(s_lbl_page, &jetbrains_mono_14, 0);
    lv_obj_set_style_text_color(s_lbl_page, lv_color_hex(0xCCCCCC), 0);

    s_btn_next = lv_button_create(nav);
    lv_obj_set_size(s_btn_next, 100, 32);
    lv_obj_set_style_bg_color(s_btn_next, lv_color_hex(0x3B82F6), 0);
    lv_obj_set_style_radius(s_btn_next, 8, 0);
    lv_obj_set_style_border_width(s_btn_next, 0, 0);
    lv_obj_add_event_cb(s_btn_next, next_page_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *nl = lv_label_create(s_btn_next);
    lv_label_set_text(nl, ">");
    lv_obj_set_style_text_font(nl, &montserrat_24, 0);
    lv_obj_set_style_text_color(nl, lv_color_white(), 0);
    lv_obj_center(nl);

    /* ---- Player view ---- */
    s_view_player = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_view_player);
    lv_obj_set_width(s_view_player, LV_PCT(100));
    lv_obj_set_flex_grow(s_view_player, 1);
    lv_obj_set_layout(s_view_player, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(s_view_player, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_view_player, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(s_view_player, LV_OBJ_FLAG_HIDDEN);

    s_player_name = lv_label_create(s_view_player);
    lv_label_set_text(s_player_name, "Station");
    lv_obj_set_style_text_font(s_player_name, &montserrat_24, 0);
    lv_obj_set_style_text_color(s_player_name, lv_color_white(), 0);
    lv_obj_set_style_text_align(s_player_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_player_name, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_player_name, LV_PCT(95));

    s_player_sub = lv_label_create(s_view_player);
    lv_label_set_text(s_player_sub, "Live Stream");
    lv_obj_set_style_text_font(s_player_sub, &jetbrains_mono_14, 0);
    lv_obj_set_style_text_color(s_player_sub, lv_color_hex(0xA78BFA), 0);

    /* Horizontal row: Play/Pause + Stop (both circular, side by side) */
    lv_obj_t *pp_stop_row = lv_obj_create(s_view_player);
    lv_obj_remove_style_all(pp_stop_row);
    lv_obj_set_size(pp_stop_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_layout(pp_stop_row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(pp_stop_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pp_stop_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(pp_stop_row, 16, 0);
    lv_obj_remove_flag(pp_stop_row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *btn_pp = lv_button_create(pp_stop_row);
    lv_obj_set_size(btn_pp, 52, 52);
    lv_obj_set_style_radius(btn_pp, 8, 0);
    lv_obj_set_style_bg_color(btn_pp, lv_color_hex(0x3B82F6), 0);
    lv_obj_set_style_border_width(btn_pp, 0, 0);
    lv_obj_add_event_cb(btn_pp, play_pause_cb, LV_EVENT_CLICKED, NULL);
    s_lbl_pp = lv_label_create(btn_pp);
    lv_label_set_text(s_lbl_pp, "||");
    lv_obj_set_style_text_font(s_lbl_pp, &montserrat_32, 0);
    lv_obj_set_style_text_color(s_lbl_pp, lv_color_white(), 0);
    lv_obj_center(s_lbl_pp);

    /* Circular STOP button with white square inside */
    lv_obj_t *btn_stop = lv_button_create(pp_stop_row);
    lv_obj_set_size(btn_stop, 52, 52);
    lv_obj_set_style_radius(btn_stop, 8, 0);
    lv_obj_set_style_bg_color(btn_stop, lv_color_hex(0xDC2626), 0);
    lv_obj_set_style_bg_color(btn_stop, lv_color_hex(0x991B1B), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(btn_stop, 0, 0);
    lv_obj_set_style_shadow_width(btn_stop, 0, 0);
    lv_obj_add_event_cb(btn_stop, stop_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *stop_sq = lv_obj_create(btn_stop);
    lv_obj_remove_style_all(stop_sq);
    lv_obj_set_size(stop_sq, 16, 16);
    lv_obj_set_style_bg_color(stop_sq, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(stop_sq, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(stop_sq, 2, 0);
    lv_obj_center(stop_sq);
    lv_obj_add_flag(stop_sq, LV_OBJ_FLAG_IGNORE_LAYOUT);

    lv_obj_t *vol_row = lv_obj_create(s_view_player);
    lv_obj_remove_style_all(vol_row);
    lv_obj_set_size(vol_row, LV_PCT(85), 26);
    lv_obj_set_layout(vol_row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(vol_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vol_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(vol_row, 8, 0);
    lv_obj_remove_flag(vol_row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *vol_icon = lv_label_create(vol_row);
    lv_label_set_text(vol_icon, ICON_VOLUME_MAX);
    lv_obj_set_style_text_font(vol_icon, &fa_solid_16, 0);
    lv_obj_set_style_text_color(vol_icon, lv_color_hex(0xC4B5FD), 0);

    s_vol_slider = lv_slider_create(vol_row);
    lv_obj_set_flex_grow(s_vol_slider, 1);
    lv_slider_set_range(s_vol_slider, 0, 100);
    int saved_vol = audio_player_get_volume();
    if (saved_vol < 0)   saved_vol = 0;
if (saved_vol > 80)  saved_vol = 80;
audio_player_set_volume(saved_vol);  /* PATCH_VOL_MAP_80: кап реальной громкости */
int slider_pos = vol_unmap(saved_vol);   /* PATCH_VOL_MAP_80: 0..100 для отображения */
if (slider_pos > 100) slider_pos = 100;
lv_slider_set_value(s_vol_slider, slider_pos, LV_ANIM_OFF);
    s_vol_current = saved_vol;
    s_vol_target = saved_vol;
    lv_obj_set_style_bg_color(s_vol_slider, lv_color_hex(0x7C3AED), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_vol_slider, lv_color_white(), LV_PART_KNOB);
    lv_obj_add_event_cb(s_vol_slider, vol_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_vol_slider, vol_slider_release_cb, LV_EVENT_RELEASED, NULL);

    s_lbl_vol_val = lv_label_create(vol_row);
    lv_obj_set_style_text_font(s_lbl_vol_val, &jetbrains_mono_14, 0);
    lv_obj_set_style_text_color(s_lbl_vol_val, lv_color_hex(0xCCCCCC), 0);
    char vbuf[8]; snprintf(vbuf, sizeof(vbuf), "%d%%", slider_pos);
    lv_label_set_text(s_lbl_vol_val, vbuf);

    /* STOP button moved into pp_stop_row above (circular with white square) */
}

/* ============================================================
 * show / hide
 * ============================================================ */
void ui_radio_show(void)
{
    if (!s_initialized) ui_radio_init();

    schedule_store_init();
    if (s_store_ready) refresh_station_list();

    if (s_view_player)   lv_obj_add_flag(s_view_player, LV_OBJ_FLAG_HIDDEN);
    if (s_view_stations) lv_obj_remove_flag(s_view_stations, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_lbl_title, "\xD0\xA0\xD0\xB0\xD0\xB4\xD0\xB8\xD0\xBE");

    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_radio_hide(void)
{
    if (!s_initialized || !s_root) return;
    audio_player_stop();
    s_playing = false;
    s_current_index = -1;
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

/* Вызывается из web_server через lv_async_call() при add/remove/update.
   Перерисовывает список станций. Если текущая играющая станция была
   удалена — плеер остановится только при STOP или новом тапе; логика
   MVP, не мешает функциональности. */
void ui_radio_refresh_list(void)
{
    if (!s_initialized) return;
    refresh_station_list();
}