#pragma once
#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t mpu6050_init(void);
esp_err_t mpu6050_read_accel(float *ax_g, float *ay_g, float *az_g);
bool      mpu6050_is_ready(void);

#ifdef __cplusplus
}
#endif
