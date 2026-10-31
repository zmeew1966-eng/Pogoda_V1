#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

 SemaphoreHandle_t s_lvgl_mutex = NULL;

#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_wifi.h"

#include "esp_log.h"
#include "web_server.h"
/* --- GEO: auto-detect city by public IP (ip-api.com) --- */
/* forward decl: ui.h is included lower in this file (see geo_detect) */
void ui_set_coords(double lat, double lon, const char *owm_api_key);

static double s_geo_lat = 55.7522;
static double s_geo_lon = 37.6156;
static char   s_geo_city[64] = "";
static volatile bool s_geo_done = false;

/* ---- card status dot automaton ---- */
#define WIFI_OFFLINE_LONG_US  (30LL * 1000000LL)  /* 30 s */

typedef struct {
    bool     wifi_ever_connected;
    bool     offline_long_fired;
    int64_t  boot_us;
    int64_t  lost_since_us;   /* 0 = WiFi up right now */
} net_state_t;

static net_state_t s_net = {0};

static esp_err_t geo_detect(void)
{
    const char *url = "http://ip-api.com/json/?fields=status,city,lat,lon&lang=ru";
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 5000 };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return ESP_FAIL;
    esp_err_t err = esp_http_client_open(c, 0);
    if (err != ESP_OK) { esp_http_client_cleanup(c); return err; }
    esp_http_client_fetch_headers(c);
    char buf[512] = {0};
    int n = esp_http_client_read(c, buf, sizeof(buf) - 1);
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    if (n <= 0) { ESP_LOGW("GEO", "GEO: empty response"); return ESP_FAIL; }
    cJSON *r = cJSON_Parse(buf);
    if (!r) return ESP_FAIL;
    cJSON *st = cJSON_GetObjectItem(r, "status");
    if (!cJSON_IsString(st) || strcmp(st->valuestring, "success") != 0) {
        ESP_LOGW("GEO", "GEO: status != success");
        cJSON_Delete(r); return ESP_FAIL;
    }
    cJSON *jlat = cJSON_GetObjectItem(r, "lat");
    cJSON *jlon = cJSON_GetObjectItem(r, "lon");
    cJSON *jcit = cJSON_GetObjectItem(r, "city");
    if (cJSON_IsNumber(jlat) && cJSON_IsNumber(jlon)) {
        s_geo_lat = jlat->valuedouble;
        s_geo_lon = jlon->valuedouble;
    }
    if (cJSON_IsString(jcit)) {
        strncpy(s_geo_city, jcit->valuestring, sizeof(s_geo_city) - 1);
        s_geo_city[sizeof(s_geo_city) - 1] = 0;
    }
    cJSON_Delete(r);
    ESP_LOGI("GEO", "GEO: city=%s lat=%.4f lon=%.4f", s_geo_city, s_geo_lat, s_geo_lon);
    ui_set_coords(s_geo_lat, s_geo_lon, CONFIG_POGODA_OWM_API_KEY);
    s_geo_done = true;
    return ESP_OK;
}
/* ------------------------------------------------------- */
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_log.h"
#include "web_server.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "nvs_flash.h"
#include "mdns.h"
#include "space_weather.h"
#include "lvgl.h"
#include "display.h"
#include "touch.h"
#include "ui.h"
#include "alert_client.h"
#include "wifi_manager.h"
#include "owm_client.h"

#include "esp_sntp.h"
#include <time.h>
#include <stdlib.h>


static const char *TAG = "MAIN";

static void log_heap(const char *where)
{
    ESP_LOGI(TAG, "HEAP %-24s internal=%6u  PSRAM=%7u",
             where,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

static bool check_heap(const char *where)
{
    bool ok = heap_caps_check_integrity_all(true);
    ESP_LOGI(TAG, "INTEGRITY %-19s %s", where, ok ? "OK" : "*** FAIL ***");
    return ok;
}

static void lv_tick_cb(void *arg) { (void)arg; lv_tick_inc(2); }

static void lvgl_handler_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "lvgl_handler_task started");
    uint32_t counter = 0;
    while (1) {
        if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) { lv_timer_handler(); xSemaphoreGive(s_lvgl_mutex); }
        counter++;
        if (counter <= 5) {
            ESP_LOGI(TAG, "lv_timer_handler #%u", (unsigned)counter);
        } else if ((counter % 100) == 0) {
            UBaseType_t hwm = uxTaskGetStackHighWaterMark(NULL);
            ESP_LOGI(TAG, "lv_timer_handler #%u  stack_hwm=%u words (~%u bytes free)",
                     (unsigned)counter, (unsigned)hwm, (unsigned)(hwm * 4));
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static void weather_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "weather_task started");
    vTaskDelay(pdMS_TO_TICKS(1500));
    owm_weather_t w;
    bool    last_conn = false;
    int64_t last_fetch_us = 0;
    while (1) {
        bool    conn = wifi_manager_is_connected();
        int64_t now_us = esp_timer_get_time();
        bool    just_conn = conn && !last_conn;
        bool    stale = conn && (last_fetch_us == 0 || (now_us - last_fetch_us) >= 600LL * 1000000LL);
        if (conn && (just_conn || stale)) {
            if (!s_geo_done) geo_detect();
            if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
                ui_update_wifi_state(true, wifi_manager_get_rssi());
                if (s_geo_done) ui_update_city(s_geo_city);
                xSemaphoreGive(s_lvgl_mutex);
            }
            esp_err_t err = owm_client_fetch_by_coord(CONFIG_POGODA_OWM_API_KEY,
                                                      s_geo_lat, s_geo_lon,
                                                      CONFIG_POGODA_OWM_LANG, &w);
            if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
                if (err == ESP_OK) {
                    ui_update_weather(&w);
                    ui_set_dot_state_card(UI_CARD_HUM,   UI_DOT_OK);
                    ui_set_dot_state_card(UI_CARD_PRESS, UI_DOT_OK);
                    ui_set_dot_state_card(UI_CARD_WIND,  UI_DOT_OK);
                    ui_set_dot_state_card(UI_CARD_UV,    UI_DOT_OK);
                    ui_set_dot_state_card(UI_CARD_AQI,   UI_DOT_OK);
                } else {
                    ESP_LOGW(TAG, "OWM fetch failed: %s", esp_err_to_name(err));
                    ui_set_dot_state_card(UI_CARD_HUM,   UI_DOT_FETCH_FAIL);
                    ui_set_dot_state_card(UI_CARD_PRESS, UI_DOT_FETCH_FAIL);
                    ui_set_dot_state_card(UI_CARD_WIND,  UI_DOT_FETCH_FAIL);
                    ui_set_dot_state_card(UI_CARD_UV,    UI_DOT_FETCH_FAIL);
                    ui_set_dot_state_card(UI_CARD_AQI,   UI_DOT_FETCH_FAIL);
                }
                xSemaphoreGive(s_lvgl_mutex);
            }
            last_fetch_us = now_us;
        }

        /* Space weather (Kp index) пїЅ refresh every hour, independent of OWM */
        static int64_t last_space_us = 0;
        bool space_stale = conn && (last_space_us == 0 ||
                                    (now_us - last_space_us) >= 3600LL * 1000000LL);
        if (space_stale) {
            space_weather_t sw;
            esp_err_t sw_err = space_weather_fetch(&sw);
        if (sw_err == ESP_OK) {
            esp_err_t f_err = space_weather_fetch_forecast();
            (void)space_weather_fetch_month();
            if (f_err != ESP_OK) {
                ESP_LOGW(TAG, "forecast fetch: %d", f_err);
            }
        }
            if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
                if (sw_err == ESP_OK) {
                    ui_update_kp(&sw);
                    ui_set_dot_state_card(UI_CARD_KP, UI_DOT_OK);
                } else {
                    ui_set_dot_state_card(UI_CARD_KP, UI_DOT_FETCH_FAIL);
                }
                xSemaphoreGive(s_lvgl_mutex);
            }
            if (sw_err == ESP_OK) {
                last_space_us = now_us;
                ESP_LOGI(TAG, "Space weather updated: Kp=%d", sw.kp);
            } else {
                ESP_LOGW(TAG, "Space weather fetch failed: %s", esp_err_to_name(sw_err));
            }
        }
        last_conn = conn;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}


/* ---------- SNTP + clock UI tick ---------- */
static void init_sntp(void)
{
    setenv("TZ", "MSK-3", 1);
    tzset();
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.google.com");
    esp_sntp_setservername(2, "time.cloudflare.com");
    esp_sntp_init();
    ESP_LOGI(TAG, "SNTP: init, pool.ntp.org, TZ=MSK-3");
}

extern void ui_update_time(const char *hhmm);
extern void ui_update_date(const char *d_mmm);

static void clock_async_cb(void *unused)
{
    (void)unused;
    time_t now = time(NULL);
    struct tm ti;
    localtime_r(&now, &ti);
    if (ti.tm_year < 100) return;
    char tb[8];
    snprintf(tb, sizeof(tb), "%02d:%02d", ti.tm_hour, ti.tm_min);
    static const char *mon[] = {
        "\xD1\x8F\xD0\xBD\xD0\xB2",
        "\xD1\x84\xD0\xB5\xD0\xB2",
        "\xD0\xBC\xD0\xB0\xD1\x80",
        "\xD0\xB0\xD0\xBF\xD1\x80",
        "\xD0\xBC\xD0\xB0\xD1\x8F",
        "\xD0\xB8\xD1\x8E\xD0\xBD",
        "\xD0\xB8\xD1\x8E\xD0\xBB",
        "\xD0\xB0\xD0\xB2\xD0\xB3",
        "\xD1\x81\xD0\xB5\xD0\xBD",
        "\xD0\xBE\xD0\xBA\xD1\x82",
        "\xD0\xBD\xD0\xBE\xD1\x8F",
        "\xD0\xB4\xD0\xB5\xD0\xBA"
    };
    char db[24];
    if (ti.tm_mon >= 0 && ti.tm_mon < 12) {
        snprintf(db, sizeof(db), "%d %s", ti.tm_mday, mon[ti.tm_mon]);
        ui_update_date(db);
    }
    ui_update_time(tb);
}

static void clock_task(void *arg)
{
    (void)arg;
    bool sntp_done = false;
    while (1) {
        if (!sntp_done) {
            time_t now = time(NULL);
            if (now >= 1700000000) {
                sntp_done = true;
                ESP_LOGI(TAG, "SNTP: time synced");
            }
        }

        bool _wc = wifi_manager_is_connected();
        int8_t _wr = _wc ? wifi_manager_get_rssi() : 0;

        {
            static int _s_down = 0;
            if (_wc || !wifi_manager_has_credentials()) { _s_down = 0; } else {
                if (++_s_down >= 10) {
                    ESP_LOGW("CLOCK", "WiFi watchdog: forcing esp_wifi_connect()");
                    esp_wifi_connect();
                    _s_down = 0;
                }
            }
        }

        if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
            if (sntp_done) {
                lv_result_t res = lv_async_call(clock_async_cb, NULL);
                if (res != LV_RESULT_OK) {
                    ESP_LOGW(TAG, "clock_task: lv_async_call failed");
                }
            }
            ui_update_wifi_state(_wc, _wr);
            ui_update_city(s_geo_city);

            /* --- dot-state automaton --- */
            int64_t now_us = esp_timer_get_time();
            if (_wc) {
                s_net.wifi_ever_connected = true;
                s_net.lost_since_us       = 0;
                s_net.offline_long_fired  = false;
                /* OK/FAIL per card is set by weather_task right after fetch */
            } else {
                if (s_net.lost_since_us == 0) {
                    s_net.lost_since_us = now_us;
                }
                int64_t down_us = now_us - s_net.lost_since_us;
                bool boot_phase = (!s_net.wifi_ever_connected) &&
                                  (now_us - s_net.boot_us < WIFI_OFFLINE_LONG_US);
                if (!boot_phase && down_us >= WIFI_OFFLINE_LONG_US &&
                    !s_net.offline_long_fired) {
                    s_net.offline_long_fired = true;
                    ui_set_dot_state_all(UI_DOT_OFFLINE);
                }
                /* 1..29 s without WiFi: keep last known color, no change */
            }
            xSemaphoreGive(s_lvgl_mutex);
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
void app_main(void)
{
    esp_log_level_set("esp_http_client", ESP_LOG_DEBUG);
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_DEBUG);
    esp_log_level_set("esp-tls", ESP_LOG_DEBUG);
    esp_log_level_set("esp_tls", ESP_LOG_DEBUG);
    ESP_LOGI(TAG, "=== Pogoda_V1 starting ===");
    s_net.boot_us = esp_timer_get_time();
    s_net.wifi_ever_connected = false;
    s_net.offline_long_fired   = false;
    s_net.lost_since_us        = 0;
    s_lvgl_mutex = xSemaphoreCreateMutex();
    check_heap("boot");
    log_heap("boot");

    /* Small delay so all system tasks settle */
    vTaskDelay(pdMS_TO_TICKS(200));

    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES ||
        nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);
    check_heap("after nvs");
    log_heap("after nvs");

    lv_init();
    check_heap("after lv_init");
    log_heap("after lv_init");

    ESP_ERROR_CHECK(display_init());
    check_heap("after display_init");
    log_heap("after display_init");

    ESP_ERROR_CHECK(touch_init());
    check_heap("after touch_init");
    log_heap("after touch_init");

    ui_init();
    check_heap("after ui_init");
    log_heap("after ui_init");

    const esp_timer_create_args_t tick_args = {
        .callback = &lv_tick_cb,
        .name     = "lv_tick",
    };
    esp_timer_handle_t tick_timer;
    ESP_ERROR_CHECK(esp_timer_create(&tick_args, &tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, 2000));
    check_heap("after lv_tick timer");

    xTaskCreateWithCaps(lvgl_handler_task, "lvgl_handler", 32768, NULL, 4, NULL,
                        MALLOC_CAP_SPIRAM);
    check_heap("after lvgl task create");

    /* Let LVGL run for a moment */
    vTaskDelay(pdMS_TO_TICKS(500));
    check_heap("after 500ms of LVGL");

    ESP_LOGI(TAG, "--- init WiFi from main task ---");
    if (wifi_manager_init() != ESP_OK) {
        ESP_LOGE(TAG, "WiFi init failed");
    } else {
        ESP_LOGI(TAG, "WiFi ready");

        /* ---- mDNS: pogoda.local ---- */
        esp_err_t mdns_ret = mdns_init();
        if (mdns_ret == ESP_OK) {
            mdns_hostname_set("pogoda");
            mdns_instance_name_set("Pogoda Weather Station");
            mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
            ESP_LOGI(TAG, "mDNS: http://pogoda.local");
        } else {
            ESP_LOGW(TAG, "mDNS init failed: %s", esp_err_to_name(mdns_ret));
        }
    geo_detect();
    if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
        ui_update_city(s_geo_city);
        xSemaphoreGive(s_lvgl_mutex);
    }
    }
    check_heap("after wifi");
    log_heap("after wifi");
    init_sntp();
    check_heap("after sntp");

    xTaskCreateWithCaps(weather_task, "weather", 24576, NULL, 5, NULL, MALLOC_CAP_SPIRAM);
    xTaskCreate(clock_task, "clock", 4096, NULL, 3, NULL);
    check_heap("after clock task");
    check_heap("after weather task");

    /* Web UI: start HTTP server for station management */
    if (web_server_start() == ESP_OK) {
        ESP_LOGI(TAG, "Web server started");
    } else {
        ESP_LOGW(TAG, "Web server failed to start (non-fatal)");
    }

    ESP_LOGI(TAG, "=== Setup complete ===");
    alert_client_init();
}
