#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define STORE_MAX_STATIONS   24
#define STORE_NAME_LEN       64
#define STORE_URL_LEN        256

esp_err_t station_store_init(void);
esp_err_t station_store_save(void);

int station_store_get_count(void);
const char* station_store_get_name(int index);
const char* station_store_get_url(int index);

esp_err_t station_store_add(const char *name, const char *url);
esp_err_t station_store_remove(int index);
esp_err_t station_store_update(int index, const char *name, const char *url);
esp_err_t station_store_move(int from_idx, int to_idx);
esp_err_t station_store_clear(void);
esp_err_t station_store_reset_defaults(void);

#ifdef __cplusplus
}
#endif