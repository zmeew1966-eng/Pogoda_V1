#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "lvgl.h"
#include "touch.h"

static const char *TAG = "TOUCH";

#define TOUCH_HOST      SPI3_HOST
#define PIN_T_CS        10
#define PIN_T_IRQ       11
#define PIN_T_CLK       12
#define PIN_T_MOSI      13
#define PIN_T_MISO      14

/* ---- CALIBRATION (adjust for your panel) ---- */
/* Calibration from 4-corner test (raw_x inverted vs screen Y):
 *   raw_x ~3760 at screen TOP, ~300 at screen BOTTOM
 *   raw_y ~3900 at screen LEFT, ~330 at screen RIGHT
 */
#define TOUCH_RAW_X_TOP     3760
#define TOUCH_RAW_X_BOT      300
#define TOUCH_RAW_Y_LEFT    3900
#define TOUCH_RAW_Y_RIGHT    330

#define SCREEN_W            480
#define SCREEN_H            320

/* Set to 1 to log raw x/y on every touch (for calibration). */
    #define TOUCH_CALIBRATE     0

static spi_device_handle_t s_spi;
static lv_indev_t *s_indev;
static int16_t s_touch_y_start = -1;
static bool    s_touch_moved   = false;

static uint16_t xpt2046_read(uint8_t cmd)
{
    uint8_t tx[3] = { cmd, 0, 0 };
    uint8_t rx[3] = { 0 };
    spi_transaction_t t = {
        .length    = 8 * 3,
        .tx_buffer = tx,
        .rx_buffer = rx,
    };
    spi_device_polling_transmit(s_spi, &t);
    return (uint16_t)((((uint16_t)rx[1] << 8) | rx[2]) >> 3) & 0x0FFF;
}

static uint16_t read_avg(uint8_t cmd, int n)
{
    uint32_t s = 0;
    for (int i = 0; i < n; i++) s += xpt2046_read(cmd);
    return (uint16_t)(s / n);
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    if (gpio_get_level(PIN_T_IRQ) != 0) {
        data->state = LV_INDEV_STATE_RELEASED;
        s_touch_y_start = -1;
        s_touch_moved   = false;
        return;
    }

    uint16_t rx = read_avg(0xD0, 4);
    uint16_t ry = read_avg(0x90, 4);

    /* Affine fit v3 (2026-10-15, 5 markers TL/TR/BL/BR/CC):
     *   screen_x =   0.00008172*raw_x - 0.12749*raw_y + 507.43
     *   screen_y = - 0.08656*raw_x   + 0.0011425*raw_y + 332.18
     * Fit residuals <= 2 px on all 5 points. */
    int32_t x = (int32_t)(0.00008172f * (float)rx - 0.12749f   * (float)ry + 507.43f);
    int32_t y = (int32_t)(-0.08656f   * (float)rx + 0.0011425f * (float)ry + 332.18f);

    if (x < 0) x = 0;
    if (x >= SCREEN_W) x = SCREEN_W - 1;
    if (y < 0) y = 0;
    if (y >= SCREEN_H) y = SCREEN_H - 1;

    data->point.x = (lv_coord_t)x;
    /* Натуральный скролл: при drag инвертируем Y, при tap — нет. */
    if (s_touch_y_start < 0) {
        s_touch_y_start = (int16_t)y;
        s_touch_moved   = false;
    } else {
        int16_t dy = (int16_t)y - s_touch_y_start;
        if (dy > 8 || dy < -8) s_touch_moved = true;
    }
    data->point.y = s_touch_moved ? (lv_coord_t)(SCREEN_H - 1 - y) : (lv_coord_t)y;
    data->state = LV_INDEV_STATE_PRESSED;

}

esp_err_t touch_init(void)
{
    spi_bus_config_t bus = {
        .mosi_io_num     = PIN_T_MOSI,
        .miso_io_num     = PIN_T_MISO,
        .sclk_io_num     = PIN_T_CLK,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = 32,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(TOUCH_HOST, &bus, SPI_DMA_DISABLED));

    spi_device_interface_config_t dev = {
        .clock_speed_hz = 1 * 1000 * 1000,
        .mode           = 0,
        .spics_io_num   = PIN_T_CS,
        .queue_size     = 1,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(TOUCH_HOST, &dev, &s_spi));

    gpio_config_t irq_cfg = {
        .pin_bit_mask = (1ULL << PIN_T_IRQ),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&irq_cfg);

    s_indev = lv_indev_create();
    lv_indev_set_type(s_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_indev, touch_read_cb);
    ESP_LOGI(TAG, "XPT2046 initialized (SPI3), LVGL indev registered");
    return ESP_OK;
}
