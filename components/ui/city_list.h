#ifndef CITY_LIST_H
#define CITY_LIST_H

#include <stdint.h>

typedef struct {
    const char *full_name;      // Полное имя (для логов, NVS и geo_detect сопоставления)
    const char *short_name;     // Короткое имя (для UI, чтобы не наезжало на круг оповещений). Если NULL, используется full_name.
    float lat;
    float lon;
    const char *alert_region;   // Строка для сопоставления с рассылкой МЧС (CAP)
} city_t;

// Возвращает общее количество городов в списке
int city_get_count(void);

// Находит индекс города по полному или короткому имени (регистрозависимо, точное совпадение)
int city_find_by_name(const char *name);

// Возвращает короткое имя для отображения, или полное, если короткого нет
const char *city_get_display_name(int idx);


static inline const char *city_get_name(const city_t *c) {
    if (!c) return NULL;
    if (c->short_name && c->short_name[0] != '\0') return c->short_name;
    return c->full_name;
}

const city_t *city_get(int idx);
#endif // CITY_LIST_H