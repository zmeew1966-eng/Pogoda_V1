#include "city_list.h"
#include <string.h>
static const city_entry_t s_cities[] = {
    {"\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2\xD0\xB0", 55.75f, 37.61f, "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2"}, 
};
int city_count(void) { return sizeof(s_cities)/sizeof(s_cities[0]); }
const city_entry_t *city_get(int idx) { return (idx >= 0 && idx < city_count()) ? &s_cities[idx] : 0; }
int city_find_by_name(const char *n) { for(int i=0;i<city_count();i++) if(!strcmp(s_cities[i].name_ru,n)) return i; return -1; }
