#pragma once
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

void sensor_receiver_init(void);
void sensor_receiver_start_pairing(void); // Вызывать при нажатии на тач или веб-кнопку

#ifdef __cplusplus
}
#endif
esp_err_t sensor_receiver_send_reset(const uint8_t *target_mac);

esp_err_t sensor_receiver_send_set_interval(const uint8_t *target_mac, uint16_t interval_s);
