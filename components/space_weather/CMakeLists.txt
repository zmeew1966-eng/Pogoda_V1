idf_component_register(
    SRCS "space_weather.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_http_client
        esp-tls
        mbedtls
        espressif__cjson
)