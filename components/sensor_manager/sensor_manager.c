#include "sensor_manager.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

#define TAG "SENSOR_MGR"
#define NVS_NAMESPACE "whitelist"

typedef struct {
    uint8_t mac[6];
    uint8_t sensor_id;
    char name[32];
    bool is_used;
} nvs_sensor_entry_t;

static sensor_state_t g_states[MAX_SENSORS] = {0};
static portMUX_TYPE g_mutex = portMUX_INITIALIZER_UNLOCKED;
static bool g_pairing_mode = false;

static void load_from_nvs(void) {
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        nvs_sensor_entry_t entries[MAX_SENSORS] = {0};
        size_t sz = sizeof(entries);
        if (nvs_get_blob(nvs, "list", entries, &sz) == ESP_OK) {
            portENTER_CRITICAL(&g_mutex);
            for (int i = 0; i < MAX_SENSORS; i++) {
                if (entries[i].is_used) {
                    g_states[i].id = entries[i].sensor_id;
                    memcpy(g_states[i].mac, entries[i].mac, 6);
                    strncpy(g_states[i].name, entries[i].name, sizeof(g_states[i].name) - 1);
                    g_states[i].is_valid = true;
                    g_states[i].last_seen = 0; // Будет обновлено при первом пакете
                }
            }
            portEXIT_CRITICAL(&g_mutex);
            ESP_LOGI(TAG, "Loaded %d sensors from NVS", MAX_SENSORS);
        }
        nvs_close(nvs);
    } else {
        ESP_LOGW(TAG, "NVS namespace '%s' not found or empty", NVS_NAMESPACE);
    }
}

void sensor_manager_init(void) {
    load_from_nvs();
}

void sensor_manager_update(uint8_t id, const uint8_t* mac, const sensor_data_t* data) {
    portENTER_CRITICAL(&g_mutex);
    int slot = -1;
    for (int i = 0; i < MAX_SENSORS; i++) {
        if (g_states[i].is_valid && g_states[i].id == id && memcmp(g_states[i].mac, mac, 6) == 0) {
            slot = i;
            break;
        }
    }
    
    if (slot != -1) {
        g_states[slot].temp_aht = data->temp_aht;
        g_states[slot].humidity = data->humidity;
        g_states[slot].press_mmhg = data->press_mmhg;
        g_states[slot].vbat = data->vbat;
        g_states[slot].flags = data->flags;
        g_states[slot].last_seen = (uint32_t)(esp_timer_get_time() / 1000000ULL);
    }
    portEXIT_CRITICAL(&g_mutex);
}

int sensor_manager_get_all(sensor_state_t* out_array) {
    int count = 0;
    portENTER_CRITICAL(&g_mutex);
    for (int i = 0; i < MAX_SENSORS; i++) {
        if (g_states[i].is_valid) {
            out_array[count++] = g_states[i];
        }
    }
    portEXIT_CRITICAL(&g_mutex);
    return count;
}

bool sensor_manager_is_known_mac(const uint8_t* mac, uint8_t* out_id) {
    bool found = false;
    portENTER_CRITICAL(&g_mutex);
    for (int i = 0; i < MAX_SENSORS; i++) {
        if (g_states[i].is_valid && memcmp(g_states[i].mac, mac, 6) == 0) {
            *out_id = g_states[i].id;
            found = true;
            break;
        }
    }
    portEXIT_CRITICAL(&g_mutex);
    return found;
}

static esp_err_t save_to_nvs(void) {
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;

    nvs_sensor_entry_t entries[MAX_SENSORS] = {0};
    portENTER_CRITICAL(&g_mutex);
    for (int i = 0; i < MAX_SENSORS; i++) {
        if (g_states[i].is_valid) {
            entries[i].sensor_id = g_states[i].id;
            memcpy(entries[i].mac, g_states[i].mac, 6);
            strncpy(entries[i].name, g_states[i].name, sizeof(entries[i].name) - 1);
            entries[i].is_used = true;
        }
    }
    portEXIT_CRITICAL(&g_mutex);

    err = nvs_set_blob(nvs, "list", entries, sizeof(entries));
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

esp_err_t sensor_manager_rename(uint8_t id, const char* new_name) {
    esp_err_t err = ESP_ERR_NOT_FOUND;
    portENTER_CRITICAL(&g_mutex);
    for (int i = 0; i < MAX_SENSORS; i++) {
        if (g_states[i].is_valid && g_states[i].id == id) {
            strncpy(g_states[i].name, new_name, sizeof(g_states[i].name) - 1);
            err = ESP_OK;
            break;
        }
    }
    portEXIT_CRITICAL(&g_mutex);
    
    if (err == ESP_OK) {
        err = save_to_nvs();
        if (err == ESP_OK) ESP_LOGI(TAG, "Renamed sensor ID %d to '%s'", id, new_name);
    }
    return err;
}

esp_err_t sensor_manager_delete(uint8_t id) {
    esp_err_t err = ESP_ERR_NOT_FOUND;
    portENTER_CRITICAL(&g_mutex);
    for (int i = 0; i < MAX_SENSORS; i++) {
        if (g_states[i].is_valid && g_states[i].id == id) {
            memset(&g_states[i], 0, sizeof(sensor_state_t));
            err = ESP_OK;
            break;
        }
    }
    portEXIT_CRITICAL(&g_mutex);

    if (err == ESP_OK) {
        err = save_to_nvs();
        if (err == ESP_OK) ESP_LOGI(TAG, "Deleted sensor ID %d", id);
    }
    return err;
}

void sensor_manager_enable_pairing(bool enable) {
    g_pairing_mode = enable;
    ESP_LOGI(TAG, "Pairing mode: %s", enable ? "ENABLED (60s)" : "DISABLED");
    // В реальной системе здесь можно запустить esp_timer для авто-выключения через 60 сек
}

bool sensor_manager_is_pairing_enabled(void) {
    return g_pairing_mode;
}
esp_err_t sensor_manager_add(const uint8_t *mac, const char *name_hint, uint8_t *out_id) {
    int slot = -1;
    portENTER_CRITICAL(&g_mutex);
    // уже известен?
    for (int i = 0; i < MAX_SENSORS; i++) {
        if (g_states[i].is_valid && memcmp(g_states[i].mac, mac, 6) == 0) {
            slot = i; break;
        }
    }
    // свободный слот
    if (slot == -1) {
        for (int i = 0; i < MAX_SENSORS; i++) {
            if (!g_states[i].is_valid) { slot = i; break; }
        }
    }
    if (slot == -1) { portEXIT_CRITICAL(&g_mutex); return ESP_ERR_NOT_FOUND; }

    g_states[slot].id = (uint8_t)(slot + 1);
    memcpy(g_states[slot].mac, mac, 6);
    if (name_hint && name_hint[0]) {
        strncpy(g_states[slot].name, name_hint, sizeof(g_states[slot].name) - 1);
    } else {
        snprintf(g_states[slot].name, sizeof(g_states[slot].name),
                 "Sensor_%02X%02X", mac[4], mac[5]);
    }
    g_states[slot].is_valid  = true;
    g_states[slot].last_seen = 0;
    if (out_id) *out_id = g_states[slot].id;
    portEXIT_CRITICAL(&g_mutex);

    save_to_nvs();
    ESP_LOGI(TAG, "Added sensor ID=%d MAC=%02X:%02X:%02X:%02X:%02X:%02X",
             g_states[slot].id, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return ESP_OK;
}



void sensor_manager_set_pending_interval(uint8_t id, uint16_t interval_s) {
    sensor_state_t st[MAX_SENSORS];
    int cnt = sensor_manager_get_all(st);
    for(int i=0; i<cnt; i++) {
        if(st[i].id == id) { st[i].pending_interval_s = interval_s; break; }
    }
}
uint16_t sensor_manager_get_pending_interval(uint8_t id) {
    sensor_state_t st[MAX_SENSORS];
    int cnt = sensor_manager_get_all(st);
    for(int i=0; i<cnt; i++) {
        if(st[i].id == id) return st[i].pending_interval_s;
    }
    return 0;
}