#include "ui_alerts.h"
#include "alert_client.h"
#include "ui_icons.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

extern const lv_font_t montserrat_12;
extern const lv_font_t montserrat_14;
extern const lv_font_t montserrat_16;
extern const lv_font_t montserrat_20;

extern lv_obj_t *s_alert_icon;
extern lv_timer_t *s_alert_blink_timer;

static lv_obj_t *s_root;
static lv_obj_t *s_title_lbl;
static lv_obj_t *s_list;
static lv_obj_t *s_page_lbl;
static lv_obj_t *s_btn_prev;
static lv_obj_t *s_btn_next;
static lv_obj_t *s_empty_lbl;

static alert_t s_cache[ALERT_MAX_ACTIVE];
static int s_cache_n = 0;
static int s_page = 0;


static void mark_read_cb(lv_event_t *e) {
    (void)e;
    alert_client_mark_all_read();
    ui_alerts_hide();
}

static void prev_cb(lv_event_t *e) {
    if (s_page > 0) { s_page--; ui_alerts_show(); }
}
static void next_cb(lv_event_t *e) {
    if (s_page < s_cache_n - 1) { s_page++; ui_alerts_show(); }
}

static void create_card(lv_obj_t *parent, const alert_t *a) {
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1A2A3A), 0);
    lv_obj_set_style_radius(card, 10, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(card, LV_OPA_20, 0);
    lv_obj_set_style_pad_all(card, 12, 0);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    uint32_t col = a->severity >= 3 ? 0xEF4444 : (a->severity == 2 ? 0xFB923C : 0xFACC15);
    
    lv_obj_t *strip = lv_obj_create(card);
    lv_obj_set_size(strip, 4, LV_PCT(100));
    lv_obj_set_style_bg_color(strip, lv_color_hex(col), 0);
    lv_obj_set_style_border_width(strip, 0, 0);
    lv_obj_align(strip, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *content = lv_obj_create(card);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_left(content, 12, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *head = lv_obj_create(content);
    lv_obj_remove_style_all(head);
    lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *ev = lv_label_create(head);
    lv_label_set_text(ev, a->event);
    lv_obj_set_style_text_font(ev, &montserrat_20, 0);
    lv_obj_set_style_text_color(ev, lv_color_hex(col), 0);

    lv_obj_t *time_lbl = lv_label_create(head);
    struct tm tm;
    localtime_r(&a->expires, &tm);
    char buf[32];
    snprintf(buf, sizeof(buf), "до %02d.%02d %02d:%02d", tm.tm_mday, tm.tm_mon+1, tm.tm_hour, tm.tm_min);
    lv_label_set_text(time_lbl, buf);
    lv_obj_set_style_text_font(time_lbl, &montserrat_12, 0);
    lv_obj_set_style_text_color(time_lbl, lv_color_hex(0xAAAAAA), 0);

    lv_obj_t *area = lv_label_create(content);
    lv_label_set_text(area, a->area);
    lv_obj_set_style_text_font(area, &montserrat_14, 0);
    lv_obj_set_style_text_color(area, lv_color_hex(0xCCCCCC), 0);
    lv_obj_set_style_pad_bottom(area, 8, 0);

    lv_obj_t *desc = lv_label_create(content);
    lv_label_set_text(desc, a->description);
    lv_obj_set_style_text_font(desc, &montserrat_14, 0);
    lv_obj_set_style_text_color(desc, lv_color_white(), 0);
    lv_obj_set_width(desc, LV_PCT(100));
    lv_label_set_long_mode(desc, LV_LABEL_LONG_WRAP);
}

void ui_alerts_init(void) {
    s_root = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_root, LV_PCT(100), LV_PCT(100));
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(s_root, lv_color_hex(0x0b1f1a), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_root, 10, 0);
    lv_obj_set_flex_flow(s_root, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);

    /* List area */
    s_list = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_size(s_list, LV_PCT(100), 200);
    lv_obj_set_flex_grow(s_list, 1);

    /* ВАЖНО: child of s_root (не s_list), иначе lv_obj_clean(s_list)
     * удалит s_empty_lbl и следующий add_flag уронит устройство. */
    s_empty_lbl = lv_label_create(s_root);
    lv_label_set_text(s_empty_lbl, "Активных предупреждений нет");
    lv_obj_set_style_text_color(s_empty_lbl, lv_color_hex(0xAAAAAA), 0);
    lv_obj_add_flag(s_empty_lbl, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_align(s_empty_lbl, LV_ALIGN_CENTER, 0, 0);

    /* Nav */
    lv_obj_t *nav = lv_obj_create(s_root);
    lv_obj_remove_style_all(nav);
    lv_obj_set_size(nav, LV_PCT(100), 34);
    lv_obj_set_flex_flow(nav, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(nav, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_btn_prev = lv_button_create(nav);
    lv_obj_set_size(s_btn_prev, 100, 30);
    lv_obj_set_style_bg_color(s_btn_prev, lv_color_hex(0x3B82F6), 0);
    lv_obj_add_event_cb(s_btn_prev, prev_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *pl = lv_label_create(s_btn_prev);
    lv_label_set_text(pl, "<");
    lv_obj_center(pl);

    s_page_lbl = lv_label_create(nav);
    lv_label_set_text(s_page_lbl, "1/1");

    s_btn_next = lv_button_create(nav);
    lv_obj_set_size(s_btn_next, 100, 30);
    lv_obj_set_style_bg_color(s_btn_next, lv_color_hex(0x3B82F6), 0);
    lv_obj_add_event_cb(s_btn_next, next_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *nl = lv_label_create(s_btn_next);
    lv_label_set_text(nl, ">");
    lv_obj_center(nl);

    /* OK Button */
    lv_obj_t *ok = lv_button_create(s_root);
    lv_obj_set_size(ok, LV_PCT(100), 40);
    lv_obj_set_style_bg_color(ok, lv_color_hex(0x22C55E), 0);
    lv_obj_set_style_radius(ok, 8, 0);
    lv_obj_add_event_cb(ok, mark_read_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *okl = lv_label_create(ok);
    lv_label_set_text(okl, "Понятно, спасибо");
    lv_obj_set_style_text_font(okl, &montserrat_16, 0);
    lv_obj_center(okl);
}

void ui_alerts_show(void) {
    if (!s_root || !lv_obj_is_valid(s_root)) return;
    s_cache_n = alert_client_get_snapshot(s_cache, ALERT_MAX_ACTIVE);
    
    if (s_cache_n == 0) {
        lv_obj_add_flag(s_list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_empty_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_page_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_btn_prev, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_btn_next, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (s_page >= s_cache_n) s_page = s_cache_n - 1;
        if (s_page < 0) s_page = 0;
        
        lv_obj_clean(s_list);
        lv_obj_remove_flag(s_list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_empty_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_page_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_btn_prev, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_btn_next, LV_OBJ_FLAG_HIDDEN);
        
        create_card(s_list, &s_cache[s_page]);
        
        char buf[16];
        snprintf(buf, sizeof(buf), "%d/%d", s_page + 1, s_cache_n);
        lv_label_set_text(s_page_lbl, buf);

        lv_obj_set_style_opa(s_btn_prev, s_page > 0 ? LV_OPA_COVER : LV_OPA_30, 0);
        lv_obj_set_style_opa(s_btn_next, s_page < s_cache_n - 1 ? LV_OPA_COVER : LV_OPA_30, 0);
    }
    
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_alerts_hide(void) {
    if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

void ui_update_alert_icon(void) {
    if (!s_alert_icon) return;

    int n = alert_client_get_snapshot(s_cache, 1);
    if (n == 0) {
        lv_obj_add_flag(s_alert_icon, LV_OBJ_FLAG_HIDDEN);
        if (s_alert_blink_timer) lv_timer_pause(s_alert_blink_timer);
        lv_obj_set_style_opa(s_alert_icon, LV_OPA_COVER, 0);
        return;
    }

    uint8_t sev = alert_client_max_severity();
    uint32_t col = sev >= 3 ? 0xEF4444 : (sev == 2 ? 0xFB923C : 0xFACC15);

    /* v18.7: жёлтый круг с ASCII '!' (FA6 Free без f071) */
    lv_obj_set_style_bg_color(s_alert_icon, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(s_alert_icon, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_alert_icon, LV_RADIUS_CIRCLE, 0);
    {
        lv_obj_t *_l = lv_obj_get_child(s_alert_icon, 0);
        if (_l) {
            lv_label_set_text(_l, "!");
            lv_obj_set_style_text_font(_l, &montserrat_20, 0);
            lv_obj_set_style_text_color(_l, lv_color_hex(0x000000), 0);
            lv_obj_center(_l);
        }
    }

    lv_obj_remove_flag(s_alert_icon, LV_OBJ_FLAG_HIDDEN);
    /* ALERTICON_FORCE_REDRAW: invalidate parent + self, иначе LVGL думает, пиксели не изменились */
    if (lv_obj_get_parent(s_alert_icon)) lv_obj_invalidate(lv_obj_get_parent(s_alert_icon));
    lv_obj_invalidate(s_alert_icon);

    if (s_alert_blink_timer) {
        if (alert_client_has_unread()) {
            lv_timer_resume(s_alert_blink_timer);
        } else {
            lv_timer_pause(s_alert_blink_timer);
            lv_obj_set_style_opa(s_alert_icon, LV_OPA_COVER, 0);
        }
    }
}