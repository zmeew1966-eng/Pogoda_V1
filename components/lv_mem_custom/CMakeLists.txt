idf_component_register(
    SRCS "lv_mem_custom.c"
    INCLUDE_DIRS "include"
    REQUIRES heap
    WHOLE_ARCHIVE
)

# Force linker to keep these symbols even if nothing explicitly references them
# (in some LVGL builds the calls are inlined out of a specific TU; -u guarantees
# they survive linker GC).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_realloc_core")
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_free_core")