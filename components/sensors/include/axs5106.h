#pragma once
#include "esp_err.h"
#include "driver/i2c_master.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t axs5106_init(i2c_master_bus_handle_t bus);
bool      axs5106_read(uint16_t *x, uint16_t *y);
bool      axs5106_is_ready(void);

#ifdef __cplusplus
}
#endif
