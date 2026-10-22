#include "display.h"
#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_ili9488.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/ledc.h"
void display_set_backlight(uint8_t pct);

static const char *TAG = "DISPLAY";

#define LCD_HOST            SPI2_HOST
#define PIN_LCD_CS          4
#define PIN_LCD_RST         8
#define PIN_LCD_DC          7
#define PIN_LCD_MOSI        5
#define PIN_LCD_SCK         6
#define PIN_LCD_BL          18

#define LCD_H_RES           480
#define LCD_V_RES           320
#define LCD_PIXEL_CLOCK_HZ  (60 * 1000 * 1000)

#define LCD_DRAW_LINES     10
#define LCD_DRAW_BYTES     (LCD_H_RES * LCD_DRAW_LINES * sizeof(uint16_t))  // 15360

static esp_lcd_panel_io_handle_t s_io_handle = NULL;
static esp_lcd_panel_handle_t    s_panel_handle = NULL;
static uint32_t s_flush_count = 0;

static bool lvgl_flush_ready_cb(esp_lcd_panel_io_handle_t panel_io,
                                esp_lcd_panel_io_event_data_t *edata,
                                void *user_ctx) {
    lv_display_t *disp = (lv_display_t *)user_ctx;
    if (disp) lv_display_flush_ready(disp);
    return false;
}

static void lvgl_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)lv_display_get_user_data(disp);

    s_flush_count++;
    if (s_flush_count <= 10 || (s_flush_count % 100) == 0) {
        ESP_LOGI(TAG, "flush #%u area=(%d,%d)-(%d,%d)",
                 (unsigned)s_flush_count,
                 (int)area->x1, (int)area->y1,
                 (int)area->x2, (int)area->y2);
    }

    esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, px_map);
}

esp_err_t display_init(void)
{
    ESP_LOGI(TAG, "Initializing ILI9488 on SPI2...");

    spi_bus_config_t buscfg = {
        .sclk_io_num     = PIN_LCD_SCK,
        .mosi_io_num     = PIN_LCD_MOSI,
        .miso_io_num     = -1,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = LCD_DRAW_BYTES,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num        = PIN_LCD_DC,
        .cs_gpio_num        = PIN_LCD_CS,
        .pclk_hz            = LCD_PIXEL_CLOCK_HZ,
        .lcd_cmd_bits       = 8,
        .lcd_param_bits     = 8,
        .spi_mode           = 0,
        .trans_queue_depth  = 10,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &s_io_handle));

    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num  = PIN_LCD_RST,
        .rgb_ele_order   = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel  = 18,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_ili9488(s_io_handle,
                                              &panel_config,
                                              LCD_DRAW_BYTES,
                                              &s_panel_handle));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel_handle, false));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(s_panel_handle, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel_handle, true, false));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(s_panel_handle, 0, 0));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel_handle, true));

    /* Backlight: LEDC PWM on PIN_LCD_BL (5 kHz, 8-bit) */
    ledc_timer_config_t bl_timer = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num       = LEDC_TIMER_0,
        .freq_hz         = 5000,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&bl_timer));
    ledc_channel_config_t bl_chan = {
        .gpio_num   = PIN_LCD_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = LEDC_CHANNEL_0,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = LEDC_TIMER_0,
        .duty       = 0,
        .hpoint     = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&bl_chan));
    display_set_backlight(50);

    lv_display_t *disp = lv_display_create(LCD_H_RES, LCD_V_RES);
    lv_display_set_flush_cb(disp, lvgl_flush_cb);

    esp_lcd_panel_io_callbacks_t io_cbs = {
        .on_color_trans_done = lvgl_flush_ready_cb,
    };
    ESP_ERROR_CHECK(esp_lcd_panel_io_register_event_callbacks(s_io_handle, &io_cbs, disp));
    lv_display_set_user_data(disp, s_panel_handle);

    size_t buf_size = LCD_H_RES * LCD_DRAW_LINES * sizeof(lv_color_t);
    lv_color_t *buf1 = heap_caps_malloc(buf_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    
    lv_color_t *buf2 = heap_caps_malloc(buf_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);

    if (!buf1 || !buf2) {
        ESP_LOGE("DISPLAY", "Failed to allocate LVGL draw buffers in Internal RAM!");
    }
    if (!buf1 || !buf2) return ESP_ERR_NO_MEM;

    lv_display_set_buffers(disp, buf1, buf2, buf_size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_default(disp);

    ESP_LOGI(TAG, "ILI9488 ready");
    return ESP_OK;
}

esp_lcd_panel_handle_t display_get_panel_handle(void)
{
    return s_panel_handle;
}

void display_set_backlight(uint8_t pct)
{
    if (pct > 100) pct = 100;
    uint32_t duty = (255u * (uint32_t)pct) / 100u;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}
