#include "ui_city_picker.h"
#include "city_list.h"
#include "ui_fonts.h"
#include "lvgl.h"
#include <stdio.h>
#include <string.h>

#define CITIES_ROWS_PER_PAGE 5

static ui_city_picker_cb_t s_cb = NULL; /* PATCH_CITYPICK_V22_FIXTYPES */
static lv_obj_t *s_picker_ovl = NULL;
static lv_obj_t *s_content_area = NULL;
static lv_obj_t *s_lbl_page = NULL;
static lv_obj_t *s_btn_prev = NULL;
static lv_obj_t *s_btn_next = NULL;

static char s_selected_letter[8] = {0};
static int s_filtered_indices[128];
static int s_filtered_count = 0;
static int s_current_page = 0;
static int s_total_pages = 1;

/* PATCH_Q2_ALPHABET_26: 26 letters, no trailing space */
static const char* s_alphabet[] = {
    "\xD0\x90", "\xD0\x91", "\xD0\x92", "\xD0\x93", "\xD0\x94", "\xD0\x95",
    "\xD0\x96", "\xD0\x98", "\xD0\x9A", "\xD0\x9B", "\xD0\x9C", "\xD0\x9D",
    "\xD0\x9E", "\xD0\x9F", "\xD0\xA0", "\xD0\xA1", "\xD0\xA2", "\xD0\xA3",
    "\xD0\xA4", "\xD0\xA5", "\xD0\xA7", "\xD0\xA8", "\xD0\xA9", "\xD0\xAD",
    "\xD0\xAE", "\xD0\xAF"
};

static void draw_alphabet_screen(void);
static void draw_cities_screen(void);

static void close_btn_cb(lv_event_t *e) {
    ui_city_picker_hide();
}

static void letter_clicked_cb(lv_event_t *e) {
    const char *letter = (const char *)lv_event_get_user_data(e);
    strncpy(s_selected_letter, letter, sizeof(s_selected_letter) - 1);
    
    s_filtered_count = 0;
    int total = city_get_count();
    for (int i = 0; i < total; i++) {
        const city_t *city = city_get(i);
        if (city && strncmp(city_get_name(city), s_selected_letter, strlen(s_selected_letter)) == 0) {
            if (s_filtered_count < 128) {
                s_filtered_indices[s_filtered_count++] = i;
            }
        }
    }
    
    s_current_page = 0;
    draw_cities_screen();
}

static void city_clicked_cb(lv_event_t *e) {
    int global_idx = (int)(intptr_t)lv_event_get_user_data(e);
    const city_t *city = city_get(global_idx);
    if (city && s_cb) {
        s_cb(global_idx, city_get_name(city), city->lat, city->lon, city->alert_region);
        ui_city_picker_hide();
    }
}

static void back_to_alphabet_cb(lv_event_t *e) {
    draw_alphabet_screen();
}

static void page_prev_cb(lv_event_t *e) {
    if (s_current_page > 0) {
        s_current_page--;
        draw_cities_screen();
    }
}

static void page_next_cb(lv_event_t *e) {
    if (s_current_page < s_total_pages - 1) {
        s_current_page++;
        draw_cities_screen();
    }
}

static void draw_alphabet_screen(void) {
    lv_obj_clean(s_content_area);
    
    if (s_lbl_page) lv_obj_add_flag(s_lbl_page, LV_OBJ_FLAG_HIDDEN);
    if (s_btn_prev) lv_obj_add_flag(s_btn_prev, LV_OBJ_FLAG_HIDDEN);
    if (s_btn_next) lv_obj_add_flag(s_btn_next, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *grid = lv_obj_create(s_content_area);
    lv_obj_set_size(grid, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(grid, 0, 0);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(grid, 8, 0);
    lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

    int letters_count = sizeof(s_alphabet) / sizeof(s_alphabet[0]);
    for (int i = 0; i < letters_count; i++) {
        lv_obj_t *btn = lv_button_create(grid);
        lv_obj_set_size(btn, 46, 42);
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x1A2634), 0);
        lv_obj_set_style_radius(btn, 8, 0);
        lv_obj_add_event_cb(btn, letter_clicked_cb, LV_EVENT_CLICKED, (void *)s_alphabet[i]);

        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_text(lbl, s_alphabet[i]);
        lv_obj_set_style_text_font(lbl, &montserrat_18, 0);
        lv_obj_set_style_text_color(lbl, lv_color_white(), 0);
        lv_obj_center(lbl);
    }
}

static void draw_cities_screen(void) {
    lv_obj_clean(s_content_area);

    s_total_pages = (s_filtered_count + CITIES_ROWS_PER_PAGE - 1) / CITIES_ROWS_PER_PAGE;
    if (s_total_pages < 1) s_total_pages = 1;

    if (s_lbl_page) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%d/%d", s_current_page + 1, s_total_pages);
        lv_label_set_text(s_lbl_page, buf);
        lv_obj_remove_flag(s_lbl_page, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_btn_prev) {
        if (s_current_page > 0) lv_obj_remove_state(s_btn_prev, LV_STATE_DISABLED);
        else lv_obj_add_state(s_btn_prev, LV_STATE_DISABLED);
        lv_obj_remove_flag(s_btn_prev, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_btn_next) {
        if (s_current_page < s_total_pages - 1) lv_obj_remove_state(s_btn_next, LV_STATE_DISABLED);
        else lv_obj_add_state(s_btn_next, LV_STATE_DISABLED);
        lv_obj_remove_flag(s_btn_next, LV_OBJ_FLAG_HIDDEN);
    }

    lv_obj_t *list = lv_obj_create(s_content_area);
    lv_obj_set_size(list, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 0, 0);
    lv_obj_set_style_pad_row(list, 5, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(list, LV_OBJ_FLAG_SCROLLABLE);

    int start = s_current_page * CITIES_ROWS_PER_PAGE;
    int end = start + CITIES_ROWS_PER_PAGE;
    if (end > s_filtered_count) end = s_filtered_count;

    for (int i = start; i < end; i++) {
        int g_idx = s_filtered_indices[i];
        const city_t *city = city_get(g_idx);
        if (!city) continue;

        lv_obj_t *row = lv_obj_create(list);
        lv_obj_set_size(row, LV_PCT(100), 40);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x0F1E2E), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(0x1E3048), 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_radius(row, 8, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, city_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)g_idx);

        lv_obj_t *lbl = lv_label_create(row);
        lv_label_set_text(lbl, city_get_name(city));
        lv_obj_set_style_text_font(lbl, &montserrat_14, 0);
        lv_obj_set_style_text_color(lbl, lv_color_white(), 0);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 10, 0);
    }
}

void ui_city_picker_init(void) {
    if (s_picker_ovl) return;

    s_picker_ovl = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_picker_ovl, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_picker_ovl, lv_color_hex(0x0b1420), 0);
    lv_obj_set_style_pad_all(s_picker_ovl, 10, 0);
    lv_obj_set_style_border_width(s_picker_ovl, 0, 0);
    lv_obj_remove_flag(s_picker_ovl, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_picker_ovl, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_flag(s_picker_ovl, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *head = lv_obj_create(s_picker_ovl);
    lv_obj_set_size(head, LV_PCT(100), 36);
    lv_obj_set_style_bg_opa(head, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(head, 0, 0);
    lv_obj_set_style_pad_all(head, 0, 0);
    lv_obj_remove_flag(head, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *btn_back = lv_button_create(head);
    lv_obj_set_size(btn_back, 32, 32);
    lv_obj_align(btn_back, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(0x1A2634), 0);
    lv_obj_add_event_cb(btn_back, back_to_alphabet_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lbl_back = lv_label_create(btn_back);
    lv_label_set_text(lbl_back, "<");
    lv_obj_set_style_text_font(lbl_back, &montserrat_16, 0);
    lv_obj_center(lbl_back);

    lv_obj_t *title = lv_label_create(head);
    lv_label_set_text(title, "\xD0\x93\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB4\xD0\xB0");
    lv_obj_set_style_text_font(title, &montserrat_18, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t *btn_close_x = lv_button_create(head);
    lv_obj_set_size(btn_close_x, 32, 32);
    lv_obj_align(btn_close_x, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_bg_color(btn_close_x, lv_color_hex(0x1A2634), 0);
    lv_obj_add_event_cb(btn_close_x, close_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lbl_close_x = lv_label_create(btn_close_x);
    lv_label_set_text(lbl_close_x, "X");
    lv_obj_set_style_text_font(lbl_close_x, &montserrat_16, 0);
    lv_obj_center(lbl_close_x);

    s_content_area = lv_obj_create(s_picker_ovl);
    lv_obj_set_width(s_content_area, LV_PCT(100));
    lv_obj_set_height(s_content_area, 230);
    lv_obj_align(s_content_area, LV_ALIGN_TOP_MID, 0, 42);
    lv_obj_set_style_bg_opa(s_content_area, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_content_area, 0, 0);
    lv_obj_set_style_pad_all(s_content_area, 0, 0);
    lv_obj_remove_flag(s_content_area, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *nav = lv_obj_create(s_picker_ovl);
    lv_obj_remove_style_all(nav);
    lv_obj_set_width(nav, LV_PCT(100));
    lv_obj_set_height(nav, 36);
    lv_obj_align(nav, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_flex_flow(nav, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(nav, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_btn_prev = lv_button_create(nav);
    lv_obj_set_size(s_btn_prev, 90, 32);
    lv_obj_set_style_bg_color(s_btn_prev, lv_color_hex(0x3B82F6), 0);
    lv_obj_add_event_cb(s_btn_prev, page_prev_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *pl = lv_label_create(s_btn_prev);
    lv_label_set_text(pl, "<<");
    lv_obj_set_style_text_font(pl, &montserrat_14, 0);
    lv_obj_center(pl);

    s_lbl_page = lv_label_create(nav);
    lv_label_set_text(s_lbl_page, "1/1");
    lv_obj_set_style_text_font(s_lbl_page, &jetbrains_mono_14, 0);
    lv_obj_set_style_text_color(s_lbl_page, lv_color_hex(0xCCCCCC), 0);

    s_btn_next = lv_button_create(nav);
    lv_obj_set_size(s_btn_next, 90, 32);
    lv_obj_set_style_bg_color(s_btn_next, lv_color_hex(0x3B82F6), 0);
    lv_obj_add_event_cb(s_btn_next, page_next_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *nl = lv_label_create(s_btn_next);
    lv_label_set_text(nl, ">>");
    lv_obj_set_style_text_font(nl, &montserrat_14, 0);
    lv_obj_center(nl);
    
    draw_alphabet_screen();
}

void ui_city_picker_show(void) {
    if (s_picker_ovl) {
        draw_alphabet_screen();
        lv_obj_clear_flag(s_picker_ovl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_picker_ovl);
    }
}

void ui_city_picker_hide(void) {
    if (s_picker_ovl) {
        lv_obj_add_flag(s_picker_ovl, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_city_picker_set_callback(ui_city_picker_cb_t cb) {
    s_cb = cb;
}

void ui_city_picker_set_current(int idx) {
    (void)idx;
}
