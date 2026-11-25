#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    const char *name_ru;
    float lat;
    float lon;
    const char *alert_region_ru;
} city_entry_t;
int city_count(void);
const city_entry_t *city_get(int idx);
int city_find_by_name(const char *name_ru);
#ifdef __cplusplus
}
#endif
