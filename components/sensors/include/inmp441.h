#pragma once
#include "esp_err.h"
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t inmp441_init(void);
// Read up to max_samples normalized [-1, 1] floats with timeout_ms.
// Returns number of samples read via *out_count.
esp_err_t inmp441_read(float *out_pcm, size_t max_samples, size_t *out_count, uint32_t timeout_ms);
bool      inmp441_is_ready(void);

#ifdef __cplusplus
}
#endif
