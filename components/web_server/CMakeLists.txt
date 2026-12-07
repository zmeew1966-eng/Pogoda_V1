idf_component_register(
    SRCS "web_server.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_http_server
        espressif__cjson
        station_store
        ui
        lvgl__lvgl
        audio_player
 sensor_manager sensor_receiver)