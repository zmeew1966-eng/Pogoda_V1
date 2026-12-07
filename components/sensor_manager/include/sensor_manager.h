#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "sensor_protocol.h"

#define MAX_SENSORS 8

typedef struct {
    uint8_t id;
    uint8_t mac[6];
    char name[32];
    float temp_aht;
    float humidity;
    float press_mmhg;
    float vbat;
    uint8_t flags;
    uint32_t last_seen; // Время последнего получения в секундах (Unix timestamp)
    bool is_valid;
    uint16_t pending_interval_s; // Ожидающий интервал (0 = нет)
} sensor_state_t;

// Инициализация (загрузка имен из NVS)
void sensor_manager_init(void);

// Обновление данных при получении пакета ESP-NOW
void sensor_manager_update(uint8_t id, const uint8_t* mac, const sensor_data_t* data);

// Получить копию всех состояний датчиков (для LVGL и Web)
// Возвращает количество действительных датчиков
int sensor_manager_get_all(sensor_state_t* out_array);

// Переименовать датчик (сохраняет в NVS)
esp_err_t sensor_manager_rename(uint8_t id, const char* new_name);

// Удалить датчик из белого списка (очищает NVS)
esp_err_t sensor_manager_delete(uint8_t id);

// Управление режимом сопряжения
void sensor_manager_enable_pairing(bool enable);
bool sensor_manager_is_pairing_enabled(void);

// Проверка, известен ли MAC-адрес
bool sensor_manager_is_known_mac(const uint8_t* mac, uint8_t* out_id);
// Добавить датчик в whitelist (память + NVS). Возвращает назначенный ID.
esp_err_t sensor_manager_add(const uint8_t *mac, const char *name_hint, uint8_t *out_id);
void sensor_manager_set_pending_interval(uint8_t id, uint16_t interval_s);
uint16_t sensor_manager_get_pending_interval(uint8_t id);
