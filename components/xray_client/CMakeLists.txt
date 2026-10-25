idf_component_register(
    SRCS "xray_client.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_client
    PRIV_REQUIRES mbedtls
)