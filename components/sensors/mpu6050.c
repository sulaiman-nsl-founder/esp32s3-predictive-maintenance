#include "mpu6050.h"
#include "pins_config.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "mpu6050";

#define MPU_REG_SMPLRT_DIV   0x19
#define MPU_REG_CONFIG       0x1A
#define MPU_REG_GYRO_CONFIG  0x1B
#define MPU_REG_ACCEL_CONFIG 0x1C
#define MPU_REG_ACCEL_XOUT_H 0x3B
#define MPU_REG_PWR_MGMT_1   0x6B
#define MPU_REG_WHO_AM_I     0x75

static i2c_master_bus_handle_t s_bus = NULL;
static i2c_master_dev_handle_t s_dev = NULL;
static bool s_ready = false;

static esp_err_t write_reg(uint8_t reg, uint8_t val) {
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_dev, buf, sizeof(buf), 50);
}

static esp_err_t read_regs(uint8_t reg, uint8_t *dst, size_t len) {
    return i2c_master_transmit_receive(s_dev, &reg, 1, dst, len, 50);
}

esp_err_t mpu6050_init(void) {
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = PIN_MPU_SCL,
        .sda_io_num = PIN_MPU_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_master_bus failed: %s", esp_err_to_name(err));
        return err;
    }

    // Probe 0x68 then 0x69 at 100 kHz for robust breadboard/jumper detection
    uint8_t found_addr = 0;
    const uint8_t candidates[2] = { 0x68, 0x69 };
    for (int i = 0; i < 2; i++) {
        if (i2c_master_probe(s_bus, candidates[i], 50) == ESP_OK) {
            found_addr = candidates[i];
            break;
        }
    }
    if (found_addr == 0) {
        ESP_LOGW(TAG, "MPU6050 not at 0x68/0x69 on SCL=%d SDA=%d; scanning I2C bus...", PIN_MPU_SCL, PIN_MPU_SDA);
        for (uint8_t a = 0x08; a < 0x78; a++) {
            if (i2c_master_probe(s_bus, a, 20) == ESP_OK) {
                ESP_LOGI(TAG, "I2C device found at 0x%02X", a);
            }
        }
        return ESP_ERR_NOT_FOUND;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = found_addr,
        .scl_speed_hz = 100000,
    };
    err = i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_master_bus_add_device failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t who = 0;
    err = read_regs(MPU_REG_WHO_AM_I, &who, 1);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "MPU6050 not responding on SDA=%d SCL=%d (%s)", PIN_MPU_SDA, PIN_MPU_SCL, esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "MPU6050 WHO_AM_I = 0x%02X", who);

    // Wake up device, use PLL with X-axis gyro reference
    ESP_ERROR_CHECK_WITHOUT_ABORT(write_reg(MPU_REG_PWR_MGMT_1, 0x01));
    vTaskDelay(pdMS_TO_TICKS(50));
    // DLPF_CFG = 1 (184 Hz accel BW, 1 kHz internal rate), SMPLRT_DIV = 1 -> 500 Hz
    ESP_ERROR_CHECK_WITHOUT_ABORT(write_reg(MPU_REG_CONFIG, 0x01));
    ESP_ERROR_CHECK_WITHOUT_ABORT(write_reg(MPU_REG_SMPLRT_DIV, 0x01));
    // +/- 8g range -> 4096 LSB/g
    ESP_ERROR_CHECK_WITHOUT_ABORT(write_reg(MPU_REG_ACCEL_CONFIG, 0x10));
    // +/- 500 deg/s
    ESP_ERROR_CHECK_WITHOUT_ABORT(write_reg(MPU_REG_GYRO_CONFIG, 0x08));

    s_ready = true;
    return ESP_OK;
}

esp_err_t mpu6050_read_accel(float *ax_g, float *ay_g, float *az_g) {
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    uint8_t raw[6];
    esp_err_t err = read_regs(MPU_REG_ACCEL_XOUT_H, raw, sizeof(raw));
    if (err != ESP_OK) return err;
    int16_t rx = (int16_t)((raw[0] << 8) | raw[1]);
    int16_t ry = (int16_t)((raw[2] << 8) | raw[3]);
    int16_t rz = (int16_t)((raw[4] << 8) | raw[5]);
    const float scale = 1.0f / 4096.0f; // +/- 8g
    *ax_g = (float)rx * scale;
    *ay_g = (float)ry * scale;
    *az_g = (float)rz * scale;
    return ESP_OK;
}

bool mpu6050_is_ready(void) {
    return s_ready;
}

i2c_master_bus_handle_t mpu6050_get_bus(void) {
    return s_bus;
}
