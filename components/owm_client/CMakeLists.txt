idf_component_register(
    SRCS "owm_client.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_http_client
        esp-tls
        mbedtls
        espressif__cjson
)