#pragma once
#include <stdbool.h>
#include <time.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XRAY_BUCKETS  576   /* 48 ч / 5 мин */
#define XRAY_SCALE    100   /* log10(flux) * 100 */
#define XRAY_EMPTY    INT32_MIN

/* Скачивает xray_RAL5.json и сразу раскладывает в 5-минутные слоты.
 * buckets_out: int32_t[XRAY_BUCKETS], заполняется значениями или XRAY_EMPTY
 * t_start_out: Unix-время buckets_out[0] (из stime JSON)
 * valid_bins_out: индекс последнего валидного слота + 1 (0..XRAY_BUCKETS)
 * tz_out: часовой сдвиг источника (например, 3 для UTC+03)
 * Возвращает true при успехе. */
bool xray_client_fetch(int32_t *buckets_out, time_t *t_start_out, int *valid_bins_out, int *tz_out);

#ifdef __cplusplus
}
#endif