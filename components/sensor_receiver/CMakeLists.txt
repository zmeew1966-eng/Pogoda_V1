idf_component_register(
    SRCS "sensor_receiver.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_wifi nvs_flash
 sensor_manager)
