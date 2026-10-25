#include "xray_client.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>

static const char *TAG = "XRAY";

static void *cjson_malloc_psram(size_t size) {
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
static void cjson_free_psram(void *ptr) {
    heap_caps_free(ptr);
}
static char *s_buf = NULL;
static size_t s_buf_len = 0;
#define MAX_BUF_SIZE (320 * 1024) /* Снижено с 512KB для экономии PSRAM */

static esp_err_t http_evt(esp_http_client_event_t *evt) {
    if (evt->event_id == HTTP_EVENT_ON_DATA) {
        int len = evt->data_len;
        if (s_buf_len + (size_t)len < MAX_BUF_SIZE - 1) {
            memcpy(s_buf + s_buf_len, evt->data, (size_t)len);
            s_buf_len += (size_t)len;
            s_buf[s_buf_len] = '\0';
        } else {
            ESP_LOGE(TAG, "Buffer overflow!");
        }
    }
    return ESP_OK;
}

bool xray_client_fetch(int32_t *log_flux_out, time_t *timestamps_out, int *count_out, time_t *t_start_out, int *tz_out) {
    if (!log_flux_out || !timestamps_out || !count_out || !t_start_out || !tz_out) return false;

    if (!s_buf) {
        s_buf = heap_caps_malloc(MAX_BUF_SIZE, MALLOC_CAP_SPIRAM);
        if (!s_buf) {
            ESP_LOGE(TAG, "PSRAM alloc failed");
            return false;
        }
    }
    s_buf[0] = '\0';
    s_buf_len = 0;

    esp_http_client_config_t cfg = {
        .url = "https://xras.ru/txt/xray_RAL5.json",
        .event_handler = http_evt,
        .timeout_ms = 15000,
        .buffer_size = 4096,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_err_t err = esp_http_client_perform(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "HTTP failed: %s", esp_err_to_name(err));
        return false;
    }

    cJSON_Hooks hooks = { .malloc_fn = cjson_malloc_psram, .free_fn = cjson_free_psram };
    cJSON_InitHooks(&hooks);

    cJSON *root = cJSON_Parse(s_buf);
    if (!root) {
        ESP_LOGE(TAG, "JSON parse failed (len=%d)", (int)s_buf_len);
        return false;
    }

    cJSON *j_tz = cJSON_GetObjectItem(root, "tzone");
    cJSON *j_stime = cJSON_GetObjectItem(root, "stime");
    cJSON *j_data = cJSON_GetObjectItem(root, "data");
    if (!cJSON_IsString(j_tz) || !cJSON_IsArray(j_data)) {
        cJSON_Delete(root);
        return false;
    }

    int tz = 0;
    const char *tzs = j_tz->valuestring;
    if (strncmp(tzs, "UTC", 3) == 0) tz = atoi(tzs + 3);
    *tz_out = tz;

    time_t t_start = 0;
    if (cJSON_IsString(j_stime)) {
        struct tm tm = {0};
        if (sscanf(j_stime->valuestring, "%d-%d-%dT%d:%d:%d",
                   &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
                   &tm.tm_hour, &tm.tm_min, &tm.tm_sec) == 6) {
            tm.tm_year -= 1900; tm.tm_mon -= 1;
            t_start = timegm(&tm) - (tz * 3600);
        }
    }
    *t_start_out = t_start;

    int n = cJSON_GetArraySize(j_data);
    if (n > XRAY_MAX_POINTS) n = XRAY_MAX_POINTS;

    int out_idx = 0;
    for (int i = n - 1; i >= 0; i--) {
        cJSON *item = cJSON_GetArrayItem(j_data, i);
        cJSON *j_time = cJSON_GetObjectItem(item, "time");
        cJSON *j_long = cJSON_GetObjectItem(item, "long");

        if (!cJSON_IsString(j_time) || !cJSON_IsString(j_long)) continue;

        struct tm tm = {0};
        if (sscanf(j_time->valuestring, "%d-%d-%dT%d:%d:%d",
                   &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
                   &tm.tm_hour, &tm.tm_min, &tm.tm_sec) == 6) {
            tm.tm_year -= 1900; tm.tm_mon -= 1;
            timestamps_out[out_idx] = timegm(&tm) - (tz * 3600);
        } else {
            timestamps_out[out_idx] = 0;
        }

        double flux = atof(j_long->valuestring);
        if (flux < 1e-9) flux = 1e-9;
        log_flux_out[out_idx] = (int32_t)round(log10(flux) * XRAY_SCALE);
        out_idx++;
    }

    *count_out = out_idx;
    cJSON_Delete(root);
    return (out_idx > 0);
}