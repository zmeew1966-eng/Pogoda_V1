idf_component_register(
    SRCS "Pogoda_V1.c"
    INCLUDE_DIRS "."
    REQUIRES alert_client
        display
        touch
        ui
        audio_player
        lvgl__lvgl
        wifi_manager
        owm_client
        nvs_flash
        web_server
        mdns
        space_weather
        sensor_receiver
 sensor_manager)