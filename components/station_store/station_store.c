#include "station_store.h"
#include <string.h>
#include <stdlib.h>
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "STORE";
static const char *NVS_NS = "stations";
static const char *NVS_KEY_COUNT = "count";
static const char *NVS_KEY_DATA  = "data";

typedef struct {
    char name[STORE_NAME_LEN];
    char url[STORE_URL_LEN];
} packed_t;

typedef struct {
    const char *name;
    const char *url;
} def_t;

static const def_t s_defaults[] = {
    { "MANGORADIO",       "https://mangoradio.stream.laut.fm/mangoradio" },
    { "Classic Vinyl HD", "https://icecast.walmradio.com:8443/classic" },
    { "WALM HD",          "https://icecast.walmradio.com:8443/walm" },
    { "WALM - OTR",       "https://icecast.walmradio.com:8443/otr" },
    { "Adroit Jazz",      "https://icecast.walmradio.com:8443/jazz" },
    { "Christmas Vinyl",  "https://icecast.walmradio.com:8443/christmas" },
    { "NPO Radio 4 AAC", "http://icecast.omroep.nl/radio4-bb-aac" },
    { "NPO 3FM AAC",     "http://icecast.omroep.nl/3fm-bb-aac" },
    { "101 Smooth Jazz",  "http://jking.cdnstream1.com/b22139_128mp3" },
    { "BBC World",        "http://stream.live.vc.bbcmedia.co.uk/bbc_world_service" },
    { "REYFM",            "https://listen.reyfm.de/original_192kbps.mp3" },
    { "Dance Wave",       "https://dancewave.online/dance.mp3" },
    { "RMC FR",           "https://audio.bfmtv.com/rmcradio_128.mp3" },
};
#define N_DEFAULTS (int)(sizeof(s_defaults) / sizeof(s_defaults[0]))

static char s_names[STORE_MAX_STATIONS][STORE_NAME_LEN];
static char s_urls[STORE_MAX_STATIONS][STORE_URL_LEN];
static int s_count = 0;
static SemaphoreHandle_t s_mtx = NULL;

static void seed_locked(void) {
    s_count = 0;
    for (int i = 0; i < N_DEFAULTS && i < STORE_MAX_STATIONS; i++) {
        strncpy(s_names[i], s_defaults[i].name, STORE_NAME_LEN - 1);
        s_names[i][STORE_NAME_LEN - 1] = 0;
        strncpy(s_urls[i], s_defaults[i].url, STORE_URL_LEN - 1);
        s_urls[i][STORE_URL_LEN - 1] = 0;
        s_count++;
    }
}

static esp_err_t save_locked(void) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    if (s_count == 0) {
        err = nvs_set_i32(h, NVS_KEY_COUNT, 0);
        if (err == ESP_OK) {
            esp_err_t e2 = nvs_erase_key(h, NVS_KEY_DATA);
            if (e2 == ESP_ERR_NVS_NOT_FOUND || e2 == ESP_OK) e2 = ESP_OK;
            err = e2;
        }
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
        return err;
    }

    size_t sz = sizeof(packed_t) * s_count;
    packed_t *tmp = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM);
    if (!tmp) { nvs_close(h); return ESP_ERR_NO_MEM; }
    for (int i = 0; i < s_count; i++) {
        memcpy(tmp[i].name, s_names[i], STORE_NAME_LEN);
        tmp[i].name[STORE_NAME_LEN - 1] = 0;
        memcpy(tmp[i].url,  s_urls[i],  STORE_URL_LEN);
        tmp[i].url[STORE_URL_LEN - 1] = 0;
    }

    err = nvs_set_i32(h, NVS_KEY_COUNT, s_count);
    if (err == ESP_OK) err = nvs_set_blob(h, NVS_KEY_DATA, tmp, sz);
    if (err == ESP_OK) err = nvs_commit(h);
    free(tmp);
    nvs_close(h);
    return err;
}

esp_err_t station_store_init(void) {
    if (!s_mtx) {
        s_mtx = xSemaphoreCreateMutex();
        if (!s_mtx) return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(s_mtx, portMAX_DELAY);

    bool loaded = false;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err == ESP_OK) {
        int32_t cnt = -1;
        if (nvs_get_i32(h, NVS_KEY_COUNT, &cnt) == ESP_OK && cnt >= 0 && cnt <= STORE_MAX_STATIONS) {
            if (cnt == 0) {
                s_count = 0;
                loaded = true;
            } else {
                size_t sz = sizeof(packed_t) * cnt;
                packed_t *tmp = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM);
                if (tmp) {
                    if (nvs_get_blob(h, NVS_KEY_DATA, tmp, &sz) == ESP_OK) {
                        int got = (int)(sz / sizeof(packed_t));
                        if (got > STORE_MAX_STATIONS) got = STORE_MAX_STATIONS;
                        s_count = got;
                        for (int i = 0; i < s_count; i++) {
                            strncpy(s_names[i], tmp[i].name, STORE_NAME_LEN - 1);
                            s_names[i][STORE_NAME_LEN - 1] = 0;
                            strncpy(s_urls[i], tmp[i].url, STORE_URL_LEN - 1);
                            s_urls[i][STORE_URL_LEN - 1] = 0;
                        }
                        loaded = true;
                    }
                    free(tmp);
                }
            }
        }
        nvs_close(h);
    }

    if (!loaded) {
        seed_locked();
        save_locked();
        ESP_LOGI(TAG, "Seeded %d default stations", s_count);
    } else {
        ESP_LOGI(TAG, "Loaded %d stations from NVS", s_count);
    }

    xSemaphoreGive(s_mtx);
    return ESP_OK;
}

esp_err_t station_store_save(void) {
    if (!s_mtx) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    esp_err_t err = save_locked();
    xSemaphoreGive(s_mtx);
    return err;
}

int station_store_get_count(void) {
    return s_count;
}

const char* station_store_get_name(int index) {
    if (index < 0 || index >= s_count) return NULL;
    return s_names[index];
}

const char* station_store_get_url(int index) {
    if (index < 0 || index >= s_count) return NULL;
    return s_urls[index];
}

esp_err_t station_store_add(const char *name, const char *url) {
    if (!name || !url || !name[0] || !url[0]) return ESP_ERR_INVALID_ARG;
    if (!s_mtx) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_mtx, portMAX_DELAY);

    for (int i = 0; i < s_count; i++) {
        if (strncmp(s_urls[i], url, STORE_URL_LEN - 1) == 0) {
            strncpy(s_names[i], name, STORE_NAME_LEN - 1);
            s_names[i][STORE_NAME_LEN - 1] = 0;
            esp_err_t e = save_locked();
            xSemaphoreGive(s_mtx);
            return e;
        }
    }

    if (s_count >= STORE_MAX_STATIONS) {
        xSemaphoreGive(s_mtx);
        return ESP_ERR_NO_MEM;
    }

    strncpy(s_names[s_count], name, STORE_NAME_LEN - 1);
    s_names[s_count][STORE_NAME_LEN - 1] = 0;
    strncpy(s_urls[s_count], url, STORE_URL_LEN - 1);
    s_urls[s_count][STORE_URL_LEN - 1] = 0;
    s_count++;
    esp_err_t e = save_locked();
    xSemaphoreGive(s_mtx);
    return e;
}

esp_err_t station_store_remove(int index) {
    if (index < 0 || index >= s_count) return ESP_ERR_INVALID_ARG;
    if (!s_mtx) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_mtx, portMAX_DELAY);

    for (int i = index; i < s_count - 1; i++) {
        memcpy(s_names[i], s_names[i + 1], STORE_NAME_LEN);
        memcpy(s_urls[i],  s_urls[i + 1],  STORE_URL_LEN);
    }
    s_count--;
    esp_err_t e = save_locked();
    xSemaphoreGive(s_mtx);
    return e;
}

esp_err_t station_store_update(int index, const char *name, const char *url) {
    if (!name || !url || !name[0] || !url[0]) return ESP_ERR_INVALID_ARG;
    if (index < 0 || index >= s_count) return ESP_ERR_INVALID_ARG;
    if (!s_mtx) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_mtx, portMAX_DELAY);

    /* Reject duplicate URL (excluding self) */
    for (int i = 0; i < s_count; i++) {
        if (i == index) continue;
        if (strncmp(s_urls[i], url, STORE_URL_LEN - 1) == 0) {
            xSemaphoreGive(s_mtx);
            return ESP_ERR_INVALID_STATE;
        }
    }

    strncpy(s_names[index], name, STORE_NAME_LEN - 1);
    s_names[index][STORE_NAME_LEN - 1] = 0;
    strncpy(s_urls[index], url, STORE_URL_LEN - 1);
    s_urls[index][STORE_URL_LEN - 1] = 0;

    esp_err_t e = save_locked();
    xSemaphoreGive(s_mtx);
    return e;
}
esp_err_t station_store_move(int from_idx, int to_idx) {
    if (from_idx < 0 || from_idx >= s_count) return ESP_ERR_INVALID_ARG;
    if (to_idx < 0 || to_idx >= s_count) return ESP_ERR_INVALID_ARG;
    if (from_idx == to_idx) return ESP_OK;
    if (!s_mtx) return ESP_ERR_INVALID_STATE;
    
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    
    char tmp_name[STORE_NAME_LEN];
    char tmp_url[STORE_URL_LEN];
    
    memcpy(tmp_name, s_names[from_idx], STORE_NAME_LEN);
    memcpy(tmp_url, s_urls[from_idx], STORE_URL_LEN);
    
    memcpy(s_names[from_idx], s_names[to_idx], STORE_NAME_LEN);
    memcpy(s_urls[from_idx], s_urls[to_idx], STORE_URL_LEN);
    
    memcpy(s_names[to_idx], tmp_name, STORE_NAME_LEN);
    memcpy(s_urls[to_idx], tmp_url, STORE_URL_LEN);
    
    esp_err_t e = save_locked();
    xSemaphoreGive(s_mtx);
    return e;
}

esp_err_t station_store_clear(void) {
    if (!s_mtx) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    s_count = 0;
    esp_err_t e = save_locked();
    xSemaphoreGive(s_mtx);
    return e;
}

esp_err_t station_store_reset_defaults(void) {
    if (!s_mtx) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    seed_locked();
    esp_err_t e = save_locked();
    xSemaphoreGive(s_mtx);
    return e;
}