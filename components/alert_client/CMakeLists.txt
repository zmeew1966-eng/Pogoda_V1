idf_component_register(
    SRCS "alert_client.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_client nvs_flash mbedtls
)