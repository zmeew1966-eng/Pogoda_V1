#pragma once
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Запускает HTTP-сервер для управления списком радиостанций.
 * Открывать в браузере: http://<IP_УСТРОЙСТВА>/
 *
 * Сервер создаёт свою FreeRTOS-задачу с internal-стеком (по умолчанию),
 * поэтому вызовы NVS внутри обработчиков БЕЗОПАСНЫ (нет assert'а
 * spi_flash_disable_interrupts_caches, который срабатывает для стеков в PSRAM).
 *
 * Перед вызовом желательно, чтобы Wi-Fi был подключён (esp_netif запущен).
 * station_store_init() вызывается внутри автоматически.
 */
esp_err_t web_server_start(void);

/* Останавливает сервер (опционально). */
void web_server_stop(void);

#ifdef __cplusplus
}
#endif