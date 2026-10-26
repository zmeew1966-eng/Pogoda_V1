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
#define FALLBACK_BUF_SIZE (1024 * 1024)  /* 1 MB для chunked-ответов */
#define MARGIN_BYTES      1024

static void *cjson_malloc_psram(size_t size) {
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
static void cjson_free_psram(void *ptr) {
    heap_caps_free(ptr);
}

static time_t parse_iso_time(const char *s, int tz_h) {
    struct tm tm = {0};
    if (sscanf(s, "%d-%d-%dT%d:%d:%d",
               &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
               &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 6) return 0;
    tm.tm_year -= 1900; tm.tm_mon -= 1;
    return timegm(&tm) - (tz_h * 3600);
}

bool xray_client_fetch(int32_t *buckets_out, time_t *t_start_out, int *valid_bins_out, int *tz_out) {
    if (!buckets_out || !t_start_out || !valid_bins_out || !tz_out) return false;

    for (int i = 0; i < XRAY_BUCKETS; i++) buckets_out[i] = XRAY_EMPTY;
    *valid_bins_out = 0;
    *t_start_out = 0;
    *tz_out = 0;

    esp_http_client_config_t cfg = {
        .url = "https://xras.ru/txt/xray_RAL5.json",
        .timeout_ms = 15000,
        .buffer_size = 4096,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) { ESP_LOGE(TAG, "client init failed"); return false; }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open failed: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return false;
    }

    int content_length = esp_http_client_fetch_headers(client);
    ESP_LOGI(TAG, "Content-Length: %d", content_length);

    size_t alloc_size = (content_length > 0) ? ((size_t)content_length + MARGIN_BYTES) : FALLBACK_BUF_SIZE;
    char *buf = heap_caps_malloc(alloc_size, MALLOC_CAP_SPIRAM);
    if (!buf) {
        ESP_LOGE(TAG, "PSRAM alloc failed: %zu bytes", alloc_size);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return false;
    }
    memset(buf, 0, alloc_size);

    size_t total_read = 0;
    while (true) {
        size_t to_read = alloc_size - 1 - total_read;
        if (to_read == 0) {
            ESP_LOGE(TAG, "Buffer full at %zu (alloc=%zu)", total_read, alloc_size);
            break;
        }
        int r = esp_http_client_read(client, buf + total_read, (int)to_read);
        if (r < 0) { ESP_LOGE(TAG, "read error at %zu", total_read); break; }
        if (r == 0) break;
        total_read += (size_t)r;
    }
    buf[total_read] = '\0';

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    ESP_LOGI(TAG, "Downloaded %zu bytes (alloc=%zu)", total_read, alloc_size);

    if (total_read == 0) { free(buf); return false; }

    cJSON_Hooks hooks = { .malloc_fn = cjson_malloc_psram, .free_fn = cjson_free_psram };
    cJSON_InitHooks(&hooks);

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        ESP_LOGE(TAG, "JSON parse failed (len=%zu)", total_read);
        free(buf);
        return false;
    }
    free(buf);

    cJSON *j_tz    = cJSON_GetObjectItem(root, "tzone");
    cJSON *j_stime = cJSON_GetObjectItem(root, "stime");
    cJSON *j_data  = cJSON_GetObjectItem(root, "data");
    if (!cJSON_IsString(j_tz) || !cJSON_IsArray(j_data)) {
        cJSON_Delete(root);
        return false;
    }

    int tz = 0;
    if (strncmp(j_tz->valuestring, "UTC", 3) == 0) tz = atoi(j_tz->valuestring + 3);
    *tz_out = tz;

    time_t t_start = 0;
    if (cJSON_IsString(j_stime)) t_start = parse_iso_time(j_stime->valuestring, tz);
    *t_start_out = t_start;

    int n = cJSON_GetArraySize(j_data);
    int processed = 0, skipped = 0;
    for (int i = 0; i < n; i++) {
        cJSON *item  = cJSON_GetArrayItem(j_data, i);
        cJSON *j_time = cJSON_GetObjectItem(item, "time");
        cJSON *j_long = cJSON_GetObjectItem(item, "long");
        if (!cJSON_IsString(j_time) || !cJSON_IsString(j_long)) continue;

        time_t pt = parse_iso_time(j_time->valuestring, tz);
        if (pt == 0) continue;

        int bucket = (int)((pt - t_start) / 300);
        if (bucket < 0 || bucket >= XRAY_BUCKETS) { skipped++; continue; }

        double flux = atof(j_long->valuestring);
        if (flux < 1e-9) flux = 1e-9;
        int32_t v = (int32_t)round(log10(flux) * XRAY_SCALE);

        if (buckets_out[bucket] == XRAY_EMPTY || v > buckets_out[bucket]) {
            buckets_out[bucket] = v;
        }
        processed++;
    }

    int first = -1, last = -1;
    for (int i = 0; i < XRAY_BUCKETS; i++) {
        if (buckets_out[i] != XRAY_EMPTY) {
            if (first == -1) first = i;
            last = i;
        }
    }
    *valid_bins_out = (last >= 0) ? (last + 1) : 0;

    ESP_LOGI(TAG, "Processed=%d skipped=%d first=%d last=%d valid=%d",
             processed, skipped, first, last, *valid_bins_out);

    cJSON_Delete(root);
    return (processed > 0);
}