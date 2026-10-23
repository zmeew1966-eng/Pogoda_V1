#include "space_weather.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "cJSON.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static const char *TAG = "SPACE_WX";
#define SPACE_HTTP_BUF_SIZE 4096

typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
} http_acc_t;

static esp_err_t http_evt_cb(esp_http_client_event_t *evt)
{
    http_acc_t *acc = (http_acc_t *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA && acc) {
        if (acc->len + evt->data_len < acc->cap) {
            memcpy(acc->buf + acc->len, evt->data, evt->data_len);
            acc->len += evt->data_len;
            acc->buf[acc->len] = 0;
        }
    }
    return ESP_OK;
}

static const char *kp_to_level(int kp, uint32_t *color)
{
    if (kp >= 9) { *color = 0x7f1d1d; return "Экстремальная (G5)"; }
    if (kp == 8) { *color = 0xa855f7; return "Очень сильная (G4)"; }
    if (kp == 7) { *color = 0xef4444; return "Сильная буря (G3)"; }
    if (kp == 6) { *color = 0xfb923c; return "Умеренная буря (G2)"; }
    if (kp == 5) { *color = 0xfacc15; return "Слабая буря (G1)"; }
    *color = 0x22c55e; return "Спокойно";
}

/* --- 3-day Kp history (24 x 3h) from kp_RAL5_, populated by space_weather_fetch --- */
/* Extract TZ hour from xras tzone string: "Moscow (UTC+03)" -> +3, "Gjoa Haven (UTC-06)" -> -6 */
static int parse_tzone_h(const char *tz_str) {
    if (!tz_str) return 0;
    const char *p = strstr(tz_str, "UTC");
    if (!p) return 0;
    p += 3;
    int sign = 1, hh = 0;
    if (*p == '+') p++;
    else if (*p == '-') { sign = -1; p++; }
    if (sscanf(p, "%d", &hh) != 1) return 0;
    return sign * hh;
}
static uint8_t s_hist[24];
static time_t  s_hist_t0 = 0;
static bool    s_hist_valid = false;
static int     s_hist_tz_h = 3;   /* default Moscow */
static int     s_fc_tz_h   = 0;   /* default UTC */

esp_err_t space_weather_fetch(space_weather_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));

    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    if (!tm) return ESP_FAIL;

    /* ������ �� ������� �� ������������� SNTP (1970 ���) */
    if (tm->tm_year < 120) { // 120 = 2020 ���
        ESP_LOGW(TAG, "System time not synced yet (year %d), skipping", tm->tm_year + 1900);
        return ESP_ERR_INVALID_STATE;
    }

    char url[128];
    snprintf(url, sizeof(url),
             "https://xras.ru/txt/kp_RAL5_%04d%02d%02d.json",
             tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
    ESP_LOGI(TAG, "GET %s", url);

    char *body = heap_caps_malloc(SPACE_HTTP_BUF_SIZE, MALLOC_CAP_SPIRAM);
    if (!body) return ESP_ERR_NO_MEM;
    body[0] = 0;

    http_acc_t acc = { .buf = body, .len = 0, .cap = SPACE_HTTP_BUF_SIZE };
    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = http_evt_cb,
        .user_data = &acc,
        .timeout_ms = 10000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (!h) { free(body); return ESP_FAIL; }

    esp_err_t err = esp_http_client_perform(h);
    int status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);

    if (err != ESP_OK || status != 200) {
        ESP_LOGW(TAG, "HTTP failed: %s status=%d", esp_err_to_name(err), status);
        free(body);
        return ESP_FAIL;
    }

    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root) { ESP_LOGW(TAG, "JSON parse failed"); return ESP_FAIL; }

    cJSON *data = cJSON_GetObjectItem(root, "data");
    if (!cJSON_IsArray(data) || cJSON_GetArraySize(data) < 1) {
        cJSON_Delete(root);
        return ESP_FAIL;
    }

    cJSON *today = cJSON_GetArrayItem(data, 0);
    cJSON *j_k = cJSON_GetObjectItem(today, "k");
    cJSON *j_max = cJSON_GetObjectItem(today, "max_kp");
    cJSON *j_ap = cJSON_GetObjectItem(today, "ap");
    cJSON *j_f10 = cJSON_GetObjectItem(today, "f10");
    cJSON *j_sn = cJSON_GetObjectItem(today, "sn");
    cJSON *j_time = cJSON_GetObjectItem(today, "time");

    if (cJSON_IsString(j_k))   out->kp = atoi(j_k->valuestring);
    if (cJSON_IsString(j_max)) out->max_kp = (float)atof(j_max->valuestring);
    if (cJSON_IsString(j_ap))  out->ap = atoi(j_ap->valuestring);
    if (cJSON_IsString(j_f10)) out->f10 = atoi(j_f10->valuestring);
    if (cJSON_IsString(j_sn))  out->sn = atoi(j_sn->valuestring);
    if (cJSON_IsString(j_time)) snprintf(out->date, sizeof(out->date), "%s", j_time->valuestring);

    const char *lvl = kp_to_level(out->kp, &out->color);
    snprintf(out->level, sizeof(out->level), "%s", lvl);

    /* --- Extract 3-day (24 x 3h) Kp history for ui_space_buri chart --- */
    {
        int n = cJSON_GetArraySize(data);
        cJSON *j_stime = cJSON_GetObjectItem(root, "stime");
        if (cJSON_IsString(j_stime)) {
            struct tm t0 = {0};
            if (sscanf(j_stime->valuestring, "%d-%d-%dT%d:%d:%d",
                       &t0.tm_year, &t0.tm_mon, &t0.tm_mday,
                       &t0.tm_hour, &t0.tm_min, &t0.tm_sec) == 6) {
                t0.tm_year -= 1900; t0.tm_mon -= 1;
                cJSON *j_tz = cJSON_GetObjectItem(root, "tzone");
                int tzh = parse_tzone_h(cJSON_IsString(j_tz) ? j_tz->valuestring : NULL);
                s_hist_t0 = timegm(&t0) - (time_t)tzh * 3600;
                s_hist_tz_h = tzh;
            }
        }
        bool reverse = true;
        if (n >= 2) {
            cJSON *j_d0 = cJSON_GetObjectItem(cJSON_GetArrayItem(data, 0), "time");
            cJSON *j_dn = cJSON_GetObjectItem(cJSON_GetArrayItem(data, n - 1), "time");
            if (cJSON_IsString(j_d0) && cJSON_IsString(j_dn)) {
                reverse = (strcmp(j_d0->valuestring, j_dn->valuestring) > 0);
            }
        }
        static const char *KH[8] = {"h00","h03","h06","h09","h12","h15","h18","h21"};
        int idx = 0;
        uint8_t prev = 0;
        for (int di = 0; di < n && idx < 24; di++) {
            int d = reverse ? (n - 1 - di) : di;
            cJSON *day = cJSON_GetArrayItem(data, d);
            for (int k = 0; k < 8 && idx < 24; k++) {
                cJSON *h = cJSON_GetObjectItem(day, KH[k]);
                if (cJSON_IsString(h) && h->valuestring && strcmp(h->valuestring, "null") != 0) {
                    /* Kp in tenths (0..90): 4.67 -> 47, preserves 1/3 resolution */
                    int iv = (int)(atof(h->valuestring) * 10.0 + 0.5);
                    if (iv < 0) iv = 0;
                    if (iv > 90) iv = 90;
                    prev = (uint8_t)iv;
                }
                s_hist[idx++] = prev;
            }
        }
        while (idx < 24) s_hist[idx++] = prev;
        s_hist_valid = true;
        ESP_LOGI(TAG, "history OK: n=%d reverse=%d t0=%ld", n, (int)reverse, (long)s_hist_t0);
    }

    cJSON_Delete(root);
    ESP_LOGI(TAG, "Kp=%d (%s) ap=%d f10=%d sn=%d date=%s",
             out->kp, out->level, out->ap, out->f10, out->sn, out->date);
    return ESP_OK;
}

/* ===== 3-day Kp forecast from xras.ru (kpf_G0NM_<YYYYMMDD>.json) =====
   Self-contained: own buffer + own HTTP event handler.
   data[] order auto-detected; h00..h21 step 3h; nulls -> previous value. */

#define SW_FC_BODY_SIZE 8192

static char    s_fc_body[SW_FC_BODY_SIZE];
static int     s_fc_len = 0;
static uint8_t s_fc_kp[24];
static time_t  s_fc_t0 = 0;
static bool    s_fc_valid = false;

/* --- Month Kp (kpm_RAL5) --- */
#define SW_MONTH_BODY_SIZE 8192
static char    s_month_body[SW_MONTH_BODY_SIZE];
static int     s_month_len = 0;
static uint8_t s_month_kp[31];
static time_t  s_month_t0 = 0;
static int     s_month_tz_h = 3;
static bool    s_month_valid = false;

static esp_err_t fc_http_evt_cb(esp_http_client_event_t *evt)
{
    switch (evt->event_id) {
        case HTTP_EVENT_ON_DATA:
            if (evt->data && evt->data_len > 0) {
                int copy = evt->data_len;
                if (s_fc_len + copy > SW_FC_BODY_SIZE - 1) {
                    copy = SW_FC_BODY_SIZE - 1 - s_fc_len;
                }
                if (copy > 0) {
                    memcpy(s_fc_body + s_fc_len, evt->data, copy);
                    s_fc_len += copy;
                    s_fc_body[s_fc_len] = 0;
                }
            }
            break;
        default: break;
    }
    return ESP_OK;
}

esp_err_t space_weather_fetch_forecast(void)
{
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    if (tm_now.tm_year < 120) {
        ESP_LOGW(TAG, "forecast: time not synced (year %d), skip", tm_now.tm_year + 1900);
        return ESP_ERR_INVALID_STATE;
    }

    const char *url = "https://xras.ru/txt/kpf_RAL5.json";
    ESP_LOGI(TAG, "forecast GET %s", url);

    s_fc_len = 0;
    memset(s_fc_body, 0, sizeof(s_fc_body));

    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = fc_http_evt_cb,
        .timeout_ms = 15000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (!h) { ESP_LOGE(TAG, "forecast: init failed"); return ESP_FAIL; }
    esp_err_t err = esp_http_client_perform(h);
    int status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    ESP_LOGI(TAG, "forecast body: %d bytes, status=%d, err=%d", s_fc_len, status, err);
    if (err != ESP_OK || status != 200) {
        ESP_LOGW(TAG, "forecast: err=%d status=%d", err, status);
        return ESP_FAIL;
    }

    cJSON *root = cJSON_Parse(s_fc_body);
    if (!root) {
        int snip = s_fc_len < 120 ? s_fc_len : 120;
        ESP_LOGE(TAG, "forecast: JSON parse failed (len=%d, head='%.*s')", s_fc_len, snip, s_fc_body);
        return ESP_FAIL;
    }

    cJSON *j_data  = cJSON_GetObjectItem(root, "data");
    cJSON *j_stime = cJSON_GetObjectItem(root, "stime");
    int n = cJSON_IsArray(j_data) ? cJSON_GetArraySize(j_data) : 0;
    if (n < 1 || !cJSON_IsString(j_stime)) {
        cJSON_Delete(root);
        return ESP_FAIL;
    }

    struct tm tm0 = {0};
    if (sscanf(j_stime->valuestring, "%d-%d-%dT%d:%d:%d",
               &tm0.tm_year, &tm0.tm_mon, &tm0.tm_mday,
               &tm0.tm_hour, &tm0.tm_min, &tm0.tm_sec) != 6) {
        cJSON_Delete(root);
        return ESP_FAIL;
    }
    tm0.tm_year -= 1900; tm0.tm_mon -= 1;
    cJSON *j_tz_fc = cJSON_GetObjectItem(root, "tzone");
    int tzh_fc = parse_tzone_h(cJSON_IsString(j_tz_fc) ? j_tz_fc->valuestring : NULL);
    time_t t0 = timegm(&tm0) - (time_t)tzh_fc * 3600;
    ESP_LOGI(TAG, "forecast: tzone='%s' tz_h=%d t0=%ld",
             cJSON_IsString(j_tz_fc) ? j_tz_fc->valuestring : "(none)",
             tzh_fc, (long)t0);

    /* Auto-detect order: compare first vs last time string */
    bool reverse = false;
    cJSON *j_d0 = cJSON_GetObjectItem(cJSON_GetArrayItem(j_data, 0), "time");
    cJSON *j_dn = cJSON_GetObjectItem(cJSON_GetArrayItem(j_data, n - 1), "time");
    if (cJSON_IsString(j_d0) && cJSON_IsString(j_dn)) {
        reverse = (strcmp(j_d0->valuestring, j_dn->valuestring) > 0);
    }

    static const char *KH[8] = {"h00","h03","h06","h09","h12","h15","h18","h21"};
    int idx = 0;
    uint8_t prev = 0;
    for (int di = 0; di < n && idx < 24; di++) {
        int d = reverse ? (n - 1 - di) : di;
        cJSON *day = cJSON_GetArrayItem(j_data, d);
        for (int k = 0; k < 8 && idx < 24; k++) {
            cJSON *h = cJSON_GetObjectItem(day, KH[k]);
            if (cJSON_IsString(h) && h->valuestring && strcmp(h->valuestring, "null") != 0) {
                /* Kp in tenths (0..90): 4.67 -> 47 */
                float v = (float)atof(h->valuestring);
                int iv = (int)(v * 10.0f + 0.5f);
                if (iv < 0) iv = 0;
                if (iv > 90) iv = 90;
                prev = (uint8_t)iv;
                s_fc_kp[idx++] = prev;
            } else {
                s_fc_kp[idx++] = 0;   /* null -> empty bar (matches xras.ru) */
            }
        }
    }
    while (idx < 24) s_fc_kp[idx++] = prev;

    cJSON_Delete(root);
    s_fc_t0 = t0;
    s_fc_tz_h = tzh_fc;
    s_fc_valid = true;
    ESP_LOGI(TAG, "forecast OK: n=%d reverse=%d t0=%ld", n, (int)reverse, (long)t0);
    return ESP_OK;
}

bool space_weather_get_forecast(uint8_t out[24], time_t *t0_utc)
{
    if (!s_fc_valid) return false;
    if (out) memcpy(out, s_fc_kp, 24);
    if (t0_utc) *t0_utc = s_fc_t0;
    return true;
}

bool space_weather_get_history(uint8_t out[24], time_t *t0_local)
{
    if (!s_hist_valid) return false;
    if (out)     memcpy(out, s_hist, 24);
    if (t0_local) *t0_local = s_hist_t0;
    return true;
}

int space_weather_get_forecast_tz(void) { return s_fc_tz_h; }
int space_weather_get_history_tz(void)  { return s_hist_tz_h; }

/* ===== Month Kp (kpm_RAL5.json) - 31 days ===== */
static esp_err_t month_http_evt_cb(esp_http_client_event_t *evt)
{
    switch (evt->event_id) {
        case HTTP_EVENT_ON_DATA:
            if (evt->data && evt->data_len > 0) {
                int copy = evt->data_len;
                if (s_month_len + copy > SW_MONTH_BODY_SIZE - 1) {
                    copy = SW_MONTH_BODY_SIZE - 1 - s_month_len;
                }
                if (copy > 0) {
                    memcpy(s_month_body + s_month_len, evt->data, copy);
                    s_month_len += copy;
                    s_month_body[s_month_len] = 0;
                }
            }
            break;
        default: break;
    }
    return ESP_OK;
}

esp_err_t space_weather_fetch_month(void)
{
    const char *url = "https://xras.ru/txt/kpm_RAL5.json";
    ESP_LOGI(TAG, "month GET %s", url);

    s_month_len = 0;
    memset(s_month_body, 0, sizeof(s_month_body));

    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = month_http_evt_cb,
        .timeout_ms = 15000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (!h) { ESP_LOGE(TAG, "month: init failed"); return ESP_FAIL; }
    esp_err_t err = esp_http_client_perform(h);
    int status = esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    ESP_LOGI(TAG, "month body: %d bytes, status=%d, err=%d", s_month_len, status, err);
    if (err != ESP_OK || status != 200) {
        ESP_LOGW(TAG, "month: err=%d status=%d", err, status);
        return ESP_FAIL;
    }

    cJSON *root = cJSON_Parse(s_month_body);
    if (!root) {
        int snip = s_month_len < 120 ? s_month_len : 120;
        ESP_LOGE(TAG, "month: JSON parse failed (len=%d, head='%.*s')", s_month_len, snip, s_month_body);
        return ESP_FAIL;
    }

    cJSON *j_data  = cJSON_GetObjectItem(root, "data");
    cJSON *j_stime = cJSON_GetObjectItem(root, "stime");
    int n = cJSON_IsArray(j_data) ? cJSON_GetArraySize(j_data) : 0;
    if (n < 1 || !cJSON_IsString(j_stime)) {
        cJSON_Delete(root);
        return ESP_FAIL;
    }

    struct tm tm0 = {0};
    if (sscanf(j_stime->valuestring, "%d-%d-%dT%d:%d:%d",
               &tm0.tm_year, &tm0.tm_mon, &tm0.tm_mday,
               &tm0.tm_hour, &tm0.tm_min, &tm0.tm_sec) != 6) {
        cJSON_Delete(root);
        return ESP_FAIL;
    }
    tm0.tm_year -= 1900; tm0.tm_mon -= 1;
    cJSON *j_tz_m = cJSON_GetObjectItem(root, "tzone");
    int tzh = parse_tzone_h(cJSON_IsString(j_tz_m) ? j_tz_m->valuestring : NULL);
    s_month_t0 = timegm(&tm0) - (time_t)tzh * 3600;
    s_month_tz_h = tzh;
    ESP_LOGI(TAG, "month: tzone='%s' tz_h=%d t0=%ld",
             cJSON_IsString(j_tz_m) ? j_tz_m->valuestring : "(none)",
             tzh, (long)s_month_t0);

    bool reverse = false;
    cJSON *j_d0 = cJSON_GetObjectItem(cJSON_GetArrayItem(j_data, 0), "time");
    cJSON *j_dn = cJSON_GetObjectItem(cJSON_GetArrayItem(j_data, n - 1), "time");
    if (cJSON_IsString(j_d0) && cJSON_IsString(j_dn)) {
        reverse = (strcmp(j_d0->valuestring, j_dn->valuestring) > 0);
    }

    memset(s_month_kp, 0, sizeof(s_month_kp));
    int idx = 0;
    for (int di = 0; di < n && idx < 31; di++) {
        int d = reverse ? (n - 1 - di) : di;
        cJSON *day = cJSON_GetArrayItem(j_data, d);
        cJSON *h = cJSON_GetObjectItem(day, "max_kp");
        if (cJSON_IsString(h) && h->valuestring && strcmp(h->valuestring, "null") != 0) {
            int iv = (int)(atof(h->valuestring) * 10.0 + 0.5);
            if (iv < 0) iv = 0;
            if (iv > 90) iv = 90;
            s_month_kp[idx] = (uint8_t)iv;
        } else {
            s_month_kp[idx] = 0;
        }
        idx++;
    }
    while (idx < 31) s_month_kp[idx++] = 0;

    cJSON_Delete(root);
    s_month_valid = true;
    ESP_LOGI(TAG, "month OK: n=%d reverse=%d t0=%ld", n, (int)reverse, (long)s_month_t0);
    return ESP_OK;
}

bool space_weather_get_month(uint8_t out[31], time_t *t0_local)
{
    if (!s_month_valid) return false;
    if (out)     memcpy(out, s_month_kp, 31);
    if (t0_local) *t0_local = s_month_t0;
    return true;
}

int space_weather_get_month_tz(void) { return s_month_tz_h; }