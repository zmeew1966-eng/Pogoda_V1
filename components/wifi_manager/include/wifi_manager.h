#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Init WiFi in STA mode and block until connected (or fail after retries).
 * Requires NVS to be initialized (call nvs_flash_init() in main first). */
esp_err_t wifi_manager_init(void);

bool   wifi_manager_is_connected(void);
bool   wifi_manager_has_credentials(void);
int8_t wifi_manager_get_rssi(void);

#ifdef __cplusplus
}
#endif

#include <esp_err.h>
#include <stdbool.h>

/* ===== Scan / connection API (Pogoda_V1 additions) ===== */
#define WIFI_MAX_SCAN 20

typedef struct {
    char   ssid[33];
    int8_t rssi;
    bool   secure;
} wifi_scan_result_t;

esp_err_t   wifi_manager_scan(wifi_scan_result_t *out, uint16_t max, uint16_t *count);
const char *wifi_manager_get_connected_ssid(void);
esp_err_t   wifi_manager_connect(const char *ssid, const char *password);
esp_err_t   wifi_manager_forget(void);
