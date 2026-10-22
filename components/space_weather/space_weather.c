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
    if (kp >= 9) { *color = 0x7f1d1d; return "Ð­ÐºÑÑ‚Ñ€ÐµÐ¼Ð°Ð»ÑŒÐ½Ð°Ñ (G5)"; }
    if (kp == 8) { *color = 0xa855f7; return "ÐžÑ‡ÐµÐ½ÑŒ ÑÐ¸Ð»ÑŒÐ½Ð°Ñ (G4)"; }
    if (kp == 7) { *color = 0xef4444; return "Ð¡Ð¸Ð»ÑŒÐ½Ð°Ñ Ð±ÑƒÑ€Ñ (G3)"; }
    if (kp == 6) { *color = 0xfb923c; return "Ð£Ð¼ÐµÑ€ÐµÐ½Ð½Ð°Ñ Ð±ÑƒÑ€Ñ (G2)"; }
    if (kp == 5) { *color = 0xfacc15; return "Ð¡Ð»Ð°Ð±Ð°Ñ Ð±ÑƒÑ€Ñ (G1)"; }
    *color = 0x22c55e; return "Ð¡Ð¿Ð¾ÐºÐ¾Ð¹Ð½Ð¾";
}

esp_err_t space_weather_fetch(space_weather_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));

    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    if (!tm) return ESP_FAIL;

    /* Çàùèòà îò çàïðîñà äî ñèíõðîíèçàöèè SNTP (1970 ãîä) */
    if (tm->tm_year < 120) { // 120 = 2020 ãîä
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

    cJSON_Delete(root);
    ESP_LOGI(TAG, "Kp=%d (%s) ap=%d f10=%d sn=%d date=%s",
             out->kp, out->level, out->ap, out->f10, out->sn, out->date);
    return ESP_OK;
}