#pragma once
#include <stdbool.h>
#include <time.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XRAY_MAX_POINTS 2048
#define XRAY_SCALE 100  /* log10(flux) * 100 */

bool xray_client_fetch(int32_t *log_flux_out, time_t *timestamps_out, int *count_out, time_t *t_start_out, int *tz_out);

#ifdef __cplusplus
}
#endif