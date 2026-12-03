#pragma once
#include <stdbool.h>
#include "anomaly_detector.h"

#ifdef __cplusplus
extern "C" {
#endif

int  pm_view_init(void);
void pm_view_message(const char *line1, const char *line2);
void pm_view_collect(int done, int total, float mag_rms, float aud_rms);
void pm_view_train(int epoch, int epochs, float loss);
void pm_view_predict(float mse, float warn, float crit, ad_status_t status,
                     float mag_rms, float dom_hz, float aud_rms,
                     bool mpu_ok, bool mic_ok, bool wifi_ok);

#ifdef __cplusplus
}
#endif
