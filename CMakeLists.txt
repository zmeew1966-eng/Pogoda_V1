# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(Pogoda_V1)
idf_build_set_property(LINK_COMPONENTS "lv_mem_custom" APPEND)
# ============================================================
# WORKAROUND: GCC 15.2.0 ICE (internal compiler error) при сборке
# esp_lcd_panel_rgb.c — "during RTL pass: ira ... Segmentation fault"
# Принудительно -O0 для этого файла.
# ============================================================
set_source_files_properties(
    "${IDF_PATH}/components/esp_lcd/rgb/esp_lcd_panel_rgb.c"
    PROPERTIES COMPILE_OPTIONS "-O0"
)
