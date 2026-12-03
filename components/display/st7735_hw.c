#include "roundlcd.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <string.h>

// Waveshare ESP32-S3-Touch-LCD-1.47 (JD9853 / ST7789-compatible 172x320)
#define PIN_LCD_SCLK  38
#define PIN_LCD_MOSI  39
#define PIN_LCD_CS    21
#define PIN_LCD_DC    45
#define PIN_LCD_RST   40
#define PIN_LCD_BL    46

#define LCD_W         172
#define LCD_H         320
#define LCD_OFF_X     34
#define LCD_OFF_Y     0
#define OUT_SIZE      172
#define VIEW_X        LCD_OFF_X
#define VIEW_Y        (LCD_OFF_Y + (LCD_H - OUT_SIZE) / 2)

static const char *TAG = "lcd_147_hw";
static spi_device_handle_t s_spi = NULL;

static void lcd_cmd(uint8_t cmd) {
    gpio_set_level(PIN_LCD_DC, 0);
    spi_transaction_t t = { .length = 8, .tx_buffer = &cmd };
    spi_device_polling_transmit(s_spi, &t);
}

static void lcd_data(const void *data, size_t len) {
    if (len == 0) return;
    gpio_set_level(PIN_LCD_DC, 1);
    spi_transaction_t t = { .length = len * 8, .tx_buffer = data };
    spi_device_polling_transmit(s_spi, &t);
}

static void lcd_data_u8(uint8_t v) {
    lcd_data(&v, 1);
}

static void set_addr_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    uint8_t caset[4] = { (uint8_t)(x0 >> 8), (uint8_t)(x0 & 0xFF), (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xFF) };
    uint8_t raset[4] = { (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xFF), (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xFF) };
    lcd_cmd(0x2A); lcd_data(caset, 4);
    lcd_cmd(0x2B); lcd_data(raset, 4);
    lcd_cmd(0x2C);
}

int rl_hw_init(void) {
    if (s_spi != NULL) return 0;

    gpio_config_t io_cfg = {
        .pin_bit_mask = (1ULL << PIN_LCD_DC) | (1ULL << PIN_LCD_RST) | (1ULL << PIN_LCD_BL),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io_cfg);
    gpio_set_level(PIN_LCD_BL, 1); // Turn backlight ON

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_LCD_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_W * LCD_H * sizeof(uint16_t),
    };
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_initialize failed: %s", esp_err_to_name(err));
        return -1;
    }

    spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = 20 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = PIN_LCD_CS,
        .queue_size = 4,
    };
    err = spi_bus_add_device(SPI2_HOST, &dev_cfg, &s_spi);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_add_device failed: %s", esp_err_to_name(err));
        return -2;
    }

    // Hardware reset
    gpio_set_level(PIN_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    // JD9853 / ST7789-compatible init for 172x320 IPS
    lcd_cmd(0x01); // SWRESET
    vTaskDelay(pdMS_TO_TICKS(150));
    lcd_cmd(0x11); // SLPOUT
    vTaskDelay(pdMS_TO_TICKS(120));

    lcd_cmd(0x36); lcd_data_u8(0x40); // MADCTL: MX=1 (un-mirrored portrait 172x320)
    lcd_cmd(0x3A); lcd_data_u8(0x05); // COLMOD: 16-bit RGB565
    lcd_cmd(0x21); // INVON (IPS panel)
    lcd_cmd(0x13); // NORON
    vTaskDelay(pdMS_TO_TICKS(10));
    lcd_cmd(0x29); // DISPON
    vTaskDelay(pdMS_TO_TICKS(100));

    // Clear full 172x320 panel to dark background
    uint16_t bg[LCD_W];
    for (int i = 0; i < LCD_W; i++) bg[i] = RL_BG;
    set_addr_window(LCD_OFF_X, LCD_OFF_Y, LCD_OFF_X + LCD_W - 1, LCD_OFF_Y + LCD_H - 1);
    for (int y = 0; y < LCD_H; y++) {
        lcd_data(bg, sizeof(bg));
    }

    ESP_LOGI(TAG, "Waveshare 1.47 LCD initialized (CS=%d DC=%d RST=%d MOSI=%d SCLK=%d BL=%d)",
             PIN_LCD_CS, PIN_LCD_DC, PIN_LCD_RST, PIN_LCD_MOSI, PIN_LCD_SCLK, PIN_LCD_BL);
    return 0;
}

uint16_t *rl_hw_alloc(void) {
    size_t bytes = (size_t)RL_W * RL_H * sizeof(uint16_t);
    uint16_t *fb = (uint16_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!fb) fb = (uint16_t *)malloc(bytes);
    return fb;
}

void rl_hw_set_madctl(uint8_t val) {
    if (!s_spi) return;
    lcd_cmd(0x36);
    lcd_data_u8(val);
}

void rl_hw_flush(const uint16_t *fb) {
    if (!s_spi || !fb) return;

    // Native 1:1 172x320 flush (zero downscaling -> razor-sharp text)
    set_addr_window(LCD_OFF_X, LCD_OFF_Y, LCD_OFF_X + LCD_W - 1, LCD_OFF_Y + LCD_H - 1);
    const int chunk_rows = 16;
    for (int y = 0; y < LCD_H; y += chunk_rows) {
        int rows = (y + chunk_rows <= LCD_H) ? chunk_rows : (LCD_H - y);
        lcd_data(fb + (size_t)y * LCD_W, (size_t)rows * LCD_W * sizeof(uint16_t));
    }
}
