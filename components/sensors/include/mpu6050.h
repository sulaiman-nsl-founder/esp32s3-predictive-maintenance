#pragma once
#include "esp_err.h"
#include "driver/i2c_master.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t mpu6050_init(void);
esp_err_t mpu6050_read_accel(float *ax_g, float *ay_g, float *az_g);
bool      mpu6050_is_ready(void);
i2c_master_bus_handle_t mpu6050_get_bus(void);

#ifdef __cplusplus
}
#endif
