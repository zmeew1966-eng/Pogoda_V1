// LVGL 9.x custom memory backend — route all LVGL heap to PSRAM.
//
// When LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM, LVGL excludes its builtin
// lv_mem.c and expects the application to provide the full API declared in
// src/misc/lv_mem.h (under that #if):
//
//   void            lv_mem_init(void);
//   void            lv_mem_deinit(void);
//   lv_mem_pool_t   lv_mem_add_pool(void *mem, size_t bytes);
//   void            lv_mem_remove_pool(lv_mem_pool_t pool);
//   void           *lv_malloc_core(size_t size);
//   void           *lv_realloc_core(void *p, size_t new_size);
//   void            lv_free_core(void *p);
//   void            lv_mem_monitor_core(lv_mem_monitor_t *mon_p);
//   lv_result_t     lv_mem_test_core(void);
//
// We avoid including lv_mem.h on purpose: signatures match at C-ABI level
// (void* for lv_mem_pool_t, int for lv_result_t), and we don't want LVGL
// as an include dependency of this component (keeps it standalone).
#include <stddef.h>
#include "esp_heap_caps.h"

void lv_mem_init(void)   { /* ESP-IDF heap already initialised */ }
void lv_mem_deinit(void) { }

void *lv_malloc_core(size_t size)
{
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
}

void *lv_realloc_core(void *ptr, size_t new_size)
{
    return heap_caps_realloc(ptr, new_size, MALLOC_CAP_SPIRAM);
}

void lv_free_core(void *ptr)
{
    heap_caps_free(ptr);
}

/* Pools are not used in custom mode. Stubs satisfy the linker if any
 * LVGL source references them (unlikely, but cheap to provide). */
void *lv_mem_add_pool(void *mem, size_t bytes) { (void)mem; (void)bytes; return NULL; }
void  lv_mem_remove_pool(void *pool)           { (void)pool; }

/* Diagnostics — not called unless LV_USE_MEM_MONITOR / LV_USE_ASSERT_MALLOC
 * are enabled in sdkconfig. Our project has both off, but stubs keep the
 * linker quiet if anything ever pulls them in. */
void lv_mem_monitor_core(void *mon_p) { (void)mon_p; }
int  lv_mem_test_core(void)           { return 0; /* LV_RESULT_OK */ }