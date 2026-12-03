#include "roundlcd.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <string.h>

// ST7735 TFT Display Pins (matching pins_config.h)
#define PIN_TFT_CS    47
#define PIN_TFT_DC    14
#define PIN_TFT_RST   21
#define PIN_TFT_MOSI  38
#define PIN_TFT_SCLK  39

#define TFT_W         160
#define TFT_H         128
#define OUT_SIZE      128
#define X_OFF         ((TFT_W - OUT_SIZE) / 2)
#define Y_OFF         0

static const char *TAG = "st7735_hw";
static spi_device_handle_t s_spi = NULL;

static void lcd_cmd(uint8_t cmd) {
    gpio_set_level(PIN_TFT_DC, 0);
    spi_transaction_t t = { .length = 8, .tx_buffer = &cmd };
    spi_device_polling_transmit(s_spi, &t);
}

static void lcd_data(const void *data, size_t len) {
    if (len == 0) return;
    gpio_set_level(PIN_TFT_DC, 1);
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
        .pin_bit_mask = (1ULL << PIN_TFT_DC) | (1ULL << PIN_TFT_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io_cfg);

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_TFT_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_TFT_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = TFT_W * 40,
    };
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_initialize failed: %s", esp_err_to_name(err));
        return -1;
    }

    spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = 26 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = PIN_TFT_CS,
        .queue_size = 4,
    };
    err = spi_bus_add_device(SPI2_HOST, &dev_cfg, &s_spi);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_add_device failed: %s", esp_err_to_name(err));
        return -2;
    }

    // Hardware reset
    gpio_set_level(PIN_TFT_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_TFT_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    // ST7735S init sequence (landscape 160x128)
    lcd_cmd(0x01); // SWRESET
    vTaskDelay(pdMS_TO_TICKS(150));
    lcd_cmd(0x11); // SLPOUT
    vTaskDelay(pdMS_TO_TICKS(120));

    lcd_cmd(0x3A); // COLMOD: 16-bit RGB565
    lcd_data_u8(0x05);

    lcd_cmd(0x36); // MADCTL: MV | MX (landscape, RGB)
    lcd_data_u8(0x60);

    lcd_cmd(0x29); // DISPON
    vTaskDelay(pdMS_TO_TICKS(50));

    // Clear full 160x128 panel to black
    uint16_t zeros[TFT_W] = {0};
    set_addr_window(0, 0, TFT_W - 1, TFT_H - 1);
    for (int y = 0; y < TFT_H; y++) {
        lcd_data(zeros, sizeof(zeros));
    }

    ESP_LOGI(TAG, "ST7735 initialized (CS=%d DC=%d RST=%d MOSI=%d SCLK=%d)",
             PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST, PIN_TFT_MOSI, PIN_TFT_SCLK);
    return 0;
}

uint16_t *rl_hw_alloc(void) {
    size_t bytes = (size_t)RL_W * RL_H * sizeof(uint16_t);
    uint16_t *fb = (uint16_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!fb) fb = (uint16_t *)malloc(bytes);
    return fb;
}

void rl_hw_flush(const uint16_t *fb) {
    if (!s_spi || !fb) return;

    uint16_t line_buf[OUT_SIZE];
    set_addr_window(X_OFF, Y_OFF, X_OFF + OUT_SIZE - 1, Y_OFF + OUT_SIZE - 1);

    for (int y = 0; y < OUT_SIZE; y++) {
        int y0 = (y * RL_H) / OUT_SIZE;
        int y1 = ((y + 1) * RL_H) / OUT_SIZE;
        if (y1 <= y0) y1 = y0 + 1;
        if (y1 > RL_H) y1 = RL_H;

        for (int x = 0; x < OUT_SIZE; x++) {
            int x0 = (x * RL_W) / OUT_SIZE;
            int x1 = ((x + 1) * RL_W) / OUT_SIZE;
            if (x1 <= x0) x1 = x0 + 1;
            if (x1 > RL_W) x1 = RL_W;

            uint16_t best = 0;
            int best_luma = -1;
            for (int sy = y0; sy < y1; sy++) {
                const uint16_t *row = fb + sy * RL_W;
                for (int sx = x0; sx < x1; sx++) {
                    uint16_t be = row[sx];
                    uint16_t c = (uint16_t)((be >> 8) | (be << 8));
                    int r = (c >> 11) & 0x1F;
                    int g = (c >> 5) & 0x3F;
                    int b = c & 0x1F;
                    int luma = (r << 1) + g + (b << 1);
                    if (luma > best_luma) {
                        best_luma = luma;
                        best = be;
                    }
                }
            }
            line_buf[x] = best;
        }
        lcd_data(line_buf, sizeof(line_buf));
    }
}
