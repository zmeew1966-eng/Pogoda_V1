idf_component_register(
    SRCS
        "ui.c"
        "ui_kp.c" "ui_alerts.c" "ui_chart.c"
        "ui_space_buri.c" "ui_space_month.c" "ui_space_sun.c"
        "ui_aqi.c"
        "ui_radio.c"
        "ui_brightness.c"
        "city_list.c"
        "ui_city_picker.c"
        "fonts/fa_solid_16.c"
        "fonts/fa_solid_24.c"
        "fonts/fa_solid_28.c"
        "fonts/fa_solid_40.c"
        "fonts/fa_solid_48.c"
        "fonts/montserrat_12.c"
        "fonts/montserrat_14.c"
        "fonts/montserrat_16.c"
        "fonts/montserrat_18.c"
        "fonts/montserrat_20.c"
        "fonts/montserrat_24.c"
        "fonts/montserrat_28.c"
        "fonts/montserrat_32.c"
        "fonts/montserrat_40.c"
        "fonts/montserrat_48.c"
        "fonts/montserrat_bold_48.c"
        "fonts/montserrat_bold_80.c"
        "fonts/jetbrains_mono_14.c"
        "fonts/jetbrains_mono_18.c"
        "fonts/jetbrains_mono_24.c"
    INCLUDE_DIRS "include" "."
    REQUIRES alert_client
        space_weather xray_client
        station_store lvgl__lvgl
        wifi_manager esp_wifi
        owm_client
        audio_player
        nvs_flash
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
