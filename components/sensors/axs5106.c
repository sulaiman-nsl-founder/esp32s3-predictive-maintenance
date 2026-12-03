#include "axs5106.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define AXS5106_ADDR    0x63
#define PIN_TOUCH_RST   47

static const char *TAG = "axs5106";
static i2c_master_dev_handle_t s_dev = NULL;
static bool s_ready = false;

esp_err_t axs5106_init(i2c_master_bus_handle_t bus) {
    if (!bus) return ESP_ERR_INVALID_ARG;

    gpio_config_t rst_cfg = {
        .pin_bit_mask = (1ULL << PIN_TOUCH_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&rst_cfg);
    gpio_set_level(PIN_TOUCH_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_TOUCH_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(100));

    if (i2c_master_probe(bus, AXS5106_ADDR, 50) != ESP_OK) {
        ESP_LOGW(TAG, "AXS5106L not found at 0x%02X", AXS5106_ADDR);
        return ESP_ERR_NOT_FOUND;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AXS5106_ADDR,
        .scl_speed_hz = 100000,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) return err;

    s_ready = true;
    ESP_LOGI(TAG, "AXS5106L touch ready at 0x%02X (RST=%d)", AXS5106_ADDR, PIN_TOUCH_RST);
    return ESP_OK;
}

bool axs5106_read(uint16_t *x, uint16_t *y) {
    if (!s_ready || !s_dev) return false;
    uint8_t reg = 0x01;
    uint8_t buf[14] = {0};
    // AXS5106L expects separate write(0x01)+STOP then read(14) rather than repeated-start
    if (i2c_master_transmit(s_dev, &reg, 1, 20) != ESP_OK) {
        return false;
    }
    if (i2c_master_receive(s_dev, buf, sizeof(buf), 20) != ESP_OK) {
        return false;
    }
    uint8_t pts = buf[1] & 0x0F;
    if (pts == 0 || pts > 5) return false;
    uint16_t tx = (uint16_t)(((buf[2] & 0x0F) << 8) | buf[3]);
    uint16_t ty = (uint16_t)(((buf[4] & 0x0F) << 8) | buf[5]);
    if (tx >= 172) tx = 171;
    if (ty >= 320) ty = 319;
    *x = tx;
    *y = ty;
    return true;
}

bool axs5106_is_ready(void) {
    return s_ready;
}
