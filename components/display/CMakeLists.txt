idf_component_register(
    SRCS "display.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_lcd
        esp_driver_spi
        esp_driver_gpio
        lvgl__lvgl
        atanisoft__esp_lcd_ili9488
        freertos
)
