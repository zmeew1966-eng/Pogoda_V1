idf_component_register(
    SRCS "audio_player.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_http_client
        esp_driver_i2s
        esp_driver_gpio
        esp_timer
        mbedtls
        nvs_flash
        chmorgan__esp-libhelix-mp3
        esp_audio_codec
        espressif__esp_audio_effects
)